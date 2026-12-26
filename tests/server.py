# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
"""The web server's lock: server.py PATH-TO-TUNNEL. That its encryption is the Psion's, and that it lets in who it should and
nobody else. It doesn't need Chromium."""
import asyncio, os, re, struct, subprocess, sys, tempfile, time, urllib.parse
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'server'))
sys.dont_write_bytecode = True
import fence, pocketweb, secure
from cryptography.hazmat.primitives.asymmetric.x25519 import X25519PrivateKey, X25519PublicKey
from cryptography.hazmat.primitives.ciphers.aead import ChaCha20Poly1305
from cryptography.hazmat.primitives.serialization import Encoding, PublicFormat
import hashlib

PORT, SETTINGS = 17755, 17756


def need(ok, what):
    if not ok:
        print('wrong:', what)
        os._exit(1)


class Psion(secure.Tunnel):
    """The end that calls."""
    def __init__(self, ident, key):
        self.h = self.ck = hashlib.sha256(b'Noise_NNpsk0_25519_ChaChaPoly_SHA256').digest()
        self.mix(b'POCKET2' + ident)
        self.ck, b, self.k = secure.derive(self.ck, key, 3)
        self.mix(b)
        self.mine = X25519PrivateKey.generate()
        e = self.mine.public_key().public_bytes(Encoding.Raw, PublicFormat.Raw)
        self.mix(e)
        self.mix_key(e)
        tag = ChaCha20Poly1305(self.k).encrypt(secure.nonce(0), b'', self.h)
        self.mix(tag)
        self.start = ident + e + tag

    def finish(self, r):
        self.mix(r[:32])
        self.mix_key(r[:32])
        self.mix_key(self.mine.exchange(X25519PublicKey.from_public_bytes(r[:32])))
        ChaCha20Poly1305(self.k).decrypt(secure.nonce(0), r[32:], self.h)
        there, here = secure.derive(self.ck, b'', 2)
        self.key, i = secure.derive(self.ck, b"Kilobyte Pocket's own", 2)
        self.id = i[:8]
        self.ins, self.outs, self.sent, self.had = ChaCha20Poly1305(here), ChaCha20Poly1305(there), 0, 0


async def piece(reader):
    while True:
        raw = (await asyncio.wait_for(reader.readuntil(b'\x7e'), 10))[:-1]
        b = re.sub(b'\x7d(.)', lambda m: bytes([m.group(1)[0] ^ 0x20]), raw, flags=re.S)
        if len(b) > 5:
            return b[:-2]


async def call(ident, key, ask='H', keep=False):
    """What comes back, or None if it hung up; and with keep, the call itself."""
    r, w = await asyncio.open_connection('127.0.0.1', PORT)
    try:
        p = Psion(ident, key)
        w.write(pocketweb.frame(ord('N'), 0, 0, p.start))
        b = await piece(r)
        need(b[0] == ord('n'), 'an answer to who it is')
        p.finish(b[4:])
        w.write(pocketweb.frame(ord('Q'), 1, 0, f'POCKET1\nme\np\n{ask}'.encode(), p))
        got = []
        while not got or got[-1][0] not in b'DE':
            b = await piece(r)
            need(b[0] == ord('C'), "something that isn't in the tunnel")
            b = p.open(b[1:])
            need(b is not None, 'a piece')
            got.append((b[0], b[4:]))
        return (got, p, r, w) if keep else (got, p)
    except (asyncio.IncompleteReadError, ConnectionError):
        return None
    finally:
        if not keep:
            w.close()


async def page(method, path, form=None, cookie='', **head):
    r, w = await asyncio.open_connection('127.0.0.1', SETTINGS)
    b = urllib.parse.urlencode(form or {}).encode()
    head = {'Host': f'127.0.0.1:{SETTINGS}', 'Cookie': 'pocket=' + cookie, 'Content-Length': len(b), **{k.replace('_', '-'): v for k, v in head.items()}}
    w.write('\r\n'.join([f'{method} {path} HTTP/1.1', *(f'{k}: {v}' for k, v in head.items()), '', '']).encode() + b)
    t = (await r.read()).decode()
    w.close()
    c = re.search(r'Set-Cookie: pocket=([\w-]+)', t)
    return int(t.split(' ')[1]) if t else 0, t, c and c.group(1)


async def main(tunnel):
    # The same numbers give the same thing on both ends.
    v = [bytes.fromhex(x) for x in subprocess.run([tunnel, 'vector'], capture_output=True, text=True, check=True).stdout.splitlines()]
    t = secure.Tunnel(v[0], secure.code_key('ABCD-EFGH-JKM2'), bytes(200 - i for i in range(32)))
    need(t.reply == v[1] and t.id + t.key == v[2] and t.open(v[3]) == b'hello' and t.open(v[3]) is None and t.open(v[4]) == b'' and t.seal(b'and hello') == v[5], 'both ends should agree')

    # What may be opened.
    for a, k in {'8.8.8.8': 'web', '2606:4700::1': 'web', '192.168.1.1': 'home', '10.1.2.3': 'home', '172.20.0.1': 'home', '100.100.1.1': 'home', 'fd00::1': 'home', '127.0.0.1': 'no', '127.9.9.9': 'no', '0.0.0.0': 'no',
                 '169.254.169.254': 'no', '::1': 'no', '::ffff:127.0.0.1': 'no', '::ffff:192.168.1.1': 'home', 'fe80::1': 'no', '64:ff9b::c0a8:101': 'no', '2002:c0a8:101::1': 'no', '224.0.0.1': 'no', '255.255.255.255': 'no'}.items():
        need(fence.kind(a) == k, f'{a} is {fence.kind(a)}')
    w = secure.Watch()
    for i in range(8):
        need(not w.out('5.6.7.8'), 'kept out too soon')
        w.fail('5.6.7.8')
    need(w.out('5.6.7.8') and not w.out('5.6.7.9'), 'keeping one out')
    for i in range(8):
        w.fail(f'2001:db8:1:2::{i}')
    need(w.out('2001:db8:1:2:ffff::1') and not w.out('2001:db8:1:3::1'), 'someone with a lot of addresses')

    with tempfile.TemporaryDirectory() as d:
        o = type('O', (), dict(port=PORT, settings_port=SETTINGS, listen='127.0.0.1', browser='/bin/false', browser_option=[], data=d))
        s = pocketweb.Server(o)
        run = asyncio.create_task(s.run())
        for _ in range(100):
            await asyncio.sleep(0.05)
            if os.path.exists(os.path.join(d, 'control')):
                break
        await asyncio.sleep(0.1)
        # Pairing: only with the code, only once, and only while it lasts.
        P = secure.PAIRING
        need(await call(P, secure.code_key('ABCDEFGHJKM2')) is None, 'pairing with no code out')
        code = s.settings.new_code('Test')
        need(await call(P, secure.code_key('ABCDEFGHJKM2')) is None, 'the wrong code')
        got, p = await call(P, secure.code_key(code))
        need(got[-1][0] == ord('D') and len(s.settings['psions']) == 1 and s.settings['psions'][0]['name'] == 'Test', 'pairing')
        need(await call(P, secure.code_key(code)) is None, 'the same code again')
        code = s.settings.new_code()
        s.settings.code = (code, '', time.time() - 1)
        need(await call(P, secure.code_key(code)) is None, 'an old code')
        s.watch.wrong.clear()
        # And from then on.
        need((await call(p.id, p.key))[0][-1][0] == ord('D'), 'a Psion that is paired')
        need(await call(p.id, bytes(32)) is None and await call(b'12345678', p.key) is None, "one that isn't who it says")
        need(secure.Settings(d).psion(p.id.hex()) is not None and os.stat(os.path.join(d, 'settings.json')).st_mode & 0o77 == 0, 'what was saved')
        got, _ = await call(p.id, p.key, 'O https://www.youtube.com/')
        need(any(k == ord('P') for k, _ in got), 'a page')
        # Someone who recorded a whole call and plays it back gets nothing done.
        q = Psion(p.id, p.key)
        r, w = await asyncio.open_connection('127.0.0.1', PORT)
        first = pocketweb.frame(ord('N'), 0, 0, q.start)
        w.write(first)
        q.finish((await piece(r))[4:])
        second = pocketweb.frame(ord('Q'), 1, 0, b'POCKET1\nme\n\nH', q)
        w.write(second)
        need(q.open((await piece(r))[1:]) is not None, 'the call that was recorded')
        w.close()
        opened = s.settings.psion(p.id.hex())['seen'] = 0
        r, w = await asyncio.open_connection('127.0.0.1', PORT)
        w.write(first + second)
        need((await piece(r))[0] == ord('n'), 'its beginning')
        try:
            await asyncio.wait_for(r.readuntil(b'\x7e' + b'C'), 1)
            need(False, 'an answer to a recording')
        except asyncio.TimeoutError:
            pass
        need(s.settings.psion(p.id.hex())['seen'] == opened, 'taking a recording for the real one')
        w.close()
        # The older Pocket is told, and rubbish does no harm.
        r, w = await asyncio.open_connection('127.0.0.1', PORT)
        w.write(pocketweb.frame(ord('Q'), 1, 0, b'POCKET1\nme\n\nO x'))
        need(b'newer version' in await piece(r), 'the older Pocket')
        w.close()
        for i in range(60):
            r, w = await asyncio.open_connection('127.0.0.1', PORT)
            w.write(os.urandom(3000) + pocketweb.frame(b'NQCRAX'[i % 6], i, i, os.urandom(i)) + b'\x7e' * i)
            w.close()
        await asyncio.sleep(0.3)
        s.watch.wrong.clear()
        # The settings page.
        need('type="password"' in (await page('GET', '/'))[1], 'asking for the password')
        s.settings.set_password('correct horse')
        need((await page('POST', '/login', {'password': 'wrong'}))[2] is None, 'the wrong password')
        me = (await page('POST', '/login', {'password': 'correct horse'}))[2]
        t = (await page('GET', '/', cookie=me))[1]
        proof = re.search(r'name="proof" value="([^"]+)', t).group(1)
        need('Test' in t, 'the settings')
        need((await page('GET', '/', cookie=me, Host='evil.example'))[0] == 403 and (await page('GET', '/', cookie=me, X_Forwarded_For='8.8.8.8'))[0] == 403, 'another name, or a proxy')
        await page('POST', '/remove', {'id': p.id.hex(), 'proof': 'no'}, me)
        await page('POST', '/remove', {'id': p.id.hex(), 'proof': proof}, 'someone')
        need((await page('POST', '/remove', {'id': p.id.hex(), 'proof': proof}, me, Origin='http://evil.example'))[0] == 403, 'another website')
        need(len(s.settings['psions']) == 1, "something that wasn't the person")
        await page('POST', '/rename', {'id': p.id.hex(), 'proof': proof, 'name': '<script>x'}, me)
        t = (await page('GET', '/', cookie=me))[1]
        need('<script' not in t and '&lt;script&gt;x' in t, 'a name with something nasty in it')
        # Pausing and removing hang up at once.
        _, q, r, w = await call(p.id, p.key, keep=True)
        await page('POST', '/pause', {'id': p.id.hex(), 'proof': proof}, me)
        need(await asyncio.wait_for(r.read(), 3) is not None and await call(p.id, p.key) is None, 'pausing')
        await page('POST', '/pause', {'id': p.id.hex(), 'proof': proof}, me)
        need(await call(p.id, p.key), 'letting it in again')
        await page('POST', '/remove', {'id': p.id.hex(), 'proof': proof}, me)
        need(await call(p.id, p.key) is None and not s.settings['psions'], 'removing')
        # From outside: nothing at all, until that's allowed.
        s.watch.wrong.clear()
        code, home = s.settings.new_code(), pocketweb.at_home
        pocketweb.at_home = lambda who: False
        need(await call(P, secure.code_key(code)) is None and s.settings.live_code(), 'someone outside')
        s.settings['internet'] = True
        need(await call(P, secure.code_key(code)), 'someone outside who may')
        pocketweb.at_home = home
        for _ in range(9):
            await call(b'12345678', bytes(32))
        need(await call(secure.PAIRING, secure.code_key(s.settings.new_code())) is None, 'keeping out whoever keeps trying')
        run.cancel()
    print('the lock holds')
    os._exit(0)


asyncio.run(asyncio.wait_for(main(sys.argv[1]), 100))
