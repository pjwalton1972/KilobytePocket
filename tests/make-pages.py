#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
"""What the web server might send, packed by the server's own code, for the tests: make-pages.py OUT."""
import io, os, random, struct, sys, zipfile, zlib
sys.dont_write_bytecode = True
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'server'))
from pocketweb import BLOCK, File, deflate, dosName, letters, pack, split

random.seed(4)
num = lambda n: ''.join(chr(48 + (n >> s & 63)) for s in (12, 6, 0))
words = 'the quick brown fox jumps over a lazy dog \u201cand\u201d caf\u00e9 \u2192 \u4f60 pocket-computers supercalifragilisticexpialidocious 1999'.split()


def page(size, links, boxes, pics):
    got = {'title': 'Page \u2013 %d' % size, 'url': 'http://a.example/%d' % size, 'links': ['http://a.example/link%d' % i for i in range(links)],
           'fields': [{'kind': 'tcrsb'[i % 5], 'value': ['words', '1', '0', '1', 'Press'][i % 5], 'hint': 'hint', 'group': 'g' if i % 5 == 2 else '', 'options': ['One', 'Two', 'Three'] * (1 + i) if i % 5 == 3 else []} for i in range(boxes)],
           'pics': [{'alt': 'A picture of something', 'w': 300 + i * 50, 'h': 200} for i in range(pics)]}
    out = []
    while sum(map(len, out)) < size:
        s = '\x01' + random.choice('ppppp123ABCDqnch')
        for _ in range(random.randrange(1, 60)):
            r = random.random()
            w = random.choice(words)
            if links and r < .08:
                w = '\x02' + num(random.randrange(links)) + w + ' ' + random.choice(words) + '\x03'
            elif boxes and r < .1:
                w = '\x06' + num(random.randrange(boxes))
            elif pics and r < .11:
                w = '\x07' + num(random.randrange(pics))
            elif r < .15:
                w = '\x04' + w + '\x05'
            elif r < .152:
                w = 'x' * 200
            s += w + random.choice(['', ' ', ' ', ' ', ' '])
        out.append(s)
    got['body'] = '\n'.join(out)
    return got


def message(kind, data):
    return kind.encode() + struct.pack('<I', len(data)) + data


answers = []
for size, links, boxes, pics in ((300, 2, 0, 0), (4000, 30, 12, 3), (100000, 200, 40, 5), (0, 0, 0, 0)):
    got = page(size, links, boxes, pics)
    parts = split(letters(got['body']))
    assert ''.join(parts).replace('\n', '') == letters(got['body']).replace('\n', ''), 'a part is missing'
    for part in range(1, len(parts) + 1):
        data, used = pack(got, 1234, part)
        a = message('P', deflate(data))
        for i, n in enumerate(used[:3]):
            w, h = 200 + n * 13, 90 + n * 7
            a += message('I', struct.pack('<HHH', i, w, h) + deflate(bytes(random.choice((0, 0, 255, 0x1B)) for _ in range((w + 3) // 4 * h))))
        answers.append(a + message('D', b''))
# Files: one, and what's in a zip, some with awkward names.
z = io.BytesIO()
with zipfile.ZipFile(z, 'w', zipfile.ZIP_DEFLATED) as f:
    for name, data in (('a/Long name here.text', b'hello' * 5000), ('b/long name here.text', b'x'), ('../con', b''), ('\u4f60.\u597d', b'y'), ('big', b'0' * (1 << 20) + b'1')):
        f.writestr(name, data)
for file in (File('some.program.com', 'http://a.example/', random.randbytes(40000), 40000), File('Things (2).zip', 'http://a.example/', z.getvalue(), 0)):
    page_, _ = pack(file.page(), file.number, 1)
    answers.append(message('P', deflate(page_)) + message('D', b''))
    a = b''
    for n, (count, folder, name, data) in enumerate(file.wanted('all' if file.inside else 'it')):
        a += message('F', struct.pack('<IIHH', len(data), zlib.crc32(data), n, count) + name.encode() + b'\0' + folder.encode() + b'\0')
        a += b''.join(message('B', deflate(data[i:i + BLOCK])) for i in range(0, len(data), BLOCK))
    answers.append(a + message('D', b''))
assert [n for n, _, _ in file.inside] == ['LONG_NAM.TEX', 'LONG_N~1.TEX', '_CON', 'FILE'] and file.odd == 1 and file.folder == 'THINGS_2'
assert dosName('COM1.exe', set()) == '_COM1.EXE' and dosName('..\\..\\x y.z', set()) == 'X_Y.Z' and dosName('.', set()) == 'FILE'
# And what a server shouldn't say.
for name, folder in ((b'../X', b''), (b'', b''), (b'A.B.C', b'D'), (b'A', b'TOOLONGNAME'), (b'a b', b'')):
    answers.append(message('F', struct.pack('<IIHH', 1, 2, 0, 1) + name + b'\0' + folder + b'\0') + message('B', deflate(b'z')) + message('D', b''))
answers.append(message('F', struct.pack('<IIHH', 5, 2, 0, 1) + b'WRONG.SUM\0\0') + message('B', deflate(b'hello')) + message('D', b''))
answers.append(message('E', b'Something went wrong'))
with open(sys.argv[1], 'wb') as f:
    for a in answers:
        f.write(struct.pack('<I', len(a)) + a)
print(len(answers), 'answers')
