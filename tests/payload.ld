/* Link payload ELF at PA 0x50000000 (QEMU RAM) for the shim ELF loader,
 * which copies PT_LOAD segments by p_paddr. Entry is _start. */
ENTRY(_start)

PHDRS {
	text PT_LOAD FLAGS(5);	/* R + X */
}

SECTIONS {
	. = 0x50000000;

	.text : {
		KEEP(*(.text._start))
		*(.text*)
		*(.rodata*)
		. = ALIGN(8);
	} :text

	/DISCARD/ : {
		*(.eh_frame*)
		*(.ARM.exidx*)
		*(.ARM.extab*)
		*(.comment*)
		*(.note*)
	}
}
