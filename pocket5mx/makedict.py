#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
"""Packs a Hunspell dictionary for the spell checker: makedict.py index.aff index.dic > dict.inc
(The British one from SCOWL, as in npm's dictionary-en-gb.) What it makes is a net of letters: words that begin the same share the
beginning, and words that end the same share the end."""
import re, sys
from collections import defaultdict
aff = defaultdict(list); cross = {}
for l in open(sys.argv[1], encoding='utf-8'):
    p = l.split()
    if len(p) >= 4 and p[0] in ('PFX', 'SFX'):
        if len(p) == 4 and p[2] in 'YN' and p[3].isdigit(): cross[p[1]] = p[2] == 'Y'; continue
        add = '' if p[3] == '0' else p[3].split('/')[0]
        cond = p[4] if len(p) > 4 else '.'
        aff[p[1]].append((p[0], '' if p[2] == '0' else p[2], add, re.compile(('^' + cond) if p[0] == 'PFX' else (cond + '$'))))
def apply(w, f):
    for kind, strip, add, cond in aff.get(f, ()):
        if not cond.search(w): continue
        if kind == 'SFX' and w.endswith(strip): yield (w[:len(w) - len(strip)] if strip else w) + add
        if kind == 'PFX' and w.startswith(strip): yield add + w[len(strip):]
kindof = {f: r[0][0] for f, r in aff.items()}
words = set(); hidden = set()
for l in list(open(sys.argv[2], encoding='utf-8'))[1:]:
    w, _, flags = l.strip().partition('/')
    flags = flags.split()[0] if flags else ''
    if 'c' in flags or not w: continue
    all_ = {w}
    for f in flags:
        if kindof.get(f) == 'SFX': all_ |= set(apply(w, f))
    more = set()
    for f in flags:
        if kindof.get(f) == 'PFX':
            for b in (all_ if cross[f] else {w}): more |= set(apply(b, f))
    words |= all_ | more
    if '!' in flags: hidden |= all_ | more           # right, but never to be offered
def fine(w):
    if any(c.isdigit() for c in w) or len(w) > 30: return False
    try: w.encode('latin-1')
    except UnicodeEncodeError: return False
    return True
words = {w.replace('\u2019', "'") for w in words}
words = {w for w in words if fine(w)}
# Anything can have 's after it, so those needn't be in it.
words = sorted(w for w in words if not (w.endswith("'s") and w[:-2] in words))
# Few accented ones are there; the plain ones people type are too. ("cafe", "resume")
# Built from the end back, with the same ends made one.
class Node:
    __slots__ = ('out', 'end', 'at')
    def __init__(s): s.out = {}; s.end = 0; s.at = None
root = Node(); seen = {}; path = [(None, root)]; was = ''
def fold(n):
    while len(path) > n + 1:
        c, node = path.pop()
        k = (node.end, tuple((a, id(b)) for a, b in node.out.items()))
        path[-1][1].out[c] = seen.setdefault(k, node)
for w in words:
    n = 0
    while n < min(len(w), len(was)) and w[n] == was[n]: n += 1
    fold(n)
    for c in w[n:]: x = Node(); path[-1][1].out[c] = x; path.append((c, x))
    path[-1][1].end = 2 if w in hidden else 1
    was = w
fold(0)
# Each node's a row of edges: 8 bits of letter, 1 the last here, 1 a word can end after it, 1 but it's not one to offer, and 21 of where it goes (0: nowhere).
order = []; stack = [root]; at = 1
while stack:
    n = stack.pop()
    if n.at is not None or not n.out: continue
    n.at = at; at += len(n.out); order.append(n)
    stack += list(n.out.values())[::-1]
edges = [0]
for n in order:
    assert n.at == len(edges)
    l = list(n.out.items())
    for i, (c, t) in enumerate(l): edges.append(ord(c) | (i == len(l) - 1) << 8 | (t.end > 0) << 9 | (t.end > 1) << 10 | (t.at or 0) << 11)
sys.stderr.write(f'{len(words)} words, {len(edges)} edges\n')
print('// Made by makedict.py from the British dictionary of SCOWL, http://wordlist.aspell.net, whose words have these terms:')
print("""// Copyright 2000-2018 by Kevin Atkinson. Permission to use, copy, modify, distribute and sell these word lists, the associated
// scripts, the output created from the scripts, and its documentation for any purpose is hereby granted without fee, provided that
// the above copyright notice appears in all copies and that both that copyright notice and this permission notice appear in
// supporting documentation. Kevin Atkinson makes no representations about the suitability of this array for any purpose. It is
// provided "as is" without express or implied warranty.
// Its affixes are from Geoff Kuenning's Ispell, Copyright 1993, and it draws on others' lists: see dict-LICENCE.txt.""")
print('static const uint32_t NET[] = {')
for i in range(0, len(edges), 24): print(','.join(map(str, edges[i:i + 24])) + ',')
print('};')
