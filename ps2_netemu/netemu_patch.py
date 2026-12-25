"""Patch the decrypted ps2_netemu.elf (the copy of a Cobra firmware, 4.84 to
4.93 CEX, in /dev_flash/ps2emu/, with the zero tail of netemu_chain.py) so the DualSense works in PS2 games:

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
  N  nex (src/kernel/nex.c, nex.bin at NEX_BASE): pairing over USB in
     the emulator, as ds5p in the XMB. Its pairing manager (a copy of
     LV2's) takes the DualSense (features 0x09/0x0A for the Move's
     0x04/0x05), registers it like B and writes it into ds5pads.bin, where
     the plugin takes the link key into the XMB. A pad paired in the XMB
     (key known from that file) is not paired again; one paired elsewhere
     is. Also as ds5k in the XMB: rumble, lightbar and player LEDs (output
     report 0x31), battery, PS button, over BT and USB; the BT read takes
     the extended report the pad then sends (too long for the emulator's
     buffer); LEDs follow the port of the emulator's pad manager. Log: /dev_hdd0/tmp/ds5ne.log (tools/ds5ne_log.py).
     The DualShock 4 (experimental) the same way: A and B with its own
     record (src/kernel/ds4_bt_record.bin), features 0x12/0x13, report 0x11.

The PS menu entries "Assign Slots" and "Headset Volume" are separate projects
(PS3-PS2NetEMU-MCSlots, PS3-Headset-Output): their installers patch the
emulator on top of this patch, in the zero tail of the text segment
(0x2900AC..0x2FF940, netemu_chain.py), at 0x2E0000 and 0x2F0000. This patch
takes only 0x2D0000..0x2E0000 there (nex), which no link uses (PITFALLS,
"Shared PS2 emulator chain").

Patches A, B, E, tables and templates go into a zero gap of the text segment
(Cobra's own netemu code ends before 0x4820). Usage: python netemu_patch.py in.elf
out.elf (make_ps2_netemu.py does it all)"""
import os
import struct
import sys

TEXT_OFF = 0x10000                    # file offset of VA 0 (segment 0)
DATA_SEG = (0x821000, 0x761000)       # VA, file offset
TOC = 0x751280
# free in the netemu: 0x4820..0x7E00, zero (text section 0x3800..0x7FF0, Cobra's
# code in it ends at 0x47C7 in Rebug 4.84, at 0x4807 in Evilnat 4.93). Layout: pad type table | nex OPDs | BT record
# template | pads path | patches A, B, E | DS4 BT record template. nex: in
# the zero tail.
CAVE, CAVE_END = 0x4C40, 0x4E00
LOW, LOW_END = 0x4820, 0x7E00
MEMCPY = 0x118A90
VT_REPORT_SLOT = 0x939190 + 0x68      # holds its OPD (0x7360A0)
REPORT_OPD = 0x7360A0
HERE = os.path.dirname(os.path.abspath(__file__))
def _find(name):  # release zip, repo
    return next(p for p in (os.path.join(HERE, name), os.path.join(HERE, '..', 'src', 'kernel', name))
                if os.path.exists(p))
TPL = _find('ds5_bt_record.bin')
TPL4 = _find('ds4_bt_record.bin')
VT_IOCTL_SLOT = 0x939190 + 0x50       # holds its OPD (0x735DB8)
IOCTL_OPD = 0x735DB8
UFS_OPEN, UFS_READ, UFS_CLOSE = 0x1ECC5C, 0x1ED5CC, 0x1ECB10   # as FUN_11AF94 uses them
BOOTPARAM_SET = 0x11B1B4              # FUN_11AF94: BT table read, sth r27,0x2254(r30)
PADS_PATH = 0x4C20                    # path of the file the plugin writes (DS45_NETEMU_FILE)
REC = 0x218
NEX = _find('nex.bin')
PADTYPE = 0x4820                      # copy of the pad type table, DualSense and DS4 added
NEX_BASE, NEX_END = 0x2D0000, 0x2E0000  # src/kernel/nex.ld; zero tail, no link uses it
# pad type table of the emulator's pad module (FUN_BC168 and others, only
# through this TOC entry): {VID, PID, 8 flags} x n after a 0x16-byte header,
# ends with FFFF FFFF. A pad not listed gets no battery query (shown as
# "Charge Complete", 0xEF) and the unknown-pad defaults. As in the XMB, the
# DualSense and the DS4 are DS3s there: their entries carry the DS3's
# (054C:0268) flags.
PADTYPE_TOC, PADTYPE_ORIG = 0x751280 - 0x5B80, 0x306E10
# The pad type struct has a fixed layout: header 0x16, entries + FFFFFFFF end
# (full: 12 entries end at 0xB2), u32 DS3 LED pattern per port at +0xB4
# (1 2 4 8 9 A C) and three 7-byte port orders at +0xD0 (FUN_BD0xx). Added
# entries run over both, so the copy keeps them behind the entries and the
# five fixed-offset reads point there (v3.2.0; before, the DualSense landed
# on player 2 and the LED/port data were wrong).
PT_LED, PT_ORDER = 0xB4, 0xD0                  # in the original
PT_LED_NEW, PT_ORDER_NEW = 0xE4, 0x100         # in the copy
PT_LED_READS = (0xBC7C8, 0xBCDF8, 0xBCFB4, 0xBD400)   # lwz rX,0xB4(r9), r9 = table + port * 4
PT_ORDER_READ = 0xBD0E4                        # addi r9,r26,0xD0
NEX_TPL = 0x49B0                      # src/kernel/nex.c NE_TPL; patch A copies its SDP record
NEX_TPL4 = 0x4E00                     # src/kernel/nex.c NE_TPL4: the DS4's
KEY_SITE, MEMSET = 0xE2824, 0x118A3C       # FUN_E27AC: bl memset(obj+0xA0, 0, 16), the link key
RX_SITE, MFCR_R12 = 0xA97C4, 0x7D800026   # FUN_A97C4 (BT HID read): mfcr r12
HAND_SITE, REG_CALL = 0x10EAEC, 0xCCF88  # FUN_10E9BC: bl FUN_CCF88 (register a HID gamepad)
VT_READ_SLOTS = ((0x939190 + 0x38, 0x735D58), (0x939190 + 0x40, 0x735DD0))   # pad data reads
NEX_OPDS = 0x4940                     # src/kernel/nex.c NEX_OPDS: report ioctl read38 read40
REG_SITE = 0xBBB90                    # lwz r7,0x3C8(r1) before bl FUN_A7834 (Move path)
# pairing manager: (site, word there, entry index of the thunk, link)
PM_SITES = ((0xE4480, 0x3920FFFF, 0, False),   # FUN_E429C (matcher inlined): li r9,-1 -> match
            (0xE2668, 0x38000004, 1, True),    # FUN_E2404: li r0,4 -> getid
            (0xE27C8, 0x38000005, 2, True),    # FUN_E26C4: li r0,5 -> setid
            (0xE2C68, 0x7FC3F378, 3, False),   # FUN_E2A24 (done inlined): mr r3,r30 -> done
            (0xE1D60, 0x4BFC2701, 4, True),    # FUN_E1C20: bl FUN_A4460 -> pair
            (0xE2EB0, 0x4BFFFF14, 5, False))   # FUN_E2D50: b 0xE2DC4 -> repair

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
    tpl4 = open(TPL4, 'rb').read()
    sdp4_len = struct.unpack('>H', tpl4[0x76:0x78])[0]
    assert len(tpl4) == 0x26E and tpl4[2:6] == bytes.fromhex('054c05c4') and \
        tpl4[0x78] == 0x36 and sdp4_len <= 0x1F6

    def w32(va, v): elf[TEXT_OFF + va:TEXT_OFF + va + 4] = struct.pack('>I', v)
    def r32(va): return struct.unpack('>I', elf[TEXT_OFF + va:TEXT_OFF + va + 4])[0]

    # the patch sites must still hold the 4.84 code
    expect = {0xBACF4: lwz(0, 0x158, 1), 0xBB81C: cmpwi7(31, 0xF), 0xBBBAC: branch_word(0xBBBAC, 0xBB81C),
              0xBACE8: 0x6D60054C, 0xBB814: cmpw7(9, 23)}
    for va, v in expect.items():
        assert r32(va) == v, 'unexpected code at %x: %08x' % (va, r32(va))
    vt = DATA_SEG[1] + VT_REPORT_SLOT - DATA_SEG[0]
    assert struct.unpack('>Q', elf[vt:vt + 8])[0] == REPORT_OPD
    assert elf[TEXT_OFF + LOW:TEXT_OFF + LOW_END] == bytes(LOW_END - LOW)
    assert elf[TEXT_OFF + NEX_BASE:TEXT_OFF + NEX_END] == bytes(NEX_END - NEX_BASE)

    a = Asm(CAVE)
    # -- A: r0 = entry PID ^ 054C0000 (from the 05AF test), r29 = record ----
    a.label('A')
    a(cmpwi7(0, 0x0CE6)); a.br('beq7', 'A_ds')
    a(cmpwi7(0, 0x0DF2)); a.br('beq7', 'A_ds')
    a(cmpwi7(0, 0x05C4)); a.br('beq7', 'A_ds4')
    a(cmpwi7(0, 0x09CC)); a.br('beq7', 'A_ds4')
    a(lwz(0, 0x158, 1)); a.br('b', 0xBAA6C)            # as before: next entry
    a.label('A_ds4')                                  # r4 = SDP record, r5 = its length
    a(lis(4, (NEX_TPL4 + 0x78) >> 16), ori(4, 4, (NEX_TPL4 + 0x78) & 0xFFFF), li(5, sdp4_len))
    a.br('b', 'A_rec')
    a.label('A_ds')
    a(lis(4, (NEX_TPL + 0x78) >> 16), ori(4, 4, (NEX_TPL + 0x78) & 0xFFFF), li(5, sdp_len))
    a.label('A_rec')
    a(lwz(9, 0xC, 29), oris(9, 9, 0x4000), stw(9, 0xC, 29))
    a(sth(5, 0x20, 29), addi(3, 29, 0x22))
    a.br('bl', MEMCPY); a(NOP)                        # same TOC: no r2 restore
    a(lwz(0, 0x158, 1)); a.br('b', 0xBAA6C)

    # -- B: r29 = table entry, r31 = index --------------------------------
    a.label('B')
    a(lwz(0, 8, 29), lis(12, 0x054C), ori(12, 12, 0x0CE6), cmpw7(0, 12)); a.br('beq7', 'B_ds')
    a(lis(12, 0x054C), ori(12, 12, 0x0DF2), cmpw7(0, 12)); a.br('beq7', 'B_ds')
    a(lis(12, 0x054C), ori(12, 12, 0x05C4), cmpw7(0, 12)); a.br('beq7', 'B_ds')
    a(lis(12, 0x054C), ori(12, 12, 0x09CC), cmpw7(0, 12)); a.br('beq7', 'B_ds')
    a.label('B_cont')
    a(cmpwi7(31, 0xF)); a.br('b', 0xBB820)
    a.label('B_ds')
    a(li(0, 0x2508), stw(0, 0x3C8, 1)); a.br('b', 0xBBA58)   # the Move's path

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
    # only the leading records in use (the plugin writes empty ones for
    # pads paired in the emulator, src/kernel/nex.c): VID 054C at +8
    a(lwz(9, 0xD0, 30), D(7, 9, 9, REC), addi(10, 30, 0xD4),
      (31 << 26) | (9 << 21) | (10 << 16) | (9 << 11) | (266 << 1), li(10, 0))  # r9 = first new
    a.label('E_cnt')
    a(cmpw7(10, 3)); a.br('beq7', 'E_add')
    a(lhz(0, 8, 9), cmpwi7(0, 0x054C)); a.br('bne7', 'E_add')
    a(addi(10, 10, 1), addi(9, 9, REC)); a.br('b', 'E_cnt')
    a.label('E_add')
    a(lwz(9, 0xD0, 30), (31 << 26) | (9 << 21) | (9 << 16) | (10 << 11) | (266 << 1), stw(9, 0xD0, 30))
    a.label('E_cls')
    a(mr(3, 28)); a.br('bl', UFS_CLOSE); a(NOP)
    a.label('E_out')
    a.br('b', BOOTPARAM_SET + 4)
    code = a.link()

    opd_va = NEX_OPDS                               # OPDs of nex's entries, 7 x 16
    assert CAVE + len(code) <= CAVE_END <= NEX_TPL4 and opd_va + 4 * 16 <= NEX_TPL
    elf[TEXT_OFF + CAVE:TEXT_OFF + CAVE + len(code)] = code
    opd_d = opd_va + 16
    vi = DATA_SEG[1] + VT_IOCTL_SLOT - DATA_SEG[0]
    assert struct.unpack('>Q', elf[vi:vi + 8])[0] == IOCTL_OPD
    path = b'/tmp/ds5pads.bin\0'
    elf[TEXT_OFF + PADS_PATH:TEXT_OFF + PADS_PATH + len(path)] = path
    assert r32(BOOTPARAM_SET) == sth(27, 0x2254, 30)
    w32(BOOTPARAM_SET, branch_word(BOOTPARAM_SET, a.labels['E']))
    w32(0xBACF4, branch_word(0xBACF4, a.labels['A']))
    w32(0xBB81C, branch_word(0xBB81C, a.labels['B']))
    w32(0xBBBAC, branch_word(0xBBBAC, a.labels['B_cont']))

    # -- N: nex ---------------------------------------------------------------
    nex = open(NEX, 'rb').read()
    # 6 pairing thunks, boot, report, ioctl, rx, key, handover, read38, read40
    ent = struct.unpack('>14Q', nex[:112])
    assert NEX_BASE + len(nex) <= NEX_END and len(tpl) == 0x26E
    assert NEX_TPL + len(tpl) <= PADS_PATH and PADS_PATH + 32 <= CAVE
    assert NEX_TPL4 + len(tpl4) <= LOW_END
    assert all(NEX_BASE <= e < NEX_BASE + len(nex) for e in ent)
    elf[TEXT_OFF + NEX_BASE:TEXT_OFF + NEX_BASE + len(nex)] = nex
    elf[TEXT_OFF + NEX_TPL:TEXT_OFF + NEX_TPL + len(tpl)] = tpl
    elf[TEXT_OFF + NEX_TPL4:TEXT_OFF + NEX_TPL4 + len(tpl4)] = tpl4
    for site, word, k, link in PM_SITES:
        assert r32(site) == word, 'unexpected code at %x: %08x' % (site, r32(site))
        w32(site, branch_word(site, ent[k], link))
    boot = ent[6]
    assert r32(REG_SITE) == lwz(7, 0x3C8, 1) and r32(boot + 16) == lwz(7, 0x3C8, 1) and r32(boot + 20) == 0
    w32(boot + 20, branch_word(boot + 20, REG_SITE + 4))
    w32(REG_SITE, branch_word(REG_SITE, boot))
    # report and ioctl entries: own OPDs in the vtable
    elf[TEXT_OFF + opd_va:TEXT_OFF + opd_va + 16] = struct.pack('>QQ', ent[7], TOC)
    elf[TEXT_OFF + opd_d:TEXT_OFF + opd_d + 16] = struct.pack('>QQ', ent[8], TOC)
    elf[vt:vt + 8] = struct.pack('>Q', opd_va)
    elf[vi:vi + 8] = struct.pack('>Q', opd_d)
    # pad data: own OPDs
    def opd(k, e):
        elf[TEXT_OFF + opd_va + 16 * k:TEXT_OFF + opd_va + 16 * k + 16] = struct.pack('>QQ', e, TOC)
        return opd_va + 16 * k
    for k, (slot, orig) in enumerate(VT_READ_SLOTS):
        o = DATA_SEG[1] + slot - DATA_SEG[0]
        assert struct.unpack('>Q', elf[o:o + 8])[0] == orig
        elf[o:o + 8] = struct.pack('>Q', opd(2 + k, ent[12 + k]))
    # pad type table: DualSense, Edge and DS4 as DS3
    o = 0x310000 + PADTYPE_TOC - 0x300000          # TOC: segment 1
    assert struct.unpack('>Q', elf[o:o + 8])[0] == PADTYPE_ORIG
    src_t = 0x310000 + PADTYPE_ORIG - 0x300000
    ents, k = [], src_t + 0x16
    while elf[k:k + 4] != b'\xff\xff\xff\xff':
        ents.append(bytes(elf[k:k + 12]))
        k += 12
    assert len(ents) == 12 and ents[0][:4] == bytes.fromhex('054c0268')
    added = [bytes.fromhex(p) for p in ('054c0ce6', '054c0df2', '054c05c4', '054c09cc')]
    assert not any(e[:4] in added for e in ents)
    ds3 = ents[0][4:]
    ents[1:1] = [p + ds3 for p in added]
    table = bytes(elf[src_t:src_t + 0x16]) + b''.join(ents) + bytes(elf[k:k + 12])
    assert k + 12 - src_t <= PT_LED and len(table) <= PT_LED_NEW
    table += bytes(PT_LED_NEW - len(table)) + bytes(elf[src_t + PT_LED:src_t + PT_ORDER])
    assert len(table) == PT_ORDER_NEW
    table += bytes(elf[src_t + PT_ORDER:src_t + PT_ORDER + 0x18])   # 3 x 7 + padding
    for va in PT_LED_READS:
        w = r32(va)
        assert w >> 26 == 32 and (w >> 16) & 31 == 9 and w & 0xFFFF == PT_LED, 'pad LED read at %x' % va
        w32(va, (w & 0xFFFF0000) | PT_LED_NEW)
    assert r32(PT_ORDER_READ) == 0x393A0000 | PT_ORDER
    w32(PT_ORDER_READ, 0x393A0000 | PT_ORDER_NEW)
    assert PADTYPE + len(table) <= NEX_OPDS
    assert elf[TEXT_OFF + PADTYPE:TEXT_OFF + PADTYPE + len(table)] == bytes(len(table))
    elf[TEXT_OFF + PADTYPE:TEXT_OFF + PADTYPE + len(table)] = table
    elf[o:o + 8] = struct.pack('>Q', PADTYPE)
    # cable handover / charge only in place of the registration (ds5p)
    assert r32(HAND_SITE) == branch_word(HAND_SITE, REG_CALL) | 1
    w32(HAND_SITE, branch_word(HAND_SITE, ent[11]) | 1)
    # BT HID read: FUN_A97C4 replaced by nex_rx (reads up to 0x80 bytes)
    assert r32(RX_SITE) == MFCR_R12
    w32(RX_SITE, branch_word(RX_SITE, ent[9]))
    # pairing: a random link key for a DualSense in place of the memset to 0
    assert r32(KEY_SITE) == branch_word(KEY_SITE, MEMSET) | 1
    w32(KEY_SITE, branch_word(KEY_SITE, ent[10]) | 1)

    open(dst, 'wb').write(elf)
    print('code %#x..%#x, opd %#x, tpl %#x, ds4 tpl %#x, nex %#x..%#x (%d bytes free)' %
          (CAVE, CAVE + len(code), opd_va, NEX_TPL, NEX_TPL4, NEX_BASE, NEX_BASE + len(nex),
           NEX_END - NEX_BASE - len(nex)))

if __name__ == '__main__':
    main(sys.argv[1], sys.argv[2])
