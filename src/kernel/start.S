/* Entry and hook stubs of the ds5k payload (position independent, no TOC).
 * Each stub finds the payload base and passes it as the first free argument
 * register, then tail-calls the C hook. */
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
	bl	payload_entry
	nop
	ld	2,40(1)
	addi	1,1,128
	ld	0,16(1)
	mtlr	0
	blr

.macro STUB name, reg, target
\name:
	mflr	0
	bl	2f
2:	mflr	\reg
	mtlr	0
	addi	\reg,\reg,_start-2b
	b	\target
.endm

	STUB report_stub, 7, ds5k_report	/* report(dev, buf, len, flag, base) */
	STUB read_stub, 6, ds5k_read		/* read(dev, buf, size, base) */
	STUB ioctl_stub, 8, ds5k_ioctl		/* ioctl(dev, cmd, a, b, c, base) */
	STUB attach_stub, 5, ds5k_attach	/* attach(ldd, hid_id, base) */
	STUB defer_stub, 4, ds5k_defer		/* timer: defer(hid_id, base) */

	.balign 8
stub_table:	/* offsets from _start, read by payload_entry */
	.quad report_stub-_start, read_stub-_start, ioctl_stub-_start
	.quad attach_stub-_start, defer_stub-_start
