"""Print the ds5k event trace (struct ds5_trace in src/kernel/ds5k.h) live
from the console, through webMAN's peek (E:/PS3-Wifi/tools/wm_peek.py).
Usage: python tools/ds5trace.py [offsetof(struct ds5k_ctx, tr)]"""
import struct
import sys

sys.path.insert(0, 'E:/PS3-Wifi/tools')
import wm_peek as W  # noqa: E402

TR_OFF = int(sys.argv[1], 0) if len(sys.argv) > 1 else 0x390
NTRACE = 32
TAGS = {'A': 'attach (a=usb, b=hid id, v=ldd)', 'R': 'register (a=idx, b=ret)',
        'H': 'handover (a=usb idx, b=bt idx)', 'C': 'charge only (a=idx)',
        'N': 'new conn (a=conn 1 usb 2 bt, b=unreg<<8|idx)', 'P': 'PS flag (a)',
        'I': 'first ioctl (a=cmd, b=ret)',
        'n': 'DS4 new conn (as N)', 'p': 'DS4 PS flag (a)'}


def q(a):
    return int.from_bytes(W.peek(a, 8), 'big')


opd = q(0x8000000000356EA8 + 0x68)
k = opd - 0x28                       # ds5k ctx: its report OPD is in the vtable
if q(opd - 0x38) == 0x4453344B484F4F4B:  # unless ds4k sits on top ("DS4KHOOK")
    k = q(opd - 0x38 + 0x10)         # ds4k ctx -> k = ds5k ctx
raw = W.peek(k + TR_OFF, 8 + 16 * NTRACE)
n = struct.unpack('>I', raw[:4])[0]
print('ctx', hex(k), 'events', n)
for j in range(max(0, n - NTRACE), n):
    o = 8 + 16 * (j % NTRACE)
    tb, tag, a, b, v = struct.unpack('>IBBHQ', raw[o:o + 16])
    t = chr(tag)
    print(f'{tb * 65536 / 79.8e6:10.3f}s {t} a={a:#04x} b={b:#06x} v={v:#x}  {TAGS.get(t, "")}')
