#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
"""What the web server might send, packed by the server's own code, for the tests: make-pages.py OUT."""
import os, random, struct, sys
sys.dont_write_bytecode = True
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'server'))
from pocketweb import deflate, letters, pack, split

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
answers.append(message('E', b'Something went wrong'))
with open(sys.argv[1], 'wb') as f:
    for a in answers:
        f.write(struct.pack('<I', len(a)) + a)
print(len(answers), 'answers')
