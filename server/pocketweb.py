#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
"""Kilobyte Pocket's web server: opens pages in Chromium, and boils them down for a Psion Series 5mx. It gets and sends its
email too (mail.py).

It listens for the Psion, which calls through a WiFi modem or the emulator's, and answers only those that have been paired
with it. What passes between them is encrypted (secure.py). For Debian, with only Debian's own packages: chromium,
python3-pil and python3-cryptography."""
import argparse, asyncio, base64, io, ipaddress, json, os, re, shutil, signal, socket, struct, sys, threading, time, unicodedata, urllib.parse, zipfile, zlib
try:
    from cryptography.exceptions import InvalidTag
    from secure import PAIRING, Settings, Tunnel, Watch, at_home
    from fence import Fence
    from settings import Page
    import mail, search
except ImportError as e:
    sys.exit(f'Something is missing ({e}). Run the installer again:\n  wget -qO- https://raw.githubusercontent.com/pjwalton1972/KilobytePocket/main/server/install.sh | sh')

HERE = os.path.dirname(os.path.abspath(__file__))
PART = 36000            # letters in one part of a long page
CHUNK, WINDOW = 512, 24
QUIET = 600             # seconds before a Psion's page is closed
TABS = 6                # how many have pages open at once
SETTINGS_PORT = 7756
# Most websites are told it's Chromium, which it is, and what they send depends on that. These are for old machines alone,
# and are told what's really asking.
FILE_MOST = 1 << 20      # the biggest that Pocket can put on a card
FETCH_MOST = 20 << 20    # and the biggest that's worth fetching, as a zip may have small things in it
ALL_MOST = 3 << 20       # out of one zip at once
BLOCK = 16384
OLD_ONLY = ('frogfind.com',)
OLD_NAME = 'KilobytePocket/1.0 (Psion Series 5mx)'
PIC_W, PIC_H, PIC_MOST, PIC_BYTES = 420, 260, 12, 120000


def heavy(settings):
    """The websites in heavy.txt, and in the person's own lists: the one on the settings page, and a file if there is one."""
    sites = {}
    for name in ([os.path.join(HERE, 'heavy.txt')] if settings['heavy'] else []) + ['/etc/pocketweb-heavy.txt', None]:
        try:
            with open(name, encoding='utf-8', errors='replace') if name else io.StringIO(settings['blocked']) as f:
                for l in f:
                    site, _, what = l.partition('#')[0].strip().partition(' ')
                    site = re.sub(r'^(https?://)?(www\.)?', '', site.lower().replace('\t', ' ').strip()).rstrip('/')
                    if site.startswith('-'):
                        sites.pop(site[1:], None)
                    elif site:
                        sites[site] = what.strip() or 'That'
        except OSError:
            pass
    return sites


def wish(url, what, why):
    """The page that says no."""
    return {'title': 'LOL, you wish', 'url': url, 'links': [url.split('#')[0] + '#pocketanyway'], 'fields': [], 'pics': [],
            'body': f'\x011LOL, you wish!\n\x01p{what}? On a Psion? {why}\n\x01pIt does run on two AA batteries, though.\n\x01p\x02000Try it anyway\x03'}


def thin(got):
    """There's next to nothing on it."""
    return not got['pics'] and not got['fields'] and len(got['links']) < 2 and len(re.sub(r'[\x00-\x20]', '', got['body'])) < 25


def refused(got):
    """The page that a search site has for what it takes for robots, and a way to look for the same words elsewhere."""
    u = urllib.parse.urlsplit(got['url'])
    host, asked = u.hostname or '', urllib.parse.parse_qs(u.query)
    if re.search(r'(^|\.)google\.[a-z.]+$', host) and u.path.startswith('/sorry'):
        who = 'Google'
        asked = urllib.parse.parse_qs(urllib.parse.urlsplit(asked.get('continue', [''])[0]).query)
    elif re.search(r'(^|\.)duckduckgo\.com$', host) and re.search(r'bots use DuckDuckGo', got['body'], re.I):
        who = 'DuckDuckGo'
    else:
        return None
    words = asked.get('q', [''])[0]
    return {'title': who + ' said no', 'url': got['url'], 'links': [search.for_words('', words) if words else 'https://en.wikipedia.org/'], 'fields': [], 'pics': [],
            'body': '\x011' + who + ' said no\n\x01pIt has noticed that a program is opening its pages for you, and wants proof that you\u2019re a person. That can\u2019t be done from here.'
                    '\n\x01p\x02000' + ('Look for \u201c' + re.sub(r'[\x00-\x1f]', ' ', words)[:80] + '\u201d with something friendlier' if words else 'Try Wikipedia') + '\x03'}


def hopeless(url, settings):
    u = urllib.parse.urlsplit(url)
    if u.fragment == 'pocketanyway':
        return None
    host, path = (u.hostname or '').lower(), (u.path or '/').lower() + '/'
    for site, what in heavy(settings).items():
        h, _, p = site.partition('/')
        if (host == h or host.endswith('.' + h)) and (not p or path.startswith('/' + p + '/')):
            return wish(url, what, 'It has four greys, a speaker that beeps, and a line that carries 11 KB a second. That\u2019s about one second of YouTube every minute.')
    return None


class Trouble(Exception):
    """Something to tell the person, in words."""


# ------------------------------------------------------------ Chromium, by its own debugging messages down a pipe

class Chromium:
    def __init__(self, program, folder, extra, fence):
        self.program, self.folder, self.extra, self.fence = program, folder, extra, fence
        self.process = None
        self.starting = asyncio.Lock()

    async def ready(self):
        async with self.starting:
            if self.process and self.process.returncode is None and not self.reader.done():
                return
            await self.stop()
            to_read, to_write = os.pipe()
            from_read, from_write = os.pipe()

            def wires():        # it expects them to be 3 and 4
                a, b = os.dup(to_read), os.dup(from_write)
                os.dup2(a, 3); os.dup2(b, 4)
            self.process = await asyncio.create_subprocess_exec(
                self.program, '--headless=new', '--remote-debugging-pipe', f'--user-data-dir={self.folder}', '--no-first-run', '--no-default-browser-check',
                '--mute-audio', '--disable-extensions', '--disable-sync', '--disable-background-networking', '--disable-component-update', '--hide-scrollbars',
                '--window-size=800,1200',
                f'--proxy-server=http://127.0.0.1:{self.fence.port}', '--proxy-bypass-list=<-loopback>', '--force-webrtc-ip-handling-policy=disable_non_proxied_udp',
                *self.extra, 'about:blank', preexec_fn=wires, close_fds=False, stdin=asyncio.subprocess.DEVNULL,
                stdout=asyncio.subprocess.DEVNULL, stderr=asyncio.subprocess.DEVNULL)
            os.close(to_read); os.close(from_write)
            self.out = os.fdopen(to_write, 'wb', buffering=0)
            stream = asyncio.StreamReader(limit=64 << 20)
            await asyncio.get_running_loop().connect_read_pipe(lambda: asyncio.StreamReaderProtocol(stream), os.fdopen(from_read, 'rb'))
            self.asked, self.next, self.listeners = {}, 1, {}
            self.reader = asyncio.create_task(self.read(stream))
            self.files = os.path.join(self.folder, 'pocket-files')
            shutil.rmtree(self.files, ignore_errors=True)
            os.makedirs(self.files)
            self.listeners[None] = self.event
            self.fetching = {}              # what each tab is downloading, and how that's going
            await self.say('Browser.setDownloadBehavior', behavior='allowAndName', downloadPath=self.files, eventsEnabled=True)

    def event(self, method, p):
        if method == 'Browser.downloadWillBegin':
            f = self.fetching[p['guid']] = {'guid': p['guid'], 'frame': p['frameId'], 'url': p['url'], 'name': p['suggestedFilename'], 'state': 'inProgress', 'size': 0}
            for listen in list(self.listeners.values()):
                if getattr(listen, '__self__', None).__class__ is Tab:
                    listen('Pocket.download', f)
        elif method == 'Browser.downloadProgress' and p['guid'] in self.fetching:
            f = self.fetching[p['guid']]
            f['state'], f['size'] = p['state'], max(p['receivedBytes'], p['totalBytes'])
            if f['size'] > FETCH_MOST and f['state'] == 'inProgress':
                f['state'] = 'tooBig'
                asyncio.ensure_future(self.cancel(f['guid']))

    async def cancel(self, guid):
        try:
            await self.say('Browser.cancelDownload', guid=guid)
        except (RuntimeError, Trouble):
            pass

    async def fetched(self, f):
        """Waits for a download, and has its bytes; None if it's too big."""
        end = time.time() + 120
        while f['state'] == 'inProgress' and time.time() < end:
            await asyncio.sleep(0.1)
        path = os.path.join(self.files, f['guid'])
        self.fetching.pop(f['guid'], None)
        if f['state'] == 'inProgress':
            await self.cancel(f['guid'])
        data = None
        if f['state'] == 'completed' and os.path.getsize(path) <= FETCH_MOST:
            with open(path, 'rb') as x:
                data = x.read()
        if os.path.exists(path):
            os.remove(path)
        if data is None and f['state'] not in ('tooBig', 'completed'):
            raise Trouble("That file wouldn't download")
        return data

    async def stop(self):
        if self.process:
            if self.process.returncode is None:
                self.process.terminate()
                try:
                    await asyncio.wait_for(self.process.wait(), 5)
                except asyncio.TimeoutError:
                    self.process.kill()
            self.out.close()
        self.process = None

    async def read(self, stream):
        try:
            while True:
                m = json.loads((await stream.readuntil(b'\0'))[:-1])
                if 'id' in m:
                    f = self.asked.pop(m['id'], None)
                    if f and not f.done():
                        f.set_result(m)
                else:
                    listen = self.listeners.get(m.get('sessionId'))
                    if listen:
                        listen(m['method'], m.get('params', {}))
        except (asyncio.IncompleteReadError, ConnectionError):
            pass
        for f in self.asked.values():
            if not f.done():
                f.set_result({'error': {'message': 'the browser stopped'}})

    async def say(self, method, session=None, wait=20, **params):
        n = self.next
        self.next += 1
        f = self.asked[n] = asyncio.get_running_loop().create_future()
        m = {'id': n, 'method': method, 'params': params}
        if session:
            m['sessionId'] = session
        try:
            self.out.write(json.dumps(m).encode() + b'\0')
            r = await asyncio.wait_for(f, wait)
        except (asyncio.TimeoutError, OSError):
            self.asked.pop(n, None)
            raise Trouble("The web server's browser isn't answering")
        if 'error' in r:
            raise RuntimeError(r['error'].get('message', ''))
        return r.get('result', {})


class Tab:
    """One Psion's page, left open so that its boxes can be filled in."""
    def __init__(self, chromium, jar, home):
        self.c, self.session, self.page, self.used = chromium, None, 0, time.time()
        self.jar, self.home = jar, home     # the file with this Psion's cookies, which no other's pages see; and whether it may open what's at home
        self.got = None
        self.found = None               # the last page of what was looked for
        self.coming = self.file = None  # a download that has begun, and the last that finished
        self.seen = {}                  # the last few pages' numbers, to open them again for someone who's gone back
        self.loads = self.moves = 0
        self.frames = set()
        self.lock = asyncio.Lock()

    async def open(self):
        if self.session and self.process is self.c.process and self.c.process.returncode is None:
            return
        await self.c.ready()
        self.process = self.c.process
        self.context = (await self.c.say('Target.createBrowserContext'))['browserContextId']
        await self.c.say('Browser.setDownloadBehavior', behavior='allowAndName', browserContextId=self.context, downloadPath=self.c.files, eventsEnabled=True)
        try:
            with open(self.jar) as f:
                await self.c.say('Storage.setCookies', browserContextId=self.context, cookies=json.load(f))
        except (OSError, ValueError, RuntimeError):
            pass
        self.target = (await self.c.say('Target.createTarget', url='about:blank', browserContextId=self.context))['targetId']
        self.session = (await self.c.say('Target.attachToTarget', targetId=self.target, flatten=True))['sessionId']
        self.c.listeners[self.session] = self.event
        await self.do('Page.enable')
        await self.do('Network.enable')
        await self.do('Network.setBlockedURLs', urls=['*.mp4*', '*.webm*', '*.m3u8*', '*.woff', '*.woff2', '*.ttf'])
        await self.do('Emulation.setDeviceMetricsOverride', width=800, height=1200, deviceScaleFactor=1, mobile=False)
        # Everything stays in the one page.
        await self.do('Page.addScriptToEvaluateOnNewDocument', source="window.open = u => { if (u) location.href = u; return window; }; addEventListener('click', e => { const a = e.target.closest && e.target.closest('a[target],form[target]'); if (a) a.target = '_self'; }, true); addEventListener('submit', e => { e.target.target = '_self'; }, true);")

    def event(self, method, p):
        if method == 'Pocket.download':
            if p['frame'] == self.target or p['frame'] in self.frames:
                self.coming = p
        elif method == 'Page.frameAttached':
            self.frames.add(p['frameId'])
        elif method == 'Page.loadEventFired':
            self.loads += 1
        elif method == 'Page.frameNavigated' and not p['frame'].get('parentId'):
            self.moves += 1
        elif method == 'Page.javascriptDialogOpening':
            asyncio.ensure_future(self.quietly('Page.handleJavaScriptDialog', accept=p.get('type') in ('beforeunload', 'alert')))

    async def do(self, method, **params):
        return await self.c.say(method, self.session, **params)

    async def quietly(self, method, **params):
        try:
            return await self.do(method, **params)
        except (RuntimeError, Trouble):
            return {}

    async def run(self, script, wait=False):
        r = await self.do('Runtime.evaluate', expression=script, returnByValue=True, awaitPromise=wait)
        if 'exceptionDetails' in r:
            raise RuntimeError(r['exceptionDetails'].get('text', ''))
        return r['result'].get('value')

    async def close(self):
        if self.session:
            self.c.listeners.pop(self.session, None)
            try:
                k = (await self.c.say('Storage.getCookies', browserContextId=self.context, wait=5))['cookies']
                k = [{n: c[n] for n in ('name', 'value', 'domain', 'path', 'secure', 'httpOnly', 'sameSite', 'expires') if n in c} for c in k if not c.get('session')]
                with open(os.open(self.jar, os.O_WRONLY | os.O_CREAT | os.O_TRUNC, 0o600), 'w') as f:
                    json.dump(k, f)
                await self.c.say('Target.disposeBrowserContext', browserContextId=self.context, wait=5)
            except (RuntimeError, OSError, Trouble):
                pass
        self.session = None

    async def go(self, url, guessed=False):
        loads = self.loads
        host = (urllib.parse.urlsplit(url).hostname or '').lower()
        old = any(host == h or host.endswith('.' + h) for h in OLD_ONLY)
        self.coming = None
        fence = self.c.fence
        if self.home() and await fence.is_home(host):
            fence.home.add(host)
        fence.why.pop(host, None)
        fence.last = None
        await self.do('Emulation.setUserAgentOverride', userAgent=OLD_NAME if old else '')
        try:
            r = await self.do('Page.navigate', url=url, wait=45)
        except RuntimeError:
            raise Trouble("That isn't a web address")
        e = r.get('errorText')
        if e == 'net::ERR_ABORTED':     # it's a file
            for _ in range(20):
                if self.coming:
                    return
                await asyncio.sleep(0.1)
        if e in ('net::ERR_TUNNEL_CONNECTION_FAILED', 'net::ERR_HTTP_RESPONSE_CODE_FAILURE', 'net::ERR_EMPTY_RESPONSE'):       # it's the fence that knows
            e = {'name': 'net::ERR_NAME_NOT_RESOLVED', 'refused': 'net::ERR_CONNECTION_REFUSED', 'late': 'net::ERR_CONNECTION_TIMED_OUT', 'home': 'home', 'no': 'no'}.get(fence.why.get(host) or fence.last, e)
        if guessed and e in ('net::ERR_SSL_PROTOCOL_ERROR', 'net::ERR_CONNECTION_REFUSED', 'net::ERR_CONNECTION_TIMED_OUT') and url.startswith('https://'):
            return await self.go('http://' + url[8:])        # it only has the older kind
        if e:
            raise Trouble({'net::ERR_NAME_NOT_RESOLVED': "There's no website by that name", 'net::ERR_ABORTED': "That's a file, not a page", 'net::ERR_CONNECTION_REFUSED': "That website isn't answering",
                           'net::ERR_INTERNET_DISCONNECTED': "The web server isn't online", 'net::ERR_BLOCKED_BY_CLIENT': "That page can't be opened",
                           'net::ERR_HTTP_RESPONSE_CODE_FAILURE': "That website only sent an error", 'net::ERR_CONNECTION_TIMED_OUT': "That website isn't answering", 'home': "That's on the home network. The server's settings page can allow it", 'no': "That address can't be opened"}.get(e, "That page wouldn't open (" + e.replace('net::ERR_', '').replace('_', ' ').lower() + ')'))
        await self.settle(loads)

    async def settle(self, loads):
        """Until it has loaded, and its words have stopped changing; but not for ever."""
        end, was, same = time.time() + 12, None, 0
        while time.time() < end:
            await asyncio.sleep(0.25)
            try:
                now = await self.run("document.readyState + (document.body ? document.body.innerText.length : 0)")
            except RuntimeError:        # between pages
                was = None
                continue
            same = same + 1 if now == was else 0
            was = now
            if now.startswith('loading'):
                continue
            if same >= (8 if now in ('complete0', 'interactive0') else 2 if self.loads > loads or now.startswith('complete') else 6):
                return

    async def look_at(self, url, frog, whole):
        """A website's own page of what it's found and '', or None and what's wrong with it."""
        try:
            await self.open()
            await self.go(url)
            await self.read(whole)
        except (Trouble, RuntimeError, OSError):
            return None, "isn't answering"
        if refused(self.got):
            return None, 'takes this for a robot'
        at = [urllib.parse.urlsplit(l) for l in self.got['links']]
        if frog and not any(u.path == '/read.php' for u in at):
            return None, "can't find anything just now"
        return (None, 'has nothing to say') if thin(self.got) else (self.got, '')

    async def read(self, whole):
        if self.coming:
            f, self.coming = self.coming, None
            data = await self.c.fetched(f)
            self.file = File(f['name'], f['url'], data, f['size'])
            self.got = self.file.page()
            self.page = self.file.number
            return
        await self.look(whole)
        # A question that has to be answered first, about cookies say, hides everything else: show that.
        if not whole and thin(self.got):
            await self.look(True)
        self.page = int.from_bytes(os.urandom(4), 'little') | 1
        self.seen[self.page] = (self.got['url'], whole, [(f['kind'], f['hint']) for f in self.got['fields']])
        while len(self.seen) > 30:
            del self.seen[next(iter(self.seen))]

    async def look(self, whole):
        with open(os.path.join(HERE, 'page.js')) as f:
            script = f.read()
        for _ in range(3):
            try:
                self.got = json.loads(await self.run('(' + script[script.index('(whole)'):] + ')(' + ('true' if whole else 'false') + ')'))
                break
            except RuntimeError as e:
                err = e
                await asyncio.sleep(0.5)
        else:
            raise Trouble("That page can't be read")
        if self.got['url'].startswith('chrome'):
            raise Trouble("That page wouldn't open")

    async def fill(self, values, press):
        """Puts what was typed into the page's own boxes, and presses one of its buttons, or Enter."""
        loads, moves = self.loads, self.moves
        self.coming = None
        ok = await self.run('''((values, press) => {
            const f = (window.__pocket || {}).fields;
            if (!f) return false;
            for (const [n, v] of values) {
                const el = f[n]; if (!el) continue;
                if (el.tagName === 'SELECT') el.selectedIndex = +v;
                else if (el.type === 'checkbox' || el.type === 'radio') { if (el.checked !== (v === '1')) el.click(); continue; }
                else { const p = el.tagName === 'TEXTAREA' ? HTMLTextAreaElement : HTMLInputElement; Object.getOwnPropertyDescriptor(p.prototype, 'value').set.call(el, v); }
                el.dispatchEvent(new Event('input', {bubbles: true})); el.dispatchEvent(new Event('change', {bubbles: true}));
            }
            const el = f[press]; if (!el) return false;
            if (el.tagName === 'BUTTON' || /^(submit|button|reset|image)$/.test(el.type) || el.getAttribute('role') === 'button') { setTimeout(() => el.click(), 0); return true; }
            el.focus();
            return 'enter';
        })(%s, %d)''' % (json.dumps(values), press))
        if not ok:
            raise Trouble('That page has changed. Open it again')
        if ok == 'enter':
            for t in ('keyDown', 'keyUp'):
                await self.do('Input.dispatchKeyEvent', type=t, key='Enter', code='Enter', windowsVirtualKeyCode=13, **({'text': '\r'} if t == 'keyDown' else {}))
        for _ in range(12):             # it may go somewhere
            await asyncio.sleep(0.1)
            if self.moves > moves or self.coming:
                break
        if self.coming:
            return
        await self.settle(loads if self.moves > moves else loads - 1)

    async def picture(self, n):
        """As the browser draws it, whatever kind it is, in the screen's four greys."""
        r = await self.run('''(async n => {
            const el = ((window.__pocket || {}).pics || [])[n]; if (!el || !el.isConnected) return null;
            el.scrollIntoView({block: 'center', behavior: 'instant'});
            for (let i = 0; i < 20 && !(el.complete && el.naturalWidth); i++) await new Promise(f => setTimeout(f, 100));
            if (!el.naturalWidth) return null;
            const over = [...document.querySelectorAll('body *')].filter(x => { const p = getComputedStyle(x).position; return (p === 'fixed' || p === 'sticky') && !x.contains(el) && x.style.visibility !== 'hidden'; });
            for (const x of over) x.style.setProperty('visibility', 'hidden', 'important');
            await new Promise(f => requestAnimationFrame(() => setTimeout(f, 0)));
            const b = el.getBoundingClientRect();
            return [b.left + scrollX, b.top + scrollY, b.width, b.height];
        })(%d)''' % n, wait=True)
        if not r or r[2] < 30 or r[3] < 20:
            return None
        x, y, w, h = r
        scale = min(1, PIC_W / w, PIC_H / h)
        shot = await self.do('Page.captureScreenshot', format='png', captureBeyondViewport=True, clip={'x': x, 'y': y, 'width': w, 'height': h, 'scale': scale})
        return grey(base64.b64decode(shot['data']))


def dosName(name, used, folder=False):
    """A name that DOS can have, and that isn't in use."""
    name = unicodedata.normalize('NFKD', name.replace('\\', '/').rsplit('/', 1)[-1]).upper()
    first, dot, last = name.rpartition('.') if not folder else (name.rpartition('.')[0] or name, '', '')
    if not dot and not folder:
        first, last = name, ''
    ok = lambda s, n: re.sub(r'[^A-Z0-9_-]', '', s.replace(' ', '_'))[:n]
    first, last = ok(first, 8) or 'FILE', ok(last, 3)
    if re.fullmatch(r'CON|PRN|AUX|NUL|CLOCK|(COM|LPT)\d', first):
        first = '_' + first[:7]
    if last == 'KPW':
        last = 'KP_'
    base, n = first, 1
    while (full := first + ('.' + last if last else '')) in used:
        first = f"{base[:7 - len(str(n))]}~{n}"
        n += 1
    used.add(full)
    return full


def howBig(n):
    return '1 byte' if n == 1 else f'{n} bytes' if n < 1024 else f'{(n + 1023) // 1024} KB' if n < 10 << 20 else f'{n >> 20} MB'


class File:
    """Something that isn't a page: what's said about it, and what can be put on the Psion's card. A zip is opened."""
    def __init__(self, name, url, data, size):
        self.number = int.from_bytes(os.urandom(4), 'little') | 1
        self.name, self.url, self.data, self.size = name, url, data, size
        used = set()
        self.dos = dosName(name, used)
        self.inside, self.odd = [], 0           # a zip's: their names for DOS and in full, and how big they are
        self.zip = None
        if data and data[:2] == b'PK':
            try:
                self.zip = zipfile.ZipFile(io.BytesIO(data))
                for i in self.zip.infolist():
                    if i.is_dir() or i.filename.startswith('__MACOSX/'):
                        continue
                    if i.file_size > FILE_MOST or i.flag_bits & 1 or len(self.inside) >= 200:
                        self.odd += 1
                    else:
                        self.inside.append((dosName(i.filename, used), i.filename, i))
            except (zipfile.BadZipFile, ValueError, NotImplementedError):
                self.zip, self.inside = None, []
        self.folder = dosName(name, set(), True)

    def page(self):
        links, body = [], ['\x011' + self.name]

        def link(what, words):
            links.append(f'pocketfile:{self.number}/{what}')
            n = len(links) - 1
            return '\x02' + ''.join(chr(48 + (n >> s & 63)) for s in (12, 6, 0)) + words + '\x03'
        if self.data is None:
            body.append(f'\x01pThis is a file, and it\u2019s too big to fetch for a Psion ({howBig(self.size)}).')
        else:
            n = len(self.data)
            time = lambda n: 'about a second' if n < 16500 else f'about {round(n / 11000)} seconds' if n < 660000 else f'about {n / 660000:.1f} minutes'
            body.append(f'\x01pThis is a file, of {howBig(n)}.')
            total = sum(i.file_size for _, _, i in self.inside)
            if self.inside and total <= ALL_MOST:
                body.append('\x01p' + link('all', f'Put what\u2019s in it on the card, in a folder called {self.folder}') + f' ({len(self.inside)} file{"s" * (len(self.inside) > 1)}, {howBig(total)}, {time(total)})')
            if n <= FILE_MOST:
                body.append('\x01p' + link('it', f'Put {"the zip itself" if self.inside else "it"} on the card') + f', as {self.dos} ({time(n)})')
            else:
                body.append('\x01pIt\u2019s too big to put on the card whole: the most is 1 MB.')
            if self.inside:
                body.append('\x012What\u2019s in it')
                body += ['\x01A' + link(k, dos) + f'  {howBig(i.file_size)}' + (f'  ({full})' if full.upper() != dos else '') for k, (dos, full, i) in enumerate(self.inside)]
            if self.odd:
                body.append(f'\x01pAnother {self.odd} can\u2019t be sent: they\u2019re too big, or locked with a password.')
        clean = lambda s: re.sub(r'[\x00\x08-\x09\x0b-\x1f]', '', s)
        return {'title': clean(self.name), 'url': self.url, 'links': links, 'fields': [], 'pics': [], 'body': clean('\n'.join(body))}

    def wanted(self, what):
        """What to send: its folder, name and contents, one at a time."""
        if what == 'it' and self.data is not None and len(self.data) <= FILE_MOST:
            yield 1, '', self.dos, self.data
            return
        some = self.inside if what == 'all' else self.inside[int(what):int(what) + 1] if what.isdigit() else []
        if not some:
            raise Trouble('That file has gone. Open the page again')
        for dos, _, i in some:
            try:
                with self.zip.open(i) as f:
                    data = f.read(FILE_MOST + 1)
            except (zipfile.BadZipFile, zlib.error, RuntimeError, NotImplementedError, EOFError):
                raise Trouble(f'{dos} is damaged in the zip')
            if len(data) > FILE_MOST:
                raise Trouble(f'{dos} is too big')
            yield len(some), self.folder if what == 'all' else '', dos, data


def grey(png):
    from PIL import Image, ImageOps
    im = Image.open(io.BytesIO(png)).convert('RGB').convert('L')
    im.thumbnail((PIC_W, PIC_H))
    if im.width * im.height < 600:
        return None
    im = ImageOps.autocontrast(im, cutoff=1)
    # Spreading what's left over from each dot to those round it, but not all of it: it's crisper, and packs smaller.
    w, h = im.size
    left = [0] * (w + 2)
    out = bytearray()
    dots = im.tobytes()
    for y in range(h):
        nxt, carry, row = [0] * (w + 2), 0, bytearray((w + 3) // 4)
        for x in range(w):
            v = 255 - dots[y * w + x] + (left[x + 1] + carry) // 16
            q = 0 if v < 43 else 1 if v < 128 else 2 if v < 213 else 3
            e = (v - q * 85) * 7 // 8
            carry = e * 7
            nxt[x] += e * 3; nxt[x + 1] += e * 5; nxt[x + 2] += e
            row[x >> 2] |= q << (x & 3) * 2
        left = nxt
        out += row
    return w, h, bytes(out)


# ------------------------------------------------------------ what's sent

HAS = set(range(32, 127)) | set(range(160, 256)) | {0x2013, 0x2014, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2026, 0x20AC}
INSTEAD = {'\u2010': '-', '\u2011': '-', '\u2012': '\u2013', '\u2015': '\u2014', '\u2212': '-', '\u2032': "'", '\u2033': '"', '\u2190': '<-', '\u2192': '->', '\u2191': '^', '\u2193': 'v', '\u21d2': '=>',
           '\u25ba': '>', '\u25b6': '>', '\u25b8': '>', '\u203a': '>', '\u2039': '<', '\u00a0': '\u00a0', '\u2009': ' ', '\u200a': ' ', '\u202f': '\u00a0', '\u2002': ' ', '\u2003': ' ', '\u2713': '*', '\u2714': '*', '\u2605': '*', '\u2606': '*',
           '\u00d7': '\u00d7', '\u2264': '<=', '\u2265': '>=', '\u2260': '!=', '\u2248': '~', '\u25cf': '\u2022', '\u25aa': '\u2022', '\u00b7': '\u00b7', '\u201a': ',', '\u201e': '"', '\u2044': '/', '\u0131': 'i', '\u0141': 'L', '\u0142': 'l',
           '\u0152': 'OE', '\u0153': 'oe', '\u0110': 'D', '\u0111': 'd', '\u20bf': 'BTC', '\u2030': '0/00'}
MARKS = set('\n\x01\x02\x03\x04\x05\x06\x07')


def letters(s):
    """In letters that the Psion has, or as near as can be."""
    out = []
    for c in s:
        if ord(c) in HAS or c in MARKS:
            out.append(c)
        elif c in INSTEAD:
            out.append(INSTEAD[c])
        else:
            near = ''.join(x for x in unicodedata.normalize('NFKD', c) if ord(x) in HAS)
            if near:
                out.append(near)
            elif unicodedata.category(c)[0] in 'LN':
                out.append('\u25a1')
    return ''.join(out)


def split(body):
    """A long page's parts, each ending where a paragraph does."""
    parts, at = [], 0
    while len(body) - at > PART * 1.25:
        cut = body.rfind('\n', at + PART // 2, at + PART)
        cut = cut if cut > 0 else at + PART
        parts.append(body[at:cut])
        at = cut + 1 if body[cut] == '\n' else cut
    return parts + [body[at:]]


CODE = re.compile('([\x02\x06\x07])(...)', re.S)


def pack(got, page, part):
    """The message for one part of a page, and which of its pictures are in it."""
    parts = split(letters(got['body']))
    part = max(1, min(part, len(parts)))
    used = {'\x02': [], '\x06': [], '\x07': []}

    def renumber(m):
        a, n = m.group(2), 0
        for c in a:
            n = n << 6 | (ord(c) - 48 & 63)
        l = used[m.group(1)]
        if m.group(1) == '\x02' and n in l:
            i = l.index(n)
        else:
            i = len(l)
            l.append(n)
        return m.group(1) + ''.join(chr(48 + (i >> s & 63)) for s in (12, 6, 0))
    body = CODE.sub(renumber, parts[part - 1])
    links = [got['links'][n] for n in used['\x02']]
    base = got['url'].split('#pocketpart=')[0]
    for n, words in ((part - 1, 'The part before this'), (part + 1, f'More of this page ({part} of {len(parts)})')):
        if 1 <= n <= len(parts):
            i = len(links)
            links.append(f'{base}#pocketpart={n}')
            say = '\x01p\x02' + ''.join(chr(48 + (i >> s & 63)) for s in (12, 6, 0)) + words + '\x03'
            body = say + '\n' + body if n < part else body + '\n' + say
    s = lambda t: letters(t.replace('\0', ' ')).encode()[:2000] + b'\0'
    u = lambda t: re.sub(r'[^\x21-\x7e]', lambda m: urllib.parse.quote(m.group(0)), t).encode()[:1500] + b'\0'
    out = bytearray(struct.pack('<I', page)) + s(got['title'][:200] or base) + u(got['url'])
    out += struct.pack('<H', len(links)) + b''.join(u(l) for l in links)
    out += struct.pack('<H', len(used['\x06']))
    for n in used['\x06']:
        f = got['fields'][n]
        options = '\n'.join(letters(o.replace('\0', ' ').replace('\n', ' ')) for o in f.get('options', []))
        out += struct.pack('<H', n) + f['kind'].encode() + s(f['value']) + s(f.get('group') or f['hint']) + options.encode() + b'\0'
    out += struct.pack('<H', len(used['\x07']))
    for n in used['\x07']:
        p = got['pics'][n]
        k = min(1, PIC_W / max(1, p['w']), PIC_H / max(1, p['h']))
        out += struct.pack('<HH', round(p['w'] * k), round(p['h'] * k)) + s(p['alt'])
    return bytes(out) + body.encode(), used['\x07']


def deflate(b):
    z = zlib.compressobj(9, zlib.DEFLATED, -15)
    return struct.pack('<II', len(b), zlib.crc32(b)) + z.compress(b) + z.flush()


# ------------------------------------------------------------ talking to a Psion

TABLE = []
for i in range(256):
    c = i
    for _ in range(8):
        c = c >> 1 ^ 0x8408 if c & 1 else c >> 1
    TABLE.append(c)
HIDE = {0x7E, 0x7D, 0x11, 0x13, 0xFF}      # the last three mean things to some modems


def check(b):
    c = 0xFFFF
    for x in b:
        c = c >> 8 ^ TABLE[(c ^ x) & 255]
    return c ^ 0xFFFF


def frame(kind, request, index, data=b'', tunnel=None):
    b = struct.pack('<BBH', kind, request, index) + data
    if tunnel:
        b = b'C' + tunnel.seal(b)
    b += struct.pack('<H', check(b))
    out = bytearray(b'\x7e')
    for x in b:
        if x in HIDE:
            out += bytes((0x7D, x ^ 0x20))
        else:
            out.append(x)
    return bytes(out + b'\x7e')


class Psion:
    """One call. Everything is in small pieces, each with a check, and any that are damaged are sent again."""
    def __init__(self, server, reader, writer):
        self.server, self.reader, self.writer = server, reader, writer
        self.request, self.pieces, self.sent, self.had = -1, [], 0, 0
        self.more = asyncio.Event()
        self.job = None
        self.who = writer.get_extra_info('peername')[0]
        self.tunnel = self.start = None     # what it said first, and what came of that
        self.new = False                    # it's being paired
        self.id = None                      # which it is, once it's sure

    def say(self, kind, request, index, data=b''):
        self.writer.write(frame(kind, request, index, data, self.tunnel))

    def knock(self, request, start):
        """A Psion says who it is, and proves it. False to hang up."""
        if self.tunnel:
            if start == self.start:         # it didn't hear
                self.writer.write(frame(ord('n'), request, 0, self.tunnel.reply))
            return True
        key = self.server.settings.key(start[:8]) if len(start) == 56 else None
        try:
            if not key:
                raise InvalidTag
            self.tunnel = Tunnel(start, key)
        except InvalidTag:
            self.server.watch.fail(self.who)
            print(f"Someone at {self.who} isn't paired, or had the wrong code", flush=True)
            return False
        self.start, self.new = start, start[:8] == PAIRING
        if not self.new:
            self.id = start[:8].hex()
        self.writer.write(frame(ord('n'), request, 0, self.tunnel.reply))
        return True

    def sure(self):
        """The first thing that only the real one could have said has come."""
        s = self.server
        if self.new:
            if not s.settings.live_code():
                return False
            p = s.settings.pair(self.tunnel)
            self.id, self.new = p['id'], False
            print(f"Paired with {p['name']}, at {self.who}", flush=True)
        s.watch.fine(self.who)
        s.settings.seen(self.id, self.who)
        s.on_line[self] = self.id
        return True

    def add(self, kind, data):
        n = max(1, (len(data) + CHUNK - 1) // CHUNK)
        for i in range(n):
            self.pieces.append((kind | (0x80 if i < n - 1 else 0), data[i * CHUNK:(i + 1) * CHUNK]))
        self.more.set()

    async def send(self):
        while True:
            while self.sent >= len(self.pieces) or self.sent >= self.had + WINDOW:
                self.more.clear()
                await self.more.wait()
            kind, data = self.pieces[self.sent]
            self.say(kind, self.request, self.sent, data)
            self.sent += 1
            await self.writer.drain()

    async def talk(self):
        sender = asyncio.create_task(self.send())
        buffer = bytearray()
        began = time.time()
        try:
            while True:
                b = await asyncio.wait_for(self.reader.read(4096), QUIET if self in self.server.on_line else max(0.1, began + 40 - time.time()))
                if not b:
                    return
                buffer += b
                if self not in self.server.on_line and len(buffer) > (12000 if self.tunnel else 2000) and b'\x7e' not in buffer:
                    return
                if len(buffer) > 20000:
                    del buffer[:-10000]
                while (end := buffer.find(b'\x7e')) >= 0:
                    raw = bytes(buffer[:end])
                    del buffer[:end + 1]
                    if len(raw) < 6:
                        continue
                    out, hidden = bytearray(), False
                    for x in raw:
                        if x == 0x7D:
                            hidden = True
                        else:
                            out.append(x ^ 0x20 if hidden else x)
                            hidden = False
                    if len(out) < 6 or check(out[:-2]) != struct.unpack('<H', out[-2:])[0]:
                        continue
                    kind, request, index = struct.unpack('<BBH', out[:4])
                    if kind == ord('N'):
                        if not self.knock(request, bytes(out[4:-2])):
                            return
                        continue
                    if kind == ord('Q') and not self.tunnel and at_home(self.who):
                        self.writer.write(frame(ord('E'), request, 0, b'This needs the newer version of Pocket, and then pairing with the web server'))
                        await self.writer.drain()
                        return
                    if kind != ord('C') or not self.tunnel:
                        continue
                    out = self.tunnel.open(bytes(out[1:-2]))
                    if not out or len(out) < 4:
                        continue
                    if self not in self.server.on_line and not self.sure():
                        return
                    out += b'..'
                    kind, request, index = struct.unpack('<BBH', out[:4])
                    if kind == ord('X'):
                        return
                    if kind == ord('M') and not self.job:      # it's Link on the Psion, which is after files: say what this is
                        self.say(ord('M'), 0, 0, b'w' + socket.gethostname().encode()[:40])
                        self.say(ord('a'), 0, 1)
                        await self.writer.drain()
                        await asyncio.sleep(3)
                        return
                    if kind == ord('Q'):
                        if request == self.request:     # it wasn't sure that we'd heard
                            self.sent = self.had
                            self.say(ord('H'), request, 0)
                            self.more.set()
                            continue
                        if self.job:
                            self.job.cancel()
                        self.request, self.pieces, self.sent, self.had = request, [], 0, 0
                        self.job = asyncio.create_task(self.answer(out[4:-2]))
                    elif request == self.request and index <= len(self.pieces):
                        self.had = max(self.had, index)
                        if kind == ord('R'):
                            self.sent = min(self.sent, index)
                            self.say(ord('H'), self.request, 0)        # still here
                        self.more.set()
        except (asyncio.TimeoutError, ConnectionError):
            pass
        finally:
            sender.cancel()
            if self.job:
                self.job.cancel()
            self.server.on_line.pop(self, None)
            self.writer.close()

    async def mail(self, what, raw):
        """Email: what's asked for, and what came after that line."""
        s, p = self.server, what.split(' ')
        m, me = s.mail, self.id
        loop, stop = asyncio.get_running_loop(), threading.Event()

        def tell(kind, data):                   # from the thread that does the work
            if stop.is_set():
                raise InterruptedError
            loop.call_soon_threadsafe(self.add, ord(kind), letters(data).encode()[:200] if isinstance(data, str) else data)

        async def work(f, *a):
            job = loop.run_in_executor(None, f, *a)
            try:
                return await asyncio.shield(job)
            finally:
                stop.set()
        if what.startswith('MU ') and len(p) == 3:
            m.upload(me, p[1], int(p[2]), raw)
        elif p[0] == 'ML':
            for a in m.of(me):
                self.add(ord('A'), b'\0'.join(x.encode() for x in (a['id'], a['address'], a['name'], a.get('sign', ''))) + b'\0')
        elif p[0] == 'MS' and len(p) == 3:
            async with s.mailing.setdefault(me, asyncio.Lock()):
                offset = round((int(p[2]) - time.time()) / 900) * 900
                await work(m.sync, me, p[1], mail.Work(tell, deflate, pack, letters, stop, FILE_MOST, offset if abs(offset) < 90000 else 0))
        elif p[0] == 'MF' and len(p) == 2:
            a = m.account(me, p[1])

            def look():
                try:
                    i = mail.imap(a)
                    try:
                        return mail.folders(i)
                    finally:
                        i.logout()
                except mail.Trouble:
                    raise
                except Exception as e:
                    raise mail.Trouble(mail.plainly(e, a['imap'][0]))
            self.add(ord('L'), '\n'.join(n for n, _ in await work(look) if not re.search(r'[\x00-\x1f]', n))[:20000].encode())
        elif p[0] in ('MG', 'MP') and len(p) == 5:
            folder = raw.decode('utf-8', 'replace')
            self.add(ord('S'), b'Getting it from the mail server')
            files = await work(mail.Work(tell, deflate, pack, letters, stop, FILE_MOST, 0).one, m.account(me, p[1]), folder, int(p[2]), int(p[3]))
            if int(p[4]) >= len(files):
                raise Trouble("That isn't there any more")
            name, size, picture, data, _ = files[int(p[4])]
            if p[0] == 'MP':
                try:
                    w, h, dots = await loop.run_in_executor(None, grey, data)
                except Exception:
                    raise Trouble("That picture can't be shown")
                got = {'title': name, 'url': 'mail:', 'links': [], 'fields': [], 'pics': [{'w': w, 'h': h, 'alt': name}], 'body': '\x01p\x07000'}
                self.add(ord('P'), deflate(pack(got, 0, 1)[0]))
                self.add(ord('I'), struct.pack('<HHH', 0, w, h) + deflate(dots))
            else:
                if size > FILE_MOST:
                    raise Trouble("It's too big for the card")
                self.add(ord('F'), struct.pack('<IIHH', len(data), zlib.crc32(data), 0, 1) + dosName(name, set()).encode() + b'\0\0' + letters(name).encode()[:120] + b'\0')
                for at in range(0, len(data), BLOCK):
                    self.add(ord('B'), deflate(data[at:at + BLOCK]))
        else:
            raise Trouble("The web server doesn't understand that")
        self.add(ord('D'), b'')

    async def answer(self, asked):
        say = lambda s: self.add(ord('S'), letters(s).encode()[:200])
        if not re.match(rb'[^\n]*\n[^\n]*\n[^\n]*\nMU ', asked):
            say('')
        try:
            text = asked.decode('utf-8', 'replace')
            lines = text.split('\n')
            if len(lines) < 4 or lines[0] != 'POCKET1':
                raise Trouble('The Psion and the web server are different versions')
            wants, what = lines[2], lines[3]
            settings = self.server.settings
            if what == 'H':                 # just to see that it's all right
                self.add(ord('D'), b'')
                return
            if re.match(r'M[A-Z]\b', what):
                await self.mail(what, asked.split(b'\n', 4)[4] if asked.count(b'\n') > 3 else b'')
                return
            if not settings['pictures']:
                wants = wants.replace('p', '')
            tab = await self.server.tab(self.id)
            async with tab.lock:
                tab.used = time.time()
                part = 1
                if m := re.fullmatch(r'O pocketfile:(\d+)/(\w+)', what):
                    if not tab.file or tab.file.number != int(m.group(1)):
                        raise Trouble('That file has gone. Open the page again')
                    if not settings['files']:
                        raise Trouble("The web server isn't set to send files")
                    if 'd' not in wants:
                        raise Trouble("This version of Pocket can't save files: there's a newer one")
                    for n, (count, folder, name, data) in enumerate(tab.file.wanted(m.group(2))):
                        self.add(ord('F'), struct.pack('<IIHH', len(data), zlib.crc32(data), n, count) + name.encode() + b'\0' + folder.encode() + b'\0')
                        for at in range(0, len(data), BLOCK):
                            self.add(ord('B'), deflate(data[at:at + BLOCK]))
                        await asyncio.sleep(0)
                    self.add(ord('D'), b'')
                    return
                ours = None             # what was found, if that's what it was
                if what.startswith('O '):
                    url, part = self.server.address(what[2:])
                    if words := search.words_in(url):
                        if not (part and tab.found and tab.found['url'] == url):
                            tab.found = await self.server.finder.find(*words, lambda u, frog: tab.look_at(u, frog, 'w' in wants), say)
                            if not tab.found:
                                raise Trouble("There's nowhere to look: see the server's settings page")
                        ours = tab.found
                        if not ours['url'].startswith(search.FINDING):
                            tab.found = None
                    elif joke := hopeless(url, self.server.settings):
                        self.add(ord('P'), deflate(pack(joke, 0, 1)[0]))
                        self.add(ord('D'), b'')
                        return
                    else:
                        await tab.open()
                        if not (part and tab.got and tab.got['url'].split('#')[0] == url.split('#')[0]):
                            say('Opening ' + urllib.parse.urlsplit(url).netloc)
                            await tab.go(url, not what[2:].strip().lower().startswith('http') or urllib.parse.urlsplit(url).hostname in OLD_ONLY)
                            say('Reading it')
                            await tab.read('w' in wants)
                elif what.startswith('F '):
                    page, press = map(int, what[2:].split())
                    await tab.open()
                    if page != tab.page:
                        if page not in tab.seen:
                            raise Trouble('That page has gone. Open it again')
                        url, whole, boxes = tab.seen[page]
                        say('Opening it again')
                        await tab.go(url)
                        await tab.read(whole)
                        if tab.seen[tab.page][2] != boxes:
                            raise Trouble('That page has changed. Open it again')
                    say('Sending it')
                    values = [(int(a), b) for a, _, b in (l.partition('=') for l in lines[4:] if l)]
                    await tab.fill(values, press)
                    say('Reading it')
                    await tab.read('w' in wants)
                else:
                    raise Trouble("The web server doesn't understand that")
                # Nothing but a program that draws for itself, with not a word to send.
                g = ours or tab.got
                if ours:
                    pass
                elif r := refused(g):
                    g = r
                elif thin(g) and not g['url'].endswith('#pocketanyway'):
                    g = wish(g['url'], g['title'] or 'That', 'There\u2019s nothing on that page but moving parts: no words that I could find to send you.')
                data, pics = pack(g, tab.page, part or 1)
                self.add(ord('P'), deflate(data))
                self.server.opened += 1
                total = 0
                if 'p' in wants:
                    for i, n in enumerate(pics[:PIC_MOST]):
                        try:
                            p = await tab.picture(n)
                        except (RuntimeError, OSError):
                            continue
                        if p:
                            z = struct.pack('<HHH', i, p[0], p[1]) + deflate(p[2])
                            total += len(z)
                            if total > PIC_BYTES:
                                break
                            self.add(ord('I'), z)
                self.add(ord('D'), b'')
        except (Trouble, mail.Trouble) as e:
            self.add(ord('E'), letters(str(e)).encode()[:200])
        except InterruptedError:
            pass
        except asyncio.CancelledError:
            raise
        except Exception as e:
            print('Trouble:', type(e).__name__, e, file=sys.stderr, flush=True)
            self.add(ord('E'), b"Something went wrong on the web server")


class Server:
    def __init__(self, options):
        self.options = options
        self.settings, self.watch = Settings(options.data), Watch()
        self.finder = search.Finder(self.settings)
        self.fence = Fence((options.port, options.settings_port))
        self.chromium = Chromium(options.browser, os.path.join(options.data, 'chromium'), options.browser_option, self.fence)
        self.tabs, self.on_line, self.calls = {}, {}, {}
        self.mail, self.mailing = mail.Mail(options.data), {}
        self.began, self.opened = time.time(), 0

    def jar(self, ident):
        return os.path.join(self.options.data, 'cookies-' + ident + '.json')

    async def tab(self, ident):
        if ident not in self.tabs:
            if len(self.tabs) >= TABS:      # whoever's been quiet for longest makes way
                old = min((k for k, t in self.tabs.items() if not t.lock.locked()), key=lambda k: self.tabs[k].used, default=None)
                if not old:
                    raise Trouble('The web server has its hands full. Try again in a minute')
                await self.tabs.pop(old).close()
            self.tabs[ident] = Tab(self.chromium, self.jar(ident), lambda: self.settings['home'])
        return self.tabs[ident]

    def hang_up(self, ident):
        for p, i in list(self.on_line.items()):
            if i == ident:
                p.writer.close()

    def home_only(self):
        for p in list(self.on_line):
            if not at_home(p.who):
                p.writer.close()

    def forget(self, ident):
        """Everything of a Psion's that's been removed."""
        self.mail.forget(ident)
        async def gone(tab):
            if tab:
                await tab.close()
            try:
                os.remove(self.jar(ident))
            except OSError:
                pass
        self.going = asyncio.ensure_future(gone(self.tabs.pop(ident, None)))

    async def try_searches(self):
        """Asks everywhere something, to see how they're doing."""
        tab = Tab(self.chromium, self.jar('try'), lambda: False)
        try:
            await self.finder.try_all(lambda u, frog: tab.look_at(u, frog, False))
        finally:
            await tab.close()
            if os.path.exists(self.jar('try')):
                os.remove(self.jar('try'))

    def address(self, s):
        """A page's address, or a search if it isn't one; and which part of it, or None for one that's to be opened afresh."""
        s = s.strip()
        s, _, part = s.partition('#pocketpart=')
        part = int(part) if part.isdigit() else None
        if not s:
            raise Trouble("There's nothing to open")
        if s.startswith(search.FINDING):
            return s, part
        if not re.match(r'https?://', s, re.I):
            if re.match(r'[a-z][a-z0-9+.-]*:(?!\d)', s, re.I):
                raise Trouble('Only web pages can be opened')
            host = re.split(r'[/?#]', s)[0]
            if ' ' in s or not re.fullmatch(r'([^\s.]+\.)+[^\s.:]{2,}(:\d+)?|\d+\.\d+\.\d+\.\d+(:\d+)?', host):
                return search.for_words('', s), part
            # Things at home seldom have the secure kind.
            s = ('http://' if re.match(r'(10|192\.168|172\.(1[6-9]|2\d|3[01]))\.', host) or host.split(':')[0].endswith(('.local', '.lan', '.home.arpa')) else 'https://') + s
        # What FrogFind has found, itself: we can show more of it than FrogFind's own version would.
        u = urllib.parse.urlsplit(s)
        if u.hostname in OLD_ONLY and u.path == '/read.php':
            found = urllib.parse.parse_qs(u.query).get('a', [''])[0]
            if re.match(r'https?://', found, re.I):
                s = found
        return s, part

    async def call(self, reader, writer):
        who = (writer.get_extra_info('peername') or ['0.0.0.0'])[0]
        n = self.calls.get(who, 0)
        # Nothing's said to anyone who isn't wanted, or who has too much going on.
        if not (self.settings['internet'] or at_home(who)) or self.watch.out(who) or n >= 6 or sum(self.calls.values()) >= 60:
            writer.close()
            return
        self.calls[who] = n + 1
        try:
            await Psion(self, reader, writer).talk()
        finally:
            self.calls[who] -= 1
            if not self.calls[who]:
                del self.calls[who]

    async def control(self, reader, writer):
        """What the installer asks for, by way of a file that only root and this can open."""
        try:
            what, _, more = (await reader.readline()).decode().strip().partition(' ')
            if what == 'pair':
                self.watch.wrong.clear()             # whoever wants it may have been kept out for asking without
                r = self.settings.new_code(more)
            elif what == 'password':
                r = await asyncio.get_running_loop().run_in_executor(None, self.settings.new_password)
            elif what == 'state':
                r = f"{len(self.settings['psions'])} {1 if self.settings['password'] else 0}"
            elif what == 'searxng':     # where it's been put, or nothing if it's been taken off
                try:
                    self.settings.all['searxng'] = await asyncio.to_thread(search.try_searxng, more) if more else ''
                    self.settings.save()
                    self.finder.changed()
                    r = 'The web server looks there first now' if more else 'The web server knows'
                except search.Wrong as x:
                    r = f'! SearXNG {x}'
            elif what == 'try':
                tab = Tab(self.chromium, self.jar('try'), lambda: True)
                try:
                    url, part = self.address(more)
                    await tab.open()
                    await tab.go(url)
                    await tab.read(False)
                    r = f"It works: it opened \u201c{tab.got['title']}\u201d, which is {len(deflate(pack(tab.got, tab.page, 1)[0]))} bytes for the Psion"
                except (Trouble, RuntimeError) as e:
                    r = f'! {e}'
                finally:
                    await tab.close()
                    if os.path.exists(self.jar('try')):
                        os.remove(self.jar('try'))
            else:
                r = '! What?'
            writer.write(r.encode() + b'\n')
            await writer.drain()
        except (OSError, UnicodeError, ValueError):
            pass
        finally:
            writer.close()

    async def tidy(self):
        while True:
            await asyncio.sleep(30)
            for who, t in list(self.tabs.items()):
                if time.time() - t.used > QUIET and not t.lock.locked():
                    del self.tabs[who]
                    await t.close()
            if not self.tabs and self.chromium.process and not self.chromium.starting.locked():
                await self.chromium.stop()          # it needn't sit there

    async def run(self):
        o = self.options
        await self.fence.start()
        s = [await asyncio.start_server(self.call, o.listen or None, o.port)]
        if o.settings_port:
            s.append(await asyncio.start_server(Page(self).call, o.listen or None, o.settings_port))
        way = os.path.join(o.data, 'control')
        if os.path.exists(way):
            os.remove(way)
        s.append(await asyncio.start_unix_server(self.control, way))
        os.chmod(way, 0o600)
        print(f"Ready for Psions on port {o.port}: {len(self.settings['psions'])} paired. Settings are on port {o.settings_port}", flush=True)
        stop = asyncio.Event()
        for n in (signal.SIGTERM, signal.SIGINT):
            asyncio.get_running_loop().add_signal_handler(n, stop.set)
        tidy = asyncio.create_task(self.tidy())
        await stop.wait()
        tidy.cancel()
        for x in s:
            x.close()
        for t in self.tabs.values():        # which keeps their cookies
            await t.close()
        await self.chromium.stop()


async def ask(o, what):
    """Has the one that's running here do something."""
    try:
        reader, writer = await asyncio.open_unix_connection(os.path.join(o.data, 'control'))
    except OSError:
        print("The web server isn't running, or this isn't root", file=sys.stderr)
        return 1
    writer.write(what.encode() + b'\n')
    r = (await reader.read()).decode().strip()
    print(r.lstrip('! '))
    return 1 if not r or r.startswith('!') else 0


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument('--port', type=int, default=7755)
    p.add_argument('--settings-port', type=int, default=SETTINGS_PORT, help='for the settings page, or 0 for none')
    p.add_argument('--listen', default='', help='only on this address')
    p.add_argument('--browser', default=shutil.which('chromium') or 'chromium')
    p.add_argument('--browser-option', action='append', default=[], help='something more to start it with')
    p.add_argument('--data', default=os.environ.get('STATE_DIRECTORY') or os.path.expanduser('~/.local/share/pocketweb'))
    p.add_argument('--ask', nargs='+', metavar='WHAT', help='have the one that is running here do something: pair [NAME], password, state, searxng ADDRESS, or try ADDRESS')
    o = p.parse_args()
    if o.ask:
        sys.exit(asyncio.run(ask(o, ' '.join(o.ask))))
    os.umask(0o077)
    os.makedirs(o.data, exist_ok=True)
    asyncio.run(Server(o).run())


if __name__ == '__main__':
    main()
