"""Patch the decrypted ps2_netemu.elf (4.84 Rebug/Cobra 8.1, the copy in
/dev_flash/ps2emu/) so the DualSense works in PS2 games:

  A  BT device table, short format (FUN_BA9F0): a DualSense gets its HID
     record (SDP HIDDescriptorList from src/kernel/ds5_bt_record.bin), as the
     emulator does itself for the Move, Navigation and a Hori pad.
  B  BT database setup (FUN_BB6B8): a DualSense is registered (link key and
     HID record, class of device 0x2508) like those pads; the emulator only
     takes the DS3 and them, so a DualSense could not connect.
  E  The table comes from /tmp/game/ps2bootparam.dat, which VSH fills only
     with pads registered in the settings; the DualSenses paired by cable are
     appended from /dev_hdd0/tmp/ds5pads.bin (the plugin writes it: address,
     link key, record), so B registers them.
  C  PS button: the emulator's read path (FUN_10B020) turns dev+0x2DC into
     the PS button, which only its DS3 driver sets. A wrapper around the HID
     gamepad report entry (vtable 0x939190 +0x68, FUN_10D45C) sets it from
     the decoded state (button 13 = bit 0x1000), as ds5k does in LV2.

Code goes into a zero gap of the text segment (Cobra's own netemu code ends
at 0x47D0). Usage: python netemu_patch.py in.elf out.elf (make_ps2_netemu.py does it all)"""
import os
import struct
import sys

TEXT_OFF = 0x10000                    # file offset of VA 0 (segment 0)
DATA_SEG = (0x821000, 0x761000)       # VA, file offset
TOC = 0x751280
CAVE = 0x7000                         # .. 0x7E00, zero in the 4.84 netemu
MEMCPY = 0x118A90
REPORT = 0x10D45C                     # HID gamepad report entry
VT_REPORT_SLOT = 0x939190 + 0x68      # holds its OPD (0x7360A0)
REPORT_OPD = 0x7360A0
HERE = os.path.dirname(os.path.abspath(__file__))
TPL = next(p for p in (os.path.join(HERE, 'ds5_bt_record.bin'),               # release zip
                       os.path.join(HERE, '..', 'src', 'kernel', 'ds5_bt_record.bin'))  # repo
           if os.path.exists(p))
IOCTL = 0x10A7A4                      # HID gamepad ioctl entry (dev, cmd, a, b)
VT_IOCTL_SLOT = 0x939190 + 0x50       # holds its OPD (0x735DB8)
IOCTL_OPD = 0x735DB8
UFS_OPEN, UFS_READ, UFS_CLOSE = 0x1ECC5C, 0x1ED5CC, 0x1ECB10   # as FUN_11AF94 uses them
BOOTPARAM_SET = 0x11B1B4              # FUN_11AF94: BT table read, sth r27,0x2254(r30)
PADS_PATH = 0x7910                    # written by the plugin (DS45_NETEMU_FILE)
REC = 0x218

# ---- PowerPC encoders --------------------------------------------------
def D(op, t, a, imm): return (op << 26) | (t << 21) | (a << 16) | (imm & 0xFFFF)
def li(t, v): return D(14, t, 0, v)
def lis(t, v): return D(15, t, 0, v)
def ori(a, s, v): return D(24, s, a, v)
def lwz(t, d, a): return D(32, t, a, d)
def lhz(t, d, a): return D(40, t, a, d)
def stw(s, d, a): return D(36, s, a, d)
def sth(s, d, a): return D(44, s, a, d)
def stb(s, d, a): return D(38, s, a, d)
def addi(t, a, v): return D(14, t, a, v)
def ld(t, d, a): return D(58, t, a, d & ~3)
def std(s, d, a): return D(62, s, a, d & ~3)
def stdu(s, d, a): return D(62, s, a, (d & ~3) | 1)
def oris(a, s, v): return D(25, s, a, v)
def cmpwi7(a, v): return (11 << 26) | (7 << 23) | (a << 16) | (v & 0xFFFF)
def cmpdi7(a, v): return (11 << 26) | (7 << 23) | (1 << 21) | (a << 16) | (v & 0xFFFF)
def cmplwi7(a, v): return (10 << 26) | (7 << 23) | (a << 16) | (v & 0xFFFF)
def cmpw7(a, b): return (31 << 26) | (7 << 23) | (a << 16) | (b << 11)
def mr(a, s): return (31 << 26) | (s << 21) | (a << 16) | (s << 11) | (444 << 1)
def rlwinm(a, s, sh, mb, me): return (21 << 26) | (s << 21) | (a << 16) | (sh << 11) | (mb << 6) | (me << 1)
MFLR0, MTLR0, BLR, NOP = 0x7C0802A6, 0x7C0803A6, 0x4E800020, 0x60000000


class Asm:
    def __init__(self, base):
        self.base, self.w, self.labels, self.fix = base, [], {}, []

    @property
    def pc(self): return self.base + 4 * len(self.w)

    def __call__(self, *ws): self.w.extend(ws)

    def label(self, n): self.labels[n] = self.pc

    def br(self, kind, target):        # kind: b, bl, beq7, bne7; target label or int
        self.fix.append((len(self.w), kind, target))
        self.w.append(0)

    def link(self):
        for i, kind, t in self.fix:
            to = self.labels[t] if isinstance(t, str) else t
            disp = to - (self.base + 4 * i)
            if kind in ('b', 'bl'):
                assert -0x2000000 <= disp < 0x2000000
                self.w[i] = 0x48000000 | (disp & 0x3FFFFFC) | (kind == 'bl')
            else:
                assert -0x8000 <= disp < 0x8000
                bo_bi = {'beq7': 0x419E0000, 'bne7': 0x409E0000, 'blt7': 0x419C0000, 'ble7': 0x409D0000}[kind]
                self.w[i] = bo_bi | (disp & 0xFFFC)
        return b''.join(struct.pack('>I', x) for x in self.w)


def branch_word(at, to, link=False):
    disp = to - at
    assert -0x2000000 <= disp < 0x2000000
    return 0x48000000 | (disp & 0x3FFFFFC) | link


def main(src, dst):
    elf = bytearray(open(src, 'rb').read())
    tpl = open(TPL, 'rb').read()
    sdp_len = struct.unpack('>H', tpl[0x76:0x78])[0]
    sdp = tpl[0x78:0x78 + sdp_len]
    assert tpl[2:6] == bytes.fromhex('054c0ce6') and sdp[0] == 0x36 and sdp_len <= 0x1F6

    def w32(va, v): elf[TEXT_OFF + va:TEXT_OFF + va + 4] = struct.pack('>I', v)
    def r32(va): return struct.unpack('>I', elf[TEXT_OFF + va:TEXT_OFF + va + 4])[0]

    # the patch sites must still hold the 4.84 code
    expect = {0xBACF4: lwz(0, 0x158, 1), 0xBB81C: cmpwi7(31, 0xF), 0xBBBAC: branch_word(0xBBBAC, 0xBB81C),
              0xBACE8: 0x6D60054C, 0xBB814: cmpw7(9, 23)}
    for va, v in expect.items():
        assert r32(va) == v, 'unexpected code at %x: %08x' % (va, r32(va))
    vt = DATA_SEG[1] + VT_REPORT_SLOT - DATA_SEG[0]
    assert struct.unpack('>Q', elf[vt:vt + 8])[0] == REPORT_OPD
    assert elf[TEXT_OFF + CAVE:TEXT_OFF + 0x7E00] == bytes(0x7E00 - CAVE)

    a = Asm(CAVE)
    # -- A: r0 = entry PID ^ 054C0000 (from the 05AF test), r29 = record ----
    a.label('A')
    a(cmpwi7(0, 0x0CE6)); a.br('beq7', 'A_ds')
    a(cmpwi7(0, 0x0DF2)); a.br('beq7', 'A_ds')
    a(lwz(0, 0x158, 1)); a.br('b', 0xBAA6C)            # as before: next entry
    a.label('A_ds')
    a(lwz(9, 0xC, 29), oris(9, 9, 0x4000), stw(9, 0xC, 29))
    a(li(0, sdp_len), sth(0, 0x20, 29))
    a(addi(3, 29, 0x22), lis(4, CAVE_SDP >> 16), ori(4, 4, CAVE_SDP & 0xFFFF), li(5, sdp_len))
    a.br('bl', MEMCPY); a(NOP)                        # same TOC: no r2 restore
    a(lwz(0, 0x158, 1)); a.br('b', 0xBAA6C)

    # -- B: r29 = table entry, r31 = index --------------------------------
    a.label('B')
    a(lwz(0, 8, 29), lis(12, 0x054C), ori(12, 12, 0x0CE6), cmpw7(0, 12)); a.br('beq7', 'B_ds')
    a(lis(12, 0x054C), ori(12, 12, 0x0DF2), cmpw7(0, 12)); a.br('beq7', 'B_ds')
    a.label('B_cont')
    a(cmpwi7(31, 0xF)); a.br('b', 0xBB820)
    a.label('B_ds')
    a(li(0, 0x2508), stw(0, 0x3C8, 1)); a.br('b', 0xBBA58)   # the Move's path

    # -- C: report wrapper ---------------------------------------------------
    a.label('C')
    a(stdu(1, -0x80, 1), MFLR0, std(0, 0x90, 1), std(31, 0x78, 1), mr(31, 3))
    a.br('bl', REPORT); a(NOP)
    a(lhz(9, 0x2A, 31), cmpwi7(9, 0x054C)); a.br('bne7', 'C_out')
    a(lhz(9, 0x2C, 31), cmpwi7(9, 0x0CE6)); a.br('beq7', 'C_ps')
    a(cmpwi7(9, 0x0DF2)); a.br('bne7', 'C_out')
    a.label('C_ps')
    a(ld(9, 0xB0, 31), cmpdi7(9, 0)); a.br('beq7', 'C_out')
    a(lwz(9, 0, 9), rlwinm(9, 9, 20, 31, 31), stb(9, 0x2DC, 31))
    a.label('C_out')
    a(ld(0, 0x90, 1), ld(31, 0x78, 1), MTLR0, addi(1, 1, 0x80), BLR)

    # -- D: ioctl wrapper, battery (ioctl 4, one byte) as ds5k: DS3 format
    #       0..5, 0xEE charging, 0xEF full, from the USB report's status
    a.label('D')
    a(rlwinm(0, 4, 0, 24, 31), cmpwi7(0, 4)); a.br('bne7', 'D_orig')
    a(cmpdi7(6, 1)); a.br('bne7', 'D_orig')
    a(cmpdi7(5, 0)); a.br('beq7', 'D_orig')
    a(lhz(9, 0x2A, 3), cmpwi7(9, 0x054C)); a.br('bne7', 'D_orig')
    a(lhz(9, 0x2C, 3), cmpwi7(9, 0x0CE6)); a.br('beq7', 'D_ds')
    a(cmpwi7(9, 0x0DF2)); a.br('bne7', 'D_orig')
    a.label('D_ds')
    a(ld(10, 0xC8, 3), cmpdi7(10, 54)); a.br('blt7', 'D_orig')
    a(ld(9, 0xC0, 3), cmpdi7(9, 0)); a.br('beq7', 'D_orig')
    a(D(34, 0, 9, 0), cmpwi7(0, 1)); a.br('bne7', 'D_orig')
    a(D(34, 9, 9, 53))                                # status: lo level, hi state
    a(rlwinm(10, 9, 28, 28, 31), rlwinm(11, 9, 0, 28, 31))
    a(li(0, 0xEF), cmpwi7(10, 2)); a.br('beq7', 'D_put')
    a(li(0, 0xEE), cmpwi7(10, 1)); a.br('beq7', 'D_put')
    a(li(0, 1), cmpwi7(11, 0)); a.br('beq7', 'D_put')
    a(li(0, 2), cmplwi7(11, 2)); a.br('ble7', 'D_put')
    a(li(0, 3), cmplwi7(11, 4)); a.br('ble7', 'D_put')
    a(li(0, 4), cmplwi7(11, 7)); a.br('ble7', 'D_put')
    a(li(0, 5))
    a.label('D_put')
    a(stb(0, 0, 5), li(3, 0), BLR)
    a.label('D_orig')
    a.br('b', IOCTL)

    # -- E: VSH hands over only the pads registered in the settings; append
    #       the DualSenses paired by cable (records the plugin wrote, the long
    #       0x218 format) to the table it read from ps2bootparam.dat.
    #       r30 = emulator state (table count +0xD0, records +0xD4), r27 = size
    a.label('E')
    a(sth(27, 0x2254, 30), cmpwi7(27, 0x2184)); a.br('bne7', 'E_out')
    a(li(3, 0), lis(4, PADS_PATH >> 16), ori(4, 4, PADS_PATH & 0xFFFF)); a.br('bl', UFS_OPEN); a(NOP)
    a(cmpwi7(3, 0)); a.br('blt7', 'E_out')
    a(mr(28, 3))                                      # r28: restored by the epilogue
    a(lwz(9, 0xD0, 30), D(8, 6, 9, 16))                 # subfic r6 = 16 - count
    a(D(7, 6, 6, REC), cmpwi7(6, 0)); a.br('ble7', 'E_cls')   # mulli
    a(D(7, 9, 9, REC), addi(5, 30, 0xD4), (31 << 26) | (5 << 21) | (5 << 16) | (9 << 11) | (266 << 1))
    a(li(4, 0)); a.br('bl', UFS_READ); a(NOP)
    a(cmpwi7(3, REC)); a.br('blt7', 'E_cls')
    a(li(9, REC), (31 << 26) | (3 << 21) | (3 << 16) | (9 << 11) | (459 << 1))   # divwu
    a(lwz(9, 0xD0, 30), (31 << 26) | (9 << 21) | (9 << 16) | (3 << 11) | (266 << 1), stw(9, 0xD0, 30))
    a.label('E_cls')
    a(mr(3, 28)); a.br('bl', UFS_CLOSE); a(NOP)
    a.label('E_out')
    a.br('b', BOOTPARAM_SET + 4)
    code = a.link()

    opd_va = (CAVE + len(code) + 15) & ~15
    assert opd_va + 32 <= PADS_PATH and CAVE_SDP + len(sdp) <= 0x7E00
    elf[TEXT_OFF + CAVE:TEXT_OFF + CAVE + len(code)] = code
    elf[TEXT_OFF + opd_va:TEXT_OFF + opd_va + 16] = struct.pack('>QQ', a.labels['C'], TOC)
    elf[TEXT_OFF + CAVE_SDP:TEXT_OFF + CAVE_SDP + len(sdp)] = sdp

    opd_d = opd_va + 16
    elf[TEXT_OFF + opd_d:TEXT_OFF + opd_d + 16] = struct.pack('>QQ', a.labels['D'], TOC)
    vi = DATA_SEG[1] + VT_IOCTL_SLOT - DATA_SEG[0]
    assert struct.unpack('>Q', elf[vi:vi + 8])[0] == IOCTL_OPD
    elf[vi:vi + 8] = struct.pack('>Q', opd_d)
    path = b'/tmp/ds5pads.bin\0'
    elf[TEXT_OFF + PADS_PATH:TEXT_OFF + PADS_PATH + len(path)] = path
    assert r32(BOOTPARAM_SET) == sth(27, 0x2254, 30)
    w32(BOOTPARAM_SET, branch_word(BOOTPARAM_SET, a.labels['E']))
    w32(0xBACF4, branch_word(0xBACF4, a.labels['A']))
    w32(0xBB81C, branch_word(0xBB81C, a.labels['B']))
    w32(0xBBBAC, branch_word(0xBBBAC, a.labels['B_cont']))
    elf[vt:vt + 8] = struct.pack('>Q', opd_va)
    open(dst, 'wb').write(elf)
    print('code %#x..%#x, opd %#x, sdp %#x (%#x bytes)' % (CAVE, CAVE + len(code), opd_va, CAVE_SDP, len(sdp)))


CAVE_SDP = 0x7A00

if __name__ == '__main__':
    main(sys.argv[1], sys.argv[2])
