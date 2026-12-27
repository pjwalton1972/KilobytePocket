# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
"""Looking for words. There are several places to look, tried one after another until one of them answers. Some are asked in
the way that's meant for programs, which is quicker than opening a page. Kilobyte Pocket Link has the same (web/search.go)."""
import asyncio, html, json, re, time, urllib.error, urllib.parse, urllib.request

FINDING = 'pocketfind:'     # an address of ours: pocketfind:WITH:WORDS, and WITH is empty for whichever answers
KEEPS, AT_A_PUSH, MOST_KEPT = 86400, 7 * 86400, 300        # seconds that what's been found is given again for; and if nothing's answering
# Those of SearXNG's that are for looking all over the web. It has many more, for other things.
WORTH = ('bing', 'brave', 'crowdview', 'duckduckgo', 'google', 'google cse', 'marginalia', 'mojeek', 'mwmbl', 'qwant', 'searchmysite', 'startpage', 'wiby', 'wikipedia', 'yahoo', 'yandex', 'yep')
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


def opt(settings, k):
    try:
        return settings[k]
    except KeyError:
        return None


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
    return [x for x in l + [x for x in ENGINES if can(settings, x) and x not in l] if x not in (opt(settings, 'off') or ())]


def called(settings, with_):
    return urllib.parse.urlsplit(settings['search']).hostname if with_ == 'own' else ENGINES[with_]


def tidy(s, most):
    s = re.sub(r'[\s\x00-\x1f]+', ' ', html.unescape(re.sub(r'<[^>]*>', '', str(s or '')))).strip()
    return s if len(s) <= most else s[:most].rstrip(' ,.') + '\u2026'


LITTLE = re.compile(r'(an?|and|are|as|at|be|by|can|do|does|for|from|how|in|is|it|my|not|of|on|or|the|to|was|what|when|where|which|who|why|will|with|you|your|.)$')


def nonsense(words, l):
    """Some search engines send any old thing to whoever they take for a robot, as Bing does now and then, or slip something in: only
    one of them has found it, and it doesn't have any of the words. What's left without that, and how many each sent. l is SearXNG's own results."""
    matter = [w[:-1] if len(w) > 4 and w.endswith('s') else w for w in re.findall(r'[^\W_]+', words.lower()) if not LITTLE.match(w)]
    alone, off, beside = {}, {}, []
    whose = lambda r: r.get('engines') or [r.get('engine') or '']
    for r in l:
        text = f"{r.get('title')} {r.get('url')} {r.get('content')}".lower()
        each = set(re.findall(r'[^\W_]+', text))
        beside.append(not any(w in text if len(w) >= 4 or re.search(r'\d', w) else w in each for w in matter))
        if len(whose(r)) == 1:
            alone[whose(r)[0]] = alone.get(whose(r)[0], 0) + 1
            off[whose(r)[0]] = off.get(whose(r)[0], 0) + beside[-1]
    if sum(not b for b in beside) < 3 and not any(n >= 3 and n * 2 > alone[x] for x, n in off.items()) or all(beside):
        return l, {}                         # it may be spelt wrong, and they've seen what was meant
    out = {}
    for r, b in zip(l, beside):
        if b and len(whose(r)) == 1:
            out[whose(r)[0]] = out.get(whose(r)[0], 0) + 1
    return [r for r, b in zip(l, beside) if not (b and len(whose(r)) == 1)], out


def left_out(n):
    return 'sent something that had nothing to do with what was asked, and it was left out' if n == 1 else f'sent {n} things that had nothing to do with what was asked, and they were left out'


def understood(with_, words, b, inside=None):
    try:
        a = json.loads(b)
        if with_ == 'searxng' and inside is not None:
            inside.clear()
            inside.update({str(u[0]): tidy(u[1], 80) for u in a.get('unresponsive_engines') or [] if len(u) > 1})
        if with_ == 'searxng':
            a['results'], bad = nonsense(words, a['results'])
            if inside is not None:
                inside.update({x: left_out(n) for x, n in bad.items()})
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


def ask(settings, with_, words, inside=None):
    """What one of them finds. inside gets what was wrong with SearXNG's own search engines."""
    head = {'User-Agent': ASKER, 'Accept': 'application/json'}
    if with_ == 'brave':
        head['X-Subscription-Token'] = settings['brave']
    if with_ == 'marginalia':
        head['API-Key'] = settings['marginalia']
    try:
        with urllib.request.urlopen(urllib.request.Request((settings['searxng'] + '/search?format=json&safesearch=2' + ('&engines=' + urllib.parse.quote_plus(','.join(settings['engines'])) if opt(settings, 'engines') else '') + '&q=' if with_ == 'searxng' else ASKS[with_]) + urllib.parse.quote_plus(words), headers=head), timeout=10) as a:
            b = a.read(2 << 20)
    except urllib.error.HTTPError as e:
        if with_ == 'searxng' and e.code == 403:
            raise Wrong("isn't set to answer programs: json has to be among the formats in its settings.yml") from None
        if e.code in (401, 403) or (e.code == 422 and with_ == 'brave'):
            raise BadKey("won't have the key that it's been given") from None
        raise Wrong('has had enough searches for now' if e.code in (402, 429) else "isn't answering") from None
    except (OSError, ValueError):
        raise Wrong("isn't answering") from None
    return understood(with_, words, b, inside)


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


def insides(settings):
    """SearXNG's own search engines: their names, and whether it's to ask them."""
    if not settings['searxng']:
        return []
    try:
        with urllib.request.urlopen(urllib.request.Request(settings['searxng'] + '/config', headers={'User-Agent': ASKER}), timeout=5) as a:
            l = json.loads(a.read(8 << 20))['engines']
        chosen = settings['engines']
        return sorted((x['name'], x['name'] in chosen or (not chosen and bool(x['enabled']))) for x in l if x['name'] in WORTH or x['name'] in chosen)
    except (OSError, ValueError, KeyError, TypeError):
        return []


def when(t):
    a = time.localtime(t)
    return time.strftime('at %H:%M' if a.tm_yday == time.localtime().tm_yday else 'on %A at %H:%M', a)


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
        self.settings = settings
        self.rests, self.kept = {}, {}
        self.looks, self.inside = {}, {}        # how each did the last time: when, how many it found and what was wrong; and SearXNG's own

    def went(self, x, n, wrong):
        self.looks[x] = (time.time(), n, wrong)
        if wrong:
            self.rests[x] = (time.monotonic() + RESTS, wrong)
        else:
            self.rests.pop(x, None)

    def changed(self):
        """The person has chosen something else, so everything's asked afresh."""
        self.rests.clear()
        self.kept.clear()

    async def try_all(self, look_at):
        s = self.settings

        async def one(x):
            if x in ('frog', 'own'):
                g, w = await look_at((FROG if x == 'frog' else s['search']).replace('%s', 'psion'), x == 'frog')
                self.went(x, len(g['links']) if g else 0, w)
            else:
                try:
                    self.went(x, len(await asyncio.to_thread(ask, s, x, 'psion', self.inside)), '')
                except Wrong as e:
                    self.went(x, 0, str(e))
        await asyncio.gather(*(one(x) for x in order(s)))

    async def find(self, with_, words, look_at, say):
        """look_at(url, frog) opens a website's own page of what it's found: the page and '', or None and what's wrong.
        None if there's no such place, or they're all off."""
        with_, again = with_.removesuffix('!'), with_.endswith('!')      # to ask afresh
        key, keeps = (with_, ' '.join(words.lower().split())), not opt(self.settings, 'afresh')
        t, had = self.kept.get(key, (0, None))
        if had and keeps and not again and time.time() - t < KEEPS:
            return self.again(had, with_, words, 'Found ' + when(t))
        g, good = await self.now(with_, words, look_at, say)
        if good and keeps:
            # Its boxes only work while a page is open.
            self.kept[key] = (time.time(), dict(g, url=for_words(with_, words), fields=[], pics=[], body=re.sub('[\x06\x07][0-o]{3}', '', g['body'])))
            while len(self.kept) > MOST_KEPT:
                del self.kept[min(self.kept, key=lambda k: self.kept[k][0])]
        elif g and not good and had and keeps and time.time() - t < AT_A_PUSH and '\x013From ' not in g['body']:
            return self.again(had, with_, words, "Nothing's answering, so this was found " + when(t))
        return g

    def again(self, g, with_, words, say):
        return dict(g, links=g['links'] + [for_words(with_ + '!', words)], body=g['body'] + f"\n\x01p{say}. \x02{mark(len(g['links']))}Look again\x03")

    async def now(self, with_, words, look_at, say):
        """The page, and whether it was the first choice that answered, so that it's worth remembering."""
        s = self.settings
        l = [with_] if with_ else order(s)
        if not l or with_ and (with_ == 'own' and not own(s) or with_ != 'own' and with_ not in ENGINES or not can(s, with_)):
            return None, False
        why, now = [], time.monotonic()
        tired = {} if with_ else {x: w for x, (t, w) in self.rests.items() if t > now and x in l}
        if len(tired) == len(l):
            tired = {}                       # all of them, so they're tried again after all

        def failed(x, w):
            why.append(f'{called(s, x)} {w}')
            self.went(x, 0, w)
        for i, x in enumerate(l):
            if x in tired:
                why.append(f'{called(s, x)} {tired[x]}')
                continue
            if x in ('frog', 'own'):
                say('Looking with ' + called(s, x))
                g, w = await look_at((FROG if x == 'frog' else s['search']).replace('%s', urllib.parse.quote_plus(words)), x == 'frog')
                if g:
                    self.went(x, len(g['links']), '')
                    return elsewhere(s, g, words, x), not why
                failed(x, w)
                continue
            # The last two know only a little each, so they're asked together.
            both = not with_ and i and x == 'wikipedia' and l[i + 1:] == ['wiby'] and 'wiby' not in tired
            at = ['wikipedia', 'wiby'] if both else [x]
            say('Looking with ' + ' and '.join(called(s, y) for y in at))
            got = await asyncio.gather(*(asyncio.to_thread(ask, s, y, words, self.inside) for y in at), return_exceptions=True)
            found = []
            for y, r in zip(at, got):
                if isinstance(r, Wrong):
                    failed(y, str(r))
                elif isinstance(r, BaseException):
                    raise r
                else:
                    self.went(y, len(r), '')
                    found.append((y, r))
            any_ = any(r for _, r in found)
            if any_ or found and (with_ or i + len(at) >= len(l)):
                return elsewhere(s, results(with_, words, found, why), words, *at), any_ and not why
            if found:
                why.append(called(s, x) + ' found nothing')
            if both:
                break
        return elsewhere(s, results(with_, words, [], why), words, *l), False
