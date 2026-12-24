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
| `ds45pad/ds5_keys.bin` (24 B/pad: u64 addr + key) | plugin `netemu_save` on `ds5p n_pair` change; `key_sync` (key of a *connected* pad in the kernel table, after ds5p's import); `netemu_import` (from ds5pads.bin) | plugin → `ds5p keyed/ikey`: all keys (v3.1.7; v3.1.6 passed only keys new from the emulator) |
| `/dev_hdd0/tmp/ds5pads.bin` (8 × 0x218 emulator records: addr in LV2 key order, VID/PID r[8..9], key r+0x10, SDP) | plugin `netemu_save`; the emulator (`nex`) when the pad is paired by cable in a PS2 game | the PS2 emulator at game start; plugin `netemu_import` at boot |
| `/dev_hdd0/tmp/ds5vmc.bin` (16 × 64 B: names of `/dev_hdd0/savedata/vmc/*.VM2` without `.VM2`, sorted, zero padded) | plugin `vmc_save` (every ~256 polls, written only on change) | nex PS menu "Assign Slots" when a slot is chosen (`vmc_read`) |
| `NEX_STATE+0x70` (`struct state.vmc`, the last 8 bytes of the 0x78-byte state) | nex `vmc_get` (heap block, the menu's malloc) | nex PS menu hooks (`.vtext`) |
| VSH registry `/dev_flash2/etc/xRegistry.sys` `/setting/bt/controllerN/linkkey` (136 B, format unknown, **not** plain addr+key) | VSH | VSH key restore |
| HID gamepad device (`**0x34BB60` +0x60/+0x68, vtable `0x356EA8`) | kernel attach, `ds5p` handover/charge-only/wake | VSH pad, games, `ds5k` |
| ds5k ctx = `*(0x356EA8+0x68) - 0x28`; ds5p ctx = base + `DS5P_CTX_OFF` | payloads; the plugin writes `known/keyed/ikey` into the image before loading | plugin (`s_pctx` peeks), tools |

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

- Size limits: ds5k code < `DS5K_CTX_OFF` (0x1A00). ds5p code ≤ `DS5P_TPL_OFF`
  (0x1B80; v3.1.7: ds5k 0x1990, ds5p 0x1B18, ds5p has no trace calls left). nex in
  `0x4800..0x7E00` of the emulator text. `make` fails on overflow (good). GCC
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
  (patched copy with DualSense/Edge).
- Install only with `ps2_netemu/make_ps2_netemu.py` (backup, SHA-1 check of
  the original, patch, sign, decrypt-verify, upload). Never commit Sony
  binaries or keys. Restore: `--restore`.

- PS menu "Assign Slots" (v3.1.8): code in `.vtext` at
  `0x290100` (zero tail of the text segment, measured unused; `nexvmc.bin`, patch M).
  It only touches the menu: page-1 vtable (enter/confirm/back) and the item
  text call `0x270CE4`; nex.bin itself stays byte-identical, the BT/report path is
  untouched. Swap only through `FUN_12ABC4` (it flushes first, -1 while a card is
  being written). Never put one card in both slots (two RAM copies overwrite each
  other's saves). `NEX_STATE` (0x78 bytes) is now full.
- The separate project PS3-Headset-Output (`E:\PS3-Headset-Output`) patches the
  same emulator on top of this patch: its code at `0x2F0000..0x2FF940` (top of the
  zero tail), its pointer at `0x31753F8` (.bss, just below `NEX_STATE`), a driver
  hook at `0x5ED58`, and it chains the page-1 vtable slots and the text call
  `0x270CE4` (it saves our OPDs/thunk and calls them for every item that is not
  its own, ids `0x60..0x6B`). So: keep nexvmc below `0x2F0000`, never use
  `0x31753F8` or `0x5ED58`, keep menu ids below `0x60`. `make_ps2_netemu.py`
  builds from the original backup and so removes the headset patch: run the
  headset installer again afterwards.
- A swap in the emulator is **not** copied to the XMB (user decision, 2026-12-23).
  Tried and reverted: nex wrote swaps to a file, the plugin passed them to the XMB
  through basic_plugins' game_plugin entry (`+0x188`, the PS1 emulator's
  `cellSysutilGameDataAssignVmc` path; `FindPlugin("game_plugin")` fails in the idle
  XMB, the plugin is loaded on demand). Sony's worker returned 0 and the media DB
  changed (Vmc.port/Vmc.slot), but the XMB display did not show it. Not worth
  repeating without knowing what the XMB list reads.
- A heavy observation (128 uncached reads per report in `nex_report`) coincided
  with BT not working in PS2 games once (2026-12-23); not proven, but keep
  observation code out of the report path.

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

- v3.1.8 (2026-12-23): battery fix (3.2) and PS2 PS menu "Assign Slots" released.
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
