# CLAUDE.md

Fork of `domyno6773/DualSense-PS3` (DS45Pad): VSH plugin for PS3 CFW/HEN that
adds DualSense / DualSense Edge / DS4 support. Goal of this fork: the DualSense
behaves 1:1 like a DualShock 3 (one controller, port 1, PS button, motion,
rumble, USB pairing). Priorities and findings: `docs/ROADMAP.md`.

## Read first

**`docs/PITFALLS.md` before every change.** It holds the rules from the user,
the regression checklist (XMB, cable, USB pairing, wake, PS2 emulator), the map
of shared state (link key table, BT records, key files) and every past
breakage. No fix without: proven cause, a list of everything it affects,
the checklist, and a full revert if the test fails. Add every new pitfall there.

## Working style

- Reply to the user in German, short. Code, commits, docs in this file: English;
  `docs/ROADMAP.md` is German.
- Test every change on the console before pushing. Push to `origin`
  (`MrPrinceYL/PS3-Dualsense`), never to `upstream` (`domyno6773/DualSense-PS3`).
- Never commit `sdk/`, `re/`, `*.7z` or keys (git-ignored). The Sony SDK is
  proprietary.
- Do not run the SDK's executables yourself: the user runs the build command
  (below). Signing with the user's PSL1GHT `make_sprx` and deploying is fine.
- No guessing and no trial and error: analyse, measure (observation builds that
  only log), prove, then change. Test or debug code never goes into a commit.
- Never print link key bytes; compare hashes or checksums only.

## Console

- CECH-2004B, 4.84 Rebug REX (CEX kernel), Cobra 8.1, webMAN MOD 1.47.35.
- LAN: `192.168.178.121`. FTP (webftp_server) and HTTP (webMAN):
  `/peek.lv2?<addr>`, `/dump.ps3?lv2|vsh`, `/getmem.ps3mapi?proc=<pid>&addr=..&len=..[&dump=<size>]`.
  VSH pid: `16777984` (`01000300_main_vsh.self`).
- `/dev_hdd0/boot_plugins.txt`: webftp_server, rtwifi, ds45pad (keep ds45pad
  last so FTP comes up first). ps3xpad was removed for testing; the original
  file is backed up as `/dev_hdd0/boot_plugins.txt.bak`.
- Plugin: `/dev_hdd0/plugins/ds45pad/` (`ds45pad_vsh.sprx`, `ds45pad.txt`,
  `ds45pad_devices.txt`); previous build kept as `ds45pad_vsh_original.sprx`.
- Boot trace: `/dev_hdd0/tmp/ds45pad_boot.txt` (one marker per startup step).
- The release binaries are in `ps3_ready/plugins/ds45pad/`: "revert to the release" means
  these exact files on the console (compare them byte for byte after the upload).
- FTP/webMAN are flaky: resumable transfers, retries, `timeout` per script (PITFALLS section 7).
- Recovery if it hangs: FAT32 USB stick with an empty `boot_plugins.txt` in the
  right USB port, boot, then restore over FTP.

## Build and deploy

```
# user runs (from the Claude prompt with "!"):
CELL_SDK='E:\PS3-Dualsense\sdk\cell\cell' SCE_PS3_ROOT='E:\PS3-Dualsense\sdk\cell\cell' powershell -NoProfile -ExecutionPolicy Bypass -File 'E:\PS3-Dualsense\src\build.ps1' -Variant vsh -PrxOnly
# sign (WSL, PSL1GHT from the PS3-Wifi project):
wsl.exe -d Ubuntu -u root -- bash -lc "cd /mnt/e/PS3-Dualsense/src/obj/vsh && /usr/local/ps3dev/bin/make_sprx ds45pad.prx ds45pad_vsh.sprx --pad"
# deploy: back up the file on the console, upload over FTP, read it back and cmp
```

Kernel payload `src/kernel/ds5k.bin` (PSL1GHT, run it yourself):
```
wsl.exe -d Ubuntu -u root -- bash -lc "export PS3DEV=/usr/local/ps3dev; cd /mnt/e/PS3-Dualsense/src/kernel && make"
```
Same for `ds5p.bin` (USB pairing, attach hook, cable handover, charge-only and
wake; needs ds5k). Each payload is 8 KB (7 pad slots in ds5k, ds4k and nex: the PS3 maximum), code must stay below its ctx offset
(ds5p: below the template, ds4k: below `DS4K_CTX_OFF`) (`-Os` crashes this GCC).
`ds4k.bin` (DualShock 4, experimental, untested on a DS4) loads after ds5p, on
top of ds5k's vtable hooks, and passes every other device on to ds5k. `ds4p.bin`
(DS4 and DualSense Edge USB pairing) loads last, over ds5p's six
pairing-manager branches: it answers for the DualSense as ds5p did, pairs the
Edge as a DualSense (register through ds5p's thunk with PID 0CE6) and passes register/repair of non-DS4
pads on to ds5p's thunks; it also takes over ds5p's handover call
(`0xDC04C`) and LDD attach hook and passes every non-DS4 pad on to ds5p's
(so DualSense handover, charge-only and wake run through ds4p too). Template `ds4_bt_record.bin` from
`tools/mk_ds4_record.py`. DS4s paired by cable: `ds45pad/ds4_paired.bin`
(address | PID << 48, user data). Upload to
`/dev_hdd0/plugins/ds45pad/`; loaded once per boot (reboot to reload). Live stats:
ds5k ctx = `*(0x356EA8+0x68) - 0x28` without ds4k; with ds4k that is ds4k's
report OPD: ds4k ctx = `*(0x356EA8+0x68) - 0x38`, ds5k ctx = `*(ds4k ctx + 0x10)`, ds5p ctx = its base + `DS5P_CTX_OFF` (layout in
`ds5k.h`; the plugin writes into it, so changing `DS5P_CTX_OFF` needs a plugin
rebuild before deploying the payload). Paired BT addresses persist in `ds45pad/ds5_paired.bin` (user data,
not in git).

SDK 4.75 (`sdk/cell/cell`) already has `cellPadGetInfo2`; `patches/compat_pad.h`
is only included for old SDKs. `tests/` is stale (references removed symbols).

## PS2 emulator (ps2_netemu)

- PS2 games run in their own LPAR without VSH or the plugin. Decrypted
  emulator: `re/netemu/ps2_netemu.elf` (Sony binary, never commit it or any
  patched ELF/SELF). Install in one step (FTP, backup, patch, sign,
  verify, upload): `ps2_netemu/make_ps2_netemu.py --ps3 <IP> --scetool <scetool>`
  (WSL scetool with keys: `re/scetool/`, git-ignored). Patcher: `ps2_netemu/netemu_patch.py`.
  Original backup: `ds45pad/ps2_netemu_ORIGINAL.self` on the console.
- `src/kernel/nex.c` (+ `nexstart.S`, `nex.ld`) is the in-emulator port of
  ds5k/ds5p (and ds4k/ds4p for the DS4); build with `make nex.bin check` (WSL,
  as ds5k). Tables, templates and patches A/B/E in free text space
  `0x4820..0x7E00` (Cobra's code before it ends at `0x4807` in Evilnat 4.93); nex at `0x2D0000..0x2E0000` in the zero tail (its own
  64 KiB, not a chain link; see `netemu_patch.py` and the PITFALLS chain table).
  Emulator timers are stubs (`FUN_B8D90..B8DC8` return 0, never fire): no
  timer-based logic there. Log: `/dev_hdd0/tmp/ds5ne.log`, never delete it
  (the emulator cannot create it), read with `tools/ds5ne_log.py <IP>`.
- The old `wip/netemu-ne5` branch (larger BT RX buffer) is obsolete: it broke BT.
- "Assign Slots" and the USB headset are separate projects
  (`E:\PS3-PS2NetEMU-MCSlots`, `E:\PS3-Headset-Output`) that patch the same
  emulator: never use their space or hooks (PITFALLS 5 and 5a). This
  project stays controllers only. `make_ps2_netemu.py` builds from the
  original and takes their patches over from the emulator on the PS3.
- The three PS2 emulator patches (PS3-Dualsense, PS3-PS2NetEMU-MCSlots,
  PS3-Headset-Output) share `ps2_netemu/netemu_chain.py`, byte-identical in
  all three repos: install, update and remove in any order. Change it only
  in all three together and keep every project working with the others'
  released versions (version table and rules: PITFALLS, "Shared PS2 emulator
  chain", the same section in all three; update it in all three).
- `tools/fnmatch.py <lv2 addr>` finds the netemu copy of an LV2 function.

## Reverse engineering (LV2 4.84 CEX)

- Reuse `E:\PS3-Wifi`: `tools/lv2xref.py` (strings, TOC refs, callers),
  `tools/wm_peek.py` (live LV2 peek via webMAN), `ghidra/decomp.sh <hexoff…>`
  (headless Ghidra → `ghidra/out/c/<off>.c`), dump `re/lv2_484CEX.bin`.
- 4.93 CEX is the same kernel but for the version number: all addresses in
  `ds5k.h` checked against the firmware file. Never use addresses above
  `0x491BC0`: Cobra's memory, different in every Cobra version (its OPD copies
  sat at `0x5122C0..0x512430`).
- TOC `0x34FBB0` (same as 4.93). Kernel offsets below are from base
  `0x8000000000000000`.
- HID → pad translation is in the kernel `HidGamepadMgr` (`0xD62F8`–`0xE1044`),
  not in `libio`. Manager: `**(TOC 0x34BB60)`, device arrays at `+0x60`/`+0x68`
  (16 slots). Device object: VID/PID at `+0x2A`/`+0x2C`, button count `+0x68`,
  pad state (0x54 bytes) at `*(+0xB0)`, raw report `*(+0xC0)`.
- `FUN_D90E0`: report → 0x54-byte state (`[0..3]` button bits, `[4..]`
  pressures, `0x44..0x4E` axes, `0x52` hat). `FUN_DA7BC`: per-report entry.
  `FUN_DAAB0`: attach, parses the HID descriptor.
- DualSense over BT reports the short report `0x01` (10 bytes, 14 buttons;
  button 13 = PS, 14 = touchpad).
- BT link key table: `*(TOC 0x34D3E8)` = `0x40D910`, 32 × `{u64 addr, u32 flags,
  u8 key[16], pad}`; `0x8000` key, `0x4000` wake, `0x1000` connected
  (`FUN_1104D8` set, `FUN_11037C` get). No key at connect = the kernel pairs the
  pad again over BT with a key the plugin never sees (PITFALLS 3.1).
- BT record store `*(TOC 0x34CA20)`; no SDP record at connect (`FUN_F1A6C`) = no HID gamepad.
