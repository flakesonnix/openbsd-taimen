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
 * v0 scope: polled early console only, following the OpenBSD FDT
 * UART pattern of qcuart_fdt.c/com_fdt.c/pluart_fdt.c in OpenBSD
 * 8.0 -- consinit() probes the stdout-path node via
 * fdt_find_cons() and installs cn_tab before autoconf; attach()
 * later maps the same registers for the device unit.  There is
 * deliberately no tty(4) wedge, no interrupt handler and no
 * DMA/BAM yet (see TODO at the end of attach()).
 *
 * Clock, pinmux and baud/format are assumed to have been set up by
 * firmware (ABL leaves BLSP2 UART1 running at 115200n8 from its
 * 19.2MHz source, which is also how the boot code's polled TX
 * works).  This driver therefore never touches the baud dividers
 * (CSR/MR1/MR2) or any clock/reset provider: without an MSM8998
 * GCC driver upstream there is nothing to enable here, and
 * reprogramming a live console divider from firmware values we
 * did not choose would only break output.  Revisit once a GCC
 * driver lands.
 *
 * Register offsets/bits are defined below (folded into this
 * single file; there is no separate qcuartdm.h in the OpenBSD
 * tree -- cf. amluart.c).  Behaviour of the polled TX path (wait
 * TX_EMPTY, CR_CMD_RESET_TX_READY, NCF_TX=1 with readback, wait
 * TX_READY, write TF) follows the PIO poll path in Linux
 * msm_serial.c (msm_poll_put_char/msm_reset_dm_count); no Linux
 * code is copied.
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
 */

#include <sys/param.h>
#include <sys/systm.h>
#include <sys/device.h>
#include <sys/tty.h>

#include <machine/bus.h>
#include <machine/cpu.h>
#include <machine/fdt.h>

#include <dev/cons.h>

#include <dev/ofw/fdt.h>
#include <dev/ofw/openfirm.h>
#include <dev/ofw/ofw_pinctrl.h>

/*
 * Qualcomm MSM UARTDM (BLSP QUPv2 UART) registers.  Offsets and bit
 * meanings follow Linux drivers/tty/serial/msm_serial.c (MSM_UART_*
 * and UARTDM_* defines at the top of that file), cross-checked
 * against the polled TX sequence used on taimen BLSP2 UART1
 * (/soc/serial@0c1b0000).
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

int	qcuartdm_fdt_match(struct device *, void *, void *);
void	qcuartdm_fdt_attach(struct device *, struct device *, void *);
int	qcuartdm_fdt_activate(struct device *, int);

/*
 * The `with qcuartdm_fdt' suffix in files.fdt makes config(8)
 * expect the attachment under this name (cf. qcuart_fdt_ca).
 */
const struct cfattach qcuartdm_fdt_ca = {
	sizeof(struct qcuartdm_softc), qcuartdm_fdt_match,
	qcuartdm_fdt_attach, NULL, qcuartdm_fdt_activate
};

/* DV_DULL until the tty wedge exists; then DV_TTY (cf. qcuart_cd). */
struct cfdriver qcuartdm_cd = {
	NULL, "qcuartdm", DV_DULL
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
 * Latch a one-byte DM count before a TF write.  CR command writes
 * are self-clearing and do not disturb the enable bits.  The
 * NCF_TX readback orders the count write before the TF write on
 * the bus; no explicit barrier is needed on the device mapping.
 * (Unlike Linux this spin is unbounded, like qcuartcnputc(): if
 * the firmware clock assumption above does not hold, output hangs
 * here rather than silently dropping characters.)
 */
static void
qcuartdm_reset_dm_count(bus_space_tag_t iot, bus_space_handle_t ioh)
{
	while (!(HREAD4(iot, ioh, QCUARTDM_SR) & QCUARTDM_SR_TX_EMPTY)) {
		if (HREAD4(iot, ioh, QCUARTDM_ISR) & QCUARTDM_ISR_TX_READY)
			break;
		CPU_BUSY_CYCLE();
	}
	HWRITE4(iot, ioh, QCUARTDM_CR, QCUARTDM_CR_CMD_RESET_TX_READY);
	HWRITE4(iot, ioh, QCUARTDM_NCF_TX, 1);
	(void)HREAD4(iot, ioh, QCUARTDM_NCF_TX);
}

void
qcuartdmcnputc(dev_t dev, int c)
{
	bus_space_tag_t iot = qcuartdmconsiot;
	bus_space_handle_t ioh = qcuartdmconsioh;

	if (ioh == 0)
		return;

	qcuartdm_reset_dm_count(iot, ioh);
	while (!(HREAD4(iot, ioh, QCUARTDM_SR) & QCUARTDM_SR_TX_READY))
		CPU_BUSY_CYCLE();
	HWRITE4(iot, ioh, QCUARTDM_TF, (uint32_t)c);
	while (!(HREAD4(iot, ioh, QCUARTDM_SR) & QCUARTDM_SR_TX_READY))
		CPU_BUSY_CYCLE();
}

int
qcuartdmcngetc(dev_t dev)
{
	bus_space_tag_t iot = qcuartdmconsiot;
	bus_space_handle_t ioh = qcuartdmconsioh;

	if (ioh == 0)
		return (0);
	while (!(HREAD4(iot, ioh, QCUARTDM_SR) & QCUARTDM_SR_RX_READY))
		CPU_BUSY_CYCLE();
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
	 * cn_dev stays NODEV for now, as in com_fdt_cons before
	 * com_attach_subr() runs: early printk and DDB drive the
	 * console through cn_putc/cn_getc directly.  The tty wedge
	 * TODO below will fill in a real cn_dev at attach time.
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

	(void)qcuartdmcnattach(fdt_cons_bs_tag, reg.addr, reg.size);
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
	 * No clock_enable()/reset_deassert_all() here yet: MSM8998
	 * has no GCC provider upstream, and the console UART's
	 * clock is assumed firmware-running (see header comment).
	 * Add both calls here once that driver exists.
	 *
	 * Best-effort pinmux only; ABL has already muxed the
	 * console pins, and there is no MSM8998 TLMM driver yet.
	 */
	pinctrl_byname(faa->fa_node, "default");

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
	}
	printf("\n");

	/*
	 * TODO: normal tty(4) device.  Needs a cdevsw wedge
	 * (open/read/write/ioctl/start/param like qcuart.c)
	 * wired to an interrupt handler (IMR RX/TX level,
	 * ISR ack), termios handling (MR1/MR2 format, CSR
	 * baud dividers from a real clock rate, TFWR/RFWR
	 * watermarks), and only then DV_TTY + cn_dev setup.
	 * DMA/BAM (DMEN TX/RX bits, DMRX) comes after PIO.
	 * Until then non-console UARTDM ports (e.g. BLSP1 BT
	 * UART3) map registers and otherwise stay untouched.
	 */
}

int
qcuartdm_fdt_activate(struct device *self, int act)
{
	struct qcuartdm_softc *sc = (struct qcuartdm_softc *)self;

	/* Only the console instance ever had its hardware touched. */
	if (sc->sc_conspeed == 0)
		return 0;

	switch (act) {
	case DVACT_SUSPEND:
		HWRITE4(sc->sc_iot, sc->sc_ioh, QCUARTDM_IMR, 0);
		break;
	case DVACT_RESUME:
		qcuartdm_init_hw(sc->sc_iot, sc->sc_ioh);
		break;
	}

	return 0;
}
