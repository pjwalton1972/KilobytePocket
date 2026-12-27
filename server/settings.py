# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
"""The settings page: http://this-machine:7756, from the network that it's on and nowhere else, with a password."""
import asyncio, html, ipaddress, re, secrets, socket, time, urllib.parse
from secure import at_home
import mail
import search as looking

e = lambda s: html.escape(str(s), quote=True)
STAYS = 12 * 3600
SEARCHES = [('', "Whichever's best"), ('searxng', 'SearXNG, if you have your own'), ('brave', 'Brave Search (needs a key)'), ('frog', 'FrogFind'), ('marginalia', 'Marginalia, for small and older websites (needs a key)'), ('wikipedia', 'Wikipedia'), ('wiby', 'Wiby, for old-fashioned websites')]
LOOK = '''
:root{color-scheme:light dark;--back:#f3f4ee;--box:#fff;--ink:#1d211b;--soft:#5e6658;--line:#d5d9cc;--do:#3f6b35;--on:#fff;--bad:#a5341f}
@media(prefers-color-scheme:dark){:root{--back:#161915;--box:#20241e;--ink:#e8ebe3;--soft:#a2aa9a;--line:#383e34;--do:#8fc07f;--on:#10160e;--bad:#f09a86}}
*{box-sizing:border-box}body{margin:0;background:var(--back);color:var(--ink);font:16px/1.5 system-ui,sans-serif}
main{max-width:44rem;margin:0 auto;padding:1.25rem 1rem 4rem}h1{font-size:1.35rem;margin:.25rem 0 1rem}h2{font-size:1.05rem;margin:0 0 .75rem}
section{background:var(--box);border:1px solid var(--line);border-radius:.6rem;padding:1.1rem;margin:0 0 1rem}p{margin:0 0 .75rem}small,.soft{color:var(--soft);font-size:.9rem}
input[type=text],input[type=password],select,textarea{width:100%;font:inherit;padding:.55rem .6rem;border:1px solid var(--line);border-radius:.4rem;background:var(--back);color:var(--ink)}
textarea{min-height:8rem;font-family:ui-monospace,monospace;font-size:.9rem}label{display:block;margin:0 0 .8rem}label.tick{display:flex;gap:.6rem;align-items:flex-start}label.tick input{width:1.15rem;height:1.15rem;margin:.2rem 0 0;flex:none}
button{font:inherit;padding:.5rem 1rem;border-radius:.4rem;border:1px solid var(--line);background:transparent;color:var(--ink);cursor:pointer;min-height:2.6rem}button.do{background:var(--do);border-color:var(--do);color:var(--on)}button.bad,summary.bad{color:var(--bad)}
:focus-visible{outline:2px solid var(--do);outline-offset:2px}
.psion{border-top:1px solid var(--line);padding:.9rem 0}.psion:first-of-type{border-top:0;padding-top:0}.row{display:flex;flex-wrap:wrap;gap:.5rem;align-items:center}.row input{flex:1 1 10rem;width:auto}
form.in,details.in{display:inline-block;vertical-align:top;margin-right:.5rem}summary{list-style:none;padding:.5rem 1rem;border:1px solid var(--line);border-radius:.4rem;min-height:2.6rem;cursor:pointer}details[open]>summary{display:none}.code{font:600 2rem/1.2 ui-monospace,monospace;letter-spacing:.04em;margin:.25rem 0 .75rem;overflow-wrap:anywhere}.said{border-color:var(--do)}.wrong{border-color:var(--bad)}
dl{display:grid;grid-template-columns:auto 1fr;gap:.25rem 1rem;margin:0}dt{color:var(--soft)}dd{margin:0;overflow-wrap:anywhere}'''


def ago(t):
    n = int(time.time() - t)
    return 'never' if not t else 'just now' if n < 90 else f'{n // 60} minutes ago' if n < 5400 else f'{(n + 1800) // 3600} hours ago' if n < 129600 else f'{(n + 43200) // 86400} days ago'


class Page:
    def __init__(self, server):
        self.server, self.settings, self.watch = server, server.settings, server.watch
        self.in_now = {}                # who's logged in: their cookie, what their forms have to say, and until when
        self.busy = asyncio.Lock()
        self.calls = 0
        self.showed = []                # SearXNG's own search engines, and which it's to ask
        self.half = {}                  # an account that couldn't be added, to be put right. (Not its password)

    # ------------------------------------------------ what it looks like

    def whole(self, title, body, fresh=0):
        return (f'<!DOCTYPE html><html lang="en"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">'
                + (f'<meta http-equiv="refresh" content="{fresh}">' if fresh else '') + f'<title>{e(title)}</title><style>{LOOK}</style></head><body><main>{body}</main></body></html>')

    def login(self, wrong=''):
        return self.whole('Pocket web server', f'''<h1>Pocket web server</h1>{f'<section class="wrong" role="alert">{e(wrong)}</section>' if wrong else ''}
<section><form method="post" action="/login"><label>Password<input type="password" name="password" autocomplete="current-password" autofocus required></label><button class="do">Log in</button></form></section>
<p class="soft">Forgotten it? On the server, as root: <code>sh /opt/pocketweb/install.sh password</code></p>''')

    def main(self, proof, said='', wrong=''):
        s, v = self.settings, self.server
        p = f'<input type="hidden" name="proof" value="{proof}">'
        tick = lambda name, words, more='', on=None: f'<label class="tick"><input type="checkbox" name="{name}"{" checked" if (s[name] if on is None else on) else ""}><span>{words}{f"<br><small>{more}</small>" if more else ""}</span></label>'
        code = s.live_code()
        if code:
            pairing = f'''<section class="said"><h2>Pair a Psion</h2><p>On the Psion: <b>Link</b>, then <b>Connections</b> and <b>Add another</b>. Put this server's address, and this code:</p>
<div class="code">{e(code[0])}</div><p class="soft">It works once, for {max(1, int(code[2] - time.time() + 59) // 60)} more minutes. Capitals and dashes don't matter.</p>
<form method="post" action="/cancel">{p}<button>Cancel</button></form></section>'''
        else:
            pairing = f'''<section><h2>Pair a Psion</h2><form method="post" action="/pair" class="row">{p}<input type="text" name="name" maxlength="40" placeholder="Whose is it?" aria-label="A name for it"><button class="do">Get a code</button></form></section>'''
        psions = ''.join(f'''<div class="psion"><form method="post" action="/rename" class="row">{p}<input type="hidden" name="id" value="{x['id']}"><input type="text" name="name" maxlength="40" value="{e(x['name'])}" aria-label="Its name"><button>Rename</button></form>
<p class="soft" style="margin:.5rem 0">{'<b>Paused.</b> ' if x.get('paused') else ''}Last here {ago(x['seen'])}{f", from {e(x['from'])}" if x['from'] else ''}</p>
<form class="in" method="post" action="/pause">{p}<input type="hidden" name="id" value="{x['id']}"><button>{'Let it in again' if x.get('paused') else 'Pause'}</button></form>
<details class="in"><summary class="bad">Remove</summary><form method="post" action="/remove">{p}<input type="hidden" name="id" value="{x['id']}"><button class="bad">Yes, and forget all of it</button></form></details></div>''' for x in s['psions']) or '<p class="soft">None yet. Nothing is answered until one is paired.</p>'
        email = ''.join(f'''<div class="psion"><b>{e(a['address'])}</b><p class="soft" style="margin:.25rem 0 .5rem">{f"Read by {e(next((x['name'] for x in s['psions'] if x['id'] == a['psion']), 'nobody'))}. " if len(s['psions']) > 1 else ''}From {e(a['imap'][0])}, sent by {e(a['smtp'][0])}{', whose home-made certificate is trusted' if a.get('imap_pin') or a.get('smtp_pin') else ''}</p>
<details class="in"><summary>Change</summary><form method="post" action="/mail-change">{p}<input type="hidden" name="id" value="{a['id']}"><label>Your name, as others see it<input type="text" name="name" maxlength="80" value="{e(a['name'])}"></label>
<label>What messages end with<textarea name="sign" maxlength="1000" style="min-height:4rem">{e(a.get('sign', ''))}</textarea></label><label>A new password<input type="password" name="password" autocomplete="off"><small>Empty keeps the one it has.</small></label><button class="do">Save</button></form></details>
<details class="in"><summary class="bad">Remove</summary><form method="post" action="/mail-remove">{p}<input type="hidden" name="id" value="{a['id']}"><button class="bad">Yes, and forget its password</button></form></details></div>''' for a in v.mail.all['accounts'])
        g = lambda k: e(self.half.get(k, ''))
        whose = ''.join(f'<option value="{x["id"]}"{" selected" if x["id"] == self.half.get("psion") else ""}>{e(x["name"])}</option>' for x in s['psions'])
        email += (f'''<details class="in"{' open' if self.half else ''}><summary>Add an account</summary><form method="post" action="/mail-add" autocomplete="off">{p}
<label>Email address<input type="text" name="address" inputmode="email" autocapitalize="off" value="{g('address')}" required></label>
<label>Password<input type="password" name="password" autocomplete="off" required><small>For Gmail, make an app password at <a href="https://myaccount.google.com/apppasswords" target="_blank" rel="noopener noreferrer">myaccount.google.com/apppasswords</a>. For Yahoo, make one under Account security. The usual one won't do for either.</small></label>
<label>Your name, as others see it<input type="text" name="name" maxlength="80" value="{g('name')}"></label>
{f'<label>Whose Psion reads it<select name="psion">{whose}</select></label>' if len(s['psions']) > 1 else ''}
<details{' open' if any(self.half.get(k) for k in ('user', 'imap', 'smtp', 'homemade')) else ''}><summary>For your own mail server</summary>
<label>User name, if it isn't the address<input type="text" name="user" autocapitalize="off" value="{g('user')}"></label>
<label>Where to read it (IMAP)<input type="text" name="imap" autocapitalize="off" placeholder="mail.example.com" value="{g('imap')}"><small>With :143 after it if it isn't on port 993. Empty tries the likely places.</small></label>
<label>Where to send from (SMTP)<input type="text" name="smtp" autocapitalize="off" placeholder="mail.example.com" value="{g('smtp')}"><small>With :587 after it if it isn't on port 465.</small></label>
<label class="tick"><input type="checkbox" name="homemade"{' checked' if self.half.get('homemade') else ''}><span>Its certificate is home-made<br><small>It's remembered now, and nothing's sent if it ever changes. Only on a network that you trust.</small></span></label></details>
<p style="margin-top:.8rem"><button class="do">Try it, and add it</button></p></form></details>''' if s['psions'] else '<p class="soft">Pair a Psion first, as each account belongs to one.</p>')
        search = '' if s['search'] == looking.FROG else s['search']
        out = self.watch.kept_out()
        f = self.server.finder

        def how(k):
            t, n, w = f.looks.get(k, (0, 0, ''))
            return ('It needs its address, above.' if k == 'searxng' else 'It needs a key, above.') if not looking.can(s, k) else '' if k in s['off'] else 'Not asked yet.' if not t else f'It {w}, {ago(t)}.' if w else f'It answered {ago(t)}.'
        some = lambda name, on, words, more, mark='': f'<label class="tick"><input type="checkbox" name="{e(name)}"{" checked" if on else ""}><span>{e(words)}<br><small>{e(more)}</small></span></label>{mark}'
        places = '<p>These are tried from the top until one answers. Untick any that you\'d rather not use.</p>' + ''.join(some(f'on_{k}', k not in s['off'], n, how(k), f'<input type="hidden" name="has_{k}" value="1">') for k, n in looking.ENGINES.items())
        if self.showed:
            places += '<p>SearXNG asks these for you:</p>' + ''.join(some(f'in_{x}', on, x, f.inside.get(x, '') if on else '', f'<input type="hidden" name="inside" value="{e(x)}">') for x, on in self.showed)
        places += f'<p><button formaction="/try">Try them all now</button> <small>Save first, if you\'ve changed anything.</small></p>'
        return self.whole('Pocket web server', f'''<h1>Pocket web server</h1>
{f'<section class="said" role="status">{e(said)}</section>' if said else ''}{f'<section class="wrong" role="alert">{e(wrong)}</section>' if wrong else ''}{pairing}
<section><h2>Psions that may use it</h2>{psions}</section>
<section><h2>Email</h2><p class="soft">This signs in to it, and the Psion never has the passwords. They're kept on this machine, where only root and this can read them, but not locked away: it needs them itself.</p>{email}</section>
<form method="post" action="/settings">{p}
<section><h2>Where from</h2>{tick('internet', 'Answer Psions that call from the internet', f"Then have your router forward port {v.options.port} to this machine. Only that one: this page stays at home. Without pairing, nobody gets anything.")}
{tick('home', 'Let Psions open pages on the home network', 'Such as a router or a printer. Pages on the web can\'t reach it either way.')}</section>
<section><h2>Looking for words</h2><label>Look for words with this first. If it doesn\'t answer, the others are tried<select name="search">{''.join(f'<option value="{e(u)}"{" selected" if u == search else ""}>{e(n)}</option>' for u, n in SEARCHES)}{'' if any(u == search for u, _ in SEARCHES) else f'<option value="{e(search)}" selected>{e(search)}</option>'}</select></label>
<label>Or somewhere else<input type="text" name="search2" placeholder="https://example.com/?q=%s" autocapitalize="off"><small>%s is where the words go.</small></label>
<label>Where SearXNG is, if you have your own<input type="text" name="searxng" autocomplete="off" autocapitalize="off" spellcheck="false" placeholder="http://127.0.0.1:8888" value="{e(s['searxng'])}"><small>It asks many search engines at once. To put it on this machine: sh /opt/pocketweb/searxng.sh</small></label>
<label>A key for Brave Search<input type="text" name="brave" autocomplete="off" autocapitalize="off" spellcheck="false" value="{e(s['brave'])}"><small>From <a href="https://brave.com/search/api/" target="_blank" rel="noopener noreferrer">brave.com/search/api</a>. Choose the Search plan, and set a limit there, so that it can't cost you anything you don't expect.</small></label>
<label>A key for Marginalia<input type="text" name="marginalia" autocomplete="off" autocapitalize="off" spellcheck="false" value="{e(s['marginalia'])}"><small>Ask for one, as <a href="https://about.marginalia-search.com/article/api" target="_blank" rel="noopener noreferrer">its own page</a> says.</small></label>
{places}{tick('keep', 'Remember what\'s been found for a day', 'So that looking again is quick.', not s['afresh'])}</section>
<section><h2>Pages</h2>{tick('pictures', 'Send pictures', 'Each Psion can turn them off for itself.')}{tick('files', 'Let Psions download files')}</section>
<section><h2>Websites that aren't worth trying</h2>{tick('heavy', 'Use the list that comes with it', 'YouTube and the like. They get a page that says so.')}
<label>And these<textarea name="blocked" spellcheck="false" autocapitalize="off" placeholder="example.com A thing that moves">{e(s['blocked'])}</textarea><small>One to a line. Words after it are what to call it. A dash in front takes one off the list that comes with it.</small></label></section>
<p><button class="do">Save</button></p></form>
<section><h2>How it's doing</h2><dl><dt>Running</dt><dd>since {time.strftime('%d %B, %H:%M', time.localtime(v.began))}</dd><dt>Pages opened</dt><dd>{v.opened}</dd><dt>On the line now</dt><dd>{len(v.on_line)}</dd><dt>Browser</dt><dd>{'running' if v.chromium.process else 'resting, until someone wants it'}</dd>
<dt>Kept out</dt><dd>{'<br>'.join(f'{e(w)}, after {n} wrong tries, until {time.strftime("%H:%M", time.localtime(u))}' for w, n, u in out[:20]) or 'nobody'}</dd></dl>{f'<form method="post" action="/forgive" style="margin-top:.8rem">{p}<button>Let them try again</button></form>' if out else ''}</section>
<section><h2>This page's password</h2><form method="post" action="/password">{p}<label>The one it has<input type="password" name="old" autocomplete="current-password" required></label><label>The new one<input type="password" name="new" autocomplete="new-password" minlength="8" required></label><button>Change it</button></form></section>
<form method="post" action="/logout">{p}<button>Log out</button></form>''')

    # ------------------------------------------------ what it does

    def act(self, path, form, cookie):
        """What to say about it, and whether that's bad."""
        s = self.settings
        g = lambda k: form.get(k, [''])[0]
        clean = lambda t: re.sub(r'[\x00-\x1f]', ' ', t).strip()[:40]
        if path == '/pair':
            self.watch.wrong.clear()
            s.new_code(clean(g('name')))
            return '', ''
        if path == '/cancel':
            s.code = None
            return '', ''
        if path in ('/rename', '/pause', '/remove'):
            p = s.psion(g('id'))
            if not p:
                return '', "That Psion isn't here any more."
            if path == '/rename':
                p['name'] = clean(g('name')) or p['name']
                s.save()
                return 'Renamed.', ''
            if path == '/pause':
                p['paused'] = not p.get('paused')
                s.save()
            else:
                s['psions'] = [x for x in s['psions'] if x is not p]
                self.server.forget(p['id'])
            if path == '/remove' or p['paused']:
                self.server.hang_up(p['id'])
            return p['name'] + (' has been removed, and what it had open.' if path == '/remove' else ' is paused.' if p['paused'] else ' is let in again.'), ''
        if path == '/settings':
            for k in ('internet', 'home', 'pictures', 'files', 'heavy'):
                s.all[k] = k in form
            s.all['blocked'] = g('blocked').replace('\r\n', '\n')[:50000]
            s.save()
            self.server.fence.home.clear()
            if not s['internet']:
                self.server.home_only()
            return 'Saved.', ''
        if path in ('/mail-remove', '/mail-change'):
            m = self.server.mail
            a = next((a for a in m.all['accounts'] if a['id'] == g('id')), None)
            if not a:
                return '', "That account isn't here any more."
            if path == '/mail-remove':
                m.all['accounts'].remove(a)
            else:
                a['name'], a['sign'] = re.sub(r'[\x00-\x1f]', ' ', g('name')).strip()[:80], g('sign').replace('\r', '').replace('\0', '').strip()[:1000]
                if g('password'):
                    a['password'] = g('password').replace(' ', '') if mail.YAHOO.search(a['address'].rpartition('@')[2].lower()) or a['address'].lower().endswith(tuple('@' + d for d in mail.GMAIL)) else g('password')
            m.save()
            return a['address'] + (' has been removed.' if path == '/mail-remove' else ' has been changed.'), ''
        if path == '/forgive':
            self.watch.wrong.clear()
            return 'They can try again.', ''
        return '', "There's nothing like that here."

    async def answer(self, method, path, head, form, who):
        """The status, the page or where to go, and a cookie."""
        now = time.time()
        self.in_now = {k: v for k, v in self.in_now.items() if v[1] > now}
        m = re.search(r'(?:^|;\s*)pocket=([\w-]+)', head.get('cookie', ''))
        cookie = m.group(1) if m else ''
        me = self.in_now.get(cookie)
        if method == 'GET' and path == '/':
            if not me:
                return 200, self.login(), None
            said, me[2] = me[2], ('', '')
            self.showed = await asyncio.to_thread(looking.insides, self.settings)
            return 200, self.main(me[0], *said), None
        if method != 'POST':
            return 404, self.whole('Nothing there', '<h1>There\'s nothing there</h1><p><a href="/">Settings</a></p>'), None
        origin = head.get('origin', '')
        if origin and origin != 'null' and urllib.parse.urlsplit(origin).netloc != head.get('host'):
            return 403, 'No', None
        g = lambda k: form.get(k, [''])[0]
        if path == '/login':
            if self.watch.out(who):
                return 429, self.login('Too many wrong tries. Leave it a quarter of an hour.'), None
            async with self.busy:       # one at a time, as each takes some working out
                good = await asyncio.get_running_loop().run_in_executor(None, self.settings.password_is, g('password'))
            if not good:
                self.watch.fail(who)
                return 403, self.login("That isn't it."), None
            self.watch.fine(who)
            cookie = secrets.token_urlsafe(32)
            self.in_now[cookie] = [secrets.token_urlsafe(24), now + STAYS, ('', '')]
            return 303, '/', cookie
        if not me or not secrets.compare_digest(g('proof').encode(), me[0].encode()):
            return 303, '/', None
        if path == '/logout':
            del self.in_now[cookie]
            return 303, '/', ''
        if path == '/password':
            if self.watch.out(who):
                return 429, self.login('Too many wrong tries. Leave it a quarter of an hour.'), None
            async with self.busy:
                run = asyncio.get_running_loop().run_in_executor
                if not await run(None, self.settings.password_is, g('old')):
                    self.watch.fail(who)
                    me[2] = ('', "That isn't the password it has.")
                elif len(g('new')) < 8 or len(g('new')) > 200:
                    me[2] = ('', 'The new one needs to be at least eight letters.')
                else:
                    await run(None, self.settings.set_password, g('new'))
                    self.in_now = {cookie: me}      # everyone else is out
                    me[2] = ('The password has been changed.', '')
            return 303, '/', None
        if path == '/mail-add':
            me[2] = await self.add_mail(g)
            return 303, '/', None
        if path == '/try':
            async with self.busy:
                await self.server.try_searches()
            me[2] = 'They\'ve all been tried: see under Looking for words.', ''
            return 303, '/', None
        if path == '/settings':
            self.form = form
            looks, wrong = await self.looks(g)
            if wrong:
                me[2] = '', 'Nothing was saved: ' + wrong
                return 303, '/', None
            if any(self.settings[k] != v for k, v in looks.items()):
                self.server.finder.changed()
            self.settings.all.update(looks)
        me[2] = self.act(path, form, cookie)
        return 303, '/', None

    async def looks(self, g):
        """Where to look for words, and what's wrong with that."""
        search = g('search2').strip() or g('search')
        new = {k: re.sub(r'[\x00-\x20]', '', g(k))[:200] for k in looking.KEYS} | {'search': search}
        if search in looking.KEYS and not new[search]:
            return None, 'that one needs its address or key.'
        if search and search not in looking.ENGINES and (not re.fullmatch(r'https?://[^\s"<>]+', search) or '%s' not in search):
            return None, 'that search address needs to start with https:// and have %s in it.'
        if new['brave'] and new['brave'] != self.settings['brave']:
            try:
                await asyncio.to_thread(looking.ask, new, 'brave', 'psion')
            except looking.BadKey:
                return None, "Brave Search won't have that key."
            except looking.Wrong:
                pass                    # there's no telling
        if new['searxng'] and new['searxng'] != self.settings['searxng']:
            try:
                new['searxng'] = await asyncio.to_thread(looking.try_searxng, new['searxng'])
            except looking.Wrong as x:
                return None, f'SearXNG {x}.'
        # What's shown on the page is what can be turned off, or on.
        new['off'] = [k for k in looking.ENGINES if f'has_{k}' in self.form and f'on_{k}' not in self.form] + [k for k in self.settings['off'] if f'has_{k}' not in self.form]
        there = [x for x in self.form.get('inside', []) if ',' not in x and len(x) < 60]
        if there:
            chosen = [x for x in there if f'in_{x}' in self.form]
            new['engines'] = self.settings['engines'] if chosen == [x for x, on in self.showed if on] else chosen
        new['afresh'] = 'keep' not in self.form
        return new, ''

    async def add_mail(self, g):
        psions = [x['id'] for x in self.settings['psions']]
        psion = g('psion') if g('psion') in psions else psions[0] if psions else ''
        self.half = {k: g(k)[:200] for k in ('address', 'name', 'user', 'imap', 'smtp', 'homemade')} | {'psion': psion}
        if not psion:
            return '', 'Pair a Psion first.'
        async with self.busy:
            try:
                a = await asyncio.get_running_loop().run_in_executor(None, lambda: mail.find(g('address'), g('password'), re.sub(r'[\x00-\x1f]', ' ', g('name'))[:80], g('user'), g('imap'), g('smtp'), 'homemade' in self.half and bool(g('homemade'))))
            except mail.Trouble as t:
                return '', f'It wasn\'t added. {t}.'
            except Exception as t:
                print('Trouble:', type(t).__name__, t, flush=True)
                return '', "It wasn't added: something went wrong while trying it."
        m = self.server.mail
        m.all['accounts'] = [x for x in m.all['accounts'] if (x['address'].lower(), x['psion']) != (a['address'].lower(), psion)] + [a | {'psion': psion}]
        m.save()
        self.half = {}
        return f"{a['address']} works, and has been added. On the Psion, open Email.", ''

    # ------------------------------------------------ the web's own way of talking

    @staticmethod
    def own_name(host):
        """Whether it was asked for by its address or a name at home. Otherwise some other website may be behind it."""
        h = re.sub(r':\d+$', '', host).strip('[]').lower()
        try:
            ipaddress.ip_address(h)
            return True
        except ValueError:
            return '.' not in h and h != '' or h == socket.getfqdn().lower() or h.endswith(('.local', '.lan', '.home', '.home.arpa', '.internal'))

    async def call(self, reader, writer):
        who = writer.get_extra_info('peername')[0]
        self.calls += 1
        try:
            if not at_home(who) or self.calls > 40:
                return
            first, *lines = (await asyncio.wait_for(reader.readuntil(b'\r\n\r\n'), 15)).decode('latin-1').split('\r\n')
            method, path, _ = first.split(' ')
            head = {k.strip().lower(): v.strip() for k, _, v in (l.partition(':') for l in lines if l)}
            size = int(head.get('content-length') or 0)
            status, cookie = 403, None
            if any(k in head for k in ('x-forwarded-for', 'forwarded', 'x-real-ip', 'via')):
                body = "This page can't be used through a proxy: it's for the home network alone. From elsewhere, ssh -L 7756:localhost:7756 to this machine will do it."
            elif not self.own_name(head.get('host', '')):
                body = "Open this page by the machine's address."
            elif not 0 <= size <= 200000:
                status, body = 413, "That's too much."
            else:
                form = urllib.parse.parse_qs((await asyncio.wait_for(reader.readexactly(size), 15)).decode('utf-8', 'replace'), keep_blank_values=True, max_num_fields=300)
                status, body, cookie = await self.answer(method, path.partition('?')[0], head, form, who)
            out = [f'HTTP/1.1 {status} {"OK" if status == 200 else "See Other" if status == 303 else "No"}', 'Connection: close', 'Cache-Control: no-store', 'X-Content-Type-Options: nosniff', 'Referrer-Policy: same-origin',
                   "Content-Security-Policy: default-src 'none'; style-src 'unsafe-inline'; form-action 'self'; base-uri 'none'; frame-ancestors 'none'"]
            if cookie is not None:
                out.append(f'Set-Cookie: pocket={cookie}; HttpOnly; SameSite=Strict; Path=/; Max-Age={STAYS if cookie else 0}')
            data = b'' if status == 303 else body.encode()
            out += [f'Location: {body}'] if status == 303 else [f'Content-Type: {"text/html" if body.startswith("<!") else "text/plain"}; charset=utf-8']
            writer.write('\r\n'.join(out + [f'Content-Length: {len(data)}', '', '']).encode() + data)
            await writer.drain()
        except (OSError, ValueError, asyncio.TimeoutError, asyncio.IncompleteReadError, asyncio.LimitOverrunError):
            pass
        finally:
            self.calls -= 1
            writer.close()
