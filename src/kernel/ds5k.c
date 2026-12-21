/*
 * ds5k payload (LV2 4.84 CEX, loaded by Cobra 0x6CE1). See ds5k.h.
 *
 * No TOC use: no globals, no literals, kernel calls through OPD addresses.
 * r2 is the kernel TOC in every hook (our OPDs carry it).
 */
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
#define DEV_ID      0x18   /* s32 HID device id for FUN_D06D4 */
#define DEV_VID     0x2A
#define DEV_PID     0x2C
#define DEV_CAP68   0x6B   /* bit 0x10, 0x20: use the +0x70 capability bits */
#define DEV_CAP70   0x70   /* 1 press, 2 sensor, 8 actuator */
#define DEV_NEWDATA 0xD1
#define DEV_RUMBLE  0x310  /* set by ioctl 0xB, cleared by us */
#define DEV_RUMBLE_OK 0x311
#define DEV_KOUT_OK 0x312  /* kernel's own (foreign-format) rumble sender: keep 0 */
#define DEV_MOTORS  0x357  /* small, large */

static inline struct ds5k_ctx *ctx_of(u64 base)
{
	return (struct ds5k_ctx *)(base + DS5K_CTX_OFF);
}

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

static int is_ds(u64 dev)
{
	u16 pid;

	if (U16(dev, DEV_VID) != 0x054C)
		return 0;
	pid = U16(dev, DEV_PID);
	return pid == 0x0CE6 || pid == 0x0DF2;   /* DualSense, DualSense Edge */
}

static struct ds5k_slot *slot_of(struct ds5k_ctx *c, u64 dev, int create)
{
	struct ds5k_slot *free = 0;
	int i;

	for (i = 0; i < DS5K_SLOTS; i++) {
		if (c->slot[i].dev == dev)
			return &c->slot[i];
		if (!c->slot[i].dev && !free)
			free = &c->slot[i];
	}
	if (!create)
		return 0;
	if (!free) {                         /* all taken: recycle the stalest */
		free = &c->slot[0];
		for (i = 1; i < DS5K_SLOTS; i++)
			if (c->slot[i].seen_tb < free->seen_tb)
				free = &c->slot[i];
	}
	for (i = 0; i < (int)sizeof *free; i++)
		((u8 *)free)[i] = 0;
	free->dev = dev;
	return free;
}

static u32 crc32(u32 crc, const u8 *p, int n)
{
	int k;

	while (n--) {
		crc ^= *p++;
		for (k = 0; k < 8; k++)
			crc = (crc >> 1) ^ (0xEDB88320U & (0U - (crc & 1)));
	}
	return crc;
}

/* BT address of the HID device with this id: HID transport list (as
 * FUN_CE988 walks it, without taking a reference) -> transport -> BT backend
 * -> link (FUN_FA52C, as the kernel's own send path does). */
static u64 resolve_bdaddr(s32 id)
{
	u64 o, b, e, ent, lb, le, t, be, link = 0;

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
			if (!t || S32(t, 0xD0) != id)
				continue;
			if (!U64(t, 0xC0))
				return 0;
			be = U64(U64(t, 0xC0), 0x40);
			if (!be || CALL3(DS5K_OPD_BT_LINK, be, (u64)&link, 0) || !link)
				return 0;
			link = U64(link, 8);
			if (!link)
				return 0;
			return ((u64)U16(link, 0xE) << 32) | ((u64)B8(link, 0xC) << 24) |
			       (*(volatile u32 *)(link + 8) & 0xFFFFFFU);
		}
	}
	return 0;
}

/* System port (1..7) the pad manager gave this HID gamepad, 0 = none */
static u8 port_of(u64 dev)
{
	u64 hgm, arr, pm;
	int i, p;

	hgm = U64(U64(DS5K_HGM_PP, 0), 0);
	pm = U64(U64(DS5K_PADMGR_PP, 0), 0);
	if (!hgm || !pm)
		return 0;
	arr = U64(hgm, 0x60);
	for (i = 0; arr && i < 16; i++) {
		if (U64(arr, 8 * i) != dev)
			continue;
		for (p = 0; p < 7; p++)
			if (B8(pm, DS5K_PADMGR_PORTS + p) == (u8)(0x40 | i))
				return (u8)(p + 1);
		return 0;
	}
	return 0;
}

/* DualSense player LEDs (5, left to right = bits 0..4) for a DS3 port */
static u8 player_leds(int port)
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

/* Build and send output report 0x31. init: also release the lightbar from the
 * pairing animation. The first valid 0x31 also switches the controller to
 * extended input reports. */
static void send_output(struct ds5k_ctx *c, struct ds5k_slot *s, u64 dev, int init)
{
	u8 *o = s->out + 1, *m;
	u32 crc;
	long r;
	int i;

	for (i = 0; i < OUT_LEN; i++)
		o[i] = 0;
	o[0] = 0x31;
	o[1] = (u8)(s->seq << 4);
	o[2] = 0x10;
	s->seq = (u8)((s->seq + 1) & 15);
	m = o + 3;                                   /* common part */
	if (c->enable & DS5K_EN_RUMBLE) {
		m[0] = 0x03;                         /* compatible vibration, haptics select */
		m[2] = s->small ? c->rumble_small : 0;   /* right: high frequency */
		m[3] = s->large;                     /* left: low frequency */
	}
	if (c->enable & DS5K_EN_LEDS) {
		m[1] = 0x14;                         /* lightbar, player indicator */
		m[43] = player_leds(s->port);
		{	/* lightbar colour per port, port 1 = DualSense default blue */
			static const u8 rgb[8][3] = {
				{0x00, 0x00, 0x00}, {0x00, 0x00, 0xFF}, {0xFF, 0x00, 0x00},
				{0x00, 0xFF, 0x00}, {0xFF, 0x00, 0xFF}, {0xFF, 0x80, 0x00},
				{0x00, 0xFF, 0xFF}, {0xFF, 0xFF, 0xFF} };
			int p = s->port < 8 ? s->port : 0;
			m[44] = rgb[p][0];
			m[45] = rgb[p][1];
			m[46] = rgb[p][2];
		}
		if (init) {
			m[38] = 0x02;                /* lightbar setup control */
			m[41] = 0x02;                /* light out (end pairing animation) */
		}
	}
	s->out[0] = 0xA2;                             /* BT HID header: DATA | OUTPUT */
	crc = ~crc32(0xFFFFFFFFU, s->out, OUT_LEN - 3);
	o[OUT_LEN - 4] = (u8)crc;
	o[OUT_LEN - 3] = (u8)(crc >> 8);
	o[OUT_LEN - 2] = (u8)(crc >> 16);
	o[OUT_LEN - 1] = (u8)(crc >> 24);
	sync();

	/* Straight to L2CAP on the HID interrupt channel: the kernel's HID send
	 * path caps a report at 64 bytes (FUN_F325C) and has no SET_REPORT for
	 * output reports over BT. */
	if (!s->bdaddr)
		s->bdaddr = resolve_bdaddr(S32(dev, DEV_ID));
	if (s->bdaddr)
		r = CALL5(DS5K_OPD_L2CAP_SEND, s->bdaddr, 0, 2, s->out, OUT_LEN + 1);
	else
		r = -1;
	c->last_send_ret = (s32)r;
	c->n_send++;
	s->last_send_tb = timebase();
	s->sent_small = s->small;
	s->sent_large = s->large;
	s->pending = 0;
}

static inline s16 le16(const u8 *p)
{
	return (s16)(p[0] | (p[1] << 8));
}

long ds5k_report(u64 dev, u8 *buf, u64 len, u64 flag, u64 base)
{
	struct ds5k_ctx *c = ctx_of(base);
	struct ds5k_slot *s;
	u8 sh[10];
	u64 now;
	long r;

	c->n_report++;
	if (flag || !buf || len < 10 || !is_ds(dev) || !(c->enable & DS5K_EN_EXT) || !c->rx_ok)
		return CALL4(c->orig_report, dev, buf, len, flag);

	s = slot_of(c, dev, 1);
	if (!s)
		return CALL4(c->orig_report, dev, buf, len, flag);
	now = timebase();
	s->seen_tb = now;

	/* the system's rumble request (ioctl 0xB stored it) */
	if (B8(dev, DEV_RUMBLE)) {
		B8(dev, DEV_RUMBLE) = 0;
		s->small = B8(dev, DEV_MOTORS);
		s->large = B8(dev, DEV_MOTORS + 1);
		if (s->small != s->sent_small || s->large != s->sent_large)
			s->pending = 1;
	}
	B8(dev, DEV_KOUT_OK) = 0;

	if (buf[0] == 0x31 && len >= 64) {
		const u8 *e = buf + 2;               /* USB report 0x01 layout from here */
		s->ext = 1;
		sh[0] = 0x01;
		sh[1] = e[0]; sh[2] = e[1]; sh[3] = e[2]; sh[4] = e[3];
		sh[5] = e[7]; sh[6] = e[8];
		sh[7] = (u8)((e[9] & 3) | (e[6] << 2));
		sh[8] = e[4]; sh[9] = e[5];
		s->l2 = e[4];
		s->r2 = e[5];
		s->gyro[0] = le16(e + 15); s->gyro[1] = le16(e + 17); s->gyro[2] = le16(e + 19);
		s->acc[0]  = le16(e + 21); s->acc[1]  = le16(e + 23); s->acc[2]  = le16(e + 25);
		s->battery = e[60];
		c->n_conv++;
		if ((c->n_conv & 63) == 0 || !s->port) {   /* port changes: ~4 Hz */
			u8 port = port_of(dev);
			if (port != s->port) {
				s->port = port;
				s->pending = 1;
			}
		}
		if (s->pending && now - s->last_send_tb > SEND_GAP_MS * TB_PER_MS)
			send_output(c, s, dev, 0);
		r = CALL4(c->orig_report, dev, sh, 10, 0);
		/* motion changes alone leave the decoded state equal, and the kernel
		 * only flags new data on a change: flag it for every report */
		if (c->enable & DS5K_EN_MOTION)
			B8(dev, DEV_NEWDATA) = 1;
		return r;
	}

	if (buf[0] == 0x01) {
		/* short reports: (re)connected or not switched yet */
		if (s->ext || now - s->init_tb > INIT_GAP_MS * TB_PER_MS || !s->init_tb) {
			s->ext = 0;
			s->init_tb = now;
			send_output(c, s, dev, 1);
		}
	}
	return CALL4(c->orig_report, dev, buf, len, flag);
}

long ds5k_ioctl(u64 dev, u64 cmd, u64 a, u64 b, u64 cc, u64 base)
{
	struct ds5k_ctx *c = ctx_of(base);

	if (is_ds(dev)) {
		u8 cap = 0;
		if (c->enable & DS5K_EN_PRESS)  cap |= 1;
		if (c->enable & DS5K_EN_MOTION) cap |= 2;
		if (c->enable & DS5K_EN_RUMBLE) cap |= 8;
		B8(dev, DEV_CAP68) = (u8)(B8(dev, DEV_CAP68) | 0x30);
		B8(dev, DEV_CAP70) = (u8)((B8(dev, DEV_CAP70) & ~0x0B) | cap);
		B8(dev, DEV_RUMBLE_OK) = (c->enable & DS5K_EN_RUMBLE) ? 1 : 0;
		B8(dev, DEV_KOUT_OK) = 0;
	}
	return CALL5(c->orig_ioctl, dev, cmd, a, b, cc);
}

static u16 sensor(s32 raw, s32 div, int neg)
{
	s32 v;

	if (div <= 0)
		div = 1;
	v = raw / div;
	v = 512 + (neg ? -v : v);
	if (v < 0) v = 0;
	if (v > 1023) v = 1023;
	return (u16)v;
}

long ds5k_read(u64 dev, u8 *buf, u64 size, u64 base)
{
	struct ds5k_ctx *c = ctx_of(base);
	struct ds5k_slot *s;
	long r = CALL3(c->orig_read, dev, buf, size);
	u16 d1, d2;

	c->n_read++;
	if (r <= 0 || !buf || !is_ds(dev))
		return r;
	s = slot_of(c, dev, 0);
	if (!s || !s->ext)
		return r;

	if ((c->enable & DS5K_EN_PRESS) && r >= 0x28 && size >= 0x28) {
		d1 = U16(buf, 4);
		d2 = U16(buf, 6);
		/* order: right left up down triangle circle cross square L1 R1 L2 R2 */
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
	if ((c->enable & DS5K_EN_MOTION) && r >= 0x30 && size >= 0x30) {
		/* DS3 axes as RPCS3 maps DS4/DualSense: X roll, Y gravity (flat
		 * = 512 - 113), Z pitch, G yaw; 113 units per g, 123 per 90 deg/s */
		U16(buf, 40) = sensor(s->acc[0], c->acc_div, c->sign & 1);
		U16(buf, 42) = sensor(s->acc[1], c->acc_div, c->sign & 2);
		U16(buf, 44) = sensor(s->acc[2], c->acc_div, c->sign & 4);
		U16(buf, 46) = sensor(s->gyro[1], c->gyro_div, c->sign & 8);
	}
	return r;
}

static void patch32(u64 addr, u32 val)
{
	*(volatile u32 *)addr = val;
	__asm__ volatile("dcbst 0,%0; sync; icbi 0,%0; isync" :: "r"(addr) : "memory");
}

/* Enlarge the BT HID receive buffer (see ds5k.h). All-or-nothing. */
static int enlarge_rx(struct ds5k_ctx *c)
{
	if (U64(DS5K_TOC_RXBUF, 0) != DS5K_RXBUF_ORIG ||
	    U64(DS5K_TOC_RXBUF1, 0) != DS5K_RXBUF_ORIG + 1 ||
	    *(volatile u32 *)DS5K_RX_LI1 != 0x38A00041U ||
	    *(volatile u32 *)DS5K_RX_LI2 != 0x38E00041U ||
	    *(volatile u32 *)DS5K_RX_LI3 != 0x38E00041U)
		return 0;
	U64(DS5K_TOC_RXBUF, 0) = (u64)c->rxbuf;
	U64(DS5K_TOC_RXBUF1, 0) = (u64)c->rxbuf + 1;
	sync();
	patch32(DS5K_RX_LI1, 0x38A00000U | DS5K_RX_SIZE);
	patch32(DS5K_RX_LI2, 0x38E00000U | DS5K_RX_SIZE);
	patch32(DS5K_RX_LI3, 0x38E00000U | DS5K_RX_SIZE);
	return 1;
}

static void set_opd(u64 *opd, u64 entry)
{
	opd[0] = entry;
	opd[1] = DS5K_TOC;
	opd[2] = 0;
}

long payload_entry(u64 base, u64 *stubs)
{
	struct ds5k_ctx *c = ctx_of(base);
	u64 vt = DS5K_VTABLE;

	/* only on the kernel this was written for, and only once */
	if (U64(DS5K_OPD_REPORT, 8) != DS5K_TOC)
		return -1;
	if (U64(vt, DS5K_VT_REPORT) != DS5K_OPD_REPORT ||
	    U64(vt, DS5K_VT_READ) != DS5K_OPD_READ ||
	    U64(vt, DS5K_VT_IOCTL) != DS5K_OPD_IOCTL)
		return -2;

	c->magic = DS5K_MAGIC;
	c->base = base;
	c->orig_report = DS5K_OPD_REPORT;
	c->orig_read = DS5K_OPD_READ;
	c->orig_ioctl = DS5K_OPD_IOCTL;
	if (!c->enable)
		c->enable = DS5K_EN_ALL;
	if (!c->acc_div)
		c->acc_div = 72;
	if (!c->gyro_div)
		c->gyro_div = 12;
	c->sign = 0xB;                       /* negate X, Y, G */
	if (!c->rumble_small)
		c->rumble_small = 0xC0;
	c->rx_ok = enlarge_rx(c);
	set_opd(c->opd_report, base + stubs[0]);
	set_opd(c->opd_read, base + stubs[1]);
	set_opd(c->opd_ioctl, base + stubs[2]);
	sync();
	U64(vt, DS5K_VT_IOCTL) = (u64)c->opd_ioctl;
	U64(vt, DS5K_VT_READ) = (u64)c->opd_read;
	U64(vt, DS5K_VT_REPORT) = (u64)c->opd_report;
	sync();
	return 0;
}
