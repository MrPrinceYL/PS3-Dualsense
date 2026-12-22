#include "ds5k.h"
/* Entry and stubs of the ds5p payload (position independent, no TOC). */
	.section .text.start,"ax"
	.globl _start
_start:
	mflr	0
	std	0,16(1)
	stdu	1,-128(1)
	std	2,40(1)
	bl	1f
1:	mflr	3
	addi	3,3,_start-1b		/* r3 = base, r4 = address of the stub table */
	addi	4,3,stub_table-_start
	bl	pair_entry
	nop
	ld	2,40(1)
	addi	1,1,128
	ld	0,16(1)
	mtlr	0
	blr

handover_stub:	/* replaces "bl FUN_D4E9C": handover(ldd, type, idx, info, base) */
	mflr	0
	bl	2f
2:	mflr	7
	mtlr	0
	addi	7,7,_start-2b
	b	ds5p_handover

attach_stub:	/* HID gamepad LDD attach: attach(ldd, hid_id, base) */
	mflr	0
	bl	2f
2:	mflr	5
	mtlr	0
	addi	5,5,_start-2b
	b	ds5p_attach

defer_stub:	/* timer: defer(hid_id, base) */
	mflr	0
	bl	2f
2:	mflr	4
	mtlr	0
	addi	4,4,_start-2b
	b	ds5p_defer

wake_stub:	/* timer from ds5k: wake(dev, base) */
	mflr	0
	bl	2f
2:	mflr	4
	mtlr	0
	addi	4,4,_start-2b
	b	ds5p_wake

import_stub:	/* timer: import(0, base) */
	mflr	0
	bl	2f
2:	mflr	4
	mtlr	0
	addi	4,4,_start-2b
	b	ds5p_import

/* USB pairing thunks, reached by "b"/"bl" patched into the pairing manager.
 * They use only the register they produce and cr7 (dead at each site). */
match_thunk:	/* FUN_E2EDC, VID 054C, r0 = PID: return 1 for the DualSense */
	cmplwi	7,0,0x0ce6
	li	3,1
	beqlr	7
	li	3,0
	blr
getid_thunk:	/* FUN_E4704: r0 = GET feature id, r31 = pairing object */
	lhz	0,0x12(31)
	cmplwi	7,0,0x0ce6
	li	0,4
	bnelr	7
	li	0,9
	blr
setid_thunk:	/* FUN_E4988: r0 = SET feature id, r3 = pairing object */
	lhz	0,0x12(3)
	cmplwi	7,0,0x0ce6
	li	0,5
	bnelr	7
	li	0,0x0a
	blr
done_thunk:	/* FUN_E4CE8, replaces "b FUN_E3D00" (r3 object, r4 SET status):
		 * a DualSense that refused the link key is not registered */
	lhz	0,0x12(3)
	cmplwi	7,0,0x0ce6
	bne	7,1f
	cmpwi	7,4,0
	beq	7,1f
	mr	3,4
	blr
1:	lis	12,0x8000
	sldi	12,12,32
	oris	12,12,0x000e
	ori	12,12,0x3d00
	mtctr	12
	bctr
rec_stub:	/* replaces "bl FUN_F07F8" in VSH's device registration (r5 record).
		 * a DualSense always gets the full record of the template: HID
		 * descriptor, and the wake bit VSH's own record lacks. */
	lhz	0,2(5)
	cmplwi	7,0,0x054c
	bne	7,9f
	lhz	0,4(5)
	cmplwi	7,0,0x0ce6
	bne	7,9f
	mflr	0
	bl	1f
1:	mflr	5
	mtlr	0
	addi	5,5,_start-1b
	addi	12,5,DS5P_CTX_OFF
	lwz	0,DS5P_NFIX(12)
	addi	0,0,1
	stw	0,DS5P_NFIX(12)
	addi	5,5,DS5P_TPL_OFF
9:	lis	12,0x8000
	sldi	12,12,32
	oris	12,12,0x000f
	ori	12,12,0x07f8
	mtctr	12
	bctr
reg_stub:	/* replaces "bl FUN_FB66C" in FUN_E3D00 (12 args, r3 vid, r4 pid) */
	clrldi	0,3,48
	cmplwi	7,0,0x054c
	bne	7,3f
	clrldi	0,4,48
	cmplwi	7,0,0x0ce6
	bne	7,3f
	mr	3,6			/* register(addr, cod, name, key, base) */
	mr	4,7
	mr	5,8
	mr	6,9
	mflr	0
	bl	2f
2:	mflr	7
	mtlr	0
	addi	7,7,_start-2b
	b	ds5p_register
3:	lis	12,0x8000		/* anything else: the original FUN_FB66C */
	sldi	12,12,32
	oris	12,12,0x000f
	ori	12,12,0xb66c
	mtctr	12
	bctr
repair_thunk:	/* FUN_E4F6C, replaces "b 0xE5034" (already paired with this
		 * host: done without SET). A DualSense whose link key the
		 * plugin lacks (the PS2 emulator needs it) pairs again once:
		 * fresh key, which ds5p hands over. r29 = pairing object */
	lhz	0,0x12(29)
	cmplwi	7,0,0x0ce6
	bne	7,3f
	mflr	0
	std	0,16(1)
	stdu	1,-128(1)
	mr	3,29			/* need_key(obj, base) */
	bl	2f
2:	mflr	4
	addi	4,4,_start-2b
	bl	ds5p_need_key
	addi	1,1,128
	ld	0,16(1)
	mtlr	0
	cmpwi	7,3,0
	bne	7,1f
3:	lis	12,0x8000
	sldi	12,12,32
	oris	12,12,0x000e
	ori	12,12,0x5034		/* as before: done */
	mtctr	12
	bctr
1:	lis	12,0x8000
	sldi	12,12,32
	oris	12,12,0x000e
	ori	12,12,0x50a4		/* bl FUN_E4988: SET feature, new key */
	mtctr	12
	bctr

	.balign 8
stub_table:	/* offsets from _start, read by pair_entry (indexes 3..14) */
	.quad 0, 0, 0
	.quad match_thunk-_start, getid_thunk-_start, setid_thunk-_start
	.quad done_thunk-_start, reg_stub-_start, handover_stub-_start
	.quad rec_stub-_start, attach_stub-_start, defer_stub-_start
	.quad wake_stub-_start, repair_thunk-_start, import_stub-_start
