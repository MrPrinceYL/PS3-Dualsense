OUTPUT_FORMAT("elf64-powerpc")
OUTPUT_ARCH(powerpc:common64)
ENTRY(_start)
SECTIONS
{
	. = 0;
	.text : { *(.text.start) *(.text .text.*) }
	.opd  : { *(.opd) }
	.rodata : { *(.rodata .rodata.*) }
	.toc  : { *(.toc .got) }
	.data : { *(.data .data.*) }
	.bss  : { *(.bss .bss.*) *(COMMON) }
	/DISCARD/ : { *(.comment) *(.note*) *(.eh_frame) }
}
