"""Install the DualSense patch into the PS3's PS2 emulator (ps2_netemu) in
one step: fetch the emulator over FTP, back it up on the console, decrypt,
patch, re-sign, verify, upload, read back and compare.

  python make_ps2_netemu.py --ps3 192.168.1.50 --scetool C:/tools/scetool/scetool.exe
  python make_ps2_netemu.py --ps3 192.168.1.50 --scetool ... --restore   # back to the original

Needs: Python 3, scetool with its key files in data/ next to it, and
webMAN MOD on the PS3 (FTP server and /dev_blind). Offline, from a copy of
the file: --in ps2_netemu.self --out ps2_netemu_ds5.self (no upload).

Only the emulator of 4.84 Rebug REX (CEX), as checked below, is patched: on
any other file the script stops and changes nothing."""
import argparse
import ftplib
import hashlib
import io
import os
import subprocess
import sys
import tempfile
import urllib.request

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import netemu_patch  # noqa: E402

ORIGINAL_ELF_SHA1 = '7eb1bd11d828645da8bb5e39f18bc73fca6558bc'   # 4.84 Rebug REX ps2_netemu, decrypted
LIVE = '/dev_blind/ps2emu/ps2_netemu.self'
BACKUP = '/dev_hdd0/plugins/ds45pad/ps2_netemu_ORIGINAL.self'
SIGN = ['--sce-type=SELF', '--compress-data=TRUE', '--skip-sections=TRUE', '--key-revision=0',
        '--self-type=LV2', '--self-auth-id=1020000401000001', '--self-vendor-id=02000003',
        '--self-app-version=0004007800000000', '--self-fw-version=0004007800000000',
        '--self-cap-flags=00000000000000000000000000000000000000000000007B0000000100000000']


def fail(msg):
    sys.exit('ERROR: ' + msg)


def sha1(path):
    return hashlib.sha1(open(path, 'rb').read()).hexdigest()


def scetool(exe, *args):
    # scetool reads its keys from data/ in the working directory
    r = subprocess.run([exe] + list(args), cwd=os.path.dirname(exe), capture_output=True, text=True)
    out = r.stdout + r.stderr
    if r.returncode != 0 or 'error' in out.lower():
        fail('scetool %s failed:\n%s' % (args[0], out.strip()[-800:]))


def decrypt(exe, self_path, elf_path):
    if os.path.exists(elf_path):
        os.remove(elf_path)
    scetool(exe, '--decrypt', self_path, elf_path)
    if not os.path.exists(elf_path):
        fail('scetool could not decrypt %s: are the keys in %s?' %
             (self_path, os.path.join(os.path.dirname(exe), 'data')))


def build(exe, src_self, out_self, work):
    """original SELF -> patched, signed SELF, verified by decrypting it again"""
    elf = os.path.join(work, 'orig.elf')
    decrypt(exe, src_self, elf)
    if sha1(elf) != ORIGINAL_ELF_SHA1:
        fail('this is not the original 4.84 Rebug REX emulator (SHA-1 %s), nothing changed' % sha1(elf))
    patched = os.path.join(work, 'ds5.elf')
    netemu_patch.main(elf, patched)
    if os.path.exists(out_self):
        os.remove(out_self)
    scetool(exe, *SIGN, '--encrypt', patched, out_self)
    check = os.path.join(work, 'check.elf')
    decrypt(exe, out_self, check)
    if sha1(check) != sha1(patched):
        fail('the signed file does not decrypt to the patched emulator, nothing uploaded')
    print('built and verified: %s' % out_self)


class PS3:
    def __init__(self, ip):
        self.ip = ip
        try:
            self.ftp = ftplib.FTP(ip, timeout=30)
            self.ftp.login()
        except OSError as e:
            fail('no FTP connection to %s (%s): is the PS3 on and webMAN running?' % (ip, e))

    def exists(self, path):
        try:
            return self.ftp.size(path) is not None
        except ftplib.all_errors:
            return False

    def get(self, path, local):
        with open(local, 'wb') as f:
            self.ftp.retrbinary('RETR ' + path, f.write)

    def put(self, local, path):
        d, name = path.rsplit('/', 1)
        self.ftp.cwd(d)                            # webMAN refuses STOR with a full path
        with open(local, 'rb') as f:
            self.ftp.storbinary('STOR ' + name, f)
        self.ftp.cwd('/')
        back = io.BytesIO()
        self.ftp.retrbinary('RETR ' + path, back.write)
        if back.getvalue() != open(local, 'rb').read():
            fail('read-back of %s differs: copy %s back with --restore' % (path, BACKUP))

    def blind(self):
        # webMAN: mount dev_flash writable as /dev_blind
        urllib.request.urlopen('http://%s/dev_blind?1' % self.ip, timeout=30).read()
        if not self.exists(LIVE):
            fail('/dev_blind not mounted: open http://%s/dev_blind?1 in a browser and retry' % self.ip)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--scetool', help='path to scetool(.exe); its keys in data/ next to it')
    ap.add_argument('--ps3', help='IP address of the PS3 (webMAN MOD)')
    ap.add_argument('--restore', action='store_true', help='put the original emulator back')
    ap.add_argument('--in', dest='src', help='offline: original ps2_netemu.self')
    ap.add_argument('--out', help='offline: where to write the patched SELF')
    a = ap.parse_args()
    exe = os.path.abspath(a.scetool or '')
    if not a.restore and not (a.scetool and os.path.isfile(exe)):
        fail('scetool not found: %s' % (a.scetool or 'give --scetool <path>'))

    with tempfile.TemporaryDirectory() as work:
        if a.src:
            build(exe, os.path.abspath(a.src), os.path.abspath(a.out or 'ps2_netemu_ds5.self'), work)
            return
        if not a.ps3:
            fail('give --ps3 <IP> (or --in/--out for offline use)')
        ps3 = PS3(a.ps3)
        ps3.blind()
        if a.restore:
            if not ps3.exists(BACKUP):
                fail('no backup at %s' % BACKUP)
            orig = os.path.join(work, 'orig.self')
            ps3.get(BACKUP, orig)
            ps3.put(orig, LIVE)
            print('original emulator restored')
            return
        src = os.path.join(work, 'orig.self')
        if ps3.exists(BACKUP):                     # installed before: build from the original
            ps3.get(BACKUP, src)
        else:
            ps3.get(LIVE, src)
            build_check = os.path.join(work, 'c.elf')
            decrypt(exe, src, build_check)
            if sha1(build_check) != ORIGINAL_ELF_SHA1:
                fail('the emulator on the PS3 is not the original 4.84 Rebug REX one, nothing changed')
            ps3.put(src, BACKUP)                   # backup first
            print('original backed up to %s' % BACKUP)
        out = os.path.join(work, 'ds5.self')
        build(exe, src, out, work)
        ps3.put(out, LIVE)
        print('done: patched emulator installed and verified on the PS3.')
        print('Pair the DualSense once over USB in the XMB, then start a PS2 game.')


if __name__ == '__main__':
    main()
