#!/usr/bin/env python3
"""Pad a payload's code to its context offset, optionally place a template,
up to DS5K_BIN_SIZE. Usage: mkpad.py code out CTX_DEFINE [TPL_DEFINE file]"""
import re, sys
h = open('ds5k.h').read()
val = lambda n: int(re.search(rf'#define {n}\s+(0x[0-9A-Fa-f]+|\d+)', h).group(1), 0)
total, ctx_off = val('DS5K_BIN_SIZE'), val(sys.argv[3])
code = open(sys.argv[1], 'rb').read()
if len(code) > ctx_off:
    sys.exit(f'code {len(code):#x} exceeds {sys.argv[3]} {ctx_off:#x}')
img = bytearray(code.ljust(total, b'\0'))
if len(sys.argv) > 5:
    off, tpl = val(sys.argv[4]), open(sys.argv[5], 'rb').read()
    assert len(tpl) == 0x26E and tpl[2:6] in (bytes.fromhex('054c0ce6'), bytes.fromhex('054c05c4')), 'bad record template'
    img[off:off + len(tpl)] = tpl
open(sys.argv[2], 'wb').write(img)
print(f'{sys.argv[2]}: code {len(code):#x}, total {total:#x} bytes')
