/* Boot shim linker script (AArch64 freestanding).
 *
 * One PT_LOAD segment (RWX) covering every section, ELF file headers
 * included (FILEHDR PHDRS), as the ABL/QEMU ELF loaders expect.  .text
 * is the first section, at SHIM_BASE, so _start is the first byte of
 * the flat shim.bin produced by objcopy -O binary (the ELF headers are
 * not a section and never enter the binary), and the ELF entry point
 * is SHIM_BASE itself.
 *
 * SHIM_BASE defaults to 0x40000000 (QEMU virt RAM base); the Makefile
 * passes --defsym,SHIM_BASE=$(SHIM_BASE), e.g. 0x80008000 for taimen.
 * The 64 KiB stack lives in .stack (NOLOAD, BSS-like: it occupies
 * memory but no file bytes); entry.S loads sp from stack_top.
 */
ENTRY(_start)

PROVIDE(SHIM_BASE = 0x40000000);

PHDRS {
	load PT_LOAD FLAGS(7) FILEHDR PHDRS;	/* R + W + X */
}

SECTIONS {
	. = SHIM_BASE;

	.text : {
		KEEP(*(.text._start))
		KEEP(*entry.o(.text))
		*(.text .text.*)
		*(.gnu.linkonce.t.*)
		. = ALIGN(16);
	} :load

	.rodata : {
		*(.rodata .rodata.*)
		*(.gnu.linkonce.r.*)
		*(.eh_frame .eh_frame_hdr)
		. = ALIGN(16);
	} :load

	.data : {
		*(.data .data.*)
		*(.gnu.linkonce.d.*)
		. = ALIGN(16);
	} :load

	.bss : {
		*(.bss .bss.*)
		*(.gnu.linkonce.b.*)
		*(COMMON)
		. = ALIGN(16);
	} :load

	.stack (NOLOAD) : {
		. = ALIGN(16);
		. += 64 * 1024;
		stack_top = .;
	} :load

	/DISCARD/ : {
		*(.note .note.* .gnu.note.*)
		*(.comment .comment.*)
	}
}
