"""netemu_chain: the shared protocol of the PS2 emulator patches of
PS3-Dualsense, PS3-PS2NetEMU-MCSlots and PS3-Headset-Output, so they can be
installed, updated and removed in any order.

This file is the same in all three repositories (CHAIN_VERSION below). Change
it only together in all three, and keep it able to read every older link.

The emulator: ps2_netemu as Cobra changes it, decrypted (checked by its
program headers). Sony's code in it is the same from 4.84 to 4.93 CEX. The
patches change the file before it is signed; nothing is patched at run time.
Rebug 4.84 REX ships it with a longer text segment, whose zero tail the
patches use. Other Cobra firmwares keep Sony's size: Elf() gives them the
same tail first (extend_text), after which both are handled alike.

A link is one patch that hooks the PS menu. Its code (a "blob") sits at a
64 KiB boundary in the zero tail of the text segment (ZERO_TAIL..TAIL_END,
nothing refers to it) and owns that 64 KiB (or up to TAIL_END). It starts
with this header (layout 1):

  +0x00  u32 four ASCII letters ending in "NE" (MCNE, HSNE, ...), u32 1
  +0x08  text thunk: the bl at TEXT_SITE (item text) goes to it
  +0x10  address of a "b" word: where the thunk goes for ids that are not its own
  +0x18  driver thunk for DRV_SITE (bl FUN_85684, USB driver registration), or 0
  +0x20  3 OPDs of its own: menu page enter, confirm, back
  +0x38  3 OPDs it calls for everything that is not its own (the previous
         contents of the vtable slots): filled when it is linked

The links form a list: the menu vtable slots and TEXT_SITE point to the top
link, each link's +0x38 OPDs and its "b" word to the next one, the last one
to the emulator's own functions. A new link goes on top. A link is removed
from any position by pointing the link above it (or the slots) at the link
below it. Every link adds its menu entry at a place fixed by its item id, not
by its place in the list, so the order of installation does not change the
menu.

PS3-Dualsense's own patch hooks none of this. Its installer builds from the
original emulator and then takes the links over from the emulator on the
PS3 (transplant), so updating it keeps the other patches.
"""
import struct

CHAIN_VERSION = 1

TEXT_OFF = 0x10000                    # file offset of VA 0 (segment 0)
DATA_SEG = (0x821000, 0x761000)       # VA, file offset
TOC = 0x751280
PHDRS = bytes.fromhex(                # program headers of the 4.84 CEX ps2_netemu
    '0000000100000007000000000001000000000000000000000000000000000000'
    '00000000002ff94000000000002ff94000000000000100000000000100000006'
    '000000000031000000000000003000000000000000300000000000000044e930'
    '000000000044e930000000000001000000000001000000060000000000761000'
    '0000000000821000000000000082100000000000002ffa000000000002954478'
    '0000000000010000')
# the same emulator with Sony's text size (every other Cobra firmware)
TEXT_END, TEXT_GROW = 0x28F940, 0x70000
PHDRS_SHORT = bytearray(PHDRS)
for _o, _v in ((0x20, TEXT_END), (0x28, TEXT_END), (0x40, 0x2A0000), (0x78, 0x6F1000)):
    PHDRS_SHORT[_o:_o + 8] = struct.pack('>Q', _v)
PHDRS_SHORT = bytes(PHDRS_SHORT)
ZERO_TAIL, TAIL_END = 0x2900AC, 0x2FF940  # zero tail of the text segment
LINK_ALIGN = 0x10000
MENU_VT = ((0x949A78 + 0x10, 0x747188),   # main menu page: enter (FUN_277A04)
           (0x949A78 + 0x30, 0x747338),   #   confirm (FUN_278C1C)
           (0x949A78 + 0x38, 0x747050))   #   back (FUN_277518)
TEXT_SITE, TEXT_FN = 0x270CE4, 0x27E538   # FUN_270C24 (menu draw): bl FUN_27E538, item text
DRV_SITE, DRV_FN = 0x5ED58, 0x85684       # FUN_5ED48 (HidUsb): bl FUN_85684


class ChainError(Exception):
    pass


def check(cond, msg):
    if not cond:
        raise ChainError(msg)


def branch_word(at, to, link=False):
    d = to - at
    assert -0x2000000 <= d < 0x2000000 and not d & 3
    return 0x48000000 | (d & 0x3FFFFFC) | (1 if link else 0)


def branch_target(at, w, link):
    """target of the I-form branch word w at 'at' (bl if link), or None"""
    if w >> 26 != 18 or w & 2 or (w & 1) != (1 if link else 0):
        return None
    d = w & 0x3FFFFFC
    return at + (d - 0x4000000 if d & 0x2000000 else d)


def extend_text(b, phoff):
    """PHDRS_SHORT -> PHDRS: the text segment grows by TEXT_GROW zero bytes
    into the unused addresses before the data (0x28F940..0x300000), what
    follows it in the file moves back. The section table follows too."""
    end = TEXT_OFF + TEXT_END                     # file offsets
    data = struct.unpack('>Q', PHDRS_SHORT[0x40:0x48])[0]
    shoff = struct.unpack('>Q', b[0x28:0x30])[0]
    size, count = struct.unpack('>HH', b[0x3A:0x3E])
    check(b[end:data] == bytes(data - end) and size == 64 and
          data <= shoff and shoff + 64 * count <= len(b), 'broken ps2_netemu.elf')
    for o in range(shoff, shoff + 64 * count, 64):
        va, off, n = struct.unpack('>QQQ', b[o + 0x10:o + 0x28])
        if off >= data:
            b[o + 0x18:o + 0x20] = struct.pack('>Q', off + TEXT_GROW)
        elif off + n == end:
            b[o + 0x20:o + 0x28] = struct.pack('>Q', n + TEXT_GROW)
    b[0x28:0x30] = struct.pack('>Q', shoff + TEXT_GROW)
    b[phoff:phoff + len(PHDRS)] = PHDRS
    b[data:data] = bytes(TEXT_GROW)


class Elf:
    def __init__(self, data):
        self.b = bytearray(data)
        check(self.b[:4] == b'\x7fELF' and len(self.b) > TEXT_OFF + TAIL_END,
              'not a decrypted ps2_netemu.elf')
        phoff = struct.unpack('>Q', self.b[0x20:0x28])[0]
        if self.b[phoff:phoff + len(PHDRS)] == PHDRS_SHORT:
            extend_text(self.b, phoff)
        check(self.b[phoff:phoff + len(PHDRS)] == PHDRS,
              'not the ps2_netemu of a Cobra firmware 4.84 to 4.93 CEX (other layout)')

    def r32(self, va):
        return struct.unpack('>I', self.b[TEXT_OFF + va:TEXT_OFF + va + 4])[0]

    def w32(self, va, v):
        self.b[TEXT_OFF + va:TEXT_OFF + va + 4] = struct.pack('>I', v)

    def r64(self, va):
        return struct.unpack('>Q', self.b[TEXT_OFF + va:TEXT_OFF + va + 8])[0]

    def w64(self, va, v):
        self.b[TEXT_OFF + va:TEXT_OFF + va + 8] = struct.pack('>Q', v)

    def slot(self, va):
        o = DATA_SEG[1] + va - DATA_SEG[0]
        return struct.unpack('>Q', self.b[o:o + 8])[0]

    def set_slot(self, va, v):
        o = DATA_SEG[1] + va - DATA_SEG[0]
        self.b[o:o + 8] = struct.pack('>Q', v)

    def text(self, a, b):
        return bytes(self.b[TEXT_OFF + a:TEXT_OFF + b])

    def set_text(self, a, data):
        self.b[TEXT_OFF + a:TEXT_OFF + a + len(data)] = data


def region(base):
    return base, min(base + LINK_ALIGN, TAIL_END)


def is_magic(m):
    return (m >> 32) & 0xFFFF == 0x4E45 and m & 0xFFFFFFFF == 1 and \
        all(0x41 <= (m >> s) & 0xFF <= 0x5A for s in (56, 48))


NAMES = {'MCNE': 'PS3-PS2NetEMU-MCSlots (Assign Slots)', 'HSNE': 'PS3-Headset-Output'}


def name(elf, base):
    m = struct.pack('>I', elf.r64(base) >> 32).decode('ascii')
    return NAMES.get(m, m)


class Link:
    def __init__(self, elf, base):
        self.base = base
        h = [elf.r64(base + 8 * i) for i in range(10)]
        self.magic, self.thunk, self.text_next, self.drv = h[0], h[1], h[2], h[3]
        self.opds, self.next = h[4:7], h[7:10]
        lo, hi = region(base)
        check(is_magic(self.magic), 'no patch header at %#x' % base)
        check(all(lo <= a < hi for a in (self.thunk, self.text_next, *self.opds)) and
              (not self.drv or lo <= self.drv < hi), 'patch at %#x: entries out of its space' % base)
        for o in self.opds:
            check(elf.r64(o + 8) == TOC, 'patch at %#x: broken OPD' % base)


def link_of(opd):
    """the base of the link an OPD of a link would belong to, or None"""
    if not ZERO_TAIL <= opd < TAIL_END:
        return None
    return opd & ~(LINK_ALIGN - 1)


def links(elf):
    """the links from the top down; ChainError if the hooks are not the
    emulator's or a consistent chain of links"""
    cur = [elf.slot(s) for s, _ in MENU_VT]
    text = branch_target(TEXT_SITE, elf.r32(TEXT_SITE), True)
    check(text is not None, 'the menu text call at %#x is not a bl' % TEXT_SITE)
    out = []
    while cur != [o for _, o in MENU_VT]:
        base = link_of(cur[0])
        try:
            check(base is not None and base not in [l.base for l in out] and len(out) < 8,
                  'OPD %#x' % cur[0])
            l = Link(elf, base)
        except ChainError as e:
            raise ChainError('the PS menu is hooked by a patch this does not know (%s): an old '
                             'PS3-Dualsense (v3.1.8, with "Assign Slots" inside)? Install '
                             'PS3-Dualsense v3.1.9 or newer first' % e)
        check(l.opds == cur, 'patch %s at %#x: the menu hooks do not point to it' % (name(elf, base), base))
        check(text == l.thunk, 'patch %s at %#x: the text hook does not point to it' % (name(elf, base), base))
        text = branch_target(l.text_next, elf.r32(l.text_next), False)
        check(text is not None, 'patch %s at %#x: broken text hook' % (name(elf, base), base))
        out.append(l)
        cur = l.next
    check(text == TEXT_FN, 'the menu text call does not end at the emulator\'s function')
    drv = [l for l in out if l.drv]
    check(len(drv) <= 1, 'two patches hook the USB driver registration')
    want = drv[0].drv if drv else DRV_FN
    check(elf.r32(DRV_SITE) == branch_word(DRV_SITE, want, True),
          'the USB driver registration at %#x is hooked by an unknown patch (an old '
          'PS3-Dualsense build with its own headset driver?)' % DRV_SITE)
    return out


def find(elf, magic):
    return next((l for l in links(elf) if l.magic == magic), None)


def unlink(elf, link):
    """take one link out, from any position, and clear its space"""
    chain = links(elf)
    i = [l.base for l in chain].index(link.base)
    nxt_text = branch_target(link.text_next, elf.r32(link.text_next), False)
    if i == 0:
        for k, (slot, _) in enumerate(MENU_VT):
            elf.set_slot(slot, link.next[k])
        elf.w32(TEXT_SITE, branch_word(TEXT_SITE, nxt_text, True))
    else:
        up = chain[i - 1]
        for k in range(3):
            elf.w64(up.base + 0x38 + 8 * k, link.next[k])
        elf.w32(up.text_next, branch_word(up.text_next, nxt_text))
    if link.drv:
        elf.w32(DRV_SITE, branch_word(DRV_SITE, DRV_FN, True))
    lo, hi = region(link.base)
    elf.set_text(lo, bytes(hi - lo))
    links(elf)


def install(elf, blob, base):
    """put blob (linked at base) on top; an older copy of the same patch is
    taken out first, wherever it is. Returns the names of the other links."""
    magic = struct.unpack('>Q', blob[:8])[0]
    check(is_magic(magic), 'not a PS2 emulator patch blob')
    check(base % LINK_ALIGN == 0 and ZERO_TAIL <= base and base + len(blob) <= region(base)[1],
          'blob does not fit at %#x' % base)
    old = find(elf, magic)
    if old:
        unlink(elf, old)
    chain = links(elf)
    lo, hi = region(base)
    check(elf.text(lo, hi) == bytes(hi - lo), 'the space %#x..%#x is in use' % (lo, hi))
    elf.set_text(base, blob)
    try:
        new = Link(elf, base)
    except ChainError as e:
        raise ChainError('the blob is broken: %s' % e)
    check(elf.r32(new.text_next) == 0 and new.next == [0, 0, 0], 'the blob\'s chain slots are not empty')
    check(not new.drv or elf.r32(DRV_SITE) == branch_word(DRV_SITE, DRV_FN, True),
          'the USB driver registration is already hooked')
    prev_text = branch_target(TEXT_SITE, elf.r32(TEXT_SITE), True)
    for k, (slot, _) in enumerate(MENU_VT):
        elf.w64(base + 0x38 + 8 * k, elf.slot(slot))
        elf.set_slot(slot, new.opds[k])
    elf.w32(new.text_next, branch_word(new.text_next, prev_text))
    elf.w32(TEXT_SITE, branch_word(TEXT_SITE, new.thunk, True))
    if new.drv:
        elf.w32(DRV_SITE, branch_word(DRV_SITE, new.drv, True))
    links(elf)
    return [name(elf, l.base) for l in chain]


def remove(elf, magic, what):
    l = find(elf, magic)
    check(l is not None, '%s is not installed' % what)
    unlink(elf, l)


def transplant(new, live):
    """PS3-Dualsense's installer: new (built from the original) takes over the
    links of live (the emulator on the PS3) at the same addresses. Returns
    their names."""
    chain = links(live)
    check(links(new) == [], 'the new emulator has links already')
    check(all(new.slot(s) == o for s, o in MENU_VT) and
          new.r32(TEXT_SITE) == branch_word(TEXT_SITE, TEXT_FN, True) and
          new.r32(DRV_SITE) == branch_word(DRV_SITE, DRV_FN, True), 'the new emulator\'s hooks are not the original ones')
    for l in chain:
        lo, hi = region(l.base)
        check(new.text(lo, hi) == bytes(hi - lo), 'the space %#x..%#x is in use in the new emulator' % (lo, hi))
        new.set_text(lo, live.text(lo, hi))
    for s, _ in MENU_VT:
        new.set_slot(s, live.slot(s))
    new.w32(TEXT_SITE, live.r32(TEXT_SITE))
    new.w32(DRV_SITE, live.r32(DRV_SITE))
    check([l.base for l in links(new)] == [l.base for l in chain], 'transplant failed')
    return [name(live, l.base) for l in chain]
