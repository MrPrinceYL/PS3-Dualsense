"""Install the DualSense patch into the PS3's PS2 emulator (ps2_netemu) in
one step: fetch the emulator over FTP, back it up on the console, decrypt,
patch, re-sign, verify, upload, read back and compare.

  python make_ps2_netemu.py --ps3 192.168.1.50 --scetool C:/tools/scetool/scetool.exe
  python make_ps2_netemu.py --ps3 192.168.1.50 --scetool ... --restore   # back to the original

Needs webMAN MOD on the PS3 (FTP server and /dev_blind). scetool and the
PS3 keys cannot be shipped with this project: on Windows, without
--scetool, they are fetched once into scetool/ next to this script from
aldostools' public GitHub repositories (scetool.exe and zlib1.dll from
webMAN-MOD, the key files from Mamba), each checked against a fixed hash. Offline, from a copy of
the original: --in ps2_netemu.self --out ps2_netemu_ds5.self [--live <the emulator now on the
PS3, to keep its other patches>] [--restore] (no upload).

The patch is always built from the original emulator (backed up on the
console at the first run). The other PS2 emulator patches on the PS3
(PS3-PS2NetEMU-MCSlots, PS3-Headset-Output, from v1.1.0) are taken over
from the emulator on the PS3 as they are (netemu_chain.py), so they keep
working whatever the order of installation; --restore takes out only this
patch. Their older versions (v1.0.0) are kept as well. Only a PS2 patch
this script cannot check (such as PS3-Dualsense v3.1.8's own "Assign
Slots") is dropped, with a note.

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
import netemu_chain  # noqa: E402
import netemu_patch  # noqa: E402

ORIGINAL_ELF_SHA1 = '7eb1bd11d828645da8bb5e39f18bc73fca6558bc'   # 4.84 Rebug REX ps2_netemu, decrypted
LIVE = '/dev_blind/ps2emu/ps2_netemu.self'
BACKUP = '/dev_hdd0/plugins/ds45pad/ps2_netemu_ORIGINAL.self'
LOG = '/dev_hdd0/tmp/ds5ne.log'          # the patched emulator writes into it (/tmp/ds5ne.log there)
LOG_SIZE = 4096
SIGN = ['--sce-type=SELF', '--compress-data=TRUE', '--skip-sections=TRUE', '--key-revision=0',
        '--self-type=LV2', '--self-auth-id=1020000401000001', '--self-vendor-id=02000003',
        '--self-app-version=0004007800000000', '--self-fw-version=0004007800000000',
        '--self-cap-flags=00000000000000000000000000000000000000000000007B0000000100000000']


HERE = os.path.dirname(os.path.abspath(__file__))
RAW = 'https://raw.githubusercontent.com/aldostools/'
WEBMAN = RAW + 'webMAN-MOD/d61ff32c946ff664fd7487d32489f6934ce98698/_Projects_/VshFpsCounter/vendor/scetool/'
MAMBA = RAW + 'Mamba/edf0acb79344a33230f2bf7b83d0f9fd467b4aee/PS2_EMU/ps2emu_stage1_file/data/'
TOOLS = [  # local path in scetool/, url, git blob SHA-1
    ('scetool.exe', WEBMAN + 'scetool.exe', '19a9848538b67224b5fd158d9e5df7a5b3530d32'),
    ('zlib1.dll', WEBMAN + 'zlib1.dll', '869b00d4a574faa6b7fe68967657bdacc1ed838a'),
    ('data/keys', MAMBA + 'keys', '045c7262738fa2ca800451e9844ef7ca252a4527'),
    ('data/ldr_curves', MAMBA + 'ldr_curves', '602292a4694f56dcc9f9d6f078327955d1b60abd'),
    ('data/vsh_curves', MAMBA + 'vsh_curves', '8eea7364576bc9671c2aec2542874b5ff70804fb'),
    ('data/curves', MAMBA + 'curves', '602292a4694f56dcc9f9d6f078327955d1b60abd'),
    ('data/npdrm-const', MAMBA + 'npdrm-const', 'fa9d8b198f0193cd2445328db2b097d8677f840d'),
    ('data/rif-key', MAMBA + 'rif-key', '739a0b069f8e951782cdbc23e917dd94dc6df366'),
]


def blob_sha1(data):
    return hashlib.sha1(b'blob %d\0' % len(data) + data).hexdigest()


def fetch_tools():
    """scetool + keys into scetool/ (once); returns the path of scetool.exe"""
    base = os.path.join(HERE, 'scetool')
    for name, url, want in TOOLS:
        path = os.path.join(base, *name.split('/'))
        if os.path.exists(path) and blob_sha1(open(path, 'rb').read()) == want:
            continue
        print('downloading %s ...' % name)
        try:
            data = urllib.request.urlopen(url, timeout=60).read()
        except OSError as e:
            fail('could not download %s (%s): check the internet connection' % (url, e))
        if blob_sha1(data) != want:
            fail('%s does not match the expected file, not used' % url)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        open(path, 'wb').write(data)
    return os.path.join(base, 'scetool.exe')


def fail(msg):
    sys.exit('ERROR: ' + msg)


def sha1_bytes(data):
    return hashlib.sha1(data).hexdigest()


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


def keep_others(exe, patched, live_self, work):
    """take the other PS2 emulator patches over from the emulator on the PS3"""
    live = os.path.join(work, 'live.elf')
    decrypt(exe, live_self, live)
    try:
        old = netemu_chain.Elf(open(live, 'rb').read())
        new = netemu_chain.Elf(open(patched, 'rb').read())
        names = netemu_chain.transplant(new, old)
    except netemu_chain.ChainError as err:
        print('NOTE: the other PS2 emulator patches on the PS3 are not kept (%s): '
              'install them again afterwards' % err)
        return
    open(patched, 'wb').write(new.b)
    print('kept: %s' % ', '.join(names) if names else 'no other PS2 emulator patch on the PS3')


def build(exe, src_self, out_self, work, live_self=None, ds=True):
    """original SELF -> patched (ds) or original, with the other patches of
    live_self, signed SELF, verified by decrypting it again"""
    elf = os.path.join(work, 'orig.elf')
    decrypt(exe, src_self, elf)
    if sha1(elf) != ORIGINAL_ELF_SHA1:
        fail('this is not the original 4.84 Rebug REX emulator (SHA-1 %s), nothing changed' % sha1(elf))
    patched = os.path.join(work, 'ds5.elf')
    if ds:
        netemu_patch.main(elf, patched)
    else:
        open(patched, 'wb').write(open(elf, 'rb').read())
    if live_self:
        keep_others(exe, patched, live_self, work)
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
    ap.add_argument('--scetool', help='path to scetool; its keys in data/ next to it (Windows: fetched if omitted)')
    ap.add_argument('--ps3', help='IP address of the PS3 (webMAN MOD)')
    ap.add_argument('--restore', action='store_true', help='take this patch out (the other patches stay)')
    ap.add_argument('--in', dest='src', help='offline: original ps2_netemu.self')
    ap.add_argument('--out', help='offline: where to write the patched SELF')
    ap.add_argument('--live', help='offline: the emulator now on the PS3, whose other patches are kept')
    a = ap.parse_args()
    if a.scetool:
        exe = os.path.abspath(a.scetool)
    elif os.name == 'nt':
        exe = fetch_tools()
    else:
        fail('give --scetool <path to scetool>, with its keys in data/ next to it')
    if not os.path.isfile(exe):
        fail('scetool not found: %s' % exe)

    with tempfile.TemporaryDirectory() as work:
        if a.src:
            build(exe, os.path.abspath(a.src), os.path.abspath(a.out or 'ps2_netemu_ds5.self'), work,
                  a.live and os.path.abspath(a.live), not a.restore)
            return
        if not a.ps3:
            fail('give --ps3 <IP> (or --in/--out for offline use)')
        ps3 = PS3(a.ps3)
        ps3.blind()
        src = os.path.join(work, 'orig.self')
        live = os.path.join(work, 'live.self')
        ps3.get(LIVE, live)
        if a.restore:
            if not ps3.exists(BACKUP):
                fail('no backup at %s' % BACKUP)
            ps3.get(BACKUP, src)
            out = os.path.join(work, 'orig_others.self')
            build(exe, src, out, work, live, ds=False)
            ps3.put(out, LIVE)
            print('DualSense patch taken out')
            return
        if ps3.exists(BACKUP):                     # installed before: build from the original
            ps3.get(BACKUP, src)
        else:
            build_check = os.path.join(work, 'c.elf')
            decrypt(exe, live, build_check)
            try:                                   # the original, maybe with the other patches
                e = netemu_chain.Elf(open(build_check, 'rb').read())
                for link in netemu_chain.links(e):
                    netemu_chain.unlink(e, link)
                plain = sha1_bytes(e.b) == ORIGINAL_ELF_SHA1
            except netemu_chain.ChainError:
                plain = False
            if not plain:
                fail('the emulator on the PS3 is not the original 4.84 Rebug REX one, nothing changed')
            if sha1(build_check) != ORIGINAL_ELF_SHA1:
                fail('the other PS2 emulator patches are installed, but this patch has no backup '
                     'of the original emulator yet (%s): remove them first, then run this, then '
                     'install them again, nothing changed' % BACKUP)
            ps3.put(live, BACKUP)                  # backup first
            print('original backed up to %s' % BACKUP)
            src = live
        out = os.path.join(work, 'ds5.self')
        build(exe, src, out, work, live)
        ps3.put(out, LIVE)
        empty = os.path.join(work, 'ds5ne.log')
        with open(empty, 'wb') as f:
            f.write(bytes(LOG_SIZE))
        ps3.put(empty, LOG)
        print('done: patched emulator installed and verified on the PS3.')
        print('Pair the DualSense once over USB in the XMB, then start a PS2 game.')


if __name__ == '__main__':
    main()
