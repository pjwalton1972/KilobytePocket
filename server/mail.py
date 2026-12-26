# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
"""Email for a Psion: this signs in to the accounts (IMAP to read, SMTP to send, both always encrypted), so that the Psion
never has their passwords, and boils each message down to what it can show."""
import base64, email, email.header, email.policy, email.utils, hashlib, html, imaplib, json, os, re, secrets, smtplib, socket, ssl, struct, threading, time
from email.message import EmailMessage
from html.parser import HTMLParser

imaplib.Commands.setdefault('MOVE', ('SELECTED',))
imaplib.Commands.setdefault('UNSELECT', ('SELECTED',))
imaplib._MAXLINE = 20_000_000           # the list of what's in a very full inbox is one line
WAIT = 25
LETTERS_MOST = 45000                    # of one message
WHOLE_MOST = 30 << 20                   # bigger than this, only its start is fetched
GMAIL = ('gmail.com', 'googlemail.com')
YAHOO = re.compile(r'(yahoo|ymail|rocketmail)\.[a-z.]+$|(aol|aim)\.com$')
KNOWN = {**{d: ('imap.gmail.com', 'smtp.gmail.com') for d in GMAIL}, **{d: ('imap.mail.me.com', 'smtp.mail.me.com') for d in ('icloud.com', 'me.com', 'mac.com')},
         'fastmail.com': ('imap.fastmail.com', 'smtp.fastmail.com'), 'gmx.com': ('imap.gmx.com', 'mail.gmx.com'), 'gmx.co.uk': ('imap.gmx.com', 'mail.gmx.com'), 'zoho.com': ('imap.zoho.com', 'smtp.zoho.com'),
         'btinternet.com': ('mail.btinternet.com', 'mail.btinternet.com'), 'sky.com': ('imap.tools.sky.com', 'smtp.tools.sky.com'), 'virginmedia.com': ('imap.virginmedia.com', 'smtp.virginmedia.com')}


class Trouble(Exception):
    """Something to tell the person, in words."""


# ------------------------------------------------------------ signing in

def servers(address):
    """Where mail for an address is likely to be kept, and sent: lists to be tried in turn."""
    d = address.rpartition('@')[2].lower()
    if d in KNOWN:
        a, b = KNOWN[d]
        return [a], [b]
    if YAHOO.search(d):
        n = 'aol.com' if d in ('aol.com', 'aim.com') else 'mail.yahoo.com'
        return ['imap.' + n], ['smtp.' + n]
    return [f'imap.{d}', f'mail.{d}', d], [f'smtp.{d}', f'mail.{d}', d]


def security(pin):
    """pin: the fingerprint of a home-made certificate that the person has said is all right, or None for the usual checks."""
    c = ssl.create_default_context()
    if pin is not None:
        c.check_hostname = False
        c.verify_mode = ssl.CERT_NONE
    return c


def right(sock, pin):
    """That it's the same home-made certificate as when it was added. Before any password's said."""
    if pin:
        if not secrets.compare_digest(hashlib.sha256(sock.getpeercert(True)).hexdigest(), pin):
            sock.close()
            raise Trouble("The mail server's certificate has changed. If that's expected, add the account again")
    return hashlib.sha256(sock.getpeercert(True)).hexdigest()


def split_host(where, usual):
    host, _, port = where.strip().rpartition(':') if re.search(r':\d+$', where.strip()) else (where.strip(), '', '')
    return host, int(port) if port else usual


def imap(a, pin=None):
    """Signed in, to read."""
    host, port = a['imap']
    pin = a.get('imap_pin') if pin is None else pin
    c = security(pin)
    if port == 143:
        m = imaplib.IMAP4(host, port, timeout=WAIT)
        if 'STARTTLS' not in m.capabilities:
            m.shutdown()
            raise Trouble(f"{host} doesn't offer encryption, and without it the password could be read on the way")
        m.starttls(c)
    else:
        m = imaplib.IMAP4_SSL(host, port, ssl_context=c, timeout=WAIT)
    m.pocket_pin = right(m.sock, pin)
    user, password = a['user'], a['password']
    try:
        if 'AUTH=PLAIN' in m.capabilities:
            m.authenticate('PLAIN', lambda _: f'\0{user}\0{password}'.encode())        # which any letters can be in
        else:
            m.login(user, password)
        # What it can do may be more, once it knows who's asking.
        ok, d = m.capability()
        if ok == 'OK' and d and d[0]:
            m.capabilities = tuple(d[0].decode('latin-1').upper().split())
    except imaplib.IMAP4.error as e:
        try:
            m.shutdown()
        except OSError:
            pass
        raise Trouble(refused(a, str(e)))
    return m


def smtp(a, pin=None):
    host, port = a['smtp']
    pin = a.get('smtp_pin') if pin is None else pin
    c = security(pin)
    name = 'pocketweb.local' if '.' not in socket.getfqdn() else None
    if port == 465:
        s = smtplib.SMTP_SSL(host, port, local_hostname=name, timeout=WAIT, context=c)
    else:
        s = smtplib.SMTP(host, port, local_hostname=name, timeout=WAIT)
        s.ehlo()
        if not s.has_extn('starttls'):
            s.close()
            raise Trouble(f"{host} doesn't offer encryption, and without it the password could be read on the way")
        s.starttls(context=c)
        s.ehlo()
    s.pocket_pin = right(s.sock, pin)
    try:
        if s.has_extn('auth') and 'PLAIN' in s.esmtp_features.get('auth', '').upper().split():
            code, said = s.docmd('AUTH', 'PLAIN ' + base64.b64encode(f"\0{a['user']}\0{a['password']}".encode()).decode())        # smtplib's own can't manage a £
            if code not in (235, 503):
                raise smtplib.SMTPAuthenticationError(code, said)
        else:
            s.login(a['user'], a['password'])
    except smtplib.SMTPNotSupportedError:
        pass                                    # one at home may take it from here without
    except smtplib.SMTPAuthenticationError as e:
        s.close()
        raise Trouble(refused(a, str(e)))
    return s


def refused(a, why):
    d = a['address'].rpartition('@')[2].lower()
    if d in GMAIL or 'gmail' in str(a.get('imap')):
        return "Google turned that password down. It needs an app password, from myaccount.google.com/apppasswords, not the usual one"
    if YAHOO.search(d):
        return "Yahoo turned that password down. It needs an app password, from its Account security page, not the usual one"
    return "The mail server turned the name or password down"


def plainly(e, host=''):
    """What went wrong, for someone who isn't interested in Python."""
    if isinstance(e, Trouble):
        return str(e)
    if isinstance(e, ssl.SSLCertVerificationError):
        return f"{host or 'The mail server'} has a certificate that can't be checked: it's home-made, out of date or for another name"
    if isinstance(e, (socket.gaierror,)):
        return f"There's no mail server called {host}" if host else "The mail server can't be found"
    if isinstance(e, (TimeoutError, socket.timeout, ConnectionError, ssl.SSLError, OSError)):
        return f"{host or 'The mail server'} isn't answering"
    if isinstance(e, (imaplib.IMAP4.error, smtplib.SMTPException)):
        return 'The mail server said: ' + re.sub(r"^b?['\"]|['\"]$", '', str(e))[:120]
    return 'Something went wrong with the mail'


def find(address, password, name='', user='', imap_at='', smtp_at='', homemade=False):
    """Works out an account from what the person has said, by trying it. Trouble if it doesn't work."""
    address = address.strip()
    if not re.fullmatch(r'[^@\s<>"]+@[^@\s<>"]+\.[^@\s<>".]+', address):
        raise Trouble("That isn't an email address")
    if any(address.lower().endswith('@' + d) for d in GMAIL) or YAHOO.search(address.lower().rpartition('@')[2]):
        password = password.replace(' ', '')     # they're shown with spaces in
    a = {'address': address, 'name': name.strip(), 'password': password}
    ins, outs = servers(address)
    users = [user.strip()] if user.strip() else [address] if address.rpartition('@')[2].lower() in KNOWN or YAHOO.search(address.rpartition('@')[2].lower()) else [address, address.rpartition('@')[0]]
    pin = '' if homemade else None

    def attempt(kind, where, given, ports, go):
        first = None                            # the most telling trouble
        for w in ([given] if given.strip() else where):
            host, port = split_host(w, 0)
            for p in [port] if port else ports:
                for u in users:
                    a['user'], a[kind] = u, (host, p)
                    try:
                        c = go(a, pin)
                    except Trouble as e:
                        first = (3, e, host) if not first or first[0] < 3 else first
                        continue
                    except Exception as e:
                        rank = 2 if isinstance(e, ssl.SSLCertVerificationError) else 0 if isinstance(e, socket.gaierror) else 1
                        first = (rank, e, host) if not first or first[0] < rank else first
                        break
                    if homemade:
                        a[kind + '_pin'] = c.pocket_pin
                    try:
                        c.logout() if kind == 'imap' else c.quit()
                    except (OSError, imaplib.IMAP4.error, smtplib.SMTPException):
                        pass
                    return
                if first and first[0] == 3:
                    break                       # it's the right place, and said no
            if first and first[0] == 3:
                break
        raise Trouble(('To read mail: ' if kind == 'imap' else 'To send mail: ') + plainly(first[1], first[2]))
    attempt('imap', ins, imap_at, (993, 143), imap)
    users[:] = [a['user']] + [u for u in users if u != a['user']]
    reads = a['user']
    attempt('smtp', outs, smtp_at, (465, 587), smtp)
    if a['user'] != reads:
        raise Trouble('Reading and sending want different names there, which this can\'t do')
    a['id'] = secrets.token_hex(3)
    return a


# ------------------------------------------------------------ folders' names, which IMAP writes in a way of its own

def to_utf7(s):
    out, odd = '', ''

    def flush():
        nonlocal out, odd
        if odd:
            out += '&' + base64.b64encode(odd.encode('utf-16-be')).decode().rstrip('=').replace('/', ',') + '-'
            odd = ''
    for c in s:
        if ' ' <= c <= '~':
            flush()
            out += '&-' if c == '&' else c
        else:
            odd += c
    flush()
    return out


def from_utf7(s):
    def one(m):
        if not m.group(1):
            return '&'
        b = m.group(1).replace(',', '/')
        try:
            return base64.b64decode(b + '=' * (-len(b) % 4)).decode('utf-16-be')
        except ValueError:
            return m.group(0)
    return re.sub(r'&([^-]*)-', one, s)


def quoted(folder):
    return '"' + to_utf7(folder).replace('\\', '\\\\').replace('"', '\\"') + '"'


def folders(m):
    """Their names, and what each is for if the server says: \\trash and the like."""
    ok, d = m.list()
    out = []
    for l in d or []:
        if not l:
            continue
        lit = None
        if isinstance(l, tuple):                # a name that had to be sent another way
            l, lit = l[0], l[1]
        t = l.decode('latin-1')
        x = re.match(r'\(([^)]*)\) (?:"((?:\\.|[^"\\])*)"|NIL) (.*)$', t)
        if not x or '\\noselect' in x.group(1).lower() or '\\nonexistent' in x.group(1).lower():
            continue
        n = lit.decode('latin-1') if lit is not None else x.group(3)
        if lit is None and n.startswith('"'):
            n = re.sub(r'\\(.)', r'\1', n[1:-1])
        out.append((from_utf7(n), x.group(1).lower()))
    return out


def special(m, all_, what, names):
    for n, f in all_:
        if '\\' + what in f:
            return n
    low = {n.lower(): n for n, _ in all_}
    for n in names:
        for k in (n, 'inbox.' + n, 'inbox/' + n):
            if k in low:
                return low[k]
    return None


# ------------------------------------------------------------ what a message says, in the marks that page.js uses

num = lambda n: ''.join(chr(48 + (n >> s & 63)) for s in (12, 6, 0))
clean = lambda s: re.sub(r'[\x00-\x1f\x7f-\x9f]+', ' ', s)
ZERO = re.compile('[\u200b-\u200f\u2028-\u202e\u2060\ufeff\xad\u034f]+')
LINK = re.compile(r'\b(?:https?://|www\.)[^\s<>"\u201c\u201d]+[^\s<>"\u201c\u201d.,;:!?)\]\'\u2019]|\b[\w.+-]+@[\w-]+(?:\.[\w-]+)+\b')


class Reader(HTMLParser):
    """HTML, without running or fetching anything that's in it."""
    BLOCKS = {'p': 'p', 'div': 'p', 'section': 'p', 'article': 'p', 'header': 'p', 'footer': 'p', 'table': 'p', 'ul': 'p', 'ol': 'p', 'dl': 'p', 'dt': 'p', 'dd': 'p', 'center': 'p', 'address': 'p', 'form': 'p', 'figure': 'p',
              'h1': '1', 'h2': '2', 'h3': '3', 'h4': '3', 'h5': '3', 'h6': '3', 'blockquote': 'p', 'tr': 'n', 'li': 'A'}
    SKIP = {'script', 'style', 'head', 'title', 'template', 'svg', 'noscript', 'object', 'select', 'textarea'}
    EMPTY = {'br', 'hr', 'img', 'input', 'meta', 'link', 'area', 'base', 'col', 'wbr', 'source', 'embed', 'track', 'param'}

    def __init__(self):
        super().__init__(convert_charrefs=True)
        self.out, self.links, self.open = [], [], []
        self.pending, self.space, self.link, self.bold, self.pre, self.quote, self.lists, self.hidden = 'p', False, -1, 0, 0, 0, 0, 0
        self.linkOut, self.boldOut, self.size = -1, False, 0

    def block(self, k):
        k = 'q' if k in 'pn' and self.quote else k
        if self.pending not in ('A', 'B', 'C', 'D', '1', '2', '3') or k not in 'pn':
            self.pending = k if self.pending != 'p' or k != 'n' else 'p'

    def mark(self):
        o = self.out
        if self.pending:
            if self.linkOut >= 0:
                o.append('\x03')
            if self.boldOut:
                o.append('\x05')
            self.linkOut, self.boldOut, self.space = -1, False, False
            o.append(('\n' if o else '') + '\x01' + self.pending)
            self.pending = ''
        if self.space:
            if self.linkOut >= 0 and self.linkOut != self.link:
                o.append('\x03')
                self.linkOut = -1
            o.append(' ')
            self.space = False
        if self.linkOut != self.link:
            if self.linkOut >= 0:
                o.append('\x03')
            if self.link >= 0:
                o.append('\x02' + num(self.link))
            self.linkOut = self.link
        if self.boldOut != (self.bold > 0):
            self.boldOut = self.bold > 0
            o.append('\x04' if self.boldOut else '\x05')

    def say(self, s):
        if self.hidden or self.size > LETTERS_MOST:
            return
        if self.pre:
            for i, l in enumerate(s.replace('\r', '').split('\n')):
                if i:
                    self.pending = 'c'
                if l.strip():
                    self.mark()
                    self.out.append(clean(l.replace('\t', '    ')))
                    self.size += len(l)
            return
        s = ZERO.sub('', s)
        if not s:
            return
        ws = ' \t\r\n\f'
        lead, trail = s[0] in ws, s[-1] in ws
        s = re.sub(r'[ \t\r\n\f]+', ' ', s).strip(' ')
        if lead:
            self.space = not self.pending
        if not s or (not s.strip('\xa0') and self.pending):
            return
        self.mark()
        self.out.append(clean(s))
        self.size += len(s)
        self.space = trail

    def handle_starttag(self, tag, attrs):
        a = dict(attrs)
        style = (a.get('style') or '').lower().replace(' ', '')
        gone = tag in self.SKIP or 'display:none' in style or 'visibility:hidden' in style or 'max-height:0' in style or 'font-size:0;' in style + ';' and tag in ('span', 'div') and 'mso' in style or 'hidden' in a
        if tag in self.EMPTY:
            if tag == 'br':
                if self.pre:
                    self.pending = 'c'
                elif not self.pending:
                    self.block('n')
            elif tag == 'hr' and not self.hidden and self.out:
                self.pending = 'h'
                self.out.append('\n\x01h')
                self.pending = 'p'
            elif tag == 'img' and not self.hidden and (alt := clean(a.get('alt') or '').strip()) and not re.search(r'\.(png|jpe?g|gif)$', alt, re.I):
                if self.link >= 0:
                    self.say(alt[:120])
            return
        was = (tag, self.link, self.bold, self.pre, self.quote, self.lists, self.hidden)
        self.open.append(was)
        if gone:
            self.hidden += 1
        if tag == 'a':
            to = clean(html.unescape(a.get('href') or '')).strip()
            if re.match(r'(https?://|mailto:)', to, re.I) and len(to) < 1400:
                self.links.append(to)
                self.link = len(self.links) - 1
        elif tag in ('b', 'strong', 'th') or re.search(r'font-weight:(bold|[6-9]00)', style):
            self.bold += 1
        elif re.search(r'font-weight:(normal|400)', style):
            self.bold = 0
        if tag == 'pre':
            self.pre += 1
            self.pending = 'c'
        elif tag == 'blockquote':
            self.quote += 1
        elif tag in ('ul', 'ol'):
            self.lists += 1
        elif tag in ('td', 'th') and not self.pending:
            self.say('\xa0\xa0')
        if tag == 'li':
            self.pending = 'ABCD'[min(3, max(0, self.lists - 1))]
        elif tag in self.BLOCKS:
            self.block(self.BLOCKS[tag])

    def handle_startendtag(self, tag, attrs):
        self.handle_starttag(tag, attrs)
        if tag not in self.EMPTY:
            self.handle_endtag(tag)

    def handle_endtag(self, tag):
        for i in range(len(self.open) - 1, max(-1, len(self.open) - 60), -1):
            if self.open[i][0] == tag:
                _, self.link, self.bold, self.pre, self.quote, self.lists, self.hidden = self.open[i]
                del self.open[i:]
                if tag in self.BLOCKS or tag == 'pre':
                    self.block('p' if tag not in ('tr', 'li') else 'n')
                return

    def handle_data(self, s):
        self.say(s)

    def body(self):
        return ''.join(self.out) + ('\x03' if self.linkOut >= 0 else '') + ('\x05' if self.boldOut else '')


def from_plain(text, links):
    """Plain words, with what was broken up to fit 72 letters put together again."""
    out, para, kind, room = [], '', 'p', True

    def linked(s):
        def one(m):
            t = m.group(0)
            links.append(t if t.startswith('http') else 'http://' + t if t.startswith('www.') else 'mailto:' + t)
            return '\x02' + num(len(links) - 1) + t + '\x03'
        return LINK.sub(one, s)

    def flush():
        nonlocal para
        if para:
            out.append('\x01' + kind + linked(para))
        para = ''
    lines = ZERO.sub('', text.replace('\r', '')).split('\n')
    last, blank = 0, True
    for l in lines:
        m = re.match(r'((?:> ?)+)(.*)', l)
        k = 'q' if m else 'p'
        w = clean((m.group(2) if m else l).replace('\t', '    ')).rstrip()
        if not w.strip():
            flush()
            blank = True
            last = 0
            continue
        start = re.match(r'\s{2,}|[-*\u2022+] |\d+[.)] |--$|[-=_*]{4,}$|[A-Z][\w-]{1,20}: ', w)
        if para and k == kind0 and last > 54 and not start and ' ' in para:
            para += ' ' + w.strip()
        else:
            flush()
            kind0 = k
            kind = k if k == 'q' or blank else 'n'
            para = w.strip() if k == 'q' else w
        blank = False
        last = len(w)
    flush()
    return '\n'.join(out)


def decoded(s):
    try:
        return clean(str(email.header.make_header(email.header.decode_header(s)))) if s else ''
    except (ValueError, LookupError, UnicodeError):
        return clean(s or '')


def words_in(part):
    b = part.get_payload(decode=True) or b''
    c = part.get_content_charset() or 'utf-8'
    for k in (c, 'utf-8', 'cp1252'):
        try:
            return b.decode('cp1252' if k.lower() in ('iso-8859-1', 'latin-1', 'us-ascii') else k)
        except (LookupError, UnicodeError):
            pass
    return b.decode('latin-1')


def name_of(part):
    n = part.get_filename()
    if n:
        return decoded(n).strip()[:120]
    t = part.get_content_type()
    return {'message/rfc822': 'message.eml', 'text/calendar': 'invitation.ics', 'image/jpeg': 'picture.jpg', 'image/png': 'picture.png', 'image/gif': 'picture.gif', 'text/plain': 'text.txt', 'text/html': 'page.html', 'application/pdf': 'document.pdf'}.get(t, 'file.' + re.sub(r'[^a-z0-9]', '', t.rpartition('/')[2])[:4])


def boiled(raw, whole=True):
    """What's in a message: its body in marks, its links, and what's attached: (part, name, size, whether it's a picture)."""
    msg = email.message_from_bytes(raw)
    texts, files = [], []

    def walk(m, alone=True):
        t = m.get_content_type()
        if m.is_multipart() and t != 'message/rfc822':
            kids = m.get_payload()
            if t == 'multipart/alternative':
                flat = [k for k in kids if k.get_content_type() in ('text/plain', 'text/html') or k.is_multipart()]
                best = next((k for k in reversed(flat) if k.get_content_type() == 'text/html' or k.is_multipart()), None) or (flat[0] if flat else None)
                # Some put nothing in one of them.
                if best is not None:
                    n = len(texts)
                    walk(best)
                    if not ''.join(b for b, _ in texts[n:]).strip('\x01pn\n ') and (p := next((k for k in flat if k.get_content_type() == 'text/plain'), None)) is not None and p is not best:
                        del texts[n:]
                        walk(p)
                for k in kids:
                    if k.get_content_type() == 'text/calendar':
                        walk(k)
                return
            for k in kids:
                walk(k)
            return
        attached = m.get_content_disposition() == 'attachment' or (m.get_filename() and t not in ('text/plain', 'text/html'))
        if t in ('text/plain', 'text/html') and not attached and not (m.get_filename() and texts):
            w = words_in(m)
            if t == 'text/html':
                r = Reader()
                try:
                    r.feed(w[:3_000_000])
                    r.close()
                except (AssertionError, ValueError, RecursionError):
                    pass
                texts.append((r.body(), r.links))
            else:
                l = []
                texts.append((from_plain(w[:200000], l), l))
            return
        if t in ('application/pgp-signature', 'application/pkcs7-signature', 'message/delivery-status'):
            return
        if t == 'message/rfc822':
            k = m.get_payload()
            b = k[0].as_bytes() if isinstance(k, list) and k else b''
        else:
            b = m.get_payload(decode=True) or b''
        files.append((name_of(m), len(b), t in ('image/jpeg', 'image/png', 'image/gif', 'image/webp', 'image/bmp'), b, bool(m.get('Content-ID')) and m.get_content_disposition() != 'attachment'))
    walk(msg)
    body, links = [], []
    for b, l in texts:
        at = len(links)
        links += l
        body.append(re.sub('\x02(...)', lambda m: '\x02' + num(at + sum((ord(c) - 48 & 63) << s for c, s in zip(m.group(1), (12, 6, 0)))), b, flags=re.S) if at else b)
    body = '\n'.join(b for b in body if b)
    if len(body) > LETTERS_MOST:
        cut = body.rfind('\n', 0, LETTERS_MOST)
        body = body[:cut if cut > 1000 else LETTERS_MOST] + '\n\x01p\x04(There\u2019s more of it, but it\u2019s too long for a Psion.)\x05'
    if not whole:
        body += '\n\x01p\x04(It\u2019s too big to fetch, so what\u2019s attached isn\u2019t here.)\x05'
    return msg, body, links, files


def big(n):
    return f'{n} bytes' if n < 1024 else f'{(n + 1023) // 1024} KB' if n < 10 << 20 else f'{n >> 20} MB'


def page(raw, whole, most):
    """The same, as pack() in pocketweb.py wants it, with what's attached at the end."""
    msg, body, links, files = boiled(raw, whole)
    body = body or '\x01p\x04(There are no words in it.)\x05'
    shown = [(i, f) for i, f in enumerate(files) if not (f[4] and f[1] < 6000)]       # not the little pictures in signatures
    if shown:
        body += '\n\x01h\n\x013With it'
        for i, (name, size, picture, _, _) in shown[:40]:
            body += f'\n\x01A{name} ({big(size)}) '
            if picture:
                links.append(f'mailpic:{i}')
                body += '\x02' + num(len(links) - 1) + 'See it\x03  '
            if size <= most:
                links.append(f'mailfile:{i}')
                body += '\x02' + num(len(links) - 1) + 'Put it on the card\x03'
            else:
                body += '(too big for the card)'
    return msg, {'title': decoded(msg.get('Subject', '')) or 'No subject', 'url': 'mail:', 'links': links, 'fields': [], 'pics': [], 'body': body}, sum(1 for _, f in shown if not f[4])


# ------------------------------------------------------------ sending

def compose(a, text, blob):
    """The message for what the Psion has written: lines of what it's for, an empty one, and then the words. blob gives what else was sent."""
    head, _, body = text.partition('\n\n')
    f, files = {}, []
    for l in head.split('\n'):
        k, _, v = l.partition('\t')
        if k == 'File':
            b, _, n = v.partition('\t')
            files.append((b, n))
        else:
            f[k] = clean(v).strip()
    m = EmailMessage(policy=email.policy.SMTP.clone(max_line_length=78))
    m['From'] = email.utils.formataddr((a['name'], a['address']))
    every = []
    for k in ('To', 'Cc', 'Bcc'):
        l = []
        for one in re.findall(r'(?:"[^"]*"|[^",;])+', f.get(k, '')):      # (Python's own way gives up on a comma too many)
            if one := one.strip():
                x = re.fullmatch(r'"?([^"<]*?)"?\s*<([^<>]*)>', one)
                l.append((x.group(1).strip(), x.group(2).strip()) if x else ('', one))
        for n, x in l:
            if not re.fullmatch(r'[^@\s<>"(),;:]+@[^@\s<>"(),;:]+', x):
                raise Trouble(f'\u201c{x or n}\u201d isn\'t an email address')
        if l and k != 'Bcc':
            m[k] = ', '.join(email.utils.formataddr(x) for x in l)
        every += [x for _, x in l]
    if not every:
        raise Trouble("It isn't addressed to anyone")
    m['Subject'] = f.get('Subject', '')
    m['Date'] = email.utils.localtime()
    m['Message-ID'] = email.utils.make_msgid(domain=a['address'].rpartition('@')[2])
    if r := re.fullmatch(r'<[^<>\s]+>', f.get('Reply', '')):
        m['In-Reply-To'] = m['References'] = r.group(0)
    m['X-Mailer'] = 'Kilobyte Pocket (Psion Series 5mx)'
    m.set_content(body if body.endswith('\n') else body + '\n')
    import mimetypes
    for b, n in files:
        t = (mimetypes.guess_type(n)[0] or 'application/octet-stream').split('/')
        m.add_attachment(blob(b), maintype=t[0], subtype=t[1], filename=n)
    return m, every, f


def send(a, m, every):
    try:
        s = smtp(a)
    except Trouble:
        raise
    except Exception as e:
        raise Trouble(plainly(e, a['smtp'][0]))
    try:
        no = s.send_message(m, a['address'], every)
    except smtplib.SMTPRecipientsRefused as e:
        raise Trouble("It wasn't taken: " + '; '.join(f'{k}: {v[1].decode("utf-8", "replace")}' for k, v in e.recipients.items())[:150])
    except (smtplib.SMTPException, OSError) as e:
        raise Trouble(plainly(e, a['smtp'][0]))
    finally:
        try:
            s.quit()
        except (OSError, smtplib.SMTPException):
            pass
    return 'It went, but not to ' + ', '.join(no) if no else ''


# ------------------------------------------------------------ keeping a Psion up to date

def ranges(l):
    out, l = [], sorted(set(l))
    i = 0
    while i < len(l):
        k = i
        while k + 1 < len(l) and l[k + 1] == l[k] + 1:
            k += 1
        out.append(str(l[i]) if i == k else f'{l[i]}:{l[k]}')
        i = k + 1
    return ','.join(out)


def unranges(s):
    out = set()
    for p in s.split(','):
        a, _, b = p.partition(':')
        if a.isdigit() and (not b or b.isdigit()) and len(out) < 5000:
            out.update(range(int(a), min(int(b or a), int(a) + 5000) + 1))
    return out


class Box:
    """What a Psion has of a folder."""
    def __init__(self, n, folder, valid, held):
        self.n, self.folder, self.valid, self.held = n, folder, valid, held


def flags_in(b):
    m = re.search(rb'FLAGS \(([^)]*)\)', b)
    f = m.group(1).lower() if m else b''
    return (1 if b'\\seen' in f else 0) | (2 if b'\\flagged' in f else 0) | (4 if b'\\answered' in f else 0)


def uid_in(b):
    m = re.search(rb'UID (\d+)', b)
    return int(m.group(1)) if m else 0


def rows(d):
    """What a FETCH gave: (its own words, a message or None) for each."""
    out = []
    for x in d or []:
        if isinstance(x, tuple):
            out.append([x[0], x[1]])
        elif isinstance(x, bytes):
            if out and out[-1][1] is not None and re.match(rb'^[^(]*\)$|^ ?[A-Z].*\)$', x) and not re.match(rb'^\d+ \(', x):
                out[-1][0] += x                 # the rest of the one before
            else:
                out.append([x, None])
    return out


class Work:
    """One go at everything, in a thread of its own. tell(kind, bytes) says things to the Psion."""
    def __init__(self, tell, deflate, pack, letters, stop, file_most, offset):
        self.tell, self.deflate, self.pack, self.letters, self.stop, self.file_most, self.offset = tell, deflate, pack, letters, stop, file_most, offset

    def say(self, s):
        if self.stop.is_set():
            raise InterruptedError
        self.tell('S', s)

    def select(self, m, folder, change=True):
        ok, d = m.select(quoted(folder), readonly=not change)
        if ok != 'OK' and change:
            ok, d = m.select(quoted(folder), readonly=True)
        if ok != 'OK':
            raise Trouble(f'There\u2019s no folder called {folder} any more')
        v = m.response('UIDVALIDITY')[1]
        return int(d[0] or 0), int(v[0]) if v and v[0] else 1

    def move(self, m, uid, to):
        if to is None:
            return
        if 'MOVE' in m.capabilities:
            ok, _ = m.uid('MOVE', uid, quoted(to))
            if ok == 'OK':
                return
        ok, d = m.uid('COPY', uid, quoted(to))
        if ok == 'OK':
            self.gone(m, uid)

    def gone(self, m, uid):
        m.uid('STORE', uid, '+FLAGS.SILENT', '(\\Deleted)')
        if 'UIDPLUS' in m.capabilities:
            m.uid('EXPUNGE', uid)
        else:
            m.expunge()

    def changes(self, m, folder, l, all_):
        _, valid = self.select(m, folder)
        for v, uid, what, to in l:
            if v != valid:
                continue
            if what in 'SsFf':
                m.uid('STORE', uid, ('+' if what in 'SF' else '-') + 'FLAGS.SILENT', '(\\Seen)' if what in 'Ss' else '(\\Flagged)')
            elif what == 'D':
                bin_ = special(m, all_, 'trash', ('trash', 'deleted items', 'deleted messages', 'bin', 'deleted'))
                if bin_ is None:
                    m.create(quoted('Trash'))
                    bin_ = 'Trash'
                if bin_ == folder:
                    self.gone(m, uid)
                else:
                    self.move(m, uid, bin_)
            elif what == 'A':
                to = special(m, all_, 'archive', ('archive', 'archives')) or special(m, all_, 'all', ('[gmail]/all mail',))
                if to is None:
                    m.create(quoted('Archive'))
                    to = 'Archive'
                self.move(m, uid, to)
            elif what == 'V' and any(n == to for n, _ in all_):
                self.move(m, uid, to)

    def when(self, msg, row):
        try:
            t = email.utils.parsedate_to_datetime(msg.get('Date', '')).timestamp()
            if not 0 < t < time.time() + 86400:
                raise ValueError
        except (TypeError, ValueError, OverflowError, IndexError):
            t = imaplib.Internaldate2tuple(row)
            t = time.mktime(t) if t else time.time()
        return max(0, int(t + self.offset))

    def message(self, box, uid, flags, size, raw, row, whole):
        msg, got, attached = page(raw, whole, self.file_most)
        s = lambda t, n=300: self.letters(clean(t))[:n].encode() + b'\0'
        people = lambda k: ', '.join(f'{n} <{x}>' if n else x for n, x in email.utils.getaddresses([decoded(v) if '=?' not in v else v for v in msg.get_all(k, [])][:20]) if x)
        who = email.utils.getaddresses([msg.get('From', '')])
        name, address = who[0] if who else ('', '')
        if not name and not address:
            name = decoded(msg.get('From', ''))
        reply = email.utils.getaddresses([msg.get('Reply-To', '')])
        ident = re.search(r'<[^<>\s]+>', msg.get('Message-ID', '') or '')
        head = struct.pack('<BIIBBI', box.n, uid, self.when(msg, row), flags, min(attached, 255), min(size, 0xFFFFFFFF))
        for t, n in ((decoded(name) or address, 80), (address, 200), (decoded(people('To')), 1500), (decoded(people('Cc')), 1500), (got['title'], 300), (ident.group(0) if ident else '', 300), (reply[0][1] if reply and reply[0][1] != address else '', 200)):
            head += s(t, n)
        self.tell('M', head + self.deflate(self.pack(got, uid, 1)[0]))

    def account(self, a, boxes, changes, keep):
        try:
            m = imap(a)
        except Trouble:
            raise
        except Exception as e:
            raise Trouble(plainly(e, a['imap'][0]))
        try:
            all_ = folders(m) if changes else []
            for folder in dict.fromkeys(c[0] for c in changes):
                try:
                    self.changes(m, folder, [c[1:] for c in changes if c[0] == folder], all_)
                except Trouble:
                    pass
            for box in boxes:
                self.box(m, a, box, keep)
        except (imaplib.IMAP4.error, OSError) as e:
            raise Trouble(plainly(e, a['imap'][0]))
        finally:
            try:
                m.logout()
            except (OSError, imaplib.IMAP4.error):
                pass

    def box(self, m, a, box, keep):
        self.say(f"Looking in {a['address']}" + ('' if box.folder.upper() == 'INBOX' else f', {box.folder}'))
        total, valid = self.select(m, box.folder, False)
        reset = box.valid not in (0, valid)
        held = set() if reset or not box.valid else box.held
        ok, d = m.uid('SEARCH', None, 'ALL') if total else ('OK', [b''])
        there = sorted(int(x) for x in b' '.join(x for x in d if x).split() if x.isdigit())
        want = set(there[-keep:])
        ok, d = m.uid('SEARCH', None, 'UNSEEN') if total else ('OK', [b''])
        unread = len(b' '.join(x for x in d if x).split())
        old, new = held & want, sorted(want - held, reverse=True)
        flags = {}
        if old:
            for r, _ in rows(m.uid('FETCH', ranges(old), '(UID FLAGS)')[1]):
                if u := uid_in(r):
                    flags[u] = flags_in(r)
        lost = held - want
        self.tell('U', struct.pack('<BIBII', box.n, valid, 1 if reset else 0, len(there), unread) + b'\0'.join(ranges(x).encode() for x in (lost, [u for u, f in flags.items() if f & 1], [u for u, f in flags.items() if f & 2], [u for u, f in flags.items() if f & 4])) + b'\0')
        sizes = {}
        for i in range(0, len(new), 200):
            for r, _ in rows(m.uid('FETCH', ranges(new[i:i + 200]), '(UID FLAGS RFC822.SIZE INTERNALDATE)')[1]):
                if (u := uid_in(r)) and (z := re.search(rb'RFC822\.SIZE (\d+)', r)):
                    sizes[u] = (int(z.group(1)), flags_in(r), r)
        new = [u for u in new if u in sizes]
        done = 0
        while new:
            # Several little ones at a time, newest first.
            some, size = [], 0
            while new and len(some) < 12 and (not some or size + sizes[new[0]][0] < 1 << 20) and sizes[new[0]][0] <= WHOLE_MOST:
                size += sizes[new[0]][0]
                some.append(new.pop(0))
            part = not some
            if part:
                some.append(new.pop(0))
            self.say(f"{a['address']}: {done + 1} of {done + len(some) + len(new)}")
            got = {}
            for r, raw in rows(m.uid('FETCH', ','.join(map(str, some)), '(UID BODY.PEEK[]<0.400000>)' if part else '(UID BODY.PEEK[])')[1]):
                if raw is not None:
                    got[uid_in(r)] = raw
            for u in some:
                done += 1
                if u in got:
                    size, f, row = sizes[u]
                    if self.stop.is_set():
                        raise InterruptedError
                    try:
                        self.message(box, u, f, size, got[u], row, not part)
                    except (InterruptedError, OSError):
                        raise
                    except Exception as e:      # one that's odd mustn't keep the rest from coming
                        print('Trouble with a message:', type(e).__name__, e, flush=True)
                        self.message(box, u, f, size, b'Subject: This message is too strange to show\r\n\r\n', row, True)

    def one(self, a, folder, valid, uid):
        """One whole message, for something that's attached to it."""
        try:
            m = imap(a)
        except Trouble:
            raise
        except Exception as e:
            raise Trouble(plainly(e, a['imap'][0]))
        try:
            _, v = self.select(m, folder, False)
            d = rows(m.uid('FETCH', str(uid), '(UID BODY.PEEK[])')[1]) if v == valid else []
            raw = next((r for _, r in d if r is not None), None)
            if raw is None:
                raise Trouble("That message isn't on the mail server any more")
            return boiled(raw)[3]
        except (imaplib.IMAP4.error, OSError) as e:
            raise Trouble(plainly(e, a['imap'][0]))
        finally:
            try:
                m.logout()
            except (OSError, imaplib.IMAP4.error):
                pass


class Mail:
    """The accounts, and what each Psion's in the middle of sending."""
    def __init__(self, folder):
        self.path = os.path.join(folder, 'mail.json')
        self.all = {'accounts': [], 'went': []}
        try:
            with open(self.path, encoding='utf-8') as f:
                self.all.update(json.load(f))
        except FileNotFoundError:
            pass
        self.blobs = {}                         # by Psion: {name: bytearray}
        self.lock = threading.Lock()

    def save(self):
        new = self.path + '.new'
        with open(os.open(new, os.O_WRONLY | os.O_CREAT | os.O_TRUNC, 0o600), 'w', encoding='utf-8') as f:
            json.dump(self.all, f, indent=1)
            f.flush()
            os.fsync(f.fileno())
        os.replace(new, self.path)

    def of(self, psion):
        return [a for a in self.all['accounts'] if a['psion'] in (psion, '*')]

    def account(self, psion, ident):
        for a in self.of(psion):
            if a['id'] == ident:
                return a
        raise Trouble("That account isn't on the web server any more")

    def forget(self, psion):
        self.all['accounts'] = [a for a in self.all['accounts'] if a['psion'] != psion]
        self.blobs.pop(psion, None)
        self.save()

    def upload(self, psion, name, at, data):
        b = self.blobs.setdefault(psion, {})
        if at == 0:
            b[name] = bytearray()
        if name not in b or at > len(b[name]):
            raise Trouble('That got lost on the way. Try again')
        if sum(map(len, b.values())) + len(data) > 4 << 20 or len(b) > 60:
            b.clear()
            raise Trouble("That's too much to send at once")
        b[name][at:] = data

    def blob(self, psion, name):
        try:
            return bytes(self.blobs[psion][name])
        except KeyError:
            raise Trouble('That got lost on the way. Try again')

    def sync(self, psion, name, work):
        """Everything that's waiting to go, and then everything that's new."""
        keep, boxes, changes, out = 100, {}, {}, []
        n = 0
        for l in self.blob(psion, name).decode('utf-8', 'replace').split('\n'):
            p = l.split('\t')
            if p[0] == 'K' and len(p) == 2 and p[1].isdigit():
                keep = max(10, min(300, int(p[1])))
            elif p[0] == 'B' and len(p) == 5:
                boxes.setdefault(p[1], []).append(Box(n, p[2], int(p[3] or 0), unranges(p[4])))
                n += 1
            elif p[0] == 'C' and len(p) == 7:
                changes.setdefault(p[1], []).append((p[2], int(p[3] or 0), p[4], p[5], p[6]))
            elif p[0] == 'W' and len(p) == 4:
                out.append(p[1:])
        for a in self.of(psion):
            work.tell('A', b'\0'.join(x.encode() for x in (a['id'], a['address'], a['name'], a.get('sign', ''))) + b'\0')
        for ident, account, blob in out:
            why = ''
            work.say('Sending')
            try:
                a = self.account(psion, account)
                with self.lock:
                    before = [ident, psion] in self.all['went']
                if not before:
                    m, every, f = compose(a, self.blob(psion, blob).decode('utf-8', 'replace'), lambda b: self.blob(psion, b))
                    why = send(a, m, every)
                    with self.lock:             # so that it can't go twice, if the Psion doesn't hear that it went
                        self.all['went'] = self.all['went'][-300:] + [[ident, psion]]
                        self.save()
                    self.after(a, m, f)
                work.tell('O', ident.encode() + b'\0' + b'1' + why.encode() + b'\0')
            except Trouble as e:
                work.tell('O', ident.encode() + b'\0' + b'0' + str(e).encode() + b'\0')
        for a in self.of(psion):
            b = boxes.get(a['id'], [])
            if not b and a['id'] not in changes:
                continue
            try:
                work.account(a, b, changes.get(a['id'], []), keep)
            except Trouble as e:
                work.tell('T', a['id'].encode() + b'\0' + str(e).encode() + b'\0')
        self.blobs.pop(psion, None)

    def after(self, a, m, f):
        """It has gone: a copy goes with what's been sent, and what it answers is marked. It doesn't matter much if that fails."""
        gmail = 'gmail' in a['imap'][0]         # which keeps its own copy
        if gmail and not f.get('Answers'):
            return
        try:
            i = imap(a)
            try:
                if not gmail:
                    to = special(i, folders(i), 'sent', ('sent', 'sent items', 'sent messages', 'sent mail'))
                    if to is None:
                        to = 'Sent'
                        i.create(quoted(to))
                    i.append(quoted(to), '(\\Seen)', imaplib.Time2Internaldate(time.time()), m.as_bytes())
                if x := re.fullmatch(r'(\d+) (\d+) (.+)', f.get('Answers', '')):
                    ok, _ = i.select(quoted(x.group(3)))
                    if ok == 'OK' and i.response('UIDVALIDITY')[1][0] == x.group(1).encode():
                        i.uid('STORE', x.group(2), '+FLAGS.SILENT', '(\\Answered)')
            finally:
                i.logout()
        except (Trouble, OSError, imaplib.IMAP4.error, TypeError):
            print('A copy of what was sent could not be kept', flush=True)
