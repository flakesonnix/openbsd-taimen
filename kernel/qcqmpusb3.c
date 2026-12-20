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
 * Qualcomm MSM8998 QMP USB3 (SuperSpeed) PHY -- DEFERRED skeleton.
 *
 * STATUS: DEFERRED -- probe-logs-only, no SuperSpeed.  This driver
 * deliberately does NOT initialise the PHY: attach() only maps the
 * register window and reads one word (see "Probe read" below), and
 * the phy_device enable callback only logs and returns EOPNOTSUPP.
 * Nothing here enables clocks, deasserts resets, enables regulators,
 * writes TCSR, or programs any serdes/tx/rx/pcs register.  The USB
 * host path stays HS-only (QUSB2 + UTMI-as-PIPE), as in
 * research/usb-host-plan.md.  Full scoping: research/qmp-usb3-plan.md.
 *
 * Why DEFERRED (all verified 2026-12-20, see the plan for detail):
 *   1. Linux master drivers/phy/qualcomm/phy-qcom-qmp-usb.c contains
 *      zero occurrences of "msm8998" -- its match table has no
 *      "qcom,msm8998-qmp-usb3-phy" entry (nearest: msm8996).  The
 *      upstream msm8998.dtsi node exists but is unbound upstream.
 *      There is no upstream register table to port for this SoC.
 *   2. Downstream msm8998-mainline (wahoo/taimen) drops the SS PHY
 *      entirely: phys = <&qusb2phy> only, maximum-speed = "high-speed",
 *      "Force to peripheral until we have Type-C hooked up".
 *   3. The stock taimen SS-PHY register map is a combo (USB/DP) map
 *      whose lane bases, TCSR offset and init sequence do not agree
 *      with the upstream dtsi (TCSR 0xb244 vs stock 0xb248 -- the
 *      upstream offset is the stock vls_clamp register, not the
 *      dp-phymode register).  Enabling SS needs that resolved on
 *      hardware first; guessing could misprogram the combo block.
 *
 * Match: only "qcom,msm8998-qmp-usb3-phy" (the upstream spelling the
 * boot shim writes for an SS test build).  The stock spelling
 * "qcom,usb-ssphy-qmp-v2" is intentionally NOT matched yet: the
 * default HS-only shim path leaves the SS node out of DWC3's phys
 * list, and a stock-shaped node must never be claimed (and its
 * enable callback invoked by xhci) by accident.  Add the stock
 * string here only together with the SS bring-up milestone, when
 * the shim/DT shape it will see is decided.  cf. the strict single-
 * compatible match in kernel/qc8998tlmm.c.
 *
 * Probe read: attach() reads the single 32-bit word at offset 0x00
 * of the PHY window (upstream dtsi reg <0xc010000 0x1000>; stock base
 * window is 0xe0c bytes, also covering offset 0).  Neither upstream
 * (msm8996 cfg) nor any 8998 source documents an ID/version register
 * at a known offset for this block, so the word is logged verbatim
 * as a liveness/value probe only -- it is NOT interpreted, NOT a
 * signature check, and no other register is read.  All other PHY
 * offsets (serdes/tx/rx/pcs lanes, PCS_STATUS, ...) stay untouched
 * until the register map is derived (plan SS1).
 *
 * phy_device registration: attach() registers a phy_device whose
 * pd_enable is qcqmpusb3_enable() below.  If a DT still lists this
 * PHY in DWC3 phys (non-HS shim build), xhci_fdt's xhci_init_phys()
 * calls it, gets EOPNOTSUPP, logs fall through, and continues --
 * xhci_init_phys() ignores the return value, so HS attach is not
 * broken by this stub.  In the intended HS-only configuration the
 * callback is never called (SS PHY absent from phys).  The OpenBSD
 * PHY framework (sys/dev/ofw/ofw_misc.h, struct phy_device) has no
 * disable callback and no clock-output callback, which the SS
 * milestone must also solve (the QMP pipe clock feeds DWC3).
 *
 * Integration (lead, not done here -- this file only, cf.
 * kernel/qc8998gcc.c): installed upstream as sys/dev/fdt/qcqmpusb3.c;
 * sys/dev/fdt/files.fdt gains, next to amlusbphy:
 *       device          qcqmpusb3
 *       attach          qcqmpusb3 at fdt
 *       file            dev/fdt/qcqmpusb3.c         qcqmpusb3
 *   and a config line `qcqmpusb3* at fdt?' is added only for SS
 *   probe builds.  Not added to kernel/TAIMEN{,RD} by this task.
 */

#include <sys/param.h>
#include <sys/systm.h>
#include <sys/device.h>

#include <machine/bus.h>
#include <machine/fdt.h>

#include <dev/ofw/openfirm.h>
#include <dev/ofw/ofw_misc.h>
#include <dev/ofw/fdt.h>

/*
 * Probe-read offset: serdes base word of the PHY window.  Value
 * semantics are [VERIFY]/DEFERRED (see header); read for liveness
 * logging only.  Window must cover this one word.
 */
#define	QCQMPUSB3_PROBE_OFF	0x00
#define	QCQMPUSB3_MIN_SIZE	(QCQMPUSB3_PROBE_OFF + 4)

struct qcqmpusb3_softc {
	struct device		sc_dev;
	bus_space_tag_t		sc_iot;
	bus_space_handle_t	sc_ioh;
	bus_size_t		sc_reg_size;

	struct phy_device	sc_pd;
};

int	qcqmpusb3_match(struct device *, void *, void *);
void	qcqmpusb3_attach(struct device *, struct device *, void *);
int	qcqmpusb3_enable(void *, uint32_t *);

const struct cfattach qcqmpusb3_ca = {
	sizeof(struct qcqmpusb3_softc), qcqmpusb3_match, qcqmpusb3_attach
};

struct cfdriver qcqmpusb3_cd = {
	NULL, "qcqmpusb3", DV_DULL
};

#define	HREAD4(sc, reg)						\
	(bus_space_read_4((sc)->sc_iot, (sc)->sc_ioh, (reg)))

int
qcqmpusb3_match(struct device *parent, void *match, void *aux)
{
	struct fdt_attach_args *faa = aux;

	/* Upstream spelling only; stock string deliberately excluded. */
	return (OF_is_compatible(faa->fa_node, "qcom,msm8998-qmp-usb3-phy"));
}

void
qcqmpusb3_attach(struct device *parent, struct device *self, void *aux)
{
	struct qcqmpusb3_softc *sc = (struct qcqmpusb3_softc *)self;
	struct fdt_attach_args *faa = aux;
	uint32_t probe;

	if (faa->fa_nreg < 1) {
		printf(": no registers\n");
		return;
	}
	if (faa->fa_reg[0].size < QCQMPUSB3_MIN_SIZE) {
		printf(": register window too small\n");
		return;
	}

	sc->sc_iot = faa->fa_iot;
	sc->sc_reg_size = faa->fa_reg[0].size;
	if (bus_space_map(sc->sc_iot, faa->fa_reg[0].addr,
	    faa->fa_reg[0].size, 0, &sc->sc_ioh)) {
		printf(": can't map registers\n");
		return;
	}

	/*
	 * DEFERRED: no clock_enable_all(), no reset_deassert_all(),
	 * no regulator_enable(), no pinctrl, and above all no
	 * bus_space_write_* in this skeleton.  The only bus access
	 * is this probe read (see header).
	 */
	probe = HREAD4(sc, QCQMPUSB3_PROBE_OFF);
	printf(": DEFERRED SS PHY (HS-only), probe word@0x%02x=0x%08x"
	    " regsz=0x%lx\n", QCQMPUSB3_PROBE_OFF, probe,
	    (unsigned long)sc->sc_reg_size);

	sc->sc_pd.pd_node = faa->fa_node;
	sc->sc_pd.pd_cookie = sc;
	sc->sc_pd.pd_enable = qcqmpusb3_enable;
	phy_register(&sc->sc_pd);
}

/*
 * DEFERRED enable stub.  Called only if a DT lists this PHY in the
 * DWC3 phys property (xHCI SS path).  Logs loudly and fails with
 * EOPNOTSUPP so no caller can believe SuperSpeed was initialised;
 * xhci_init_phys() ignores the error and HS probing continues.
 * Real enable (clocks/resets/TCSR/tables/lock poll) is the SS
 * milestone in research/qmp-usb3-plan.md -- do not flesh out here
 * without resolving the TCSR/lane/Type-C questions there first.
 */
int
qcqmpusb3_enable(void *cookie, uint32_t *cells)
{
	struct qcqmpusb3_softc *sc = cookie;

	(void)cells;
	printf("%s: SS PHY enable DEFERRED (EOPNOTSUPP), HS-only\n",
	    sc->sc_dev.dv_xname);
	return (EOPNOTSUPP);
}
