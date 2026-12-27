#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
"""Link's Android app, in Android's emulator, with an emulated Psion that joins it by WiFi: link-android.py APK PSION MAKECARD WORLD.
Pictures of what happens go in shots/. An emulator has nowhere to plug the USB adapter in, so the cable isn't tried."""
import http.server, os, random, re, subprocess, sys, tempfile, threading, time, xml.etree.ElementTree as xml
apk, psion, makecard, world = (os.path.abspath(a) for a in sys.argv[1:5])
assets = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'assets')
shots = os.path.abspath('shots'); os.makedirs(shots, exist_ok=True)
os.chdir(tempfile.mkdtemp())
P = 'uk.kilobyte.pocket.link'

def adb(*a, **k): return subprocess.run(['adb', *a], check=True, capture_output=True, timeout=120, **k).stdout
def shot(name):
    with open(f'{shots}/{name}.png', 'wb') as f: f.write(adb('exec-out', 'screencap', '-p'))
def seen():
    for _ in range(5):
        try:
            adb('shell', 'uiautomator', 'dump', '/sdcard/ui.xml')
            return [(n.get('text') or n.get('content-desc') or '', [int(x) for x in re.findall(r'\d+', n.get('bounds'))]) for n in xml.fromstring(adb('exec-out', 'cat', '/sdcard/ui.xml')).iter('node')]
        except (subprocess.CalledProcessError, xml.ParseError): time.sleep(1)
    return []
def find(what, wait=30):
    end = time.time() + wait
    while time.time() < end:
        l = seen()
        for text, box in l:
            if re.search(what, text) and box[3] > box[1]: return text, box
        if any("isn't responding" in t for t, _ in l):          # something of the emulator's own is slow, and in the way
            for t, (x, y, r, b) in l:
                if t == 'Wait': adb('shell', 'input', 'tap', str((x + r) // 2), str((y + b) // 2))
        time.sleep(1)
    shot('lost'); raise AssertionError(f'{what} never came: {[t for t, _ in l if t]}')
def tap(what, wait=30):
    _, (x, y, r, b) = find(what, wait)
    adb('shell', 'input', 'tap', str((x + r) // 2), str((y + b) // 2)); time.sleep(1)

class Page(http.server.BaseHTTPRequestHandler):
    seen = []
    def do_GET(self):
        Page.seen.append((self.path, self.headers.get('User-Agent')))
        kind, b = 'text/html; charset=utf-8', ('<title>From the phone</title><h1>Zoë’s page</h1><p id=a></p><p><img src=/p.svg width=300 height=120></p>' + '<p>Some words to fill it up.' * 9 + '<script>a.textContent="Made by "+"a script"</script>').encode()
        if self.path.endswith('.svg'): kind, b = 'image/svg+xml', b'<svg xmlns="http://www.w3.org/2000/svg" width="300" height="120"><rect width="300" height="120"/><circle cx="60" cy="60" r="50" fill="#fff"/></svg>'
        if self.path.endswith('.txt'): kind, b = 'application/octet-stream', b'A file from the web. ' * 100
        self.send_response(200); self.send_header('Content-Type', kind); self.send_header('Content-Length', str(len(b))); self.end_headers(); self.wfile.write(b)
    def log_message(self, *a): pass
h = http.server.ThreadingHTTPServer(('0.0.0.0', 0), Page)
threading.Thread(target=h.serve_forever, daemon=True).start()

try:
    adb('push', world, '/data/local/tmp/world')
    for n in range(6):                       # its network may not be up yet
        r = subprocess.run(['adb', 'shell', 'cd /data/local/tmp && chmod 755 world && POCKET_WORLD=yes TMPDIR=/data/local/tmp ./world -test.v'], capture_output=True, text=True, timeout=120)
        print(r.stdout, r.stderr, flush=True)
        if r.returncode == 0: break
        time.sleep(5)
    assert r.returncode == 0
    adb('install', '-r', apk)
    adb('shell', 'pm', 'grant', P, 'android.permission.POST_NOTIFICATIONS')
    adb('shell', 'am', 'start', '-W', '-n', f'{P}/.LinkActivity')
    find('No Psion is connected', 60); shot('1-start')
    tap('^Web$'); tap('home network too'); shot('2-web')
    tap('^Email$'); shot('3-email'); tap('^Settings$'); shot('4-settings'); tap('^Files$')
    tap('Pair by WiFi'); code = find(r'^[A-Z0-9]{4}[- ][A-Z0-9]{4}[- ][A-Z0-9]{4}$')[0]; shot('5-code')
    adb('forward', 'tcp:7755', 'tcp:7755')

    random.seed(5)
    open('POCKET.EXE', 'wb').write(b'x')
    subprocess.run([makecard, assets + '/freedos.img', 'POCKET.EXE', 'POCKET.EXE', '10+30', 'card.img'], check=True)
    scribble = [w for _ in range(60) for w in ('tap', str(60 + random.randrange(500)), str(95 + random.randrange(80)))]
    run = lambda *steps: subprocess.Popen([psion, '-', 'modem', 'image', 'card.img', 'run', '100', 'clock', str(int(time.time())), 'start', assets + '/pocket5mx.img', '0x20000', 'run', '100', *steps, 'eject'])
    p = run('tap', '132', '175', 'run', '40', *scribble, 'run', '30', 'tap', '200', '48', 'run', '60', 'type', '127.0.0.1\n', 'run', '60', 'type', re.sub('[- ]', '', code).lower() + '\n', 'run', '9000', 'ppm', 'a.ppm', 'key', '0x26', 'run', '200')
    find('Connected by WiFi', 60); shot('6-files')
    tap('^Save'); shot('7-saved')
    for _ in range(40):                                                      # (what it says about it is gone again in a few seconds)
        if b'SSH' in adb('shell', 'ls', '-R', '/sdcard/Download'): break           # the first in the list
        time.sleep(1)
    else: raise AssertionError('nothing was saved')
    time.sleep(5)
    print(adb('shell', 'ls', '-R', '/sdcard/Download').decode())
    assert adb('shell', 'ls', '/sdcard/Download/Kilobyte\\ Pocket').strip(), 'nothing was saved'
    assert p.wait(400) == 0

    at = f'10.0.2.2:{h.server_port}'
    p = run('tap', '200', '150', 'run', '60', 'type', f'{at}/\n', 'run', '3500', 'ppm', 'b.ppm', 'key', '0x26', 'run', '60', 'type', f'{at}/words.txt\n', 'run', '2500', 'ppm', 'c.ppm', 'key', '0x26', 'run', '60', 'type', '127.0.0.1:7755/\n', 'run', '2000', 'ppm', 'd.ppm', 'key', '0x26', 'run', '60')
    time.sleep(12); shot('8-busy')
    assert p.wait(400) == 0
    print(Page.seen)
    assert any(s[0] == '/p.svg' for s in Page.seen) and any(s[0] == '/words.txt' for s in Page.seen)
    b = open('b.ppm', 'rb').read()[15:]
    assert sum(x < 64 for x in b) > 90000, 'the picture never came'
    # with the phone's screen off, and one from the real internet
    adb('shell', 'input', 'keyevent', 'KEYCODE_SLEEP'); time.sleep(3)
    print(adb('shell', 'dumpsys', 'power').decode().split('mWakefulness=')[1][:12])
    Page.seen.clear()
    p = run('tap', '200', '150', 'run', '60', 'type', f'{at}/dark\n', 'run', '3500', 'ppm', 'e.ppm', 'key', '0x26', 'run', '60', 'type', 'example.com\n', 'run', '3000', 'ppm', 'f.ppm', 'key', '0x26', 'run', '60')
    assert p.wait(400) == 0
    adb('shell', 'input', 'keyevent', 'KEYCODE_WAKEUP'); adb('shell', 'wm', 'dismiss-keyguard'); time.sleep(3)
    assert any(s[0] == '/dark' for s in Page.seen)
    assert sum(x < 64 for x in open('e.ppm', 'rb').read()[15:]) > 90000, 'the picture never came with the screen off'
    adb('shell', 'cmd', 'statusbar', 'expand-notifications'); time.sleep(2); shot('9-notification'); adb('shell', 'cmd', 'statusbar', 'collapse')
    tap('^Settings$'); tap('^Quit$'); time.sleep(4)
    l = adb('shell', 'ps', '-A', '-o', 'NAME').decode()
    assert 'libpocketlink' not in l and P + ':pages' not in l and 'LinkService' not in adb('shell', 'dumpsys', 'activity', 'services', P).decode(), 'it is still running'
finally:
    for n in 'abcdef':
        if os.path.exists(n + '.ppm'): subprocess.run(['ffmpeg', '-loglevel', 'error', '-y', '-i', n + '.ppm', f'{shots}/psion-{n}.png'])
    with open(shots + '/logcat.txt', 'wb') as f: f.write(adb('logcat', '-d'))
l = open(shots + '/logcat.txt', errors='replace').read()
assert not re.search(r'FATAL EXCEPTION.*\n.*Process: uk\.kilobyte|Fatal signal.*(pocket|kilobyte)|Force finishing.*uk\.kilobyte', l), 'something fell over'       # (of ours: Google's do now and then)
print('Android works')
