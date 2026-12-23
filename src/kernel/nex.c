/*
 * nex: DualSense pairing over USB inside the PS2 emulator, as ds5p does it
 * in the XMB. Linked at NEX_BASE into ps2_netemu.self (4.84, patched by
 * ps2_netemu/netemu_patch.py). The emulator runs in its own LPAR with a copy
 * of the LV2 BT/HID stack, without VSH or the plugin.
 *
 * The emulator's pairing manager ("pairing_manager", a copy of LV2's) pairs
 * the PS Move over USB: GET feature 0x04 (device and host BD_ADDR), SET
 * feature 0x05 (host BD_ADDR + random link key), then registers the device
 * for BT (FUN_A4460). The DualSense uses the same layout as features 0x09 /
 * 0x0A. Same patches as ds5p (see ds5k.h, "USB pairing"), at the emulator's
 * addresses, thunks in nexstart.S:
 *
 *   match   FUN_E429C (0xE4480; LV2 FUN_E3584 with the matcher inlined, the
 *           emulator's FUN_E35D0 is an unused copy): 054C:0CE6 / 0DF2 is a
 *           pairing device; its flags (FUN_E0D80), which VSH gives in the XMB
 *   getid   FUN_E2404 (0xE2668): GET feature 0x09 for a DualSense
 *   setid   FUN_E26C4 (0xE27C8): SET feature 0x0A
 *   done    FUN_E2A24 (0xE2C68; LV2 FUN_E4CE8 with the done step inlined, the
 *           emulator's FUN_E28BC is unused): a DualSense that refused the
 *           key is not registered
 *   pair    FUN_E1C20 (0xE1D60, bl FUN_A4460): a DualSense is registered as
 *           patch B registers the pads paired in the XMB at boot (link key
 *           FUN_A75A0, HID record FUN_A7834 with the BT template), and goes
 *           into /dev_hdd0/tmp/ds5pads.bin (the plugin's file, read by patch
 *           E at the next start; the plugin takes the key into the XMB)
 *   repair  FUN_E2D50 (0xE2EB0): already paired with this console: pair
 *           again only if the emulator has no link key for it (it was
 *           paired somewhere else)
 *   boot    FUN_BB6B8 (0xBBB90): the DualSenses registered at boot from
 *           that file, their link key is known
 *
 * Rumble, lightbar and player LEDs, battery (as ds5k in the XMB):
 *
 *   report  HID gamepad report entry (vtable 0x939190+0x68): the system's
 *           rumble request (ioctl 0xB) goes out as output report 0x31 (BT,
 *           L2CAP interrupt channel) or 0x02 (USB); the first one switches
 *           the pad to extended reports. PS button (dev+0x2DC).
 *   rx      FUN_A97C4 (BT HID read): it reads at most 0x41 bytes; a longer
 *           packet (extended report 0x31, 79 bytes) makes FUN_93A68 return
 *           0x80010028 and stay queued, so every read after it failed (why
 *           BT died when the pad switched). That case is read here into a
 *           buffer on the stack and handed on as the short report 0x01 the
 *           HID descriptor describes; the emulator's buffer stays as it is.
 *   ioctl   HID gamepad ioctl (vtable 0x939190+0x50): rumble capability,
 *           battery (ioctl 4, DS3 format)
 *
 * Connection setup and everything else stay as they are.
 *
 * State: NEX_STATE, the last 0x78 bytes of the emulator's .bss, behind
 * Cobra's payload_vars (0x3174478..0x31753E0) and unused by the emulator
 * (its last object ends below 0x3174478, the heap starts at 0x3175480).
 * Log: 16-byte records into /tmp/ds5ne.log (= /dev_hdd0/tmp, the installer
 * creates it), at most LOG_MAX per boot.
 *
 * r2 is the emulator's TOC in every entry; this code never uses it.
 */
typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;
typedef unsigned long long u64;
typedef signed int s32;
typedef signed short s16;
typedef signed long long s64;

typedef long (*fn1)(u64);

typedef long (*fn2)(u64, u64);
typedef long (*fn3)(u64, u64, u64);
typedef long (*fn4)(u64, u64, u64, u64);
typedef long (*fn5)(u64, u64, u64, u64, u64);
#define CALL1(o, a)                ((fn1)(o))((u64)(a))
#define CALL2(o, a, b)             ((fn2)(o))((u64)(a), (u64)(b))
#define CALL3(o, a, b, c)          ((fn3)(o))((u64)(a), (u64)(b), (u64)(c))
#define CALL4(o, a, b, c, d)       ((fn4)(o))((u64)(a), (u64)(b), (u64)(c), (u64)(d))
#define CALL5(o, a, b, c, d, e)    ((fn5)(o))((u64)(a), (u64)(b), (u64)(c), (u64)(d), (u64)(e))

#define B8(p, o)  (*(volatile u8 *)((u64)(p) + (o)))
#define U16(p, o) (*(volatile u16 *)((u64)(p) + (o)))
#define U32(p, o) (*(volatile u32 *)((u64)(p) + (o)))
#define S32(p, o) (*(volatile s32 *)((u64)(p) + (o)))
#define U64(p, o) (*(volatile u64 *)((u64)(p) + (o)))

/* emulator (4.84 ps2_netemu), OPD addresses: {code, emulator TOC} */
#define NE_OPD_REPORT    0x7360A0ULL /* FUN_10D45C(dev, buf, len, flag) */
#define NE_OPD_IOCTL     0x735DB8ULL /* FUN_10A7A4(dev, cmd, a, b, c) */
#define NE_OPD_HID_SEND  0x7314F8ULL /* FUN_DDA78(id, buf, len, cb, arg): USB out */
#define NE_OPD_L2CAP     0x729EF0ULL /* FUN_94EB0(bdaddr, chan, op 2, buf, len) */
#define NE_OPD_BTCONN    0x72A910ULL /* FUN_9E670(backend, &conn) */
#define NE_OPD_ALLOC     0x72D058ULL /* FUN_B9848(size, 4, 0), as FUN_A4460 */
#define NE_HIDLIST_PP    (0x751280ULL - 0x56B8)
#define NE_PADMGR_PP     (0x751280ULL - 0x4FB0) /* &&pad manager (FUN_10B020) */
#define NE_PM_TABLE_P    (0x751280ULL - 0x55D0) /* &pairing table: 8 x {u32, s32 id, obj} (FUN_E429C) */
#define NE_HGM_COUNT_P   (0x751280ULL - 0x5640) /* &registered HID gamepads (FUN_E0578/E05A4) */
#define NE_OPD_REG       0x72FE48ULL /* FUN_CCF88(ldd, type, idx, info): register (LV2 FUN_D4E9C) */
#define NE_OPD_UNREG     0x72FCB0ULL /* FUN_CCB74(ldd, idx): unregister (LV2 FUN_D4E28) */
#define NE_OPD_OPEN      0x735F68ULL /* FUN_10BD04(dev): open, first starts reports (LV2 FUN_D8ED4) */
#define NE_OPD_SETUP     0x7361D8ULL /* FUN_10E9BC(ldd, dev): register, locks (LV2 FUN_DBF34) */
#define NE_OPD_BT_DROP   0x72B720ULL /* FUN_A66E4(dev+0x67, 0): drop the BT link (ioctl 6) */
#define NE_OPD_BT_DISC   0x729DB8ULL /* FUN_93FC0(address, 1): disconnect (FUN_A30D4 with a conn) */
#define NE_OPD_READ38    0x735D58ULL /* FUN_109EA4(dev, buf, size): pad data (vtable +0x38) */
#define NE_OPD_READ40    0x735DD0ULL /* FUN_10B020(dev, buf, size, x): pad data (vtable +0x40) */
#define NEX_OPDS         0x4940ULL   /* patcher: OPDs of nex's entries (struct below) */
#define DEFER_US         20000
#define DEFER_ROUNDS     75          /* 1.5 s at most */
#define PULSE_GAP_MS     40
#define NE_BT_BACKEND_VT 0x937088ULL /* vtable of the BT HID backend */
#define NE_OPD_UFS_OPEN  0x73F298ULL /* (0, path) -> fd */
#define NE_OPD_UFS_READ  0x73F2C8ULL /* (fd, offset, buf, size) -> bytes */
#define NE_OPD_UFS_WRITE 0x73F2B0ULL /* (fd, offset, buf, size) */
#define NE_OPD_UFS_CLOSE 0x73F280ULL /* (fd) */
#define NE_OPD_BT_KEY    0x72B9A8ULL /* FUN_A75A0(-, addr8, key): link key, flag 0x8000 */
#define NE_OPD_PM_FLAGS  0x731BE8ULL /* FUN_E0D80(vid, pid, f1, f2): LV2 FUN_E5B8C (the
                                       * table write, no lock: no other writer here) */
#define NE_OPD_BT_RECORD 0x72B9F0ULL /* FUN_A7834(-, addr8, record, 0, cod): HID record */

/* written by the patcher */
#define NE_PADS_PATH     0x4C20ULL   /* "/tmp/ds5pads.bin" (patch E) */
#define NE_TPL           0x49B0ULL   /* BT HID record of the DualSense (0x26E bytes, patcher NEX_TPL) */
#define TPL_SIZE         0x26E

#define NEX_STATE   0x3175400ULL
#define NKEYED      10
#define NPADS       8                /* records in ds5pads.bin (plugin: DS5P_KNOWN) */
#define REC         0x218            /* record in ds5pads.bin (plugin: NE_REC) */
#define LOG_MAX     200
#define COD         0x002508         /* class of device: gamepad */

/* log events (tools/ds5ne_log.py decodes them) */
#define EV_BOOT     1   /* registered at boot from ds5pads.bin: a = PID, b = address */
#define EV_NEED     2   /* paired with this console already: a = pair again, b = address */
#define EV_PAIR     4   /* registered over USB: a = PID << 16 | key ret << 8 | record ret, b = address */
#define EV_SAVE     5   /* written to ds5pads.bin: a = slot or error, b = address */
#define EV_DEV      6   /* first report of a DualSense: a = usb << 31 | id, b = address */
#define EV_LONG     7   /* long BT packet read here: a = len << 16 | report id << 8, b = address */
#define EV_SEND     8   /* output report: a = return, b = init << 16 | small << 8 | large */
#define EV_IOCTL    9   /* ioctl first seen on a DualSense: a = cmd << 16 | (u16)return */
#define EV_BATT     11  /* battery byte changed: a = usb << 8 | status byte (high nibble state) */
#define EV_HAND     12  /* cable handover: a = usb index << 8 | BT twin index, b = address */
#define EV_CHARGE   13  /* on the cable without BT twin: charge only, a = index */
#define EV_WAKE     14  /* charging pad through FUN_10E9BC: a = 0x71 << 24 | unreg << 16 | count << 8 | index (FF none), b = dev; from nex_handover: a = index, b = address */
#define EV_OFF      15  /* ioctl 6 on the cable: charge only, a = index */
#define EV_REG      16  /* registration (FUN_10E9BC): a = index << 24 | transport << 16 | wake << 8 | DS, b = cable address */
#define EV_TWIN     17  /* BT pad not taken as twin: a = index << 24 | reason, b = its address */
#define EV_PSWAKE   18  /* charging pad registers: a = PS button << 8 | BT twin seen */
#define EV_VMC      20  /* PS menu "Assign Slots": a = slot << 24 | card index (FF remove) << 16 | (u16)return */

struct state {
	u32 log_off;
	u16 log_n;
	u8 nkeyed, pad;
	u64 ctx;                         /* struct ctx (heap, nex_prealloc) */
	u64 keyed[NKEYED];               /* addresses whose link key the emulator has */
	u64 usb_mac, usb_tb;             /* last address nex_need_key saw, and when */
	u64 vmc;                         /* struct vmc (PS menu "Assign Slots", heap) */
};

#define ST ((volatile struct state *)NEX_STATE)

static inline u64 timebase(void)
{
	u64 tb;
	__asm__ volatile("mftb %0" : "=r"(tb));
	return tb;
}

static void zero(volatile u8 *d, int n)
{
	while (n-- > 0)
		*d++ = 0;
}

static void nex_prealloc(void);
static int bt_active(u64 mac);
static u64 usb_bdaddr(s32 id);
static void nex_wake(u64 dev, int ps);
static u64 cable_mac(s32 id);

static void nex_log(u32 ev, u32 a, u64 b)
{
	volatile struct state *st = ST;
	u8 r[16] __attribute__((aligned(8)));
	u8 path[16] __attribute__((aligned(8)));
	volatile u8 *p = r;
	u32 t = (u32)timebase();
	long fd;
	int i;

	if (st->log_n >= LOG_MAX)
		return;
	U64(path, 0) = 0x2F746D702F647335ULL;   /* "/tmp/ds5" (no .rodata) */
	U64(path, 8) = 0x6E652E6C6F670000ULL;   /* "ne.log\0\0" */
	p[0] = (u8)st->log_n; p[1] = (u8)ev; p[2] = (u8)(t >> 24); p[3] = (u8)(t >> 16);
	for (i = 0; i < 4; i++)
		p[4 + i] = (u8)(a >> (24 - 8 * i));
	for (i = 0; i < 8; i++)
		p[8 + i] = (u8)(b >> (56 - 8 * i));
	fd = CALL2(NE_OPD_UFS_OPEN, 0, (u64)path);
	if (fd < 0)
		return;
	CALL4(NE_OPD_UFS_WRITE, fd, st->log_off, (u64)r, 16);
	CALL2(NE_OPD_UFS_CLOSE, fd, 0);
	st->log_off += 16;
	st->log_n++;
}

static int is_ds(u16 pid)
{
	return pid == 0x0CE6 || pid == 0x0DF2;
}

/* address as the BT database keys it (8 bytes; ds5p mac_key, plugin NE_REC) */
static void mac_key(u64 mac, volatile u8 *k)
{
	k[0] = 0;
	k[1] = (u8)(mac >> 16); k[2] = (u8)(mac >> 8); k[3] = (u8)mac;
	k[4] = (u8)(mac >> 24); k[5] = 0;
	k[6] = (u8)(mac >> 40); k[7] = (u8)(mac >> 32);
}

static u64 key_mac(const volatile u8 *k)
{
	return ((u64)k[6] << 40) | ((u64)k[7] << 32) | ((u64)k[4] << 24) |
	       ((u64)k[1] << 16) | ((u64)k[2] << 8) | k[3];
}

static int keyed(u64 mac)
{
	volatile struct state *st = ST;
	int i;

	for (i = 0; i < st->nkeyed && i < NKEYED; i++)
		if (st->keyed[i] == mac)
			return 1;
	return 0;
}

static void add_keyed(u64 mac)
{
	volatile struct state *st = ST;

	if (mac && !keyed(mac) && st->nkeyed < NKEYED)
		st->keyed[st->nkeyed++] = mac;
}

/* matcher: a DualSense on USB. FUN_E1C20 registers a paired device only
 * once VSH has given flags for its VID/PID (FUN_E0CA8); in the emulator no
 * VSH does. Same flags as ds5p gives in the XMB (as the Move). */
void nex_flags(u64 pid)
{
	CALL4(NE_OPD_PM_FLAGS, 0x054C, pid, 1, 1);
}

/* FUN_BB6B8 (patch B), before FUN_A7834(db, addr, rec, 0, cod): addr = 8
 * bytes (mac_key), rec = HID record (+2 VID, +4 PID) */
void nex_boot(const u8 *addr, const u8 *rec)
{
	u64 mac;

	if (U16(rec, 2) != 0x054C || !is_ds(U16(rec, 4)))
		return;
	nex_prealloc();
	mac = key_mac(addr);           /* logged only: on the cable a pad is paired
	                                * again, as a DS3, so a stale key heals */
	nex_log(EV_BOOT, U16(rec, 4), mac);
}

/* FUN_E2D50: paired with this console already. Pair again only if the
 * emulator lacks its link key. obj+0x48: the pad's address. */
long nex_need_key(u64 obj)
{
	u64 mac = 0;
	int i, need;

	for (i = 0; i < 6; i++)
		mac = (mac << 8) | B8(obj, 0x48 + i);
	if (!mac)
		return 0;
	ST->usb_mac = mac;
	ST->usb_tb = timebase();
	need = !keyed(mac) && !bt_active(mac);
	nex_log(EV_NEED, (u32)need, mac);
	return need;
}

/* SET feature 0x0A of the pairing manager (FUN_E27AC): the emulator clears
 * the link key (memset at 0xE2824) and sends it, so its pairings had the
 * key 0 (after a reboot such a pad did not connect, and the XMB got no key).
 * A DualSense gets a random key, as LV2's pairing gives it; the others keep
 * the emulator's. From key_stub: k = obj + 0xA0, 16 bytes. */
void nex_keygen(u8 *k, u64 obj)
{
	volatile u8 *p = k;
	u64 z = 0, mac = 0, tb;
	int i, j;

	if (!is_ds(U16(obj, 0x12))) {
		for (i = 0; i < 16; i++)
			p[i] = 0;
		return;
	}
	for (i = 0; i < 6; i++)
		mac = (mac << 8) | B8(obj, 0x48 + i);
	for (i = 0; i < 16; i += 8) {
		tb = timebase();
		for (j = (int)(tb & 255); j; j--)          /* timing jitter between reads */
			__asm__ volatile("" ::: "memory");
		z ^= tb ^ (timebase() << 32) ^ (mac << 8) ^ obj ^ (u64)ST->log_off << 48;
		z += 0x9E3779B97F4A7C15ULL;
		tb = z;
		tb = (tb ^ (tb >> 30)) * 0xBF58476D1CE4E5B9ULL;
		tb = (tb ^ (tb >> 27)) * 0x94D049BB133111EBULL;
		tb ^= tb >> 31;
		for (j = 0; j < 8; j++)
			p[i + j] = (u8)(tb >> (8 * j));
	}
}

/* ds5pads.bin (the plugin keeps NPADS records, empty ones zero): the record
 * of this pad replaced, or a free one taken. Header from a small buffer, SDP
 * record straight from the template (pairing thread: little stack). */
static void save(u64 mac, u16 pid, const volatile u8 *key)
{
	u8 r[0x28] __attribute__((aligned(8)));
	u8 o[8] __attribute__((aligned(8)));
	volatile u8 *p = r;
	const volatile u8 *tpl = (const volatile u8 *)NE_TPL;
	u16 sdp = (u16)((tpl[0x76] << 8) | tpl[0x77]);
	long fd, n, w;
	int i, slot = NPADS;

	if (sdp > REC - 0x22 || 0x78 + sdp > TPL_SIZE) {
		nex_log(EV_SAVE, 0xFFFFFFFE, mac);
		return;
	}
	zero(r, sizeof r);
	mac_key(mac, p);
	p[8] = 0x05; p[9] = 0x4C; p[10] = (u8)(pid >> 8); p[11] = (u8)pid;
	p[12] = 0x40;                        /* as the plugin writes them */
	for (i = 0; i < 16; i++)
		p[0x10 + i] = key[i];
	p[0x20] = (u8)(sdp >> 8); p[0x21] = (u8)sdp;
	fd = CALL2(NE_OPD_UFS_OPEN, 0, NE_PADS_PATH);
	if (fd < 0) {
		nex_log(EV_SAVE, (u32)fd, mac);
		return;
	}
	for (i = 0; i < NPADS; i++) {
		n = CALL4(NE_OPD_UFS_READ, fd, (u64)i * REC, (u64)o, 8);
		if (n < 8 || key_mac(o) == mac || !key_mac(o)) {
			slot = i;
			break;
		}
	}
	if (slot == NPADS)
		slot = NPADS - 1;                /* full: the last one goes */
	/* every record has the same template: the rest of the slot matches */
	w = CALL4(NE_OPD_UFS_WRITE, fd, (u64)slot * REC, (u64)r, 0x22);
	if (w >= 0)
		w = CALL4(NE_OPD_UFS_WRITE, fd, (u64)slot * REC + 0x22, NE_TPL + 0x78, sdp);
	CALL2(NE_OPD_UFS_CLOSE, fd, 0);
	nex_log(EV_SAVE, w < 0 ? (u32)w : (u32)slot, mac);
}

/* FUN_E1C20, in place of FUN_A4460 for a DualSense: addr = 6 bytes (high
 * first), key = 16 bytes. Registered as patch B registers the pads of
 * ds5pads.bin at boot. */
long nex_pair(const u8 *addr, const u8 *key, u64 pid)
{
	const volatile u8 *a = addr;
	u8 k[8] __attribute__((aligned(8)));
	u64 mac;
	long r, r2;

	if (!addr || !key)
		return (s32)0x80010002;
	nex_prealloc();
	mac = ((u64)a[0] << 40) | ((u64)a[1] << 32) | ((u64)a[2] << 24) |
	      ((u64)a[3] << 16) | ((u64)a[4] << 8) | a[5];
	mac_key(mac, k);
	/* as patch B (FUN_BB6B8): database TOC-0x5D20, which FUN_A4460's
	 * mutex does not guard; FUN_95AEC takes its own lock */
	r = CALL3(NE_OPD_BT_KEY, 0, (u64)k, (u64)key);
	r2 = CALL5(NE_OPD_BT_RECORD, 0, (u64)k, NE_TPL, 0, COD);
	nex_log(EV_PAIR, (u32)((u16)pid << 16 | (u8)r << 8 | (u8)r2), mac);
	add_keyed(mac);
	save(mac, (u16)pid, key);
	return 0;
}

/* ---- rumble, LEDs, battery ------------------------------------------- */

/* device object: as LV2 up to 0xC8, 0x18 lower above (FUN_10A7A4 ioctl 0xB
 * stores the motors at +0x33F and sets +0x2F8, the emulator's own sender
 * FUN_107FC0 checks +0x2FA first) */
#define DEV_IDX       0x14
#define DEV_UNREG     0x54   /* 1: not registered (FUN_10E9BC), detach skips unregister */
#define DEV_NEWDATA   0xD1   /* FUN_10D45C sets it after a new state */
#define DEV_ID        0x18
#define DEV_VID       0x2A
#define DEV_PID       0x2C
#define DEV_CAP68     0x6B
#define DEV_CAP70     0x70
#define DEV_STATE     0xB0
#define DEV_RAW       0xC0
#define DEV_RAWLEN    0xC8
#define DEV_PSFLAG    0x2DC
#define DEV_RUMBLE    0x2F8
#define DEV_RUMBLE_OK 0x2F9
#define DEV_KOUT_OK   0x2FA
#define DEV_MOTORS    0x33F

#define TB_PER_MS     79800ULL
#define SEND_GAP_MS   10
#define INIT_GAP_MS   1000
#define EXT_MS        1000            /* a converted report within this: extended mode */
#define OUT_LEN       78
#define RUMBLE_SMALL  0xC0
#define NSLOT         4
#define NBD           4
#define LONG_MAX_BUF  0x80
#define LOG_SENDS   8   /* first output reports only (charging sends every 40 ms) */

struct slot {
	u64 dev, bdaddr, last_send_tb, init_tb;
	s32 id;
	u8 usb, ext, pending, port, led_port, small, large, sent_small, sent_large;
	u8 battery, seq, port_tick, logged, logged_batt, off, l2, r2, tried, pad[7];
	u64 plug_tb;
	s16 acc[3], gyro[3];
};

struct bdinfo {                      /* from the read hook, by BT address */
	u64 bd, ext_tb;
	u8 battery, l2, r2, pad[5];
	s16 acc[3], gyro[3];
};

struct ctx {
	struct slot slot[NSLOT];
	struct bdinfo bd[NBD];
	u32 n_long, n_send, n_batt, pad;
	u64 wake_dev;
	u8 ioseen[32];
};

static inline s16 le16(const volatile u8 *p)
{
	return (s16)(p[0] | (p[1] << 8));
}

static inline void sync(void)
{
	__asm__ volatile("sync" ::: "memory");
}

/* allocated only where the emulator allocates itself (BT database setup,
 * pairing): never in the report, read or ioctl path */
static __attribute__((noinline)) struct ctx *ctx_get(int create)
{
	volatile struct state *st = ST;
	u64 p = st->ctx;

	if (!p && create) {
		p = (u64)CALL3(NE_OPD_ALLOC, sizeof(struct ctx), 4, 0);
		if (!p)
			return 0;
		zero((volatile u8 *)p, sizeof(struct ctx));
		sync();
		st->ctx = p;
	}
	return (struct ctx *)p;
}

static void nex_prealloc(void)
{
	ctx_get(1);
}

static int dev_ds(u64 dev)
{
	return U16(dev, DEV_VID) == 0x054C && is_ds(U16(dev, DEV_PID));
}

static __attribute__((noinline)) struct slot *slot_of(struct ctx *c, u64 dev)
{
	struct slot *s, *free = 0;
	int i;

	for (i = 0; i < NSLOT; i++) {
		s = &c->slot[i];
		if (s->dev == dev && s->id == S32(dev, DEV_ID))
			return s;
		if (s->dev == dev || (!s->dev && !free))
			free = s;
	}
	if (!free)
		free = &c->slot[0];
	zero((volatile u8 *)free, sizeof *free);
	free->dev = dev;
	free->id = S32(dev, DEV_ID);
	return free;
}

static __attribute__((noinline)) struct bdinfo *bd_of(struct ctx *c, u64 bd, int create)
{
	int i;

	for (i = 0; i < NBD; i++)
		if (c->bd[i].bd == bd)
			return &c->bd[i];
	if (!create)
		return 0;
	for (i = 0; i < NBD; i++)
		if (!c->bd[i].bd || timebase() - c->bd[i].ext_tb > 60000 * TB_PER_MS) {
			zero((volatile u8 *)&c->bd[i], sizeof c->bd[i]);
			c->bd[i].bd = bd;
			return &c->bd[i];
		}
	return 0;
}

/* a DualSense with this address reports over BT (extended reports, which
 * only the read hook sees) */
static int bt_active(u64 mac)
{
	struct ctx *c = ctx_get(0);
	struct bdinfo *bi = c && mac ? bd_of(c, mac, 0) : 0;

	return bi && timebase() - bi->ext_tb < 500 * TB_PER_MS;
}

/* HID transport of a device id: the list walked without its locks (the
 * report path may hold them), layout as LV2 (ds5k hid_transport) */
static __attribute__((noinline)) u64 transport(s32 id)
{
	u64 o, b, e, ent, lb, le, t;

	o = U64(U64(NE_HIDLIST_PP, 0), 0);
	if (!o)
		return 0;
	b = U64(o, 0x20);
	e = U64(o, 0x28);
	for (; b && b < e; b += 8) {
		ent = U64(b, 0);
		lb = U64(ent, 0x38);
		le = U64(ent, 0x40);
		for (; lb && lb < le; lb += 8) {
			t = U64(U64(lb, 0), 0x10);
			if (t && S32(t, 0xD0) == id)
				return t;
		}
	}
	return 0;
}

/* BT address: transport -> backend (BT only) -> link (ds5k resolve_bdaddr) */
static __attribute__((noinline)) u64 bdaddr_of(s32 id)
{
	u64 t = transport(id), be, conn = 0;

	if (!t || !U64(t, 0xC0))
		return 0;
	be = U64(U64(t, 0xC0), 0x40);
	if (!be || U64(be, 0) != NE_BT_BACKEND_VT ||
	    CALL2(NE_OPD_BTCONN, be, (u64)&conn) || !conn)
		return 0;
	conn = U64(conn, 8);
	if (!conn)
		return 0;
	return ((u64)U16(conn, 0xE) << 32) | ((u64)B8(conn, 0xC) << 24) |
	       (U32(conn, 8) & 0xFFFFFFU);
}

static u32 crc32(u32 crc, const volatile u8 *p, int n)
{
	int k;

	while (n--) {
		crc ^= *p++;
		for (k = 0; k < 8; k++)
			crc = (crc >> 1) ^ (0xEDB88320U & (0U - (crc & 1)));
	}
	return crc;
}

static __attribute__((noinline)) u8 player_leds(int port)
{
	if (port == 1) return 0x04;
	if (port == 2) return 0x0A;
	if (port == 3) return 0x15;
	if (port == 4) return 0x1B;
	if (port == 5) return 0x1F;
	if (port == 6) return 0x0E;
	if (port == 7) return 0x11;
	return 0;
}

static __attribute__((noinline)) u32 lightbar_rgb(int port)
{
	if (port == 1) return 0x0000FF;
	if (port == 2) return 0xFF0000;
	if (port == 3) return 0x00FF00;
	if (port == 4) return 0xFF00FF;
	if (port == 5) return 0xFF8000;
	if (port == 6) return 0x00FFFF;
	if (port == 7) return 0xFFFFFF;
	return 0;
}

/* output report 0x31 (BT) / 0x02 (USB): ds5k's send_output */
static __attribute__((noinline)) void send_output(struct ctx *c, struct slot *s, u64 dev, int init)
{
	u8 out[OUT_LEN + 2] __attribute__((aligned(8)));
	volatile u8 *b = out, *o = out + 1, *m;
	u32 crc, rgb;
	long r;
	int i, leds = init || s->port != s->led_port || s->off;

	for (i = 0; i < OUT_LEN + 2; i++)
		b[i] = 0;
	if (s->usb) {
		o = b;
		o[0] = 0x02;
		m = o + 1;
	} else {
		o[0] = 0x31;
		o[1] = (u8)(s->seq << 4);
		o[2] = 0x10;
		s->seq = (u8)((s->seq + 1) & 15);
		m = o + 3;
	}
	m[0] = 0x03;                         /* compatible vibration */
	m[2] = s->small ? RUMBLE_SMALL : 0;  /* right: high frequency */
	m[3] = s->large;                     /* left: low frequency */
	if (leds) {
		m[1] = 0x14;                     /* lightbar, player indicator */
		m[43] = player_leds(s->port);
		rgb = lightbar_rgb(s->port);
		if (s->off) {                    /* orange, ~2 s breathing */
			u32 ph = (u32)(timebase() / (TB_PER_MS * 8)) & 255;
			u32 v = ph < 128 ? ph * 2 : (255 - ph) * 2;
			rgb = v << 16 | (v * 3 / 10) << 8;
		}
		m[44] = (u8)(rgb >> 16);
		m[45] = (u8)(rgb >> 8);
		m[46] = (u8)rgb;
		if (init) {
			m[38] = 0x02;                /* lightbar setup control */
			m[41] = 0x02;                /* light out (end pairing animation) */
		}
	}
	if (s->usb) {
		sync();
		r = CALL5(NE_OPD_HID_SEND, S32(dev, DEV_ID), (u64)out, 48, 0, 0);
	} else {
		b[0] = 0xA2;                     /* BT HID header: DATA | OUTPUT */
		crc = ~crc32(0xFFFFFFFFU, b, OUT_LEN - 3);
		o[OUT_LEN - 4] = (u8)crc;
		o[OUT_LEN - 3] = (u8)(crc >> 8);
		o[OUT_LEN - 2] = (u8)(crc >> 16);
		o[OUT_LEN - 1] = (u8)(crc >> 24);
		sync();
		if (!s->bdaddr)
			s->bdaddr = bdaddr_of(S32(dev, DEV_ID));
		r = s->bdaddr ? CALL5(NE_OPD_L2CAP, s->bdaddr, 0, 2, (u64)out, OUT_LEN + 1) : -1;
	}
	if (c->n_send++ < LOG_SENDS)
		nex_log(EV_SEND, (u32)r, (u64)init << 16 | (u64)s->small << 8 | s->large);
	s->last_send_tb = timebase();
	s->sent_small = s->small;
	s->sent_large = s->large;
	s->pending = r < 0;
	if (leds && r >= 0)
		s->led_port = s->port;
}

/* system port (1..7) the pad manager gave this pad, as ds5k's port_of:
 * its table (FUN_CE654: pad manager +0x38, a byte per port) holds
 * 0x40 | HID gamepad index (dev+0x14, FUN_CC6D0); 0 = none. Follows the
 * port assignment of the emulator's menu. */
static void update_port(struct slot *s, u64 dev)
{
	u64 pm = U64(U64(NE_PADMGR_PP, 0), 0);
	u8 i = B8(dev, DEV_IDX), port = 0;
	int k;

	for (k = 0; pm && k < 7; k++)
		if (B8(pm, 0x38 + k) == (u8)(0x40 | i)) {
			port = (u8)(k + 1);
			break;
		}
	if (port != s->port) {
		s->port = port;
		s->pending = 1;
	}
}

static long pass(u64 dev, u64 buf, u64 len, u64 flag)
{
	long r = CALL4(NE_OPD_REPORT, dev, buf, len, flag);
	u64 st = U64(dev, DEV_STATE);

	if (st)                              /* PS button: button 13 */
		B8(dev, DEV_PSFLAG) = (U32(st, 0) & 0x1000) ? 1 : 0;
	B8(dev, DEV_NEWDATA) = 1;            /* motion alone leaves the state equal */
	return r;
}

/* HID gamepad report entry (vtable): after the read hook a DualSense over
 * BT always reports the short 0x01 here */
long nex_report(u64 dev, u64 buf, u64 len, u64 flag)
{
	struct ctx *c;
	struct slot *s;
	struct bdinfo *bi;
	u64 now;
	int ext;

	if (flag || !buf || len < 10 || !dev_ds(dev) || !(c = ctx_get(0)))
		return pass(dev, buf, len, flag);
	s = slot_of(c, dev);
	now = timebase();
	if (B8(dev, DEV_RUMBLE)) {           /* ioctl 0xB stored a request */
		B8(dev, DEV_RUMBLE) = 0;
		s->small = B8(dev, DEV_MOTORS);
		s->large = B8(dev, DEV_MOTORS + 1);
		if (s->small != s->sent_small || s->large != s->sent_large)
			s->pending = 1;
	}
	B8(dev, DEV_KOUT_OK) = 0;            /* not the emulator's Move format */

	update_port(s, dev);
	if (B8(buf, 0) == 0x01 && len >= 64) {          /* USB report */
		volatile u8 *e = (volatile u8 *)buf + 1;
		if (!s->usb) {
			s->usb = 1;
			s->pending = 1;
		}
		if (!s->bdaddr)
			s->bdaddr = cable_mac(S32(dev, DEV_ID));
		s->battery = e[52];
		s->l2 = e[4];
		s->r2 = e[5];
		s->gyro[0] = le16(e + 15); s->gyro[1] = le16(e + 17); s->gyro[2] = le16(e + 19);
		s->acc[0] = le16(e + 21); s->acc[1] = le16(e + 23); s->acc[2] = le16(e + 25);
	} else if (!s->bdaddr) {
		s->bdaddr = bdaddr_of(S32(dev, DEV_ID));
	}
	if (s->battery != s->logged_batt && c->n_batt < 30) {
		c->n_batt++;
		s->logged_batt = s->battery;
		nex_log(EV_BATT, (u32)s->usb << 8 | s->battery, s->bdaddr);
	}
	if (!s->logged) {
		s->logged = 1;
		nex_log(EV_DEV, (u32)s->usb << 31 | (u32)s->id, s->bdaddr);
	}
	if (s->usb) {
		/* off (PS menu, or plugged in while off): charge only, the lightbar
		 * pulses orange like a DualSense on a charger; the PS button
		 * registers the pad (nex_wake), as ds5k/ds5p in the XMB */
		if (B8(dev, DEV_UNREG)) {
			int ps = B8(buf, 10) & 1, twin;
			if (!s->off) {
				s->off = 1;
				s->port = 0;
				s->tried = 0;
				s->plug_tb = now;
			}
			/* ds5p holds the attach back until the pairing manager read
			 * the pad's address (DEFER_ROUNDS), then hands a BT twin's
			 * port over. The emulator's timers are stubs (FUN_B8D90..
			 * B8DC8 return 0, nothing fires): its registration runs from
			 * here instead, as the emulator runs it from a transfer
			 * completion (FUN_10CC90 -> FUN_108858 -> FUN_10E9BC). */
			twin = !s->tried && s->bdaddr && bt_active(s->bdaddr);
			if (s->off == 1 && (ps || twin)) {
				s->tried = 1;
				s->off = 2;
				nex_log(EV_PSWAKE, (u32)ps << 8 | (u32)twin, s->bdaddr);
				nex_wake(dev, ps);
				if (B8(dev, DEV_UNREG))
					s->off = 1;          /* still charging: PS button again */
			} else if (now - s->plug_tb > DEFER_ROUNDS * DEFER_US / 1000 * TB_PER_MS &&
				   now - s->last_send_tb > PULSE_GAP_MS * TB_PER_MS) {
				/* charging: orange, after ds5p's attach delay */
				send_output(c, s, dev, !s->ext);
				s->ext = 1;
			}
			/* still through the emulator: it queues the next read */
			return CALL4(NE_OPD_REPORT, dev, buf, len, flag);
		}
		if (s->off) {
			s->off = 0;
			s->pending = 1;
		}
		if (s->pending && now - s->last_send_tb > SEND_GAP_MS * TB_PER_MS) {
			send_output(c, s, dev, !s->ext);
			if (!s->pending)
				s->ext = 1;
		}
		return pass(dev, buf, len, flag);
	}
	bi = s->bdaddr ? bd_of(c, s->bdaddr, 0) : 0;
	ext = bi && now - bi->ext_tb < EXT_MS * TB_PER_MS;
	if (ext) {                           /* converted extended report */
		int k;
		s->ext = 1;
		s->battery = bi->battery;
		s->l2 = bi->l2;
		s->r2 = bi->r2;
		for (k = 0; k < 3; k++) {
			s->acc[k] = bi->acc[k];
			s->gyro[k] = bi->gyro[k];
		}
		if (s->pending && now - s->last_send_tb > SEND_GAP_MS * TB_PER_MS)
			send_output(c, s, dev, 0);
	} else if (s->ext || !s->init_tb || now - s->init_tb > INIT_GAP_MS * TB_PER_MS) {
		/* short reports: (re)connected or not switched yet */
		s->ext = 0;
		s->init_tb = now;
		send_output(c, s, dev, 1);
	}
	return pass(dev, buf, len, flag);
}

/* FUN_A97C4(conn, dst, &len, drain), replaced (rx_stub). The original
 * reads at most 0x41 bytes; FUN_93A68 takes a longer packet's 2-byte length
 * off the queue and returns 0x80010028 with the rest left there, so every
 * read after it took payload bytes for a length and returned 0: BT input
 * died once the pad sent its extended report. This reads as the original
 * does (same channel, same result: report from its id, length, 0), with
 * room for the 79 bytes of report 0x31, which goes on as the short 0x01. */
long nex_rx(u64 conn, u64 dst, u64 plen, u64 drain)
{
	u8 big[LONG_MAX_BUF] __attribute__((aligned(8)));
	volatile u8 *p = big, *d = (volatile u8 *)dst, *e;
	struct ctx *c;
	struct bdinfo *bi;
	u64 a, bd;
	long n, m;
	int k;

	if (!dst || !plen || !U16(plen, 0) || !(a = U64(conn, 8)))
		return (s32)0x80010002;
	bd = ((u64)U16(a, 0xE) << 32) | ((u64)B8(a, 0xC) << 24) | (U32(a, 8) & 0xFFFFFFU);
	n = CALL5(NE_OPD_L2CAP, bd, 1, 2, (u64)big, LONG_MAX_BUF);
	if (n < 0) {
		U16(plen, 0) = 0;
		return n;
	}
	for (k = 0; drain && n > 0 && k < 16; k++) {   /* the newest one */
		m = CALL5(NE_OPD_L2CAP, bd, 1, 2, (u64)big, LONG_MAX_BUF);
		if (m <= 0)
			break;
		n = m;
	}
	if (n < 2) {
		U16(plen, 0) = 0;
		return 0;
	}
	if (p[1] == 0x31 && n >= 1 + 78) {
		e = p + 3;                       /* USB report 0x01 layout from here */
		d[0] = 0x01;
		d[1] = e[0]; d[2] = e[1]; d[3] = e[2]; d[4] = e[3];
		d[5] = e[7]; d[6] = e[8];
		d[7] = (u8)((e[9] & 3) | (e[6] << 2));
		d[8] = e[4]; d[9] = e[5];
		U16(plen, 0) = 10;
		c = ctx_get(0);
		if (c) {
			if ((c->n_long++ & 1023) == 0)
				nex_log(EV_LONG, (u32)n << 16 | 0x3100, bd);
			bi = bd_of(c, bd, 1);
			if (bi) {
				bi->ext_tb = timebase();
				bi->battery = e[52];
				bi->l2 = e[4];
				bi->r2 = e[5];
				bi->gyro[0] = le16(e + 15); bi->gyro[1] = le16(e + 17); bi->gyro[2] = le16(e + 19);
				bi->acc[0] = le16(e + 21); bi->acc[1] = le16(e + 23); bi->acc[2] = le16(e + 25);
			}
		}
		return 0;
	}
	if (n > 0x41)                        /* the original's largest */
		n = 0x41;
	for (k = 1; k < n; k++)
		d[k - 1] = p[k];
	U16(plen, 0) = (u16)(n - 1);
	return 0;
}

/* HID gamepad ioctl (vtable): rumble capability, battery */
long nex_ioctl(u64 dev, u64 cmd, u64 a, u64 b, u64 cc)
{
	struct ctx *c;
	struct slot *s = 0;
	long r;
	int i;

	if (!dev_ds(dev))
		return CALL5(NE_OPD_IOCTL, dev, cmd, a, b, cc);
	B8(dev, DEV_CAP68) = (u8)(B8(dev, DEV_CAP68) | 0x30);
	B8(dev, DEV_CAP70) = (u8)(B8(dev, DEV_CAP70) | 0x0B);   /* pressure, motion, rumble */
	B8(dev, DEV_RUMBLE_OK) = 1;
	B8(dev, DEV_KOUT_OK) = 0;
	c = ctx_get(0);
	if (c)
		for (i = 0; i < NSLOT; i++)
			if (c->slot[i].dev == dev && c->slot[i].id == S32(dev, DEV_ID))
				s = &c->slot[i];
	/* "Turn Off the Controller" (ioctl 6) on the cable: the emulator only
	 * drops BT links. As a DS3 on USB (ds5k): leave the system, keep
	 * charging, the PS button comes back. */
	if ((u8)cmd == 6 && B8(dev, 0x20) == 1) {
		u64 ldd = U64(dev, 8);
		int i = B8(dev, DEV_IDX);
		volatile u32 *cnt = (volatile u32 *)U64(NE_HGM_COUNT_P, 0);
		if (!s || B8(dev, DEV_UNREG) || !U64(U64(ldd, 0x70), 8 * i))
			return -1;
		CALL2(NE_OPD_UNREG, ldd, (u64)i);
		B8(dev, DEV_UNREG) = 1;          /* its detach: nothing to unregister */
		if (*cnt)
			(*cnt)--;
		CALL1(NE_OPD_OPEN, dev);         /* the emulator closes it: keep the reports */
		nex_log(EV_OFF, (u32)i, s->bdaddr);
		return 0;
	}
	if ((u8)cmd == 4 && a && b == 1) {   /* battery, one byte, DS3 format */
		u8 st, lv, v = 0;
		if (s && !(s->usb | s->ext))     /* no long report (status byte) yet: */
			s = 0;                   /* no answer, as ds5k */
		if (s) {
			st = s->battery >> 4;
			lv = s->battery & 0xF;
			v = st == 2 ? 0xEF : st == 1 ? 0xEE :
			    lv == 0 ? 1 : lv <= 2 ? 2 : lv <= 4 ? 3 : lv <= 7 ? 4 : 5;
		}
		B8(a, 0) = v;
		r = s ? 0 : -1;
	} else {
		r = CALL5(NE_OPD_IOCTL, dev, cmd, a, b, cc);
		/* device info (ioctl 2): flag 0x800, as ds5k: "Turn Off the
		 * Controller" and "Controller Settings" in the PS button menu */
		if ((u8)cmd == 2 && a && b == 0x15 && r == 0)
			B8(a, 0x13) = (u8)(B8(a, 0x13) | 0x08);
	}
	if (c && !(c->ioseen[(u8)cmd >> 3] & (1 << (cmd & 7)))) {
		c->ioseen[(u8)cmd >> 3] |= (u8)(1 << (cmd & 7));
		nex_log(EV_IOCTL, (u32)(u8)cmd << 16 | (u16)r, 0);
	}
	return r;
}

/* ---- cable: handover, charge only, wake (ds5p in the XMB) ------------- */

/* BT address of a DualSense on USB, as the pairing manager read it (feature
 * 0x09); its HID id differs from the gamepad's, both share the transport */
static __attribute__((noinline)) u64 usb_bdaddr(s32 id)
{
	u64 t = transport(id), tbl = U64(NE_PM_TABLE_P, 0), o, mac = 0;
	int i, k;

	if (!t || !tbl)
		return 0;
	for (i = 0; i < 8; i++) {
		o = U64(tbl, 16 * i + 8);
		if (!o || B8(o, 8) != 0 || !is_ds(U16(o, 0x12)))
			continue;
		if (U64(transport(S32(o, 0xC)), 0xC0) != U64(t, 0xC0))
			continue;
		for (k = 0; k < 6; k++)
			mac = (mac << 8) | B8(o, 0x48 + k);
		return mac;
	}
	return 0;
}

/* BT address of the DualSense on the cable: the pairing manager's object,
 * else the address it handed to nex_need_key in the last 10 s (one pad on
 * the cable at a time) */
static __attribute__((noinline)) u64 cable_mac(s32 id)
{
	u64 mac = usb_bdaddr(id);

	if (!mac && ST->usb_mac && timebase() - ST->usb_tb < 10000 * TB_PER_MS)
		mac = ST->usb_mac;
	return mac;
}

/* Replaces "bl FUN_CCF88" in FUN_10E9BC: registration of a HID gamepad with
 * the pad manager, which binds the port to the index (0x40 | index). As
 * ds5p: a USB DualSense whose BT twin is registered takes the twin's index
 * and handle, the twin's BT link drops (port kept, input over USB); one
 * without a twin charges only until the PS button. LDD lock held. */
long nex_handover(u64 ldd, u64 type, s64 idx, u64 info, u64 dev)
{
	u64 act = U64(ldd, 0x68), pool = U64(ldd, 0x60), reg = U64(ldd, 0x70);
	u32 n = U32(ldd, 0x40), b, opens, why;
	int u = (signed char)idx;
	u64 t, mac = 0, tm;
	volatile u32 *cnt = (volatile u32 *)U64(NE_HGM_COUNT_P, 0);
	struct ctx *c;

	nex_prealloc();                      /* thread context, as the LDD's own allocations */
	c = ctx_get(0);
	if (c && dev && dev_ds(dev) && B8(dev, 0x20) == 1)
		mac = cable_mac(S32(dev, DEV_ID));
	nex_log(EV_REG, (u32)(u8)u << 24 | (u32)(dev ? B8(dev, 0x20) : 0) << 16 |
		(u32)(c && c->wake_dev == dev) << 8 | (u32)(dev && dev_ds(dev)), mac);
	if (!c || !dev || !dev_ds(dev) || B8(dev, 0x20) != 1 || u < 0 || (u32)u >= n ||
	    U64(act, 8 * u) != dev)
		goto normal;
	for (b = 0; mac && b < n; b++) {
		t = U64(act, 8 * b);
		if (!t || t == dev || !dev_ds(t) || B8(t, 0x20) != 2)
			continue;
		tm = bdaddr_of(S32(t, DEV_ID));
		why = B8(t, DEV_UNREG) ? 1 : !B8(t, 0x15) ? 2 : !U64(reg, 8 * b) ? 3 : tm != mac ? 4 : 0;
		if (why) {
			nex_log(EV_TWIN, b << 24 | why, tm);
			continue;
		}
		U64(act, 8 * b) = dev;
		U64(act, 8 * u) = t;
		U64(pool, 8 * b) = dev;
		U64(pool, 8 * u) = t;
		B8(dev, DEV_IDX) = (u8)b;
		B8(t, DEV_IDX) = (u8)u;
		c->wake_dev = 0;
		B8(t, 0x15) = 0;                 /* twin: no unregister on its detach */
		B8(t, DEV_UNREG) = 1;
		if ((opens = U32(t, 0x10)) != 0) {   /* the emulator opened the twin */
			if (!U32(dev, 0x10))
				CALL1(NE_OPD_OPEN, dev);
			U32(dev, 0x10) = opens;
			U32(t, 0x10) = 0;
		}
		if (*cnt)
			(*cnt)--;                    /* FUN_10E9BC counted the pad again */
		sync();
		/* as ioctl 6; by address if the handle lookup fails */
		why = (u32)CALL2(NE_OPD_BT_DROP, B8(t, 0x67), 0);
		nex_log(EV_HAND, why, (u64)(u << 8 | b) << 48 | mac);
		if (why)
			nex_log(EV_HAND, (u32)CALL2(NE_OPD_BT_DISC, mac, 1), 0xFFFFULL << 48 | mac);
		return 0;
	}
	if (c->wake_dev != dev) {            /* also a twin check without twin */
		c->wake_dev = 0;
		B8(dev, DEV_UNREG) = 1;
		if (*cnt)
			(*cnt)--;
		if (!U32(dev, 0x10))
			CALL1(NE_OPD_OPEN, dev);
		nex_log(EV_CHARGE, (u32)u, mac);
		return 0;
	}
	c->wake_dev = 0;
	nex_log(EV_WAKE, (u32)u, mac);
normal:
	return CALL4(NE_OPD_REG, ldd, type, (u64)idx, info);
}

/* From nex_report (charging pad): register it through the emulator's own
 * FUN_10E9BC (takes the LDD lock, calls nex_handover). ps: the PS button,
 * a pad without BT twin registers (ds5p_wake); else only a twin's port is
 * handed over and the pad keeps charging. */
static void nex_wake(u64 dev, int ps)
{
	struct ctx *c = ctx_get(0);
	u64 ldd = U64(dev, 8), act = ldd ? U64(ldd, 0x68) : 0;
	u32 i, n = ldd ? U32(ldd, 0x40) : 0, f = 0xFF;

	for (i = 0; c && act && i < n; i++)
		if (U64(act, 8 * i) == dev && B8(dev, DEV_UNREG)) {
			c->wake_dev = ps ? dev : 0;
			CALL2(NE_OPD_SETUP, ldd, dev);
			f = i;
			break;
		}
	nex_log(EV_WAKE, (u32)B8(dev, 0x71) << 24 | (u32)B8(dev, DEV_UNREG) << 16 |
		(u32)(u8)*(volatile u32 *)U64(NE_HGM_COUNT_P, 0) << 8 | f, dev);
}

/* ---- pad data: pressures and motion (ds5k's read hook) ----------------- */

static u16 sensor(s32 raw, s32 div, int neg)
{
	s32 v = raw / div;

	v = 512 + (neg ? -v : v);
	if (v < 0) v = 0;
	if (v > 1023) v = 1023;
	return (u16)v;
}

static long pad_extras(u64 dev, u64 buf, u64 size, long r)
{
	struct ctx *c;
	struct slot *s = 0;
	u16 d1, d2;
	int i;

	if (r <= 0 || !buf || !dev_ds(dev) || !(c = ctx_get(0)))
		return r;
	for (i = 0; i < NSLOT; i++)
		if (c->slot[i].dev == dev && c->slot[i].id == S32(dev, DEV_ID))
			s = &c->slot[i];
	if (!s || !s->ext)
		return r;
	if (r >= 0x28 && size >= 0x28) {     /* pressure: right left up down tri circ cross sq L1 R1 L2 R2 */
		d1 = U16(buf, 4);
		d2 = U16(buf, 6);
		U16(buf, 16) = (d1 & 0x20) ? 255 : 0;
		U16(buf, 18) = (d1 & 0x80) ? 255 : 0;
		U16(buf, 20) = (d1 & 0x10) ? 255 : 0;
		U16(buf, 22) = (d1 & 0x40) ? 255 : 0;
		U16(buf, 24) = (d2 & 0x10) ? 255 : 0;
		U16(buf, 26) = (d2 & 0x20) ? 255 : 0;
		U16(buf, 28) = (d2 & 0x40) ? 255 : 0;
		U16(buf, 30) = (d2 & 0x80) ? 255 : 0;
		U16(buf, 32) = (d2 & 0x04) ? 255 : 0;
		U16(buf, 34) = (d2 & 0x08) ? 255 : 0;
		U16(buf, 36) = s->l2;
		U16(buf, 38) = s->r2;
	}
	if (r >= 0x30 && size >= 0x30) {     /* DS3 axes as ds5k (sign 0xB, 72, 12) */
		U16(buf, 40) = sensor(s->acc[0], 72, 1);
		U16(buf, 42) = sensor(s->acc[1], 72, 1);
		U16(buf, 44) = sensor(s->acc[2], 72, 0);
		U16(buf, 46) = sensor(s->gyro[1], 12, 1);
	}
	return r;
}

long nex_read38(u64 dev, u64 buf, u64 size)
{
	return pad_extras(dev, buf, size, CALL3(NE_OPD_READ38, dev, buf, size));
}

long nex_read40(u64 dev, u64 buf, u64 size, u64 x)
{
	return pad_extras(dev, buf, size, CALL4(NE_OPD_READ40, dev, buf, size, x));
}

/* ---- PS menu: "Assign Slots" (internal memory cards, as the PS1 emulator) --
 *
 * ps2_netemu has the strings (20, 22-26, 60) and the swap (FUN_12ABC4: flush
 * both cards, eject, load /savedata/vmc/<name>.VM2; name 0 ejects), but no
 * menu entry calls it. Here the main menu (page 1) gets the entry, its list
 * shows the two slots, then the cards; the emulator's own list, drawing and
 * cursor do the rest:
 *
 *   enter   page 1 entered (vtable 0x949A78+0x10): the main list again if a
 *           sub list was left open, and the entry (before "Controller
 *           Settings") when the cards are internal ones (.VM2, not a PS2
 *           Classic's .VME)
 *   cross   confirm (+0x30): entry -> slots -> cards -> swap
 *   circle  back (+0x38): one level up, closes the menu from the main list
 *   text    FUN_270C24 (draw, every frame) at 0x270CE4: text of an item id
 *           >= ID_FIRST (nexstart.S)
 *
 * The card names come from /tmp/ds5vmc.bin (the plugin writes it in the XMB:
 * the emulator has no directory listing), read when the slot is chosen. The
 * card in one slot is never put into the other (two copies in RAM, each
 * flush overwrites the other's saves). FUN_12ABC4 refuses (-1) while a card
 * is being written or was written in the last second: nothing changes, press
 * again. All of it runs in the menu's thread (malloc as the menu's text
 * cache does); code in .vtext (zero tail of the text segment, nex.ld). */
#define VT __attribute__((section(".vtext")))
#define NE_OPD_MENU_ENTER  0x747188ULL /* FUN_277A04(ctrl, state) */
#define NE_OPD_MENU_CROSS  0x747338ULL /* FUN_278C1C(ctrl, state): page items[cursor] */
#define NE_OPD_MENU_CIRCLE 0x747050ULL /* FUN_277518(ctrl, state): close */
#define NE_OPD_CURSOR      0x7467C8ULL /* FUN_27551C(state, i) */
#define NE_OPD_TEXT_ID     0x7484A8ULL /* FUN_27E538(text, string id) -> text handle */
#define NE_OPD_TEXT_STR    0x748490ULL /* FUN_27E4A8(text, utf8) -> text handle (as items 0x13/0x14) */
#define NE_OPD_STRING      0x7482F8ULL /* FUN_27DCF8(string id) -> utf8, system language */
#define NE_OPD_MALLOC      0x73EFF8ULL /* FUN_1EAC60(size) */
#define NE_OPD_VMC_SWAP    0x724028ULL /* FUN_12ABC4(slot, name) -> 0 / -1 */
#define NE_CARDS_PP        (0x751280ULL - 0x7020) /* &cards: 2 x CARD_SIZE */
#define NE_MCCFG_PP        (0x751280ULL - 0x7008) /* +0x2660: .VME (PS2 Classic) */
#define CARD_SIZE          0x840140ULL
#define CARD_PATH          0x840000ULL           /* char[0x100] */
#define CARD_FLAGS         0x84013CULL           /* bit 0: inserted */
#define M_COUNT            8                     /* menu model: count, then u32 items[] */
#define M_ITEM(i)          (0xC + 4 * (i))
#define MENU_MAX           21                    /* room in the model (up to +0x60) */
#define ID_CTRL_SETTINGS   6
#define ID_DBG1            0x13                  /* last two items, drawn with the */
#define ID_DBG2            0x14                  /* debug flag only (count - 2) */
#define ID_FIRST           0x40
#define ID_ASSIGN          0x40
#define ID_SLOT            0x41                  /* + slot */
#define ID_NONE            0x4E                  /* "There are no internal memory cards." */
#define ID_REMOVE          0x4F
#define ID_CARD            0x50                  /* + index */
#define S_ASSIGN           20
#define S_SLOT1            24
#define S_REMOVE           26
#define S_NOCARDS          60
#define NVMC               16                    /* plugin: DS45_VMC_MAX */
#define VMC_NAME           64                    /* plugin: DS45_VMC_NAME */

struct vmc {
	u8 level, slot, n, pad;          /* level 0 main list, 1 slots, 2 cards */
	u32 cursor;                      /* the entry's index in the main list */
	u32 saved[1 + MENU_MAX];         /* main list: count, items */
	char label[160];
	char name[NVMC][VMC_NAME];
};

static VT struct vmc *vmc_get(int create)
{
	volatile struct state *st = ST;
	u64 p = st->vmc;

	if (!p && create) {
		p = (u64)CALL1(NE_OPD_MALLOC, sizeof(struct vmc));
		if (!p)
			return 0;
		zero((volatile u8 *)p, sizeof(struct vmc));
		st->vmc = p;
	}
	return (struct vmc *)p;
}

static VT u64 card(int slot)
{
	return U64(NE_CARDS_PP, 0) + (u64)slot * CARD_SIZE;
}

/* name of the card in a slot: after the last '/', up to the last '.' */
static VT int card_name(int slot, const char **name)
{
	const char *p = (const char *)(card(slot) + CARD_PATH), *b = p, *dot = 0;
	int i;

	if (!(U32(card(slot), CARD_FLAGS) & 1) || !p[0])
		return 0;
	for (i = 0; i < 0x100 && p[i]; i++) {
		if (p[i] == '/')
			b = p + i + 1, dot = 0;
		else if (p[i] == '.')
			dot = p + i;
	}
	*name = b;
	return (int)((dot ? dot : p + i) - b);
}

static VT void set_cursor(u64 ctrl, u64 state, u32 i)
{
	U32(ctrl, 0x1C) = i;
	CALL2(NE_OPD_CURSOR, state, i);
}

static VT void vmc_read(struct vmc *v)
{
	u8 path[16] __attribute__((aligned(8)));
	long fd;
	int i;

	U64(path, 0) = 0x2F746D702F647335ULL;   /* "/tmp/ds5" */
	U64(path, 8) = 0x766D632E62696E00ULL;   /* "vmc.bin\0" */
	zero((volatile u8 *)v->name, sizeof v->name);
	v->n = 0;
	fd = CALL2(NE_OPD_UFS_OPEN, 0, (u64)path);
	if (fd < 0)
		return;
	CALL4(NE_OPD_UFS_READ, fd, 0, (u64)v->name, sizeof v->name);
	CALL2(NE_OPD_UFS_CLOSE, fd, 0);
	for (i = 0; i < NVMC && v->name[i][0]; i++)
		v->name[i][VMC_NAME - 1] = 0;
	v->n = (u8)i;
}

/* sub list (level 1, 2) into the model, the main list kept */
static VT void menu_level(u64 ctrl, u64 state, struct vmc *v, int level, u32 cursor)
{
	u64 m = U64(state, 0x50);
	u32 n = 0, i;

	if (!v->level)
		for (i = 0; i <= MENU_MAX; i++)
			v->saved[i] = U32(m, M_COUNT + 4 * i);
	if (!level) {
		for (i = 0; i <= MENU_MAX; i++)
			U32(m, M_COUNT + 4 * i) = v->saved[i];
	} else {
		if (level == 1) {
			U32(m, M_ITEM(n++)) = ID_SLOT;
			U32(m, M_ITEM(n++)) = ID_SLOT + 1;
		} else {
			for (i = 0; i < v->n; i++)
				U32(m, M_ITEM(n++)) = ID_CARD + i;
			if (!v->n)
				U32(m, M_ITEM(n++)) = ID_NONE;
			U32(m, M_ITEM(n++)) = ID_REMOVE;
		}
		U32(m, M_ITEM(n++)) = ID_DBG1;
		U32(m, M_ITEM(n++)) = ID_DBG2;
		U32(m, M_COUNT) = n;
	}
	v->level = (u8)level;
	set_cursor(ctrl, state, cursor);
}

VT void nvm_enter(u64 ctrl, u64 state)
{
	struct vmc *v = vmc_get(1);
	u64 m = U64(state, 0x50), cfg = U64(NE_MCCFG_PP, 0);
	u32 n, i, at;

	if (v && v->level) {             /* menu closed in a sub list */
		menu_level(ctrl, state, v, 0, v->cursor);
	}
	n = U32(m, M_COUNT);
	if (v && cfg && !B8(cfg, 0x2660) && n < MENU_MAX) {
		for (i = 0; i < n && U32(m, M_ITEM(i)) != ID_ASSIGN; i++)
			;
		for (at = 0; at < n && U32(m, M_ITEM(at)) != ID_CTRL_SETTINGS; at++)
			;
		if (i == n && at < n) {
			for (i = n; i > at; i--)
				U32(m, M_ITEM(i)) = U32(m, M_ITEM(i - 1));
			U32(m, M_ITEM(at)) = ID_ASSIGN;
			U32(m, M_COUNT) = n + 1;
		}
	}
	CALL2(NE_OPD_MENU_ENTER, ctrl, state);
}

VT void nvm_cross(u64 ctrl, u64 state)
{
	struct vmc *v = vmc_get(0);
	u64 m = U64(state, 0x50);
	u32 cur = U32(ctrl, 0x1C), id;
	const char *other;
	int k, len;
	long r;

	id = cur < U32(m, M_COUNT) ? U32(m, M_ITEM(cur)) : 0;
	if (!v || id < ID_FIRST) {
		CALL2(NE_OPD_MENU_CROSS, ctrl, state);
		return;
	}
	if (id == ID_ASSIGN) {
		v->cursor = cur;
		menu_level(ctrl, state, v, 1, 0);
	} else if (id == ID_SLOT || id == ID_SLOT + 1) {
		v->slot = (u8)(id - ID_SLOT);
		vmc_read(v);
		menu_level(ctrl, state, v, 2, 0);
	} else if (id == ID_REMOVE || (id >= ID_CARD && id < ID_CARD + (u32)v->n)) {
		k = id == ID_REMOVE ? 0xFF : (int)(id - ID_CARD);
		if (k != 0xFF) {
			len = card_name(v->slot ^ 1, &other);
			for (r = 0; r < len && v->name[k][r] == other[r]; r++)
				;
			if (len && r == len && !v->name[k][len])
				return;          /* in the other slot */
		}
		r = CALL2(NE_OPD_VMC_SWAP, v->slot, k == 0xFF ? 0 : (u64)v->name[k]);
		nex_log(EV_VMC, (u32)v->slot << 24 | (u32)k << 16 | (u16)r, 0);
		if ((s32)r < 0)
			return;                  /* being written: press again */
		menu_level(ctrl, state, v, 1, v->slot);
	}
}

VT void nvm_circle(u64 ctrl, u64 state)
{
	struct vmc *v = vmc_get(0);

	if (v && v->level == 2)
		menu_level(ctrl, state, v, 1, v->slot);
	else if (v && v->level == 1)
		menu_level(ctrl, state, v, 0, v->cursor);
	else
		CALL2(NE_OPD_MENU_CIRCLE, ctrl, state);
}

VT long nvm_text(u64 text, u32 id)
{
	struct vmc *v = vmc_get(0);
	const char *s, *name;
	int i = 0, j, len;

	if (v && id >= ID_CARD && id < ID_CARD + (u32)v->n)
		return CALL2(NE_OPD_TEXT_STR, text, (u64)v->name[id - ID_CARD]);
	if (v && (id == ID_SLOT || id == ID_SLOT + 1)) {      /* "Slot 1: NAME" */
		s = (const char *)CALL1(NE_OPD_STRING, S_SLOT1 + (id - ID_SLOT));
		for (; s && s[i] && i < 100; i++)
			v->label[i] = s[i];
		len = card_name((int)(id - ID_SLOT), &name);
		if (len) {
			v->label[i++] = ':';
			v->label[i++] = ' ';
			for (j = 0; j < len && i < (int)sizeof v->label - 1; j++)
				v->label[i++] = name[j];
		}
		v->label[i] = 0;
		return CALL2(NE_OPD_TEXT_STR, text, (u64)v->label);
	}
	return CALL2(NE_OPD_TEXT_ID, text, id == ID_REMOVE ? S_REMOVE :
	             id == ID_NONE ? S_NOCARDS : S_ASSIGN);
}
