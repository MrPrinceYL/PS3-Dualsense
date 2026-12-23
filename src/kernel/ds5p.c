/*
 * ds5p payload (LV2 4.84 CEX, loaded by Cobra 0x6CE1 after ds5k): USB
 * pairing of the DualSense through the kernel's pairing manager, and the
 * DS3-like cable handover. See ds5k.h ("USB pairing").
 */
#include "kcommon.h"

static inline struct ds5p_ctx *pctx_of(u64 base)
{
	return (struct ds5p_ctx *)(base + DS5P_CTX_OFF);
}

/* BT address of a DualSense on USB, as the pairing manager read it (feature
 * 0x09). Its HID id differs from the gamepad's; both share the transport. */
static u64 usb_bdaddr(s32 id)
{
	u64 t = hid_transport(id), tbl = U64(DS5K_PM_TABLE_P, 0), o, mac = 0;
	int i, k;

	if (!t || !tbl)
		return 0;
	for (i = 0; i < 8; i++) {
		o = U64(tbl, 16 * i + 8);
		if (!o || B8(o, 8) != 0 || U16(o, 0x12) != 0x0CE6)
			continue;
		if (U64(hid_transport(S32(o, 0xC)), 0xC0) != U64(t, 0xC0))
			continue;
		for (k = 0; k < 6; k++)
			mac = (mac << 8) | B8(o, 0x48 + k);
		return mac;
	}
	return 0;
}

static int on_usb(s32 id)
{
	u64 t = hid_transport(id), be;

	return t && U64(t, 0xC0) && (be = U64(U64(t, 0xC0), 0x40)) && U64(be, 0) == DS5K_USB_BACKEND;
}

/* Replaces "bl FUN_D4E9C" in FUN_DBF34: registration of a HID gamepad with
 * the system. VSH binds the port to that registration (handle + index); the
 * kernel's DS3 driver keeps the port on a cable plug by giving the USB pad
 * the BT pad's handle (FUN_28BA00). Same here: a USB DualSense whose BT twin
 * is registered takes the twin's index and handle, the twin's BT link drops.
 * Called with the LDD lock held. */
long ds5p_handover(u64 ldd, u64 type, s64 idx, u64 info, u64 base)
{
	u64 act = U64(ldd, 0x68), pool = U64(ldd, 0x60), reg = U64(ldd, 0x70);
	u32 n = *(volatile u32 *)(ldd + 0x40), b;
	int u = (signed char)idx;
	u64 dev = (u >= 0 && (u32)u < n) ? U64(act, 8 * u) : 0, t, mac;
	volatile u32 *cnt;
	u32 opens;

	if (!dev || U16(dev, 0x2A) != 0x054C || U16(dev, 0x2C) != 0x0CE6 ||
	    !on_usb(S32(dev, DEV_ID)))
		goto normal;
	mac = usb_bdaddr(S32(dev, DEV_ID));
	for (b = 0; mac && b < n; b++) {
		t = U64(act, 8 * b);
		if (!t || t == dev || U16(t, 0x2A) != 0x054C || U16(t, 0x2C) != 0x0CE6 ||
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
		/* VSH opened the twin, not this pad: open it (starts its reports)
		 * and move the open count over, VSH's close lands here */
		if ((opens = *(volatile u32 *)(t + 0x10)) != 0) {
			CALL3(DS5K_OPD_HGM_OPEN, dev, 0, 0);  /* not open yet */
			*(volatile u32 *)(dev + 0x10) = opens;
			*(volatile u32 *)(t + 0x10) = 0;
		}
		cnt = (volatile u32 *)U64(DS5K_HGM_COUNT_P, 0);
		if (*cnt)
			(*cnt)--;                /* FUN_DBF34 counted the pad again */
		sync();
		CALL3(DS5K_OPD_BT_DROP, CALL3(DS5K_OPD_HID_REF, (u64)S32(t, DEV_ID), 0, 0), 1, 0);
		pctx_of(base)->n_takeover++;
		return 0;
	}
	/* no BT twin: like a DS3 on the cable, charge only until the PS button
	 * (ds5k sees it and calls wake). Kept open for its reports. */
	if (pctx_of(base)->wake_dev != dev) {
		B8(dev, DEV_UNREG) = 1;
		cnt = (volatile u32 *)U64(DS5K_HGM_COUNT_P, 0);
		if (*cnt)
			(*cnt)--;                /* FUN_DBF34 counted it */
		CALL3(DS5K_OPD_HGM_OPEN, dev, 0, 0);
		return 0;
	}
	pctx_of(base)->wake_dev = 0;
normal:
	return CALL4(DS5K_OPD_HGM_REG, ldd, type, (u64)idx, info);
}

/* PS button on a pad that is off (from ds5k, timer context): register it.
 * FUN_DBF34 takes the LDD lock and calls the handover hook above. */
void ds5p_wake(u64 dev, u64 base)
{
	if (hgm_index(dev) >= 0 && B8(dev, DEV_UNREG)) {
		pctx_of(base)->wake_dev = dev;
		CALL3(DS5K_OPD_HGM_SETUP, U64(dev, 8), dev, 0);
	}
}

/* USB DualSense: attach once the pairing manager knows its BT address, so
 * the handover can find its BT twin (or after DEFER_ROUNDS). */
static long usb_decide(struct ds5p_ctx *c, s32 id)
{
	if (!usb_bdaddr(id) && c->defer_left) {
		c->defer_left--;
		if (CALL3(DS5K_OPD_TIMER, DEFER_US, (u64)c->opd_defer, (u64)id) == 0)
			return 0;
	}
	return CALL3(DS5K_OPD_ATTACH, c->attach_obj, (u64)id, 0);
}

/* HID gamepad LDD attach (class vtable +0x60) */
long ds5p_attach(u64 ldd, s32 id, u64 base)
{
	struct ds5p_ctx *c = pctx_of(base);
	u8 info[64] __attribute__((aligned(8)));

	if (on_usb(id) && CALL3(DS5K_OPD_HID_INFO, (u64)id, (u64)info, 0) == 0 &&
	    info[14] == 0x05 && info[15] == 0x4C && info[16] == 0x0C && info[17] == 0xE6) {
		c->attach_obj = ldd;
		c->defer_left = DEFER_ROUNDS;
		return usb_decide(c, id);
	}
	return CALL3(DS5K_OPD_ATTACH, ldd, (u64)id, 0);
}

void ds5p_defer(s32 id, u64 base)
{
	usb_decide(pctx_of(base), id);
}

static void mac_key(u64 mac, u8 *k)
{
	k[0] = 0;
	k[1] = (u8)(mac >> 16); k[2] = (u8)(mac >> 8); k[3] = (u8)mac;
	k[4] = (u8)(mac >> 24); k[5] = 0;
	k[6] = (u8)(mac >> 40); k[7] = (u8)(mac >> 32);
}

/* Name, HID record and wake flag of a DualSense paired over USB. The kernel
 * keeps only the link key across a reboot (VSH restores it); without the
 * record the BT pad never attaches. */
static void put_record(u64 mac, u64 base)
{
	u64 mtx = U64(U64(DS5K_BTDB_MUTEX_PP, 0), 0);
	u64 db = U64(DS5K_BTDB_P, 0);
	u8 k[8] __attribute__((aligned(8)));

	mac_key(mac, k);
	CALL3(DS5K_OPD_LOCK, mtx, 0, 0);
	CALL4(DS5K_OPD_BT_NAME, db, (u64)k, base + DS5P_TPL_OFF + DS5P_NAME_OFF, 0x002508);
	CALL3(DS5K_OPD_BT_RECORD, db, (u64)k, base + DS5P_TPL_OFF);
	CALL3(DS5K_OPD_UNLOCK, mtx, 0, 0);
	/* like a pad registered in the settings: the PS button wakes the
	 * console (FUN_11215C puts 0x4000 devices in the standby filter) */
	CALL3(DS5K_OPD_BT_DEVINFO, mac, DS5K_BT_WAKE, 0);
}

/* Pairing manager, DualSense registered over USB (see ds5k.h): link key
 * and name as FUN_FB66C stores them, record from the BT template. */
__attribute__((noinline)) long ds5p_register(u64 addr, u64 cod, u64 name, u64 key, u64 base)
{
	struct ds5p_ctx *c = pctx_of(base);
	const u8 *a = (const u8 *)addr;
	u64 mtx = U64(U64(DS5K_BTDB_MUTEX_PP, 0), 0);
	u8 k[8] __attribute__((aligned(8)));
	u64 mac;
	long r;
	u32 i;

	(void)name;
	if (!a || !key)
		return 0xFFFFFFFF80010002LL;
	mac = ((u64)a[0] << 40) | ((u64)a[1] << 32) | ((u64)a[2] << 24) |
	      ((u64)a[3] << 16) | ((u64)a[4] << 8) | a[5];
	mac_key(mac, k);
	CALL3(DS5K_OPD_LOCK, mtx, 0, 0);
	r = CALL4(DS5K_OPD_BT_KEY, U64(DS5K_BTKEYS_P, 0), (u64)k, cod, key);
	CALL3(DS5K_OPD_UNLOCK, mtx, 0, 0);
	if (r == 0) {
		for (i = 0; i < 16; i++)
			c->key[i] = ((const u8 *)key)[i];
		c->key_mac = mac;            /* the plugin sees n_pair change */
		for (i = 0; i < DS5P_KNOWN && c->keyed[i] && c->keyed[i] != mac; i++)
			;
		if (i < DS5P_KNOWN)
			c->keyed[i] = mac;
		put_record(mac, base);
		for (i = 0; i < c->n_paired && c->paired[i] != mac; i++)
			;
		if (i == c->n_paired && i < DS5P_KNOWN)
			c->paired[c->n_paired++] = mac;   /* the plugin saves it */
	}
	c->n_pair++;
	c->last_pair_ret = (s32)r;
	return (s32)r;
}

/* Pairing manager, DualSense paired with this host already: pair it again
 * unless it was paired by cable this boot (from repair_thunk), as the PS2
 * emulator does (nex_need_key). A fresh key on the first plug of a boot
 * heals any stale one, and ds5p hands it over to the plugin. */
long ds5p_need_key(u64 obj, u64 base)
{
	struct ds5p_ctx *c = pctx_of(base);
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

/* link key table flags of a pad, 0 if it has no entry */
static u32 bt_flags(u64 mac)
{
	u64 t = U64(DS5K_BTTAB_P, 0);
	int i;

	for (i = 0; i < 32; i++, t += 32)
		if (U64(t, 0) == mac && *(volatile u32 *)(t + 8))
			return *(volatile u32 *)(t + 8);
	return 0;
}

/* timer: wait for the BT database (VSH sets it up after the plugin starts).
 * A pad that woke the console connects about a second after that, before
 * VSH restores its keys and records: with no key the kernel pairs it again
 * over BT (a key the PS2 emulator lacks), with no record no HID gamepad
 * comes up. So each pad's record, and the key of its last pairing (by cable
 * or in the PS2 emulator, from the plugin), go in as soon as the database is
 * up, and again IMPORT_SETTLE rounds later over what VSH restored. The key
 * of a pad that is connected stays: it is the one that pad has. */
void ds5p_import(u64 arg, u64 base)
{
	struct ds5p_ctx *c = pctx_of(base);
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
		if (c->known[i]) {          /* paired by cable: the kernel keeps only the key */
			put_record(c->known[i], base);
			c->n_fix++;
		}
		a = c->keyed[i];
		if (!a || !(U64(c->ikey[i], 0) | U64(c->ikey[i], 8)) ||
		    (bt_flags(a) & DS5K_BT_CONNECTED))
			continue;
		a <<= 16;                   /* 6 bytes, high first */
		if (ds5p_register((u64)&a, 0x002508, 0, (u64)c->ikey[i], base) == 0)
			c->n_import++;
	}
	if (!first) {
		for (i = 0; i < DS5P_KNOWN; i++)    /* from now on: paired by cable this boot */
			c->keyed[i] = 0;
		return;
	}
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

static int install_pairing(u64 base, u64 *stubs)
{
	u32 w_match = branch(DS5K_PM_MATCH_B, base + stubs[3], 0);
	u32 w_getid = branch(DS5K_PM_GETID, base + stubs[4], 1);
	u32 w_setid = branch(DS5K_PM_SETID, base + stubs[5], 1);
	u32 w_done = branch(DS5K_PM_DONE, base + stubs[6], 0);
	u32 w_reg = branch(DS5K_PM_REGISTER, base + stubs[7], 1);
	u32 w_rec = branch(DS5K_BT_SETREC, base + stubs[9], 1);
	u32 w_paired = branch(DS5K_PM_PAIRED, base + stubs[13], 0);
	const u8 *t = (const u8 *)(base + DS5P_TPL_OFF);

	if (!w_match || !w_getid || !w_setid || !w_done || !w_reg || !w_rec || !w_paired ||
	    t[0] != 1 || t[2] != 0x05 || t[3] != 0x4C || t[4] != 0x0C || t[5] != 0xE6 ||
	    *(volatile u32 *)DS5K_PM_MATCH_BNE != 0x409EFF8CU ||
	    *(volatile u32 *)DS5K_PM_MATCH_B != 0x4BFFFFBCU ||
	    *(volatile u32 *)DS5K_PM_GETID != 0x38000004U ||
	    *(volatile u32 *)DS5K_PM_SETID != 0x38000005U ||
	    *(volatile u32 *)DS5K_PM_DONE != 0x4BFFEF2CU ||
	    *(volatile u32 *)DS5K_PM_REGISTER != 0x48017845U ||
	    *(volatile u32 *)DS5K_BT_SETREC != 0x48001485U ||
	    *(volatile u32 *)DS5K_PM_PAIRED != 0x4BFFFF18U)
		return 0;
	/* FUN_E3D00 waits until VSH has given flags for a VID/PID: give ours
	 * (FUN_E5AB4: f8, f9, as VSH gives the motion controller) */
	CALL4(DS5K_OPD_PM_FLAGS, 0x054C, 0x0CE6, 1, 1);   /* as the Move: f9 = wake-capable record */
	patch32(DS5K_PM_GETID, w_getid);
	patch32(DS5K_PM_SETID, w_setid);
	patch32(DS5K_PM_DONE, w_done);
	patch32(DS5K_PM_REGISTER, w_reg);
	patch32(DS5K_BT_SETREC, w_rec);
	patch32(DS5K_PM_PAIRED, w_paired);
	patch32(DS5K_PM_MATCH_B, w_match);
	patch32(DS5K_PM_MATCH_BNE, 0x419EFFC0U);      /* beq cr7,0xE2F1C */
	return 1;
}


long pair_entry(u64 base, u64 *stubs)
{
	_Static_assert(__builtin_offsetof(struct ds5p_ctx, n_fix) == DS5P_NFIX, "DS5P_NFIX");
	_Static_assert(DS5P_TPL_OFF + DS5P_TPL_SIZE <= DS5P_CTX_OFF &&
	               DS5P_CTX_OFF + sizeof(struct ds5p_ctx) <= DS5K_BIN_SIZE, "ctx layout");
	struct ds5p_ctx *c = pctx_of(base);
	struct ds5k_ctx *k;
	u64 opd;

	if (c->magic == DS5P_MAGIC)
		return -1;              /* known[] may be filled in; the rest is zero */
	c->magic = DS5P_MAGIC;
	c->base = base;
	c->pair_ok = install_pairing(base, stubs);
	if (c->pair_ok) {
		set_opd(c->opd_import, base + stubs[14]);
		sync();
		c->import_left = IMPORT_ROUNDS;
		ds5p_import(0, base);
	}
	/* ds5k's context: its report OPD sits in the HID gamepad vtable */
	opd = U64(DS5K_VTABLE, DS5K_VT_REPORT);
	k = (struct ds5k_ctx *)(opd - __builtin_offsetof(struct ds5k_ctx, opd_report));
	if (opd != DS5K_OPD_REPORT && k->magic == DS5K_MAGIC &&
	    *(volatile u32 *)DS5K_HGM_REG_CALL == DS5K_HGM_REG_WORD) {
		u32 w = branch(DS5K_HGM_REG_CALL, base + stubs[8], 1);
		if (w && U64(DS5K_LDD_VTABLE, DS5K_LDD_VT_ATTACH) == DS5K_OPD_ATTACH) {
			set_opd(c->opd_attach, base + stubs[10]);
			set_opd(c->opd_defer, base + stubs[11]);
			set_opd(c->opd_wake, base + stubs[12]);
			sync();
			patch32(DS5K_HGM_REG_CALL, w);
			U64(DS5K_LDD_VTABLE, DS5K_LDD_VT_ATTACH) = (u64)c->opd_attach;
			k->wake = (u64)c->opd_wake;
			c->k = (u64)k;
			c->have_ds5k = 1;
		}
	}
	return c->pair_ok ? 0 : 1;
}
