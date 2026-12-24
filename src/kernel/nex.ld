OUTPUT_FORMAT("elf64-powerpc")
OUTPUT_ARCH(powerpc:common64)
ENTRY(_start)
/* emulator code the thunks branch to (nexstart.S) */
NE_A4460 = 0xA4460;	/* FUN_A4460: BT registration */
NE_E2AE8 = 0xE2AE8;	/* FUN_E2A24: unlock, return r31 */
NE_E2C6C = 0xE2C6C;	/* FUN_E2A24: bl FUN_E1C20 (register) */
NE_E42FC = 0xE42FC;	/* FUN_E429C: return r9 (-1: not a pairing device) */
NE_E437C = 0xE437C;	/* FUN_E429C: pairing device (r11, r10) */
NE_E2DC4 = 0xE2DC4;	/* FUN_E2D50: return (done) */
NE_E2E34 = 0xE2E34;	/* FUN_E2D50: SET feature, new key */
SECTIONS
{
	. = 0x2D0000;		/* NEX_BASE, up to 0x2E0000: zero tail of ps2_netemu 4.84 (netemu_patch.py) */
	.text : { *(.text.start) *(.text .text.*) }
	.opd  : { *(.opd) }
	.rodata : { *(.rodata .rodata.*) }
	.toc  : { *(.toc .got) }
	.data : { *(.data .data.*) }
	.bss  : { *(.bss .bss.*) *(COMMON) }
	/DISCARD/ : { *(.comment) *(.note*) *(.eh_frame) }
}
