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
#define BT_KEYTAB_PP         K(0x34D3E8)  /* TOC entry: BT link key table  */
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
 * LV2 keys it, VID/PID, flags, link key, SDP HID record. ds5p hands over
 * the key of each USB pairing and DS45_KEYS_FILE keeps it (address, key: 24
 * bytes per pad); key_sync also takes a key the kernel made itself (a pad
 * paired again over BT). The file always holds DS5P_KNOWN records (empty
 * ones zero): a pad paired by cable in the emulator goes into a free one
 * (src/kernel/nex.c), and at the next boot netemu_import takes its key into
 * DS45_KEYS_FILE. ds5p registers every key of that file once BT is up, so a
 * pad paired on either side works on both. DS4 (experimental): its keys go
 * into DS45_DS4_KEYS_FILE (address | PID << 48), never into ds5p's file;
 * the emulator gets them with the DS4's PID and HID record (ds4p.bin), and
 * ds4p registers them once BT is up (itag/ikey), as ds5p the DualSense's. */
#define NE_REC   0x218
#define KEY_REC  24
#define ADDR48   0x0000FFFFFFFFFFFFULL

static uint8_t s_nebuf[DS5P_KNOWN * NE_REC];   /* DS45_NETEMU_FILE */

/* link keys the plugin keeps: address (DS4: | PID << 48), key[16] */
struct klist {
	const char *file;
	int n;                                     /* -1: not read yet */
	uint8_t keys[DS5P_KNOWN * KEY_REC];
};
static struct klist s_k5 = { DS45_KEYS_FILE, -1, { 0 } };       /* DualSense */
static struct klist s_k4 = { DS45_DS4_KEYS_FILE, -1, { 0 } };   /* DS4 */

static void klist_load(struct klist *l)
{
	int n;

	if (l->n >= 0)
		return;
	n = ds45_read_file(l->file, (char *)l->keys, sizeof l->keys);
	l->n = n > 0 ? n / KEY_REC : 0;
}

/* a pad's key into the list and its file; 1 if it changed */
static int key_put(struct klist *l, uint64_t mac, const uint8_t *key)
{
	uint64_t written;
	int i, fd;

	klist_load(l);
	for (i = 0; i < l->n && memcmp(l->keys + KEY_REC * i, &mac, 8); i++)
		;
	if (i < l->n && !memcmp(l->keys + KEY_REC * i + 8, key, 16))
		return 0;
	if (i == l->n) {
		if (l->n == DS5P_KNOWN) {                 /* drop the oldest */
			memmove(l->keys, l->keys + KEY_REC, KEY_REC * (DS5P_KNOWN - 1));
			l->n--;
		}
		i = l->n++;
	}
	memcpy(l->keys + KEY_REC * i, &mac, 8);
	memcpy(l->keys + KEY_REC * i + 8, key, 16);
	if (cellFsOpen(l->file, CELL_FS_O_WRONLY | CELL_FS_O_CREAT |
	               CELL_FS_O_TRUNC, &fd, NULL, 0) == CELL_FS_SUCCEEDED) {
		cellFsWrite(fd, l->keys, (uint64_t)l->n * KEY_REC, &written);
		cellFsClose(fd);
	}
	return 1;
}

static int is_ds4_pid(uint16_t pid)
{
	return pid == 0x05C4 || pid == 0x09CC;
}

/* Pads paired in the PS2 emulator: their key from DS45_NETEMU_FILE into
 * DS45_KEYS_FILE (DS4: DS45_DS4_KEYS_FILE), before netemu_save rewrites
 * the file. A pad holds one key for this console: the emulator's is the
 * newer one where they differ (the emulator pairs again only a pad whose
 * key it lacks). */
static void netemu_import(void)
{
	const uint8_t *r;
	uint64_t mac;
	uint16_t pid;
	int n, i, changed = 0;

	n = ds45_read_file(DS45_NETEMU_FILE, (char *)s_nebuf, sizeof s_nebuf);
	for (i = 0; n > 0 && i < n / NE_REC; i++) {
		r = s_nebuf + NE_REC * i;
		if (r[8] != 0x05 || r[9] != 0x4C)
			continue;
		mac = ((uint64_t)r[6] << 40) | ((uint64_t)r[7] << 32) | ((uint64_t)r[4] << 24) |
		      ((uint64_t)r[1] << 16) | ((uint64_t)r[2] << 8) | r[3];
		if (!mac)
			continue;
		pid = (uint16_t)(r[10] << 8 | r[11]);
		if (is_ds4_pid(pid))
			changed += key_put(&s_k4, mac | (uint64_t)pid << 48, r + 0x10);
		else
			changed += key_put(&s_k5, mac, r + 0x10);
	}
	if (changed)
		ds45_boot_mark_hex("netemu_import", (uint32_t)changed);
}

/* Load the ds5k kernel payload (src/kernel): extended DualSense reports,
 * motion, rumble, player LEDs. Once per boot, and only when the HID gamepad
 * vtable still holds the 4.84 CEX originals - so a second plugin start, or
 * another kernel, loads nothing. */
static uint64_t s_known[DS5P_KNOWN];   /* DS45_PAIRED_FILE */
static uint8_t  s_tpl[DS5P_TPL_SIZE];  /* BT HID record of the DualSense (ds5p.bin) */
static uint8_t  s_tpl4[DS5P_TPL_SIZE]; /* the DS4's (ds4p.bin), for the PS2 emulator */
static int      s_nknown;
static uint64_t s_pctx;                /* ds5p context in LV2, 0 = none */

/* A list of pads paired by cable: the payload's paired[] / n_paired this
 * boot go into the file (newest last, the oldest drops out when it is full).
 * ds5p: DualSense addresses (DS45_PAIRED_FILE); ds4p: DS4 address | PID << 48
 * (DS45_DS4_PAIRED_FILE), the same address counts once. */
struct plist {
	uint64_t ctx;              /* payload ctx in LV2, 0 = none */
	size_t   off_n, off_paired;
	uint64_t *known;
	int      *n;
	const char *file, *mark;
	uint32_t seen;
};

static struct plist s_p5 = { 0, offsetof(struct ds5p_ctx, n_paired),
                             offsetof(struct ds5p_ctx, paired), s_known, &s_nknown,
                             DS45_PAIRED_FILE, "ds5p_saved", 0 };
static uint64_t s_known4[DS5P_KNOWN];  /* DS45_DS4_PAIRED_FILE */
static int      s_nknown4;
static struct plist s_p4 = { 0, offsetof(struct ds4p_ctx, n_paired),
                             offsetof(struct ds4p_ctx, paired), s_known4, &s_nknown4,
                             DS45_DS4_PAIRED_FILE, "ds4p_saved", 0 };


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
	{	/* every key the plugin keeps goes into the kernel as soon as BT is
		 * up (ds5p_import): the key of each pad's last pairing, by cable or
		 * in the PS2 emulator. A pad that wakes the console connects before
		 * VSH restores its keys; without one the kernel pairs it again over
		 * BT. key_sync keeps the file in step with the kernel's table. */
		struct ds5p_ctx *c = (struct ds5p_ctx *)(img + DS5P_CTX_OFF);
		static uint8_t keys[DS5P_KNOWN * KEY_REC];
		int k, nk = ds45_read_file(DS45_KEYS_FILE, (char *)keys, sizeof keys);

		nk = nk > 0 ? nk / KEY_REC : 0;
		memset(c->keyed, 0, sizeof c->keyed);
		memset(c->ikey, 0, sizeof c->ikey);
		for (k = 0; k < nk; k++) {
			memcpy(&c->keyed[k], keys + KEY_REC * k, 8);
			memcpy(c->ikey[k], keys + KEY_REC * k + 8, 16);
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

	/* third payload: the DualShock 4 on top of ds5k's hooks. Last: ds5p
	 * finds ds5k through the vtable, which then holds ds4k's hooks. */
	if (!s_kps)
		return;
	n = ds45_read_file(DS45_DS4K_FILE, (char *)img, sizeof img);
	if (n != (int)sizeof img) {
		ds45_boot_mark("ds4k_no_file");
		return;
	}
	r = run_payload(img, sizeof img, &residence);
	ds45_boot_mark_hex("ds4k_ret", (uint32_t)r);
	if (lv2_peek(DS5K_VTABLE + DS5K_VT_REPORT) != residence + DS4K_CTX_OFF +
	    offsetof(struct ds4k_ctx, opd_report)) {
		ds45_boot_mark("ds4k_not_hooked");
		return;
	}
	ds45_boot_mark("ds4k_hooked");

	/* fourth: USB pairing of the DS4, over ds5p's pairing patches */
	if (!s_pctx)
		return;
	n = ds45_read_file(DS45_DS4P_FILE, (char *)img, sizeof img);
	if (n != (int)sizeof img) {
		ds45_boot_mark("ds4p_no_file");
		return;
	}
	memcpy(s_tpl4, img + DS4P_TPL_OFF, sizeof s_tpl4);
	n = ds45_read_file(DS45_DS4_PAIRED_FILE, (char *)s_known4, sizeof s_known4);
	s_nknown4 = n > 0 ? n / 8 : 0;
	memcpy(img + DS4P_CTX_OFF + offsetof(struct ds4p_ctx, known), s_known4, sizeof s_known4);
	{	/* the DS4 keys the plugin keeps: ds4p registers them once BT is up */
		struct ds4p_ctx *c4 = (struct ds4p_ctx *)(img + DS4P_CTX_OFF);
		int k;

		klist_load(&s_k4);
		memset(c4->itag, 0, sizeof c4->itag);
		memset(c4->ikey, 0, sizeof c4->ikey);
		for (k = 0; k < s_k4.n; k++) {
			memcpy(&c4->itag[k], s_k4.keys + KEY_REC * k, 8);
			memcpy(c4->ikey[k], s_k4.keys + KEY_REC * k + 8, 16);
		}
	}
	r = run_payload(img, sizeof img, &residence);
	ds45_boot_mark_hex("ds4p_ret", (uint32_t)r);
	if (is_kptr(residence) && lv2_peek(residence + DS4P_CTX_OFF) == DS4P_MAGIC &&
	    (uint32_t)(lv2_peek(residence + DS4P_CTX_OFF + offsetof(struct ds4p_ctx, pair_ok)) >> 32)) {
		s_p4.ctx = residence + DS4P_CTX_OFF;
		ds45_boot_mark_hex("ds4p_known", (uint32_t)s_nknown4);
	} else
		ds45_boot_mark("ds4p_not_installed");
}

static void plist_save(struct plist *l)
{
	const uint64_t A = 0x0000FFFFFFFFFFFFULL;
	uint64_t mac, written;
	uint32_t n;
	int i, k, fd;

	if (!l->ctx)
		return;
	n = (uint32_t)(lv2_peek(l->ctx + l->off_n) >> 32);
	if (n > DS5P_KNOWN || n == l->seen)
		return;
	for (; l->seen < n; l->seen++) {
		mac = lv2_peek(l->ctx + l->off_paired + 8 * l->seen);
		for (i = 0; i < *l->n && (l->known[i] & A) != (mac & A); i++)
			;
		if (i < *l->n) {                        /* known: make it the newest */
			for (k = i; k + 1 < *l->n; k++)
				l->known[k] = l->known[k + 1];
			l->known[*l->n - 1] = mac;
			continue;
		}
		if (*l->n == DS5P_KNOWN) {
			for (k = 0; k + 1 < DS5P_KNOWN; k++)
				l->known[k] = l->known[k + 1];
			(*l->n)--;
		}
		l->known[(*l->n)++] = mac;
	}
	if (cellFsOpen(l->file, CELL_FS_O_WRONLY | CELL_FS_O_CREAT |
	               CELL_FS_O_TRUNC, &fd, NULL, 0) == CELL_FS_SUCCEEDED) {
		cellFsWrite(fd, l->known, (uint64_t)*l->n * 8, &written);
		cellFsClose(fd);
		ds45_boot_mark_hex(l->mark, (uint32_t)*l->n);
	}
}

static void paired_save(void)
{
	s_p5.ctx = s_pctx;
	plist_save(&s_p5);
	plist_save(&s_p4);
}


/* The kernel's link key table (FUN_1104D8): 32 x {u64 address, u32 flags,
 * key[16], pad}; flag 0x8000 key set, 0x1000 BT link up. The key of one of
 * our pads that is connected is the key that pad has: take it when it
 * differs from the file (the kernel paired the pad again over BT, which the
 * plugin does not see), so the PS2 emulator gets it too. Only after ds5p's
 * import (import_left 0): until then VSH may still restore older keys. */
static int key_sync(void)
{
	uint64_t t, a, w[3];
	uint8_t key[16];
	int i, k, changed = 0;

	if ((uint32_t)lv2_peek(s_pctx + offsetof(struct ds5p_ctx, n_import)))   /* low word: import_left */
		return 0;
	t = lv2_peek(BT_KEYTAB_PP);
	if (!is_kptr(t))
		return 0;
	klist_load(&s_k5);
	klist_load(&s_k4);
	for (i = 0; i < 32; i++, t += 32) {
		struct klist *l = &s_k5;
		uint64_t tag;

		a = lv2_peek(t);
		if (!a)
			continue;
		tag = a;
		for (k = 0; k < s_nknown && s_known[k] != a; k++)
			;
		if (k == s_nknown) {
			for (k = 0; k < s_k5.n && memcmp(s_k5.keys + KEY_REC * k, &a, 8); k++)
				;
			if (k == s_k5.n) {                /* a DS4: tag with its PID */
				l = &s_k4;
				for (k = 0; k < s_nknown4 && (s_known4[k] & ADDR48) != a; k++)
					;
				if (k < s_nknown4)
					tag = s_known4[k];
				else {
					for (k = 0; k < s_k4.n; k++) {
						memcpy(&tag, s_k4.keys + KEY_REC * k, 8);
						if ((tag & ADDR48) == a)
							break;
					}
					if (k == s_k4.n)
						continue;
				}
			}
		}
		w[0] = lv2_peek(t + 8);                   /* flags in the high word */
		if ((w[0] & 0x0000900000000000ULL) != 0x0000900000000000ULL)
			continue;                         /* no key, or not connected */
		w[1] = lv2_peek(t + 16);
		w[2] = lv2_peek(t + 24);
		if (!((w[0] & 0xFFFFFFFFULL) | w[1] | w[2] >> 32))
			continue;
		memcpy(key, (uint8_t *)w + 4, 16);        /* entry bytes 12..27 */
		changed |= key_put(l, tag, key);
	}
	return changed;
}

/* the records of one key list into buf from record n on, newest first;
 * pid 0: the PID from the key's tag (DS4). Returns the new count. */
static int ne_records(uint8_t *buf, int n, const struct klist *l, const uint8_t *tpl, uint16_t pid)
{
	uint16_t sdp_len = (uint16_t)((tpl[0x76] << 8) | tpl[0x77]);
	uint64_t mac;
	uint16_t p;
	uint8_t *r;
	int j;

	if (!sdp_len || sdp_len > NE_REC - 0x22 || 0x78 + sdp_len > DS5P_TPL_SIZE)
		return n;
	for (j = l->n - 1; j >= 0 && n < DS5P_KNOWN; j--) {
		memcpy(&mac, l->keys + KEY_REC * j, 8);
		p = pid ? pid : (uint16_t)(mac >> 48);
		r = buf + NE_REC * n++;
		r[1] = (uint8_t)(mac >> 16); r[2] = (uint8_t)(mac >> 8); r[3] = (uint8_t)mac;
		r[4] = (uint8_t)(mac >> 24); r[6] = (uint8_t)(mac >> 40); r[7] = (uint8_t)(mac >> 32);
		r[8] = 0x05; r[9] = 0x4C; r[10] = (uint8_t)(p >> 8); r[11] = (uint8_t)p;
		r[12] = 0x40;                                 /* as the emulator's own pads */
		memcpy(r + 0x10, l->keys + KEY_REC * j + 8, 16);
		r[0x20] = (uint8_t)(sdp_len >> 8); r[0x21] = (uint8_t)sdp_len;
		memcpy(r + 0x22, tpl + 0x78, sdp_len);
	}
	return n;
}

static void netemu_save(void)
{
	static uint32_t s_tick;
	static uint32_t s_npair, s_npair4;
	static int s_once;
	uint8_t *buf = s_nebuf;
	uint64_t mac;
	uint32_t np;
	int n, fd, changed = 0;
	uint64_t written;

	if (!s_pctx)
		return;
	if (!s_once) {
		s_once = 1;
		klist_load(&s_k5);
		klist_load(&s_k4);
		changed = 1;                              /* write once per boot */
	}
	np = (uint32_t)lv2_peek(s_pctx + offsetof(struct ds5p_ctx, pair_ok));   /* low word: n_pair */
	if (np != s_npair) {                              /* a USB pairing: new key */
		s_npair = np;
		mac = lv2_peek(s_pctx + offsetof(struct ds5p_ctx, key_mac));
		if (mac) {
			uint64_t k2[2];

			k2[0] = lv2_peek(s_pctx + offsetof(struct ds5p_ctx, key));
			k2[1] = lv2_peek(s_pctx + offsetof(struct ds5p_ctx, key) + 8);
			changed |= key_put(&s_k5, mac, (const uint8_t *)k2);
		}
	}
	if (s_p4.ctx) {                                   /* a DS4 USB pairing (ds4p) */
		np = (uint32_t)lv2_peek(s_p4.ctx + offsetof(struct ds4p_ctx, pair_ok));   /* low word: n_pair */
		if (np != s_npair4) {
			s_npair4 = np;
			mac = lv2_peek(s_p4.ctx + offsetof(struct ds4p_ctx, key_mac));   /* | PID << 48 */
			if (mac & ADDR48) {
				uint64_t k2[2];

				k2[0] = lv2_peek(s_p4.ctx + offsetof(struct ds4p_ctx, key));
				k2[1] = lv2_peek(s_p4.ctx + offsetof(struct ds4p_ctx, key) + 8);
				changed |= key_put(&s_k4, mac, (const uint8_t *)k2);
			}
		}
	}
	if ((++s_tick & 63) == 0)
		changed |= key_sync();
	if (!changed)
		return;
	memset(buf, 0, sizeof s_nebuf);
	n = ne_records(buf, 0, &s_k5, s_tpl, 0x0CE6);
	n = ne_records(buf, n, &s_k4, s_tpl4, 0);
	if (cellFsOpen(DS45_NETEMU_FILE, CELL_FS_O_WRONLY | CELL_FS_O_CREAT |
	               CELL_FS_O_TRUNC, &fd, NULL, 0) != CELL_FS_SUCCEEDED)
		return;
	cellFsWrite(fd, buf, sizeof s_nebuf, &written);      /* free slots for the emulator */
	cellFsClose(fd);
	ds45_boot_mark_hex("netemu_pads", (uint32_t)n);
}
