# PS3 DualSense: a DualShock 3 experience for the PS5 controller

[![License: GPL v2](https://img.shields.io/badge/License-GPL_v2-blue.svg)](https://www.gnu.org/licenses/old-licenses/gpl-2.0.en.html)
[![Platform](https://img.shields.io/badge/Platform-PS3_CFW_(Cobra)-orange.svg)]()
[![Firmware](https://img.shields.io/badge/Kernel-4.84_CEX-informational.svg)]()
[![Status](https://img.shields.io/badge/Status-Working_on_hardware-brightgreen.svg)]()
[![Release](https://img.shields.io/github/v/release/MrPrinceYL/PS3-Dualsense)](https://github.com/MrPrinceYL/PS3-Dualsense/releases/latest)

A PS3 plugin that makes the **PlayStation 5 DualSense** behave like a
**DualShock 3**: one controller, port 1, PS button, motion, rumble, battery
level, pairing and charging over the USB cable, in the XMB, in PS3 games and
in PS2 games. No virtual pad, no "reassign to port 7", no button
combinations. The DualSense Edge works the same way, and the **DualShock 4**
is supported as well (experimental, see below). Up to 7 controllers at once,
in any mix with DualShock 3s.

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
| Up to 7 controllers at once | Yes, in any mix of DualShock 3, DualShock 4, DualSense and DualSense Edge, in the XMB, PS3 games and PS2 games |
| PS2 emulator (`ps2_netemu`, PS2 games): Bluetooth, PS button, USB | Yes, after a one-click patch of the emulator (below): same behaviour as in the XMB (pairing, cable handover, charge-only, rumble, LEDs, battery, motion, pressure) |
| Other PS2 emulator patches ([PS3-PS2NetEMU-MCSlots](https://github.com/MrPrinceYL/PS3-PS2NetEMU-MCSlots), [PS3-Headset-Output](https://github.com/MrPrinceYL/PS3-Headset-Output)) | Work together with it, in any order of installation; each one can be updated or removed on its own |

Supported: DualSense (`054c:0ce6`) and DualSense Edge (`054c:0df2`). The
Edge behaves exactly like the DualSense, pairing by cable included (it is
registered as a DualSense); its back buttons and Fn buttons have no DS3
counterpart and are not mapped.

**DualShock 4 (`054c:05c4`, `054c:09cc`), experimental:** built from the
Linux driver and the DS4's own Bluetooth record, but never run on a real DS4
(the author has none). It gets everything the DualSense gets, in the XMB, PS3
games and PS2 games: PS button, rumble, Sixaxis motion, pressure-style
triggers, battery level, the full PS menu, pairing by cable, cable handover,
charge-only mode and wake. The DS4 has no player LEDs: its lightbar shows the
port in the same colours as the DualSense (dimmed). Reports are welcome in
the issues.

Each controller stays on the system's own driver and gets its own port, so
all of them can be mixed freely. A controller paired in the XMB works in PS2
games and the other way round.

| Controller | XMB, PS3 games | PS2 games | Pair by cable |
|---|---|---|---|
| DualShock 3 | System driver (unchanged) | System driver (unchanged) | Yes (system) |
| DualSense | Yes | Yes | Yes |
| DualSense Edge | Yes | Yes | Yes |
| DualShock 4 | Experimental | Experimental | Experimental |

---

## Installation

You need:

- A PS3 with **4.84 Rebug REX** (CEX), **Cobra** and **webMAN MOD**
  installed. webMAN MOD runs an FTP server, which is used to copy the files.
- A Windows PC in the same network as the PS3 (cable or Wi-Fi).
- The download: `ds45pad_v<version>.zip` from the
  [Releases](https://github.com/MrPrinceYL/PS3-Dualsense/releases) page,
  unpacked (right-click > Extract All).
- A USB cable for the DualSense (USB-C to USB-A).

### Step 1: find the PS3's IP address

On the PS3: **Settings > Network Settings > Settings and Connection Status
List**. Note the **IP Address**, for example `192.168.178.121`.

### Step 2: connect to the PS3 from the PC

Leave the PS3 on, in the XMB (the main menu). On the PC, open File Explorer,
click into the address bar at the top, type `ftp://` followed by the IP
address (for example `ftp://192.168.178.121`) and press Enter. You now see
the PS3's folders. (Instead of File Explorer you can use any FTP program,
such as FileZilla; user name and password are not needed.)

### Step 3: copy the plugin

1. On the PS3 side, open `dev_hdd0`, then `plugins`. If there is no
   `plugins` folder, create it (right-click > New > Folder).
2. From the unpacked download, drag the folder `ps3_ready/plugins/ds45pad`
   into `plugins` on the PS3. You end up with `/dev_hdd0/plugins/ds45pad/`
   holding `ds45pad_vsh.sprx`, `ds45pad.txt`, `ds5k.bin`, `ds5p.bin`,
   `ds4k.bin`, `ds4p.bin` and two more files.

### Step 4: load the plugin at boot

The PS3 loads the plugins listed in `/dev_hdd0/boot_plugins.txt`.

1. Copy `dev_hdd0/boot_plugins.txt` from the PS3 to your desktop. Keep a
   second copy as a backup.
2. Open it with Notepad and add this line at the **end** (other plugins,
   such as webMAN MOD, stay in the file above it):
   ```text
   /dev_hdd0/plugins/ds45pad/ds45pad_vsh.sprx
   ```
3. Save it and copy it back to `dev_hdd0` on the PS3, replacing the old one.

If the PS3 has no `boot_plugins.txt` at all, copy `ps3_ready/boot_plugins.txt`
from the download to `dev_hdd0`. Do **not** do this if the file exists: it
would replace your other plugins.

### Step 5: restart and pair

1. Restart the PS3.
2. Connect the DualSense to the PS3 with the USB cable and press the PS
   button. It is now paired and works as controller 1.
3. Unplug the cable and press the PS button: it connects over Bluetooth. From
   now on you only need the cable to charge.

### Step 6 (optional): PS2 games

PS2 games run in the PS3's built-in PS2 emulator, where the plugin is not
active. A small installer adds the DualSense to the emulator on your PS3;
afterwards it behaves there exactly as in the XMB (Bluetooth, PS button,
pairing and charging over the cable, rumble, LEDs, battery level, motion).
Two separate projects add more to the PS2 emulator and work together with
this patch: [PS3-PS2NetEMU-MCSlots](https://github.com/MrPrinceYL/PS3-PS2NetEMU-MCSlots)
(**Assign Slots** in the PS menu: swap memory cards during the game) and
[PS3-Headset-Output](https://github.com/MrPrinceYL/PS3-Headset-Output) (game
sound in a USB headset). See "Together with the other PS2 emulator patches"
below.

1. Install [Python 3](https://www.python.org/downloads/) on the PC (free).
   In the first installer window, tick **"Add python.exe to PATH"**, then
   click Install Now.
2. PS3 on, in the XMB.
3. In the unpacked download, open the folder `ps2_netemu` and double-click
   `install_ps2_netemu.bat`. If Windows shows "Windows protected your PC",
   click **More info > Run anyway**.
4. Enter the PS3's IP address (step 1) and press Enter.
5. Wait until it says `done: patched emulator installed and verified on the
   PS3`. This takes about a minute.
6. Start a PS2 game and press the PS button on the DualSense. No restart
   needed.

The installer first saves a copy of the original emulator on the PS3. To take
the DualSense patch out again, double-click `restore_ps2_netemu.bat` (the
other PS2 emulator patches stay). More details and troubleshooting:
[`ps2_netemu/README.txt`](ps2_netemu/README.txt).

**Together with the other PS2 emulator patches:** the three PS2 emulator
patches, [PS3-Dualsense](https://github.com/MrPrinceYL/PS3-Dualsense)
(DualSense), [PS3-PS2NetEMU-MCSlots](https://github.com/MrPrinceYL/PS3-PS2NetEMU-MCSlots)
("Assign Slots") and [PS3-Headset-Output](https://github.com/MrPrinceYL/PS3-Headset-Output)
(headset), work in any combination and in any order. Each installer keeps
the other patches, and each patch can be updated or removed on its own. The
PS menu always shows "Headset Volume", "Assign Slots", "Controller Settings".
This needs PS3-Dualsense v3.1.10 or newer (v3.2.0 recommended),
PS3-PS2NetEMU-MCSlots v1.1.0 and PS3-Headset-Output v1.1.0 or newer. With
older versions:

| Installed | What to do |
|---|---|
| PS3-Dualsense v3.1.10 | works together with the others; update to v3.2.0, which fixes the player number of a controller connected during a PS2 game |
| PS3-Dualsense v3.1.9 | its installer removes the other two patches: update it, or run their installers again after it |
| PS3-Dualsense v3.1.8 or older | contains its own "Assign Slots": the other installers refuse, update PS3-Dualsense first |
| PS3-PS2NetEMU-MCSlots or PS3-Headset-Output v1.0.0 | keeps working; just update it |

> [!NOTE]
> scetool and the PS3 keys may not be redistributed, so they are not in the
> download. The installer fetches them once from aldostools' public
> repositories ([webMAN-MOD](https://github.com/aldostools/webMAN-MOD):
> `scetool.exe`, `zlib1.dll`; [Mamba](https://github.com/aldostools/Mamba):
> key files) and checks each file against a fixed hash. Sony's emulator itself
> is never downloaded or shipped: the one on your PS3 is patched.

### Updating

Repeat step 3 (replace **all** files in `/dev_hdd0/plugins/ds45pad/`: the
plugin and the `.bin` payloads belong together), restart the PS3, and for PS2
games run `install_ps2_netemu.bat` from the new download again. Your
pairings are kept.

### If the PS3 no longer starts (recovery)

1. Format a USB stick as FAT32 and put an empty text file named
   `boot_plugins.txt` on it.
2. Plug it into the USB port closest to the right edge of the PS3 and
   switch the PS3 on: it starts without plugins.
3. Connect over FTP (step 2) and put your backup of `boot_plugins.txt` back
   on `dev_hdd0`. More in [`recovery/`](recovery/).

The plugin keeps the controllers paired over the cable in
`/dev_hdd0/plugins/ds45pad/ds5_paired.bin` and their Bluetooth link keys in
`ds5_keys.bin` (DualShock 4: `ds4_paired.bin`, `ds4_keys.bin`; shared with
PS2 games through `/dev_hdd0/tmp/ds5pads.bin`).
It puts them back into the PS3 on every boot, early enough for a controller
that switched the console on with its PS button.

---

## How it works

The PS3 kernel (LV2) already has a generic HID gamepad driver
(`HidGamepadMgr`) that takes the DualSense and the DualShock 4, but only with
their 10-byte basic report: no PS button routing, no motion, no rumble, no
pairing. The plugin loads three position-independent payloads into the kernel
through Cobra (four with the DualShock 4 ones):

- **`ds5k`**: hooks the driver's report, both read (game and system) and
  ioctl entries. Switches the
  DualSense to its full report, translates it to DS3 data (buttons, sticks,
  pressure, Sixaxis), sends rumble, player LEDs and lightbar colour, answers
  the battery query and enables the full PS menu.
- **`ds5p`**: USB pairing through the kernel's own pairing manager (like a
  DS3), the Bluetooth link key, device record and wake flag (put back as soon
  as Bluetooth starts, before a controller that woke the console connects),
  the attach hook, the
  BT-to-USB handover (the USB pad takes the BT pad's registration handle, as
  the kernel's DS3 driver does, so the port stays), and charge-only mode with
  wake on the PS button.
- **`ds4k`** (experimental): the same as `ds5k` for the DualShock 4, on top
  of `ds5k`'s hooks: full report `0x11` over Bluetooth, report `0x01` over
  USB, output `0x11` / `0x05` for rumble and lightbar, charge-only mode and
  "Turn Off the Controller" on the cable.
- **`ds4p`** (experimental): USB pairing of the DualShock 4 through the same
  pairing manager (features `0x12` / `0x13`), with the DS4's own Bluetooth
  HID record (from its SDP record as documented on psdevwiki), and the
  BT-to-USB handover as `ds5p` does it for the DualSense.

**PS2 games** run in a separate emulator (`ps2_netemu`) with its own copy of
the HID and Bluetooth stack, where neither the plugin nor the payloads run.
The installer in `ps2_netemu/` patches the emulator file on your PS3 and adds
**`nex`**, a port of `ds5k` and `ds5p` for the emulator: same report
translation, rumble, LEDs, battery answer, pairing, cable handover and
charge-only mode, the same for the DualSense Edge and the DualShock 4
(experimental). It also adds the DualSense, the Edge and the DS4 to the
emulator's pad table as a DS3, so its PS menu asks for the battery level
(the table's port order and DS3 LED data are kept intact behind it). The pairing is shared: a
controller paired in the XMB works in PS2 games and the other way round.

Details and kernel offsets: [`docs/ROADMAP.md`](docs/ROADMAP.md) (German) and
the comments in [`src/kernel/`](src/kernel/).

---

## Building

- Plugin: Sony Cell SDK (not included, proprietary), `src/build.ps1 -Variant vsh -PrxOnly`,
  then sign the PRX (for example with PSL1GHT's `make_sprx`).
- Kernel payloads: PSL1GHT `ppu-gcc`, `make` in `src/kernel/`. The build
  refuses payloads that grow into their data area or touch the TOC.
  `make nex.bin check` builds the PS2 emulator part; the installer
  (`ps2_netemu/make_ps2_netemu.py`) patches it into the emulator.

---

## Credits

- [domyno6773](https://github.com/domyno6773): DualSense-PS3 (DS45Pad), the base of this fork.
- [Dobridp](https://github.com/Dobridp): the original [DS45Pad](https://github.com/Dobridp/DS45Pad).
- [OsirisX](https://github.com/OsirisX): [PS3xPAD](https://github.com/OsirisX/PS3xPAD).
- [aldostools](https://github.com/aldostools): webMAN MOD; Cobra and PS3 homebrew documentation.
- DualSense protocol notes from the Linux `hid-playstation` driver and the community.

## License

GPL-2.0, see [LICENSE](LICENSE).
