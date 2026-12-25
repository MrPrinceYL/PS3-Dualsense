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
 *   +0x40 system read (VSH, on-screen keyboard): the same
 *
 * Shared by the payload and the plugin's loader (offsets!).
 */
#ifndef DS5K_H
#define DS5K_H

#define DS5K_CTX_OFF   0x19F0   /* code must stay below this */
#define DS5K_BIN_SIZE  0x2000   /* Cobra payloads above 8 KB froze the console */
#define DS5K_MAGIC     0x4453354B484F4F4BULL /* "DS5KHOOK" */
#define DS5K_SLOTS     7        /* the PS3 maximum: 7 pads at once */

/* LV2 4.84 CEX */
#define DS5K_K(x)            (0x8000000000000000ULL + (x))
#define DS5K_TOC             DS5K_K(0x34FBB0)
#define DS5K_VTABLE          DS5K_K(0x356EA8)
#define DS5K_VT_READ         0x38
#define DS5K_VT_IOCTL        0x50
#define DS5K_VT_REPORT       0x68
#define DS5K_OPD_READ        DS5K_K(0x319F18)  /* FUN_DF19C */
#define DS5K_VT_READ40       0x40              /* system read (VSH, on-screen keyboard) */
#define DS5K_OPD_READ40      DS5K_K(0x319F00)  /* FUN_DEEB0 */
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
#define DS5K_OPD_HID_SEND    DS5K_K(0x318538)  /* FUN_D08EC(id, buf, len, cb, arg): USB out */

/* ds5p: second payload (USB pairing, cable takeover), 8 KB like ds5k */
#define DS5P_CTX_OFF   0x1DF0   /* after the template; code must stay below DS5P_TPL_OFF */
#define DS5P_TPL_OFF   0x1B80   /* BT HID record template of the DualSense */
#define DS5P_NFIX      36       /* offsetof(struct ds5p_ctx, n_fix), for pstart.S */
#define DS5P_TPL_SIZE  0x26E
#define DS5P_KNOWN     8        /* USB-paired DualSense addresses kept across boots */

/* ds4p: fourth payload, USB pairing of the DualShock 4 (feature 0x12 GET,
 * 0x13 SET: the DualSense's / Move's layout and length). Loaded after ds4k,
 * only over ds5p's pairing patches: it takes over the six pairing-manager
 * sites ds5p branched to its thunks, does the same for the DualSense and the
 * DS4, and passes register and repair of every other pad on to ds5p. Its own
 * record template (ds4_bt_record.bin); paired pads are kept apart from the
 * DualSense's (ds4_paired.bin, address | PID << 48). */
#define DS4P_TPL_OFF   0x1B30   /* code must stay below this */
#define DS4P_CTX_OFF   0x1DA0
#define DS4P_MAGIC     0x4453345041495250ULL /* "DS4PAIRP" */
#define DS4P_REGNEXT   0x100    /* offsetof(struct ds4p_ctx, reg_next), for ds4pstart.S */
#define DS4P_REPNEXT   0x108    /* offsetof(struct ds4p_ctx, repair_next) */

#define DS5P_NAME_OFF  0x10     /* name inside the record template */
#define DS5P_MAGIC     0x445335504149524BULL /* "DS5PAIRK" */

/* USB pairing: the kernel's pairing manager (HID LDD "pairing_manager",
 * FUN_E3584) pairs the PS Move over USB: GET feature 0x04 (device and host
 * BD_ADDR), SET feature 0x05 (host BD_ADDR + random link key, 0x17 bytes),
 * then registers the device for BT (FUN_FB66C). The DualSense uses the same
 * layout as features 0x09 / 0x0A (0x1B bytes). The payload lets 054C:0CE6
 * through the matcher, swaps report ids and length for it, and registers it
 * with its BT HID record (the USB descriptor would replace it otherwise).
 * Every patched word is checked first; all or nothing. */
#define DS5K_PM_MATCH_BNE    DS5K_K(0xE2F5C)   /* bne cr7,0xE2EE8  -> beq cr7,0xE2F1C */
#define DS5K_PM_MATCH_B      DS5K_K(0xE2F60)   /* b 0xE2F1C        -> b match_thunk */
#define DS5K_PM_GETID        DS5K_K(0xE48B4)   /* li r0,4          -> bl getid_thunk */
#define DS5K_PM_SETID        DS5K_K(0xE4AD4)   /* li r0,5          -> bl setid_thunk */
#define DS5K_PM_DONE         DS5K_K(0xE4DD4)   /* b FUN_E3D00      -> b done_thunk (SET status gate) */
#define DS5K_BT_SETREC       DS5K_K(0xEF374)   /* bl FUN_F07F8 (VSH registers a device) -> bl rec_stub */
#define DS5K_PM_REGISTER     DS5K_K(0xE3E28)   /* bl FUN_FB66C     -> bl reg_stub */
#define DS5K_PM_PAIRED       DS5K_K(0xE511C)   /* b 0xE5034 (paired already) -> b repair_thunk */
#define DS5K_PM_TABLE_P      DS5K_K(0x34BEC0)  /* TOC entry: 8 x {u32, s32 id, obj} */
#define DS5K_OPD_HGM_GET     DS5K_K(0x319AC8)  /* FUN_DB5A0(): HID gamepad manager */
#define DS5K_OPD_HGM_DISCONNECT DS5K_K(0x319B28) /* FUN_DB9CC(mgr, id): drop BT link */
#define DS5K_LDD_VTABLE      DS5K_K(0x356E10)  /* HID gamepad LDD class */
#define DS5K_LDD_VT_ATTACH   0x60
#define DS5K_OPD_ATTACH      DS5K_K(0x319AF8)  /* FUN_DB690(ldd, hid_id): new HID gamepad */
#define DS5K_OPD_HID_INFO    DS5K_K(0x318640)  /* FUN_D1280(hid_id, info[56]): VID +14, PID +16 */
#define DS5K_OPD_TIMER       DS5K_K(0x3180E8)  /* FUN_CDABC(usec, opd, arg): one-shot, opd(arg) */
#define DS5K_HGM_REG_CALL    DS5K_K(0xDC04C)   /* bl FUN_D4E9C in FUN_DBF34 */
#define DS5K_HGM_REG_WORD    0x4BFF8E51U
#define DS5K_OPD_HGM_OPEN    DS5K_K(0x3198D0)  /* FUN_D8ED4(dev): open, first one starts reports */
#define DS5K_OPD_HGM_UNREG   DS5K_K(0x319060)  /* FUN_D4E28(ldd, idx): unregister */
#define DS5K_OPD_HGM_SETUP   DS5K_K(0x319BB8)  /* FUN_DBF34(ldd, dev): register (locks) */
#define DS5K_OPD_HGM_REG     DS5K_K(0x319078)  /* FUN_D4E9C(ldd, type, idx, info) */
#define DS5K_HGM_COUNT_P     DS5K_K(0x34BCE8)  /* TOC entry: registered HID gamepads */
#define DS5K_OPD_HID_REF     DS5K_K(0x318628)  /* FUN_D11C4(id) */
#define DS5K_OPD_BT_DROP     DS5K_K(0x31D668)  /* FUN_FCB88(conn, 1): drop BT link */
#define DS5K_USB_BACKEND     DS5K_K(0x356310)  /* vtable of a USB HID transport backend */
#define DEFER_US             20000
#define DEFER_ROUNDS         75                /* 1.5 s at most */
#define IMPORT_US            50000             /* a waking pad connects ~1 s after BT is up */
#define IMPORT_ROUNDS        2400              /* 2 min at most for BT to come up */
#define IMPORT_SETTLE        40                /* then 2 s for VSH to restore its keys */
#define PULSE_GAP_MS         40                /* lightbar steps while charging only */
#define DS5K_OPD_PM_FLAGS    DS5K_K(0x31AD70)  /* FUN_E59BC(vid, pid, f1, f2) */
#define DS5K_OPD_LOCK        DS5K_K(0x304CC0)  /* FUN_135CC(mutex, 0): the kernel's own OPD, not a copy in Cobra */
#define DS5K_OPD_UNLOCK      DS5K_K(0x306160)  /* FUN_1D298(mutex) */
#define DS5K_OPD_BT_KEY      DS5K_K(0x31BF70)  /* FUN_F0708(keys, &addr, cod, key) */
#define DS5K_OPD_BT_NAME     DS5K_K(0x31CFA8)  /* FUN_F8DB0(db, &addr, name, cod) */
#define DS5K_OPD_BT_RECORD   DS5K_K(0x31D080)  /* FUN_F9D24(db, &addr, record) */
#define DS5K_OPD_BT_DEVINFO  DS5K_K(0x31F750)  /* FUN_1107F8(addr, flags, key): link key table flags */
#define DS5K_OPD_BT_GETNAME  DS5K_K(0x31D590)  /* FUN_FC4A8(addr, &cod, name[0x33]): record DB name */
#define DS5K_OPD_BT_SETREC   DS5K_K(0x31BF88)  /* FUN_F07F8(0, k, record, 0, cod): as VSH registers */
#define DS5K_BT_READY_P      DS5K_K(0x34C650)  /* TOC entry: &byte, BT database set up (FUN_F0C98) */
#define DS5K_BT_WAKE         0x4008            /* as FUN_F07F8 for a wake-capable HID record: in the standby event filter */
#define DS5K_BTDB_MUTEX_PP   DS5K_K(0x34CA10)  /* TOC entry: &mutex */
#define DS5K_BTKEYS_P        DS5K_K(0x34CA18)  /* TOC entry: link key store */
#define DS5K_BTTAB_P         DS5K_K(0x34D3E8)  /* TOC entry: link key table, 32 x {u64 addr, u32 flags, key[16], pad} (FUN_1104D8) */
#define DS5K_BT_CONNECTED    0x1000            /* link key table flag: BT link up */
#define DS5K_BTDB_P          DS5K_K(0x34CA20)  /* TOC entry: HID record store */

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
	u8  usb;            /* connected by cable */
	u8  port_tick;
	u8  off;            /* USB, not registered: 1 charge only, 2 waking up */
	u8  led_port;       /* port the LEDs show (sent), resent only on a change */
	u8  plug;           /* status byte 2: 1 headphone, 2 mic, 8 USB data, 0x10 USB power */
	s32 id;             /* HID id: a new connection reusing the object resets the slot */
	u64 bdaddr;         /* BT address, 0 = not resolved */
	u8  out[80];        /* A2 + output report (kept until the next send) */
};

/* event trace, read with peek: what happened to the pads, also while
 * VSH is gone (PS2 emulator); newest at e[(n - 1) % DS5_NTRACE] */
#define DS5_NTRACE 8         /* small: 7 slots fill ds5k */
struct ds5_trace {
	u32 n;
	u32 pad;
	struct { u32 tb; u8 tag, a; u16 b; u64 v; } e[DS5_NTRACE];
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
	u8  pad0[3];
	/* statistics, read with peek */
	u32 n_report, n_conv, n_send, n_read;
	s32 last_send_ret;
	u32 rx_ok;          /* receive buffer enlarged: extended mode allowed */
	u32 pad1;
	u64 wake;           /* OPD set by ds5p: wake(dev) registers a pad that is off */
	struct ds5k_slot slot[DS5K_SLOTS];
	u8  rxbuf[0x60] __attribute__((aligned(16)));
	u8  ioseen[32];     /* ioctl numbers traced since the last new connection */
	struct ds5_trace tr;
	u64 orig_read40;
	u64 opd_read40[3];
};

struct ds5p_ctx {
	u64 magic;
	u64 base;
	u32 pair_ok;        /* USB pairing patches installed */
	u32 n_pair;         /* USB pairings registered */
	s32 last_pair_ret;
	u32 n_takeover;     /* cable handovers: USB pad took the BT pad's registration */
	u32 have_ds5k;      /* ds5k found, handover hook installed */
	u32 n_fix;          /* DualSense BT records put back (boot list, VSH) */
	u64 known[DS5P_KNOWN];   /* in: USB-paired BT addresses, the plugin's file */
	u64 paired[DS5P_KNOWN];  /* out: addresses paired this boot, for that file */
	u32 n_paired;
	u32 defer_left;     /* timer rounds left to learn a USB pad's BT address */
	u64 attach_obj;     /* HID gamepad LDD object of a held-back USB attach */
	u64 wake_dev;       /* pad that registers now (PS button), not charge only */
	u64 opd_attach[3], opd_defer[3], opd_wake[3];
	u64 k;              /* ds5k's context (trace) */
	u64 key_mac;        /* out: last address registered over USB ... */
	u8  key[16];        /* ... and its link key (the PS2 emulator needs it) */
	u64 keyed[DS5P_KNOWN];   /* in: every address whose key the plugin keeps ...
	                          * (after the import: pads paired by cable this boot) */
	u8  ikey[DS5P_KNOWN][16];/* ... and those keys: registered as soon as BT is up,
	                          * before a waking pad connects, and again over VSH's */
	u64 opd_import[3];
	u32 n_import;       /* keys registered from ikey[] */
	u32 import_left;    /* timer rounds left until BT is up (then IMPORT_SETTLE) */
};

/* ds4k: third payload, the DualShock 4 (054C:05C4, 09CC) on the same vtable
 * slots. Loaded after ds5p; it takes over the slots ds5k installed and
 * passes every other device to them. Tunables (enable, divisors, signs,
 * rumble, receive buffer) and the trace are ds5k's. */
#define DS4K_CTX_OFF   0x1800   /* code must stay below this */
#define DS4K_MAGIC     0x4453344B484F4F4BULL /* "DS4KHOOK" */
#define DS4_OUT_USB    32       /* output report 0x05: id + 10 common + 21 */

struct ds4k_ctx {
	u64 magic;
	u64 base;
	u64 k;              /* ds5k's context */
	u64 prev_report, prev_read, prev_ioctl, prev_read40;  /* ds5k's OPDs */
	u64 opd_report[3], opd_read[3], opd_ioctl[3], opd_read40[3];
	u32 n_report, n_conv, n_send, n_read;
	s32 last_send_ret;
	u32 pad0;
	struct ds5k_slot slot[DS5K_SLOTS];
};

struct ds4p_ctx {
	u64 magic;
	u64 base;
	u32 pair_ok;        /* patches installed over ds5p's */
	u32 n_pair;         /* DS4 USB pairings registered */
	s32 last_pair_ret;
	u32 n_fix;          /* DS4 BT records put back */
	u64 known[DS5P_KNOWN];   /* in: DS4s paired by cable (address | PID << 48) */
	u64 paired[DS5P_KNOWN];  /* out: paired this boot, same format */
	u32 n_paired;
	u32 import_left;    /* timer rounds left until BT is up (then IMPORT_SETTLE) */
	u64 keyed[DS5P_KNOWN];   /* addresses paired by cable this boot */
	u64 opd_import[3];
	u64 reg_next;       /* ds5p's register thunk */
	u64 repair_next;    /* ds5p's repair thunk */
	u64 key_mac;        /* out: last DS4 registered over USB (address | PID << 48) ... */
	u8  key[16];        /* ... and its link key (the PS2 emulator needs it) */
	u64 itag[DS5P_KNOWN];    /* in: DS4 keys the plugin keeps (address | PID << 48) ... */
	u8  ikey[DS5P_KNOWN][16];/* ... registered as soon as BT is up, as ds5p's ikey */
	u32 n_import;       /* keys registered from ikey[] */
	u32 n_takeover;     /* DS4 cable handovers */
	u32 have_hand;      /* handover and attach hooks taken over from ds5p */
	u32 defer_left;     /* timer rounds left to learn a USB DS4's BT address */
	u64 attach_obj;     /* HID gamepad LDD object of a held-back USB attach */
	u64 p5;             /* ds5p's context (wake_dev) */
	u64 prev_attach;    /* ds5p's attach OPD */
	u64 opd_hand_next[3];    /* ds5p's handover stub */
	u64 opd_attach[3], opd_defer[3];
};

#define DS5K_EN_EXT     1   /* switch to extended reports, translate them */
#define DS5K_EN_RUMBLE  2
#define DS5K_EN_MOTION  4
#define DS5K_EN_PRESS   8   /* report pressure values */
#define DS5K_EN_LEDS    16  /* player LEDs, lightbar off */
#define DS5K_EN_ALL     31
#endif

#endif
