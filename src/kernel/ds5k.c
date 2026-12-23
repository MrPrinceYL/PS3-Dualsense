/*
 * ds5k payload (LV2 4.84 CEX, loaded by Cobra 0x6CE1). See ds5k.h.
 *
 * No TOC use: no globals, no literals, kernel calls through OPD addresses.
 * r2 is the kernel TOC in every hook (our OPDs carry it).
 */
#include "kcommon.h"

static inline struct ds5k_ctx *ctx_of(u64 base)
{
	return (struct ds5k_ctx *)(base + DS5K_CTX_OFF);
}

static int is_ds(u64 dev)
{
	u16 pid;

	if (U16(dev, DEV_VID) != 0x054C)
		return 0;
	pid = U16(dev, DEV_PID);
	return pid == 0x0CE6 || pid == 0x0DF2;   /* DualSense, DualSense Edge */
}

static __attribute__((noinline)) struct ds5k_slot *slot_of(struct ds5k_ctx *c, u64 dev, int create)
{
	struct ds5k_slot *free = 0;
	int i;

	for (i = 0; i < DS5K_SLOTS; i++) {
		if (c->slot[i].dev == dev) {
			if (c->slot[i].id == S32(dev, DEV_ID))
				return &c->slot[i];
			if (!create)
				return 0;
			free = &c->slot[i];          /* object reused by a new connection */
			goto reset;
		}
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
reset:
	for (i = 0; i < (int)sizeof *free; i++)
		((u8 *)free)[i] = 0;
	free->dev = dev;
	free->id = S32(dev, DEV_ID);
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

/* System port (1..7) the pad manager gave this HID gamepad, 0 = none */
static u8 port_of(u64 dev)
{
	u64 pm = U64(U64(DS5K_PADMGR_PP, 0), 0);
	int i = hgm_index(dev), p;

	for (p = 0; pm && i >= 0 && p < 7; p++)
		if (B8(pm, DS5K_PADMGR_PORTS + p) == (u8)(0x40 | i))
			return (u8)(p + 1);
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

static u32 lightbar_rgb(int port)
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

/* Build and send output report 0x31. init: also release the lightbar from the
 * pairing animation. The first valid 0x31 also switches the controller to
 * extended input reports. */
static void send_output(struct ds5k_ctx *c, struct ds5k_slot *s, u64 dev, int init)
{
	u8 *o = s->out + 1, *m;
	u32 crc;
	long r;
	int i, leds = (c->enable & DS5K_EN_LEDS) && (init || s->port != s->led_port || s->off);

	for (i = 0; i < OUT_LEN + 1; i++)
		s->out[i] = 0;
	if (s->usb) {
		o = s->out;                          /* USB: report 0x02 = id + common */
		o[0] = 0x02;
		m = o + 1;
	} else {
		o[0] = 0x31;
		o[1] = (u8)(s->seq << 4);
		o[2] = 0x10;
		s->seq = (u8)((s->seq + 1) & 15);
		m = o + 3;                           /* common part */
	}
	if (c->enable & DS5K_EN_RUMBLE) {
		m[0] = 0x03;                         /* compatible vibration, haptics select */
		m[2] = s->small ? c->rumble_small : 0;   /* right: high frequency */
		m[3] = s->large;                     /* left: low frequency */
	}
	if (leds) {      /* only when they change: each update fades them in again */
		m[1] = 0x14;                         /* lightbar, player indicator */
		m[43] = player_leds(s->port);
		{	/* lightbar colour per port, port 1 = DualSense default blue */
			u32 rgb = lightbar_rgb(s->port);
			if (s->off) {                /* orange, ~2 s breathing */
				u32 ph = (u32)(timebase() / (TB_PER_MS * 8)) & 255;
				u32 v = ph < 128 ? ph * 2 : (255 - ph) * 2;
				rgb = v << 16 | (v * 3 / 10) << 8;
			}
			m[44] = (u8)(rgb >> 16);
			m[45] = (u8)(rgb >> 8);
			m[46] = (u8)rgb;
		}
		if (init) {
			m[38] = 0x02;                /* lightbar setup control */
			m[41] = 0x02;                /* light out (end pairing animation) */
		}
	}
	if (s->usb) {
		sync();
		r = CALL5(DS5K_OPD_HID_SEND, S32(dev, DEV_ID), s->out, 48, 0, 0);
		goto sent;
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
sent:
	c->last_send_ret = (s32)r;
	c->n_send++;
	s->last_send_tb = timebase();
	s->sent_small = s->small;
	s->sent_large = s->large;
	s->pending = r < 0;                  /* failed: try again after the gap */
	if (leds && r >= 0)
		s->led_port = s->port;
}

static inline s16 le16(const u8 *p)
{
	return (s16)(p[0] | (p[1] << 8));
}

/* extras of a USB-layout input report (e = after the report id / BT header) */
static void capture(struct ds5k_slot *s, const u8 *e)
{
	s->l2 = e[4];
	s->r2 = e[5];
	s->gyro[0] = le16(e + 15); s->gyro[1] = le16(e + 17); s->gyro[2] = le16(e + 19);
	s->acc[0]  = le16(e + 21); s->acc[1]  = le16(e + 23); s->acc[2]  = le16(e + 25);
	s->battery = e[52];
}

static void update_port(struct ds5k_ctx *c, struct ds5k_slot *s, u64 dev)
{
	u8 port;

	if (++s->port_tick & 63 && s->port)          /* port changes: ~4 Hz */
		return;
	port = port_of(dev);
	if (port != s->port) {
		s->port = port;
		s->pending = 1;
	}
	(void)c;
}

/* to the kernel's decoder, then the PS button: the read path turns
 * dev+0x2F4 into the system's PS button (menu, also in the PS2 emulator,
 * where VSH and the plugin are gone) */
static __attribute__((noinline)) long pass(struct ds5k_ctx *c, u64 dev, u8 *buf, u64 len, u64 flag)
{
	long r = CALL4(c->orig_report, dev, buf, len, flag);
	u64 st = U64(dev, DEV_STATE);
	u8 ps;

	if (st) {
		ps = (*(volatile u32 *)st & 0x1000) ? 1 : 0;
		if (B8(dev, DEV_PSFLAG) != ps) {
			B8(dev, DEV_PSFLAG) = ps;
			trace(c, 'P', ps, 0, dev);
		}
	}
	if (c->enable & DS5K_EN_MOTION)      /* motion alone leaves the decoded */
		B8(dev, DEV_NEWDATA) = 1;    /* state equal: flag every report */
	return r;
}

long ds5k_report(u64 dev, u8 *buf, u64 len, u64 flag, u64 base)
{
	struct ds5k_ctx *c = ctx_of(base);
	struct ds5k_slot *s;
	u8 sh[10];
	u64 now;

	c->n_report++;
	if (flag || !buf || len < 10 || !is_ds(dev) || !(c->enable & DS5K_EN_EXT) || !c->rx_ok)
		return CALL4(c->orig_report, dev, buf, len, flag);

	s = slot_of(c, dev, 1);
	if (!s)
		return CALL4(c->orig_report, dev, buf, len, flag);
	if (!s->seen_tb)                     /* new connection */
		trace(c, 'N', B8(dev, 0x20), (u16)B8(dev, DEV_UNREG) << 8 | B8(dev, 0x14), dev);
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

	/* USB report 0x01 (64 bytes): the kernel decodes it with the USB
	 * descriptor; keep the extras and pass it on unchanged */
	if (buf[0] == 0x01 && len >= 64) {
		if (!s->usb) {
			s->usb = 1;
			s->pending = 1;
		}
		capture(s, buf + 1);
		/* off (PS menu, or plugged in while off): charge only, the lightbar
		 * pulses orange like a DualSense on a charger; the PS button
		 * registers the pad (ds5p's wake) */
		if (B8(dev, DEV_UNREG)) {
			if (!s->off) {
				s->off = 1;
				s->port = 0;
			}
			if (now - s->last_send_tb > PULSE_GAP_MS * TB_PER_MS) {
				send_output(c, s, dev, !s->ext);
				s->ext = 1;
			}
			if (buf[10] & 1 && s->off == 1 && c->wake &&
			    CALL3(DS5K_OPD_TIMER, DEFER_US, c->wake, dev) == 0)
				s->off = 2;
			/* still through the kernel: it queues the next read */
			return CALL4(c->orig_report, dev, buf, len, flag);
		}
		s->off = 0;
		update_port(c, s, dev);
		if (s->pending && now - s->last_send_tb > SEND_GAP_MS * TB_PER_MS) {
			send_output(c, s, dev, !s->ext);  /* first one: lightbar setup */
			if (!s->pending)
				s->ext = 1;
		}
		return pass(c, dev, buf, len, flag);
	}

	if (buf[0] == 0x31 && len >= 64) {
		const u8 *e = buf + 2;               /* USB report 0x01 layout from here */
		s->ext = 1;
		sh[0] = 0x01;
		sh[1] = e[0]; sh[2] = e[1]; sh[3] = e[2]; sh[4] = e[3];
		sh[5] = e[7]; sh[6] = e[8];
		sh[7] = (u8)((e[9] & 3) | (e[6] << 2));
		sh[8] = e[4]; sh[9] = e[5];
		capture(s, e);
		c->n_conv++;
		s->plug = e[53];
		update_port(c, s, dev);
		if (s->pending && now - s->last_send_tb > SEND_GAP_MS * TB_PER_MS)
			send_output(c, s, dev, 0);
		return pass(c, dev, sh, 10, 0);
	}

	if (buf[0] == 0x01 && !s->usb) {
		/* short reports: (re)connected or not switched yet */
		if (s->ext || now - s->init_tb > INIT_GAP_MS * TB_PER_MS || !s->init_tb) {
			s->ext = 0;
			s->init_tb = now;
			send_output(c, s, dev, 1);
		}
	}
	return pass(c, dev, buf, len, flag);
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
	/* "Turn Off the Controller" (ioctl 6) on the cable: the kernel only
	 * drops BT links. Like a DS3 on USB: leave the system (unregister; the
	 * LEDs go dark with the port), keep charging, PS button comes back. */
	if ((u8)cmd == 6 && c->wake && is_ds(dev) && B8(dev, 0x20) == 1) {
		struct ds5k_slot *s = slot_of(c, dev, 0);
		u64 ldd = U64(dev, 8);
		int i = B8(dev, 0x14);
		volatile u32 *cnt = (volatile u32 *)U64(DS5K_HGM_COUNT_P, 0);
		if (!s || B8(dev, DEV_UNREG) || !U64(U64(ldd, 0x70), 8 * i))
			return -1;
		CALL3(DS5K_OPD_HGM_UNREG, ldd, (u64)i, 0);
		B8(dev, DEV_UNREG) = 1;              /* its detach: nothing to unregister */
		if (*cnt)
			(*cnt)--;
		CALL3(DS5K_OPD_HGM_OPEN, dev, 0, 0); /* VSH closes it: keep the reports */
		return 0;
	}
	/* battery (ioctl 4, one byte), DS3 format: 0..5, 0xEE charging,
	 * 0xEF full; the kernel answers it only for Move-like pads. The status
	 * byte comes with the long reports only (USB 0x01, BT 0x31): until the
	 * first one no answer, as the kernel gives (a 0 there read as "battery
	 * almost empty" right after connecting). */
	if ((u8)cmd == 4 && a && b == 1 && is_ds(dev)) {
		struct ds5k_slot *s = slot_of(c, dev, 0);
		u8 st, lv, v = 0;
		if (s && !(s->usb | s->ext))
			s = 0;
		if (s) {
			st = s->battery >> 4;
			lv = s->battery & 0xF;
			v = st == 2 ? 0xEF : st == 1 ? 0xEE :
			    lv == 0 ? 1 : lv <= 2 ? 2 : lv <= 4 ? 3 : lv <= 7 ? 4 : 5;
		}
		*(volatile u8 *)a = v;
		return s ? 0 : -1;
	}
	{
		long r = CALL5(c->orig_ioctl, dev, cmd, a, b, cc);
		/* device info (ioctl 2): flag 0x800, as the kernel gives the Move,
		 * makes VSH offer "Turn Off the Controller" and "Controller
		 * Settings" in the PS button menu (power-off is ioctl 6) */
		if ((u8)cmd == 2 && a && b == 0x15 && r == 0 && is_ds(dev))
			*(volatile u8 *)(a + 0x13) |= 0x08;
		return r;
	}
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

/* both reads: the kernel builds the DS3 pad data, then pressure and motion
 * are filled in (the system read, +0x40, serves VSH and its on-screen keyboard) */
static long rd(struct ds5k_ctx *c, int sys, u64 dev, u8 *buf, u64 size, u64 flag)
{
	struct ds5k_slot *s;
	u16 d1, d2;
	long r = CALL4(sys ? c->orig_read40 : c->orig_read, dev, buf, size, flag);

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

long ds5k_read(u64 dev, u8 *buf, u64 size, u64 base)
{
	return rd(ctx_of(base), 0, dev, buf, size, 0);
}

long ds5k_read40(u64 dev, u8 *buf, u64 size, u64 flag, u64 base)
{
	return rd(ctx_of(base), 1, dev, buf, size, flag);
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

long payload_entry(u64 base, u64 *stubs)
{
	_Static_assert(DS5K_CTX_OFF + sizeof(struct ds5k_ctx) <= DS5K_BIN_SIZE, "ctx too big");
	struct ds5k_ctx *c = ctx_of(base);
	u64 vt = DS5K_VTABLE;

	/* only on the kernel this was written for, and only once */
	if (U64(DS5K_OPD_REPORT, 8) != DS5K_TOC)
		return -1;
	if (U64(vt, DS5K_VT_REPORT) != DS5K_OPD_REPORT ||
	    U64(vt, DS5K_VT_READ) != DS5K_OPD_READ ||
	    U64(vt, DS5K_VT_READ40) != DS5K_OPD_READ40 ||
	    U64(vt, DS5K_VT_IOCTL) != DS5K_OPD_IOCTL)
		return -2;

	c->magic = DS5K_MAGIC;
	c->base = base;
	c->orig_report = DS5K_OPD_REPORT;
	c->orig_read = DS5K_OPD_READ;
	c->orig_read40 = DS5K_OPD_READ40;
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
	set_opd(c->opd_read40, base + stubs[3]);
	sync();
	U64(vt, DS5K_VT_IOCTL) = (u64)c->opd_ioctl;
	U64(vt, DS5K_VT_READ) = (u64)c->opd_read;
	U64(vt, DS5K_VT_READ40) = (u64)c->opd_read40;
	U64(vt, DS5K_VT_REPORT) = (u64)c->opd_report;
	sync();
	return 0;
}
