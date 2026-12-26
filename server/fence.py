# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
"""Everything that Chromium opens goes through here, so that nothing on the web can use it to get at what's on the network at
home: the router, say. It looks at the address that a name really turns out to be, each time."""
import asyncio, ipaddress, re, socket, urllib.parse

NEVER = [ipaddress.ip_network(n) for n in ('64:ff9b::/96', '64:ff9b:1::/48', '2002::/16', '2001::/32')]        # IPv4 addresses in disguise


def kind(address):
    """'web' for the internet, 'home' for a private network, or 'no' for what's never to be opened."""
    a = ipaddress.ip_address(address.split('%')[0])
    a = getattr(a, 'ipv4_mapped', None) or a
    if a.is_loopback or a.is_link_local or a.is_unspecified or a.is_multicast or a.is_reserved or any(a.version == n.version and a in n for n in NEVER):
        return 'no'
    return 'web' if a.is_global else 'home'


class Fence:
    def __init__(self, own_ports=()):
        self.home = set()               # names on the home network that a Psion has asked for itself, if that's allowed
        self.why = {}                   # what went wrong with the last try at each
        self.last = None                # and with any of them
        self.own_ports = own_ports
        self.server = None

    async def start(self):
        self.server = await asyncio.start_server(self.call, '127.0.0.1', 0, limit=1 << 18)
        self.port = self.server.sockets[0].getsockname()[1]

    @staticmethod
    async def find(host, port):
        return list(dict.fromkeys(i[4][0] for i in await asyncio.get_running_loop().getaddrinfo(host, port, type=socket.SOCK_STREAM)))

    async def is_home(self, host):
        try:
            return any(kind(a) == 'home' for a in await self.find(host, 80))
        except (OSError, UnicodeError):
            return False

    async def connect(self, host, port):
        host = host.strip('[]').rstrip('.').lower()
        if len(self.why) > 1000:
            self.why.clear()
        self.why.pop(host, None)
        try:
            there = await asyncio.wait_for(self.find(host, port), 15)
        except (OSError, UnicodeError, asyncio.TimeoutError):
            self.why[host] = self.last = 'name'
            return None
        fine = [a for a in there if kind(a) == 'web' or (kind(a) == 'home' and host in self.home)]
        if not fine:
            self.why[host] = self.last = 'home' if any(kind(a) == 'home' for a in there) else 'no'
            return None
        why = 'refused'
        for a in fine[:4]:
            try:
                r, w = await asyncio.wait_for(asyncio.open_connection(a, port, limit=1 << 18), 12)
            except asyncio.TimeoutError:
                why = 'late'
                continue
            except OSError:
                continue
            if port in self.own_ports and w.get_extra_info('peername')[0] == w.get_extra_info('sockname')[0]:
                w.close()
                why = 'no'
                continue
            return r, w
        self.why[host] = self.last = why
        return None

    @staticmethod
    async def pour(r, w, most=None):
        try:
            while most is None or most > 0:
                b = await r.read(65536 if most is None else min(65536, most))
                if not b:
                    break
                if most is not None:
                    most -= len(b)
                w.write(b)
                await w.drain()
            if most is None and w.can_write_eof():
                w.write_eof()
        except (OSError, RuntimeError):
            pass

    async def call(self, reader, writer):
        out = None
        try:
            head = (await asyncio.wait_for(reader.readuntil(b'\r\n\r\n'), 60)).decode('latin-1')
            first, _, rest = head.partition('\r\n')
            method, target, _ = first.split(' ')
            if method == 'CONNECT':
                host, _, port = target.rpartition(':')
                out = await self.connect(host, int(port))
                writer.write(b'HTTP/1.1 200 OK\r\n\r\n' if out else b'HTTP/1.1 502 No\r\nContent-Length: 0\r\nConnection: close\r\n\r\n')
                if not out:
                    return
                await asyncio.gather(self.pour(reader, out[1]), self.pour(out[0], writer))
                return
            u = urllib.parse.urlsplit(target)
            out = await self.connect(u.hostname, u.port or 80) if u.scheme == 'http' and u.hostname else None
            if not out:
                writer.write(b'HTTP/1.1 502 No\r\nContent-Length: 0\r\nConnection: close\r\n\r\n')
                return
            # One question to a call, so that the next can't go to the wrong place.
            keep = [l for l in rest.split('\r\n') if l and not re.match(r'(proxy-[a-z]+|connection|keep-alive|upgrade)\s*:', l, re.I)]
            size = next((int(l.split(':', 1)[1]) for l in keep if l.lower().startswith('content-length:')), 0)
            whole = any(l.lower().startswith('transfer-encoding:') for l in keep)
            out[1].write('\r\n'.join([f"{method} {urllib.parse.urlunsplit(('', '', u.path or '/', u.query, ''))} HTTP/1.1", *keep, 'Connection: close', '', '']).encode('latin-1'))

            async def back():
                h = (await out[0].readuntil(b'\r\n\r\n')).decode('latin-1').split('\r\n')
                writer.write('\r\n'.join([l for l in h[:-2] if not re.match(r'(connection|keep-alive|proxy-connection)\s*:', l, re.I)] + ['Connection: close', '', '']).encode('latin-1'))
                await self.pour(out[0], writer)
            body = asyncio.create_task(self.pour(reader, out[1], None if whole else size))
            try:
                await back()
            finally:
                body.cancel()
        except (OSError, ValueError, asyncio.TimeoutError, asyncio.IncompleteReadError, asyncio.LimitOverrunError):
            pass
        finally:
            for w in (writer, out and out[1]):
                if w:
                    w.close()
