# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
"""Who may use the web server: the settings and the Psions that are paired, the encryption between them and here, and a watch
on whoever keeps trying the door."""
import hashlib, hmac, ipaddress, json, os, secrets, struct, time
from cryptography.exceptions import InvalidTag
from cryptography.hazmat.primitives.asymmetric.x25519 import X25519PrivateKey, X25519PublicKey
from cryptography.hazmat.primitives.ciphers.aead import ChaCha20Poly1305
from cryptography.hazmat.primitives.serialization import Encoding, PublicFormat

PAIRING = b'pairing\0'
LETTERS = '0123456789ABCDEFGHJKMNPQRSTVWXYZ'       # none that look like others
CODE_LASTS = 15 * 60


def derive(ck, data, n):
    t = hmac.digest(ck, data, 'sha256')
    out = [hmac.digest(t, b'\1', 'sha256')]
    while len(out) < n:
        out.append(hmac.digest(t, out[-1] + bytes([len(out) + 1]), 'sha256'))
    return out


def nonce(n):
    return bytes(4) + struct.pack('<Q', n)


class Tunnel:
    """Noise_NNpsk0_25519_ChaChaPoly_SHA256: the end that answers. pocket5mx/tunnel.cpp has the other."""
    def __init__(self, start, key, fresh=None):
        """start is what the Psion sent. InvalidTag if it doesn't have the same key."""
        self.h = self.ck = hashlib.sha256(b'Noise_NNpsk0_25519_ChaChaPoly_SHA256').digest()
        ident, theirs, tag = start[:8], start[8:40], start[40:]
        self.mix(b'POCKET2' + ident)
        self.ck, b, self.k = derive(self.ck, key, 3)
        self.mix(b)
        self.mix(theirs)
        self.mix_key(theirs)
        ChaCha20Poly1305(self.k).decrypt(nonce(0), tag, self.h)
        self.mix(tag)
        mine = X25519PrivateKey.from_private_bytes(fresh) if fresh else X25519PrivateKey.generate()
        e = mine.public_key().public_bytes(Encoding.Raw, PublicFormat.Raw)
        self.mix(e)
        self.mix_key(e)
        try:
            self.mix_key(mine.exchange(X25519PublicKey.from_public_bytes(theirs)))
        except ValueError:
            raise InvalidTag
        self.reply = e + ChaCha20Poly1305(self.k).encrypt(nonce(0), b'', self.h)
        there, here = derive(self.ck, b'', 2)
        self.key, i = derive(self.ck, b"Kilobyte Pocket's own", 2)
        self.id = i[:8]                 # with key, what pairing makes
        self.ins, self.outs = ChaCha20Poly1305(there), ChaCha20Poly1305(here)
        self.sent = self.had = 0
        del self.ck, self.k

    def mix(self, b):
        self.h = hashlib.sha256(self.h + b).digest()

    def mix_key(self, b):
        self.ck, self.k = derive(self.ck, b, 2)

    def seal(self, b):
        n = self.sent
        self.sent += 1
        return struct.pack('<I', n) + self.outs.encrypt(nonce(n), b, None)

    def open(self, b):
        """None if it isn't right, or it has come before."""
        if len(b) < 20:
            return None
        n, = struct.unpack('<I', b[:4])
        if n < self.had or n == 0xFFFFFFFF:
            return None
        try:
            r = self.ins.decrypt(nonce(n), b[4:], None)
        except InvalidTag:
            return None
        self.had = n + 1
        return r


def code_key(code):
    return hashlib.sha256(b'Kilobyte Pocket pairing ' + code.replace('-', '').encode()).digest()


def network(who):
    """Someone's address, or the part of it that's all theirs."""
    a = ipaddress.ip_address(who.split('%')[0])
    a = getattr(a, 'ipv4_mapped', None) or a
    return str(a) if a.version == 4 else str(ipaddress.ip_network((a, 64), False))


def at_home(who):
    a = ipaddress.ip_address(who.split('%')[0])
    a = getattr(a, 'ipv4_mapped', None) or a
    return a.is_private or a.is_loopback or a.is_link_local or (a.version == 4 and a in ipaddress.ip_network('100.64.0.0/10'))


class Watch:
    """Keeps out whoever gets it wrong too often: for a quarter of an hour, then twice that, and so on up to a day."""
    MOST = 8

    def __init__(self):
        self.wrong = {}

    def out(self, who):
        return self.wrong.get(network(who), (0, 0))[1] > time.time()

    def fail(self, who):
        now = time.time()
        if len(self.wrong) > 5000:
            self.wrong = {k: v for k, v in self.wrong.items() if now - v[2] < 3600} if len(self.wrong) < 50000 else {}
        n, _, last = self.wrong.get(network(who), (0, 0, now))
        n = n + 1 if now - last < 86400 else 1
        self.wrong[network(who)] = (n, now + min(86400, 900 * 2 ** (n - self.MOST)) if n >= self.MOST else 0, now)

    def fine(self, who):
        self.wrong.pop(network(who), None)

    def kept_out(self):
        now = time.time()
        return sorted((k, v[0], v[1]) for k, v in self.wrong.items() if v[1] > now)


class Settings:
    USUAL = {'password': None, 'psions': [], 'internet': False, 'home': False, 'search': '', 'brave': '', 'marginalia': '', 'searxng': '', 'off': [], 'engines': [], 'afresh': False, 'pictures': True, 'files': True,
             'heavy': True, 'blocked': ''}

    def __init__(self, folder):
        self.path = os.path.join(folder, 'settings.json')
        self.all = dict(self.USUAL)
        try:
            with open(self.path, encoding='utf-8') as f:
                self.all.update(json.load(f))
        except FileNotFoundError:
            pass
        self.code = None                # the pairing code that's out, the name that's for, and until when
        self.changed = 0

    def __getitem__(self, k):
        return self.all[k]

    def __setitem__(self, k, v):
        self.all[k] = v
        self.save()

    def save(self):
        new = self.path + '.new'
        with open(os.open(new, os.O_WRONLY | os.O_CREAT | os.O_TRUNC, 0o600), 'w', encoding='utf-8') as f:
            json.dump(self.all, f, indent=1)
            f.flush()
            os.fsync(f.fileno())
        os.replace(new, self.path)
        self.changed = time.time()

    # ------------------------------------------------ the settings page's password

    @staticmethod
    def mash(password, salt):
        return hashlib.scrypt(password.encode(), salt=salt, n=1 << 14, r=8, p=1, dklen=32).hex()

    def set_password(self, password):
        salt = os.urandom(16)
        self['password'] = [salt.hex(), self.mash(password, salt)]

    def new_password(self):
        p = '-'.join(''.join(secrets.choice('abcdefghjkmnpqrstvwxyz23456789') for _ in range(4)) for _ in range(3))
        self.set_password(p)
        return p

    def password_is(self, password):
        if not self['password']:
            return False
        salt, right = self['password']
        return hmac.compare_digest(self.mash(password[:200], bytes.fromhex(salt)), right)

    # ------------------------------------------------ Psions

    def new_code(self, name=''):
        c = ''.join(secrets.choice(LETTERS) for _ in range(12))
        self.code = ('-'.join((c[:4], c[4:8], c[8:])), name, time.time() + CODE_LASTS)
        return self.code[0]

    def live_code(self):
        if self.code and self.code[2] < time.time():
            self.code = None
        return self.code

    def psion(self, ident):
        return next((p for p in self['psions'] if p['id'] == ident), None)

    def key(self, ident):
        """What a Psion that says it's this one has to prove that it has, or None."""
        if ident == PAIRING:
            return code_key(self.code[0]) if self.live_code() else None
        p = self.psion(ident.hex())
        return bytes.fromhex(p['key']) if p and not p.get('paused') else None

    def pair(self, tunnel):
        """It has proved that it has the code: that's done with, and it's known by its own key from now on."""
        name = self.code[1] if self.code else ''
        self.code = None
        n = len(self['psions']) + 1
        p = {'id': tunnel.id.hex(), 'key': tunnel.key.hex(), 'name': name or ('Psion' if n == 1 else f'Psion {n}'), 'added': int(time.time()), 'seen': 0, 'from': ''}
        self.all['psions'].append(p)
        self.save()
        return p

    def seen(self, ident, who):
        if p := self.psion(ident):
            p['seen'], p['from'] = int(time.time()), who
            self.save()
