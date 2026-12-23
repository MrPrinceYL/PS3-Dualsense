/* Emulator addresses (NE_*) are defined in nex.ld. */
/* nex entry table, read by ps2_netemu/netemu_patch.py: code addresses of
 * the thunks the patched sites branch to (same TOC as the emulator). The
 * thunks use only the registers they produce and cr7, dead at each site
 * (as ds5p's pstart.S). */

	.section .text.start,"ax"
	.globl _start
_start:
	.quad	match_thunk, getid_thunk, setid_thunk, done_thunk
	.quad	pair_stub, repair_thunk, boot_stub
	.quad	report_stub, ioctl_stub, rx_stub, key_stub
	.quad	handover_stub, read38_stub, read40_stub

report_stub:	/* HID gamepad report entry (vtable 0x939190+0x68, own OPD) */
	b	nex_report
ioctl_stub:	/* HID gamepad ioctl (vtable 0x939190+0x50, own OPD) */
	b	nex_ioctl
rx_stub:	/* FUN_A97C4, its first word patched to b rx_stub (replaced) */
	b	nex_rx
handover_stub:	/* at 0x10EAEC in FUN_10E9BC, for "bl FUN_CCF88" (same
		 * arguments; r31 = the device being registered, r7 is free) */
	mr	7,31
	b	nex_handover
read38_stub:	/* pad data (vtable 0x939190+0x38, own OPD) */
	b	nex_read38
read40_stub:	/* pad data (vtable 0x939190+0x40, own OPD) */
	b	nex_read40
key_stub:	/* at 0xE2824 (bl memset(obj+0xA0, 0, 16)), r31 = obj */
	mr	4,31
	b	nex_keygen

match_thunk:	/* FUN_E429C (pairing manager, USB attach; LV2 FUN_E3584 with
		 * FUN_E2E84/FUN_E2EDC inlined) at 0xE4480 (li r9,-1: VID 054C,
		 * PID not the Move's). r0 = PID. A DualSense is a pairing
		 * device (r11 = 0, r10 = 1 at 0xE437C, as FUN_E2EDC = 1), and
		 * gets the flags FUN_E1C20 waits for: VSH gives them in the
		 * XMB, there is none in the emulator. FUN_E429C saved LR. */
	cmplwi	7,0,0x0ce6
	beq	7,1f
	cmplwi	7,0,0x0df2
	beq	7,1f
	li	9,-1
	b	NE_E42FC
1:	mr	3,0
	bl	nex_flags
	nop
	li	11,0
	li	10,1
	b	NE_E437C
getid_thunk:	/* FUN_E2404 at 0xE2668 (li r0,4): r31 = pairing object */
	lhz	0,0x12(31)
	cmplwi	7,0,0x0ce6
	beq	7,1f
	cmplwi	7,0,0x0df2
	beq	7,1f
	li	0,4
	blr
1:	li	0,9
	blr
setid_thunk:	/* FUN_E26C4 at 0xE27C8 (li r0,5): r31 = pairing object */
	lhz	0,0x12(31)
	cmplwi	7,0,0x0ce6
	beq	7,1f
	cmplwi	7,0,0x0df2
	beq	7,1f
	li	0,5
	blr
1:	li	0,0x0a
	blr
done_thunk:	/* SET feature completion FUN_E2A24 (LV2 FUN_E4CE8 with the
		 * done step inlined) at 0xE2C68 (mr r3,r30 before bl
		 * FUN_E1C20): r30 object, r31 SET status. A DualSense that
		 * refused the key is not registered. */
	lhz	0,0x12(30)
	cmplwi	7,0,0x0ce6
	beq	7,1f
	cmplwi	7,0,0x0df2
	bne	7,2f
1:	cmpwi	7,31,0
	beq	7,2f
	b	NE_E2AE8		/* returns r31 */
2:	mr	3,30
	b	NE_E2C6C		/* bl FUN_E1C20 */
pair_stub:	/* FUN_E1C20 at 0xE1D60, for "bl FUN_A4460" (r3 VID, r4 PID,
		 * r6 address, r9 key; more arguments on the caller's stack) */
	clrldi	0,3,48
	cmplwi	7,0,0x054c
	bne	7,3f
	clrldi	0,4,48
	cmplwi	7,0,0x0ce6
	beq	7,1f
	cmplwi	7,0,0x0df2
	bne	7,3f
1:	mr	5,4			/* pair(addr, key, pid) */
	mr	3,6
	mr	4,9
	b	nex_pair		/* returns to FUN_E1C20 */
3:	b	NE_A4460		/* anything else: the original */
repair_thunk:	/* FUN_E2D50 at 0xE2EB0, for "b 0xE2DC4" (paired with this
		 * console already: done without SET). r29 = pairing object */
	lhz	0,0x12(29)
	cmplwi	7,0,0x0ce6
	beq	7,1f
	cmplwi	7,0,0x0df2
	bne	7,3f
1:	mflr	0
	std	0,16(1)
	stdu	1,-128(1)
	mr	3,29
	bl	nex_need_key
	nop
	addi	1,1,128
	ld	0,16(1)
	mtlr	0
	cmpwi	7,3,0
	bne	7,2f
3:	b	NE_E2DC4		/* as before: done */
2:	b	NE_E2E34		/* SET feature: new key */
/* from FUN_BB6B8 at 0xBBB90 (lwz r7,0x3C8(r1), before bl FUN_A7834); r19 =
 * address, r1+0x158 = record; r3..r12 are dead there, LR is saved by
 * FUN_BB6B8's prologue */
boot_stub:
	mr	3,19
	addi	4,1,0x158
	bl	nex_boot
	nop
	lwz	7,0x3c8(1)
	.long	0		/* b 0xBBB94 */

/* PS menu "Assign Slots" (nex.c, end): in .vtext at NEXVMC_BASE (nex.ld,
 * netemu_patch.py), entry table read by the patcher. */
	.section .vtext.start,"ax"
	.globl _vstart
_vstart:
	.quad	venter_stub, vcross_stub, vcircle_stub, vtext_thunk
venter_stub:	/* page 1 enter (vtable 0x949A78+0x10, own OPD) */
	b	nvm_enter
vcross_stub:	/* page 1 confirm (+0x30, own OPD) */
	b	nvm_cross
vcircle_stub:	/* page 1 back (+0x38, own OPD) */
	b	nvm_circle
vtext_thunk:	/* FUN_270C24 at 0x270CE4, for "bl FUN_27E538" (item text):
		 * r3 = text object, r0 = item id << 2 (lwzx index, still live) */
	cmplwi	7,0,0x40 << 2		/* ID_FIRST */
	bge	7,1f
	b	NE_27E538
1:	srwi	4,0,2
	b	nvm_text
