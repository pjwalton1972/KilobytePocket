#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
"""Turns Acorn's BBC BASIC V, in acorn/ (Apache 2.0, see acorn/LICENSE), from the way objasm likes its assembler into the way GNU's does: makebasic.py OUT.S
It does the conditions, macros, constants and storage maps itself, and leaves the instructions and the addresses to the GNU one."""
import os, re, sys
HERE = os.path.dirname(os.path.abspath(__file__))
ACORN = os.path.join(HERE, 'acorn')

SWIS = {k: v for v, k in enumerate('WriteC WriteS Write0 NewLine ReadC CLI Byte Word File Args BGet BPut GBPB Find ReadLine Control GetEnv Exit SetEnv IntOn IntOff CallBack EnterOS '
    'BreakPt BreakCtrl UnusedSWI UpdateMEMC SetCallBack Mouse Heap Module Claim Release ReadUnsigned GenerateEvent ReadVarVal SetVarVal GSInit GSRead GSTrans BinaryToDecimal FSControl '
    'ChangeDynamicArea GenerateError ReadEscapeState EvaluateExpression SpriteOp ReadPalette ServiceCall ReadVduVariables ReadPoint UpCall CallAVector ReadModeVariable RemoveCursors '
    'RestoreCursors SWINumberToString SWINumberFromString ValidateAddress CallAfter CallEvery RemoveTickerEvent InstallKeyHandler CheckModeValid ChangeEnvironment ClaimScreenMemory '
    'ReadMonotonicTime SubstituteArgs PrettyPrint Plot WriteN AddToVector WriteEnv ReadArgs ReadRAMFsLimits ClaimDeviceVector ReleaseDeviceVector DelinkApplication RelinkApplication HeapSort'.split())}
SWIS.update({'ExitAndDie': 0x50, 'SynchroniseCodeAreas': 0x6E, 'ScreenMode': 0x65, 'ReadMemMapInfo': 0x51, 'SetColour': 0x61, 'CallASWI': 0x6F, 'CallASWIR12': 0x71,
             'ConvertHex1': 0xD0, 'ConvertHex2': 0xD1, 'ConvertHex4': 0xD2, 'ConvertHex6': 0xD3, 'ConvertHex8': 0xD4, 'ConvertCardinal1': 0xD5, 'ConvertCardinal2': 0xD6,
             'ConvertCardinal3': 0xD7, 'ConvertCardinal4': 0xD8, 'ConvertInteger1': 0xD9, 'ConvertInteger2': 0xDA, 'ConvertInteger3': 0xDB, 'ConvertInteger4': 0xDC, 'WriteI': 0x100})
KNOWN = {'OS_' + k: v for k, v in SWIS.items()}
KNOWN.update({'Sound_Configure': 0x40140, 'Sound_Enable': 0x40141, 'Sound_Stereo': 0x40142, 'Sound_Volume': 0x40180, 'Sound_AttachNamedVoice': 0x4018A, 'Sound_Control': 0x40189,
              'Sound_ControlPacked': 0x40188, 'Sound_QInit': 0x401C0, 'Sound_QSchedule': 0x401C1, 'Sound_QTempo': 0x401C5, 'Sound_QBeat': 0x401C6, 'Sound_InstallVoice': 0x40183,
              'Wimp_SlotSize': 0x400EC, 'MessageTrans_ErrorLookup': 0x41506, 'MessageTrans_OpenFile': 0x41501, 'MessageTrans_Lookup': 0x41502, 'MessageTrans_CloseFile': 0x41504,
              'ColourTrans_SetGCOL': 0x40743, 'ColourTrans_SetTextColour': 0x40761, 'Territory_ReadCalendarInformation': 0x4306B, 'VFPSupport_Version': 0x58EC1})
KNOWN.update({'X' + k: v | 0x20000 for k, v in KNOWN.items()})
KNOWN.update({'USR_mode': 0x10, 'AppSpaceStart': 0x8000, 'ErrorBase_BASIC': 0, 'ErrorNumber_ModuleBadSWI': 0x110, 'ErrorNumber_NoSuchSWI1': 0x1E6, 'Service_Error': 6, 'Service_Memory': 0x11,
              'Service_ResourceFSStarting': 0x60, 'ModHandReason_Enter': 2, 'ModuleFlag_32bit': 1, 'V_bit': 1 << 28, 'C_bit': 1 << 29, 'Z_bit': 1 << 30, 'N_bit': 1 << 31,
              'ErrorNumber_NoSuchSWI': 0x1E6,
              'ModeSelector_XRes': 4, 'ModeSelector_YRes': 8, 'ModeSelector_PixelDepth': 12, 'ModeSelector_FrameRate': 16, 'ModeSelector_ModeVars': 20, 'ModeFlag_FullPalette': 128,
              'VduExt_ModeFlags': 0, 'VduExt_NColour': 3, 'VduExt_XEigFactor': 4, 'VduExt_YEigFactor': 5, 'PaletteV': 0x23, 'paletteV_Set': 2,
              'ScreenModeReason_SelectMode': 0, 'ScreenModeReason_SelectModeByString': 15, 'OsWord_ReadSystemClock': 1, 'OsWord_WriteSystemClock': 2, 'OsWord_GenerateSound': 7,
              'OsWord_DefineSoundEnvelope': 8, 'OsWord_ReadPalette': 11, 'OsWord_WritePalette': 12, 'OsWord_ReadRealTimeClock': 14, 'OsWord_WriteRealTimeClock': 15, 'OsWord_DefinePointerAndMouse': 21,
              'NoARMv6': True, 'NoARMv5': True, 'NoARMv4': False, 'NoARMT2': True, 'NoARMv7': True, 'NoARMK': True, 'NoUnaligned': True, 'SupportARMv6': False, 'SupportARMv5': False, 'SupportARMK': False,
              'SupportARMT2': False, 'SupportARMv7': False, 'SupportARMv4': True, 'No26bitCode': True, 'No32bitCode': False, 'NoARMVE': True, 'NoARMv3': False})

# What RISC OS's own headers would have had, written afresh.
MACROS = '''
$l Push $r,$c
$l STM$c.FD SP!,{$r}
$l Pull $r,$c
$l LDM$c.FD SP!,{$r}
$l CLRV
$l CMN R0,#0
$l CLC
$l CMN PC,#0
$l SEC
$l CMP R0,R0
$l SavePSR $r
$l MRS $r,CPSR
$l RestPSR $r,$c,$f
$l MSR CPSR_f,$r
$l WritePSRc $m,$r
$l
$l ASCII_UpperCase $r,$t
$l SUB $t,$r,#"a"
 CMP $t,#26
 SUBCC $r,$r,#32
$l LDW $d,$a,$x,$y
$l BIC $y,$a,#3
 ANDS $x,$a,#3
 LDR $y,[$y]
 LDR_NEXT $d,$a,$x,$y
'''


class Bad(Exception):
    pass


class Unknown(Exception):
    """It has an address in it, or something that isn't known yet."""


TOKEN = re.compile(r'''\s*(?:(&[0-9A-Fa-f]+)|(\d+_[0-9]+)|(0x[0-9A-Fa-f]+|\d+)|"((?:[^"]|"")*)"|'((?:[^'])*)'|(:[A-Za-z0-9]+:|\?)|(<<|>>|<>|!=|<=|>=|/=|[-+*/()=<>@.%])|(\{[A-Za-z]+\})|(\|[^|]+\||[A-Za-z_][A-Za-z0-9_$]*))''')


def tokens(s):
    out, i = [], 0
    s = s.rstrip()
    while i < len(s):
        m = TOKEN.match(s, i)
        if not m:
            raise Bad(f'what is {s[i:]!r}?')
        i = m.end()
        k = m.lastindex
        v = m[k]
        out.append(('n', int(v[1:], 16)) if k == 1 else ('n', int(v.split('_')[1], int(v.split('_')[0]))) if k == 2 else ('n', int(v, 0)) if k == 3 else ('s', v.replace('""', '"').replace('\\\\', '\\')) if k == 4
                   else ('s', v) if k == 5 else ('o', v.upper()) if k in (6, 7) else ('b', v.upper() == '{TRUE}') if k == 8 else ('i', v.strip('|')))
    return out


class Expression:
    LEVEL = {':LOR:': 1, ':LAND:': 1, ':LEOR:': 1, '=': 2, '<': 2, '>': 2, '<>': 2, '!=': 2, '/=': 2, '<=': 2, '>=': 2, '+': 3, '-': 3, ':OR:': 3, ':AND:': 3, ':EOR:': 3, ':SHL:': 4, ':SHR:': 4, '<<': 4, '>>': 4,
             ':ROR:': 4, ':ROL:': 4, '*': 5, '/': 5, ':MOD:': 5, ':CC:': 6, ':LEFT:': 6, ':RIGHT:': 6}

    def __init__(self, s, a):
        self.t, self.i, self.a = tokens(s), 0, a

    def all(self):
        v = self.binary(1)
        if self.i < len(self.t):
            raise Bad(f'left over: {self.t[self.i:]}')
        return v

    def next(self):
        return self.t[self.i] if self.i < len(self.t) else ('e', None)

    def binary(self, level):
        v = self.unary()
        while True:
            k, o = self.next()
            if k != 'o' or self.LEVEL.get(o, 0) < level:
                return v
            self.i += 1
            w = self.binary(self.LEVEL[o] + 1)
            v = self.do(o, v, w)

    def do(self, o, v, w):
        if o in (':CC:', ':LEFT:', ':RIGHT:'):
            return str(v) + str(w) if o == ':CC:' else str(v)[:w] if o == ':LEFT:' else str(v)[-w:]
        if isinstance(v, str) and len(v) == 1 and isinstance(w, int):
            v = ord(v)
        if isinstance(w, str) and len(w) == 1 and isinstance(v, int):
            w = ord(w)
        if isinstance(v, str) and o in '+-*/':
            v = ord(v)
        if isinstance(w, str) and o in '+-*/':
            w = ord(w)
        return {'+': lambda: v + w, '-': lambda: v - w, '*': lambda: v * w, '/': lambda: v // w, ':MOD:': lambda: v % w, ':SHL:': lambda: (v << w) & 0xFFFFFFFF, '<<': lambda: (v << w) & 0xFFFFFFFF,
                ':SHR:': lambda: (v & 0xFFFFFFFF) >> w, '>>': lambda: (v & 0xFFFFFFFF) >> w, ':AND:': lambda: v & w, ':OR:': lambda: v | w, ':EOR:': lambda: v ^ w, ':LAND:': lambda: v and w,
                ':LOR:': lambda: v or w, ':LEOR:': lambda: bool(v) != bool(w), '=': lambda: v == w, '<>': lambda: v != w, '!=': lambda: v != w, '/=': lambda: v != w, '<': lambda: v < w, '>': lambda: v > w, '<=': lambda: v <= w,
                '>=': lambda: v >= w}[o]()

    def unary(self):
        k, v = self.next()
        self.i += 1
        if k in 'nsb' and k != 'e':
            return v
        if k == 'i':
            if v in self.a.values:
                return self.a.values[v]
            raise Unknown(v)
        if k == 'o':
            if v == '(':
                r = self.binary(1)
                self.i += 1
                return r
            if v == '-':
                return -self.number(self.unary())
            if v == '+':
                return self.unary()
            if v == '@':
                return self.a.map
            if v == ':NOT:':
                return ~self.unary()
            if v == ':LNOT:':
                return not self.unary()
            if v == ':DEF:':
                k, n = self.next()
                self.i += 1
                return n in self.a.values
            if v == ':LEN:':
                return len(self.unary())
            if v == ':STR:':
                return '%08X' % (self.unary() & 0xFFFFFFFF)
            if v == ':CHR:':
                return chr(self.unary())
            if v == '?':
                k, n = self.next()
                self.i += 1
                if n in self.a.sizes:
                    return self.a.sizes[n]
            if v == '.':
                raise Unknown('.')
        raise Bad(f'{v!r} in an expression')

    @staticmethod
    def number(v):
        return ord(v) if isinstance(v, str) else v


CONDS = 'EQ NE CS CC HS LO MI PL VS VC HI LS GE LT GT LE AL'.split()
SHIFTS = ('LSL', 'LSR', 'ASR', 'ROR', 'RRX')
REGISTERS = {**{f'R{i}': i for i in range(16)}, 'SP': 13, 'LR': 14, 'PC': 15, 'IP': 12}


class Assembler:
    def __init__(self):
        self.values, self.sizes, self.macros, self.registers = dict(KNOWN), {}, {}, {}
        self.map, self.out, self.odd, self.labels, self.local, self.later = 0, [], False, set(), {}, []
        self.waiting, self.near = 0, set()
        name = None
        for l in MACROS.strip('\n').split('\n'):
            w = l.split()
            if l.startswith('$l') and w[1] in ('Push', 'Pull', 'CLRV', 'CLC', 'SEC', 'SavePSR', 'RestPSR', 'WritePSRc', 'ASCII_UpperCase', 'LDW') if len(w) > 1 else False:
                name = w[1]
                self.macros[name] = ([p.lstrip('$') for p in ''.join(w[2:]).split(',') if p], [])
            else:
                self.macros[name][1].append(l)

    # The words of a line, without what's after a ; that isn't in quotes.
    @staticmethod
    def bare(l):
        o, q = '', None
        for i, c in enumerate(l):
            if q:
                if c == q:
                    q = None
            elif c == '"':
                q = c
            elif c == "'" and i + 2 < len(l) and l[i + 2] == "'":
                q = c
            elif c == ';':
                break
            o += c
        return o.rstrip()

    def substitute(self, l, params):
        def one(m):
            n = m[1]
            for d in (params, self.values):
                if n in d and (d is params or isinstance(d[n], (str,))):
                    return str(d[n])
            if n in self.values:
                return str(self.values[n])
            return m[0]
        l = l.replace('$$', '\x01')
        l = re.sub(r'\$([A-Za-z_][A-Za-z0-9_]*)\.?', one, l)
        return l.replace('\x01', '$$')

    def file(self, name):
        for p in (name, 's/' + name.removesuffix('.s'), 'hdr/' + name.removesuffix('.hdr')):
            if os.path.isfile(os.path.join(ACORN, p)):
                return open(os.path.join(ACORN, p), encoding='latin-1').read().split('\n')
        raise Bad(f'no {name}')

    def run(self, lines, where, params=None):
        conds, i, changing = [], 0, 0
        while i < len(lines):
            raw = lines[i]
            i += 1
            l = self.bare(raw.expandtabs(8))
            if not l.strip():
                continue
            try:
                w = l.split()
                first = w[0] if l[0] in ' ' else (w[1] if len(w) > 1 else '')
                if l[0] == ' ' and first == '[' or l[0] == ' ' and first == 'IF':
                    on = all(c[0] for c in conds)
                    v = bool(self.value(self.substitute(l.split(first, 1)[1], params or {}))) if on else False
                    conds.append([v, v, on])
                    continue
                if l[0] == ' ' and first in ('|', 'ELSE'):
                    c = conds[-1]
                    c[0] = c[2] and not c[1]
                    c[1] = True
                    continue
                if l[0] == ' ' and first == 'ELIF':
                    c = conds[-1]
                    v = c[2] and not c[1] and bool(self.value(self.substitute(l.split(first, 1)[1], params or {})))
                    c[0], c[1] = v, c[1] or v
                    continue
                if l[0] == ' ' and first in (']', 'ENDIF'):
                    conds.pop()
                    continue
                if not all(c[0] for c in conds):
                    if first == 'MACRO':
                        while self.bare(lines[i]).strip() != 'MEND':
                            i += 1
                        i += 1
                    continue
                if first == 'MACRO':
                    head = self.bare(lines[i]).split(None, 1) if lines[i][0] != ' ' else [None] + self.bare(lines[i]).split(None, 1)
                    i += 1
                    if head[0] is not None and head[0].startswith('$'):
                        rest = head[1]
                    else:
                        rest = ' '.join(x for x in head[1:] if x)
                    m = re.match(r'\s*([A-Za-z0-9_]+)(\$\w+)?\s*(.*)', rest)
                    ps = ([m[2][1:]] if m[2] else []) + [p.strip().lstrip('$') for p in m[3].split(',') if p.strip()]
                    body = []
                    while self.bare(lines[i]).strip() != 'MEND':
                        body.append(lines[i])
                        i += 1
                    i += 1
                    self.macros[m[1]] = (['\0' + ps[0]] + ps[1:] if m[2] else ps, body, (head[0] or '').lstrip('$'))
                    continue
                l = self.substitute(l, params or {})
                if not l.strip():
                    continue
                # Ours: LOAD and CHAIN take a program that's plain text as well, as TEXTLOAD does.
                if where == 'Command.s' and l.startswith('LOADER '):
                    changing = 1
                elif where == 'Command.s' and changing and 'BL      OSFILEINFO' in l:
                    self.put('        ldr r14, [r13], #4\n        b B_LOADFILEFINAL')
                    changing = 0
                m = re.match(r'^(\S*)(?:\s+(\S+)(?:\s+(.*))?)?$', l)
                label, op, rest = m[1], m[2] or '', (m[3] or '').strip()
                if op == 'GET':
                    if not rest.startswith('Hdr:'):
                        self.run(self.file(rest), rest)
                    continue
                if op == 'LNK':
                    if rest == 'VFP.s':              # the assembler's part for chips with one of those, which isn't here
                        rest = 'Lexical.s'
                    self.run(self.file(rest), rest)
                    return
                if op == 'END':
                    return
                self.line(label, op, rest, where)
            except (Bad, Unknown, KeyError, IndexError, TypeError, ValueError) as e:
                sys.exit(f'{where}:{i}: {raw.strip()}: {type(e).__name__} {e}')

    def value(self, s):
        return Expression(s, self).all()

    # As the GNU assembler wants it, with what's known already worked out.
    def address(self, s):
        try:
            v = Expression.number(self.value(s))
            return str(int(v))
        except Unknown:
            pass
        out = ''
        for k, v in tokens(s):
            if k == 'n':
                out += str(v)
            elif k == 's':
                out += str(ord(v))
            elif k == 'i':
                out += str(int(self.values[v])) if v in self.values else 'B_' + v
            elif k == 'o':
                out += {':SHL:': '<<', ':SHR:': '>>', ':AND:': '&', ':OR:': '|', ':EOR:': '^', ':NOT:': '~'}.get(v, v)
            else:
                raise Bad(s)
        return out

    def put(self, s):
        self.out.append(s)

    def aligned(self, n=4):
        if self.odd:
            self.put(f'        .balign {n}')
            self.odd = n < 4

    def name(self, label):
        if not label:
            return
        if re.fullmatch(r'\d+', label):
            self.local[label] = self.local.get(label, 0) + 1
            self.near.add(label)
            self.put(f'.L{label}_{self.local[label]}:')
        elif re.match(r'\d+\w+$', label):
            return self.name(re.match(r'\d+', label)[0])
        else:
            self.labels.add(label)
            self.put(f'B_{label}:')

    @staticmethod
    def split(s):
        out, q, d, cur = [], False, 0, ''
        for c in re.findall(r"'.'|.", s):
            if c == '"':
                q = not q
            if not q and c in '([{':
                d += 1
            if not q and c in ')]}':
                d -= 1
            if c == ',' and not q and not d:
                out.append(cur.strip())
                cur = ''
            else:
                cur += c
        if cur.strip() or out:
            out.append(cur.strip())
        return out

    def data(self, rest, size):
        for x in self.split(rest):
            if size == 1 and x.startswith('"'):
                try:
                    v = self.value(x)
                except Bad:
                    v = None
                if isinstance(v, str):
                    v = v.replace('$$', '$')
                    if v:
                        self.put('        .byte ' + ','.join(str(b) for b in v.encode('latin-1')))
                    continue
            if size == 1:
                try:
                    v = self.value(x)
                    if isinstance(v, str):
                        self.put('        .byte ' + ','.join(str(b) for b in v.replace('$$', '$').encode('latin-1')))
                        continue
                except Unknown:
                    pass
            self.put(f'        {({1: ".byte", 2: ".short", 4: ".word"})[size]} {self.address(x)}')

    def operand(self, s):
        """One operand: registers by their real names, constants worked out, addresses left."""
        s = s.strip()
        m = re.fullmatch(r'%([FB]?)([AT]?)(\d+)', s)
        if m:
            n = self.local.get(m[3], 0)
            # Without an F or a B it's one that's gone by, or else one to come: but not beyond a ROUT.
            if m[1] == 'F' or not m[1] and m[3] not in self.near:
                n += 1
            return f'.L{m[3]}_{n}'
        if s.startswith('#'):
            return '#' + self.address(s[1:])
        if s.startswith('='):
            return '=' + self.address(s[1:])
        if s.startswith('['):
            m = re.fullmatch(r'\[(.*?)\](!?)', s)
            return '[' + ','.join(self.operand(x) for x in self.split(m[1])) + ']' + m[2]
        if s.startswith('{'):
            m = re.fullmatch(r'\{(.*?)\}(\^?)', s)
            return '{' + ','.join('-'.join(self.operand(y) for y in x.split('-')) for x in m[1].split(',')) + '}' + m[2]
        m = re.fullmatch(r'(LSL|ASL|LSR|ASR|ROR|RRX)\s*(.*)', s, re.I)
        if m:
            return m[1] + ' ' + self.operand(m[2]) if m[2] else m[1]
        m = re.fullmatch(r'(-?)([A-Za-z_][A-Za-z0-9_]*)(!?)', s)
        if m:
            if m[2] in self.registers:
                return f'{m[1]}r{self.registers[m[2]]}{m[3]}'
            if m[2].upper() in REGISTERS:
                return f'{m[1]}r{REGISTERS[m[2].upper()]}{m[3]}'
            if m[2].startswith(('CPSR', 'SPSR')):
                return s
        return self.address(s)

    def line(self, label, op, rest, where):
        if op in ('*', 'EQU'):
            if label == 'OWNERRORS':                 # its messages in English inside it, rather than in a file of RISC OS's
                rest = '1'
            try:
                self.values[label] = self.value(rest)
            except Unknown:
                self.put(f'        .set B_{label}, {self.address(rest)}')
            return
        if op == 'RN':
            self.registers[label] = self.registers.get(rest, REGISTERS.get(rest.upper())) if not rest.isdigit() else int(rest)
            self.values[label] = self.registers[label]
            return
        if op in ('GBLA', 'LCLA', 'GBLL', 'LCLL', 'GBLS', 'LCLS'):
            self.values.setdefault(rest, {'A': 0, 'L': False, 'S': ''}[op[3]])
            return
        if op in ('SETA', 'SETL', 'SETS'):
            self.values[label] = self.value(rest)
            return
        if op == '^':
            self.map = self.value(rest)
            return
        if op == '#':
            n = self.value(rest)
            if label:
                self.values[label] = self.map
                self.sizes[label] = n
            self.map += n
            return
        if op == '!':
            v = self.split(rest)
            if self.value(v[0]):
                raise Bad(v[1])
            return
        if op == 'ASSERT':
            for r in self.registers:
                self.values.setdefault(r, self.registers[r])
            for r, n in REGISTERS.items():
                self.values.setdefault(r, n)
            try:
                if not self.value(rest):
                    raise Bad('that isn\'t so')
            except Unknown:
                self.later.append((rest, where))
            return
        if op == 'Command':                          # what RISC OS would call it: there's none here
            return
        if op in ('TTL', 'AREA', 'ENTRY', 'ROUT', 'KEEP', 'ARM', 'CODE32', 'OPT', 'SUBT', 'EXPORT', 'IMPORT', 'INFO'):
            self.name(label)
            if op == 'ROUT':
                self.near.clear()
            return
        if op in self.macros or any(op.startswith(k) and v[0] and v[0][0].startswith('\0') for k, v in self.macros.items()):
            self.macro(label, op, rest, where)
            return
        if op == '=' or op == 'DCB':
            self.name(label)
            self.data(rest, 1)
            self.odd = True
            return
        if op == 'DCW':
            self.aligned(2)
            self.name(label)
            self.data(rest, 2)
            self.odd = True
            return
        if op in ('&', 'DCD'):
            self.aligned()
            self.name(label)
            self.data(rest, 4)
            return
        if op == 'ALIGN':
            self.name(label)
            self.put(f'        .balign {self.value(rest) if rest else 4}')
            self.odd = False
            return
        if op == '%':
            self.name(label)
            self.put(f'        .space {self.value(rest)}')
            self.odd = True
            return
        if op == 'LTORG':
            self.aligned()
            self.name(label)
            self.put('        .ltorg')
            return
        if not op:
            self.name(label)
            return
        if op == 'LDR_NEXT':
            # The end of loading a word that may not be on a boundary.
            d, a, x, y = (self.operand(v) for v in self.split(rest))
            n = self.local['w'] = self.local.get('w', 0) + 1
            # At an odd address there's a next word to be read; at an even one, there may not be.
            for t in (f'moveq {d}, {y}', f'beq 1{n}f', f'mov {x}, {x}, lsl #3', f'mov {y}, {y}, lsr {x}', f'bic {d}, {a}, #3', f'ldr {d}, [{d}, #4]', f'rsb {x}, {x}, #32', f'orr {d}, {y}, {d}, lsl {x}'):
                self.put('        ' + t)
            self.put(f'1{n}:')
            return
        self.aligned()
        self.name(label)
        if op.startswith('SWI') and op[3:] in [''] + CONDS:
            self.put(f'        {op.lower()} {self.value(rest) & 0xFFFFFF:#x}')
            return
        if op == '\0':
            return
        m = re.fullmatch(r'ADR(..)?L|ADRL(..)?', op)
        if m and op != 'ADRLT'[:0]:
            c = m[1] or m[2] or ''
            r, a = self.split(rest)
            self.put(f'        adr{c.lower()}l {self.operand(r)}, {self.operand(a)}')
            return
        ops = [self.operand(x) for x in self.split(rest)]
        self.put(f'        {op.lower()} {", ".join(ops)}')
        # Big constants are kept near what uses them. Acorn's looked for them in both directions, and the GNU one only looks ahead, so it needs a few more places for them.
        if any(o.startswith('=') for o in ops):
            self.waiting = self.waiting or len(self.out)
        if self.waiting and len(self.out) - self.waiting > 200 and (op == 'MOV' and ops == ['r15', 'r14'] or op == 'LDMFD' and ops[-1].endswith('r15}')):
            self.put('        .ltorg')
            self.waiting = 0

    def macro(self, label, op, rest, where):
        cc = ''
        if op not in self.macros:
            k = next(k for k, v in self.macros.items() if op.startswith(k) and v[0] and v[0][0].startswith('\0'))
            cc, op = op[len(k):], k
        m = self.macros[op]
        ps, args = m[0], self.split(rest)
        p = {}
        if ps and ps[0].startswith('\0'):
            p[ps[0][1:]] = cc
            ps = ps[1:]
        for n, x in enumerate(ps):
            v = args[n] if n < len(args) else ''
            p[x] = v[1:-1] if v.startswith('"') and v.endswith('"') else v
        if len(m) > 2:
            if m[2]:
                p[m[2]] = label
            elif label:
                self.name(label)
        else:
            p['l'] = label
        self.run(m[1], f'{where} {op}', p)


if __name__ == '__main__':
    a = Assembler()
    a.values.update({'OWNERRORS': 1, 'standalone': False, 'international_help': False})
    a.run(a.file('BASIC105'), 'BASIC105')
    if len(sys.argv) > 2:                            # the names of the calls, for SYS
        with open(sys.argv[2], 'w') as f:
            f.write('// Made by makebasic.py\nstatic const struct { uint32_t n; const char* name; } CALLS[] = {\n' + ''.join(f'    {{{v:#x}, "{k}"}},\n' for k, v in KNOWN.items() if '_' in k and k.split('_')[0] in ('OS', 'Sound', 'Wimp', 'MessageTrans', 'ColourTrans', 'Territory')) + '};\n')
            h = [l for l in open(os.path.join(ACORN, 'CmdHelp'), encoding='latin-1').read().split('\n') if l and l[0] != '#' and ':' in l]
            f.write('static const char HELP_WORDS[] =\n' + ''.join('    "' + ''.join(c if 32 <= ord(c) < 127 and c not in '"\\' else f'\\{ord(c):03o}' for c in l) + '\\n"\n' for l in h) + ';\n')
    for rest, where in a.later:
        try:
            if not a.value(rest):
                sys.exit(f'{where}: {rest} is not so')
        except Unknown:
            pass
    with open(sys.argv[1], 'w') as f:
        v = a.values
        for n, x in (('escape', v['VARS'] + v['ESCFLG']), ('page', v['VARS'] + v['PAGE']), ('top', v['VARS'] + v['TOP']), ('line', v['VARS'] + v['STRACC'])):
            f.write(f'        .global basic_{n}\n        .set basic_{n}, {x}\n')
        f.write('@ Made by makebasic.py from Acorn\'s BBC BASIC V, which is Copyright 1997-2001 Pace Micro Technology and others, Apache 2.0.\n        .section .text.basic, "ax"\n        .arm\n        .syntax divided\n        .balign 4\n        .global B_MODULEMAIN\n')
        f.write('\n'.join(a.out) + '\n')
    print(len(a.out), 'lines')
