"""Build src/kernel/ds4_bt_record.bin: the kernel's BT HID record (as
FUN_F88C8 / FUN_F87FC store it, 0x26E bytes) for the DualShock 4, from the
DS4's own SDP response (HID record, attribute 0x0206) as documented on
psdevwiki (PS4 wiki, "DS4-BT", SDP response of a CUH-ZCT1). Header bytes
other than the PID and the name are the DualSense's (same HID attributes:
subclass 0x08, country 0, parser 0x0111, supervision timeout 0x1F40,
reconnect + remote wake). Usage: python tools/mk_ds4_record.py"""
import os

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
K = os.path.join(ROOT, 'src', 'kernel')

# SDP response bytes 0xD0..0x23F: attribute 0x0206 value from its inner
# element on ("36 01 69 08 22 26 01 64" + 0x164 descriptor bytes)
SDP = bytes.fromhex('''
36 01 69 08 22 26 01 64 05 01 09 05 A1 01 85 01
09 30 09 31 09 32 09 35 15 00 26 FF 00 75 08 95
04 81 02 09 39 15 00 25 07 75 04 95 01 81 42 05
09 19 01 29 0E 15 00 25 01 75 01 95 0E 81 02 75
06 95 01 81 01 05 01 09 33 09 34 15 00 26 FF 00
75 08 95 02 81 02 06 04 FF 85 02 09 24 95 24 B1
02 85 A3 09 25 95 30 B1 02 85 05 09 26 95 28 B1
02 85 06 09 27 95 34 B1 02 85 07 09 28 95 30 B1
02 85 08 09 29 95 2F B1 02 06 03 FF 85 03 09 21
95 26 B1 02 85 04 09 22 95 2E B1 02 85 F0 09 47
95 3F B1 02 85 F1 09 48 95 3F B1 02 85 F2 09 49
95 0F B1 02 06 00 FF 85 11 09 20 15 00 26 FF 00
75 08 95 4D 81 02 09 21 91 02 85 12 09 22 95 8D
81 02 09 23 91 02 85 13 09 24 95 CD 81 02 09 25
91 02 85 14 09 26 96 0D 01 81 02 09 27 91 02 85
15 09 28 96 4D 01 81 02 09 29 91 02 85 16 09 2A
96 8D 01 81 02 09 2B 91 02 85 17 09 2C 96 CD 01
81 02 09 2D 91 02 85 18 09 2E 96 0D 02 81 02 09
2F 91 02 85 19 09 30 96 22 02 81 02 09 31 91 02
06 80 FF 85 82 09 22 95 3F B1 02 85 83 09 23 B1
02 85 84 09 24 B1 02 85 90 09 30 B1 02 85 91 09
31 B1 02 85 92 09 32 B1 02 85 93 09 33 B1 02 85
A0 09 40 B1 02 85 A4 09 44 B1 02 C0''')

assert SDP[:3] == bytes([0x36, 0x01, 0x69]) and len(SDP) == 3 + 0x169
assert SDP[3:8] == bytes.fromhex('0822260164') and SDP[-1] == 0xC0
ds5 = open(os.path.join(K, 'ds5_bt_record.bin'), 'rb').read()
assert len(ds5) == 0x26E and ds5[2:6] == bytes.fromhex('054c0ce6')
rec = bytearray(0x26E)
rec[:0x10] = ds5[:0x10]
rec[4:6] = bytes.fromhex('05c4')
name = b'Wireless Controller'
rec[0x10:0x10 + len(name)] = name
body = bytes([0x36, 0x00, SDP[2]]) + SDP          # FUN_F87FC's wrapper
rec[0x76:0x78] = len(body).to_bytes(2, 'big')
rec[0x78:0x78 + len(body)] = body
open(os.path.join(K, 'ds4_bt_record.bin'), 'wb').write(rec)
print('ds4_bt_record.bin: sdp', hex(len(body)))
