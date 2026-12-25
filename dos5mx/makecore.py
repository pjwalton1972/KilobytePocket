#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
"""Writes the PC processor for the ARM710T: makecore.py > core86.S

The common instructions are done here, and anything else is handed back to Kilobyte Pocket's I8088,
which works on the same registers. While it runs:

  r4  where the next instruction is, as an address of our own
  r5  how many more jumps before it goes back to look at the timers
  r6  the flags N, Z and V as an ARM comparison leaves them, and C set if the PC's carry is clear
  r7  the table of what to do for each instruction
  r8  where the data segment is (or the one that a prefix asks for)
  r9  where the stack segment is
  r10 the I8088, which starts with its registers
  r11 the last result in the top half, and its operands exclusive-ored in the bottom one, from which
      the parity and half carry flags can be worked out if they're ever wanted

Each instruction ends by fetching the next. r7's table is followed by two of 256 entries for finding
an operand from the byte after an instruction, for words and for bytes: they leave its address in r1,
whether it's in memory or a register."""
O = []
def o(s): O.append(s if s.endswith(':') or s.startswith('.') else '        ' + s)
AX, CX, DX, BX, SP, BP, SI, DI = [i * 2 for i in range(8)]
FLAGS = 26
# after the I8088's own: see Fast in i8088.h
FLAT, ES, CS, SS, DS, TABLE, START, OUTF, OUTR, IRQ, LEFT = [28 + i * 4 for i in range(11)]
SEG = {0: ES, 1: CS, 2: SS, 3: DS}
VAL = 16

def next_(c=''):
    o(f'ldr{c}b r0, [r4], #1'); o(f'ldr{c} pc, [r7, r0, lsl #2]')
def modrm(kind='w'):            # r0 = the byte, r1 = where the operand is
    o('ldrb r0, [r4], #1')
    o(f'add r1, r7, #{1024 if kind == "w" else 2048}')
    o('mov lr, pc'); o('ldr pc, [r1, r0, lsl #2]')
def reg16(to, at='r2'):         # the other operand, a register
    o(f'and {at}, r0, #0x38'); o(f'add {at}, r10, {at}, lsr #2'); o(f'ldrh {to}, [{at}]')
def regat8(at):
    o(f'and {at}, r0, #0x18'); o(f'add {at}, r10, {at}, lsr #2'); o('tst r0, #0x20'); o(f'addne {at}, {at}, #1')
def rd16(to, tmp='r12', at='r1'):
    o(f'ldrb {to}, [{at}]'); o(f'ldrb {tmp}, [{at}, #1]'); o(f'orr {to}, {to}, {tmp}, lsl #8')
def wr16(frm, at='r1'):         # spoils it
    o(f'strb {frm}, [{at}]'); o(f'mov {frm}, {frm}, lsr #8'); o(f'strb {frm}, [{at}, #1]')
def imm16(to, tmp='r12'):
    o(f'ldrb {to}, [r4], #1'); o(f'ldrb {tmp}, [r4], #1'); o(f'orr {to}, {to}, {tmp}, lsl #8')

def alu(op, w):
    """r2 op r3; the result is left in r12's top bits, and the flags set."""
    sh = 16 if w else 24
    def note():                 # r11 from r12, r2 and r3
        o('eor r3, r2, r3')
        if w: o('orr r11, r12, r3')
        else: o('orr r11, r3, r12, lsr #8')
    if op in (0, 5, 7):
        o(f'mov r12, r2, lsl #{sh}')
        o(f'{"adds" if op == 0 else "subs"} r12, r12, r3, lsl #{sh}')
        o('mrs r6, cpsr')
        if op == 0: o('eor r6, r6, #0x20000000')
        note()
    elif op in (1, 4, 6):
        o({1: 'orr', 4: 'and', 6: 'eor'}[op] + ' r12, r2, r3')
        o(f'movs r12, r12, lsl #{sh}')
        o('mrs r6, cpsr'); o('bic r6, r6, #0x10000000'); o('orr r6, r6, #0x20000000')
        o('mov r11, r12, lsr #%d' % (0 if False else 16)) if w else o('mov r11, r12, lsr #8')
        if w: o('orr r11, r12, r11')
        else: o('orr r11, r11, r12, lsr #24')
        # The bottom must match the result for there to be no half carry.
    else:
        o(f'mov r12, r2, lsl #{sh}')
        if op == 2:
            o('eor r6, r6, #0x20000000')
            o('orr r12, r12, #0xFF'); o('orr r12, r12, #0xFF00')
            if not w: o('orr r12, r12, #0xFF0000')
        o('msr cpsr_f, r6')
        o(f'{"adcs" if op == 2 else "sbcs"} r12, r12, r3, lsl #{sh}')
        o('mrs r6, cpsr')
        if op == 2: o('eor r6, r6, #0x20000000')
        o('bic r6, r6, #0x40000000')
        o(f'movs r12, r12, lsr #{sh}'); o('orreq r6, r6, #0x40000000')
        o(f'mov r12, r12, lsl #{sh}')
        note()
def result(to, w): o(f'mov {to}, r12, lsr #{16 if w else 24}')

done = {}
def op(*codes):
    n = f'op_{codes[0]:02X}'
    for c in codes: done[c] = n
    o('.balign 16'); o(n + ':')

# ---- arithmetic: 00-3F
for a in range(8):
    b = a * 8
    op(b + 1)
    o('ldrb r0, [r4]'); o('cmp r0, #0xC0'); o(f'blo 1f')
    # between two registers
    o('add r4, r4, #1'); reg16('r3'); o('and r1, r0, #7'); o('add r1, r10, r1, lsl #1'); o('ldrh r2, [r1]')
    alu(a, True)
    if a != 7: result('r2', True); o('strh r2, [r1]')
    next_()
    o('1:'); modrm(); reg16('r3'); rd16('r2'); alu(a, True)
    if a != 7: result('r2', True); wr16('r2')
    next_()
    op(b + 3)
    o('ldrb r0, [r4]'); o('cmp r0, #0xC0'); o(f'blo 1f')
    o('add r4, r4, #1'); reg16('r2', 'lr'); o('and r1, r0, #7'); o('add r1, r10, r1, lsl #1'); o('ldrh r3, [r1]')
    alu(a, True)
    if a != 7: result('r2', True); o('strh r2, [lr]')
    next_()
    o('1:'); modrm(); reg16('r2', 'lr'); rd16('r3'); alu(a, True)
    if a != 7: result('r2', True); o('strh r2, [lr]')
    next_()
    op(b)
    modrm('b'); regat8('r2'); o('ldrb r3, [r2]'); o('ldrb r2, [r1]'); alu(a, False)
    if a != 7: result('r2', False); o('strb r2, [r1]')
    next_()
    op(b + 2)
    modrm('b'); regat8('lr'); o('ldrb r2, [lr]'); o('ldrb r3, [r1]'); alu(a, False)
    if a != 7: result('r2', False); o('strb r2, [lr]')
    next_()
    op(b + 4)
    o('ldrb r3, [r4], #1'); o('ldrb r2, [r10]'); alu(a, False)
    if a != 7: result('r2', False); o('strb r2, [r10]')
    next_()
    op(b + 5)
    imm16('r3'); o('ldrh r2, [r10]'); alu(a, True)
    if a != 7: result('r2', True); o('strh r2, [r10]')
    next_()

def push(r='r3'):               # spoils r1 and r
    o(f'ldrh r1, [r10, #{SP}]'); o('subs r1, r1, #2'); o('addmi r1, r1, #0x10000'); o(f'strh r1, [r10, #{SP}]')
    o('tst r1, #1'); o(f'streqh {r}, [r9, r1]'); next_('eq')
    o('add r1, r9, r1'); wr16(r); next_()
def pop(to='r3', tmp='r12'):    # spoils r1
    o(f'ldrh r1, [r10, #{SP}]'); o('add r2, r1, #2'); o(f'strh r2, [r10, #{SP}]')
    o('add r1, r9, r1'); rd16(to, tmp)

for s, c in ((0, 0x06), (1, 0x0E), (2, 0x16), (3, 0x1E)): op(c); o(f'ldrh r3, [r10, #{VAL + s * 2}]'); push()
def segment(s, v='r3'):         # loads one: not CS or SS
    o(f'strh {v}, [r10, #{VAL + s * 2}]'); o(f'ldr r1, [r10, #{FLAT}]'); o(f'add r1, r1, {v}, lsl #4'); o(f'str r1, [r10, #{SEG[s]}]')
    if s == 3: o('mov r8, r1')
op(0x07); pop(); segment(0); next_()
op(0x1F); pop(); segment(3); next_()

# ---- prefixes: what follows is done with another table, which puts things back afterwards
for s, c in ((0, 0x26), (1, 0x2E), (2, 0x36), (3, 0x3E)):
    op(c)
    o('ldr r1, =prefixed'); o('cmp r7, r1'); o('beq more_prefixes')
    o('sub r2, r4, #1'); o(f'str r2, [r10, #{START}]'); o(f'str r7, [r10, #{TABLE}]')
    o('ldrb r0, [r4], #1')
    o('ldr r2, =plain'); o('mov r7, r1')
    o(f'ldr r8, [r10, #{SEG[s]}]')
    o('ldr pc, [r2, r0, lsl #2]')
o('.balign 16'); o('putback:'); o(f'ldr r8, [r10, #{DS}]'); o(f'ldr r7, [r10, #{TABLE}]'); o('ldr pc, [r7, r0, lsl #2]')
o('more_prefixes:'); o('b fall1')

# ---- one register
for r in range(8):
    for dec in (0, 1):
        op(0x40 + dec * 8 + r)
        o(f'ldrh r2, [r10, #{r * 2}]'); o('and r3, r6, #0x20000000')
        o('mov r12, r2, lsl #16'); o(f'{"subs" if dec else "adds"} r12, r12, #0x10000'); o('mrs r6, cpsr')
        o('bic r6, r6, #0x20000000'); o('orr r6, r6, r3')
        o('eor r3, r2, #1'); o('orr r11, r12, r3')
        result('r2', True); o(f'strh r2, [r10, #{r * 2}]'); next_()
    op(0x50 + r)
    o(f'ldrh r3, [r10, #{r * 2}]')
    if r == 4: o('sub r3, r3, #2'); o('bic r3, r3, #0xFF0000')
    push()
    op(0x58 + r); pop()
    o(f'strh r3, [r10, #{r * 2}]'); next_()
op(0x68); imm16('r3'); push()
op(0x6A); o('ldrsb r3, [r4], #1'); o('mov r3, r3, lsl #16'); o('mov r3, r3, lsr #16'); push()

# ---- jumps
def taken():                    # and now and then, back to look at the timers
    o('subs r5, r5, #1'); next_('pl'); o('b leave')
CC = {0: 'vs', 1: 'vc', 2: 'cc', 3: 'cs', 4: 'eq', 5: 'ne', 6: 'ls', 7: 'hi', 8: 'mi', 9: 'pl', 12: 'lt', 13: 'ge', 14: 'le', 15: 'gt'}
INV = {'vs': 'vc', 'cc': 'cs', 'eq': 'ne', 'ls': 'hi', 'mi': 'pl', 'lt': 'ge', 'le': 'gt'}; INV.update({v: k for k, v in list(INV.items())})
for c in range(16):
    op(0x70 + c)
    o('ldrsb r1, [r4], #1')
    if c in CC:
        o('msr cpsr_f, r6'); no = INV[CC[c]]
    else:                       # parity of the last result
        o('mov r2, r11, lsr #16'); o('eor r2, r2, r2, lsr #4'); o('eor r2, r2, r2, lsr #2'); o('eor r2, r2, r2, lsr #1'); o('tst r2, #1')
        no = 'ne' if c == 10 else 'eq'
    next_(no); o('add r4, r4, r1'); taken()
op(0xEB); o('ldrsb r1, [r4], #1'); o('add r4, r4, r1'); taken()
def rel16():                    # r4 to an offset from here, kept inside the segment
    imm16('r1'); near()
def near():
    o(f'ldr r2, [r10, #{CS}]'); o('sub r3, r4, r2'); o('add r3, r3, r1'); o('mov r3, r3, lsl #16'); o('add r4, r2, r3, lsr #16')
op(0xE9); rel16(); taken()
op(0xE8)
imm16('r1'); near()             # r3 = the new offset in the top half
o('sub r3, r3, r1, lsl #16'); o('mov r3, r3, lsr #16')
def pushthen():
    o(f'ldrh r1, [r10, #{SP}]'); o('subs r1, r1, #2'); o('addmi r1, r1, #0x10000'); o(f'strh r1, [r10, #{SP}]'); o('add r1, r9, r1'); wr16('r3')
pushthen(); taken()
op(0xC3); pop(); o(f'ldr r2, [r10, #{CS}]'); o('add r4, r2, r3'); taken()
op(0xC2); imm16('lr'); pop(); o(f'ldr r2, [r10, #{CS}]'); o('add r4, r2, r3')
o(f'ldrh r1, [r10, #{SP}]'); o('add r1, r1, lr'); o(f'strh r1, [r10, #{SP}]'); taken()
def far():                      # to r2:r3
    o(f'strh r2, [r10, #{VAL + 2}]'); o(f'ldr r1, [r10, #{FLAT}]'); o('add r1, r1, r2, lsl #4'); o(f'str r1, [r10, #{CS}]'); o('add r4, r1, r3')
op(0xEA); imm16('r3'); imm16('r2'); far(); taken()
op(0x9A)
imm16('r2'); imm16('lr')
o(f'ldrh r3, [r10, #{VAL + 2}]'); pushthen()
o(f'ldr r1, [r10, #{CS}]'); o('sub r3, r4, r1'); pushthen()
o('mov r3, r2'); o('mov r2, lr'); far(); taken()
def retf():
    pop('r3'); o('mov lr, r3'); pop('r3'); o('mov r2, r3'); o('mov r3, lr'); far()
op(0xCB); retf(); taken()
op(0xCA); imm16('r0'); retf(); o(f'ldrh r1, [r10, #{SP}]'); o('add r1, r1, r0'); o(f'strh r1, [r10, #{SP}]'); taken()
for c in (0xE2, 0xE1, 0xE0):
    op(c); o('ldrsb r1, [r4], #1'); o(f'ldrh r2, [r10, #{CX}]'); o('subs r2, r2, #1'); o('addmi r2, r2, #0x10000'); o(f'strh r2, [r10, #{CX}]')
    o('cmp r2, #0')
    if c == 0xE1: o('tstne r6, #0x40000000')
    if c == 0xE0: o('beq 1f'); o('tst r6, #0x40000000'); o('beq 2f'); o('1:')
    if c == 0xE0: next_(); o('2:')
    else: next_('eq')
    o('add r4, r4, r1'); taken()
op(0xE3); o('ldrsb r1, [r4], #1'); o(f'ldrh r2, [r10, #{CX}]'); o('cmp r2, #0'); next_('ne'); o('add r4, r4, r1'); taken()

# ---- interrupts, and the flags as a word
def compose():                  # r3, from all the places they are
    o(f'ldrh r3, [r10, #{FLAGS}]'); o('bic r3, r3, #0xD5'); o('bic r3, r3, #0x800')
    o('and r2, r6, #0xC0000000'); o('orr r3, r3, r2, lsr #24')
    o('tst r6, #0x20000000'); o('orreq r3, r3, #1'); o('tst r6, #0x10000000'); o('orrne r3, r3, #0x800')
    o('mov r2, r11, lsr #16'); o('eor r1, r2, r11'); o('and r1, r1, #0x10'); o('orr r3, r3, r1')
    o('eor r2, r2, r2, lsr #4'); o('eor r2, r2, r2, lsr #2'); o('eor r2, r2, r2, lsr #1'); o('tst r2, #1'); o('orreq r3, r3, #4')
def decompose():
    o('orr r3, r3, #0xF000'); o('orr r3, r3, #2'); o('bic r3, r3, #0x28'); o(f'strh r3, [r10, #{FLAGS}]')
    o('and r6, r3, #0xC0'); o('mov r6, r6, lsl #24'); o('tst r3, #1'); o('orreq r6, r6, #0x20000000'); o('tst r3, #0x800'); o('orrne r6, r6, #0x10000000')
    o('and r11, r3, #0x10'); o('tst r3, #4'); o('orreq r11, r11, #0x10000')
    # Is there an interrupt waiting for this?
    o('tst r3, #0x100'); o('bne look'); o('tst r3, #0x200'); next_('eq'); o(f'ldr r1, [r10, #{IRQ}]'); o('ldrb r1, [r1]'); o('cmp r1, #0'); next_('eq'); o('b look')
op(0x9C); compose(); push()
op(0x9D); pop(); decompose()
op(0xFA); o(f'ldrh r2, [r10, #{FLAGS}]'); o('bic r2, r2, #0x200'); o(f'strh r2, [r10, #{FLAGS}]'); next_()
op(0xFB); o(f'ldrh r2, [r10, #{FLAGS}]'); o('tst r2, #0x200'); next_('ne'); o(f'ldr r1, [r10, #{IRQ}]'); o('ldrb r1, [r1]'); o('cmp r1, #0'); o('bne fall1'); o('orr r2, r2, #0x200'); o(f'strh r2, [r10, #{FLAGS}]'); next_()
op(0xCD)
o('ldrb r0, [r4], #1'); compose()
o('bic r2, r3, #0x300'); o(f'strh r2, [r10, #{FLAGS}]'); pushthen()
o(f'ldrh r3, [r10, #{VAL + 2}]'); pushthen(); o(f'ldr r1, [r10, #{CS}]'); o('sub r3, r4, r1'); pushthen()
o(f'ldr r2, [r10, #{FLAT}]'); o('ldr r2, [r2, r0, lsl #2]'); o('mov r3, r2, lsl #16'); o('mov r3, r3, lsr #16'); o('mov r2, r2, lsr #16'); far(); taken()
op(0xCF); retf(); pop(); decompose()

# ---- arithmetic with a number
def group1(code, w, imm):
    op(*code)
    modrm('w' if w else 'b')
    rd16('r2') if w else o('ldrb r2, [r1]')
    imm()
    o('and r12, r0, #0x38'); o('add pc, pc, r12, lsl #4'); o('nop')
    for a in range(8):
        n = len(O); alu(a, w); o(f'b 8f' if a != 7 else 'b 9f')
        used = len(O) - n; assert used <= 32, used
        for _ in range(32 - used): o('nop')
    o('8:'); result('r2', w); wr16('r2') if w else o('strb r2, [r1]')
    o('9:'); next_()
group1((0x81,), True, lambda: imm16('r3'))
group1((0x83,), True, lambda: (o('ldrsb r3, [r4], #1'), o('mov r3, r3, lsl #16'), o('mov r3, r3, lsr #16')))
group1((0x80, 0x82), False, lambda: o('ldrb r3, [r4], #1'))
op(0x84); modrm('b'); regat8('r2'); o('ldrb r3, [r2]'); o('ldrb r2, [r1]'); alu(4, False); next_()
op(0x85); modrm(); reg16('r3'); rd16('r2'); alu(4, True); next_()
op(0xA8); o('ldrb r3, [r4], #1'); o('ldrb r2, [r10]'); alu(4, False); next_()
op(0xA9); imm16('r3'); o('ldrh r2, [r10]'); alu(4, True); next_()

# ---- moving things about
op(0x86); modrm('b'); regat8('r2'); o('ldrb r3, [r2]'); o('ldrb r12, [r1]'); o('strb r3, [r1]'); o('strb r12, [r2]'); next_()
op(0x87); modrm(); reg16('r3'); rd16('lr'); wr16('r3'); o('strh lr, [r2]'); next_()
op(0x88); modrm('b'); regat8('r2'); o('ldrb r3, [r2]'); o('strb r3, [r1]'); next_()
op(0x8A); modrm('b'); regat8('r2'); o('ldrb r3, [r1]'); o('strb r3, [r2]'); next_()
op(0x89); modrm(); reg16('r3'); o('tst r1, #1'); o('streqh r3, [r1]'); next_('eq'); wr16('r3'); next_()
op(0x8B); modrm(); o('and r2, r0, #0x38'); o('add r2, r10, r2, lsr #2'); o('tst r1, #1'); o('ldreqh r3, [r1]'); o('streqh r3, [r2]'); next_('eq')
rd16('r3'); o('strh r3, [r2]'); next_()
op(0x8C); modrm(); o('and r2, r0, #0x18'); o('add r2, r10, r2, lsr #2'); o(f'ldrh r3, [r2, #{VAL}]'); wr16('r3'); next_()
op(0x8D)                        # LEA: the address, less where its segment is
o('ldrb r0, [r4]'); o('cmp r0, #0xC0'); o('bhs fall1')
modrm(); o('and r3, r0, #7'); o('and r12, r0, #0xC7')
o('mov r2, r8'); o('cmp r3, #2'); o('cmpne r3, #3'); o('moveq r2, r9'); o('cmp r3, #6'); o('cmpeq r12, #6'); o('moveq r2, r8'); o('cmp r3, #6'); o('beq 3f')
o('4:'); o('ldr r3, =prefixed'); o('cmp r7, r3'); o('moveq r2, r8'); o('sub r1, r1, r2'); o('and r2, r0, #0x38'); o('add r2, r10, r2, lsr #2'); o('strh r1, [r2]'); next_()
o('3:'); o('cmp r12, #6'); o('movne r2, r9'); o('b 4b')
op(0x8E)
o('ldrb r0, [r4]'); o('and r2, r0, #0x18'); o('tst r0, #0x08'); o('beq 5f')
o('cmp r2, #0x18'); o('bne fall1'); modrm(); rd16('r3'); segment(3); next_()
o('5:'); o('cmp r2, #0'); o('bne fall1'); modrm(); rd16('r3'); segment(0); next_()
op(0x8F); modrm(); o('mov lr, r1'); pop(); o('mov r1, lr'); wr16('r3'); next_()
op(0x90); next_()
for r in range(1, 8): op(0x90 + r); o('ldrh r2, [r10]'); o(f'ldrh r3, [r10, #{r * 2}]'); o('strh r3, [r10]'); o(f'strh r2, [r10, #{r * 2}]'); next_()
op(0x98); o('ldrsb r2, [r10]'); o('strh r2, [r10]'); next_()
op(0x99); o('ldrsh r2, [r10]'); o('mov r2, r2, asr #16'); o(f'strh r2, [r10, #{DX}]'); next_()
def moffs(): imm16('r1'); o('add r1, r8, r1')
op(0xA0); moffs(); o('ldrb r2, [r1]'); o('strb r2, [r10]'); next_()
op(0xA1); moffs(); rd16('r2'); o('strh r2, [r10]'); next_()
op(0xA2); moffs(); o('ldrb r2, [r10]'); o('strb r2, [r1]'); next_()
op(0xA3); moffs(); o('ldrh r2, [r10]'); wr16('r2'); next_()
for r in range(8):
    op(0xB0 + r); o('ldrb r2, [r4], #1'); o(f'strb r2, [r10, #{(r & 3) * 2 + (r >> 2)}]'); next_()
    op(0xB8 + r); imm16('r2'); o(f'strh r2, [r10, #{r * 2}]'); next_()
op(0xC6); modrm('b'); o('ldrb r2, [r4], #1'); o('strb r2, [r1]'); next_()
op(0xC7); modrm(); o('ldrb r2, [r4], #1'); o('ldrb r3, [r4], #1'); o('strb r2, [r1]'); o('strb r3, [r1, #1]'); next_()
for s, c in ((0, 0xC4), (3, 0xC5)):
    op(c); o('ldrb r0, [r4]'); o('cmp r0, #0xC0'); o('bhs fall1'); modrm(); rd16('r2'); o('add r1, r1, #2'); rd16('r3')
    o('and r12, r0, #0x38'); o('add r12, r10, r12, lsr #2'); o('strh r2, [r12]'); segment(s); next_()
op(0xD7); o(f'ldrh r1, [r10, #{BX}]'); o('ldrb r2, [r10]'); o('add r1, r1, r2'); o('bic r1, r1, #0x10000'); o('ldrb r2, [r8, r1]'); o('strb r2, [r10]'); next_()
op(0xC9); o(f'ldrh r1, [r10, #{BP}]'); o('add r2, r1, #2'); o(f'strh r2, [r10, #{SP}]'); o('add r1, r9, r1'); rd16('r3'); o(f'strh r3, [r10, #{BP}]'); next_()
op(0xF5); o('eor r6, r6, #0x20000000'); next_()
op(0xF8); o('orr r6, r6, #0x20000000'); next_()
op(0xF9); o('bic r6, r6, #0x20000000'); next_()
for c, i in ((0xFC, 'bic'), (0xFD, 'orr')): op(c); o(f'ldrh r2, [r10, #{FLAGS}]'); o(f'{i} r2, r2, #0x400'); o(f'strh r2, [r10, #{FLAGS}]'); next_()

# ---- shifts and rotates
def shifts(code, w, count):
    op(code)
    modrm('w' if w else 'b'); rd16('r2') if w else o('ldrb r2, [r1]')
    count()                     # r3
    n = 16 if w else 8; top = 32 - n
    o('cmp r3, #0'); next_('eq'); o(f'cmp r3, #{n - 1}'); o('bhi 7f')
    o('and r12, r0, #0x38'); o('add pc, pc, r12, lsl #3'); o('nop')
    def slot(f):
        a = len(O); f(); u = len(O) - a; assert u <= 16, u
        for _ in range(16 - u): o('nop')
    def finish(setszp, of):     # carry in ARM's C now, result in r12's top bits, V as `of` says
        o('mrs r3, cpsr')       # r3: carry
        of()
    # Left for each: r12 = result at the top, r2 = carry (bit 29), r3 = overflow (bit 28)
    def rol(): o(f'orr r2, r2, r2, lsl #{n}'); o(f'mov r12, r2, lsl r3'); o(f'mov r12, r12, lsr #{n}'); o(f'mov r12, r12, lsl #{top}'); o(f'and r2, r12, #0x{1 << top:X}'); o(f'mov r2, r2, lsl #{29 - top}'); o('eor r3, r12, r2, lsl #2'); o('and r3, r3, #0x80000000'); o('mov r3, r3, lsr #3'); o('b 6f')
    def ror(): o(f'orr r2, r2, r2, lsl #{n}'); o('mov r12, r2, lsr r3'); o(f'mov r12, r12, lsl #{top}'); o('and r2, r12, #0x80000000'); o('mov r2, r2, lsr #2'); o('eor r3, r12, r12, lsl #1'); o('and r3, r3, #0x80000000'); o('mov r3, r3, lsr #3'); o('b 6f')
    def rcl(): o('cmp r3, #1'); o('bne 7f'); o('tst r6, #0x20000000'); o(f'mov r12, r2, lsl #{top + 1}'); o(f'orreq r12, r12, #0x{1 << top:X}'); o(f'and r2, r2, #0x{1 << (n - 1):X}'); o(f'mov r2, r2, lsl #{30 - n}'); o('eor r3, r12, r2, lsl #2'); o('and r3, r3, #0x80000000'); o('mov r3, r3, lsr #3'); o('b 6f')
    def rcr(): o('cmp r3, #1'); o('bne 7f'); o('tst r6, #0x20000000'); o('mov r12, r2, lsr #1'); o(f'mov r12, r12, lsl #{top}'); o('orreq r12, r12, #0x80000000'); o('and r2, r2, #1'); o('mov r2, r2, lsl #29'); o('eor r3, r12, r12, lsl #1'); o('and r3, r3, #0x80000000'); o('mov r3, r3, lsr #3'); o('b 6f')
    def shl(): o(f'mov r12, r2, lsl #{top}'); o('movs r12, r12, lsl r3'); o('mov r2, #0'); o('movcs r2, #0x20000000'); o('eor r3, r12, r2, lsl #2'); o('and r3, r3, #0x80000000'); o('mov r3, r3, lsr #3'); o('mov r11, r12') if w else o('mov r11, r12, lsr #8'); o('b 5f')
    def shr(): o('sub r12, r3, #1'); o('mov r12, r2, lsr r12'); o(f'and r3, r12, #0x{1 << (n - 1):X}'); o(f'mov r3, r3, lsl #{28 - (n - 1)}'); o('movs r12, r12, lsr #1'); o('mov r2, #0'); o('movcs r2, #0x20000000'); o(f'mov r12, r12, lsl #{top}'); o('b 4f')
    def sar(): o(f'mov r12, r2, lsl #{top}'); o(f'mov r12, r12, asr #{top}'); o('movs r12, r12, asr r3'); o('mov r2, #0'); o('movcs r2, #0x20000000'); o('mov r3, #0'); o(f'mov r12, r12, lsl #{top}'); o('b 4f')
    def bad(): o('b 7f')
    for f in (rol, ror, rcl, rcr, shl, shr, bad, sar): slot(f)
    o('4:'); o('mov r11, r12') if w else o('mov r11, r12, lsr #8')
    o(f'orr r11, r11, r12, lsr #{top}')
    o('5:'); o('movs r12, r12'); o('mrs r6, cpsr'); o('b 6f+4')
    o('6:'); o('nop'); o('bic r6, r6, #0x30000000'); o('eor r2, r2, #0x20000000'); o('orr r6, r6, r2'); o('orr r6, r6, r3')
    result('r2', w); wr16('r2') if w else o('strb r2, [r1]'); next_()
    o('7:'); o('b fallstart')
def keep(): o('sub r12, r4, #1'); o('str r12, [r10, #%d]' % (OUTR))
for code, w, count in ((0xD1, True, lambda: o('mov r3, #1')), (0xD0, False, lambda: o('mov r3, #1')),
                       (0xD3, True, lambda: o(f'ldrb r3, [r10, #{CX}]')), (0xD2, False, lambda: o(f'ldrb r3, [r10, #{CX}]')),
                       (0xC1, True, lambda: o('ldrb r3, [r4], #1')), (0xC0, False, lambda: o('ldrb r3, [r4], #1'))):
    def c2(count=count, code=code):
        count()
        if code not in (0xD0, 0xD1): o('and r3, r3, #31')
    shifts(code, w, c2)
    # so that it can go back to the start of this one
    i = O.index(f'op_{code:02X}:') + 1
    O[i:i] = ['        sub r12, r4, #1', f'        str r12, [r10, #{OUTR}]']

# ---- F6 F7 FE FF
for code, w in ((0xF7, True), (0xF6, False)):
    op(code)
    o('sub r12, r4, #1'); o(f'str r12, [r10, #{OUTR}]')
    modrm('w' if w else 'b'); rd16('r2') if w else o('ldrb r2, [r1]')
    o('and r12, r0, #0x38'); o('ldr pc, [pc, r12, lsr #1]'); o('nop')
    names = [f'g3_{code:X}_{i}' for i in range(8)]
    for n_ in ('test', 'test', 'not', 'neg', 'mul', 'imul', 'div' if w else None, None): o(f'.word g3_{code:X}_{n_}' if n_ else '.word fallstart')
    o(f'g3_{code:X}_test:'); imm16('r3') if w else o('ldrb r3, [r4], #1'); alu(4, w); next_()
    o(f'g3_{code:X}_not:'); o('mvn r2, r2'); wr16('r2') if w else o('strb r2, [r1]'); next_()
    o(f'g3_{code:X}_neg:'); o('mov r3, r2'); o('mov r2, #0'); alu(5, w); result('r2', w); wr16('r2') if w else o('strb r2, [r1]'); next_()
    for s in ('mul', 'imul'):
        o(f'g3_{code:X}_{s}:')
        if w:
            o(f'ldr{"sh" if s == "imul" else "h"} r3, [r10]')
            if s == 'imul': o('mov r2, r2, lsl #16'); o('mov r2, r2, asr #16')
            o('mul r12, r3, r2'); o('strh r12, [r10]'); o('mov r2, r12, lsr #16'); o(f'strh r2, [r10, #{DX}]')
            o('mov r3, r12, lsl #16'); o('cmp r12, r3, asr #16' if s == 'imul' else 'cmp r2, #0')
        else:
            o(f'ldr{"sb" if s == "imul" else "b"} r3, [r10]')
            if s == 'imul': o('mov r2, r2, lsl #24'); o('mov r2, r2, asr #24')
            o('mul r12, r3, r2'); o('strh r12, [r10]')
            o('mov r3, r12, lsl #24'); o('cmp r12, r3, asr #24' if s == 'imul' else 'cmp r12, #256')
            if s == 'mul': o('movlo r3, #0'); o('movhs r3, #1'); o('cmp r3, #0')
        o('orreq r6, r6, #0x20000000'); o('biceq r6, r6, #0x10000000'); o('bicne r6, r6, #0x20000000'); o('orrne r6, r6, #0x10000000'); next_()
    if w:
        o('g3_F7_div:'); o(f'ldrh r3, [r10, #{DX}]'); o('cmp r3, r2'); o('bhs fallstart'); o('ldrh r12, [r10]'); o('orr r3, r12, r3, lsl #16'); o('mov r12, r2, lsl #16')
        for _ in range(16): o('adds r3, r3, r3'); o('cmpcc r3, r12'); o('subcs r3, r3, r12'); o('addcs r3, r3, #1')
        o('strh r3, [r10]'); o('mov r3, r3, lsr #16'); o(f'strh r3, [r10, #{DX}]'); next_()
for code, w in ((0xFE, False), (0xFF, True)):
    op(code)
    o('sub r12, r4, #1'); o(f'str r12, [r10, #{OUTR}]')
    modrm('w' if w else 'b'); rd16('r2') if w else o('ldrb r2, [r1]')
    o('and r12, r0, #0x38'); o('ldr pc, [pc, r12, lsr #1]'); o('nop')
    for n_ in ('inc', 'dec') + (('call', 'callf', 'jmp', 'jmpf', 'push', None) if w else (None,) * 6): o(f'.word g5_{code:X}_{n_}' if n_ else '.word fallstart')
    one = '0x10000' if w else '0x1000000'
    for dec, n_ in ((0, 'inc'), (1, 'dec')):
        o(f'g5_{code:X}_{n_}:')
        o('and lr, r6, #0x20000000'); o(f'mov r12, r2, lsl #{16 if w else 24}'); o(f'{"subs" if dec else "adds"} r12, r12, #{one}'); o('mrs r6, cpsr'); o('bic r6, r6, #0x20000000'); o('orr r6, r6, lr')
        o('eor r3, r2, #1'); o('orr r11, r12, r3') if w else o('orr r11, r3, r12, lsr #8')
        result('r2', w); wr16('r2') if w else o('strb r2, [r1]'); next_()
    if w:
        o('g5_FF_push:'); o('mov r3, r2'); o('cmp r0, #0xF4'); o('subeq r3, r3, #2'); push()
        o('g5_FF_jmp:'); o(f'ldr r1, [r10, #{CS}]'); o('add r4, r1, r2'); taken()
        o('g5_FF_call:'); o(f'ldr lr, [r10, #{CS}]'); o('sub r3, r4, lr'); o('add r4, lr, r2'); pushthen(); taken()
        o('g5_FF_jmpf:'); o('cmp r0, #0xC0'); o('bhs fallstart'); o('mov r3, r2'); o('add r1, r1, #2'); rd16('r2'); far(); taken()
        o('g5_FF_callf:'); o('cmp r0, #0xC0'); o('bhs fallstart'); o('add r1, r1, #2'); rd16('lr')
        o(f'ldrh r3, [r10, #{VAL + 2}]'); pushthen(); o(f'ldr r1, [r10, #{CS}]'); o('sub r3, r4, r1'); pushthen()
        o('mov r3, r2'); o('mov r2, lr'); far(); taken()

# ---- strings, once and over and over (forwards only, and not past the end of a segment)
def forwards(): o(f'ldrh r3, [r10, #{FLAGS}]'); o('tst r3, #0x400'); o('bne fall1')
def step(r, n): o(f'ldrh r3, [r10, #{r}]'); o(f'add r2, r3, #{n}'); o(f'strh r2, [r10, #{r}]')
for w, c in ((0, 0xA4), (1, 0xA5)):
    op(c); forwards(); step(SI, 1 + w); o('add r1, r8, r3'); (rd16('r12', 'lr') if w else o('ldrb r12, [r1]'))
    step(DI, 1 + w); o(f'ldr r1, [r10, #{ES}]'); o('add r1, r1, r3'); (wr16('r12') if w else o('strb r12, [r1]')); next_()
for w, c in ((0, 0xAA), (1, 0xAB)):
    op(c); forwards(); step(DI, 1 + w); o(f'ldr r1, [r10, #{ES}]'); o('add r1, r1, r3'); o('ldrh r12, [r10]'); (wr16('r12') if w else o('strb r12, [r1]')); next_()
for w, c in ((0, 0xAC), (1, 0xAD)):
    op(c); forwards(); step(SI, 1 + w); o('add r1, r8, r3')
    if w: rd16('r12', 'lr'); o('strh r12, [r10]')
    else: o('ldrb r12, [r1]'); o('strb r12, [r10]')
    next_()
def compare(w, c):              # AE AF: AL or AX with ES:DI. A6 A7: DS:SI with ES:DI
    if c >= 0xAE: o('ldrh r12, [r10]') if w else o('ldrb r12, [r10]')
    else: step(SI, 1 + w); o('add r1, r8, r3'); (rd16('r12', 'lr') if w else o('ldrb r12, [r1]'))
    step(DI, 1 + w); o(f'ldr r1, [r10, #{ES}]'); o('add r1, r1, r3'); (rd16('r3', 'lr') if w else o('ldrb r3, [r1]')); o('mov r2, r12'); alu(7, bool(w))
for w, c in ((0, 0xAE), (1, 0xAF), (0, 0xA6), (1, 0xA7)): op(c); forwards(); compare(w, c); next_()
for c in (0xF3, 0xF2):
    op(c)
    o('ldr r1, =prefixed'); o('cmp r7, r1'); o('beq fall1')
    o('ldrb r0, [r4], #1'); o('sub r12, r0, #0xA4'); o('cmp r12, #11'); o('bhi fall2'); o(f'ldrh r3, [r10, #{FLAGS}]'); o('tst r3, #0x400'); o('bne fall2')
    o('ldr pc, [pc, r12, lsl #2]'); o('nop')
    for s in ('movsb', 'movsw', 'cmp_A6', 'cmp_A7', None, None, 'stosb', 'stosw', None, None, 'cmp_AE', 'cmp_AF'):
        o(f'.word fall2' if not s else f'.word rep_{s}' + (f'_{c:X}' if s.startswith('cmp') else ''))
    for w, d in ((0, 0xAE), (1, 0xAF), (0, 0xA6), (1, 0xA7)):
        o(f'rep_cmp_{d:X}_{c:X}:')
        o(f'ldrh r0, [r10, #{CX}]'); o('cmp r0, #0'); next_('eq')
        o('1:'); compare(w, d); o('subs r0, r0, #1'); o('beq 2f'); o('tst r6, #0x40000000'); o('bne 1b' if c == 0xF3 else 'beq 1b')
        o('2:'); o(f'strh r0, [r10, #{CX}]'); taken()
for w in (0, 1):
    s = 'w' if w else 'b'; n = 1 + w
    for mv in (1, 0):
        o('.balign 16'); o(f'rep_{"mov" if mv else "sto"}s{s}:')
        o(f'ldrh r0, [r10, #{CX}]'); o('cmp r0, #0'); next_('eq')
        o(f'ldrh r3, [r10, #{DI}]'); o(f'add r12, r3, r0, lsl #{w}'); o('cmp r12, #0x10000'); o('bhi fall2')
        if mv: o(f'ldrh r2, [r10, #{SI}]'); o(f'add lr, r2, r0, lsl #{w}'); o('cmp lr, #0x10000'); o('bhi fall2'); o(f'strh lr, [r10, #{SI}]'); o('add r2, r8, r2')
        o(f'strh r12, [r10, #{DI}]'); o(f'ldr r1, [r10, #{ES}]'); o('add r1, r1, r3'); o('mov r3, #0'); o(f'strh r3, [r10, #{CX}]')
        if not mv: o('ldrh r2, [r10]' if w else 'ldrb r2, [r10]')
        if mv and w:
            o('orr r3, r1, r2'); o('tst r3, #1'); o('bne 3f')
            # Four at a time when they're well apart and both at whole words.
            o('sub r12, r1, r2'); o('cmp r12, #16'); o('tsthi r3, #3' if False else 'bls 1f'); o('tst r3, #3'); o('bne 1f')
            o('4:'); o('subs r0, r0, #8'); o('blo 5f'); o('stmfd sp!, {r4, r5}'); o('6:'); o('ldmia r2!, {r3, r4, r5, r12}'); o('stmia r1!, {r3, r4, r5, r12}'); o('subs r0, r0, #8'); o('bhs 6b'); o('ldmfd sp!, {r4, r5}'); o('5:'); o('adds r0, r0, #8'); o('beq 2f')
            o('1:'); o('ldrh r3, [r2], #2'); o('strh r3, [r1], #2'); o('subs r0, r0, #1'); o('bne 1b'); o('2:'); taken()
            o('3:'); o('ldrb r3, [r2], #1'); o('strb r3, [r1], #1'); o('ldrb r3, [r2], #1'); o('strb r3, [r1], #1'); o('subs r0, r0, #1'); o('bne 3b'); taken()
        elif mv: o('1:'); o('ldrb r3, [r2], #1'); o('strb r3, [r1], #1'); o('subs r0, r0, #1'); o('bne 1b'); taken()
        elif w:
            o('tst r1, #1'); o('bne 3f'); o('1:'); o('strh r2, [r1], #2'); o('subs r0, r0, #1'); o('bne 1b'); taken()
            o('3:'); o('mov r3, r2, lsr #8'); o('4:'); o('strb r2, [r1], #1'); o('strb r3, [r1], #1'); o('subs r0, r0, #1'); o('bne 4b'); taken()
        else: o('1:'); o('strb r2, [r1], #1'); o('subs r0, r0, #1'); o('bne 1b'); taken()

# ---- finding an operand: r0 is the byte
EA = {}
for pre in (0, 1):
    ss = 'r8' if pre else 'r9'
    for mod in range(3):
        for rm in range(8):
            n = f'ea{pre}_{mod}{rm}'; EA[pre, mod, rm] = n
            o(n + ':')
            base = {0: (BX, SI, 'r8'), 1: (BX, DI, 'r8'), 2: (BP, SI, ss), 3: (BP, DI, ss), 4: (SI, None, 'r8'), 5: (DI, None, 'r8'), 6: (BP, None, ss), 7: (BX, None, 'r8')}[rm]
            if mod == 0 and rm == 6: imm16('r1'); o('add r1, r8, r1'); o('mov pc, lr'); continue
            o(f'ldrh r1, [r10, #{base[0]}]'); terms = 0
            if base[1] is not None: o(f'ldrh r2, [r10, #{base[1]}]'); o('add r1, r1, r2'); terms = 1
            if mod == 1: o('ldrsb r2, [r4], #1'); o('add r1, r1, r2'); terms = 1
            if mod == 2: imm16('r2'); o('add r1, r1, r2'); terms = 1
            if terms: o('mov r1, r1, lsl #16'); o(f'add r1, {base[2]}, r1, lsr #16')
            else: o(f'add r1, {base[2]}, r1')
            o('mov pc, lr')
for r in range(8):
    o(f'rw_{r}:'); o(f'add r1, r10, #{r * 2}'); o('mov pc, lr')
    o(f'rb_{r}:'); o(f'add r1, r10, #{(r & 3) * 2 + (r >> 2)}'); o('mov pc, lr')

# ---- going in and out
o('.balign 16')
o('fall2:'); o('sub r4, r4, #1')
o('fall1:'); o('ldr r1, =prefixed'); o('cmp r7, r1'); o('subne r4, r4, #1'); o(f'ldreq r4, [r10, #{START}]'); o('b fallen')
o('fallstart:'); o('ldr r1, =prefixed'); o('cmp r7, r1'); o(f'ldrne r4, [r10, #{OUTR}]'); o(f'ldreq r4, [r10, #{START}]')
o('fallen:'); o('mov r0, #1'); o('b out')
o('look:'); o('mov r0, #2'); o('b out')
o('stopped:'); o('sub r4, r4, #1'); o('mov r0, #0'); o('b out')
o('leave:'); o('mov r0, #0')
o('out:'); o(f'str r5, [r10, #{LEFT}]'); o(f'ldr r1, [r10, #{CS}]'); o('sub r1, r4, r1'); o('strh r1, [r10, #24]'); o(f'str r6, [r10, #{OUTF}]'); o(f'str r11, [r10, #{OUTR}]'); o('ldmfd sp!, {r4-r11, lr}'); o('bx lr')
for name, first in (('core86_run', 'plain'), ('core86_one', 'only')):
    o(f'.global {name}'); o(name + ':')
    o('stmfd sp!, {r4-r11, lr}'); o('mov r10, r0'); o('mov r5, r1')
    o(f'ldr r7, ={first}'); o(f'str r7, [r10, #{TABLE}]')
    o(f'ldr r1, [r10, #{CS}]'); o('ldrh r4, [r10, #24]'); o('add r4, r1, r4')
    o(f'ldr r6, [r10, #{OUTF}]'); o(f'ldr r11, [r10, #{OUTR}]'); o(f'ldr r8, [r10, #{DS}]'); o(f'ldr r9, [r10, #{SS}]')
    o('ldr r2, =plain'); o('ldrb r0, [r4], #1'); o('ldr pc, [r2, r0, lsl #2]')
o('.ltorg')
for t in ('plain', 'only', 'prefixed'):
    o('.balign 16'); o(t + ':')
    for c in range(256): o('.word ' + (done.get(c, 'fall1') if t == 'plain' else 'stopped' if t == 'only' else 'putback'))
    pre = 1 if t == 'prefixed' else 0
    for b in range(256): o('.word ' + (EA[pre, b >> 6, b & 7] if b < 0xC0 else f'rw_{b & 7}'))
    for b in range(256): o('.word ' + (EA[pre, b >> 6, b & 7] if b < 0xC0 else f'rb_{b & 7}'))
print('@ SPDX-License-Identifier: GPL-3.0-or-later\n@ Made by makecore.py: change that instead.\n        .text\n        .arm\n        .syntax divided')
# literals have to be near what uses them
for i, l in enumerate(O):
    print(l)
    if l.strip() == '.balign 16' and i > 1500 and O[i + 1].startswith('op_') and O[i - 1].strip().startswith(('ldr pc', 'b ')): print('        .ltorg')
