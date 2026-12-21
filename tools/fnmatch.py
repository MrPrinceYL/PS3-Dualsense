"""Find netemu counterparts of LV2 4.84 functions by normalized code.
usage: python tools/fnmatch.py <lv2 hex addr>..."""
import struct, sys
LV2 = 'E:/PS3-Wifi/re/lv2_484CEX.bin'
NE = 'E:/PS3-Dualsense/re/netemu/ps2_netemu.elf'
lv = open(LV2, 'rb').read()
ne = open(NE, 'rb').read()[0x10000:0x10000 + 0x2ff940]

def norm(w):
    op = w >> 26
    if op in (16, 18):            # branches: opcode only
        return op << 26 | (w & 3)
    if op in (14, 15, 24, 25, 32, 34, 36, 38, 40, 44, 58, 62, 10, 11, 28) and ((w >> 16) & 31) == 2:
        return w & 0xFFFF0000     # r2-relative: drop displacement
    return w

def func(buf, a):
    ws = []
    while a + 4 <= len(buf):
        w = struct.unpack('>I', buf[a:a + 4])[0]
        ws.append(w)
        a += 4
        if w == 0x4E800020 and len(ws) > 4:
            break
    return ws

RAW = struct.unpack('>%dI' % (len(ne) // 4), ne)
IDX = [i for i, w in enumerate(RAW) if w != 0x60000000]   # netemu: nop after bl
NW = [norm(RAW[i]) for i in IDX]
for arg in sys.argv[1:]:
    la = int(arg, 16)
    pat = [norm(w) for w in func(lv, la) if w != 0x60000000][:int(__import__("os").environ.get("NPAT","24"))]
    hits = []
    for i in range(len(NW) - len(pat)):
        if NW[i] == pat[0] and NW[i:i + len(pat)] == pat:
            hits.append(hex(4 * IDX[i]))
    print(arg, len(pat), hits[:5])
