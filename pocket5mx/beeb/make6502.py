#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
"""Writes the BBC Micro's 6502 for the ARM710T: make6502.py > 6502.S

Each instruction has 64 bytes to itself, and any more of it is elsewhere, so going to the next is only a sum. Its flags N, Z and C are
the ARM's own from one to the next, so nothing here may set those by accident: comparing with a number that has to be shifted loses C,
for one. While it runs:

  r4  where the next one is, as an address of our own       r9  A     each in the top byte, with nothing under it
  r5  how many cycles are left                              r10 X
  r6  what says which of the memory's been written to       r11 Y
  r7  the table of instructions                             r12 S
  r8  the memory                                            sp  the Cpu, whose order is in cpu6502.h
                                                            lr  8000
r5 is only looked at when it goes somewhere else: with nothing left, that makes what comes next look like FF, which is where that's
seen to. What has decimal numbers in it, and what Acorn never mentioned, is left to Cpu::step()."""
SEG, BASE, MEM, TOUCHED, PC, LEFT, A, X, Y, S, NZC, V, DI, IRQ, STACK = 0, 16, 20, 24, 28, 32, 36, 40, 44, 48, 52, 56, 60, 64, 68
slots, late, count = {}, [], 0
O = []

class Op:
    def __init__(self, code, cycles):
        global count
        self.l, self.out, self.code, self.cycles = [], [], code, cycles
        count += 1; self.n = count
        slots[code] = self
        if cycles: self.o(f'sub r5, r5, #{cycles}')
    def o(self, *s): self.l += s
    def later(self, *s): self.out += s
    def next(self, look=False):
        self.o('ldrb r0, [r4], #1')
        if look: self.o('orr r0, r0, r5, lsr #24')
        self.o('add pc, r7, r0, lsl #6')
    def lab(self, s): return f'{s}{self.n}'

    # ---- where: always r1. True if it could be anywhere, rather than in the first 256 bytes.
    def imm(self): self.o('ldrb r3, [r4], #1')
    def zp(self): self.o('ldrb r1, [r4], #1'); return False
    def zpi(self, r): self.o('ldrb r1, [r4], #1', f'add r1, {r}, r1, lsl #24', 'mov r1, r1, lsr #24'); return False
    def abs(self): self.o('ldrb r1, [r4], #1', 'ldrb r2, [r4], #1', 'orr r1, r1, r2, lsl #8'); return True
    def indexed(self, r, reads):
        self.o(f'add r1, r2, {r}, lsr #24')
        if reads: self.o('eor r2, r2, r1', 'and r2, r2, #0x100', 'sub r5, r5, r2, lsr #8')
        return True
    def absi(self, r, reads): self.o('ldrb r2, [r4], #1', 'ldrb r3, [r4], #1', 'orr r2, r2, r3, lsl #8'); return self.indexed(r, reads)
    def indx(self): self.o('ldrb r1, [r4], #1', 'add r1, r10, r1, lsl #24', 'ldrb r2, [r8, r1, lsr #24]', 'add r1, r1, #0x1000000', 'ldrb r3, [r8, r1, lsr #24]', 'orr r1, r2, r3, lsl #8'); return True
    def indy(self, reads): self.o('ldrb r1, [r4], #1', 'ldrb r2, [r8, r1]', 'add r1, r1, #1', 'and r1, r1, #255', 'ldrb r3, [r8, r1]', 'orr r2, r2, r3, lsl #8'); return self.indexed('r11', reads)
    def find(self, mode, reads=True, index='r10'):
        return [self.indx, self.zp, None, self.abs, lambda: self.indy(reads), lambda: self.zpi(index), lambda: self.absi('r11', reads), lambda: self.absi(index, reads)][mode]()

    # ---- what's there: r3. N and Z are spoilt, but not C.
    def read(self, anywhere):
        if anywhere:
            h, b = self.lab('high'), self.lab('back')
            self.o('tst r1, lr', f'bne {h}', 'ldrb r3, [r8, r1]', b + ':')
            self.later(h + ':', 'mov r0, pc', 'b highRead', f'b {b}')
        else: self.o('ldrb r3, [r8, r1]')
    def write(self, anywhere):       # the low byte of r3, with every flag as it was
        if anywhere:
            h = self.lab('high')
            self.o('mrs r2, cpsr', 'tst r1, lr', f'bne {h}', 'strb r3, [r8, r1]', 'strb lr, [r6, r1, lsr #3]', 'msr cpsr_f, r2')
            self.later(h + ':', 'b highWrite')
        else: self.o('strb r3, [r8, r1]')
    def go(self):                    # to r1, spoiling r2
        self.o('mov r2, r1, lsr #14', 'ldr r2, [sp, r2, lsl #2]', f'str r2, [sp, #{BASE}]', 'add r4, r2, r1')
    def push(self, r, keep='r2'): self.o(f'add {keep}, r8, #0x100', f'strb {r}, [{keep}, r12, lsr #24]', 'sub r12, r12, #0x1000000')
    def pull(self, r, keep='r2'): self.o('add r12, r12, #0x1000000', f'add {keep}, r8, #0x100', f'ldrb {r}, [{keep}, r12, lsr #24]')

def alu(op, how):
    op.o(*{0: ['orr r9, r9, r3, lsl #24', 'teq r9, #0'], 1: ['and r9, r9, r3, lsl #24', 'teq r9, #0'], 2: ['eor r9, r9, r3, lsl #24', 'teq r9, #0'],
        3: ['subcs r3, r3, #0x100', 'adcs r9, r9, r3, ror #8', 'mrs r2, cpsr', f'str r2, [sp, #{V}]'],
        5: ['mov r9, r3, lsl #24', 'teq r9, #0'], 6: ['subs r3, r9, r3, lsl #24'],
        7: ['sbcs r9, r9, r3, lsl #24', 'mrs r2, cpsr', f'str r2, [sp, #{V}]', 'and r9, r9, #0xFF000000', 'teq r9, #0']}[how])

MODES = {0: 6, 1: 3, 2: 2, 3: 4, 4: 5, 5: 4, 6: 4, 7: 4}        # how long reading takes
LENGTH = {0: 2, 1: 2, 3: 3, 4: 2, 5: 2, 6: 3, 7: 3}
for how in range(8):
    for mode in range(8):
        if how == 4:
            if mode == 2: continue
            p = Op(how << 5 | mode << 2 | 1, {0: 6, 1: 3, 3: 4, 4: 6, 5: 4, 6: 5, 7: 5}[mode])
            w = p.find(mode, False); p.o('mov r3, r9, lsr #24'); p.write(w); p.next()
            continue
        p = Op(how << 5 | mode << 2 | 1, MODES[mode])
        if mode == 2: p.imm()
        else: p.read(p.find(mode))
        alu(p, how); p.next()
for r, codes in (('r10', {0xA2: 2, 0xA6: 1, 0xAE: 3, 0xB6: 5, 0xBE: 7}), ('r11', {0xA0: 2, 0xA4: 1, 0xAC: 3, 0xB4: 5, 0xBC: 7})):
    for c, mode in codes.items():
        p = Op(c, MODES[mode])
        if mode == 2: p.imm()
        else: p.read(p.find(mode, True, 'r11' if r == 'r10' else 'r10'))
        p.o(f'mov {r}, r3, lsl #24', f'teq {r}, #0'); p.next()
for r, codes in (('r10', {0x86: 1, 0x8E: 3, 0x96: 5}), ('r11', {0x84: 1, 0x8C: 3, 0x94: 5})):
    for c, mode in codes.items():
        p = Op(c, {1: 3, 3: 4, 5: 4}[mode])
        w = p.find(mode, False, 'r11' if r == 'r10' else 'r10'); p.o(f'mov r3, {r}, lsr #24'); p.write(w); p.next()
for r, codes in (('r10', {0xE0: 2, 0xE4: 1, 0xEC: 3}), ('r11', {0xC0: 2, 0xC4: 1, 0xCC: 3})):
    for c, mode in codes.items():
        p = Op(c, MODES[mode])
        if mode == 2: p.imm()
        else: p.read(p.find(mode))
        p.o(f'subs r3, {r}, r3, lsl #24'); p.next()
for c, mode in {0x24: 1, 0x2C: 3}.items():                       # BIT
    p = Op(c, MODES[mode]); p.read(p.find(mode))
    p.o('mrs r2, cpsr', 'and r2, r2, #0x20000000', 'tst r3, r9, lsr #24', 'orreq r2, r2, #0x40000000', 'tst r3, #0x80', 'orrne r2, r2, #0x80000000', 'msr cpsr_f, r2', 'mov r3, r3, lsl #22', f'str r3, [sp, #{V}]'); p.next()
for how in (0, 1, 2, 3, 6, 7):                                   # to memory and back
    for mode in (1, 3, 5, 7):
        t = {1: 5, 3: 6, 5: 6, 7: 7}[mode]
        p = Op(how << 5 | mode << 2 | 2, t)
        w = p.find(mode, False)
        if w:
            h = p.lab('high')
            if how in (1, 3): p.o('mrs r2, cpsr')
            p.o('tst r1, lr', f'bne {h}')
            p.later(h + ':', f'sub r4, r4, #{LENGTH[mode]}', f'add r5, r5, #{t}', 'b leave1')
        p.o('ldrb r3, [r8, r1]')
        p.o(*{0: ['movs r3, r3, lsl #25', 'mov r2, r3, lsr #24', 'strb r2, [r8, r1]'], 1: ['mov r2, #0', 'adc r2, r2, #0', 'movs r3, r3, lsl #25', 'orr r3, r3, r2, lsl #24', 'mov r2, r3, lsr #24', 'strb r2, [r8, r1]', 'teq r3, #0'],
            2: ['movs r3, r3, lsr #1', 'strb r3, [r8, r1]'], 3: ['mov r2, #0', 'orrcs r2, r2, #0x80', 'movs r3, r3, lsr #1', 'orr r3, r3, r2', 'strb r3, [r8, r1]', 'mov r3, r3, lsl #24', 'teq r3, #0'],
            6: ['sub r3, r3, #1', 'strb r3, [r8, r1]', 'mov r3, r3, lsl #24', 'teq r3, #0'], 7: ['add r3, r3, #1', 'strb r3, [r8, r1]', 'mov r3, r3, lsl #24', 'teq r3, #0']}[how])
        if w: p.o('strb lr, [r6, r1, lsr #3]')
        if w and how in (1, 3): p.l.remove('mrs r2, cpsr')       # (C's still there)
        p.next()
for c, l in {0x0A: ['movs r9, r9, lsl #1'], 0x2A: ['mov r1, #0', 'adc r1, r1, #0', 'movs r9, r9, lsl #1', 'orr r9, r9, r1, lsl #24', 'teq r9, #0'], 0x4A: ['movs r1, r9, lsr #25', 'mov r9, r1, lsl #24'],
        0x6A: ['mov r1, #0', 'orrcs r1, r1, #0x80000000', 'movs r2, r9, lsr #25', 'orr r9, r1, r2, lsl #24', 'teq r9, #0'],
        0xE8: ['add r10, r10, #0x1000000', 'teq r10, #0'], 0xCA: ['sub r10, r10, #0x1000000', 'teq r10, #0'], 0xC8: ['add r11, r11, #0x1000000', 'teq r11, #0'], 0x88: ['sub r11, r11, #0x1000000', 'teq r11, #0'],
        0xAA: ['movs r10, r9'], 0x8A: ['movs r9, r10'], 0xA8: ['movs r11, r9'], 0x98: ['movs r9, r11'], 0xBA: ['movs r10, r12'], 0x9A: ['mov r12, r10'], 0xEA: [],
        0x18: ['mrs r1, cpsr', 'bic r1, r1, #0x20000000', 'msr cpsr_f, r1'], 0x38: ['mrs r1, cpsr', 'orr r1, r1, #0x20000000', 'msr cpsr_f, r1'], 0xB8: ['mov r1, #0', f'str r1, [sp, #{V}]'],
        0x78: [f'ldr r1, [sp, #{DI}]', 'orr r1, r1, #4', f'str r1, [sp, #{DI}]']}.items():
    p = Op(c, 2); p.o(*l); p.next()
def taken(p):                                                    # r1 is how far
    p.o('add r2, r4, r1', 'eor r3, r2, r4', 'and r3, r3, #0x100', 'sub r5, r5, r3, lsr #8', 'sub r5, r5, #1', 'mov r4, r2'); p.next(True)
for c, no in {0x10: 'mi', 0x30: 'pl', 0x90: 'cs', 0xB0: 'cc', 0xD0: 'eq', 0xF0: 'ne'}.items():
    p = Op(c, 2); p.o('ldrsb r1, [r4], #1', f'b{no} {p.lab("no")}'); taken(p); p.o(p.lab('no') + ':'); p.next()
for c, no in {0x50: 'ne', 0x70: 'eq'}.items():
    p = Op(c, 2); p.o('ldrsb r1, [r4], #1', f'ldr r3, [sp, #{V}]', 'mrs r2, cpsr', 'tst r3, #0x10000000'); n = p.lab('no'); p.o(f'b{no} {n}', 'msr cpsr_f, r2'); taken(p); p.o(n + ':', 'msr cpsr_f, r2'); p.next()
p = Op(0x4C, 3); p.abs(); p.go(); p.next(True)
p = Op(0x20, 6); p.abs(); p.o(f'ldr r3, [sp, #{BASE}]', 'sub r3, r4, r3', 'sub r3, r3, #1', 'mov r0, r3, lsr #8'); p.push('r0'); p.push('r3'); p.go(); p.next(True)
p = Op(0x60, 6); p.pull('r1'); p.pull('r3'); p.o('orr r1, r1, r3, lsl #8', 'add r1, r1, #1', 'bic r1, r1, #0x10000'); p.go(); p.next(True)
p = Op(0x48, 3); p.o('mov r3, r9, lsr #24'); p.push('r3'); p.next()
p = Op(0x68, 4); p.pull('r3'); p.o('mov r9, r3, lsl #24', 'teq r9, #0'); p.next()
p = Op(0x08, 3)
p.o('mrs r2, cpsr', f'ldr r3, [sp, #{DI}]', 'orr r3, r3, #0x30', 'and r0, r2, #0x80000000', 'orr r3, r3, r0, lsr #24', 'and r0, r2, #0x60000000', 'orr r3, r3, r0, lsr #29', f'ldr r0, [sp, #{V}]', 'and r0, r0, #0x10000000', 'orr r3, r3, r0, lsr #22'); p.push('r3', 'r0'); p.next()
p = Op(0x28, 4)                                                  # unless something's been waiting, or it's to be decimal
p.pull('r3'); p.o('tst r3, #8', f'bne {p.lab("no")}', f'ldr r2, [sp, #{IRQ}]', 'cmp r2, #0', f'bne {p.lab("no")}', 'and r2, r3, #4', f'str r2, [sp, #{DI}]', 'mov r2, r3, lsl #22', f'str r2, [sp, #{V}]', 'and r2, r3, #3', 'mov r2, r2, lsl #29', 'and r3, r3, #0x80', 'orr r2, r2, r3, lsl #24', 'msr cpsr_f, r2'); p.next()
p.later(p.lab('no') + ':', 'sub r12, r12, #0x1000000', 'sub r4, r4, #1', 'add r5, r5, #4', 'b leave1')

def emit(s): O.append(s if s.endswith(':') or s.startswith('.') else '        ' + s)
print("""@ SPDX-License-Identifier: GPL-3.0-or-later
@ Copyright (C) 2026 Pete Walton
@ Made by make6502.py, which says how it works.
        .text
        .arm
        .global beebRun, beebTable
        .type   beebRun, %function""")
rest = []
def table(name, decimal):
    if not decimal: emit('.balign 64'); emit('beebTable:')
    emit('.balign 64'); emit(name + ':')
    for c in range(256):
        emit(f'.org {name} + {c * 64}')
        p = slots.get(c)
        if c == 0xFF: emit('b nothingLeft'); continue
        if not p or (decimal and (c & 3) == 1 and c >> 5 in (3, 7)): emit('b other'); continue
        if decimal: emit(f'b op{c:02X}'); continue
        emit(f'op{c:02X}:')
        room, k = 16, sum(not x.endswith(':') for x in p.l)
        if k <= room: [emit(x) for x in p.l]
        else:
            n = i = 0
            while n < room - 1: n += not p.l[i].endswith(':'); i += 1
            [emit(x) for x in p.l[:i]]; emit(f'b more{p.n}')
            rest.extend([f'more{p.n}:'] + p.l[i:])
        rest.extend(p.out)
    emit(f'.org {name} + {256 * 64}')
table('table', False); table('decimal', True)
for x in rest: emit(x)
R = 'r9, r10, r11, r12'
for x in f"""highRead:
mrs r2, cpsr
sub r3, r1, #0xFC00
cmp r3, #0x300
blo readOutside
mov r3, r1, lsr #14
and r3, r3, #3
ldr r3, [sp, r3, lsl #2]
ldrb r3, [r3, r1]
msr cpsr_f, r2
mov pc, r0
readOutside:
add r3, sp, #{LEFT}
stmia r3, {{r5, {R}}}
str r4, [sp, #{PC}]
mov r9, sp
mov r10, r0
mov r11, r2
ldr sp, [sp, #{STACK}]
mov r0, r9
bl beebRead
mov r3, r0
mov sp, r9
mov r0, r10
mov r2, r11
add r1, sp, #{LEFT}
ldmia r1, {{r5, {R}}}
mov lr, #0x8000
msr cpsr_f, r2
mov pc, r0
highWrite:
sub r0, r1, #0xFC00
cmp r0, #0x300
bhs written
add r0, sp, #{LEFT}
stmia r0, {{r5, {R}}}
str r4, [sp, #{PC}]
mov r9, sp
mov r11, r2
ldr sp, [sp, #{STACK}]
mov r0, r9
and r2, r3, #255
bl beebWrite
mov sp, r9
mov r2, r11
add r1, sp, #{LEFT}
ldmia r1, {{r5, {R}}}
mov lr, #0x8000
written:
msr cpsr_f, r2
ldrb r0, [r4], #1
orr r0, r0, r5, lsr #24
add pc, r7, r0, lsl #6
nothingLeft:
mrs r2, cpsr
cmp r5, #0
blt nothing
msr cpsr_f, r2
b other
nothing:
msr cpsr_f, r2
sub r4, r4, #1
mov r0, #0
b leave
other:
sub r4, r4, #1
leave1:
mov r0, #1
leave:
mrs r2, cpsr
str r2, [sp, #{NZC}]
add r1, sp, #{LEFT}
stmia r1, {{r5, {R}}}
str r4, [sp, #{PC}]
ldr sp, [sp, #{STACK}]
ldmfd sp!, {{r3-r11, lr}}
bx lr
beebRun:
stmfd sp!, {{r3-r11, lr}}
str sp, [r0, #{STACK}]
mov sp, r0
ldr r2, [sp, #{DI}]
ldr r7, =table
tst r2, #8
ldrne r7, =decimal
ldr r6, [sp, #{TOUCHED}]
ldr r8, [sp, #{MEM}]
ldr r4, [sp, #{PC}]
add r1, sp, #{LEFT}
ldmia r1, {{r5, {R}}}
ldr r2, [sp, #{NZC}]
mov lr, #0x8000
msr cpsr_f, r2
ldrb r0, [r4], #1
orr r0, r0, r5, lsr #24
add pc, r7, r0, lsl #6
.ltorg""".split('\n'): emit(x)
print('\n'.join(O))
