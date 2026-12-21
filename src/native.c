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

#include "ds45pad.h"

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

void native_poll(void)
{
	static uint64_t s_dev[HGM_MAX_DEV];
	static uint8_t  s_ps[HGM_MAX_DEV];
	uint64_t mgr, arr;
	int i;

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
