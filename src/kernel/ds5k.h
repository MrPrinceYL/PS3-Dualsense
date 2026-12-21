/*
 * ds5k - LV2 kernel payload for DualSense / DS4 on the kernel's HID gamepad
 * driver (LV2 4.84 CEX). Loaded once by the VSH plugin through Cobra
 * syscall 8, opcode 0x6CE1; stays resident.
 *
 * It replaces three slots of the HID gamepad device vtable (0x356EA8). Every
 * hook checks VID/PID and passes anything else straight to the original.
 *   +0x68 report in : extended BT report 0x31 -> short report 0x01 the kernel
 *                     understands; keeps motion and battery; sends output
 *                     reports (mode switch, player LEDs, rumble)
 *   +0x50 ioctl     : advertises press / sensor / actuator capability
 *   +0x38 game read : fills pressure and sensor values into the pad data
 *
 * Shared by the payload and the plugin's loader (offsets!).
 */
#ifndef DS5K_H
#define DS5K_H

#define DS5K_CTX_OFF   0x1400   /* code must stay below this */
#define DS5K_BIN_SIZE  0x2000   /* Cobra payloads above 8 KB froze the console */
#define DS5K_MAGIC     0x4453354B484F4F4BULL /* "DS5KHOOK" */
#define DS5K_SLOTS     4

/* LV2 4.84 CEX */
#define DS5K_K(x)            (0x8000000000000000ULL + (x))
#define DS5K_TOC             DS5K_K(0x34FBB0)
#define DS5K_VTABLE          DS5K_K(0x356EA8)
#define DS5K_VT_READ         0x38
#define DS5K_VT_IOCTL        0x50
#define DS5K_VT_REPORT       0x68
#define DS5K_OPD_READ        DS5K_K(0x319F18)  /* FUN_DF19C */
#define DS5K_OPD_IOCTL       DS5K_K(0x319E88)  /* FUN_DDDD8 */
#define DS5K_OPD_REPORT      DS5K_K(0x319A50)  /* FUN_DA7BC */
#define DS5K_OPD_L2CAP_SEND  DS5K_K(0x31F840)  /* FUN_1113EC(bdaddr, 0, chan, buf, len) */
#define DS5K_OPD_BT_LINK     DS5K_K(0x31D170)  /* FUN_FA52C(backend, &link) */
#define DS5K_PADMGR_PP       DS5K_K(0x34B708)  /* TOC entry: &pad manager */
#define DS5K_PADMGR_PORTS    0x38              /* u8 per port: 0x40 | HID device index */
#define DS5K_HGM_PP          DS5K_K(0x34BB60)  /* TOC entry: &HID gamepad manager */
#define DS5K_HIDLIST_PP      DS5K_K(0x34B998)  /* TOC entry: &HID transport list */
/* BT HID receive (FUN_F34DC) reads into a 0x41-byte global: too small for the
 * 78-byte report 0x31. The payload points both TOC entries at its own buffer
 * and raises the three size constants. */
#define DS5K_TOC_RXBUF       DS5K_K(0x34C718)  /* -> 0x40B6C8 */
#define DS5K_TOC_RXBUF1      DS5K_K(0x34C728)  /* -> 0x40B6C9 */
#define DS5K_RXBUF_ORIG      DS5K_K(0x40B6C8)
#define DS5K_RX_LI1          DS5K_K(0xF3570)   /* li r5,0x41 (memset) */
#define DS5K_RX_LI2          DS5K_K(0xF3590)   /* li r7,0x41 (read)   */
#define DS5K_RX_LI3          DS5K_K(0xF3630)   /* li r7,0x41 (read)   */
#define DS5K_RX_SIZE         0x50

#ifndef __ASSEMBLER__
typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;
typedef int s32;
typedef short s16;
typedef unsigned long long u64;
typedef long long s64;

struct ds5k_slot {
	u64 dev;            /* device object, 0 = free */
	u64 last_send_tb;   /* timebase of the last output report */
	u64 init_tb;        /* timebase of the last mode-switch attempt */
	u64 seen_tb;        /* timebase of the last report */
	s16 acc[3];         /* raw accelerometer x, y, z */
	s16 gyro[3];        /* raw gyroscope pitch, yaw, roll */
	u8  ext;            /* extended reports seen */
	u8  seq;            /* output sequence (high nibble of byte 1) */
	u8  l2, r2;         /* analog triggers */
	u8  small, large;   /* rumble requested by the system */
	u8  sent_small, sent_large;
	u8  pending;        /* output report wanted */
	u8  battery;        /* status byte: low nibble level 0..10, high nibble state */
	u8  port;           /* system port 1..7, 0 = none (player LEDs) */
	u8  pad[5];
	u64 bdaddr;         /* BT address, 0 = not resolved */
	u8  out[80];        /* A2 + output report (kept until the next send) */
};

struct ds5k_ctx {
	u64 magic;
	u64 base;
	u64 orig_report, orig_read, orig_ioctl;
	u64 opd_report[3], opd_read[3], opd_ioctl[3];
	/* tunables, may be poked live */
	u32 enable;         /* DS5K_EN_* */
	s32 acc_div;        /* raw accel counts per DS3 unit (8192 / 113) */
	s32 gyro_div;       /* raw gyro counts per DS3 unit */
	u32 sign;           /* bit set = negate: 0 X, 1 Y, 2 Z, 3 G (default 0xB) */
	u8  rumble_small;   /* motor value for the DS3 small motor "on" */
	u8  out_len;        /* unused */
	u8  pad0[2];
	/* statistics, read with peek */
	u32 n_report, n_conv, n_send, n_read;
	s32 last_send_ret;
	u32 rx_ok;          /* receive buffer enlarged: extended mode allowed */
	struct ds5k_slot slot[DS5K_SLOTS];
	u8  rxbuf[0x60] __attribute__((aligned(16)));
};

#define DS5K_EN_EXT     1   /* switch to extended reports, translate them */
#define DS5K_EN_RUMBLE  2
#define DS5K_EN_MOTION  4
#define DS5K_EN_PRESS   8   /* report pressure values */
#define DS5K_EN_LEDS    16  /* player LEDs, lightbar off */
#define DS5K_EN_ALL     31
#endif

#endif
