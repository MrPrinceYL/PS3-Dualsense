# PITFALLS: read this before touching anything

This project is fragile. It patches a live kernel (LV2), the BT stack, VSH
state and a separately signed PS2 emulator. They all share state (link keys,
BT records, port bindings, files on the HDD). A change that looks local almost
never is. Every entry below is something that broke at least once. Read the
whole file before any change, and add an entry whenever something new breaks.

## 0. Rules of engagement (from the user, non-negotiable)

- **No guessing, no trial and error.** Analyse first (code, Ghidra, live peeks,
  traces), prove the cause, *then* change. "Probably" is not a cause. If a
  question can't be answered from code, build a **pure observation** build
  (logs only, behaviour identical to the release), get one measurement, then decide.
- **Think about the whole project before you fix anything.** Before writing a
  fix, list every consumer of the state you touch (section 2) and how the fix
  changes each one. Write that list down in the reply to the user.
- **1:1 parity:** XMB and PS2 emulator must behave the same, and the
  DualSense must behave like a DS3 (one pad, port 1, PS button, pairing
  by cable, wake, charge-only, rumble, motion, battery, LEDs).
- **The user tests; you never push or release untested.** Ship test or debug
  code (combos, stats, traces) only for a test, and remove it before the commit.
  The user explicitly checks this.
- **A failed fix is reverted completely** (console *and* working tree) before
  the next attempt. Never stack a second guess on a broken first one.
- Reply in German, short. Say plainly what is proven, what is not, and what
  was not tested.
- Never run the Sony SDK yourself. The user runs the build (CLAUDE.md).

## 1. Regression checklist: run through it for EVERY change

A change is only done when the user has confirmed every relevant line:

1. XMB, BT: pad connects with the PS button, port 1, all buttons, sticks,
   L2/R2 pressure (on-screen keyboard: L2/R2 change case and umlauts),
   motion, rumble, player LED, lightbar.
2. XMB, cable: plug in → handover keeps port 1, input runs over USB, BT link dropped.
3. Cable without a BT twin: charge-only, lightbar pulses orange, the PS button registers the pad.
4. **USB pairing**: plug a pad in, press PS, unplug → it connects over BT.
   (`ds5p n_pair` must go up; a new key is in `ds5_keys.bin` **and** `/dev_hdd0/tmp/ds5pads.bin`.)
5. Reboot, then turn the pad on → connects (records restored by ds5p).
6. **Standby → wake with the PS button**, twice in a row (section 3.1, fixed in v3.1.7).
7. PS button menu: battery, "turn off controller", controller settings.
8. **PS2 game over BT without the cable first** (cross pairing XMB → emulator).
9. PS2 game, cable pairing inside the emulator → back in the XMB the pad
   still works over BT (emulator → XMB).
10. PS2 game: handover, charge-only, rumble, LEDs, battery (parity with XMB).
11. Boot with no pad at all: the console boots, FTP comes up (ds45pad is last in boot_plugins.txt).

Items 4, 6, 8 and 9 are the ones that broke in December 2026. Never skip them.

## 2. Shared state map: who reads and writes what

| State | Writers | Readers |
|---|---|---|
| Kernel BT link key table: `*(TOC 0x34D3E8)` = `0x40D910`, 32 × 32 bytes `{u64 addr; u32 flags; u8 key[16]; pad}`. Flags: `0x8000` key set, `0x4000` wake (standby filter, FUN_11215C), `0x1000` connected, `0x400`, `0x200`, low 7 bits = class (8 = gamepad) | VSH key restore after boot; kernel SSP pairing when a pad connects without a key (**silent new key!**); `ds5p_register` (USB pairing, emulator keys) via `FUN_F0708` → `FUN_1107F8` → `FUN_1104D8`; `put_record` sets `0x4008` | link key request handler (`FUN_10AA98`, ~`0x10B7BC`): key with `0x8000` → reply, else negative reply → the pad pairs again; connection accept `FUN_10A970` |
| Kernel BT record store `*(TOC 0x34CA20)` (name, SDP HID record) | `ds5p put_record`, VSH | HID connect `FUN_F1A6C`: no SDP record → "BT: no SDP Info", **no HID gamepad is created** (pad linked, no input) |
| `ds45pad/ds5_paired.bin` (BT addresses of pads paired by cable) | plugin `paired_save` from `ds5p paired[]` | plugin → `ds5p known[]` at boot |
| `ds45pad/ds4_paired.bin` (DS4s paired by cable, address \| PID << 48) | plugin `paired_save` from `ds4p paired[]` | plugin → `ds4p known[]` at boot |
| `ds45pad/ds4_keys.bin` (24 B/pad: u64 addr \| PID << 48 + key) | plugin `netemu_save` on `ds4p n_pair` change (`key_mac`/`key`); `key_sync` (DS4 address from `ds4_paired.bin` or the file, connected, after ds5p's import); `netemu_import` (DS4 records of ds5pads.bin) | plugin `netemu_save` (PS2 emulator); plugin → `ds4p itag/ikey` at boot (registered once BT is up, as ds5p's ikey); never ds5p |
| `ds45pad/ds5_keys.bin` (24 B/pad: u64 addr + key) | plugin `netemu_save` on `ds5p n_pair` change; `key_sync` (key of a *connected* pad in the kernel table, after ds5p's import); `netemu_import` (from ds5pads.bin) | plugin → `ds5p keyed/ikey`: all keys (v3.1.7; v3.1.6 passed only keys new from the emulator) |
| `/dev_hdd0/tmp/ds5pads.bin` (8 × 0x218 emulator records: addr in LV2 key order, VID/PID r[8..9], key r+0x10, SDP) | plugin `netemu_save`; the emulator (`nex`) when the pad is paired by cable in a PS2 game | the PS2 emulator at game start; plugin `netemu_import` at boot |
| VSH registry `/dev_flash2/etc/xRegistry.sys` `/setting/bt/controllerN/linkkey` (136 B, format unknown, **not** plain addr+key) | VSH | VSH key restore |
| HID gamepad device (`**0x34BB60` +0x60/+0x68, vtable `0x356EA8`) | kernel attach, `ds5p` handover/charge-only/wake; with ds4p: ds4p first (DS4), ds5p for the rest | VSH pad, games, `ds5k`, `ds4k` |
| Handover call `0xDC04C` (`bl FUN_D4E9C` in FUN_DBF34) and LDD vtable `0x356E10`+0x60 (attach) | ds5p, then ds4p over ds5p's (`opd_hand_next`, `prev_attach`) | the kernel; ds5p's `wake` comes back through it (`ds5p wake_dev`, read by ds4p too) |
| ds5k ctx = `*(0x356EA8+0x68) - 0x28` (without ds4k); with ds4k: ds4k ctx = `*(0x356EA8+0x68) - 0x38`, ds5k ctx = `*(ds4k ctx + 0x10)`; ds5p ctx = base + `DS5P_CTX_OFF` | payloads; the plugin writes `known/keyed/ikey` into the image before loading | plugin (`s_pctx` peeks), `tools/ds5trace.py` (follows ds4k) |
| HID gamepad vtable slots `0x356EA8` +0x68/+0x50/+0x38/+0x40 | ds5k (over the kernel's), then ds4k (over ds5k's) | the kernel; ds5p at load finds ds5k **through +0x68**, so ds4k must load after ds5p |

**`ds5p keyed[]` has two meanings, one after the other** (this is what broke
attempt 3): until the end of `ds5p_import` it is the plugin's key list (input).
After that it means "paired by cable this boot", and `ds5p_need_key`
(repair_thunk) skips the cable re-pairing for those pads. `ds5p_import` clears
it at the end. Never leave boot keys in it: the cable would stop pairing, and
a stale key could never heal. The emulator does the same (`nex_need_key`:
keyed = paired in this session).

**Invariant that must always hold:** the link key in the pad == the key in the
kernel table at connect time == the key in `ds5_keys.bin` == the key in
`ds5pads.bin`. Any path that creates a key outside `ds5p_register` (the kernel's
own BT pairing) breaks the PS2 emulator silently, while the XMB still works.
That's why XMB-only testing hides the bug.

## 3. Bugs with a long history

### 3.1 Wake from standby with the PS button (broken until v3.1.6, fixed in v3.1.7)

Symptom: the console wakes, the pad shows connected, no button works. Turning
the pad off and on again fixes the XMB. **Side effect found 2026-12-22:** every
such wake gives the pad a new link key that the plugin never sees, so BT in
the PS2 emulator then only works after a cable pairing.

Proven (ds5p observation build, 50 ms key table trace, v3.1.6 behaviour):
- ds5p loads with BT ready already set. About 1.0 s later the pad's entry appears in
  the key table in a single 50 ms step with `0x9600` (key + connected) and a
  key checksum that is **not** the file key (`ds5_keys.bin`, just cable-paired).
- So the pad connects before VSH restores its key and before ds5p puts its
  record back (v3.1.6 waits for ready + 2 s). The kernel finds no key → BT
  SSP pairing (new key, outside ds5p) and no SDP record → no HID device
  (`n_report = 0`, no device in the manager arrays).
- The kernel accepts a gamepad connection even without a table entry:
  `FUN_10A4EC(COD 0x002508)` = class 8 ≠ 0.

Attempts that failed (do not repeat them blindly):
1. Put records (name, record, `0x4008` devinfo) at first BT ready, without a key:
   wake worked, but the pad was still paired again over BT → PS2 broken.
2. Put records only once VSH's key is in the table (`0x8000`), 50 ms poll: failed.
   The pad connects in the *same* instant the key appears (it was the kernel's
   own new pairing key), so there is never a window.
3. Register every key from `ds5_keys.bin` at first BT ready (ds5p_register = key + record +
   wake) plus a plugin key_sync (kernel table → files): **cable pairing stopped
   working completely.** Not analysed before the revert. Likely suspects:
   - The file key was stale: the pad held the key of an earlier BT re-pair (wake), the
     file held an older key, and the early register put the stale one in.
   - The pairing manager treats a pad that already has a key as paired. After the
     test, `n_pair` was exactly 2 (the two boot registrations), so no USB pairing
     happened at all.
   Find out why before any new design.

Why attempt 3 broke the cable pairing (proven in the code afterwards): it put
every boot key into `keyed[]` and never cleared it, so `ds5p_need_key` said
"key known" for every pad, the cable never paired again, and the stale file
key stayed in the kernel.

Fix in v3.1.7 (tested on the whole checklist, 2026-12-23):
- `ds5p_import`: at the first round with BT ready (50 ms poll), each pad's record goes
  in, and so does its key from `ds5_keys.bin` (via `ds5p_register`). Again after
  `IMPORT_SETTLE` (40 × 50 ms = 2 s), over what VSH restored. A pad whose table entry has
  `0x1000` (connected) keeps its key: that key is the one the pad has.
- Then `keyed[]` is cleared (see the note in section 2).
- Plugin `key_sync` (every 64 polls, only once `import_left == 0`): for our pads with flags
  `0x8000 | 0x1000`, a key different from the file goes into `ds5_keys.bin` and
  `ds5pads.bin`. Only connected entries, so a stale key VSH restored never gets into the
  files.
- The key bytes are identical in the table (entry +12..+27), in `ds5_keys.bin` and in
  `ds5pads.bin` (r+0x10). Checked with the same checksum on all three.
- ds5p code 0x1B18 (the debug traces in ds5p were removed to make room).

### 3.2 Things that are fine but look broken

- Holding the power button for 10 s (hard off) can lose the pairing. Pair again; nothing is broken.

- Battery (ioctl 4): the status byte only comes with the long reports (USB `0x01`,
  BT `0x31`). A slot is reset to 0 on connect, so an answer before the first long
  report reads as "battery almost empty". ds5k and nex answer `-1` (no answer, as the
  kernel without ds5k) until `usb | ext` is set. Keep both in step.

## 4. Kernel payloads (ds5k, ds5p, nex)

- Size limits: ds5k code < `DS5K_CTX_OFF` (0x19F0 since v3.2.0: 7 slots
  instead of 4, trace 8 entries instead of 32, `tools/ds5trace.py` follows;
  code 0x19A8, so ds5k is full: noinline helpers there made it larger).
  Slots: 7 in ds5k, ds4k (DS5K_SLOTS) and nex (NSLOT, NBD): with 4, a
  fifth pad of one family took the least recently seen slot on
  every report (two pads evicting each other). ds5p code ≤ `DS5P_TPL_OFF`
  (0x1B80; v3.1.7: ds5k 0x1990, ds5p 0x1B18, ds5p has no trace calls left). nex in
  `0x2D0000..0x2E0000` of the emulator text (v3.2.0; before: `0x4D20..0x7E00`,
  248 bytes were left); tables, templates and patches A/B/E in `0x4820..0x7E00`. `make` fails on overflow (good). GCC
  duplicates call sites (e.g. timer calls in two branches): restructure to one
  call. **`-Os` crashes this GCC.** Removing `trace()` calls frees ~0x20 bytes each.
- Changing `DS5K_CTX_OFF`, `DS5P_CTX_OFF` or the ctx structs needs a plugin
  rebuild (native.c uses offsetof), so the user has to run the SDK build. Prefer
  changes that keep the layout.
- Payloads load once per boot. Deploying needs a reboot. Always back up the
  console copy and read it back + compare after the upload.
- Kernel code must not take locks in report/IRQ paths that the caller may
  already hold. A search function (`FUN_DBDA0`) that takes two mutexes, called
  from inside BT report processing, deadlocked the emulator.
- Never write into read-only text at runtime (a store into the emulator's program
  area at game start crashed it).
- Free-looking space is not free: the area behind the emulator's pointer table
  (`0x8200`) is used by Cobra at runtime (seen as a Cobra function pointer).
  Patching the program header to extend the image broke BT. Use only
  verified caves.
- Both pad reads matter: `+0x38` game read **and** `+0x40` system read
  (VSH, on-screen keyboard). Hooking only one = half-broken input (L2/R2 bug, v3.1.6).
- Reports must keep flowing through `FUN_DA7BC` even in charge-only, or the
  kernel queues no new read.
- BT output: SetReport output reports return ENOSYS over BT; send on the interrupt channel
  (`FUN_1113EC`, `A2 31`, CRC32). The BT RX buffer is 0x41 bytes; patch only the three
  interrupt-channel `li ...,0x41` sites. Patching 10 sites (control channel too) overflowed:
  `FUN_A97C4` ignores the buffer size. The old `wip/netemu-ne5` branch is dead because of this.
- A buffer requested late (at BT setup) while BT RX already runs → overflow of the old buffer.
- **ds4k (DualShock 4, experimental, never run on a DS4):** third payload,
  loaded by the plugin after ds5p (ds5p finds ds5k's ctx through the vtable;
  ds4k first would make ds5p skip its attach hook). It chains: non-DS4 devices
  go to ds5k's OPDs unchanged, so the DualSense path is untouched (ds5k.bin,
  ds5p.bin, nex.bin byte-identical to v3.1.10). DS4 reports also go through
  ds5k, which passes them to the kernel (`is_ds` false). It uses ds5k's
  tunables, RX buffer flag (`rx_ok`; without it no switch to report 0x11) and
  trace (tags `n`, `p`). Formats from Linux hid-playstation: BT input 0x11 data
  at +3, USB 0x01 at +1, output BT 0x11 (hw_control 0xC4, CRC32 over A2 + 74
  bytes), USB 0x05 (32 bytes). Charge only on the cable (`DEV_UNREG`, set by
  ds4p's handover or ioctl 6): orange pulse, PS button (USB byte 7 bit 0) →
  ds5p's `wake` (generic). Code is close to `DS4K_CTX_OFF` (0x17A8 of 0x1800).
  The kernel's own DS4 v1 USB keepalive (output 0x14, FUN_D889C, +0x2A0) stays.
- **ds4p (DS4 USB pairing, experimental, never run on a DS4; DualSense Edge
  pairing):** loaded last,
  only if ds5p installed its pairing patches. It checks that the six sites
  (MATCH_B, GETID, SETID, DONE, REGISTER, PAIRED) branch into ds5p's code and
  replaces them: match/getid/setid/done answer for the DualSense exactly as
  ds5p's thunks (0x09/0x0A, refused key → not registered), register and repair
  of every non-DS4 pad go to ds5p's thunks (targets read from the old words,
  `reg_next`/`repair_next`). **So the DualSense cable pairing runs through ds4p's
  thunks once ds4p is loaded: test DualSense pairing after any ds4p change.**
  The Edge (0DF2): match/getid/setid/done as the DualSense (0x09/0x0A),
  register goes to ds5p's thunk with r4 = 0CE6 (ds5p's thunk reads r4 only for
  its PID check), so it gets the DualSense record and runs over BT as 0CE6 (one
  key file, ds5_keys.bin; ds5k handles both PIDs). Repair: `ds4p_need_key` with
  ds5p's `keyed`. Handover/attach take it as the DS4 (`mine()`), its BT twin
  is a 0CE6 (`family()`). nex already took 0DF2 (pairing, patch A/B).
  ds4p also takes over ds5p's handover call (`0xDC04C`, only if it branches
  into ds5p's code) and ds5p's LDD attach OPD; non-DS4 pads go on to ds5p's
  (`opd_hand_next`, `prev_attach`). **DualSense handover, charge only and wake
  run through ds4p as well: test them after any ds4p change.** ds4p code is
  0x1B18 of `DS4P_TPL_OFF` 0x1B30 (ctx 0x1DA0): helpers are `noinline` (GCC inlined the
  import into the entry, +0x400). Keys: `key_mac` (| PID << 48) / `key` out
  to the plugin at each USB pairing; `itag`/`ikey` in, registered once BT is
  up through `ds4p_register` (as ds5p's import).
  Thunk registers: only the produced register, cr7, and r11/r12/ctr where they
  pass on (volatile and dead there: ds5p's own thunks call C code at those
  sites). DS4 keys never go into `ds5_keys.bin` (ds5p's import would register
  them with the DualSense record; they live in `ds4_keys.bin`, for ds4p and
  the PS2 emulator); DS4 cable pairings live in `ds4_paired.bin`
  only. The record header (flags 0x33, versions, timeout) is the DualSense's;
  the DS4's SDP record has the same HID attributes. `FUN_F87FC` wraps the
  stored 0x0206 element in `36 00 <low byte of its length>` (that is why the
  DualSense template starts with `36 00 45`).
- Link key over USB: send 23 bytes, not 27 (the last 4 were garbage, the pad
  took them as a checksum and rejected the key, the PS3 stored it anyway).

## 5. PS2 emulator (ps2_netemu, nex)

- Separate LPAR with a copy of the LV2 HID/BT stack, no VSH, no plugin. It
  leaves no crash report: crashes = 3 beeps / freeze. Use `ds5ne.log` (never
  delete it, the emulator cannot create it) and switches, not guesses.
- **Emulator timers are stubs** (`FUN_B8D90..B8DC8` return 0). Anything
  timer-driven in ds5p has to run from the report path in nex.
- The emulator sees only pads from `ps2bootparam.dat` (VSH) plus the records
  the patch appends from `ds5pads.bin`. Wrong or stale key there = no BT in
  PS2 games, while the XMB works. The key handling (section 2) is the most
  common cause of "BT in PS2 only after the cable".
- The battery menu queries ioctl 4 only for pads in its pad type table
  (patched copy with DualSense, Edge, DS4).
- **The pad type struct has a fixed layout** (TOC `-0x5B80`, `0x306E10`):
  header 0x16, entries (12 bytes, `FFFFFFFF` end; the original's 12 fill it
  to 0xB2), u32 DS3 LED pattern per port at +0xB4 (`1 2 4 8 9 A C`), three
  7-byte port orders at +0xD0, read at fixed offsets (`lwz 0xB4(r9)` at
  `0xBC7C8/0xBCDF8/0xBCFB4/0xBD400`, `addi r9,r26,0xD0` at `0xBD0E4`). Every
  added entry runs over them: v3.1.10 (2 entries) read zeros there (port
  order 0, worked by luck with one pad, LEDs wrong), the first v3.2.0 build
  (4 entries) read entry bytes → a DualSense connected in the game landed on
  **player 2**. Since v3.2.0 the copy keeps both blocks unchanged at
  +0xE4/+0x100 and the five reads point there (`netemu_patch.py`, asserts).
  Found by bisecting: v3.1.10's patch → player 1, HEAD's (old or new nex) → 2.
- Install only with `ps2_netemu/make_ps2_netemu.py` (backup, SHA-1 check of
  the original, patch, sign, decrypt-verify, upload). Never commit Sony
  binaries or keys. `--restore` takes out only this patch (the others stay).

- PS menu "Assign Slots" was patch M here (v3.1.8, `.vtext` at `0x290100`,
  `nexvmc.bin`, `ds5vmc.bin` from the plugin). On 2026-12-24 it moved to its own
  project PS3-PS2NetEMU-MCSlots (`E:\PS3-PS2NetEMU-MCSlots`) without functional
  change; nex.bin stayed byte-identical. The USB headset (patch H, never released)
  moved to PS3-Headset-Output (`E:\PS3-Headset-Output`). Both patch the same
  emulator on top of this patch and chain the page-1 vtable slots and the text
  call `0x270CE4`:
  - MC Slots: code `0x2E0000..0x2F0000`, pointer `0x31753F0`, ids `0x40..0x5F`,
    card list `/dev_hdd0/tmp/mcslots.bin` from its own plugin.
  - Headset: code `0x2F0000..0x2FF940`, pointer `0x31753F8`, ids `0x60..0x6B`,
    driver hook `0x5ED58`.
  So this patch must never use the zero tail `0x2900AC..0x2FF940`,
  `0x31753F0..0x31753FF`, `0x5ED58`, the menu vtable `0x949A78` +0x10/+0x30/+0x38
  or `0x270CE4`: `make_ps2_netemu.py` copies exactly those from the emulator
  on the PS3 into its new build (section 5a). Up to v3.1.9 it removed both
  other patches.
- (MC Slots history) A swap in the emulator is **not** copied to the XMB (user decision, 2026-12-23).
  Tried and reverted: nex wrote swaps to a file, the plugin passed them to the XMB
  through basic_plugins' game_plugin entry (`+0x188`, the PS1 emulator's
  `cellSysutilGameDataAssignVmc` path; `FindPlugin("game_plugin")` fails in the idle
  XMB, the plugin is loaded on demand). Sony's worker returned 0 and the media DB
  changed (Vmc.port/Vmc.slot), but the XMB display did not show it. Not worth
  repeating without knowing what the XMB list reads.
- A heavy observation (128 uncached reads per report in `nex_report`) coincided
  with BT not working in PS2 games once (2026-12-23); not proven, but keep
  observation code out of the report path.

## 5a. Shared PS2 emulator chain (netemu_chain.py)

Three projects patch the same PS2 emulator: PS3-Dualsense (controllers),
PS3-PS2NetEMU-MCSlots ("Assign Slots"), PS3-Headset-Output (headset). Since
PS3-Dualsense v3.1.10, MC Slots v1.1.0 and Headset v1.1.0 they can be
installed, updated and removed in any order. This section is the same in
all three projects' PITFALLS.md: change it in all three together.

- Firmwares: Sony's emulator is the same from 4.84 to 4.93 CEX. Rebug 4.84 REX
  ships it with a text segment longer by 0x70000 (the zero tail). Every other
  Cobra firmware keeps Sony's size: `Elf()` extends it the same way
  (`extend_text`), so the links and the released versions see one layout. The
  signature takes key, version and flags from the emulator on the PS3
  (scetool `--template`; keys up to 4.93). Cobra's own code differs: in
  Evilnat 4.93 it ends at `0x4807` and it also changes `0x1EEEF0..0x1EF178`
  and `0x26E300`. An emulator without Cobra is refused (.bss too small).
- `ps2_netemu/netemu_chain.py` is byte-identical in all three repos
  (`CHAIN_VERSION`). Change it only in all three at once and release all
  three. Each project is also updated on its own, so a new version must keep
  working with the others' released versions: never change header layout 1
  (magic, +0x08 text thunk, +0x10 text "b", +0x18 driver thunk, +0x20 own
  OPDs, +0x38 next OPDs), the link spaces, the hooked sites or the id ranges.
  A real change needs a new layout number that older code refuses cleanly
  (it then says "a patch this does not know").
- Owners. Zero tail of the text segment `0x2900AC..0x2FF940` (nothing refers
  to it; PS3-Dualsense uses `0x2D0000..0x2E0000` since v3.2.0):

  | Project | Space | .bss pointer | Menu ids | Other hooks |
  |---|---|---|---|---|
  | PS3-PS2NetEMU-MCSlots | `0x2E0000..0x2F0000` | `0x31753F0` | `0x40..0x5F` | none |
  | PS3-Headset-Output | `0x2F0000..0x2FF940` | `0x31753F8` | `0x60..0x6B` | `0x5ED58` (driver) |
  | PS3-Dualsense | `0x2D0000..0x2E0000` (nex, from v3.2.0; not a link) | `0x3175400..0x3175478` (nex) | none | its own sites, never the ones above |

  A new link takes a free 64 KiB in `0x2A0000..0x2D0000`, a free .bss word,
  a free id range from `0x40` up, its own magic `XXNE` and an entry in
  `NAMES`. Shared hooks: menu vtable `0x949A78` +0x10/+0x30/+0x38 and the
  item text call `0x270CE4`.
- Chain: the hooks point to the top link, each link's +0x38 OPDs and its
  text "b" to the next one, the last to the emulator. A new or updated link
  goes on top. Removing or updating a link in the middle rewrites the link
  above it (its +0x38 OPDs and text "b"): allowed, because the installers
  change the file before it is signed. Nothing is written at run time.
- Menu order does not depend on the chain: each link inserts its entry
  directly before "Controller Settings" (`ID_CTRL_SETTINGS` 6), after any
  patch entry (id from `0x40`) with a higher id. So: "Headset Volume",
  "Assign Slots", "Controller Settings". The v1.0.0 links insert right
  before "Controller Settings" (order = chain order, top first).
- PS3-Dualsense's installer builds from its backup of the original emulator
  and then takes the links over from the emulator on the PS3
  (`transplant`: their spaces and the hook words, after checking the whole
  chain); its `--restore` takes out only its own patch. A chain it cannot
  check (PS3-Dualsense v3.1.8's own "Assign Slots", OPDs at `0x290Cxx`) is
  dropped with a note. The other installers refuse that emulator.
- Versions on a PS3 that do not match:

  | Installed | Behaviour |
  |---|---|
  | PS3-Dualsense v3.1.9 | its installer builds from the original and drops MC Slots and Headset: install them again afterwards, or update it |
  | PS3-Dualsense v3.1.8 or older | has its own "Assign Slots" (patch M): the MC Slots and Headset installers refuse until it is updated |
  | MC Slots or Headset v1.0.0 | same header: the new installers keep, update and remove them at any position. Their own old installers only work while they are on top (installed last), and the menu order is the chain order until both are v1.1.0 |

- Offline test before every release that touches this (decrypted original
  `E:\PS3-Dualsense\re\netemu\ps2_netemu.elf` and Evilnat 4.93's in
  `E:\PS3-fw\evil`, never committed): all 6
  install orders, removal of each link at every position back to
  byte-identical, update in the middle equal to a fresh install on top,
  PS3-Dualsense reinstall and `--restore` keeping the links, v1.0.0 blobs in
  the chain, the old v3.1.8 patch refused; then one signed run of the three
  installers in a new order (`--in/--out`, PS3-Dualsense `--live`).

## 6. Plugin (VSH sprx)

- Keep ds45pad last in `boot_plugins.txt` so FTP comes up first, otherwise a
  hang leaves no way in except the USB stick.
- `native_poll` runs constantly. Peeks are cheap, file writes are not: write
  only on change. A key must be written to both files **at once** (a reboot
  right after pairing lost it once, v3.1.0).
- Old ps3xpad conflicts with ds45pad (removed for testing; original saved as
  `boot_plugins.txt.bak`).

## 7. Tooling and console access

- webMAN drops connections under load: throttle peeks (~0.25 s per loop),
  retry, and keep each script under ~100 s with `timeout`.
- FTP transfers stall often (especially files over ~30 KB). Use a resumable loop
  (`transfercmd(..., rest=n)`, append to a file as you go, retry). A killed script loses
  everything it only kept in memory.
- Deploy scripts: back up first, assert that the backup is the expected version, then upload,
  then read back + compare. A failed readback followed by a blind retry once overwrote the
  backup with the new build (restored from git `ps3_ready/`).
- `ps3_ready/plugins/ds45pad/` holds the release binaries: the reference for "revert to release".
- Run Python on console data with `-I`. Never print key bytes, only hashes or checksums.
- Remove temporary console files (`*_v316.*` backups, diagnostics) when done.
- `tools/ds5trace.py` reads the ds5k trace ring. ds5p traces go there only once
  `c->k` is set (not on the first `ds5p_import` call in `pair_entry`, so the
  first state is never logged: log it explicitly when it matters).

## 8. History of user-visible breakage (most recent first)

- v3.2.0 (2026-12-24): DualShock 4 support (ds4k, ds4p), experimental and blind:
  the user has no DS4. Only the DualSense path was tested. PS2 emulator: nex
  moved to `0x2D0000` (DS4 code did not fit), DS4 template at `0x4E00`, patch
  A/B and the pad table take the DS4; the release zip's `ps2_netemu/` needs
  `ds4_bt_record.bin` next to `ds5_bt_record.bin` and `nex.bin`.
  Also: DualSense Edge pairing by cable (ds4p thunks, registered as 0CE6);
  7 pad slots in ds5k, ds4k and nex (4 before: a fifth pad of one family
  evicted another on every report), ds5k trace 8 entries; ds4p takes over
  ds5p's handover call and attach hook (DualSense handover, charge-only and
  wake run through it, tested). First build broke the PS2 port order (pad
  type table overran its fixed LED/port-order blocks: DualSense connected in
  a PS2 game landed on player 2), fixed before the release (section 2).
  Plugin, ds5k, ds4k, ds4p and the emulator patch must be updated together.

- v3.1.8 (2026-12-23): battery fix (3.2) and PS2 PS menu "Assign Slots" released.
- v3.1.10 (2026-12-24): PS2 emulator patches in any order (`netemu_chain.py`, PITFALLS 5a);
  the installer keeps MC Slots and Headset, `--restore` takes out only this patch.
- v3.1.9 (2026-12-24): controllers only: "Assign Slots" moved to PS3-PS2NetEMU-MCSlots
  (patch M, `nexvmc.bin` and the plugin's `ds5vmc.bin` removed; nex.bin unchanged).
  Slot sync emulator → XMB tried and reverted (section 7).
- 2026-12-23: false "battery almost empty" notice right after a BT connect (XMB and
  PS2), a race with the first long report. Fixed in ds5k and nex (section 3.2).
- v3.1.7 (2026-12-23): wake fix done right (section 3.1). All 6 user test steps passed:
  pairing, wake ×2, PS2 BT without the cable, pairing in a PS2 game → XMB, wake again.

- 2026-12-22: wake fix attempt 3 (early key registration + key_sync) broke USB pairing. Reverted to v3.1.6.
- 2026-12-22: wake fix attempt 2 (records once the key exists) did not fix the wake. Reverted.
- 2026-12-22: wake fix attempt 1 (early records) fixed the wake, but every wake
  re-paired the pad over BT → PS2 emulator BT only after the cable. Only XMB was tested.
- v3.1.6: L2/R2 dead in the on-screen keyboard (system read `+0x40` not hooked).
  The first tag included debug stats and had to be moved.
- v3.1.x (PS2 work): several crashes (3 beeps) from the RX buffer patch (10 sites),
  a cave used by Cobra, a runtime store into read-only text, and a mutex deadlock in the
  report path. BT dead from a 27-byte key. Stale key after a reboot within seconds of
  pairing.
- Early: USB pairing / handover once broke the BT connection and had to be disabled
  (`ds5p.bin.off`). Two pads after plugging in (BT + USB, port 2 lights). Records lost after
  reboot → pad linked without input.
