#!/usr/bin/env python3
"""Pad the code to DS5K_CTX_OFF and append the zeroed context, up to DS5K_BIN_SIZE (values from ds5k.h)."""
import re, sys
h = open('ds5k.h').read()
val = lambda n: int(re.search(rf'#define {n}\s+(0x[0-9A-Fa-f]+|\d+)', h).group(1), 0)
ctx_off, total = val('DS5K_CTX_OFF'), val('DS5K_BIN_SIZE')
code = open(sys.argv[1], 'rb').read()
if len(code) > ctx_off:
    sys.exit(f'code {len(code):#x} exceeds DS5K_CTX_OFF {ctx_off:#x}')
open(sys.argv[2], 'wb').write(code.ljust(total, b'\0'))
print(f'{sys.argv[2]}: code {len(code):#x}, total {total:#x} bytes')
