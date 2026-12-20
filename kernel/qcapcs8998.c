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
 * NOTE: contributor name/address above is a placeholder (same ISC
 * text as kernel/qcuartdm.c).  Replace before upstream submission.
 */

/*
 * Qualcomm MSM8998 APCS-HMSS global mailbox provider, v0 (RPM0
 * prerequisite -- TX doorbell only, no GLINK protocol here).
 *
 * This registers an OpenBSD ofw_misc mailbox provider
 * (struct mbox_device, dev/ofw/ofw_misc.h in 8.0; cf. the provider
 * pattern in sys/dev/fdt/qcipcc.c) for the APCS-HMSS global block.
 * The future GLINK-RPM transport finds channel 0 via
 * mbox_channel_idx()/mbox_send() and kicks RPM with it, exactly as
 * Linux does (drivers/rpmsg/qcom_glink_rpm.c mboxes = <&apcs_glb 0>).
 *
 * Registers/compatible (research/rpm-glink-plan.md sec.3.1; Linux
 * drivers/mailbox/qcom-apcs-ipc-mailbox.c):
 *   - node mailbox@17911000, reg <0x17911000 0x1000>,
 *     compatible "qcom,msm8998-apcs-hmss-global" (upstream DT also
 *     lists "qcom,msm8994-apcs-kpss-global"; Linux maps both to the
 *     offset-8 data, so that spelling is accepted as a fallback).
 *   - send: write BIT(idx) to base+8.  For the GLINK-RPM channel
 *     idx 0 that is BIT(0) at 0x17911008.  Stock taimen DT confirms
 *     the same doorbell from the other side: its
 *     qcom,glink-rpm-native-xprt node carries
 *     reg-names "msgram","irq-reg-base" with
 *     irq-reg-base = 0x17911008 and qcom,irq-mask = <0x01>.
 *   - The 0x1000 window also holds unrelated APCS-HMSS global
 *     registers (timers etc.); v0 touches only +8.
 *
 * DT-shape caveat (load-bearing): stock taimen DT has NO APCS
 * node at all -- only the glink xprt above, which references
 * 0x17911008 directly.  This driver therefore binds only on
 * upstream-shaped (or shim-synthesised) DT carrying the
 * apcs-hmss-global node.  On stock DT the GLINK driver must use
 * its own reg[1] mapping until/unless the shim synthesises this
 * node; do not hardcode 0x17911000 anywhere else on that path.
 *
 * No mailbox RX, by design: research sec.3.1 -- GLINK-RPM
 * reception arrives via SPI168 edge-rising on the GLINK edge /
 * xprt node (interrupts = <0 0xa8 1>), handled by the GLINK
 * driver, not via this mailbox.  md_recv below is a stub that
 * returns ENXIO (the framework would anyway: mbox_recv() returns
 * ENXIO when md_recv is NULL).
 *
 * Interrupts -- the "if safe" part.  The upstream APCS node has
 * no interrupts property and SPI168 belongs to the GLINK node,
 * so this provider must NOT claim SPI168: doing so would steal
 * the GLINK driver's IRQ and, since the handler below never
 * clears anything, could storm.  Therefore the handler is
 * established only if this node's own DT carries an interrupt
 * (fa_nintr >= 1, whatever it is).  It is strictly read-only: it
 * reads the IPC register at +8, caches/logs the bits (first 16
 * only, to bound log spam), and returns handled==bits!=0.  It
 * never writes or clears +8 -- ack/clear semantics of that
 * register are unverified on hardware, and clearing BIT(0)
 * could drop a GLINK doorbell nobody drained.  The real GLINK
 * "clear" is the GLINK driver draining its RX fifo on SPI168.
 * With no DT interrupt (the expected upstream/stock case) attach
 * still logs a one-time read-only snapshot of the +8 bits, which
 * is the availability-bit evidence RPM0 wants.
 *
 * Integration (lead, not done here -- this file only):
 *   sys/dev/fdt/files.fdt gains, qcipcc-style:
 *       device          qcapcs8998
 *       attach          qcapcs8998 at fdt
 *       file            dev/fdt/qcapcs8998.c          qcapcs8998
 *   and the config needs `qcapcs8998* at fdt?' (GENERIC, and
 *   TAIMEN must not duplicate it when derived from GENERIC).
 *   cfdriver name qcapcs8998 (not bare "qcapcs") follows the
 *   kernel/qc8998gcc.c / qc8998tlmm.c precedent of keeping the
 *   SoC in the driver name until this folds into an upstream
 *   multi-SoC driver.
 */

#include <sys/param.h>
#include <sys/systm.h>
#include <sys/device.h>
#include <sys/malloc.h>

#include <machine/bus.h>
#include <machine/fdt.h>

#include <dev/ofw/openfirm.h>
#include <dev/ofw/ofw_misc.h>
#include <dev/ofw/fdt.h>

/*
 * APCS-HMSS global IPC ("doorbell") register: base+8, i.e.
 * 0x17911008 for the 0x17911000 block.  Send = write BIT(idx);
 * GLINK-RPM uses idx 0 (stock DT qcom,irq-mask = 0x01).
 */
#define	QCAPCS8998_IPC_REG		0x08
#define	QCAPCS8998_IPC_BIT0		(1U << 0)
#define	QCAPCS8998_NCHANNELS		32	/* BIT(idx) width */
#define	QCAPCS8998_MIN_SIZE		(QCAPCS8998_IPC_REG + 4)
#define	QCAPCS8998_INTR_LOG_LIMIT	16

#define	HREAD4(sc, reg)	(bus_space_read_4((sc)->sc_iot, (sc)->sc_ioh, (reg)))
#define	HWRITE4(sc, reg, val) \
	bus_space_write_4((sc)->sc_iot, (sc)->sc_ioh, (reg), (val))

struct qcapcs8998_softc {
	struct device		 sc_dev;
	bus_space_tag_t		 sc_iot;
	bus_space_handle_t	 sc_ioh;
	bus_size_t		 sc_size;

	void			*sc_ih;	/* this node's DT irq, if any */
	struct mbox_device	 sc_md;

	uint32_t		 sc_last_ipc;	/* last +8 snapshot */
	int			 sc_intr_count;
};

struct qcapcs8998_channel {
	struct qcapcs8998_softc	*ch_sc;
	uint32_t		 ch_idx;
};

int	qcapcs8998_match(struct device *, void *, void *);
void	qcapcs8998_attach(struct device *, struct device *, void *);
int	qcapcs8998_intr(void *);

void	*qcapcs8998_channel(void *, uint32_t *, struct mbox_client *);
int	qcapcs8998_send(void *, const void *, size_t);
int	qcapcs8998_recv(void *, void *, size_t);

const struct cfattach qcapcs8998_ca = {
	sizeof(struct qcapcs8998_softc), qcapcs8998_match, qcapcs8998_attach
};

struct cfdriver qcapcs8998_cd = {
	NULL, "qcapcs8998", DV_DULL
};

int
qcapcs8998_match(struct device *parent, void *match, void *aux)
{
	struct fdt_attach_args *faa = aux;

	/* Upstream msm8998 spelling, plus its kpss-global fallback. */
	return (OF_is_compatible(faa->fa_node, "qcom,msm8998-apcs-hmss-global") ||
	    OF_is_compatible(faa->fa_node, "qcom,msm8994-apcs-kpss-global"));
}

void
qcapcs8998_attach(struct device *parent, struct device *self, void *aux)
{
	struct qcapcs8998_softc *sc = (struct qcapcs8998_softc *)self;
	struct fdt_attach_args *faa = aux;
	uint32_t cells, ipc;

	if (faa->fa_nreg < 1) {
		printf(": no registers\n");
		return;
	}
	if (faa->fa_reg[0].size < QCAPCS8998_MIN_SIZE) {
		printf(": register window too small\n");
		return;
	}

	sc->sc_iot = faa->fa_iot;
	sc->sc_size = faa->fa_reg[0].size;
	if (bus_space_map(sc->sc_iot, faa->fa_reg[0].addr,
	    faa->fa_reg[0].size, 0, &sc->sc_ioh)) {
		printf(": can't map registers\n");
		return;
	}

	/*
	 * Read-only snapshot of the doorbell register.  Reading +8
	 * is what stock DT's irq-reg-base names it for; nothing is
	 * written or cleared here (see header, Interrupts).
	 */
	ipc = HREAD4(sc, QCAPCS8998_IPC_REG);
	sc->sc_last_ipc = ipc;

	/*
	 * Interrupt: only this node's own DT interrupt, if present.
	 * SPI168 is NOT claimed here -- it is the GLINK node's IRQ
	 * (see header).  Failure to establish it must not lose the
	 * TX doorbell, so attach continues either way.
	 */
	if (faa->fa_nintr < 1) {
		sc->sc_ih = NULL;
	} else {
		sc->sc_ih = fdt_intr_establish(faa->fa_node, IPL_BIO,
		    qcapcs8998_intr, sc, sc->sc_dev.dv_xname);
		if (sc->sc_ih == NULL)
			printf(": can't establish DT interrupt");
	}

	cells = OF_getpropint(faa->fa_node, "#mbox-cells", 0);
	if (cells != 1)
		printf(": #mbox-cells=%u, expected 1", cells);

	printf(": ipc+8=0x%08x glink-bit0=%d%s\n", ipc,
	    (ipc & QCAPCS8998_IPC_BIT0) != 0,
	    faa->fa_nintr < 1 ? " no DT irq (SPI168 is GLINK node's)" : "");

	sc->sc_md.md_node = faa->fa_node;
	sc->sc_md.md_cookie = sc;
	sc->sc_md.md_channel = qcapcs8998_channel;
	sc->sc_md.md_send = qcapcs8998_send;
	sc->sc_md.md_recv = qcapcs8998_recv;
	mbox_register(&sc->sc_md);
}

/*
 * Read-only logging handler for this node's own DT interrupt,
 * if any (see header).  Never writes/clears the IPC register:
 * the GLINK driver owns SPI168 and the fifo drain that is the
 * real acknowledgement.  Logs are capped; the counters keep
 * updating silently thereafter.
 */
int
qcapcs8998_intr(void *arg)
{
	struct qcapcs8998_softc *sc = arg;
	uint32_t ipc;

	ipc = HREAD4(sc, QCAPCS8998_IPC_REG);
	sc->sc_last_ipc = ipc;
	sc->sc_intr_count++;
	if (sc->sc_intr_count <= QCAPCS8998_INTR_LOG_LIMIT)
		printf("%s: intr ipc+8=0x%08x glink-bit0=%d (#%d, "
		    "read-only, not cleared)\n", sc->sc_dev.dv_xname, ipc,
		    (ipc & QCAPCS8998_IPC_BIT0) != 0, sc->sc_intr_count);

	return (ipc != 0);
}

void *
qcapcs8998_channel(void *cookie, uint32_t *cells, struct mbox_client *mc)
{
	struct qcapcs8998_softc *sc = cookie;
	struct qcapcs8998_channel *ch;

	/* The mbox_client is unused: there is no mailbox RX (v0). */
	if (cells[0] >= QCAPCS8998_NCHANNELS)
		return (NULL);

	ch = malloc(sizeof(*ch), M_DEVBUF, M_WAITOK);
	ch->ch_sc = sc;
	ch->ch_idx = cells[0];

	return (ch);
}

/*
 * Doorbell kick: write BIT(idx) to base+8 (idx 0 for GLINK-RPM,
 * i.e. 0x17911008).  Payload is ignored, as with every other
 * OpenBSD mailbox sender (mbox_send(chan, NULL, 0) is the GLINK
 * kick idiom); no locks, mallocs or sleeps, so this stays safe
 * on the READ_NOTIF re-kick path from interrupt context.
 */
int
qcapcs8998_send(void *cookie, const void *data, size_t len)
{
	struct qcapcs8998_channel *ch = cookie;
	struct qcapcs8998_softc *sc = ch->ch_sc;

	HWRITE4(sc, QCAPCS8998_IPC_REG, (1U << ch->ch_idx));

	return (0);
}

/*
 * Stub: APCS mailbox has no RX toward the AP for GLINK-RPM.
 * Reception is SPI168 on the GLINK node (future GLINK driver).
 */
int
qcapcs8998_recv(void *cookie, void *data, size_t len)
{

	return (ENXIO);
}
