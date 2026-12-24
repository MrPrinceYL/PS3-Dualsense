/*
 * ds4k payload (LV2 4.84 CEX, loaded by Cobra 0x6CE1 after ds5k and ds5p):
 * the DualShock 4 (054C:05C4 v1, 054C:09CC v2) on the kernel's HID gamepad
 * driver, as ds5k does it for the DualSense. See ds5k.h (DS4K_*).
 *
 * It takes over the four device vtable slots ds5k installed (0x356EA8 +0x68
 * report, +0x50 ioctl, +0x38 game read, +0x40 system read) and calls ds5k's
 * functions for everything, DS4 or not: ds5k passes a DS4 straight to the
 * kernel, ds4k adds around it what ds5k adds for the DualSense.
 *
 * DS4 formats (Linux hid-playstation, the DS4 input/output layouts):
 *   input, after the report id (USB 0x01, 64 bytes) or after id + 2 bytes
 *   (BT 0x11, 78 bytes): sticks [0..3], buttons [4..6] (PS = [6] bit 0),
 *   L2 [7], R2 [8], gyro x y z [12..17], accel x y z [18..23], status [29]
 *   (battery level low nibble, cable 0x10). Its first 9 bytes are the
 *   BT short report 0x01, which the kernel decodes with the DS4's own record.
 *   output: USB 0x05 (32 bytes), BT 0x11 (78 bytes: id, 0xC4 = HID data +
 *   CRC + 4 ms poll, 0, common, CRC32 over 0xA2 + 74 bytes). Common: flags (1 motors,
 *   2 lightbar), -, -, right motor (small), left motor (large), R, G, B.
 *   The first output report 0x11 switches a DS4 on BT to report 0x11.
 *
 * No TOC use: no globals, no literals, kernel calls through OPD addresses.
 */
#include "kcommon.h"

static inline struct ds4k_ctx *ctx_of(u64 base)
{
	return (struct ds4k_ctx *)(base + DS4K_CTX_OFF);
}

static int is_ds4(u64 dev)
{
	u16 pid;

	if (U16(dev, DEV_VID) != 0x054C)
		return 0;
	pid = U16(dev, DEV_PID);
	return pid == 0x05C4 || pid == 0x09CC;   /* DualShock 4 v1, v2 */
}

static __attribute__((noinline)) struct ds5k_slot *slot_of(struct ds4k_ctx *c, u64 dev, int create)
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

/* lightbar colour per port, as Linux shows DS4 players (the PS4's own order:
 * blue, red, green, pink); 0 = off (no port) */
static u32 lightbar_rgb(int port)
{
	if (port == 1) return 0x000040;
	if (port == 2) return 0x400000;
	if (port == 3) return 0x004000;
	if (port == 4) return 0x200020;
	if (port == 5) return 0x201000;
	if (port == 6) return 0x001010;
	if (port == 7) return 0x101010;
	return 0;
}

/* Build and send the output report: USB 0x05, BT 0x11 (the first one also
 * switches the DS4 to report 0x11) */
static void send_output(struct ds4k_ctx *c, struct ds5k_ctx *k, struct ds5k_slot *s, u64 dev)
{
	u8 *o = s->out + 1, *m;
	u32 crc, rgb;
	long r;
	int i;

	for (i = 0; i < OUT_LEN + 1; i++)
		s->out[i] = 0;
	if (s->usb) {
		o = s->out;
		o[0] = 0x05;
		m = o + 1;
	} else {
		o[0] = 0x11;
		o[1] = 0xC4;                         /* HID data, CRC32, poll 4 ms (as USB) */
		m = o + 3;
	}
	if (k->enable & DS5K_EN_RUMBLE) {
		m[0] |= 0x01;
		m[3] = s->small ? k->rumble_small : 0;   /* right: small, fast */
		m[4] = s->large;                     /* left: large, slow */
	}
	if (k->enable & DS5K_EN_LEDS) {
		rgb = lightbar_rgb(s->port);
		if (s->off) {                        /* charge only: orange, ~2 s breathing */
			u32 ph = (u32)(timebase() / (TB_PER_MS * 8)) & 255;
			u32 v = (ph < 128 ? ph * 2 : (255 - ph) * 2) >> 2;
			rgb = v << 16 | (v * 3 / 10) << 8;
		}
		m[0] |= 0x02;
		m[5] = (u8)(rgb >> 16);
		m[6] = (u8)(rgb >> 8);
		m[7] = (u8)rgb;
	}
	if (s->usb) {
		sync();
		r = CALL5(DS5K_OPD_HID_SEND, S32(dev, DEV_ID), s->out, DS4_OUT_USB, 0, 0);
		goto sent;
	}
	s->out[0] = 0xA2;                             /* BT HID header: DATA | OUTPUT */
	crc = ~crc32(0xFFFFFFFFU, s->out, OUT_LEN - 3);
	o[OUT_LEN - 4] = (u8)crc;
	o[OUT_LEN - 3] = (u8)(crc >> 8);
	o[OUT_LEN - 2] = (u8)(crc >> 16);
	o[OUT_LEN - 1] = (u8)(crc >> 24);
	sync();
	/* straight to L2CAP on the HID interrupt channel, as ds5k (the kernel's
	 * BT send path caps a report at 64 bytes) */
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
	if (r >= 0)
		s->led_port = s->port;
}

static inline s16 le16(const u8 *p)
{
	return (s16)(p[0] | (p[1] << 8));
}

/* extras of the DS4 input layout (e = after the report id / BT header) */
static void capture(struct ds5k_slot *s, const u8 *e)
{
	s->l2 = e[7];
	s->r2 = e[8];
	s->gyro[0] = le16(e + 12); s->gyro[1] = le16(e + 14); s->gyro[2] = le16(e + 16);
	s->acc[0]  = le16(e + 18); s->acc[1]  = le16(e + 20); s->acc[2]  = le16(e + 22);
	s->battery = e[29];
	s->ext = 1;
}

static void update_port(struct ds5k_slot *s, u64 dev)
{
	u8 port;

	if (++s->port_tick & 63 && s->port)          /* port changes: ~4 Hz */
		return;
	port = port_of(dev);
	if (port != s->port) {
		s->port = port;
		s->pending = 1;
	}
}

/* on through ds5k to the kernel's decoder, then the PS button: the read path
 * turns dev+0x2F4 into the system's PS button (the plugin leaves it to the
 * payloads once ds5k is loaded) */
static __attribute__((noinline)) long pass(struct ds4k_ctx *c, struct ds5k_ctx *k, u64 dev, u8 *buf, u64 len, u64 flag)
{
	long r = CALL4(c->prev_report, dev, buf, len, flag);
	u64 st = U64(dev, DEV_STATE);
	u8 ps;

	if (st) {
		ps = (*(volatile u32 *)st & 0x1000) ? 1 : 0;
		if (B8(dev, DEV_PSFLAG) != ps) {
			B8(dev, DEV_PSFLAG) = ps;
			trace(k, 'p', ps, 0, dev);
		}
	}
	if (k->enable & DS5K_EN_MOTION)      /* motion alone leaves the decoded */
		B8(dev, DEV_NEWDATA) = 1;    /* state equal: flag every report */
	return r;
}

long ds4k_report(u64 dev, u8 *buf, u64 len, u64 flag, u64 base)
{
	struct ds4k_ctx *c = ctx_of(base);
	struct ds5k_ctx *k = (struct ds5k_ctx *)c->k;
	struct ds5k_slot *s;
	u8 sh[10];
	u64 now;
	int i;

	if (!is_ds4(dev))
		return CALL4(c->prev_report, dev, buf, len, flag);
	c->n_report++;
	if (flag || !buf || len < 10 || !(k->enable & DS5K_EN_EXT))
		return pass(c, k, dev, buf, len, flag);
	s = slot_of(c, dev, 1);
	if (!s)
		return pass(c, k, dev, buf, len, flag);
	if (!s->seen_tb)                     /* new connection */
		trace(k, 'n', B8(dev, 0x20), (u16)B8(dev, DEV_UNREG) << 8 | B8(dev, 0x14), dev);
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
		/* off (PS menu, or plugged in without a BT twin, ds4p): charge
		 * only, the lightbar pulses orange; the PS button (byte 7 bit 0)
		 * registers the pad (ds5p's wake), as ds5k for the DualSense */
		if (B8(dev, DEV_UNREG)) {
			if (!s->off) {
				s->off = 1;
				s->port = 0;
			}
			if (now - s->last_send_tb > PULSE_GAP_MS * TB_PER_MS)
				send_output(c, k, s, dev);
			if ((buf[7] & 1) && s->off == 1 && k->wake &&
			    CALL3(DS5K_OPD_TIMER, DEFER_US, k->wake, dev) == 0)
				s->off = 2;
			/* still through the kernel: it queues the next read */
			return CALL4(c->prev_report, dev, buf, len, flag);
		}
		if (s->off) {
			s->off = 0;
			s->pending = 1;              /* lightbar back to the port colour */
		}
		update_port(s, dev);
		if (s->pending && now - s->last_send_tb > SEND_GAP_MS * TB_PER_MS)
			send_output(c, k, s, dev);
		return pass(c, k, dev, buf, len, flag);
	}

	/* BT report 0x11: to the short report 0x01 (its first 9 bytes) */
	if (buf[0] == 0x11 && len >= 64 && k->rx_ok) {
		const u8 *e = buf + 3;
		sh[0] = 0x01;
		for (i = 0; i < 9; i++)
			sh[1 + i] = e[i];
		capture(s, e);
		c->n_conv++;
		update_port(s, dev);
		if (s->pending && now - s->last_send_tb > SEND_GAP_MS * TB_PER_MS)
			send_output(c, k, s, dev);
		return pass(c, k, dev, sh, 10, 0);
	}

	/* BT short report: (re)connected or not switched yet. Only with the
	 * enlarged receive buffer: report 0x11 does not fit the kernel's own. */
	if (buf[0] == 0x01 && !s->usb && k->rx_ok &&
	    (s->ext || now - s->init_tb > INIT_GAP_MS * TB_PER_MS || !s->init_tb)) {
		s->ext = 0;
		s->init_tb = now;
		update_port(s, dev);
		send_output(c, k, s, dev);
	}
	return pass(c, k, dev, buf, len, flag);
}

long ds4k_ioctl(u64 dev, u64 cmd, u64 a, u64 b, u64 cc, u64 base)
{
	struct ds4k_ctx *c = ctx_of(base);
	struct ds5k_ctx *k = (struct ds5k_ctx *)c->k;
	long r;

	if (!is_ds4(dev))
		return CALL5(c->prev_ioctl, dev, cmd, a, b, cc);
	{
		u8 cap = 0;
		if (k->enable & DS5K_EN_PRESS)  cap |= 1;
		if (k->enable & DS5K_EN_MOTION) cap |= 2;
		if (k->enable & DS5K_EN_RUMBLE) cap |= 8;
		B8(dev, DEV_CAP68) = (u8)(B8(dev, DEV_CAP68) | 0x30);
		B8(dev, DEV_CAP70) = (u8)((B8(dev, DEV_CAP70) & ~0x0B) | cap);
		B8(dev, DEV_RUMBLE_OK) = (k->enable & DS5K_EN_RUMBLE) ? 1 : 0;
		B8(dev, DEV_KOUT_OK) = 0;
	}
	/* "Turn Off the Controller" (ioctl 6) on the cable: as ds5k for the
	 * DualSense, like a DS3 on USB: leave the system, keep charging, the
	 * PS button comes back (ds5p's wake). */
	if ((u8)cmd == 6 && k->wake && B8(dev, 0x20) == 1) {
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
	/* battery (ioctl 4, one byte), DS3 format: 0..5, 0xEE charging, 0xEF
	 * full. DS4 status: level 0..10 (on the cable 11 = full, 14/15 =
	 * error), 0x10 cable.
	 * Until the first long report no answer, as for the DualSense. */
	if ((u8)cmd == 4 && a && b == 1) {
		struct ds5k_slot *s = slot_of(c, dev, 0);
		u8 lv, v = 0;
		if (s && !(s->usb | s->ext))
			s = 0;
		if (s) {
			lv = s->battery & 0xF;
			v = (s->battery & 0x10) ? (lv == 11 ? 0xEF : 0xEE) :
			    lv == 0 ? 1 : lv <= 2 ? 2 : lv <= 4 ? 3 : lv <= 7 ? 4 : 5;
		}
		*(volatile u8 *)a = v;
		return s ? 0 : -1;
	}
	r = CALL5(c->prev_ioctl, dev, cmd, a, b, cc);
	/* device info (ioctl 2): flag 0x800 as for the DualSense (PS button menu:
	 * "Turn Off the Controller", "Controller Settings") */
	if ((u8)cmd == 2 && a && b == 0x15 && r == 0)
		*(volatile u8 *)(a + 0x13) |= 0x08;
	return r;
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
 * are filled in, as ds5k does for the DualSense */
static long rd(struct ds4k_ctx *c, int sys, u64 dev, u8 *buf, u64 size, u64 flag)
{
	struct ds5k_ctx *k = (struct ds5k_ctx *)c->k;
	struct ds5k_slot *s;
	u16 d1, d2;
	long r = sys ? CALL4(c->prev_read40, dev, buf, size, flag) :
	               CALL3(c->prev_read, dev, buf, size);

	if (r <= 0 || !buf || !is_ds4(dev))
		return r;
	c->n_read++;
	s = slot_of(c, dev, 0);
	if (!s || !s->ext)
		return r;

	if ((k->enable & DS5K_EN_PRESS) && r >= 0x28 && size >= 0x28) {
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
	if ((k->enable & DS5K_EN_MOTION) && r >= 0x30 && size >= 0x30) {
		/* the DS4's sensors have the DualSense's axes and scale */
		U16(buf, 40) = sensor(s->acc[0], k->acc_div, k->sign & 1);
		U16(buf, 42) = sensor(s->acc[1], k->acc_div, k->sign & 2);
		U16(buf, 44) = sensor(s->acc[2], k->acc_div, k->sign & 4);
		U16(buf, 46) = sensor(s->gyro[1], k->gyro_div, k->sign & 8);
	}
	return r;
}

long ds4k_read(u64 dev, u8 *buf, u64 size, u64 base)
{
	return rd(ctx_of(base), 0, dev, buf, size, 0);
}

long ds4k_read40(u64 dev, u8 *buf, u64 size, u64 flag, u64 base)
{
	return rd(ctx_of(base), 1, dev, buf, size, flag);
}

long payload_entry(u64 base, u64 *stubs)
{
	_Static_assert(DS4K_CTX_OFF + sizeof(struct ds4k_ctx) <= DS5K_BIN_SIZE, "ctx too big");
	struct ds4k_ctx *c = ctx_of(base);
	u64 vt = DS5K_VTABLE, opd = U64(vt, DS5K_VT_REPORT);
	struct ds5k_ctx *k = (struct ds5k_ctx *)(opd - __builtin_offsetof(struct ds5k_ctx, opd_report));

	/* only on top of ds5k as it installed itself, and only once */
	if (U64(DS5K_OPD_REPORT, 8) != DS5K_TOC)
		return -1;
	if (opd == DS5K_OPD_REPORT || k->magic != DS5K_MAGIC ||
	    U64(vt, DS5K_VT_READ) != (u64)k->opd_read ||
	    U64(vt, DS5K_VT_READ40) != (u64)k->opd_read40 ||
	    U64(vt, DS5K_VT_IOCTL) != (u64)k->opd_ioctl)
		return -2;

	c->magic = DS4K_MAGIC;
	c->base = base;
	c->k = (u64)k;
	c->prev_report = (u64)k->opd_report;
	c->prev_read = (u64)k->opd_read;
	c->prev_read40 = (u64)k->opd_read40;
	c->prev_ioctl = (u64)k->opd_ioctl;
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
