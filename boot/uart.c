/*
 * Freestanding polled UART TX.  See uart.h for the backend-selection
 * and newline policies.
 *
 * '\n' -> "\r\n" expansion lives only in uart_putc(); uart_puts()
 * calls uart_putc() per character, so there is no double-CR.
 * uart_putc() remembers whether the previous character was '\r' so
 * that a caller-supplied "\r\n" is not turned into "\r\r\n".
 */

#include "uart.h"

static int uart_prev_is_cr;

/* Backend selection: PL011 wins if both macros are defined. */
#if defined(UART_PL011)
#define BOOT_UART_IS_PL011 1
#elif defined(UART_UARTDM)
#define BOOT_UART_IS_PL011 0
#else
#define BOOT_UART_IS_PL011 1
#endif

#if !BOOT_UART_IS_PL011
/*
 * ---------------------------------------------------------------------
 * Qualcomm MSM UARTDM (BLSP UART)
 *
 * Register offsets verified against the PRIMARY source below (there
 * is no separate msm_serial.h in current Linux; the macros live at
 * the top of msm_serial.c -- fetching .../msm_serial.h from the same
 * tree returns 404):
 *
 *   https://raw.githubusercontent.com/torvalds/linux/master/drivers/tty/serial/msm_serial.c
 *
 * Exact macro definitions copied from that file:
 *
 *   #define MSM_UART_MR1			0x0000
 *   #define MSM_UART_MR2			0x0004
 *   #define MSM_UART_CSR			0x0008
 *   #define MSM_UART_TF			0x000C
 *   #define UARTDM_TF			0x0070
 *   #define MSM_UART_CR				0x0010
 *   #define MSM_UART_CR_CMD_RESET_TX		(2 << 4)
 *   #define MSM_UART_CR_CMD_RESET_TX_READY	(3 << 8)
 *   #define MSM_UART_CR_TX_ENABLE			BIT(2)
 *   #define MSM_UART_IMR			0x0014
 *   #define MSM_UART_IPR			0x0018
 *   #define MSM_UART_TFWR			0x001C
 *   #define MSM_UART_RFWR			0x0020
 *   #define UARTDM_DMEN			0x3C
 *   #define UARTDM_DMRX			0x34
 *   #define UARTDM_NCF_TX			0x40
 *   #define UARTDM_RX_TOTAL_SNAP		0x38
 *   #define UARTDM_RXFS			0x50
 *   #define MSM_UART_SR			0x0008
 *   #define MSM_UART_SR_TX_EMPTY		BIT(3)
 *   #define MSM_UART_SR_TX_READY		BIT(2)
 *   #define MSM_UART_RF			0x000C
 *   #define UARTDM_RF			0x0070
 *   #define MSM_UART_MISR			0x0010
 *   #define MSM_UART_ISR			0x0014
 *   #define MSM_UART_ISR_TX_READY		BIT(7)
 *
 * Note on the "TFWR_FULL" idea: in this driver MSM_UART_TFWR (0x1C)
 * is a writable TX-FIFO *watermark configuration* register
 * (msm_set_baud_rate() writes 10 to it); there is no TFWR_FULL
 * status bit.  Every polled/PIO TX path in the file instead polls
 * MSM_UART_SR.TX_READY:
 *
 *   msm_poll_put_char():  if (is_uartdm) msm_reset_dm_count(port, 1);
 *                         while (!(msm_read(port, MSM_UART_SR) &
 *                                  MSM_UART_SR_TX_READY))
 *                                 cpu_relax();
 *                         msm_write(port, c, UARTDM_TF);
 *                         while (!(msm_read(port, MSM_UART_SR) &
 *                                  MSM_UART_SR_TX_READY))
 *                                 cpu_relax();
 *
 *   msm_reset_dm_count(): msm_wait_for_xmitr(port);
 *                         msm_write(port, count, UARTDM_NCF_TX);
 *                         msm_read(port, UARTDM_NCF_TX);
 *
 *   msm_wait_for_xmitr(): while (!(msm_read(port, MSM_UART_SR) &
 *                                  MSM_UART_SR_TX_EMPTY)) {
 *                                 if (msm_read(port, MSM_UART_ISR) &
 *                                     MSM_UART_ISR_TX_READY)
 *                                         break;
 *                                 udelay(1); ...timeout...; }
 *                         msm_write(port, MSM_UART_CR_CMD_RESET_TX_READY,
 *                                   MSM_UART_CR);
 *
 *   __msm_console_write() (PIO console): same SR.TX_READY poll and
 *   UARTDM_TF word writes, after msm_reset_dm_count().
 *
 * uart_raw_putc() below is msm_poll_put_char() with count==1,
 * minus the udelay()/timeout (no timer is assumed freestanding):
 * the wait_for_xmitr loop becomes a plain spin on TX_EMPTY /
 * ISR.TX_READY, followed by the same CR_CMD_RESET_TX_READY write,
 * NCF_TX=1 write and read-back.  Writing one byte to the 32-bit TF
 * FIFO register is what msm_poll_put_char() does; NCF_TX=1 tells
 * the hardware only the low byte is valid.  Like the Linux poll
 * path, this assumes clocks/pinmux/baud/TX-enable were already set
 * up by prior firmware (cf. the earlycon "qcom,msm-uartdm" setup,
 * which only clears DMEN, resets RX/TX and sets CR_TX_ENABLE before
 * reusing this same write path).
 * ---------------------------------------------------------------------
 */

#ifndef UART_BASE
#define UART_BASE 0xc1b0000UL /* BLSP2 UART1, per task specification */
#endif

#define MSM_UART_SR			0x0008
#define MSM_UART_SR_TX_EMPTY		(1u << 3)
#define MSM_UART_SR_TX_READY		(1u << 2)

#define MSM_UART_CR			0x0010
#define MSM_UART_CR_CMD_RESET_TX_READY	(3u << 8)

#define MSM_UART_ISR			0x0014
#define MSM_UART_ISR_TX_READY		(1u << 7)

#define UARTDM_NCF_TX			0x0040
#define UARTDM_TF			0x0070

static volatile unsigned int *const uart_base =
    (volatile unsigned int *)(unsigned long)UART_BASE;

static unsigned int uartdm_read(unsigned int off)
{
	return uart_base[off / 4];
}

static void uartdm_write(unsigned int off, unsigned int val)
{
	uart_base[off / 4] = val;
}

/* msm_reset_dm_count(port, 1) / msm_wait_for_xmitr(), polled. */
static void uartdm_reset_dm_count_1(void)
{
	while (!(uartdm_read(MSM_UART_SR) & MSM_UART_SR_TX_EMPTY)) {
		if (uartdm_read(MSM_UART_ISR) & MSM_UART_ISR_TX_READY)
			break;
	}
	uartdm_write(MSM_UART_CR, MSM_UART_CR_CMD_RESET_TX_READY);
	uartdm_write(UARTDM_NCF_TX, 1);
	(void)uartdm_read(UARTDM_NCF_TX);
}

static void uart_raw_putc(char c)
{
	uartdm_reset_dm_count_1();

	while (!(uartdm_read(MSM_UART_SR) & MSM_UART_SR_TX_READY))
		/* spin */;
	uartdm_write(UARTDM_TF, (unsigned char)c);
	while (!(uartdm_read(MSM_UART_SR) & MSM_UART_SR_TX_READY))
		/* spin */;
}

#else /* PL011 (default, and when -DUART_PL011 is given) */
/*
 * ARM PL011: DR at +0x00, FR at +0x18, TXFF is FR bit 5.
 */

#ifndef UART_BASE
#define UART_BASE 0x09000000UL /* QEMU virt PL011 */
#endif

#define PL011_DR		0x00
#define PL011_FR		0x18
#define PL011_FR_TXFF		(1u << 5)

static volatile unsigned int *const uart_base =
    (volatile unsigned int *)(unsigned long)UART_BASE;

static void uart_raw_putc(char c)
{
	while (uart_base[PL011_FR / 4] & PL011_FR_TXFF)
		/* spin */;
	uart_base[PL011_DR / 4] = (unsigned char)c;
}

#endif

void uart_putc(char c)
{
	if (c == '\n' && !uart_prev_is_cr)
		uart_raw_putc('\r');
	uart_raw_putc(c);
	uart_prev_is_cr = (c == '\r');
}

void uart_puts(const char *s)
{
	if (s == 0)
		return;
	while (*s != '\0')
		uart_putc(*s++);
}

void uart_hex64(unsigned long long v)
{
	int shift;

	for (shift = 60; shift >= 0; shift -= 4) {
		unsigned int nib = (unsigned int)((v >> shift) & 0xfULL);

		uart_putc(nib < 10 ? (char)('0' + nib) : (char)('a' + nib - 10));
	}
}
