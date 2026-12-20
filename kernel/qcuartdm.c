/*
 * Copyright (c) 2026 TODO <TODO@openbsd.org>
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
 *
 * NOTE: contributor name/address above is a placeholder.  Replace it
 * with the actual author's name and address before any upstream
 * submission.  Licence text is the ISC-style grant used by
 * qcuart_fdt.c in OpenBSD 8.0.
 */

/*
 * Qualcomm MSM UARTDM -- the BLSP/QUPv2 UART found on MSM8998
 * (taimen BLSP2 UART1, /soc/serial@0c1b0000, reg 0xc1b0000,
 * "qcom,msm-uartdm-v1.4").  This is not the GENI UART handled by
 * qcuart(4); MSM8998 predates GENI, so none of its compatibles
 * match here.
 *
 * Scope: polled early console (unchanged from v0) plus a normal
 * tty(4) wedge (C.9 WP3), following the OpenBSD FDT UART pattern
 * of qcuart/amluart in OpenBSD 8.0 (dev/ic/qcuart.c +
 * dev/fdt/qcuart_fdt.c, dev/fdt/amluart.c): consinit() probes the
 * stdout-path node via fdt_find_cons() and installs cn_tab
 * before autoconf; attach() later maps the same registers for
 * the device unit, establishes a soft interrupt for RX delivery
 * and a hard interrupt (DT interrupt, index 0) for RX/TX, and
 * sets cn_dev from this driver's own character major at the
 * device unit.  The cfdriver is therefore DV_TTY, so console
 * and tty coexist on the console unit exactly as with com(4).
 *
 * Still deliberately absent: DMA/BAM (DMEN is kept 0; TX/RX are
 * programmed-I/O through the DM FIFO registers TF/RF at 0x70,
 * with DMRX used only for stale-event flushing as in the Linux
 * PIO path), modem pins/status (no CTS/DCD handling; carrier is
 * always asserted at open, TIOCMGET reports soft bits), and a
 * real clock source.  Baud programming is fixed at the
 * firmware 115200n8 for now: qcuartdm_param() computes a CSR
 * code + stale timeout from the Linux msm_serial divisor table
 * assuming a 19.2MHz source, but no standard baud (115200
 * included) is within tolerance of that table at 19.2MHz --
 * Linux reaches them via clk_round_rate() on the GCC core
 * clock, which has no OpenBSD provider yet.  So a 115200
 * request leaves CSR/IPR at their firmware values (TODO: real
 * core clock from a GCC driver), a request that does hit the
 * table within 2% programs them, and anything else is EINVAL.
 * MR1/MR2 format bits (data bits, parity, stop bits, CRTSCTS
 * flow-control enables) are programmed unconditionally.
 *
 * Register offsets/bits and command encodings follow Linux
 * drivers/tty/serial/msm_serial.c (the MSM_UART and UARTDM
 * defines
 * and the PIO paths msm_handle_rx_dm/msm_handle_tx_pio/
 * msm_set_baud_rate/msm_poll_put_char); no Linux code is copied.
 * Note the read/write overlays at the same offsets, which the
 * v0 map did not spell out: 0x10 reads MISR (masked interrupt
 * status, IMR-encoded bits) and writes CR commands, 0x14 reads
 * ISR and writes IMR, 0x08 reads SR and writes CSR (the baud
 * divisor code).  The hard interrupt handler keys off MISR as
 * the Linux handler does; ISR_TX_READY (bit 7 at 0x14) is only
 * used by the polled DM-count helper, as before.
 *
 * TX, first light: one character per DM transfer, exactly like
 * the polled console (reset DM count to 1, wait SR TX_READY,
 * write TF).  TFWR is set to 0 so the TXLEV interrupt fires
 * when the TX FIFO has drained empty; the handler then clears
 * TS_BUSY and calls l_start() for the next character.  Chunked
 * DM transfers (latch NCF_TX=N and write packed words, as
 * Linux msm_handle_tx_pio does) are deferred until TFWR/
 * TX_READY semantics are confirmed on hardware.  If no
 * interrupt could be established, start() falls back to
 * draining synchronously with the polled console sequence --
 * search for "POLLED FALLBACK" below; that path is marked for
 * removal once the interrupt is verified on hardware.
 *
 * RX, first light: RXLEV/RXSTALE interrupt, drain SR RX_READY
 * by reading RF into a two-buffer ring at hard-interrupt level,
 * deliver to the line discipline from soft interrupt (the
 * qcuart/amluart ixbuf pattern).  Short trailing input held in
 * the DM packing buffer is flushed by the stale mechanism
 * (RESET_STALE_INT + DMRX=max + STALE_EVENT_ENABLE, as in
 * Linux); precise use of RXFS packing counts is a TODO.
 *
 * OpenBSD 8.0 integration (patches/0001-qcuartdm-driver.patch):
 * this file is added as sys/dev/fdt/qcuartdm_fdt.c;
 * sys/dev/fdt/files.fdt gains a `device qcuartdm' plus
 * `attach qcuartdm at fdt with qcuartdm_fdt' next to qcuart;
 * sys/arch/arm64/conf/GENERIC gains `qcuartdm* at fdt?' (required,
 * otherwise the machdep.c call below has no definition to link
 * against); and sys/arch/arm64/arm64/machdep.c consinit() calls
 * qcuartdm_init_cons() right after qcuart_init_cons().  The
 * GENERIC and machdep.c hunks are separate, clearly-marked hunks
 * in the patch: machdep.c is A3's file and a TAIMEN config (A4)
 * derived from GENERIC must not duplicate the qcuartdm line.
 * The `device qcuartdm' line also allocates the character major
 * that attach() looks up to fill cn_dev.
 */

#include <sys/param.h>
#include <sys/conf.h>
#include <sys/fcntl.h>
#include <sys/proc.h>
#include <sys/systm.h>
#include <sys/tty.h>
#include <sys/uio.h>
#include <sys/device.h>

#include <machine/bus.h>
#include <machine/cpu.h>
#include <machine/fdt.h>

#include <dev/cons.h>

#include <dev/ofw/fdt.h>
#include <dev/ofw/openfirm.h>
#include <dev/ofw/ofw_clock.h>
#include <dev/ofw/ofw_pinctrl.h>

/*
 * Qualcomm MSM UARTDM (BLSP QUPv2 UART) registers.  Offsets and bit
 * meanings follow Linux drivers/tty/serial/msm_serial.c (MSM_UART_*
 * and UARTDM_* defines at the top of that file), cross-checked
 * against the polled TX sequence used on taimen BLSP2 UART1
 * (/soc/serial@0c1b0000).
 */
#define	QCUARTDM_MR1			0x00	/* mode reg 1 */
#define	 QCUARTDM_MR1_RX_RDY_CTL	(1U << 7)
#define	 QCUARTDM_MR1_CTS_CTL		(1U << 6)
#define	QCUARTDM_MR2			0x04	/* mode reg 2 */
#define	 QCUARTDM_MR2_ERROR_MODE	(1U << 6)
#define	 QCUARTDM_MR2_BITS_PER_CHAR_MASK 0x30
#define	 QCUARTDM_MR2_BITS_PER_CHAR_5	(0x0 << 4)
#define	 QCUARTDM_MR2_BITS_PER_CHAR_6	(0x1 << 4)
#define	 QCUARTDM_MR2_BITS_PER_CHAR_7	(0x2 << 4)
#define	 QCUARTDM_MR2_BITS_PER_CHAR_8	(0x3 << 4)
#define	 QCUARTDM_MR2_STOP_BIT_LEN_MASK	(0x3 << 2)
#define	 QCUARTDM_MR2_STOP_BIT_LEN_ONE	(0x1 << 2)
#define	 QCUARTDM_MR2_STOP_BIT_LEN_TWO	(0x3 << 2)
#define	 QCUARTDM_MR2_PARITY_MODE_MASK	0x3
#define	 QCUARTDM_MR2_PARITY_MODE_NONE	0x0
#define	 QCUARTDM_MR2_PARITY_MODE_ODD	0x1
#define	 QCUARTDM_MR2_PARITY_MODE_EVEN	0x2
#define	 QCUARTDM_MR2_PARITY_MODE_SPACE	0x3
#define	QCUARTDM_SR			0x08	/* status (read) */
#define	 QCUARTDM_SR_RX_READY		(1U << 0)
#define	 QCUARTDM_SR_TX_READY		(1U << 2)
#define	 QCUARTDM_SR_TX_EMPTY		(1U << 3)
#define	 QCUARTDM_SR_OVERRUN		(1U << 4)
#define	 QCUARTDM_SR_PAR_FRAME_ERR	(1U << 5)
#define	 QCUARTDM_SR_RX_BREAK		(1U << 6)
#define	QCUARTDM_CSR			0x08	/* baud code (write) */
#define	QCUARTDM_CR			0x10	/* command/control (write) */
#define	 QCUARTDM_CR_CMD_RESET_RX	(1U << 4)
#define	 QCUARTDM_CR_CMD_RESET_ERR	(3U << 4)
#define	 QCUARTDM_CR_CMD_START_BREAK	(5U << 4)
#define	 QCUARTDM_CR_CMD_STOP_BREAK	(6U << 4)
#define	 QCUARTDM_CR_CMD_RESET_STALE_INT	(8U << 4)
#define	 QCUARTDM_CR_CMD_RESET_TX	(2U << 4)
#define	 QCUARTDM_CR_CMD_RESET_TX_READY	(3U << 8)
#define	 QCUARTDM_CR_CMD_STALE_EVENT_ENABLE (80U << 4)
#define	 QCUARTDM_CR_TX_ENABLE		(1U << 2)
#define	 QCUARTDM_CR_RX_ENABLE		(1U << 0)
#define	QCUARTDM_MISR			0x10	/* masked intr status (read) */
#define	QCUARTDM_ISR			0x14	/* status (read) */
#define	QCUARTDM_IMR			0x14	/* interrupt mask (write) */
#define	 QCUARTDM_IMR_TXLEV		(1U << 0)
#define	 QCUARTDM_IMR_RXSTALE		(1U << 3)
#define	 QCUARTDM_IMR_RXLEV		(1U << 4)
#define	 QCUARTDM_IMR_DELTA_CTS	(1U << 5)
#define	 QCUARTDM_IMR_CURRENT_CTS	(1U << 6)
#define	 QCUARTDM_IMR_RXBREAK_START	(1U << 10)
#define	 QCUARTDM_ISR_TX_READY		(1U << 7)
#define	QCUARTDM_IPR			0x18	/* stale timeout config */
#define	 QCUARTDM_IPR_STALE_LSB		0x1f
#define	 QCUARTDM_DM_IPR_STALE_TIMEOUT_MSB 0xffffff80U
#define	QCUARTDM_TFWR			0x1c	/* TX FIFO watermark config */
#define	QCUARTDM_RFWR			0x20	/* RX FIFO watermark config */
#define	QCUARTDM_DMRX			0x34	/* DMA RX count / stale flush */
#define	QCUARTDM_DMEN			0x3c	/* DMA mode enable */
#define	QCUARTDM_NCF_TX			0x40	/* TX char count (DM mode) */
#define	QCUARTDM_RXFS			0x50	/* RX FIFO status (packing) */
#define	QCUARTDM_TF			0x70	/* TX FIFO (write, DM mode) */
#define	QCUARTDM_RF			0x70	/* RX FIFO (read, DM mode) */

/* Smallest register window covering every register used below. */
#define	QCUARTDM_SPACE			0x74

/*
 * Bound for every polled SR/ISR wait below.  One 8N1 character at
 * 115200 baud takes ~87us on the wire; 100000 MMIO polls is a
 * generous margin over that even at tens of ns per poll, yet turns
 * a dead-clock/garbage-window hang (A/D in uartdm-attach-test.md,
 * H5 in c9-review.md) into a dropped character / retriable tty
 * timeout instead of an unbounded CPU_BUSY_CYCLE() spin.  On the
 * success path the poll/read sequence is unchanged.
 */
#define	QCUARTDM_POLL_TIMEOUT		100000

/*
 * Assumed UART core clock source for baud computation (see header
 * comment).  TODO: real rate -- and per-baud clock rounding --
 * from an MSM8998 GCC driver clock_get_frequency()/equivalent;
 * the firmware rate ABL leaves running is not documented here.
 */
#define	QCUARTDM_SRC_FREQ		19200000

struct qcuartdm_softc {
	struct device		sc_dev;
	bus_space_tag_t		sc_iot;
	bus_space_handle_t	sc_ioh;

	void			*sc_ih;
	struct soft_intrhand	*sc_si;

	struct tty		*sc_tty;
	int			sc_conspeed;	/* stdout speed if console */
	uint32_t		sc_imr;		/* IMR shadow */
	int			sc_halt;
	int			sc_cua;
	int			sc_floods;
	int			sc_overflows;
	int			sc_polltx;	/* no IRQ: polled TX fallback */
	int	 		*sc_ibuf, *sc_ibufp, *sc_ibufhigh, *sc_ibufend;
#define QCUARTDM_IBUFSIZE	128
#define QCUARTDM_IHIGHWATER	100
	int			sc_ibufs[2][QCUARTDM_IBUFSIZE];
};

/* Called from consinit() (machdep glue) before autoconf. */
void	qcuartdm_init_cons(void);

/* Console glue, modelled on qcuartcnattach() in dev/ic/qcuart.c. */
int	qcuartdmcnattach(bus_space_tag_t, bus_addr_t, bus_size_t);
int	qcuartdmcngetc(dev_t);
void	qcuartdmcnputc(dev_t, int);
void	qcuartdmcnpollc(dev_t, int);

int	qcuartdm_fdt_match(struct device *, void *, void *);
void	qcuartdm_fdt_attach(struct device *, struct device *, void *);
int	qcuartdm_fdt_activate(struct device *, int);

cdev_decl(qcuartdm);

#define DEVUNIT(x)	(minor(x) & 0x7f)
#define DEVCUA(x)	(minor(x) & 0x80)

/* open, close, read, write, ioctl, stop, tty (+ ttkqfilter). */
struct cdevsw qcuartdmdev = cdev_tty_init(3, qcuartdm);

/*
 * The `with qcuartdm_fdt' suffix in files.fdt makes config(8)
 * expect the attachment under this name (cf. qcuart_fdt_ca).
 */
const struct cfattach qcuartdm_fdt_ca = {
	sizeof(struct qcuartdm_softc), qcuartdm_fdt_match,
	qcuartdm_fdt_attach, NULL, qcuartdm_fdt_activate
};

/* DV_TTY: one cfdriver serves both the console and the tty. */
struct cfdriver qcuartdm_cd = {
	NULL, "qcuartdm", DV_TTY
};

bus_space_tag_t		qcuartdmconsiot;
bus_space_handle_t	qcuartdmconsioh;
int			qcuartdmconsattached;

struct consdev qcuartdm_cons = {
	NULL, NULL, qcuartdmcngetc, qcuartdmcnputc, qcuartdmcnpollc, NULL,
	NODEV, CN_MIDPRI
};

#define	HREAD4(iot, ioh, reg)						\
	(bus_space_read_4((iot), (ioh), (reg)))
#define	HWRITE4(iot, ioh, reg, val)					\
	bus_space_write_4((iot), (ioh), (reg), (val))
#define	SREAD4(sc, reg)							\
	HREAD4((sc)->sc_iot, (sc)->sc_ioh, (reg))
#define	SWRITE4(sc, reg, val)						\
	HWRITE4((sc)->sc_iot, (sc)->sc_ioh, (reg), (val))

struct qcuartdm_softc *qcuartdm_sc(dev_t);
struct tty	*qcuartdmtty(dev_t);
int		qcuartdm_intr(void *);
void		qcuartdm_softintr(void *);
void		qcuartdm_start(struct tty *);
int		qcuartdm_param(struct tty *, struct termios *);

static void	qcuartdm_set_imr(struct qcuartdm_softc *);

/*
 * Put the UART into the polled PIO state the console paths expect:
 * no interrupts (0x14 is IMR when written, ISR when read), no DMA
 * (DMEN=0 selects FIFO mode, DMEN bits 0/2 TX and 1/3 RX for
 * UARTDM <1.4/1.4), RX/TX FIFOs flushed, then RX+TX enabled.
 * TFWR (TX watermark) is left at its firmware value: it only
 * matters for interrupt/DMA TX pacing, not for SR polling here.
 * Baud/format registers are likewise untouched (see header).
 * Idempotent; safe to call again from attach()/resume.
 */
static void
qcuartdm_init_hw(bus_space_tag_t iot, bus_space_handle_t ioh)
{
	HWRITE4(iot, ioh, QCUARTDM_IMR, 0);
	HWRITE4(iot, ioh, QCUARTDM_DMEN, 0);
	HWRITE4(iot, ioh, QCUARTDM_CR, QCUARTDM_CR_CMD_RESET_RX);
	HWRITE4(iot, ioh, QCUARTDM_CR, QCUARTDM_CR_CMD_RESET_TX);
	HWRITE4(iot, ioh, QCUARTDM_CR,
	    QCUARTDM_CR_TX_ENABLE | QCUARTDM_CR_RX_ENABLE);
}

/*
 * Bounded SR poll: 0 once mask appears, -1 after
 * QCUARTDM_POLL_TIMEOUT polls.  First check is immediate, as in
 * the unbounded loops this replaces.
 */
static int
qcuartdm_wait_sr(bus_space_tag_t iot, bus_space_handle_t ioh, uint32_t mask)
{
	int i;

	for (i = 0; i < QCUARTDM_POLL_TIMEOUT; i++) {
		if (HREAD4(iot, ioh, QCUARTDM_SR) & mask)
			return 0;
		CPU_BUSY_CYCLE();
	}
	return -1;
}

/*
 * Latch a one-byte DM count before a TF write.  CR command writes
 * are self-clearing and do not disturb the enable bits.  The
 * NCF_TX readback orders the count write before the TF write on
 * the bus; no explicit barrier is needed on the device mapping.
 * The TX-empty/TX-ready wait is bounded by QCUARTDM_POLL_TIMEOUT:
 * on expiry return -1 without touching CR/NCF_TX, and callers
 * drop the character (console) or clear BUSY and wake (tty) so
 * the byte can be retried instead of hanging forever.
 */
static int
qcuartdm_reset_dm_count(bus_space_tag_t iot, bus_space_handle_t ioh)
{
	int i, ready = 0;

	for (i = 0; i < QCUARTDM_POLL_TIMEOUT; i++) {
		if (HREAD4(iot, ioh, QCUARTDM_SR) & QCUARTDM_SR_TX_EMPTY) {
			ready = 1;
			break;
		}
		if (HREAD4(iot, ioh, QCUARTDM_ISR) & QCUARTDM_ISR_TX_READY) {
			ready = 1;
			break;
		}
		CPU_BUSY_CYCLE();
	}
	if (!ready)
		return -1;
	HWRITE4(iot, ioh, QCUARTDM_CR, QCUARTDM_CR_CMD_RESET_TX_READY);
	HWRITE4(iot, ioh, QCUARTDM_NCF_TX, 1);
	(void)HREAD4(iot, ioh, QCUARTDM_NCF_TX);
	return 0;
}

void
qcuartdmcnputc(dev_t dev, int c)
{
	bus_space_tag_t iot = qcuartdmconsiot;
	bus_space_handle_t ioh = qcuartdmconsioh;

	if (ioh == 0)
		return;

	/* Console is best-effort: any timeout drops the character. */
	if (qcuartdm_reset_dm_count(iot, ioh) != 0)
		return;
	if (qcuartdm_wait_sr(iot, ioh, QCUARTDM_SR_TX_READY) != 0)
		return;
	HWRITE4(iot, ioh, QCUARTDM_TF, (uint32_t)c);
	(void)qcuartdm_wait_sr(iot, ioh, QCUARTDM_SR_TX_READY);
}

int
qcuartdmcngetc(dev_t dev)
{
	bus_space_tag_t iot = qcuartdmconsiot;
	bus_space_handle_t ioh = qcuartdmconsioh;

	if (ioh == 0)
		return (0);
	/* Bounded wait; 0 on timeout, as for the no-handle case. */
	if (qcuartdm_wait_sr(iot, ioh, QCUARTDM_SR_RX_READY) != 0)
		return (0);
	/* RF shares TF's offset in DM mode; reading pops the RX FIFO. */
	return (int)(HREAD4(iot, ioh, QCUARTDM_RF) & 0xff);
}

void
qcuartdmcnpollc(dev_t dev, int on)
{
	/* Interrupts are never enabled; polling is the only mode. */
}

int
qcuartdmcnattach(bus_space_tag_t iot, bus_addr_t addr, bus_size_t size)
{
	if (qcuartdmconsattached)
		return 0;
	if (size < QCUARTDM_SPACE)
		return ENXIO;

	qcuartdmconsiot = iot;
	if (bus_space_map(iot, addr, size, 0, &qcuartdmconsioh))
		return ENOMEM;

	qcuartdm_init_hw(iot, qcuartdmconsioh);
	qcuartdmconsattached = 1;

	cn_tab = &qcuartdm_cons;
	/*
	 * cn_dev stays NODEV until fdt attach(), as in com_fdt_cons
	 * before com_attach_subr() runs: early printk and DDB drive
	 * the console through cn_putc/cn_getc directly, and attach()
	 * fills in a real cn_dev (own major, device unit) once the
	 * tty wedge exists.
	 */
	return 0;
}

/*
 * Early console probe, called from arm64 consinit().  Mirrors
 * qcuart_init_cons(): fdt_find_cons() resolves /chosen/stdout-path
 * (or the serial0 alias) and sets stdout_node/stdout_speed, and
 * only succeeds if that node's compatible matches ours, so a
 * different stdout UART is never claimed.  The register window
 * comes from DT (taimen: /soc/serial@0c1b0000), never hardcoded.
 */
void
qcuartdm_init_cons(void)
{
	struct fdt_reg reg;
	void *node;

	if ((node = fdt_find_cons("qcom,msm-uartdm-v1.4")) == NULL &&
	    (node = fdt_find_cons("qcom,msm-uartdm")) == NULL)
		return;
	if (fdt_get_reg(node, 0, &reg))
		return;

	/*
	 * Best-effort: provider (qc8998gcc) attaches later during
	 * autoconf, so this is usually a no-op for early console and
	 * only helps if consinit somehow runs after GCC attach.
	 * stdout_node (int handle) was set by fdt_find_cons().
	 */
	if (stdout_node != 0)
		(void)clock_enable_all(stdout_node);

	(void)qcuartdmcnattach(fdt_cons_bs_tag, reg.addr, reg.size);
}

/*
 * Baud divisor table from Linux msm_serial.c (msm_baud_map):
 * divisor, CSR code, RX stale count.  Linux pairs this with
 * clk_round_rate() to pick a core-clock rate per baud; here the
 * rate is fixed at QCUARTDM_SRC_FREQ, so most standard speeds
 * fall outside tolerance and only 115200 is offered (via the
 * firmware CSR, see qcuartdm_param()).
 */
static const struct {
	int		divisor;
	uint8_t		code;
	int		rxstale;
} qcuartdm_baud_table[] = {
	{    1, 0xff, 31 },
	{    2, 0xee, 16 },
	{    3, 0xdd,  8 },
	{    4, 0xcc,  6 },
	{    6, 0xbb,  6 },
	{    8, 0xaa,  6 },
	{   12, 0x99,  6 },
	{   16, 0x88,  1 },
	{   24, 0x77,  1 },
	{   32, 0x66,  1 },
	{   48, 0x55,  1 },
	{   96, 0x44,  1 },
	{  192, 0x33,  1 },
	{  384, 0x22,  1 },
	{  768, 0x11,  1 },
	{ 1536, 0x00,  1 },
};

/*
 * Best table entry for baud at freq Hz (Linux msm_find_best_baud
 * without the clock-rounding search).  Returns 0 and fills code
 * and the encoded IPR stale value on a hit within 2%, else -1.
 */
static int
qcuartdm_baud_lookup(long freq, long baud, uint8_t *code, uint32_t *ipr)
{
	long divisor, result, diff, bestdiff = -1;
	int i, best = -1;

	if (baud <= 0 || freq <= 0)
		return -1;
	/* DIV_ROUND_CLOSEST(freq, 16 * baud), as in Linux. */
	divisor = (freq + 8 * baud) / (16 * baud);
	for (i = 0; i < (int)(sizeof(qcuartdm_baud_table) /
	    sizeof(qcuartdm_baud_table[0])); i++) {
		if (qcuartdm_baud_table[i].divisor > divisor)
			continue;
		result = freq / qcuartdm_baud_table[i].divisor / 16;
		diff = result - baud;
		if (diff < 0)
			diff = -diff;
		if (best < 0 || diff < bestdiff) {
			best = i;
			bestdiff = diff;
		}
		if (result == baud)
			break;
	}
	if (best < 0 || bestdiff * 100 > baud * 2)
		return -1;

	*code = qcuartdm_baud_table[best].code;
	/* Stale-timeout encoding from Linux msm_set_baud_rate (DM). */
	*ipr = (qcuartdm_baud_table[best].rxstale & QCUARTDM_IPR_STALE_LSB) |
	    (QCUARTDM_DM_IPR_STALE_TIMEOUT_MSB &
	    (qcuartdm_baud_table[best].rxstale << 2));
	return 0;
}

static void
qcuartdm_set_imr(struct qcuartdm_softc *sc)
{
	/* With no handler registered, never let the device assert. */
	SWRITE4(sc, QCUARTDM_IMR, sc->sc_polltx ? 0 : sc->sc_imr);
}

/* Re-arm stale RX events (Linux msm_handle_rx_dm epilogue). */
static void
qcuartdm_stale_rearm(struct qcuartdm_softc *sc)
{
	SWRITE4(sc, QCUARTDM_CR, QCUARTDM_CR_CMD_RESET_STALE_INT);
	SWRITE4(sc, QCUARTDM_DMRX, 0xffffff);
	SWRITE4(sc, QCUARTDM_CR, QCUARTDM_CR_CMD_STALE_EVENT_ENABLE);
}

static void
qcuartdm_rx_intr(struct qcuartdm_softc *sc, int stale)
{
	int *p = sc->sc_ibufp;
	uint32_t sr;
	u_char c;
	int flags;

	sr = SREAD4(sc, QCUARTDM_SR);
	if (ISSET(sr, QCUARTDM_SR_OVERRUN)) {
		sc->sc_overflows++;
		SWRITE4(sc, QCUARTDM_CR, QCUARTDM_CR_CMD_RESET_ERR);
	}

	while (ISSET(sr, QCUARTDM_SR_RX_READY)) {
		c = (u_char)(SREAD4(sc, QCUARTDM_RF) & 0xff);
		flags = 0;
		if (ISSET(sr, QCUARTDM_SR_RX_BREAK)) {
			c = 0;
			flags |= TTY_FE;
		} else if (ISSET(sr, QCUARTDM_SR_PAR_FRAME_ERR)) {
			/* Combined parity/framing bit; TODO: split. */
			flags |= TTY_FE;
		}
		if (p != NULL && p < sc->sc_ibufend)
			*p++ = c | flags;
		else
			sc->sc_floods++;
		sr = SREAD4(sc, QCUARTDM_SR);
	}

	if (p != NULL && sc->sc_ibufp != p) {
		sc->sc_ibufp = p;
		softintr_schedule(sc->sc_si);
	}

	if (stale)
		qcuartdm_stale_rearm(sc);
	/*
	 * TODO: DM packing-buffer residue (RXFS count nonzero with
	 * SR_RX_READY clear).  Linux forces it out with
	 * CR_CMD_FORCE_STALE in the poll path; confirm on hardware
	 * before using it here.  The stale timeout programmed via
	 * IPR is expected to flush it into the FIFO instead.
	 */
}

int
qcuartdm_intr(void *arg)
{
	struct qcuartdm_softc *sc = arg;
	struct tty *tp = sc->sc_tty;
	uint32_t pending;
	int handled = 0;

	pending = SREAD4(sc, QCUARTDM_MISR) & sc->sc_imr;
	if (pending == 0)
		return 0;

	/* Mask while handling, restore at the end (as in Linux). */
	SWRITE4(sc, QCUARTDM_IMR, 0);

	if (tp != NULL) {
		if (ISSET(pending, QCUARTDM_IMR_RXLEV | QCUARTDM_IMR_RXSTALE)) {
			qcuartdm_rx_intr(sc,
			    ISSET(pending, QCUARTDM_IMR_RXSTALE));
			handled = 1;
		}
		if (ISSET(pending, QCUARTDM_IMR_TXLEV) &&
		    ISSET(tp->t_state, TS_BUSY)) {
			CLR(tp->t_state, TS_BUSY | TS_FLUSH);
			if (sc->sc_halt > 0)
				wakeup(&tp->t_outq);
			(*linesw[tp->t_line].l_start)(tp);
			handled = 1;
		}
	}

	qcuartdm_set_imr(sc);
	return handled;
}

void
qcuartdm_softintr(void *arg)
{
	struct qcuartdm_softc *sc = arg;
	struct tty *tp = sc->sc_tty;
	int *ibufp, *ibufend;
	int s;

	if (sc->sc_ibufp == sc->sc_ibuf)
		return;

	s = spltty();

	ibufp = sc->sc_ibuf;
	ibufend = sc->sc_ibufp;

	if (ibufp == ibufend) {
		splx(s);
		return;
	}

	sc->sc_ibufp = sc->sc_ibuf = (ibufp == sc->sc_ibufs[0]) ?
	    sc->sc_ibufs[1] : sc->sc_ibufs[0];
	sc->sc_ibufhigh = sc->sc_ibuf + QCUARTDM_IHIGHWATER;
	sc->sc_ibufend = sc->sc_ibuf + QCUARTDM_IBUFSIZE;

	if (tp == NULL || !ISSET(tp->t_state, TS_ISOPEN)) {
		splx(s);
		return;
	}

	splx(s);

	while (ibufp < ibufend) {
		int i = *ibufp++;
#ifdef DDB
		if (cn_tab != NULL && tp->t_dev == cn_tab->cn_dev) {
			int j = db_rint(i);

			if (j == 1)	/* Escape received, skip */
				continue;
			if (j == 2)	/* Second char wasn't 'D' */
				(*linesw[tp->t_line].l_rint)(27, tp);
		}
#endif
		(*linesw[tp->t_line].l_rint)(i, tp);
	}
}

/* Already called at spltty (from ttioctl/open), like comparam. */
int
qcuartdm_param(struct tty *tp, struct termios *t)
{
	struct qcuartdm_softc *sc = qcuartdm_sc(tp->t_dev);
	uint8_t code;
	uint32_t ipr, mr1, mr2;
	int baudprog;

	if (sc == NULL)
		return ENXIO;

	/* Check requested parameters. */
	if (t->c_ospeed < 0 || (t->c_ispeed && t->c_ispeed != t->c_ospeed))
		return EINVAL;

	/*
	 * Baud: program CSR/IPR only on a table hit.  115200 misses
	 * the table at the assumed 19.2MHz source (see header), so
	 * it keeps the firmware CSR/IPR -- TODO: GCC clock driver.
	 * Any other miss is rejected rather than silently wrong.
	 */
	baudprog = -1;
	if (t->c_ospeed != 0) {
		if (qcuartdm_baud_lookup(QCUARTDM_SRC_FREQ, t->c_ospeed,
		    &code, &ipr) == 0)
			baudprog = 0;
		else if (t->c_ospeed == B115200)
			baudprog = 1;	/* firmware rate, untouched */
		if (baudprog < 0)
			return EINVAL;
	}

	if (t->c_ospeed != 0) {
		while (ISSET(tp->t_state, TS_BUSY)) {
			int error;

			sc->sc_halt++;
			error = ttysleep(tp, &tp->t_outq,
			    TTOPRI | PCATCH, "qcuaprm");
			sc->sc_halt--;
			if (error) {
				qcuartdm_start(tp);
				return error;
			}
		}
	}

	if (baudprog == 0) {
		SWRITE4(sc, QCUARTDM_CSR, code);
		SWRITE4(sc, QCUARTDM_IPR, ipr);
	}

	/* MR2: data bits, parity, stop bits (Linux msm_set_termios). */
	mr2 = SREAD4(sc, QCUARTDM_MR2);
	mr2 &= ~(QCUARTDM_MR2_BITS_PER_CHAR_MASK |
	    QCUARTDM_MR2_PARITY_MODE_MASK | QCUARTDM_MR2_STOP_BIT_LEN_MASK);
	switch (ISSET(t->c_cflag, CSIZE)) {
	case CS5:
		mr2 |= QCUARTDM_MR2_BITS_PER_CHAR_5;
		break;
	case CS6:
		mr2 |= QCUARTDM_MR2_BITS_PER_CHAR_6;
		break;
	case CS7:
		mr2 |= QCUARTDM_MR2_BITS_PER_CHAR_7;
		break;
	case CS8:
	default:
		mr2 |= QCUARTDM_MR2_BITS_PER_CHAR_8;
		break;
	}
	if (ISSET(t->c_cflag, PARENB)) {
		if (ISSET(t->c_cflag, PARODD))
			mr2 |= QCUARTDM_MR2_PARITY_MODE_ODD;
		else
			/* No CMSPAR in OpenBSD termios: no space parity. */
			mr2 |= QCUARTDM_MR2_PARITY_MODE_EVEN;
	}
	if (ISSET(t->c_cflag, CSTOPB))
		mr2 |= QCUARTDM_MR2_STOP_BIT_LEN_TWO;
	else
		mr2 |= QCUARTDM_MR2_STOP_BIT_LEN_ONE;
	SWRITE4(sc, QCUARTDM_MR2, mr2);

	/*
	 * MR1: hardware flow-control enables only.  The automatic
	 * RFR level bits are left at their firmware values.
	 * TODO: RFR level from FIFO size (Linux startup sets
	 * fifosize-12) once confirmed on hardware.  Note CTS
	 * itself is not monitored (no DELTA_CTS interrupt), so
	 * CRTSCTS write-side throttling is not implemented.
	 */
	mr1 = SREAD4(sc, QCUARTDM_MR1);
	mr1 &= ~(QCUARTDM_MR1_CTS_CTL | QCUARTDM_MR1_RX_RDY_CTL);
	if (ISSET(t->c_cflag, CRTSCTS))
		mr1 |= QCUARTDM_MR1_CTS_CTL | QCUARTDM_MR1_RX_RDY_CTL;
	SWRITE4(sc, QCUARTDM_MR1, mr1);

	/*
	 * Watermarks.  TODO: units/semantics to confirm on hardware
	 * (Linux uses TFWR=10 and RFWR=3/4 of the 64-byte FIFO;
	 * RFWR is in words there).  TFWR=0 gives a TXLEV interrupt
	 * at empty, which the one-char-per-transfer TX path wants;
	 * RFWR=1 word raises RXLEV early to bound FIFO overrun.
	 */
	SWRITE4(sc, QCUARTDM_TFWR, 0);
	SWRITE4(sc, QCUARTDM_RFWR, 1);

	/* Stale RX events + PIO (no DMA) + RX/TX on, as in Linux. */
	qcuartdm_stale_rearm(sc);
	SWRITE4(sc, QCUARTDM_DMEN, 0);
	SWRITE4(sc, QCUARTDM_CR,
	    QCUARTDM_CR_TX_ENABLE | QCUARTDM_CR_RX_ENABLE);

	/* Preserve RX/TX interrupt enables owned by open/start. */
	qcuartdm_set_imr(sc);

	/* And copy to tty. */
	tp->t_ispeed = t->c_ispeed;
	tp->t_ospeed = t->c_ospeed;
	tp->t_cflag = t->c_cflag;

	/* Just to be sure... */
	qcuartdm_start(tp);
	return 0;
}

void
qcuartdm_start(struct tty *tp)
{
	struct qcuartdm_softc *sc = qcuartdm_sc(tp->t_dev);
	int s, c;

	if (sc == NULL)
		return;

	s = spltty();
	if (ISSET(tp->t_state, TS_BUSY))
		goto out;
	if (ISSET(tp->t_state, TS_TIMEOUT | TS_TTSTOP) || sc->sc_halt > 0)
		goto out;
	ttwakeupwr(tp);
	if (tp->t_outq.c_cc == 0) {
		CLR(sc->sc_imr, QCUARTDM_IMR_TXLEV);
		qcuartdm_set_imr(sc);
		goto out;
	}
	SET(tp->t_state, TS_BUSY);

	if (sc->sc_polltx) {
		/*
		 * POLLED FALLBACK: no interrupt was established (or
		 * none exists in DT), so drain the output queue
		 * synchronously here, one DM-counted character at a
		 * time with the polled console sequence.  Output
		 * latency is paid by the caller (usually ttwrite)
		 * instead of by interrupt.  Remove once the TXLEV
		 * interrupt is verified on hardware.
		 */
		int timedout = 0;

		SET(sc->sc_imr, QCUARTDM_IMR_TXLEV);
		qcuartdm_set_imr(sc);
		while (tp->t_outq.c_cc > 0 &&
		    !ISSET(tp->t_state, TS_TIMEOUT | TS_TTSTOP) &&
		    sc->sc_halt == 0) {
			/*
			 * Bounded waits (QCUARTDM_POLL_TIMEOUT), and
			 * getc() only after TX is ready, so a pre-write
			 * timeout leaves the char queued for a retry
			 * by the upper layer.  A post-write timeout
			 * means the char is already in TF; stop and
			 * let the next start() send the next char.
			 */
			if (qcuartdm_reset_dm_count(sc->sc_iot,
			    sc->sc_ioh) != 0 ||
			    qcuartdm_wait_sr(sc->sc_iot, sc->sc_ioh,
			    QCUARTDM_SR_TX_READY) != 0) {
				timedout = 1;
				break;
			}
			c = getc(&tp->t_outq);
			SWRITE4(sc, QCUARTDM_TF, (uint32_t)c);
			if (qcuartdm_wait_sr(sc->sc_iot, sc->sc_ioh,
			    QCUARTDM_SR_TX_READY) != 0) {
				timedout = 1;
				break;
			}
		}
		CLR(tp->t_state, TS_BUSY | TS_FLUSH);
		CLR(sc->sc_imr, QCUARTDM_IMR_TXLEV);
		qcuartdm_set_imr(sc);
		if (timedout) {
			wakeup(&tp->t_outq);
			ttwakeupwr(tp);
		}
	} else {
		/*
		 * Interrupt-driven: latch a 1-char DM count and write
		 * the char; stay BUSY until TXLEV (TFWR=0: FIFO
		 * empty) fires, whose handler clears BUSY and calls
		 * l_start() again.  See header for why chunked DM
		 * transfers are deferred.
		 */
		SET(sc->sc_imr, QCUARTDM_IMR_TXLEV);
		qcuartdm_set_imr(sc);
		/*
		 * Bounded waits (QCUARTDM_POLL_TIMEOUT) before
		 * getc(), so a timeout leaves the char queued:
		 * clear BUSY, disable TXLEV and wake the upper
		 * layer to retry instead of spinning at spltty.
		 */
		if (qcuartdm_reset_dm_count(sc->sc_iot, sc->sc_ioh) != 0 ||
		    qcuartdm_wait_sr(sc->sc_iot, sc->sc_ioh,
		    QCUARTDM_SR_TX_READY) != 0) {
			CLR(tp->t_state, TS_BUSY);
			CLR(sc->sc_imr, QCUARTDM_IMR_TXLEV);
			qcuartdm_set_imr(sc);
			wakeup(&tp->t_outq);
			ttwakeupwr(tp);
			goto out;
		}
		c = getc(&tp->t_outq);
		SWRITE4(sc, QCUARTDM_TF, (uint32_t)c);
		/* BUSY stays set until the TXLEV interrupt. */
	}
out:
	splx(s);
}

int
qcuartdmopen(dev_t dev, int flag, int mode, struct proc *p)
{
	struct qcuartdm_softc *sc = qcuartdm_sc(dev);
	struct tty *tp;
	int error;
	int s;

	if (sc == NULL)
		return ENXIO;

	s = spltty();
	if (sc->sc_tty == NULL)
		tp = sc->sc_tty = ttymalloc(0);
	else
		tp = sc->sc_tty;
	splx(s);

	tp->t_oproc = qcuartdm_start;
	tp->t_param = qcuartdm_param;
	tp->t_dev = dev;

	if (!ISSET(tp->t_state, TS_ISOPEN)) {
		SET(tp->t_state, TS_WOPEN);
		ttychars(tp);
		tp->t_iflag = TTYDEF_IFLAG;
		tp->t_oflag = TTYDEF_OFLAG;
		tp->t_cflag = TTYDEF_CFLAG;
		tp->t_lflag = TTYDEF_LFLAG;
		tp->t_ispeed = tp->t_ospeed =
		    sc->sc_conspeed ? sc->sc_conspeed : B115200;

		s = spltty();

		qcuartdm_param(tp, &tp->t_termios);
		ttsetwater(tp);

		sc->sc_ibufp = sc->sc_ibuf = sc->sc_ibufs[0];
		sc->sc_ibufhigh = sc->sc_ibuf + QCUARTDM_IHIGHWATER;
		sc->sc_ibufend = sc->sc_ibuf + QCUARTDM_IBUFSIZE;

		/* Enable RX interrupts (now that ibuf is valid). */
		SET(sc->sc_imr,
		    QCUARTDM_IMR_RXLEV | QCUARTDM_IMR_RXSTALE);
		qcuartdm_set_imr(sc);

		/* No carrier detect support. */
		SET(tp->t_state, TS_CARR_ON);
	} else if (ISSET(tp->t_state, TS_XCLUDE) && suser(p) != 0)
		return EBUSY;
	else
		s = spltty();

	if (DEVCUA(dev)) {
		if (ISSET(tp->t_state, TS_ISOPEN)) {
			/* Ah, but someone already is dialed in... */
			splx(s);
			return EBUSY;
		}
		sc->sc_cua = 1;		/* We go into CUA mode. */
	} else {
		if (ISSET(flag, O_NONBLOCK) && sc->sc_cua) {
			/* Opening TTY non-blocking... but the CUA is busy. */
			splx(s);
			return EBUSY;
		} else {
			while (sc->sc_cua) {
				SET(tp->t_state, TS_WOPEN);
				error = ttysleep(tp, &tp->t_rawq,
				    TTIPRI | PCATCH, ttopen);
				/*
				 * If TS_WOPEN has been reset, that means the
				 * cua device has been closed.
				 * We don't want to fail in that case,
				 * so just go around again.
				 */
				if (error && ISSET(tp->t_state, TS_WOPEN)) {
					CLR(tp->t_state, TS_WOPEN);
					splx(s);
					return error;
				}
			}
		}
	}
	splx(s);

	return (*linesw[tp->t_line].l_open)(dev, tp, p);
}

int
qcuartdmclose(dev_t dev, int flag, int mode, struct proc *p)
{
	struct qcuartdm_softc *sc = qcuartdm_sc(dev);
	struct tty *tp;
	int s;

	if (sc == NULL)
		return ENXIO;
	tp = sc->sc_tty;
	if (tp == NULL)
		return 0;

	if (!ISSET(tp->t_state, TS_ISOPEN))
		return 0;

	(*linesw[tp->t_line].l_close)(tp, flag, p);
	s = spltty();
	if (!ISSET(tp->t_state, TS_WOPEN)) {
		/* Disable interrupts. */
		sc->sc_imr = 0;
		qcuartdm_set_imr(sc);
	}
	CLR(tp->t_state, TS_BUSY | TS_FLUSH);
	sc->sc_cua = 0;
	splx(s);
	ttyclose(tp);

	return 0;
}

int
qcuartdmread(dev_t dev, struct uio *uio, int flag)
{
	struct tty *tp = qcuartdmtty(dev);

	if (tp == NULL)
		return ENODEV;

	return (*linesw[tp->t_line].l_read)(tp, uio, flag);
}

int
qcuartdmwrite(dev_t dev, struct uio *uio, int flag)
{
	struct tty *tp = qcuartdmtty(dev);

	if (tp == NULL)
		return ENODEV;

	return (*linesw[tp->t_line].l_write)(tp, uio, flag);
}

int
qcuartdmioctl(dev_t dev, u_long cmd, caddr_t data, int flag, struct proc *p)
{
	struct qcuartdm_softc *sc = qcuartdm_sc(dev);
	struct tty *tp;
	int error;

	if (sc == NULL)
		return ENODEV;

	tp = sc->sc_tty;
	if (tp == NULL)
		return ENXIO;

	error = (*linesw[tp->t_line].l_ioctl)(tp, cmd, data, flag, p);
	if (error >= 0)
		return error;

	error = ttioctl(tp, cmd, data, flag, p);
	if (error >= 0)
		return error;

	switch (cmd) {
	case TIOCSBRK:
		SWRITE4(sc, QCUARTDM_CR, QCUARTDM_CR_CMD_START_BREAK);
		break;
	case TIOCCBRK:
		SWRITE4(sc, QCUARTDM_CR, QCUARTDM_CR_CMD_STOP_BREAK);
		break;
	case TIOCSDTR:
	case TIOCCDTR:
	case TIOCMSET:
	case TIOCMBIS:
	case TIOCMBIC:
		/* No modem pins on this UART; nothing to drive. */
		break;
	case TIOCMGET:
		/* Soft-carrier assumption, as at open. */
		*(int *)data = TIOCM_CAR | TIOCM_CTS | TIOCM_DSR | TIOCM_RTS;
		break;
	case TIOCGFLAGS:
		break;
	case TIOCSFLAGS:
		error = suser(p);
		if (error != 0)
			return EPERM;
		break;
	default:
		return ENOTTY;
	}

	return 0;
}

int
qcuartdmstop(struct tty *tp, int flag)
{
	int s;

	s = spltty();
	if (ISSET(tp->t_state, TS_BUSY))
		if (!ISSET(tp->t_state, TS_TTSTOP))
			SET(tp->t_state, TS_FLUSH);
	splx(s);
	return 0;
}

struct tty *
qcuartdmtty(dev_t dev)
{
	struct qcuartdm_softc *sc = qcuartdm_sc(dev);

	if (sc == NULL)
		return NULL;
	return sc->sc_tty;
}

struct qcuartdm_softc *
qcuartdm_sc(dev_t dev)
{
	int unit = DEVUNIT(dev);

	if (unit >= qcuartdm_cd.cd_ndevs)
		return NULL;
	return (struct qcuartdm_softc *)qcuartdm_cd.cd_devs[unit];
}

int
qcuartdm_fdt_match(struct device *parent, void *match, void *aux)
{
	struct fdt_attach_args *faa = aux;

	return (OF_is_compatible(faa->fa_node, "qcom,msm-uartdm-v1.4") ||
	    OF_is_compatible(faa->fa_node, "qcom,msm-uartdm"));
}

void
qcuartdm_fdt_attach(struct device *parent, struct device *self, void *aux)
{
	struct qcuartdm_softc *sc = (struct qcuartdm_softc *)self;
	struct fdt_attach_args *faa = aux;
	int console;

	if (faa->fa_nreg < 1) {
		printf(": no registers\n");
		return;
	}
	if (faa->fa_reg[0].size < QCUARTDM_SPACE) {
		printf(": register window too small\n");
		return;
	}

	sc->sc_iot = faa->fa_iot;
	if (bus_space_map(sc->sc_iot, faa->fa_reg[0].addr,
	    faa->fa_reg[0].size, 0, &sc->sc_ioh)) {
		printf(": can't map registers\n");
		return;
	}

	/*
	 * Enable this UART's DT clocks (core + interface) via the GCC
	 * provider (qc8998gcc, early 1): no longer relies solely on
	 * firmware-left clocks.  Early console (consinit, before
	 * autoconf) still assumes firmware clocks until attach.
	 * Resets/domain power remain firmware-owned in v0.
	 */
	(void)clock_enable_all(faa->fa_node);

	/* Best-effort pinmux (qc8998tlmm applies uart_console_active
	 * when attached first via early 1; ABL-muxed state otherwise). */
	pinctrl_byname(faa->fa_node, "default");

	/* Every unit now gets hardware (tty wedge); IMR stays 0
	 * until open, so the polled console is undisturbed. */
	qcuartdm_init_hw(sc->sc_iot, sc->sc_ioh);

	/*
	 * H1 fix (C.6 review): stdout_node is only set as a side effect
	 * of fdt_find_cons(). If the machdep consinit() hook is absent,
	 * resolve stdout-path here so the fallback below can ever fire.
	 */
	if (stdout_node == 0 &&
	    fdt_find_cons("qcom,msm-uartdm-v1.4") == NULL)
		(void)fdt_find_cons("qcom,msm-uartdm");
	/* stdout_node (int OF handle) is set by fdt_find_cons() on a
	 * compatible match; its return value is an internal node pointer
	 * and must never be truncated into the handle. */
	console = (faa->fa_node == stdout_node);
	if (console) {
		int maj;

		sc->sc_conspeed = stdout_speed ? stdout_speed : B115200;
		printf(": console");

		/*
		 * Normal path: qcuartdm_init_cons() already mapped
		 * the console handle and installed cn_tab before
		 * pmap_avail_fixup().  Fall back to registering
		 * here if consinit() did not (e.g. machdep hook
		 * missing) and no other console claimed the slot,
		 * so post-autoconf printf still works.
		 */
		if (cn_tab == NULL)
			(void)qcuartdmcnattach(sc->sc_iot,
			    faa->fa_reg[0].addr, faa->fa_reg[0].size);

		/*
		 * cn_dev from our own major at this unit, as in
		 * qcuart_attach_common()/com_attach_subr().  This is
		 * what makes /dev/console run the tty wedge (and
		 * DDB input arrive via the soft interrupt).
		 */
		if (cn_tab == &qcuartdm_cons) {
			for (maj = 0; maj < nchrdev; maj++)
				if (cdevsw[maj].d_open == qcuartdmopen)
					break;
			if (maj < nchrdev)
				cn_tab->cn_dev = makedev(maj,
				    sc->sc_dev.dv_unit);
		}
	}

	sc->sc_si = softintr_establish(IPL_TTY, qcuartdm_softintr, sc);
	if (sc->sc_si == NULL) {
		printf(": can't establish soft interrupt\n");
		return;
	}

	/*
	 * Hard interrupt: DT interrupt index 0 (the single UARTDM
	 * IRQ), via the fa_intr specifier for this node.  Without
	 * one, RX cannot arrive and TX uses the marked polled
	 * fallback in qcuartdm_start(); the unit still attaches so
	 * the polled console keeps working.
	 */
	if (faa->fa_nintr < 1) {
		sc->sc_polltx = 1;
		printf(": no interrupt, polled TX");
	} else {
		sc->sc_ih = fdt_intr_establish_idx(faa->fa_node, 0, IPL_TTY,
		    qcuartdm_intr, sc, sc->sc_dev.dv_xname);
		if (sc->sc_ih == NULL) {
			sc->sc_polltx = 1;
			printf(": can't establish interrupt, polled TX");
		}
	}

	printf("\n");

	/*
	 * TODO: DMA/BAM RX/TX (DMEN TX/RX bits for UARTDM 1.4,
	 * DMRX counts, ADM/BAM channels) once a DMA provider
	 * exists for MSM8998; PIO above is sufficient first light.
	 * Non-console UARTDM ports (e.g. BLSP1 BT UART3) attach the
	 * same way and stay idle until opened.
	 */
}

int
qcuartdm_fdt_activate(struct device *self, int act)
{
	struct qcuartdm_softc *sc = (struct qcuartdm_softc *)self;
	struct tty *tp = sc->sc_tty;

	switch (act) {
	case DVACT_SUSPEND:
		/* Disable interrupts (all units now have hardware). */
		SWRITE4(sc, QCUARTDM_IMR, 0);
		break;
	case DVACT_RESUME:
		qcuartdm_init_hw(sc->sc_iot, sc->sc_ioh);
		sc->sc_imr = 0;
		if (tp != NULL && ISSET(tp->t_state, TS_ISOPEN)) {
			qcuartdm_stale_rearm(sc);
			SWRITE4(sc, QCUARTDM_CR,
			    QCUARTDM_CR_TX_ENABLE | QCUARTDM_CR_RX_ENABLE);
			sc->sc_imr = QCUARTDM_IMR_RXLEV |
			    QCUARTDM_IMR_RXSTALE;
			if (ISSET(tp->t_state, TS_BUSY))
				sc->sc_imr |= QCUARTDM_IMR_TXLEV;
			qcuartdm_set_imr(sc);
		}
		break;
	}

	return 0;
}
