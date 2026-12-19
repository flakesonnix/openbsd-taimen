/* entry.S - AArch64 freestanding _start for the Pixel 2 XL boot shim.
 *
 * Boot protocol (ARM64 Linux, stub image): entered at EL1 (or EL2) with
 * MMU off, DAIF masked, x0 = DTB physical address. The entry EL is
 * preserved (no EL drop/raise, no eret); MMU/cache/TLB setup is handled
 * later in C. No libc; the only external call is shim_main().
 *
 * Link contract: the linker script provides the external symbol
 * `stack_top` (top of stack, must be 16-byte aligned) and places .text
 * at the image load/entry address. void shim_main(unsigned long dtb_pa)
 * never returns (it calls the payload or spins).
 */

	.text
	.balign 4
	.global _start
	.type _start, %function
_start:
#ifdef TEST_HARNESS
	/* QEMU loader harness: no DTB pointer in x0, fake one instead.
	 * Override with -DTEST_DTB_ADDR=<addr> at assembly time. */
#ifndef TEST_DTB_ADDR
#define TEST_DTB_ADDR 0x44000000
#endif
	ldr	x0, =TEST_DTB_ADDR
#endif
	mov	x19, x0		/* save dtb_pa in callee-saved register */
	ldr	x0, =stack_top	/* external symbol from linker script */
	mov	sp, x0		/* (ldr literal cannot target SP directly) */
	mov	x29, xzr	/* frame pointer: null sentinel */
	mov	x30, xzr	/* link register: null sentinel (bl overwrites) */
	mov	x0, x19		/* arg0 for shim_main(unsigned long dtb_pa) */
	bl	shim_main
1:	b	1b		/* unreachable: shim_main never returns */
	.size _start, .-_start

	.section .note.GNU-stack,"",%progbits
