#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
"""Joins an emulated Psion to Kilobyte Pocket Link by the cable and then by WiFi, moves files both ways and opens a web page:
link.py PSION MAKECARD LINK (the three programs)."""
import hashlib, http.server, ipaddress, json, os, random, socket, subprocess, sys, tempfile, threading, time, urllib.error, urllib.parse, urllib.request, zipfile
psion, makecard, link = (os.path.abspath(a) for a in sys.argv[1:4])
assets = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'assets')
os.chdir(tempfile.mkdtemp())
random.seed(5)
open('POCKET.EXE', 'wb').write(b'x')
subprocess.run([makecard, assets + '/freedos.img', 'POCKET.EXE', 'POCKET.EXE', '10+30', 'card.img'], check=True)
scribble = [w for _ in range(60) for w in ('tap', str(60 + random.randrange(500)), str(95 + random.randrange(80)))]

# A newer Pocket than any, from here. (It's never started, so it needn't be one.)
MADE = '2099-01-02 03:04'
exe, ldd = (b'0' * 16 + b'EPOC' + random.randbytes(k) for k in (400, 300000))
ldd += b'KBBUILT ' + MADE.encode() + b'\0'
os.mkdir('newest')
with zipfile.ZipFile('newest/Pocket-for-5mx.zip', 'w', zipfile.ZIP_DEFLATED) as z: z.writestr('POCKET.EXE', exe); z.writestr('POCKET.LDD', ldd)
open('newest/Pocket-for-5mx.txt', 'w').write(MADE + ' ' + hashlib.sha256(open('newest/Pocket-for-5mx.zip', 'rb').read()).hexdigest() + '\n')
class Newest(http.server.SimpleHTTPRequestHandler):
    def __init__(self, *a): super().__init__(*a, directory='newest')
    def log_message(self, *a): pass
there = http.server.ThreadingHTTPServer(('127.0.0.1', 0), Newest)
threading.Thread(target=there.serve_forever, daemon=True).start()

def emulated(way, *steps):
    return subprocess.Popen([psion, '-', *way, 'image', 'card.img', 'run', '100', 'clock', '1798222000', 'start', assets + '/pocket5mx.img', '0x20000', 'run', '60',
        'tap', '132', '175', 'run', '40', *steps, 'run', '6000', 'key', '0x26', 'run', '200', 'eject'], stdout=subprocess.DEVNULL)

def api(what, body=None, method='POST'):
    r = urllib.request.Request(base + '/api/' + what, method=method, headers={'Cookie': 'key=' + key},
        data=None if method == 'GET' else body if isinstance(body, bytes) else json.dumps(body or {}).encode())
    return json.load(urllib.request.urlopen(r, timeout=120))

def care(p):                                 # backing it up, putting it back, and a newer Pocket
    put = lambda name, d: api('put?' + urllib.parse.urlencode({'path': name, 'when': 1700000000000}), d, 'PUT')
    text = b'Some words, over and over. ' * 3000
    api('folder', {'path': 'KEEP'}); put('KEEP/words.txt', text); put('KEEP/con.dat', b'x' * 600)
    r = api('backup'); assert r['Copied'] >= 2, r
    at = [os.path.join(d, f) for d, _, l in os.walk('saves') for f in l if f == 'words.txt' and 'Latest' in d]
    assert len(at) == 1 and open(at[0], 'rb').read() == text, at
    r = api('backup'); assert not r['Copied'] and r['Same'] >= 2, r
    api('delete', {'path': 'KEEP', 'folder': True}); put('KEEPER', b'k')
    assert api('state?seen=-1', method='GET')['backedUp']
    r = api('putback'); assert r['Copied'] == 2 and not r['Kept'], r
    assert {f['name']: f['size'] for f in api('list?path=KEEP', method='GET')} == {'words.txt': len(text), 'con.dat': 600}
    for _ in range(50):
        s = api('state?seen=-1', method='GET')
        if s['newer']: break
        time.sleep(.2)
    assert s['newer'] == MADE, s['info']
    api('update')
    s = api('state?seen=-1', method='GET'); assert s['info']['pocket'] == MADE and not s['newer'], s['info']
    api('delete', {'path': 'KEEP', 'folder': True}); api('delete', {'path': 'KEEPER'})
    print('looking after it works', flush=True)

def try_it(p, way):
    for _ in range(300):
        s = api('state?seen=-1', method='GET')
        if s['connected']: break
        assert p.poll() is None, 'the Psion has stopped'
        time.sleep(.2)
    assert s['connected'] and s['way'] == way, s
    data = random.randbytes(70001)
    api('folder', {'path': 'A long name'})
    put = lambda name, d: api('put?' + urllib.parse.urlencode({'path': 'A long name/' + name, 'when': 1700000000000}), d, 'PUT')
    put('Zo\u00eb.bin', data[:999]); put('Zo\u00eb.bin', data); put('empty', b'')
    assert [(f['name'], f['size']) for f in api('list?path=A+long+name', method='GET')] == [('empty', 0), ('Zo\u00eb.bin', len(data))]
    saved = api('save', {'path': 'A long name', 'folder': True})
    assert open(f'saves/{saved}/Zo\u00eb.bin', 'rb').read() == data
    api('rename', {'path': 'A long name/Zo\u00eb.bin', 'to': 'Z.BIN'})
    api('clock')
    assert abs(api('state?seen=-1', method='GET')['info']['behind']) < 5
    api('delete', {'path': 'A long name', 'folder': True})
    if way == 'cable': care(p)
    try: api('list?path=A+long+name', method='GET'); assert False, 'it was deleted'
    except urllib.error.HTTPError as e: assert e.code == 409
    assert 'A long name' not in [f['name'] for f in api('list?path=', method='GET')]
    print(way, 'works', flush=True)

class Page(http.server.BaseHTTPRequestHandler):
    seen = 0
    def do_GET(self):
        Page.seen += 1
        b = b'<title>A page</title>' + b'<p>Some words that fill it up well enough to be seen.' * 40
        self.send_response(200); self.send_header('Content-Type', 'text/html'); self.send_header('Content-Length', str(len(b))); self.end_headers(); self.wfile.write(b)
    def log_message(self, *a): pass

def home():                                  # an address of this computer's that's in a home's range, if there is one
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as s:
        s.connect(('10.1.1.1', 9))
        a = os.environ.get('POCKET_AT') or s.getsockname()[0]
    return a if ipaddress.ip_address(a) in ipaddress.ip_network('10.0.0.0/8') or ipaddress.ip_address(a) in ipaddress.ip_network('172.16.0.0/12') or ipaddress.ip_address(a) in ipaddress.ip_network('192.168.0.0/16') else None

def web(way):
    at = home()
    if not at: print('no address to try the web with'); return
    h = http.server.ThreadingHTTPServer((at, 0), Page)
    threading.Thread(target=h.serve_forever, daemon=True).start()
    api('web', {'Web': api('state?seen=-1', method='GET')['web'] | {'home': True}})
    was = Page.seen
    p = subprocess.Popen([psion, '-', *way, 'image', 'card.img', 'run', '100', 'clock', '1798222000', 'start', assets + '/pocket5mx.img', '0x20000', 'run', '100',
        'tap', '200', '150', 'run', '60', 'ppm', 'before.ppm', 'type', f'{at}:{h.server_port}/\n', 'run', '2000', 'ppm', 'after.ppm', 'key', '0x26', 'run', '60', 'eject'], stdout=subprocess.DEVNULL)
    if way[0] == 'cable':
        time.sleep(.5); api('serial', {'port': ''}); api('serial', {'port': os.path.abspath('port')})
    assert p.wait(300) == 0
    dark = [sum(b < 64 for b in open(f, 'rb').read()[20:]) for f in ('before.ppm', 'after.ppm')]
    assert Page.seen > was and dark[1] > dark[0] + 9000, (Page.seen, dark)
    print('the web by', way[0], 'works', flush=True)

l = subprocess.Popen([link, '-newest', f'http://127.0.0.1:{there.server_port}/', *(['-no-sandbox'] if os.getuid() == 0 else []), '-no-window', '-data', 'data', '-saves', 'saves'], stdout=subprocess.PIPE, text=True)
base, key = l.stdout.readline().strip().split('/?key=')
p = None
try:
    p = emulated(['cable', os.path.abspath('port')], *scribble)
    api('serial', {'port': os.path.abspath('port')})
    try_it(p, 'cable')
    assert p.wait(300) == 0                  # it keeps its card as it goes, and it knows how to call by now
    b = open('card.img', 'rb').read(); assert ldd[-512:].rstrip(b'\0') in b and exe in b, 'the new Pocket is on the card'
    web(['cable', os.path.abspath('port')])
    p = emulated(['modem'], 'tap', '200', '48')
    try_it(p, 'WiFi')
    assert p.wait(300) == 0
    web(['modem'])
finally:
    for x in (l, p):
        if x and x.poll() is None: x.kill()
