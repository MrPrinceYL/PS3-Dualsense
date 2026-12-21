"""Tiny xref helper for the decrypted ps2_netemu.elf (4.84): strings, TOC
slots and the code loading them, OPDs and callers. Usage examples:
  python tools/nexref.py str HidGamepadMgr
  python tools/nexref.py val 0x3016a8      (TOC slots, then code refs)
  python tools/nexref.py calls 0x105308     (bl callers, OPD + data refs)"""
import struct
import sys

ELF = 'E:/PS3-Dualsense/re/netemu/ps2_netemu.elf'
TOC = 0x751280
SEGS = [(0x0, 0x10000, 0x2ff940), (0x300000, 0x310000, 0x44e930), (0x821000, 0x761000, 0x2ffa00)]
d = open(ELF, 'rb').read()


def v2f(v):
    for va, off, sz in SEGS:
        if va <= v < va + sz:
            return off + v - va
    return None


def f2v(o):
    for va, off, sz in SEGS:
        if off <= o < off + sz:
            return va + o - off
    return None


def q(v):
    return struct.unpack('>Q', d[v2f(v):v2f(v) + 8])[0]


def find_all(b):
    r, i = [], d.find(b)
    while i >= 0:
        r.append(i)
        i = d.find(b, i + 1)
    return r


CODE = d[0x10000:0x10000 + 0x2ff940]
WORDS = struct.unpack('>%dI' % (len(CODE) // 4), CODE)


def toc_refs(slot):
    """code loading TOC slot with ld/addi rX, off(r2)"""
    off = slot - TOC
    if not -0x8000 <= off < 0x8000:
        return []
    r = []
    for i, w in enumerate(WORDS):
        if (w >> 16) & 0x1F == 2 and (w & 0xFFFF) == (off & 0xFFFF):
            op = w >> 26
            if op == 58 and (w & 3) == 0 or op == 14:
                r.append(4 * i)
    return r


def bl_callers(t):
    r = []
    for i, w in enumerate(WORDS):
        if w >> 26 == 18 and (w & 3) == 1:
            li = w & 0x03FFFFFC
            if li & 0x02000000:
                li -= 0x04000000
            if 4 * i + li == t:
                r.append(4 * i)
    return r


def func_start(a):
    """walk back to the stdu r1 prologue"""
    i = a // 4
    while i > 0 and (WORDS[i] >> 16) != 0xF821:
        i -= 1
    return 4 * i


cmd, arg = sys.argv[1], sys.argv[2]
if cmd == 'str':
    for o in find_all(arg.encode()):
        v = f2v(o)
        print('str', hex(v))
        for s in find_all(struct.pack('>Q', v)):
            sv = f2v(s)
            print('  slot', hex(sv), 'code', [hex(c) + '/' + hex(func_start(c)) for c in toc_refs(sv)])
elif cmd == 'val':
    v = int(arg, 0)
    for s in find_all(struct.pack('>Q', v)):
        sv = f2v(s)
        print('slot', hex(sv), 'code', [hex(c) + '/' + hex(func_start(c)) for c in toc_refs(sv)])
elif cmd == 'calls':
    t = int(arg, 0)
    print('bl from', [hex(c) + '/' + hex(func_start(c)) for c in bl_callers(t)])
    for s in find_all(struct.pack('>Q', t)):
        sv = f2v(s)
        print('opd', hex(sv), 'refs', [hex(f2v(x)) for x in find_all(struct.pack('>Q', sv))],
              'toc', [hex(c) + '/' + hex(func_start(c)) for c in toc_refs(sv)])
