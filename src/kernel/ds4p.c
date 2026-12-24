/*
 * ds4p payload (LV2 4.84 CEX, loaded by Cobra 0x6CE1 after ds5k, ds5p and
 * ds4k): USB pairing of the DualShock 4 through the kernel's pairing
 * manager, as ds5p does it for the DualSense. See ds5k.h (DS4P_*).
 *
 * The DS4 pairs with the PS Move's layout and length: GET feature 0x12
 * (device and host BD_ADDR, 16 bytes), SET feature 0x13 (host BD_ADDR + link
 * key, 0x17 bytes); 0x09 / 0x0A for the DualSense, 0x04 / 0x05 for the Move.
 * Its BT HID record comes from ds4_bt_record.bin (the DS4's own SDP record).
 *
 * The DualSense path stays ds5p's: the thunks give it the same answers, and
 * register / repair of every pad but the DS4 go on to ds5p's thunks.
 *
 * Cable handover, charge only and wake (as ds5p for the DualSense): ds4p
 * takes over ds5p's handover call (FUN_DBF34) and its LDD attach hook; a DS4
 * on USB is handled here, every other pad goes on to ds5p's. ds4k sees the
 * PS button of a charging DS4 and calls ds5p's wake (generic), which comes
 * back through the handover here (ds5p's wake_dev).
 *
 * Keys: the key of each USB pairing goes out to the plugin (key_mac, key),
 * and the keys the plugin keeps (itag, ikey: paired in the PS2 emulator or
 * by cable before) are registered as soon as BT is up, as ds5p does it.
 */
#include "kcommon.h"

static inline struct ds4p_ctx *pctx_of(u64 base)
{
	return (struct ds4p_ctx *)(base + DS4P_CTX_OFF);
}

__attribute__((noinline)) static void mac_key(u64 mac, u8 *k)
{
	k[0] = 0;
	k[1] = (u8)(mac >> 16); k[2] = (u8)(mac >> 8); k[3] = (u8)mac;
	k[4] = (u8)(mac >> 24); k[5] = 0;
	k[6] = (u8)(mac >> 40); k[7] = (u8)(mac >> 32);
}

/* Name, HID record and wake flag of a DS4 paired over USB, as ds5p's
 * put_record. tag: address | PID << 48 (0 = CUH-ZCT1). */
__attribute__((noinline)) static void put_record(u64 tag, u64 base)
{
	u64 mtx = U64(U64(DS5K_BTDB_MUTEX_PP, 0), 0);
	u64 db = U64(DS5K_BTDB_P, 0);
	u64 mac = tag & 0xFFFFFFFFFFFFULL;
	u16 pid = (u16)(tag >> 48);
	u8 *t = (u8 *)(base + DS4P_TPL_OFF);
	u8 k[8] __attribute__((aligned(8)));

	if (pid != 0x09CC)
		pid = 0x05C4;
	t[4] = (u8)(pid >> 8);
	t[5] = (u8)pid;
	mac_key(mac, k);
	CALL3(DS5K_OPD_LOCK, mtx, 0, 0);
	CALL4(DS5K_OPD_BT_NAME, db, (u64)k, base + DS4P_TPL_OFF + DS5P_NAME_OFF, 0x002508);
	CALL3(DS5K_OPD_BT_RECORD, db, (u64)k, base + DS4P_TPL_OFF);
	CALL3(DS5K_OPD_UNLOCK, mtx, 0, 0);
	CALL3(DS5K_OPD_BT_DEVINFO, mac, DS5K_BT_WAKE, 0);
}

__attribute__((noinline)) static void list_put(u64 *l, u32 *n, u64 v, u64 mask)
{
	u32 i;

	for (i = 0; i < *n && (l[i] & mask) != (v & mask); i++)
		;
	if (i < DS5P_KNOWN) {
		l[i] = v;
		if (i == *n)
			(*n)++;
	}
}

/* Pairing manager, DS4 registered over USB (reg_thunk): link key as
 * FUN_FB66C stores it, record from the DS4 template. */
__attribute__((noinline)) long ds4p_register(u64 addr, u64 cod, u64 pid, u64 key, u64 base)
{
	struct ds4p_ctx *c = pctx_of(base);
	const u8 *a = (const u8 *)addr;
	u64 mtx = U64(U64(DS5K_BTDB_MUTEX_PP, 0), 0);
	u8 k[8] __attribute__((aligned(8)));
	u64 mac, tag;
	u32 nk = DS5P_KNOWN;
	long r;

	if (!a || !key)
		return 0xFFFFFFFF80010002LL;
	mac = ((u64)a[0] << 40) | ((u64)a[1] << 32) | ((u64)a[2] << 24) |
	      ((u64)a[3] << 16) | ((u64)a[4] << 8) | a[5];
	mac_key(mac, k);
	CALL3(DS5K_OPD_LOCK, mtx, 0, 0);
	r = CALL4(DS5K_OPD_BT_KEY, U64(DS5K_BTKEYS_P, 0), (u64)k, cod, key);
	CALL3(DS5K_OPD_UNLOCK, mtx, 0, 0);
	if (r == 0) {
		tag = mac | (u64)(u16)pid << 48;
		for (nk = 0; nk < 16; nk++)
			c->key[nk] = ((const u8 *)key)[nk];
		c->key_mac = tag;            /* the plugin sees n_pair change */
		put_record(tag, base);
		for (nk = 0; nk < DS5P_KNOWN && c->keyed[nk]; nk++)
			;
		list_put(c->keyed, &nk, mac, ~0ULL);
		list_put(c->paired, &c->n_paired, tag, 0xFFFFFFFFFFFFULL);  /* the plugin saves it */
	}
	c->n_pair++;
	c->last_pair_ret = (s32)r;
	return (s32)r;
}

/* Pairing manager, DS4 or Edge paired with this host already: pair it
 * again unless it was paired by cable this boot (a fresh key heals a stale
 * one). The Edge is ds5p's (its keyed list, as ds5p_need_key). */
long ds4p_need_key(u64 obj, u64 base)
{
	struct ds4p_ctx *c = pctx_of(base);
	u64 mac = 0, *keyed = c->keyed;
	int i;

	if (U16(obj, 0x12) == 0x0DF2)
		keyed = ((struct ds5p_ctx *)c->p5)->keyed;
	for (i = 0; i < 6; i++)
		mac = (mac << 8) | B8(obj, 0x48 + i);
	if (!mac)
		return 0;
	for (i = 0; i < DS5P_KNOWN; i++)
		if (keyed[i] == mac)
			return 0;
	return 1;
}

/* link key table flags of a pad, 0 if it has no entry (as ds5p) */
__attribute__((noinline)) static u32 bt_flags(u64 mac)
{
	u64 t = U64(DS5K_BTTAB_P, 0);
	int i;

	for (i = 0; i < 32; i++, t += 32)
		if (U64(t, 0) == mac && *(volatile u32 *)(t + 8))
			return *(volatile u32 *)(t + 8);
	return 0;
}

/* timer: the records of the DS4s paired by cable before (the kernel keeps
 * only their link key across a reboot) and the keys the plugin keeps go in
 * as soon as the BT database is up, and again IMPORT_SETTLE rounds later, as
 * ds5p does it. The key of a pad that is connected stays. */
__attribute__((noinline)) void ds4p_import(u64 arg, u64 base)
{
	struct ds4p_ctx *c = pctx_of(base);
	int ready = B8(U64(DS5K_BT_READY_P, 0), 0), first, i;
	u64 a;

	(void)arg;
	if (!c->import_left)
		return;
	first = ready && c->import_left > IMPORT_SETTLE;
	if (first)
		c->import_left = IMPORT_SETTLE;
	else if (--c->import_left)
		goto again;
	for (i = 0; ready && i < DS5P_KNOWN; i++) {
		if (c->known[i]) {
			put_record(c->known[i], base);
			c->n_fix++;
		}
		a = c->itag[i] & 0xFFFFFFFFFFFFULL;
		if (!a || !(U64(c->ikey[i], 0) | U64(c->ikey[i], 8)) ||
		    (bt_flags(a) & DS5K_BT_CONNECTED))
			continue;
		a <<= 16;                   /* 6 bytes, high first */
		if (ds4p_register((u64)&a, 0x002508, c->itag[i] >> 48, (u64)c->ikey[i], base) == 0)
			c->n_import++;
	}
	if (!first)
		return;
again:
	CALL3(DS5K_OPD_TIMER, IMPORT_US, (u64)c->opd_import, 0);
}

/* ---- cable handover, charge only, wake (ds5p's, for the DS4) ---------- */

__attribute__((noinline)) static int is_ds4_pid(u16 pid)
{
	return pid == 0x05C4 || pid == 0x09CC;
}

/* the cable pads ds4p hands over: DS4 and DualSense Edge (ds5p takes only
 * 0CE6); 1 Edge, 2 DS4, 0 other */
__attribute__((noinline)) static int mine(u16 pid)
{
	return pid == 0x0DF2 ? 1 : is_ds4_pid(pid) ? 2 : 0;
}

/* family of a HID gamepad: 1 DualSense (an Edge paired by cable runs over
 * BT with the DualSense record, 0CE6), 2 DS4, 0 other */
__attribute__((noinline)) static int family(u64 dev)
{
	u16 pid = U16(dev, 0x2C);

	if (U16(dev, 0x2A) != 0x054C)
		return 0;
	return pid == 0x0CE6 ? 1 : mine(pid);
}

__attribute__((noinline)) static int on_usb(s32 id)
{
	u64 t = hid_transport(id), be;

	return t && U64(t, 0xC0) && (be = U64(U64(t, 0xC0), 0x40)) && U64(be, 0) == DS5K_USB_BACKEND;
}

/* BT address of a DS4 or Edge on USB, as the pairing manager read it
 * (feature 0x12 / 0x09); its HID id differs from the gamepad's, both share
 * the transport */
__attribute__((noinline)) static u64 usb_bdaddr(s32 id)
{
	u64 t = hid_transport(id), tbl = U64(DS5K_PM_TABLE_P, 0), o, mac = 0;
	int i, k;

	if (!t || !tbl)
		return 0;
	for (i = 0; i < 8; i++) {
		o = U64(tbl, 16 * i + 8);
		if (!o || B8(o, 8) != 0 || !mine(U16(o, 0x12)))
			continue;
		if (U64(hid_transport(S32(o, 0xC)), 0xC0) != U64(t, 0xC0))
			continue;
		for (k = 0; k < 6; k++)
			mac = (mac << 8) | B8(o, 0x48 + k);
		return mac;
	}
	return 0;
}

/* In place of ds5p's handover ("bl FUN_D4E9C" in FUN_DBF34, LDD lock held):
 * a USB DS4 whose BT twin is registered takes the twin's index and handle,
 * the twin's BT link drops; without a twin it charges only until the PS
 * button. Every other pad: ds5p's handover. */
long ds4p_handover(u64 ldd, u64 type, s64 idx, u64 info, u64 base)
{
	struct ds4p_ctx *c = pctx_of(base);
	struct ds5p_ctx *p = (struct ds5p_ctx *)c->p5;
	u64 act = U64(ldd, 0x68), pool = U64(ldd, 0x60), reg = U64(ldd, 0x70);
	u32 n = *(volatile u32 *)(ldd + 0x40), b;
	int u = (signed char)idx;
	u64 dev = (u >= 0 && (u32)u < n) ? U64(act, 8 * u) : 0, t, mac;
	volatile u32 *cnt;
	u32 opens;

	if (!dev || U16(dev, 0x2A) != 0x054C || !mine(U16(dev, 0x2C)) || !on_usb(S32(dev, DEV_ID)))
		return CALL4(c->opd_hand_next, ldd, type, (u64)idx, info);
	mac = usb_bdaddr(S32(dev, DEV_ID));
	for (b = 0; mac && b < n; b++) {
		t = U64(act, 8 * b);
		if (!t || t == dev || family(t) != family(dev) ||
		    B8(t, 0x20) != 2 || B8(t, 0x54) || !B8(t, 0x15) || !U64(reg, 8 * b) ||
		    resolve_bdaddr(S32(t, DEV_ID)) != mac)
			continue;
		U64(act, 8 * b) = dev;       /* pool[i] == act[i] (FUN_D4C3C) */
		U64(act, 8 * u) = t;
		U64(pool, 8 * b) = dev;
		U64(pool, 8 * u) = t;
		B8(dev, 0x14) = (u8)b;
		B8(t, 0x14) = (u8)u;
		B8(t, 0x15) = 0;             /* twin: no unregister on its detach */
		B8(t, 0x54) = 1;
		if ((opens = *(volatile u32 *)(t + 0x10)) != 0) {
			CALL3(DS5K_OPD_HGM_OPEN, dev, 0, 0);
			*(volatile u32 *)(dev + 0x10) = opens;
			*(volatile u32 *)(t + 0x10) = 0;
		}
		cnt = (volatile u32 *)U64(DS5K_HGM_COUNT_P, 0);
		if (*cnt)
			(*cnt)--;                /* FUN_DBF34 counted the pad again */
		sync();
		CALL3(DS5K_OPD_BT_DROP, CALL3(DS5K_OPD_HID_REF, (u64)S32(t, DEV_ID), 0, 0), 1, 0);
		c->n_takeover++;
		return 0;
	}
	if (p->wake_dev != dev) {        /* no twin: charge only until the PS button */
		B8(dev, DEV_UNREG) = 1;
		cnt = (volatile u32 *)U64(DS5K_HGM_COUNT_P, 0);
		if (*cnt)
			(*cnt)--;
		CALL3(DS5K_OPD_HGM_OPEN, dev, 0, 0);
		return 0;
	}
	p->wake_dev = 0;
	return CALL4(DS5K_OPD_HGM_REG, ldd, type, (u64)idx, info);
}

/* USB DS4: attach once the pairing manager knows its BT address, so the
 * handover can find its BT twin (or after DEFER_ROUNDS), as ds5p */
__attribute__((noinline)) static long usb_decide(struct ds4p_ctx *c, s32 id)
{
	if (!usb_bdaddr(id) && c->defer_left) {
		c->defer_left--;
		if (CALL3(DS5K_OPD_TIMER, DEFER_US, (u64)c->opd_defer, (u64)id) == 0)
			return 0;
	}
	return CALL3(DS5K_OPD_ATTACH, c->attach_obj, (u64)id, 0);
}

/* HID gamepad LDD attach (class vtable +0x60), in place of ds5p's */
long ds4p_attach(u64 ldd, s32 id, u64 base)
{
	struct ds4p_ctx *c = pctx_of(base);
	u8 info[64] __attribute__((aligned(8)));

	if (on_usb(id) && CALL3(DS5K_OPD_HID_INFO, (u64)id, (u64)info, 0) == 0 &&
	    info[14] == 0x05 && info[15] == 0x4C &&
	    mine((u16)(info[16] << 8 | info[17]))) {
		c->attach_obj = ldd;
		c->defer_left = DEFER_ROUNDS;
		return usb_decide(c, id);
	}
	return CALL3(c->prev_attach, ldd, (u64)id, 0);
}

void ds4p_defer(s32 id, u64 base)
{
	usb_decide(pctx_of(base), id);
}

/* one copy each of the word patch (with its cache flush) and the OPD set */
static __attribute__((noinline)) void pw(u64 addr, u32 val)
{
	patch32(addr, val);
}

static __attribute__((noinline)) void so(u64 *opd, u64 entry)
{
	set_opd(opd, entry);
}

__attribute__((noinline)) static u32 branch(u64 from, u64 to, int link)
{
	s64 d = (s64)(to - from);

	if (d >= 0x2000000 || d < -0x2000000)
		return 0;
	return 0x48000000U | ((u32)d & 0x03FFFFFCU) | (link ? 1 : 0);
}

/* target of the branch at site if it is one (link as given) into ds5p's code */
__attribute__((noinline)) static u64 into_ds5p(u64 site, int link, u64 p5)
{
	u32 w = *(volatile u32 *)site;
	s64 d;

	if ((w & 0xFC000003U) != (0x48000000U | (link ? 1U : 0U)))
		return 0;
	d = (s64)(w & 0x03FFFFFCU);
	if (d & 0x02000000)
		d -= 0x04000000;
	site += (u64)d;
	return site >= p5 && site < p5 + DS5P_TPL_OFF ? site : 0;
}

long ds4p_entry(u64 base, u64 *stubs)
{
	_Static_assert(__builtin_offsetof(struct ds4p_ctx, reg_next) == DS4P_REGNEXT &&
	               __builtin_offsetof(struct ds4p_ctx, repair_next) == DS4P_REPNEXT, "DS4P_*NEXT");
	_Static_assert(DS4P_TPL_OFF + DS5P_TPL_SIZE <= DS4P_CTX_OFF &&
	               DS4P_CTX_OFF + sizeof(struct ds4p_ctx) <= DS5K_BIN_SIZE, "ctx layout");
	struct ds4p_ctx *c = pctx_of(base);
	const u8 *t = (const u8 *)(base + DS4P_TPL_OFF);
	u64 opd = U64(DS5K_VTABLE, DS5K_VT_REPORT), k, p5;
	struct ds5p_ctx *p;
	u32 w[6];

	if (c->magic == DS4P_MAGIC)
		return -1;
	c->magic = DS4P_MAGIC;
	c->base = base;
	/* ds5k's ctx (under ds4k's hooks), then ds5p's: its wake OPD is in ds5k's */
	if (U64(opd - __builtin_offsetof(struct ds4k_ctx, opd_report), 0) == DS4K_MAGIC)
		k = U64(opd - __builtin_offsetof(struct ds4k_ctx, opd_report), __builtin_offsetof(struct ds4k_ctx, k));
	else
		k = opd - __builtin_offsetof(struct ds5k_ctx, opd_report);
	if (opd == DS5K_OPD_REPORT || ((struct ds5k_ctx *)k)->magic != DS5K_MAGIC ||
	    !((struct ds5k_ctx *)k)->wake)
		return -2;
	p = (struct ds5p_ctx *)(((struct ds5k_ctx *)k)->wake - __builtin_offsetof(struct ds5p_ctx, opd_wake));
	if (p->magic != DS5P_MAGIC || !p->pair_ok)
		return -3;
	p5 = p->base;
	c->reg_next = into_ds5p(DS5K_PM_REGISTER, 1, p5);
	c->repair_next = into_ds5p(DS5K_PM_PAIRED, 0, p5);
	w[0] = branch(DS5K_PM_MATCH_B, base + stubs[1], 0);
	w[1] = branch(DS5K_PM_GETID, base + stubs[2], 1);
	w[2] = branch(DS5K_PM_SETID, base + stubs[3], 1);
	w[3] = branch(DS5K_PM_DONE, base + stubs[4], 0);
	w[4] = branch(DS5K_PM_REGISTER, base + stubs[5], 1);
	w[5] = branch(DS5K_PM_PAIRED, base + stubs[6], 0);
	if (!c->reg_next || !c->repair_next ||
	    !into_ds5p(DS5K_PM_MATCH_B, 0, p5) || !into_ds5p(DS5K_PM_GETID, 1, p5) ||
	    !into_ds5p(DS5K_PM_SETID, 1, p5) || !into_ds5p(DS5K_PM_DONE, 0, p5) ||
	    !w[0] || !w[1] || !w[2] || !w[3] || !w[4] || !w[5] ||
	    t[0] != 1 || t[2] != 0x05 || t[3] != 0x4C || t[4] != 0x05 || t[5] != 0xC4)
		return -4;
	/* FUN_E3D00 waits until VSH has given flags for a VID/PID: as ds5p */
	CALL4(DS5K_OPD_PM_FLAGS, 0x054C, 0x05C4, 1, 1);
	CALL4(DS5K_OPD_PM_FLAGS, 0x054C, 0x09CC, 1, 1);
	CALL4(DS5K_OPD_PM_FLAGS, 0x054C, 0x0DF2, 1, 1);    /* DualSense Edge */
	so(c->opd_import, base + stubs[0]);
	c->p5 = (u64)p;                  /* ds4p_need_key (Edge), handover */
	sync();
	pw(DS5K_PM_GETID, w[1]);
	pw(DS5K_PM_SETID, w[2]);
	pw(DS5K_PM_DONE, w[3]);
	pw(DS5K_PM_REGISTER, w[4]);
	pw(DS5K_PM_PAIRED, w[5]);
	pw(DS5K_PM_MATCH_B, w[0]);
	c->pair_ok = 1;
	c->import_left = IMPORT_ROUNDS;
	ds4p_import(0, base);
	/* handover and attach: only over ds5p's own hooks */
	{
		u64 hn = into_ds5p(DS5K_HGM_REG_CALL, 1, p5);
		u32 wh = branch(DS5K_HGM_REG_CALL, base + stubs[7], 1);
		if (p->have_ds5k && hn && wh &&
		    U64(DS5K_LDD_VTABLE, DS5K_LDD_VT_ATTACH) == (u64)p->opd_attach) {
			so(c->opd_hand_next, hn);
			c->prev_attach = (u64)p->opd_attach;
			so(c->opd_attach, base + stubs[8]);
			so(c->opd_defer, base + stubs[9]);
			sync();
			pw(DS5K_HGM_REG_CALL, wh);
			U64(DS5K_LDD_VTABLE, DS5K_LDD_VT_ATTACH) = (u64)c->opd_attach;
			c->have_hand = 1;
		}
	}
	return 0;
}
