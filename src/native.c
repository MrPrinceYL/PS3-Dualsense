/*
 * native.c - PS button for the system's own HID gamepad driver.
 *
 * In NATIVE mode the controller is left to the kernel: LV2 already drives
 * DualSense / DS4 over Bluetooth as a generic HID gamepad ("HidGamepadMgr"),
 * on port 1, with every button but PS. The kernel maps HID usages to pad bits
 * through a per-VID/PID table; destination code 0x62 is the PS button. Sony's
 * table has no entry for these PIDs, so they fall back to the default table,
 * which lacks 0x62, and the press is dropped.
 *
 * What the 0x62 entry would do is set one byte in the device object
 * (dev + 0x2F4). The system read path (FUN_DEEB0, LV2 4.84 CEX) turns that
 * byte into the PS bit and the press / release events the XMB reacts to.
 * This module sets the byte from the device's own decoded state, where the
 * PS button is HID button 13 = bit 12. No virtual pad, no second port.
 *
 * Everything is gated on signatures of 4.84 CEX (device vtable, default map
 * record): on any other kernel nothing is written.
 */

#include <stdint.h>
#include <sys/syscall.h>
#include <stddef.h>
#include <string.h>
#include <cell/cell_fs.h>

#include "ds45pad.h"
#include "kernel/ds5k.h"

#define K(x)                 (0x8000000000000000ULL + (x))
#define HGM_MGR_PP           K(0x34BB60)  /* TOC entry: &manager pointer   */
#define HGM_DEV_ARRAY        0x60         /* manager: device pointer array */
#define HGM_MAX_DEV          16
#define HGM_DEV_VTABLE       K(0x356EA8)  /* HID gamepad device class      */
#define HGM_DEFAULT_MAP      K(0x3573A8)  /* VID/PID ffffffff -> default   */
#define DEV_IDS              0x28         /* VID at +0x2A, PID at +0x2C    */
#define DEV_STATE            0xB0         /* -> 0x54-byte decoded state    */
#define DEV_MAP              0x2E8        /* -> mapping record             */
#define DEV_FLAGS            0x2F0        /* +0x2F4: PS pressed            */
#define STATE_PS_BIT         0x00001000U  /* HID button 13                 */
#define FLAGS_PS             0x00000000FF000000ULL /* byte +0x2F4 in DEV_FLAGS */

static inline uint64_t lv2_peek(uint64_t addr)
{
	system_call_1(6, addr);
	return_to_user_prog(uint64_t);
}

static inline void lv2_poke(uint64_t addr, uint64_t val)
{
	system_call_2(7, addr, val);
}

#define SC8_RUN_PAYLOAD_DYNAMIC 0x6CE1

static int64_t run_payload(void *buf, uint64_t size, uint64_t *residence)
{
	system_call_4(8, SC8_RUN_PAYLOAD_DYNAMIC, (uint64_t)(uintptr_t)buf, size,
	              (uint64_t)(uintptr_t)residence);
	return_to_user_prog(int64_t);
}

static int is_kptr(uint64_t p)
{
	return p >= K(0x10000) && p < K(0x800000) && (p & 7) == 0;
}

static int is_sony_pad(uint64_t ids)
{
	uint16_t vid = (uint16_t)(ids >> 32);
	uint16_t pid = (uint16_t)(ids >> 16);

	if (vid != 0x054C)
		return 0;
	return pid == 0x0CE6 || pid == 0x0DF2 ||  /* DualSense, DualSense Edge */
	       pid == 0x05C4 || pid == 0x09CC;    /* DualShock 4 v1, v2        */
}

static void paired_save(void);
static void netemu_save(void);
static int s_kps;                      /* ds5k sets the PS flag in the kernel */

void native_poll(void)
{
	static uint32_t s_tick;
	static uint64_t s_dev[HGM_MAX_DEV];
	static uint8_t  s_ps[HGM_MAX_DEV];
	uint64_t mgr, arr;
	int i;

	if ((++s_tick & 255) == 0)                /* a few seconds */
		paired_save();
	netemu_save();                            /* a new link key at once: a reboot
	                                             right after pairing must not lose it */
	if (s_kps)                                /* also without VSH (PS2 emulator) */
		return;
	mgr = lv2_peek(HGM_MGR_PP);
	if (!is_kptr(mgr))
		return;
	mgr = lv2_peek(mgr);
	if (!is_kptr(mgr))
		return;
	arr = lv2_peek(mgr + HGM_DEV_ARRAY);
	if (!is_kptr(arr))
		return;

	for (i = 0; i < HGM_MAX_DEV; i++) {
		uint64_t dev = lv2_peek(arr + 8 * i);
		uint64_t state, flags;
		uint8_t ps;

		if (dev != s_dev[i]) {          /* slot changed: forget old state */
			s_dev[i] = dev;
			s_ps[i] = 0;
		}
		if (!is_kptr(dev) ||
		    lv2_peek(dev) != HGM_DEV_VTABLE ||
		    lv2_peek(dev + DEV_MAP) != HGM_DEFAULT_MAP ||
		    !is_sony_pad(lv2_peek(dev + DEV_IDS)))
			continue;

		state = lv2_peek(dev + DEV_STATE);
		if (!is_kptr(state))
			continue;
		ps = ((uint32_t)(lv2_peek(state) >> 32) & STATE_PS_BIT) ? 1 : 0;
		if (ps == s_ps[i])
			continue;

		/* 64-bit read-modify-write of +0x2F0..+0x2F7; only +0x2F4 changes.
		 * The kernel also writes +0x2F5 (last seen +0x2F4) under its own
		 * lock; losing that race at worst repeats one edge event. */
		flags = lv2_peek(dev + DEV_FLAGS);
		flags = (flags & ~FLAGS_PS) | (ps ? 0x0000000001000000ULL : 0);
		lv2_poke(dev + DEV_FLAGS, flags);
		s_ps[i] = ps;
	}
}

/* PS2 games run in their own LPAR (ps2_netemu) without LV2, VSH or this
 * plugin. VSH hands the emulator only the BT pads registered in the
 * settings; the patched emulator (tools/netemu_patch.py) appends the
 * records in DS45_NETEMU_FILE, so the pads paired by cable connect there
 * too. A record is the emulator's long format (0x218 bytes): address as
 * LV2 keys it, VID/PID, flags, link key, SDP HID record. LV2 does not keep
 * the link key readable, so ds5p hands over the one of each USB pairing
 * and DS45_KEYS_FILE keeps it (address, key: 24 bytes per pad). The file
 * always holds DS5P_KNOWN records (empty ones zero): a pad paired by cable
 * in the emulator goes into a free one (src/kernel/nex.c), and at the next
 * boot netemu_import takes its key into DS45_KEYS_FILE and ds5p registers
 * it (that key only), so a pad paired on either side works on both. */
#define NE_REC   0x218
#define KEY_REC  24

static uint8_t s_nebuf[DS5P_KNOWN * NE_REC];   /* DS45_NETEMU_FILE */
static uint8_t s_newkeys[DS5P_KNOWN * KEY_REC]; /* keys netemu_import took this boot */
static int     s_nnew;

/* Pads paired in the PS2 emulator: their key from DS45_NETEMU_FILE into
 * DS45_KEYS_FILE (before netemu_save rewrites the file). A pad holds one
 * key for this console: the emulator's is the newer one where they differ
 * (the emulator pairs again only a pad whose key it lacks). */
static void netemu_import(void)
{
	static uint8_t keys[DS5P_KNOWN * KEY_REC];
	const uint8_t *r;
	uint64_t mac;
	uint64_t written;
	int nk, n, i, k, fd, changed = 0;

	n = ds45_read_file(DS45_NETEMU_FILE, (char *)s_nebuf, sizeof s_nebuf);
	nk = ds45_read_file(DS45_KEYS_FILE, (char *)keys, sizeof keys);
	nk = nk > 0 ? nk / KEY_REC : 0;
	for (i = 0; n > 0 && i < n / NE_REC; i++) {
		r = s_nebuf + NE_REC * i;
		if (r[8] != 0x05 || r[9] != 0x4C)
			continue;
		mac = ((uint64_t)r[6] << 40) | ((uint64_t)r[7] << 32) | ((uint64_t)r[4] << 24) |
		      ((uint64_t)r[1] << 16) | ((uint64_t)r[2] << 8) | r[3];
		if (!mac)
			continue;
		for (k = 0; k < nk && memcmp(keys + KEY_REC * k, &mac, 8); k++)
			;
		if (k < nk && !memcmp(keys + KEY_REC * k + 8, r + 0x10, 16))
			continue;
		if (k == nk) {
			if (nk == DS5P_KNOWN) {               /* drop the oldest */
				memmove(keys, keys + KEY_REC, KEY_REC * (DS5P_KNOWN - 1));
				nk--;
			}
			k = nk++;
			memcpy(keys + KEY_REC * k, &mac, 8);
		}
		memcpy(keys + KEY_REC * k + 8, r + 0x10, 16);
		if (s_nnew < DS5P_KNOWN) {
			memcpy(s_newkeys + KEY_REC * s_nnew, &mac, 8);
			memcpy(s_newkeys + KEY_REC * s_nnew + 8, r + 0x10, 16);
			s_nnew++;
		}
		changed++;
	}
	if (!changed || cellFsOpen(DS45_KEYS_FILE, CELL_FS_O_WRONLY | CELL_FS_O_CREAT |
	                           CELL_FS_O_TRUNC, &fd, NULL, 0) != CELL_FS_SUCCEEDED)
		return;
	cellFsWrite(fd, keys, (uint64_t)nk * KEY_REC, &written);
	cellFsClose(fd);
	ds45_boot_mark_hex("netemu_import", (uint32_t)changed);
}

/* Load the ds5k kernel payload (src/kernel): extended DualSense reports,
 * motion, rumble, player LEDs. Once per boot, and only when the HID gamepad
 * vtable still holds the 4.84 CEX originals - so a second plugin start, or
 * another kernel, loads nothing. */
static uint64_t s_known[DS5P_KNOWN];   /* DS45_PAIRED_FILE */
static uint8_t  s_tpl[DS5P_TPL_SIZE];  /* BT HID record of the DualSense (ds5p.bin) */
static int      s_nknown;
static uint64_t s_pctx;                /* ds5p context in LV2, 0 = none */

void native_load_kernel(void)
{
	static uint8_t img[DS5K_BIN_SIZE] __attribute__((aligned(16)));
	uint64_t residence = 0;
	int64_t r;
	int n;

	if (lv2_peek(DS5K_VTABLE + DS5K_VT_REPORT) != DS5K_OPD_REPORT ||
	    lv2_peek(DS5K_VTABLE + DS5K_VT_READ) != DS5K_OPD_READ ||
	    lv2_peek(DS5K_VTABLE + DS5K_VT_IOCTL) != DS5K_OPD_IOCTL ||
	    lv2_peek(DS5K_OPD_REPORT + 8) != DS5K_TOC) {
		ds45_boot_mark("ds5k_skip_signature");
		return;
	}
	n = ds45_read_file(DS45_KERNEL_FILE, (char *)img, sizeof img);
	if (n != (int)sizeof img) {
		ds45_boot_mark("ds5k_no_file");
		return;
	}
	ds45_boot_mark("ds5k_load");
	r = run_payload(img, sizeof img, &residence);
	ds45_boot_mark_hex("ds5k_ret", (uint32_t)r);
	ds45_boot_mark_hex("ds5k_res_lo", (uint32_t)residence);
	if (lv2_peek(DS5K_VTABLE + DS5K_VT_REPORT) == residence + DS5K_CTX_OFF +
	    offsetof(struct ds5k_ctx, opd_report)) {
		ds45_boot_mark("ds5k_hooked");
		s_kps = 1;
	}
	else
		ds45_boot_mark("ds5k_not_hooked");

	/* second payload: USB pairing and cable takeover (needs ds5k first) */
	n = ds45_read_file(DS45_PAIR_FILE, (char *)img, sizeof img);
	if (n != (int)sizeof img) {
		ds45_boot_mark("ds5p_no_file");
		return;
	}
	memcpy(s_tpl, img + DS5P_TPL_OFF, sizeof s_tpl);
	netemu_import();
	{	/* only keys new from the PS2 emulator go into the kernel: VSH keeps
		 * the others and hands them over itself (a key put into the kernel
		 * replaces VSH's; a stale one there broke BT). A pad on the cable
		 * is paired again otherwise, as a DS3, so a stale key heals. */
		struct ds5p_ctx *c = (struct ds5p_ctx *)(img + DS5P_CTX_OFF);
		int k;
		memset(c->keyed, 0, sizeof c->keyed);
		memset(c->ikey, 0, sizeof c->ikey);
		for (k = 0; k < s_nnew; k++) {
			memcpy(&c->keyed[k], s_newkeys + KEY_REC * k, 8);
			memcpy(c->ikey[k], s_newkeys + KEY_REC * k + 8, 16);
		}
	}
	/* the pads paired by cable before: the kernel keeps only their link key
	 * across a reboot, ds5p puts their BT record back */
	n = ds45_read_file(DS45_PAIRED_FILE, (char *)s_known, sizeof s_known);
	s_nknown = n > 0 ? n / 8 : 0;
	memcpy(img + DS5P_CTX_OFF + offsetof(struct ds5p_ctx, known), s_known, sizeof s_known);
	r = run_payload(img, sizeof img, &residence);
	ds45_boot_mark_hex("ds5p_ret", (uint32_t)r);
	ds45_boot_mark_hex("ds5p_res_lo", (uint32_t)residence);
	ds45_boot_mark_hex("ds5p_known", (uint32_t)s_nknown);
	if (is_kptr(residence) && lv2_peek(residence + DS5P_CTX_OFF) == DS5P_MAGIC)
		s_pctx = residence + DS5P_CTX_OFF;
}

/* Pads ds5p paired by cable this boot go into DS45_PAIRED_FILE (newest last,
 * the oldest drops out when it is full). */
static void paired_save(void)
{
	static uint32_t s_seen;
	uint64_t mac;
	uint32_t n;
	int i, k, fd;
	uint64_t written;

	if (!s_pctx)
		return;
	n = (uint32_t)(lv2_peek(s_pctx + offsetof(struct ds5p_ctx, n_paired)) >> 32);
	if (n > DS5P_KNOWN || n == s_seen)
		return;
	for (; s_seen < n; s_seen++) {
		mac = lv2_peek(s_pctx + offsetof(struct ds5p_ctx, paired) + 8 * s_seen);
		for (i = 0; i < s_nknown && s_known[i] != mac; i++)
			;
		if (i < s_nknown) {                     /* known: make it the newest */
			for (k = i; k + 1 < s_nknown; k++)
				s_known[k] = s_known[k + 1];
			s_known[s_nknown - 1] = mac;
			continue;
		}
		if (s_nknown == DS5P_KNOWN) {
			for (k = 0; k + 1 < DS5P_KNOWN; k++)
				s_known[k] = s_known[k + 1];
			s_nknown--;
		}
		s_known[s_nknown++] = mac;
	}
	if (cellFsOpen(DS45_PAIRED_FILE, CELL_FS_O_WRONLY | CELL_FS_O_CREAT |
	               CELL_FS_O_TRUNC, &fd, NULL, 0) == CELL_FS_SUCCEEDED) {
		cellFsWrite(fd, s_known, (uint64_t)s_nknown * 8, &written);
		cellFsClose(fd);
		ds45_boot_mark_hex("ds5p_saved", (uint32_t)s_nknown);
	}
}


static void netemu_save(void)
{
	static uint8_t keys[DS5P_KNOWN * KEY_REC];
	static int s_nkeys = -1;
	static uint32_t s_npair;
	uint8_t *buf = s_nebuf;
	uint64_t mac, q;
	uint32_t np;
	uint16_t sdp_len;
	int i, j, n, fd, changed = 0;
	uint64_t written;
	uint8_t *r;

	if (!s_pctx)
		return;
	if (s_nkeys < 0) {
		n = ds45_read_file(DS45_KEYS_FILE, (char *)keys, sizeof keys);
		s_nkeys = n > 0 ? n / KEY_REC : 0;
		changed = 1;                              /* write once per boot */
	}
	np = (uint32_t)lv2_peek(s_pctx + offsetof(struct ds5p_ctx, pair_ok));   /* low word: n_pair */
	if (np != s_npair) {                              /* a USB pairing: new key */
		s_npair = np;
		mac = lv2_peek(s_pctx + offsetof(struct ds5p_ctx, key_mac));
		if (mac) {
			for (i = 0; i < s_nkeys && memcmp(keys + KEY_REC * i, &mac, 8); i++)
				;
			if (i == s_nkeys) {
				if (s_nkeys == DS5P_KNOWN) {      /* drop the oldest */
					memmove(keys, keys + KEY_REC, KEY_REC * (DS5P_KNOWN - 1));
					s_nkeys--;
				}
				i = s_nkeys++;
			}
			memcpy(keys + KEY_REC * i, &mac, 8);
			q = lv2_peek(s_pctx + offsetof(struct ds5p_ctx, key));
			memcpy(keys + KEY_REC * i + 8, &q, 8);
			q = lv2_peek(s_pctx + offsetof(struct ds5p_ctx, key) + 8);
			memcpy(keys + KEY_REC * i + 16, &q, 8);
			if (cellFsOpen(DS45_KEYS_FILE, CELL_FS_O_WRONLY | CELL_FS_O_CREAT |
			               CELL_FS_O_TRUNC, &fd, NULL, 0) == CELL_FS_SUCCEEDED) {
				cellFsWrite(fd, keys, (uint64_t)s_nkeys * KEY_REC, &written);
				cellFsClose(fd);
			}
			changed = 1;
		}
	}
	sdp_len = (uint16_t)((s_tpl[0x76] << 8) | s_tpl[0x77]);
	if (!changed || !sdp_len || sdp_len > NE_REC - 0x22 || 0x78 + sdp_len > DS5P_TPL_SIZE)
		return;
	memset(buf, 0, sizeof s_nebuf);
	for (n = 0, j = s_nkeys - 1; j >= 0; j--) {        /* newest first */
		r = buf + NE_REC * n++;
		memcpy(&mac, keys + KEY_REC * j, 8);
		r[1] = (uint8_t)(mac >> 16); r[2] = (uint8_t)(mac >> 8); r[3] = (uint8_t)mac;
		r[4] = (uint8_t)(mac >> 24); r[6] = (uint8_t)(mac >> 40); r[7] = (uint8_t)(mac >> 32);
		r[8] = 0x05; r[9] = 0x4C; r[10] = 0x0C; r[11] = 0xE6;
		r[12] = 0x40;                                 /* as the emulator's own pads */
		memcpy(r + 0x10, keys + KEY_REC * j + 8, 16);
		r[0x20] = (uint8_t)(sdp_len >> 8); r[0x21] = (uint8_t)sdp_len;
		memcpy(r + 0x22, s_tpl + 0x78, sdp_len);
	}
	if (cellFsOpen(DS45_NETEMU_FILE, CELL_FS_O_WRONLY | CELL_FS_O_CREAT |
	               CELL_FS_O_TRUNC, &fd, NULL, 0) != CELL_FS_SUCCEEDED)
		return;
	cellFsWrite(fd, buf, sizeof s_nebuf, &written);      /* free slots for the emulator */
	cellFsClose(fd);
	ds45_boot_mark_hex("netemu_pads", (uint32_t)n);
}
