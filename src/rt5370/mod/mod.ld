/* rt5370 module: linked at 0, relocated by the loader (R_PPC64_ADDR64 only, see mkmod.py) */
OUTPUT_FORMAT("elf64-powerpc")
OUTPUT_ARCH(powerpc:common64)
ENTRY(mod_header)
SECTIONS
{
	. = 0;
	.modhdr : { *(.modhdr) }   /* header at offset 0, the same in every build */
	.text : { *(.text .text.*) }
	.rodata : { *(.rodata .rodata.*) }
	. = ALIGN(16);
	.opd  : { *(.opd) }
	. = ALIGN(256);
	.got  : { *(.toc) *(.got) }
	.data : { *(.data .data.* .sdata .sdata.*) }
	. = ALIGN(16);
	__bss_start = .;
	.bss  : { *(.sbss .sbss.* .bss .bss.*) *(COMMON) }
	__end = .;
	.modmeta 0 (INFO) : { KEEP(*(.modmeta)) }   /* not loaded: mkmod.py puts it into the file */
	/DISCARD/ : { *(.comment) *(.note*) *(.eh_frame) }
}
