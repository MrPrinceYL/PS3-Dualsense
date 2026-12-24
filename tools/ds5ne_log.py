"""Decode the PS2 emulator log of nex (src/kernel/nex.c): /dev_hdd0/tmp/ds5ne.log.
Usage: python ds5ne_log.py <IP of the PS3>   or   python ds5ne_log.py <file>"""
import ftplib
import io
import os
import struct
import sys

EV = {1: 'BOOT   pid=%(a)04x addr=%(b)012x   (key from ds5pads.bin)',
      2: 'PAIRED addr=%(b)012x pair_again=%(a)d',
      4: 'PAIR   a=%(a)08x addr=%(b)012x   (pid<<16 | key ret | record ret)',
      5: 'SAVE   slot/err=%(a)08x addr=%(b)012x',
      6: 'DEV    usb<<31|id=%(a)08x addr=%(b)012x   (first report of a DualSense)',
      7: 'LONG   len<<16|id<<8=%(a)08x addr=%(b)012x   (extended report converted: 0x31 DualSense, 0x11 DS4)',
      8: 'SEND   ret=%(a)08x init<<16|small<<8|large=%(b)06x',
      9: 'IOCTL  cmd<<16|ret=%(a)08x',
      11: 'BATT   usb<<8|status=%(a)04x addr=%(b)012x',
      12: 'HAND   drop ret=%(a)08x usbidx<<56|btidx<<48|addr=%(b)016x   (cable handover, port kept)',
      13: 'CHARGE idx=%(a)d addr=%(b)012x   (on the cable without BT: charge only)',
      14: 'WAKE   a=%(a)08x b=%(b)012x   (REG: idx, addr; timer: 0x71<<24|unreg<<16|count<<8|idx, dev)',
      15: 'OFF    idx=%(a)d addr=%(b)012x   (Turn off on the cable: charge only)',
      16: 'REG    idx<<24|transport<<16|wake<<8|ds=%(a)08x cable addr=%(b)012x',
      17: 'TWIN?  idx<<24|reason=%(a)08x addr=%(b)012x   (1 unreg, 2 no 0x15, 3 no handle, 4 other address)',
      18: 'PSWAKE ps<<8|twin=%(a)04x addr=%(b)012x   (charging pad registers)',
      19: 'ATTACH left<<16|id=%(a)08x cable addr=%(b)012x   (USB DualSense attach)',
      20: 'VMC    slot<<24|card<<16|ret=%(a)08x   (PS menu Assign Slots: card FF = remove, ret ffff = being written)'}


def main(src):
    if os.path.exists(src):
        data = open(src, 'rb').read()
    else:
        ftp = ftplib.FTP(src, timeout=30)
        ftp.login()
        buf = io.BytesIO()
        ftp.retrbinary('RETR /dev_hdd0/tmp/ds5ne.log', buf.write)
        data = buf.getvalue()
    for i in range(0, len(data) - 15, 16):
        n, ev, t, a, b = struct.unpack('>BBHIQ', data[i:i + 16])
        if ev == 0:
            break
        f = dict(a=a, b=b, port=b >> 16 & 0xFF, small=b >> 8 & 0xFF, large=b & 0xFF)
        print('%3d t=%04x %s' % (n, t, EV.get(ev, 'ev%d a=%%(a)08x b=%%(b)016x' % ev) % f))


if __name__ == '__main__':
    main(sys.argv[1])
