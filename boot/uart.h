#ifndef BOOT_UART_H
#define BOOT_UART_H

/*
 * Freestanding polled UART output for early boot (AArch64).
 *
 * No initialisation function is provided (fixed API): the caller /
 * prior firmware stage is assumed to have enabled the UART clock,
 * pinmux and line format (115200 8N1 in practice).  This is the same
 * assumption Linux's polled put-char path makes: msm_poll_put_char()
 * in msm_serial.c only waits for TX-ready and writes the FIFO, it
 * does not set up clocks or baud rate.  On QEMU virt the PL011 model
 * accepts data-register writes without CR.UARTEN programming.
 *
 * Backend selection (compile-time, first match wins):
 *   -DUART_PL011   ARM PL011, UART_BASE default 0x09000000 (QEMU virt)
 *   -DUART_UARTDM  Qualcomm MSM UARTDM (BLSP UART), UART_BASE
 *                  default 0xc1b0000
 *   neither        PL011 (default)
 * UART_BASE may be overridden on the command line, e.g.
 *   -DUART_BASE=0x09000000
 *
 * Newline policy: uart_putc() expands '\n' to "\r\n" (unless the
 * previous character output was '\r', so an explicit "\r\n" is not
 * doubled).  uart_puts() and uart_hex64() are built on uart_putc(),
 * so the expansion happens in exactly one place.
 */

void uart_putc(char c);
void uart_puts(const char *s);

/* Prints exactly 16 lowercase, zero-padded hex digits,
 * most-significant nibble first, with no "0x" prefix (callers add
 * it where wanted, e.g. "addr=0x").  No trailing newline. */
void uart_hex64(unsigned long long v);

#endif /* BOOT_UART_H */
