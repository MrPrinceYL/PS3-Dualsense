DualSense in PS2 games: patch for the PS2 emulator (ps2_netemu)
===============================================================

PS2 games run in the PS3's own PS2 emulator (ps2_netemu), where the plugin
does not run. This tool patches your emulator so it accepts the DualSense:
Bluetooth, PS button and USB in PS2 games. Sony's emulator itself cannot be
shipped, so the tool takes the one on your PS3, patches it, signs it again
and puts it back. It makes a backup first.

Only for 4.84 Rebug REX (CEX) with Cobra. On any other firmware the tool
stops and changes nothing.

What you need
-------------
1. The DS45Pad plugin from this download installed and working (step 1 of
   the main README); the DualSense paired by USB cable in the XMB.
2. webMAN MOD on the PS3 (FTP server on, which is the default).
3. A Windows PC in the same network as the PS3.
4. Python 3: https://www.python.org/downloads/
   (when installing, tick "Add python.exe to PATH").
5. scetool for Windows (scetool.exe) with its "data" folder containing the
   PS3 keys. It is part of common PS3 resigning packages, for example
   "TrueAncestor SELF Resigner" (folder "tools" or "scetool"). The keys are
   not included here.

Install (about one minute)
--------------------------
1. Copy scetool.exe and its "data" folder into the "scetool" folder next to
   this file, so that you have:
       ps2_netemu\scetool\scetool.exe
       ps2_netemu\scetool\data\keys   (and the other key files)
2. Switch the PS3 on and stay in the XMB.
3. Double-click install_ps2_netemu.bat and type the IP address of the PS3
   (XMB: Settings > Network Settings > Settings and Connection Status List,
   or the webMAN start page).
4. Wait for "done: patched emulator installed and verified on the PS3".
5. Plug the DualSense in once with the USB cable in the XMB, unplug it, start
   a PS2 game and press the PS button.

No reboot is needed.

Undo
----
Double-click restore_ps2_netemu.bat: it puts the original emulator back
(backup: /dev_hdd0/plugins/ds45pad/ps2_netemu_ORIGINAL.self). Run the
install again after a firmware update.

Linux / macOS
-------------
python3 make_ps2_netemu.py --ps3 <IP of the PS3> --scetool <path to scetool>
