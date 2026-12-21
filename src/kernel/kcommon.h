/* Shared by the ds5k and ds5p payloads: kernel access helpers. */
#ifndef KCOMMON_H
#define KCOMMON_H
#include "ds5k.h"

typedef long (*fn3)(u64, u64, u64);
typedef long (*fn4)(u64, u64, u64, u64);
typedef long (*fn5)(u64, u64, u64, u64, u64);
typedef long (*fn6)(u64, u64, u64, u64, u64, u64);

#define CALL3(o, a, b, c)          ((fn3)(o))((u64)(a), (u64)(b), (u64)(c))
#define CALL4(o, a, b, c, d)       ((fn4)(o))((u64)(a), (u64)(b), (u64)(c), (u64)(d))
#define CALL5(o, a, b, c, d, e)    ((fn5)(o))((u64)(a), (u64)(b), (u64)(c), (u64)(d), (u64)(e))
#define CALL6(o, a, b, c, d, e, f) ((fn6)(o))((u64)(a), (u64)(b), (u64)(c), (u64)(d), (u64)(e), (u64)(f))

#define B8(p, o)  (*(volatile u8 *)((u64)(p) + (o)))
#define U16(p, o) (*(volatile u16 *)((u64)(p) + (o)))
#define S32(p, o) (*(volatile s32 *)((u64)(p) + (o)))
#define U64(p, o) (*(volatile u64 *)((u64)(p) + (o)))

#define TB_PER_MS   79800ULL          /* timebase 79.8 MHz */
#define SEND_GAP_MS 10
#define INIT_GAP_MS 1000
#define OUT_LEN     78                /* 0x31: id, seq, tag, 47 common, 24 pad, crc */

/* device object (FUN_DA7BC and friends) */
#define DEV_UNREG   0x54   /* u8: not registered with VSH */
#define DEV_ID      0x18   /* s32 HID device id for FUN_D06D4 */
#define DEV_VID     0x2A
#define DEV_PID     0x2C
#define DEV_CAP68   0x6B   /* bit 0x10, 0x20: use the +0x70 capability bits */
#define DEV_CAP70   0x70   /* 1 press, 2 sensor, 8 actuator */
#define DEV_NEWDATA 0xD1
#define DEV_STATE   0xB0   /* -> decoded state, u32 0: buttons (0x1000 PS) */
#define DEV_PSFLAG  0x2F4  /* u8: PS pressed, read by the system read path */
#define DEV_RUMBLE  0x310  /* set by ioctl 0xB, cleared by us */
#define DEV_RUMBLE_OK 0x311
#define DEV_KOUT_OK 0x312  /* kernel's own (foreign-format) rumble sender: keep 0 */
#define DEV_MOTORS  0x357  /* small, large */

static inline u64 timebase(void)
{
	u64 tb;
	__asm__ volatile("mftb %0" : "=r"(tb));
	return tb;
}

static inline void sync(void)
{
	__asm__ volatile("sync" ::: "memory");
}

static __attribute__((noinline, unused)) u64 hid_transport(s32 id)
{
	u64 o, b, e, ent, lb, le, t;

	o = U64(U64(DS5K_HIDLIST_PP, 0), 0);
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

/* BT address (0x0000AABBCCDDEEFF) of the HID device with this id: HID
 * transport list (as FUN_CE988 walks it) -> BT backend -> link (FUN_FA52C,
 * as the kernel's own send path does). */
static __attribute__((noinline, unused)) u64 resolve_bdaddr(s32 id)
{
	u64 t = hid_transport(id), be, link = 0;

	if (!t || !U64(t, 0xC0))
		return 0;
	be = U64(U64(t, 0xC0), 0x40);
	if (!be || U64(be, 0) != DS5K_K(0x3578A8) ||   /* BT backend only */
	    CALL3(DS5K_OPD_BT_LINK, be, (u64)&link, 0) || !link)
		return 0;
	link = U64(link, 8);
	if (!link)
		return 0;
	return ((u64)U16(link, 0xE) << 32) | ((u64)B8(link, 0xC) << 24) |
	       (*(volatile u32 *)(link + 8) & 0xFFFFFFU);
}

static __attribute__((noinline, unused)) int hgm_index(u64 dev)
{
	u64 hgm = U64(U64(DS5K_HGM_PP, 0), 0), arr;
	int i;

	arr = hgm ? U64(hgm, 0x60) : 0;
	for (i = 0; arr && i < 16; i++)
		if (U64(arr, 8 * i) == dev)
			return i;
	return -1;
}

static inline void patch32(u64 addr, u32 val)
{
	*(volatile u32 *)addr = val;
	__asm__ volatile("dcbst 0,%0; sync; icbi 0,%0; isync" :: "r"(addr) : "memory");
}

static inline void set_opd(u64 *opd, u64 entry)
{
	opd[0] = entry;
	opd[1] = DS5K_TOC;
	opd[2] = 0;
}

static __attribute__((noinline, unused)) void trace(struct ds5k_ctx *k, u8 tag, u8 a, u16 b, u64 v)
{
	u32 i;

	if (!k)
		return;
	i = k->tr.n++ % DS5_NTRACE;
	k->tr.e[i].tb = (u32)(timebase() >> 16);   /* ~1.4 ms units */
	k->tr.e[i].tag = tag;
	k->tr.e[i].a = a;
	k->tr.e[i].b = b;
	k->tr.e[i].v = v;
}

#endif
