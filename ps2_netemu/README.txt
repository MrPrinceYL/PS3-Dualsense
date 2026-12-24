DualSense in PS2 games - installer for the PS2 emulator (ps2_netemu)
====================================================================

PS2 games run in the PS3's own PS2 emulator (ps2_netemu), where the DS45Pad
plugin does not run. This installer patches the emulator on your PS3 so it
accepts the DualSense, the DualSense Edge and the DualShock 4 (experimental,
untested on a real DS4), and they behave as in the XMB: Bluetooth, PS button,
USB, pairing over the cable, cable handover, charge-only, rumble, LEDs,
battery level in the PS menu, motion and pressure. Up to 7 controllers.
"Assign Slots" (swap memory cards in the PS menu) and game sound in a USB
headset are separate projects (PS3-PS2NetEMU-MCSlots, PS3-Headset-Output)
that patch the same emulator (see TOGETHER WITH OTHER PS2 EMULATOR PATCHES).

The installer takes the emulator from your PS3, backs it up there, patches
it, signs it again, checks the result and puts it back. Nothing else on the
PS3 is changed. Supported: 4.84 Rebug REX (CEX) with Cobra. On any other
firmware it stops without changing anything.


REQUIREMENTS
------------
- DS45Pad installed and working (main README, step "Installation"), the
  controller paired once by USB cable (in the XMB or in a PS2 game).
- webMAN MOD on the PS3 (its FTP server is on by default).
- A Windows PC in the same network as the PS3, with internet access.
- Python 3 (free): https://www.python.org/downloads/
  When installing, tick "Add python.exe to PATH".

Not included, downloaded automatically on the first run:
  scetool and the PS3 keys are needed to sign the emulator but may not be
  redistributed with this project. The installer downloads them once from
  aldostools' public GitHub repositories (scetool.exe and zlib1.dll from
  webMAN-MOD, the key files from Mamba) into the "scetool" folder next to
  it, and checks every file against a fixed hash.


INSTALLATION
------------
1. Switch the PS3 on and stay in the XMB.
2. Double-click  install_ps2_netemu.bat
3. Enter the IP address of the PS3. You find it on the PS3 under
   Settings > Network Settings > Settings and Connection Status List.
4. Wait for:  done: patched emulator installed and verified on the PS3.
5. Start a PS2 game and press the PS button on the controller.

No reboot is needed. Run the installer again after a firmware update and
after every DS45Pad update (it always builds from the original emulator).


UNINSTALL
---------
Double-click  restore_ps2_netemu.bat  : it takes the DualSense patch out
again (built from the backup of the original emulator on the PS3,
/dev_hdd0/plugins/ds45pad/ps2_netemu_ORIGINAL.self); the other PS2 emulator
patches stay.


TOGETHER WITH OTHER PS2 EMULATOR PATCHES
----------------------------------------
The three PS2 emulator patches (PS3-Dualsense: DualSense,
PS3-PS2NetEMU-MCSlots: "Assign Slots", PS3-Headset-Output: headset) work in
any combination and in any order. Each installer keeps the other patches,
and each patch can be updated or removed on its own. The PS menu always
shows "Headset Volume", "Assign Slots", "Controller Settings".

This needs PS3-Dualsense v3.1.10 or newer (v3.2.0 recommended),
PS3-PS2NetEMU-MCSlots v1.1.0 and PS3-Headset-Output v1.1.0 or newer. With
older versions:
  PS3-Dualsense v3.1.10         works together with the others; update to
                                v3.2.0, which fixes the player number of a
                                controller connected during a PS2 game.
  PS3-Dualsense v3.1.9          its installer removes the other two patches:
                                update it, or run their installers again
                                after it.
  PS3-Dualsense v3.1.8 or older contains its own "Assign Slots": the other
                                installers refuse, update PS3-Dualsense first.
  MC Slots / Headset v1.0.0     keeps working; just update it.


TROUBLESHOOTING
---------------
"Python 3 is not installed"   Install Python (see above), then start the
                              installer again.
"no FTP connection"           PS3 off, not in the XMB, wrong IP address or
                              webMAN MOD not running.
"not the original 4.84 Rebug REX emulator"
                              Other firmware: not supported, nothing changed.
DualSense does not connect    Plug it in once by USB (XMB or PS2 game),
in the PS2 game               unplug it, press PS.


LINUX / MACOS
-------------
python3 make_ps2_netemu.py --ps3 <IP of the PS3> --scetool <path to scetool>
(scetool built from https://github.com/naehrwert/scetool, the key files from
https://github.com/aldostools/Mamba/tree/master/PS2_EMU/ps2emu_stage1_file/data
in a "data" folder next to it)
