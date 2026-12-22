# PS3 DualSense: a DualShock 3 experience for the PS5 controller

[![License: GPL v2](https://img.shields.io/badge/License-GPL_v2-blue.svg)](https://www.gnu.org/licenses/old-licenses/gpl-2.0.en.html)
[![Platform](https://img.shields.io/badge/Platform-PS3_CFW_(Cobra)-orange.svg)]()
[![Firmware](https://img.shields.io/badge/Kernel-4.84_CEX-informational.svg)]()
[![Status](https://img.shields.io/badge/Status-Working_on_hardware-brightgreen.svg)]()

A PS3 plugin that makes the **PlayStation 5 DualSense** behave like a
**DualShock 3**: one controller, port 1, PS button, motion, rumble, battery
level, pairing and charging over the USB cable. No virtual pad, no
"reassign to port 7", no button combinations.

Fork of [domyno6773/DualSense-PS3](https://github.com/domyno6773/DualSense-PS3)
(DS45Pad). The upstream virtual-pad modes are still there; this fork adds a
**native mode** in which the PS3's own HID gamepad driver handles the
DualSense, patched at run time by two small kernel payloads.

> [!CAUTION]
> The native mode patches the LV2 kernel. It is written for and tested on
> **one** setup: CECH-2004B, **4.84 Rebug REX (CEX kernel), Cobra 8.1**,
> webMAN MOD. On any other kernel the payloads check their signatures and do
> nothing. Use at your own risk and keep a recovery USB stick ready (below).

---

## What works (native mode)

| DualShock 3 behaviour | DualSense in this fork |
|---|---|
| One controller, the system assigns port 1, 2, … | Yes, the system's own pad driver, no second pad |
| PS button: XMB, in-game menu, wake the console from standby | Yes |
| Pair by plugging in the USB cable | Yes, no Bluetooth scan in the settings |
| Plug the cable in while playing: switch to USB, **keep the port** | Yes, the USB pad takes over the BT pad's registration, input runs over USB |
| Cable in while off: charge only, PS button connects | Yes, lightbar pulses orange while charging |
| PS menu: battery level, Turn Off the Controller, Controller Settings | Yes, over Bluetooth and USB |
| Rumble, Sixaxis motion, pressure-style triggers | Yes |
| Player number on the controller | Player LEDs plus a lightbar colour per port (port 1 = blue) |
| PS2 emulator (`ps2_netemu`, PS2 games): Bluetooth, PS button, USB | Yes, after a one-click patch of the emulator (below): same behaviour as in the XMB (pairing, cable handover, charge-only, rumble, LEDs, battery, motion, pressure) |

Supported: DualSense (`054c:0ce6`). The DualSense Edge (`054c:0df2`) gets the
input, rumble and motion handling but not the USB pairing. DualShock 4 and
other pads use the upstream virtual-pad modes.

---

## Installation

1. Copy `ps3_ready/plugins/ds45pad/` to `/dev_hdd0/plugins/ds45pad/` (FTP or
   USB stick). It holds the plugin (`ds45pad_vsh.sprx`), its config
   (`ds45pad.txt`, `MODE = NATIVE`) and the two kernel payloads
   (`ds5k.bin`, `ds5p.bin`).
2. Add this line to `/dev_hdd0/boot_plugins.txt`, as the **last** line:
   ```text
   /dev_hdd0/plugins/ds45pad/ds45pad_vsh.sprx
   ```
3. Reboot.
4. Plug the DualSense in with a USB cable and press the PS button. It is now
   paired: from then on it also works over Bluetooth (unplug, press PS).

The plugin keeps the controllers paired over the cable in
`/dev_hdd0/plugins/ds45pad/ds5_paired.bin`; the PS3 itself only remembers the
link key, the plugin restores the rest on every boot.

### PS2 emulator (ps2_netemu)

PS2 games run in the PS3's own PS2 emulator, where the plugin does not run.
The folder `ps2_netemu/` of the download patches the emulator on your PS3 so
the DualSense behaves there exactly as in the XMB: Bluetooth, PS button, USB,
pairing over the cable (in either place, valid in both), cable handover
without changing the port, charge-only with the orange lightbar, rumble,
player LEDs, battery level in the PS menu, motion and pressure. It backs the emulator up
on the PS3, patches and re-signs it, verifies the result and puts it back.
4.84 Rebug REX only; on anything else it changes nothing.

Requirements: webMAN MOD on the PS3, a Windows PC in the same network with
internet access, and [Python 3](https://www.python.org/downloads/) (tick
"Add python.exe to PATH").

1. PS3 on, in the XMB.
2. Double-click `ps2_netemu/install_ps2_netemu.bat` and enter the PS3's IP
   address (Settings > Network Settings > Settings and Connection Status List).
3. When it says `done`, start a PS2 game and press PS. No reboot.

Uninstall: `ps2_netemu/restore_ps2_netemu.bat`. Details and troubleshooting:
[`ps2_netemu/README.txt`](ps2_netemu/README.txt).

> [!NOTE]
> scetool and the PS3 keys may not be redistributed, so they are not in the
> download. The installer fetches them once from aldostools' public
> repositories ([webMAN-MOD](https://github.com/aldostools/webMAN-MOD):
> `scetool.exe`, `zlib1.dll`; [Mamba](https://github.com/aldostools/Mamba):
> key files) and checks each file against a fixed hash. Sony's emulator itself
> is never downloaded or shipped: the one on your PS3 is patched.

### Recovery

If the console hangs at boot: put an empty `boot_plugins.txt` on a FAT32 USB
stick, plug it in, boot, then fix the files over FTP (`recovery/`).

---

## How it works

The PS3 kernel (LV2) already has a generic HID gamepad driver
(`HidGamepadMgr`) that takes the DualSense, but only with its 10-byte basic
report: no PS button routing, no motion, no rumble, no pairing. The plugin
loads two position-independent payloads into the kernel through Cobra:

- **`ds5k`**: hooks the driver's report, read and ioctl entries. Switches the
  DualSense to its full report, translates it to DS3 data (buttons, sticks,
  pressure, Sixaxis), sends rumble, player LEDs and lightbar colour, answers
  the battery query and enables the full PS menu.
- **`ds5p`**: USB pairing through the kernel's own pairing manager (like a
  DS3), the Bluetooth device record and wake flag, the attach hook, the
  BT-to-USB handover (the USB pad takes the BT pad's registration handle, as
  the kernel's DS3 driver does, so the port stays), and charge-only mode with
  wake on the PS button.

Details and kernel offsets: [`docs/ROADMAP.md`](docs/ROADMAP.md) (German) and
the comments in [`src/kernel/`](src/kernel/).

---

## Building

- Plugin: Sony Cell SDK (not included, proprietary), `src/build.ps1 -Variant vsh -PrxOnly`,
  then sign the PRX (for example with PSL1GHT's `make_sprx`).
- Kernel payloads: PSL1GHT `ppu-gcc`, `make` in `src/kernel/`. The build
  refuses payloads that grow into their data area or touch the TOC.

---

## Credits

- [domyno6773](https://github.com/domyno6773): DualSense-PS3 (DS45Pad), the base of this fork.
- [Dobridp](https://github.com/Dobridp): the original [DS45Pad](https://github.com/Dobridp/DS45Pad).
- [OsirisX](https://github.com/OsirisX): [PS3xPAD](https://github.com/OsirisX/PS3xPAD).
- [aldostools](https://github.com/aldostools): webMAN MOD; Cobra and PS3 homebrew documentation.
- DualSense protocol notes from the Linux `hid-playstation` driver and the community.

## License

GPL-2.0, see [LICENSE](LICENSE).
