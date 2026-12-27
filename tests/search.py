# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
"""The web server's looking for words: that each place is asked in its own way, and that the next is tried when one won't do."""
import asyncio, http.server, json, os, sys, threading, urllib.parse
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'server'))
sys.dont_write_bytecode = True
import pocketweb, search

WORDS = 'caf\u00e9 & tea'
wrong, asked = {}, []
SAYS = {'brave': {'web': {'results': [{'title': 'One <strong>two</strong>', 'url': 'https://one.example/', 'description': 'Tom &amp; <b>Jerry</b>'}, {'title': 'bad', 'url': 'javascript:1'}]}},
        'marginalia': {'results': [{'url': 'https://m.example/', 'title': 'M', 'description': 'small'}]},
        'wikipedia': {'pages': [{'key': 'Psion_Series_5', 'title': 'Psion Series 5', 'excerpt': 'the <span class="x">Psion</span>', 'description': 'A computer'}]},
        'wiby': [{'URL': 'http://w.example/', 'Title': 'Techno&#39;s Page', 'Snippet': ' old  words ', 'Description': ''}],
        'search': {'results': [{'url': 'https://s.example/', 'title': 'S', 'content': 'many'}], 'unresponsive_engines': []}}


class There(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        u = urllib.parse.urlsplit(self.path)
        what = u.path.strip('/')
        asked.append(what)
        need(urllib.parse.parse_qs(u.query)['q'][0] in (WORDS, 'psion') and self.headers['User-Agent'].startswith('KilobytePocketLink'), 'how it asks')
        self.send_response(wrong.get(what, 200))
        self.end_headers()
        self.wfile.write(json.dumps(SAYS[what]).encode())

    def log_message(self, *a):
        pass


def need(ok, what):
    if not ok:
        print('wrong:', what)
        os._exit(1)


async def main():
    h = http.server.ThreadingHTTPServer(('127.0.0.1', 0), There)
    threading.Thread(target=h.serve_forever, daemon=True).start()
    at = f'http://127.0.0.1:{h.server_port}'
    for k in search.ASKS:
        search.ASKS[k] = f'{at}/{k}?q='
    s = {'search': '', 'brave': '', 'marginalia': '', 'searxng': '', 'off': [], 'engines': [], 'afresh': True}
    f = search.Finder(s)
    page = [None, "isn't answering"]

    async def look(with_='', *has):
        asked.clear()

        async def look_at(url, frog):
            asked.append('page')
            return page
        g = await f.find(with_, WORDS, look_at, lambda t: None)
        pocketweb.pack(g, 0, 1)
        all_ = g['body'] + '\n' + '\n'.join(g['links'])
        for x in has:
            need(x in all_, f'{x!r} in {all_!r}')
        return asked
    await look('', "FrogFind isn't answering", 'From Wikipedia', '/wiki/Psion_Series_5', 'A computer. the Psion', 'From Wiby', "Techno's Page", 'old words', 'pocketfind:frog:caf%C3%A9+%26+tea')
    need('page' not in await look('', "FrogFind isn't answering"), 'leaving one alone for a while')
    s.update(brave='k', marginalia='k', searxng=at)
    need(await look('', 'From SearXNG', 'many', 'pocketfind:brave:') == ['search'], 'its own SearXNG first')
    wrong['search'] = 403
    need(await look('', 'json has to be', 'From Brave Search', 'One two', 'Tom & Jerry') == ['search', 'brave'], 'then Brave')
    wrong['brave'] = 429
    await look('', 'Brave Search has had enough searches', 'From Marginalia')
    wrong.update(marginalia=500, wiby=500, wikipedia=500)
    await look('', "Wikipedia isn't answering", 'Nothing was found')
    wrong.clear()
    await look('', 'From SearXNG')               # they were all resting, so they're tried again
    s['search'] = 'wiby'
    f.changed()
    need(await look('', 'From Wiby') == ['wiby'], 'the one that was chosen')
    s['search'] = 'https://own.example/?q=%s'
    page[:] = [{'title': 'x', 'url': 'https://own.example/?q=x', 'links': ['https://a.example/'], 'fields': [], 'pics': [], 'body': '\x01pHere'}, '']
    need(await look('', 'Here', 'pocketfind:searxng:') == ['page'], 'somewhere of their own')
    s['search'] = ''
    # What's been found is kept, and what's been turned off isn't asked.
    s.update(afresh=False, off=['searxng'])
    f.changed()
    await look('', 'From Brave')
    need(not await look('', 'From Brave', 'Found at ', 'pocketfind:!:'), "it's remembered")
    need(await look('!', 'From Brave') == ['brave'], 'asking again')
    (key, (t, g)), = f.kept.items()
    f.kept[key] = (t - 2 * 86400, g)
    wrong.update(brave=500, marginalia=500, wiby=500, wikipedia=500)
    page[:] = [None, "isn't answering"]
    await look('', "Nothing's answering, so this was found on ", 'From Brave')
    s['off'] = list(search.ENGINES)
    need(await f.find('', 'x', None, None) is None, "they're all off")
    wrong.clear()
    s.update(afresh=True, off=[])
    f.changed()
    need(await f.find('nothing', 'x', None, None) is None, "a place that there isn't")
    SAYS['search'] = {'results': [], 'unresponsive_engines': [['a', 'b']]}
    await look('', "can't get an answer out of any", 'From Brave')
    need(search.try_searxng(at[7:] + '/search') == at, 'finding a SearXNG')
    wrong['brave'] = 401
    try:
        search.ask(s, 'brave', 'psion')
        need(False, 'a bad key')
    except search.BadKey:
        pass
    need(search.words_in(search.for_words('wiby', WORDS)) == ('wiby', WORDS) and search.words_in('https://a.example/') is None, 'its addresses')
    r = lambda x, *w: {'title': x, 'url': 'https://a.example/', 'content': None, 'engines': list(w)}
    l = [r('Psion 5mx models', 'ddg'), r('Cheap Flights to Islamabad', 'bing'), r('Psion Series 5', 'ddg', 'bing'), r('Flights from Liverpool', 'bing'), r('Last-minute flights', 'bing'), r('A British palmtop', 'ddg'), r('series5mx', 'bing')]
    left, bad = search.nonsense('the Psion 5mx', l)
    need(bad == {'bing': 3, 'ddg': 1} and [l.index(x) for x in left] == [0, 2, 6], 'leaving out nonsense')
    need(search.nonsense('psion', l[:3])[0] == l[:3], 'too few to tell')
    need(search.nonsense('psoin', l) == (l, {}) and search.nonsense('how to', l) == (l, {}), "when it's only spelt wrong")
    print('right')
asyncio.run(main())
