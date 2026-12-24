#include "ds5k.h"
/* Entry and thunks of the ds4p payload (position independent, no TOC).
 * The thunks replace ds5p's at the same pairing-manager sites and keep
 * their rules: each uses only the register it produces, cr7, and where it
 * passes on to ds5p r11, r12 and ctr (dead at those sites: ds5p's own
 * thunks call C code from them). */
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
	bl	ds4p_entry
	nop
	ld	2,40(1)
	addi	1,1,128
	ld	0,16(1)
	mtlr	0
	blr

import_stub:	/* timer: import(0, base) */
	mflr	0
	bl	2f
2:	mflr	4
	mtlr	0
	addi	4,4,_start-2b
	b	ds4p_import

hand_stub:	/* replaces ds5p's "bl handover_stub" at FUN_DBF34:
		 * handover(ldd, type, idx, info, base) */
	mflr	0
	bl	2f
2:	mflr	7
	mtlr	0
	addi	7,7,_start-2b
	b	ds4p_handover

attach_stub:	/* HID gamepad LDD attach: attach(ldd, hid_id, base) */
	mflr	0
	bl	2f
2:	mflr	5
	mtlr	0
	addi	5,5,_start-2b
	b	ds4p_attach

defer_stub:	/* timer: defer(hid_id, base) */
	mflr	0
	bl	2f
2:	mflr	4
	mtlr	0
	addi	4,4,_start-2b
	b	ds4p_defer

match_thunk:	/* FUN_E2EDC, VID 054C, r0 = PID: 1 for DualSense, Edge and DS4 */
	li	3,1
	cmplwi	7,0,0x0ce6
	beqlr	7
	cmplwi	7,0,0x0df2
	beqlr	7
	cmplwi	7,0,0x05c4
	beqlr	7
	cmplwi	7,0,0x09cc
	beqlr	7
	li	3,0
	blr
getid_thunk:	/* FUN_E4704: r0 = GET feature id, r31 = pairing object */
	lhz	0,0x12(31)
	cmplwi	7,0,0x05c4
	beq	7,2f
	cmplwi	7,0,0x09cc
	beq	7,2f
	cmplwi	7,0,0x0df2		/* Edge: as the DualSense */
	beq	7,3f
	cmplwi	7,0,0x0ce6
	li	0,4
	bnelr	7
3:	li	0,9
	blr
2:	li	0,0x12
	blr
setid_thunk:	/* FUN_E4988: r0 = SET feature id, r3 = pairing object */
	lhz	0,0x12(3)
	cmplwi	7,0,0x05c4
	beq	7,2f
	cmplwi	7,0,0x09cc
	beq	7,2f
	cmplwi	7,0,0x0df2
	beq	7,3f
	cmplwi	7,0,0x0ce6
	li	0,5
	bnelr	7
3:	li	0,0x0a
	blr
2:	li	0,0x13
	blr
done_thunk:	/* FUN_E4CE8, replaces "b FUN_E3D00" (r3 object, r4 SET status):
		 * a DualSense, Edge or DS4 that refused the link key is not registered */
	lhz	0,0x12(3)
	cmplwi	7,0,0x0ce6
	beq	7,2f
	cmplwi	7,0,0x0df2
	beq	7,2f
	cmplwi	7,0,0x05c4
	beq	7,2f
	cmplwi	7,0,0x09cc
	bne	7,1f
2:	cmpwi	7,4,0
	beq	7,1f
	mr	3,4
	blr
1:	lis	12,0x8000
	sldi	12,12,32
	oris	12,12,0x000e
	ori	12,12,0x3d00
	mtctr	12
	bctr
reg_thunk:	/* replaces "bl FUN_FB66C" in FUN_E3D00 (12 args, r3 vid, r4 pid) */
	clrldi	0,3,48
	cmplwi	7,0,0x054c
	bne	7,3f
	clrldi	0,4,48
	cmplwi	7,0,0x0df2
	bne	7,6f
	li	4,0x0ce6		/* Edge: ds5p registers it as a DualSense (its
					 * thunk reads r4 only for the PID check) */
	b	3f
6:	cmplwi	7,0,0x05c4
	beq	7,4f
	cmplwi	7,0,0x09cc
	bne	7,3f
4:	mr	5,4			/* register(addr, cod, pid, key, base) */
	mr	3,6
	mr	4,7
	mr	6,9
	mflr	0
	bl	2f
2:	mflr	7
	mtlr	0
	addi	7,7,_start-2b
	b	ds4p_register
3:	mflr	11			/* anything else: ds5p's register thunk */
	bl	5f
5:	mflr	12
	mtlr	11
	addi	12,12,_start-5b
	ld	12,DS4P_CTX_OFF+DS4P_REGNEXT(12)
	mtctr	12
	bctr
repair_thunk:	/* FUN_E4F6C, replaces "b 0xE5034" (already paired with this
		 * host): a DS4 or Edge pairs again once per boot, as ds5p does
		 * it for the DualSense; r29 = pairing object */
	lhz	0,0x12(29)
	cmplwi	7,0,0x0df2
	beq	7,4f
	cmplwi	7,0,0x05c4
	beq	7,4f
	cmplwi	7,0,0x09cc
	beq	7,4f
	mflr	11			/* anything else: ds5p's repair thunk */
	bl	5f
5:	mflr	12
	mtlr	11
	addi	12,12,_start-5b
	ld	12,DS4P_CTX_OFF+DS4P_REPNEXT(12)
	mtctr	12
	bctr
4:	mflr	0
	std	0,16(1)
	stdu	1,-128(1)
	mr	3,29			/* need_key(obj, base) */
	bl	2f
2:	mflr	4
	addi	4,4,_start-2b
	bl	ds4p_need_key
	addi	1,1,128
	ld	0,16(1)
	mtlr	0
	cmpwi	7,3,0
	bne	7,1f
	lis	12,0x8000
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
stub_table:	/* offsets from _start, read by ds4p_entry */
	.quad import_stub-_start, match_thunk-_start, getid_thunk-_start
	.quad setid_thunk-_start, done_thunk-_start, reg_thunk-_start
	.quad repair_thunk-_start, hand_stub-_start, attach_stub-_start
	.quad defer_stub-_start
