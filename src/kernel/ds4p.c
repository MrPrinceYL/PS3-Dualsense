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
 */
#include "kcommon.h"

static inline struct ds4p_ctx *pctx_of(u64 base)
{
	return (struct ds4p_ctx *)(base + DS4P_CTX_OFF);
}

static void mac_key(u64 mac, u8 *k)
{
	k[0] = 0;
	k[1] = (u8)(mac >> 16); k[2] = (u8)(mac >> 8); k[3] = (u8)mac;
	k[4] = (u8)(mac >> 24); k[5] = 0;
	k[6] = (u8)(mac >> 40); k[7] = (u8)(mac >> 32);
}

/* Name, HID record and wake flag of a DS4 paired over USB, as ds5p's
 * put_record. tag: address | PID << 48 (0 = CUH-ZCT1). */
static void put_record(u64 tag, u64 base)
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

static void list_put(u64 *l, u32 *n, u64 v, u64 mask)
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
long ds4p_register(u64 addr, u64 cod, u64 pid, u64 key, u64 base)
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

/* Pairing manager, DS4 paired with this host already: pair it again unless
 * it was paired by cable this boot (a fresh key heals a stale one) */
long ds4p_need_key(u64 obj, u64 base)
{
	struct ds4p_ctx *c = pctx_of(base);
	u64 mac = 0;
	int i;

	for (i = 0; i < 6; i++)
		mac = (mac << 8) | B8(obj, 0x48 + i);
	if (!mac)
		return 0;
	for (i = 0; i < DS5P_KNOWN; i++)
		if (c->keyed[i] == mac)
			return 0;
	return 1;
}

/* timer: the records of the DS4s paired by cable before (the kernel keeps
 * only their link key across a reboot) go in as soon as the BT database is
 * up, and again IMPORT_SETTLE rounds later, as ds5p does it */
void ds4p_import(u64 arg, u64 base)
{
	struct ds4p_ctx *c = pctx_of(base);
	int ready = B8(U64(DS5K_BT_READY_P, 0), 0), first, i;

	(void)arg;
	if (!c->import_left)
		return;
	first = ready && c->import_left > IMPORT_SETTLE;
	if (first)
		c->import_left = IMPORT_SETTLE;
	else if (--c->import_left)
		goto again;
	for (i = 0; ready && i < DS5P_KNOWN; i++)
		if (c->known[i]) {
			put_record(c->known[i], base);
			c->n_fix++;
		}
	if (!first)
		return;
again:
	CALL3(DS5K_OPD_TIMER, IMPORT_US, (u64)c->opd_import, 0);
}

static u32 branch(u64 from, u64 to, int link)
{
	s64 d = (s64)(to - from);

	if (d >= 0x2000000 || d < -0x2000000)
		return 0;
	return 0x48000000U | ((u32)d & 0x03FFFFFCU) | (link ? 1 : 0);
}

/* target of the branch at site if it is one (link as given) into ds5p's code */
static u64 into_ds5p(u64 site, int link, u64 p5)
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
	set_opd(c->opd_import, base + stubs[0]);
	sync();
	patch32(DS5K_PM_GETID, w[1]);
	patch32(DS5K_PM_SETID, w[2]);
	patch32(DS5K_PM_DONE, w[3]);
	patch32(DS5K_PM_REGISTER, w[4]);
	patch32(DS5K_PM_PAIRED, w[5]);
	patch32(DS5K_PM_MATCH_B, w[0]);
	c->pair_ok = 1;
	c->import_left = IMPORT_ROUNDS;
	ds4p_import(0, base);
	return 0;
}
