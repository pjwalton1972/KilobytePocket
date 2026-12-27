# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
"""Looking for words. There are several places to look, tried one after another until one of them answers. Some are asked in
the way that's meant for programs, which is quicker than opening a page. Kilobyte Pocket Link has the same (web/search.go)."""
import asyncio, html, json, re, time, urllib.error, urllib.parse, urllib.request

FINDING = 'pocketfind:'     # an address of ours: pocketfind:WITH:WORDS, and WITH is empty for whichever answers
RESTS = 600                 # seconds that one that didn't answer is left alone
ASKER = 'KilobytePocketLink/1.0 (https://github.com/pjwalton1972/KilobytePocket)'
FROG = 'https://frogfind.com/?q=%s'
ENGINES = {'searxng': 'SearXNG', 'brave': 'Brave Search', 'frog': 'FrogFind', 'marginalia': 'Marginalia', 'wikipedia': 'Wikipedia', 'wiby': 'Wiby'}
KEYS = ('searxng', 'brave', 'marginalia')         # what the person has to give first: where it is, or a key
ASKS = {'brave': 'https://api.search.brave.com/res/v1/web/search?count=15&q=', 'marginalia': 'https://api2.marginalia-search.com/search?count=15&query=',
        'wikipedia': 'https://en.wikipedia.org/w/rest.php/v1/search/page?limit=10&q=', 'wiby': 'https://wiby.me/json/?q='}


class Wrong(Exception):
    """What's wrong with one of them, to go after its name."""


class BadKey(Wrong):
    pass


class Quiet(Wrong):
    pass


def for_words(with_, words):
    return f'{FINDING}{with_}:{urllib.parse.quote_plus(words)}'


def words_in(url):
    if not url.startswith(FINDING):
        return None
    with_, _, words = url[len(FINDING):].partition(':')
    return with_, urllib.parse.unquote_plus(words)


def can(settings, with_):
    return with_ not in KEYS or bool(settings[with_])


def own(settings):
    return '%s' in settings['search'] and settings['search'] != FROG


def order(settings):
    s = settings['search']
    l = ['own'] if own(settings) else [s] if s in ENGINES and can(settings, s) else []
    return l + [x for x in ENGINES if can(settings, x) and x not in l]


def called(settings, with_):
    return urllib.parse.urlsplit(settings['search']).hostname if with_ == 'own' else ENGINES[with_]


def tidy(s, most):
    s = re.sub(r'[\s\x00-\x1f]+', ' ', html.unescape(re.sub(r'<[^>]*>', '', str(s or '')))).strip()
    return s if len(s) <= most else s[:most].rstrip(' ,.') + '\u2026'


def understood(with_, b):
    try:
        a = json.loads(b)
        l = a['web']['results'] if with_ == 'brave' and 'web' in a else [] if with_ == 'brave' else a['results'][:20] if with_ in ('marginalia', 'searxng') else a['pages'] if with_ == 'wikipedia' else a
        out = []
        for r in l:
            if with_ == 'wikipedia':
                title, to, about = r['title'], 'https://en.wikipedia.org/wiki/' + urllib.parse.quote(r['key']), (r['description'] + '. ' if r.get('description') else '') + (r.get('excerpt') or '')
            elif with_ == 'wiby':
                title, to, about = r['Title'], r['URL'], r.get('Description') or r.get('Snippet')
            else:
                title, to, about = r['title'], r['url'], r.get('content' if with_ == 'searxng' else 'description')
            if tidy(title, 120) and re.match(r'https?://', to, re.I):
                out.append((tidy(title, 120), to, tidy(about, 200)))
        if with_ == 'searxng' and not out and a.get('unresponsive_engines'):
            raise Quiet("can't get an answer out of any search engine just now")
        return out
    except (ValueError, KeyError, TypeError, AttributeError):
        raise Wrong('said something strange') from None


def ask(settings, with_, words):
    head = {'User-Agent': ASKER, 'Accept': 'application/json'}
    if with_ == 'brave':
        head['X-Subscription-Token'] = settings['brave']
    if with_ == 'marginalia':
        head['API-Key'] = settings['marginalia']
    try:
        with urllib.request.urlopen(urllib.request.Request((settings['searxng'] + '/search?format=json&q=' if with_ == 'searxng' else ASKS[with_]) + urllib.parse.quote_plus(words), headers=head), timeout=10) as a:
            b = a.read(2 << 20)
    except urllib.error.HTTPError as e:
        if with_ == 'searxng' and e.code == 403:
            raise Wrong("isn't set to answer programs: json has to be among the formats in its settings.yml") from None
        if e.code in (401, 403) or (e.code == 422 and with_ == 'brave'):
            raise BadKey("won't have the key that it's been given") from None
        raise Wrong('has had enough searches for now' if e.code in (402, 429) else "isn't answering") from None
    except (OSError, ValueError):
        raise Wrong("isn't answering") from None
    return understood(with_, b)


def try_searxng(at):
    """Its address, tidied up. Wrong if there's something the matter with it."""
    at = at.strip().rstrip('/')
    at = (at if re.match('https?://', at, re.I) else 'http://' + at).removesuffix('/search')
    if not re.fullmatch(r'https?://[^\s"<>?#]+', at, re.I):
        raise Wrong("can't have that address")
    try:
        ask({'searxng': at}, 'searxng', 'psion')
    except Quiet:
        pass                    # it's there, at least
    return at


def mark(n):
    return chr(48 + (n >> 12 & 63)) + chr(48 + (n >> 6 & 63)) + chr(48 + (n & 63))


def results(with_, words, found, why):
    links, n = [], 0
    b = '\x011' + tidy(words, 100)
    if why:
        b += '\n\x01p' + '. '.join(why) + '.'
    for x, l in found:
        if l:
            b += '\n\x013From ' + ENGINES[x]
        for title, to, about in l:
            b += f'\n\x01p\x02{mark(len(links))}{title}\x03' + (f' \u2013 {about}' if about else '')
            links.append(to)
    if not links:
        b += '\n\x01pNothing was found.'
    return {'title': words, 'url': for_words(with_, words), 'links': links, 'fields': [], 'pics': [], 'body': b}


def elsewhere(settings, g, words, *but):
    g = dict(g, links=list(g['links']))
    say = []
    for x in order(settings):
        if x not in but:
            say.append(f"\x02{mark(len(g['links']))}{called(settings, x)}\x03")
            g['links'].append(for_words(x, words))
    if say:
        g['body'] += '\n\x01pLook with ' + ', '.join(say)
    return g


class Finder:
    def __init__(self, settings):
        self.settings, self.rests = settings, {}

    async def find(self, with_, words, look_at, say):
        """look_at(url, frog) opens a website's own page of what it's found: the page and '', or None and what's wrong."""
        s = self.settings
        l = [with_] if with_ else order(s)
        if with_ and (with_ == 'own' and not own(s) or with_ != 'own' and with_ not in ENGINES or not can(s, with_)):
            return None
        why, now = [], time.monotonic()
        tired = {} if with_ else {x: w for x, (t, w) in self.rests.items() if t > now and x in l}
        if len(tired) == len(l):
            tired = {}                       # all of them, so they're tried again after all

        def failed(x, w):
            why.append(f'{called(s, x)} {w}')
            self.rests[x] = (time.monotonic() + RESTS, w)
        for i, x in enumerate(l):
            if x in tired:
                why.append(f'{called(s, x)} {tired[x]}')
                continue
            if x in ('frog', 'own'):
                say('Looking with ' + called(s, x))
                g, w = await look_at((FROG if x == 'frog' else s['search']).replace('%s', urllib.parse.quote_plus(words)), x == 'frog')
                if g:
                    return elsewhere(s, g, words, x)
                failed(x, w)
                continue
            # The last two know only a little each, so they're asked together.
            both = not with_ and i and x == 'wikipedia' and l[i + 1:] == ['wiby'] and 'wiby' not in tired
            at = ['wikipedia', 'wiby'] if both else [x]
            say('Looking with ' + ' and '.join(called(s, y) for y in at))
            got = await asyncio.gather(*(asyncio.to_thread(ask, s, y, words) for y in at), return_exceptions=True)
            found = []
            for y, r in zip(at, got):
                if isinstance(r, Wrong):
                    failed(y, str(r))
                elif isinstance(r, BaseException):
                    raise r
                else:
                    found.append((y, r))
            if any(r for _, r in found) or found and (with_ or i + len(at) >= len(l)):
                return elsewhere(s, results(with_, words, found, why), words, *at)
            if found:
                why.append(called(s, x) + ' found nothing')
            if both:
                break
        return elsewhere(s, results(with_, words, [], why), words, *l)
