/*
 * Copyright (c) 2026 OpenBSD contributors.
 *
 * Permission to use, copy, modify, and distribute this software for any
 * purpose with or without fee is hereby granted, provided that the above
 * copyright notice and this permission notice appear in all copies.
 *
 * THE SOFTWARE IS PROVIDED "AS IS" AND THE AUTHOR DISCLAIMS ALL WARRANTIES
 * WITH REGARD TO THIS SOFTWARE INCLUDING ALL IMPLIED WARRANTIES OF
 * MERCHANTABILITY AND FITNESS. IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR
 * ANY SPECIAL, DIRECT, INDIRECT, OR CONSEQUENTIAL DAMAGES OR ANY DAMAGES
 * WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR PROFITS, WHETHER IN AN
 * ACTION OF CONTRACT, NEGLIGENCE OR OTHER TORTIOUS ACTION, ARISING OUT OF
 * OR IN CONNECTION WITH THE USE OR PERFORMANCE OF THIS SOFTWARE.
 */

#ifndef _QCUARTDM_H_
#define _QCUARTDM_H_

#include <sys/device.h>

#include <machine/bus.h>

/*
 * Qualcomm MSM UARTDM (BLSP QUPv2 UART) registers.  Offsets and bit
 * meanings follow Linux drivers/tty/serial/msm_serial.c (MSM_UART_*
 * and UARTDM_* defines at the top of that file), cross-checked
 * against boot/uart.c in this tree, which uses the same polled
 * TX sequence on taimen BLSP2 UART1 (serial@c1b0000).
 */
#define	QCUARTDM_SR			0x08	/* status (read) */
#define	 QCUARTDM_SR_RX_READY		(1U << 0)
#define	 QCUARTDM_SR_TX_READY		(1U << 2)
#define	 QCUARTDM_SR_TX_EMPTY		(1U << 3)
#define	QCUARTDM_CR			0x10	/* command/control */
#define	 QCUARTDM_CR_CMD_RESET_RX	(1U << 4)
#define	 QCUARTDM_CR_CMD_RESET_TX	(2U << 4)
#define	 QCUARTDM_CR_CMD_RESET_TX_READY	(3U << 8)
#define	 QCUARTDM_CR_TX_ENABLE		(1U << 2)
#define	 QCUARTDM_CR_RX_ENABLE		(1U << 0)
#define	QCUARTDM_ISR			0x14	/* status (read) */
#define	QCUARTDM_IMR			0x14	/* interrupt mask (write) */
#define	 QCUARTDM_ISR_TX_READY		(1U << 7)
#define	QCUARTDM_TFWR			0x1c	/* TX FIFO watermark config */
#define	QCUARTDM_DMEN			0x3c	/* DMA mode enable */
#define	QCUARTDM_NCF_TX			0x40	/* TX char count (DM mode) */
#define	QCUARTDM_TF			0x70	/* TX FIFO (write, DM mode) */
#define	QCUARTDM_RF			0x70	/* RX FIFO (read, DM mode) */

/* Smallest register window covering every register used below. */
#define	QCUARTDM_SPACE			0x74

struct qcuartdm_softc {
	struct device		sc_dev;
	bus_space_tag_t		sc_iot;
	bus_space_handle_t	sc_ioh;
	int			sc_conspeed;	/* stdout speed if console */
};

/* Called from consinit() (machdep glue) before autoconf. */
void	qcuartdm_init_cons(void);

/* Console glue, modelled on qcuartcnattach() in dev/ic/qcuart.c. */
int	qcuartdmcnattach(bus_space_tag_t, bus_addr_t, bus_size_t);
int	qcuartdmcngetc(dev_t);
void	qcuartdmcnputc(dev_t, int);
void	qcuartdmcnpollc(dev_t, int);

#endif /* _QCUARTDM_H_ */
