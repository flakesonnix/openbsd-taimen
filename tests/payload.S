/*
 * Tiny stand-in OpenBSD kernel payload for QEMU shim tests.
 *
 * Entry ABI (OpenBSD ARM64, as shim leaves it): EL1, MMU off/identity,
 *   x0 = esym, x1 = 0, x2 = DTB pointer.
 * Prints a marker and the entry x0/x2 values via polled PL011 TX,
 * then spins forever.  No stack is used: entry args are kept in
 * x19 (x0) and x20 (x2); helpers use only x0-x4 and x16 (UART base).
 */
	.text
	.global _start
	.type _start, %function
_start:
	mov	x19, x0		/* esym */
	mov	x20, x2		/* DTB ptr */
	movz	x16, #0x0900, lsl #16	/* PL011 base 0x09000000 */

	adr	x1, msg_alive
	bl	puts
	adr	x1, msg_x0
	bl	puts
	mov	x1, x19
	bl	print_hex64
	adr	x1, msg_x2
	bl	puts
	mov	x1, x20
	bl	print_hex64
	adr	x1, msg_nl
	bl	puts

1:	wfe
	b	1b

/* puts: x1 = NUL-terminated string; clobbers x0, x1, x2. */
puts:
puts_loop:
	ldrb	w0, [x1], #1
	cbz	w0, puts_ret
puts_wait:
	ldr	w2, [x16, #0x18]	/* FR */
	tst	w2, #(1 << 5)		/* TXFF */
	b.ne	puts_wait
	str	w0, [x16]		/* DR */
	b	puts_loop
puts_ret:
	ret

/* print_hex64: x1 = value; prints 16 lowercase hex digits, no prefix. */
print_hex64:
	mov	x2, #60			/* shift of top nibble */
hex_loop:
	lsr	x3, x1, x2
	and	x3, x3, #0xf
	cmp	x3, #9
	b.ls	hex_digit
	add	w0, w3, #('a' - 10)
	b	hex_out
hex_digit:
	add	w0, w3, #'0'
hex_out:
	ldr	w4, [x16, #0x18]	/* FR */
	tst	w4, #(1 << 5)		/* TXFF */
	b.ne	hex_out
	str	w0, [x16]		/* DR */
	subs	x2, x2, #4
	b.ge	hex_loop
	ret

	.align	3
msg_alive:
	.asciz	"PAYLOAD-ALIVE\n"
msg_x0:
	.asciz	"x0=0x"
msg_x2:
	.asciz	"\nx2=0x"
msg_nl:
	.asciz	"\n"
	.size	_start, .-_start
