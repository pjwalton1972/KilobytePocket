#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
"""Joins an emulated Psion to Kilobyte Pocket Link by the cable and then by WiFi, and moves files both ways:
link.py PSION MAKECARD LINK (the three programs)."""
import json, os, random, subprocess, sys, tempfile, time, urllib.error, urllib.parse, urllib.request
psion, makecard, link = (os.path.abspath(a) for a in sys.argv[1:4])
assets = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'assets')
os.chdir(tempfile.mkdtemp())
random.seed(5)
open('POCKET.EXE', 'wb').write(b'x')
subprocess.run([makecard, assets + '/freedos.img', 'POCKET.EXE', 'POCKET.EXE', '10+30', 'card.img'], check=True)
scribble = [w for _ in range(60) for w in ('tap', str(60 + random.randrange(500)), str(95 + random.randrange(80)))]

def emulated(way, *steps):
    return subprocess.Popen([psion, '-', *way, 'image', 'card.img', 'run', '100', 'clock', '1798222000', 'start', assets + '/pocket5mx.img', '0x20000', 'run', '60',
        'tap', '132', '175', 'run', '40', *steps, 'run', '6000', 'key', '0x26', 'run', '200', 'eject'], stdout=subprocess.DEVNULL)

def api(what, body=None, method='POST'):
    r = urllib.request.Request(base + '/api/' + what, method=method, headers={'Cookie': 'key=' + key},
        data=None if method == 'GET' else body if isinstance(body, bytes) else json.dumps(body or {}).encode())
    return json.load(urllib.request.urlopen(r, timeout=120))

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
    try: api('list?path=A+long+name', method='GET'); assert False, 'it was deleted'
    except urllib.error.HTTPError as e: assert e.code == 409
    assert 'A long name' not in [f['name'] for f in api('list?path=', method='GET')]
    print(way, 'works', flush=True)

l = subprocess.Popen([link, '-no-window', '-data', 'data', '-saves', 'saves'], stdout=subprocess.PIPE, text=True)
base, key = l.stdout.readline().strip().split('/?key=')
p = None
try:
    p = emulated(['cable', os.path.abspath('port')], *scribble)
    api('serial', {'port': os.path.abspath('port')})
    try_it(p, 'cable')
    assert p.wait(300) == 0                  # it keeps its card as it goes, and it knows how to call by now
    p = emulated(['modem'], 'tap', '200', '48')
    try_it(p, 'WiFi')
finally:
    for x in (l, p):
        if x and x.poll() is None: x.kill()
