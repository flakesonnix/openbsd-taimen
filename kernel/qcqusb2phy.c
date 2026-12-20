/*
 * Copyright (c) 2026 TODO <TODO@openbsd.org>
 *
 * Permission to use, copy, modify, and distribute this software for any
 * purpose with or without fee is hereby granted, provided that the above
 * copyright notice and this permission notice appear in all copies.
 *
 * THE SOFTWARE IS PROVIDED "AS IS" AND THE AUTHOR DISCLAIMS ALL WARRANTIES
 * WITH REGARD TO THIS SOFTWARE ANY EXPRESS OR IMPLIED WARRANTIES.
 *
 * NOTE: contributor name/address above is a placeholder (same ISC
 * text as kernel/qcuartdm.c).  Replace before upstream submission.
 */

/*
 * Qualcomm MSM8998 QUSB2 USB2 PHY, v0 (HS-only path, see
 * research/usb-host-plan.md section 2.4).
 *
 * Registers/values (Linux drivers/phy/qualcomm/phy-qcom-qusb2.c,
 * fetched from torvalds/linux master for this file; no Linux code
 * copied -- the init table below is hardware data):
 *
 *   msm8998_regs_layout: PLL_CORE_INPUT_OVERRIDE 0xa8,
 *   PLL_STATUS 0x1a0, PORT_TUNE1 0x23c, PORT_TUNE2 0x240,
 *   PORT_TUNE3 0x244, PORT_TUNE4 0x248, PORT_TEST1 0x24c,
 *   PORT_TEST2 0x250, PORT_POWERDOWN 0x210, INTR_CTRL 0x22c.
 *   Fixed offsets used here: PLL_ANALOG_CONTROLS_TWO 0x04,
 *   PLL_CMODE 0x2c, PLL_DIGITAL_TIMERS_TWO 0xb4,
 *   PLL_LOCK_DELAY 0x184, PLL_CLOCK_INVERTERS 0x18c.
 *   msm8998_phy_cfg: disable_ctrl = POWER_DOWN (BIT(0) only, no
 *   CLAMP/FREEZIO), mask_core_ready = CORE_READY_STATUS (BIT(0) of
 *   the PLL_STATUS byte), has_pll_override = true (suspend/resume
 *   only, absent here), se_clk_scheme_default = true and no
 *   clk_scheme_offset (no TCSR read; ref clock stays off in Linux
 *   init -- see clock note below).  msm8998_init_tbl has 7 entries
 *   (cited at the table below); the stock taimen DT
 *   "qcom,qusb-phy-init-seq" carries the identical 7 pairs.
 *
 * OpenBSD 8.0 pattern (/tmp/opencode_a1/src): dev/fdt/amlusbphy.c
 * (match, map reg[0], phy_register with pd_enable doing
 * clock_enable_all/reset assert-delay-deassert/regulator_enable)
 * and dev/ofw/ofw_misc.h struct phy_device { pd_node, pd_cookie,
 * pd_enable } -- note there is NO power-off/exit callback in 8.0.
 *
 * v0 scope -- read before relying on this:
 *   1. pd_enable replays the Linux qusb2_phy_init essentials:
 *      supplies best-effort (see 3) -> clock_enable_all -> reset
 *      assert, delay(100), deassert -> set POWER_DOWN -> 7-entry
 *      init table -> clear POWER_DOWN -> delay(150) -> bounded
 *      PLL poll (100 x delay(100), ~10 ms worst case; Linux does
 *      one read after 150+100 us).  Failure prints the raw
 *      PLL_STATUS byte ("status reg = %x", Linux wording) and
 *      returns EBUSY after rolling back via power_off().
 *      xhci_fdt ignores the return value, so the print is the
 *      diagnostic that matters.
 *   2. Register access mirrors Linux: config/TUNE/POWERDOWN are
 *      32-bit writel values (bus_space_write_4, all offsets are
 *      4-aligned) holding one byte of data; PLL_STATUS is read
 *      as one byte (bus_space_read_1, Linux readb).
 *   3. Supplies "vdd-supply", "vdda-pll-supply",
 *      "vdda-phy-dpdm-supply" are enabled when present and the
 *      result ignored: OpenBSD 8.0 has no GLINK/RPM regulator
 *      provider, regulator_enable() returns ENODEV and ABL's
 *      RPM votes are assumed to still hold (usb-host-plan 2.6).
 *      Same caveat for clocks/reset: real only once the GCC
 *      driver gains the USB branches (IDs 121/170) and BCR 106;
 *      until then these calls are silent no-ops (qc8998gcc.c v0
 *      scope) and the PHY runs on firmware-left state.
 *      clock_enable_all() also enables "ref" when the DT lists
 *      it; Linux leaves it off for the 8998 single-ended scheme.
 *      Enabling the extra branch clock is expected harmless.
 *   4. Efuse HSTX trim skipped (Linux update_tune1_with_efuse,
 *      QFPROM bits 0..3 -> TUNE1[7:4]): 8.0 has no nvmem/QFPROM
 *      consumer; table value TUNE1=0xa5 is kept.  Also absent:
 *      board tune overrides, interrupts, suspend/resume.
 *   5. power_off() is a rollback-only stub: the 8.0 phy_device
 *      has no exit hook, so a successfully enabled PHY is left
 *      powered (same as amlusbphy).  The stub sets POWER_DOWN,
 *      asserts reset and disables clocks/supplies; wire it to a
 *      real exit callback if the framework ever grows one.
 *   6. Matches "qcom,msm8998-qusb2-phy" (upstream) plus the stock
 *      Android "qcom,qusb2phy-v2" with the same 8998 table (the
 *      stock init-seq proves taimen wants these offsets; Linux's
 *      qusb2_v2 layout sits +4 on the TUNE regs -- if the PLL
 *      will not lock, that is the first thing to re-check).
 *
 * Integration (lead, not done here -- this file only):
 *   sys/dev/fdt/files.fdt gains, amlusbphy-style:
 *       device          qcqusb2phy
 *       attach          qcqusb2phy at fdt
 *       file            dev/fdt/qcqusb2phy.c          qcqusb2phy
 *   and the config needs `qcqusb2phy* at fdt?' (GENERIC, not
 *   duplicated in TAIMEN/TAIMENRD when derived from GENERIC).
 *   The shim DT must present the node as upstream msm8998.dtsi:
 *   phy@c012000, reg <0xc012000 0x2a8>, clocks cfg_ahb/ref,
 *   reset GCC_QUSB2PHY_PRIM_BCR (usb-host-plan section 4.3).
 */

#include <sys/param.h>
#include <sys/systm.h>
#include <sys/device.h>

#include <machine/intr.h>
#include <machine/bus.h>
#include <machine/fdt.h>

#include <dev/ofw/openfirm.h>
#include <dev/ofw/ofw_clock.h>
#include <dev/ofw/ofw_misc.h>
#include <dev/ofw/ofw_regulator.h>
#include <dev/ofw/fdt.h>

/* MSM8998 layout offsets (Linux msm8998_regs_layout + fixed regs). */
#define	QUSB2_PLL_ANALOG_TWO		0x04
#define	QUSB2_PLL_CMODE			0x2c
#define	QUSB2_PLL_DIGITAL_TIMERS_TWO	0xb4
#define	QUSB2_PLL_LOCK_DELAY		0x184
#define	QUSB2_PLL_CLOCK_INVERTERS	0x18c
#define	QUSB2_PLL_STATUS		0x1a0
#define	QUSB2_PORT_POWERDOWN		0x210
#define	QUSB2_PORT_TUNE1		0x23c
#define	QUSB2_PORT_TUNE2		0x240

#define	QUSB2_POWER_DOWN		(1U << 0)
#define	QUSB2_CORE_READY		(1U << 0)	/* PLL_STATUS bit 0 */

/* Covers TEST2 at 0x250 in the layout; upstream window is 0x2a8. */
#define	QUSB2_MIN_SIZE			0x254

#define	QUSB2_PLL_POLLS			100
#define	QUSB2_PLL_POLL_US		100

/*
 * MSM8998 init table (Linux msm8998_init_tbl, 7 entries; identical
 * to the stock taimen DT qcom,qusb-phy-init-seq).  Offsets are the
 * resolved msm8998_regs_layout values for the two TUNE entries.
 */
struct qcqusb2phy_init_entry {
	uint32_t			 reg;
	uint32_t			 val;
};

static const struct qcqusb2phy_init_entry qcqusb2phy_init_seq[] = {
	{ QUSB2_PLL_ANALOG_TWO,		0x13 },
	{ QUSB2_PLL_CLOCK_INVERTERS,	0x7c },
	{ QUSB2_PLL_CMODE,		0x80 },
	{ QUSB2_PLL_LOCK_DELAY,		0x0a },
	{ QUSB2_PORT_TUNE1,		0xa5 },
	{ QUSB2_PORT_TUNE2,		0x09 },
	{ QUSB2_PLL_DIGITAL_TIMERS_TWO,	0x19 },
};
#define	NCQUSB2PHY_INIT_SEQ \
	(sizeof(qcqusb2phy_init_seq) / sizeof(qcqusb2phy_init_seq[0]))

/* Linux regulator_bulk names, as DT "<name>-supply" properties. */
static const char * const qcqusb2phy_supplies[] = {
	"vdd-supply",
	"vdda-pll-supply",
	"vdda-phy-dpdm-supply",
};

struct qcqusb2phy_softc {
	struct device			 sc_dev;
	bus_space_tag_t			 sc_iot;
	bus_space_handle_t		 sc_ioh;
	int				 sc_node;
	struct phy_device		 sc_pd;
	int				 sc_enabled;
};
#define	DEVNAME(_sc) ((_sc)->sc_dev.dv_xname)

#define	HREAD1(sc, reg)	\
	(bus_space_read_1((sc)->sc_iot, (sc)->sc_ioh, (reg)))
#define	HREAD4(sc, reg)	\
	(bus_space_read_4((sc)->sc_iot, (sc)->sc_ioh, (reg)))
#define	HWRITE4(sc, reg, val)	\
	bus_space_write_4((sc)->sc_iot, (sc)->sc_ioh, (reg), (val))
#define	HSET4(sc, reg, bits)	\
	HWRITE4((sc), (reg), HREAD4((sc), (reg)) | (bits))
#define	HCLR4(sc, reg, bits)	\
	HWRITE4((sc), (reg), HREAD4((sc), (reg)) & ~(bits))

int	qcqusb2phy_match(struct device *, void *, void *);
void	qcqusb2phy_attach(struct device *, struct device *, void *);
int	qcqusb2phy_enable(void *, uint32_t *);

static int	qcqusb2phy_power_on(struct qcqusb2phy_softc *);
static void	qcqusb2phy_power_off(struct qcqusb2phy_softc *);
static void	qcqusb2phy_set_supplies(struct qcqusb2phy_softc *, int);

const struct cfattach qcqusb2phy_ca = {
	sizeof(struct qcqusb2phy_softc), qcqusb2phy_match, qcqusb2phy_attach
};

struct cfdriver qcqusb2phy_cd = {
	NULL, "qcqusb2phy", DV_DULL
};

int
qcqusb2phy_match(struct device *parent, void *match, void *aux)
{
	struct fdt_attach_args *faa = aux;

	/* Upstream Linux spelling plus the stock taimen string. */
	return (OF_is_compatible(faa->fa_node, "qcom,msm8998-qusb2-phy") ||
	    OF_is_compatible(faa->fa_node, "qcom,qusb2phy-v2"));
}

void
qcqusb2phy_attach(struct device *parent, struct device *self, void *aux)
{
	struct qcqusb2phy_softc *sc = (struct qcqusb2phy_softc *)self;
	struct fdt_attach_args *faa = aux;

	if (faa->fa_nreg < 1) {
		printf(": no registers\n");
		return;
	}
	if (faa->fa_reg[0].size < QUSB2_MIN_SIZE) {
		printf(": register window too small\n");
		return;
	}

	sc->sc_iot = faa->fa_iot;
	if (bus_space_map(sc->sc_iot, faa->fa_reg[0].addr,
	    faa->fa_reg[0].size, 0, &sc->sc_ioh)) {
		printf(": can't map registers\n");
		return;
	}
	sc->sc_node = faa->fa_node;

	printf("\n");

	sc->sc_pd.pd_node = faa->fa_node;
	sc->sc_pd.pd_cookie = sc;
	sc->sc_pd.pd_enable = qcqusb2phy_enable;
	phy_register(&sc->sc_pd);
}

static void
qcqusb2phy_set_supplies(struct qcqusb2phy_softc *sc, int on)
{
	uint32_t phandle;
	size_t i;

	for (i = 0; i < sizeof(qcqusb2phy_supplies) /
	    sizeof(qcqusb2phy_supplies[0]); i++) {
		phandle = OF_getpropint(sc->sc_node,
		    (char *)qcqusb2phy_supplies[i], 0);
		if (phandle == 0)
			continue;
		/*
		 * Best-effort in v0: no RPM regulator provider exists
		 * in 8.0, so this returns ENODEV and firmware votes
		 * are relied on (header scope note 3).
		 */
		if (on)
			(void)regulator_enable(phandle);
		else
			(void)regulator_disable(phandle);
	}
}

/*
 * Rollback/power-down stub (header scope note 5).  Only reached
 * when power_on() fails; the 8.0 framework offers no exit hook
 * to call this after a successful enable.
 */
static void
qcqusb2phy_power_off(struct qcqusb2phy_softc *sc)
{
	HSET4(sc, QUSB2_PORT_POWERDOWN, QUSB2_POWER_DOWN);
	reset_assert_all(sc->sc_node);
	clock_disable_all(sc->sc_node);
	qcqusb2phy_set_supplies(sc, 0);
	sc->sc_enabled = 0;
}

static int
qcqusb2phy_power_on(struct qcqusb2phy_softc *sc)
{
	size_t i;
	uint8_t status;
	int tries;

	qcqusb2phy_set_supplies(sc, 1);

	clock_enable_all(sc->sc_node);

	reset_assert_all(sc->sc_node);
	delay(100);
	reset_deassert_all(sc->sc_node);

	/* Keep the core powered down while tuning it. */
	HSET4(sc, QUSB2_PORT_POWERDOWN, QUSB2_POWER_DOWN);

	for (i = 0; i < NCQUSB2PHY_INIT_SEQ; i++)
		HWRITE4(sc, qcqusb2phy_init_seq[i].reg,
		    qcqusb2phy_init_seq[i].val);

	HCLR4(sc, QUSB2_PORT_POWERDOWN, QUSB2_POWER_DOWN);

	/* Required for the PLL to lock (Linux usleep_range(150,160)). */
	delay(150);

	/* Bounded lock poll; Linux checks once after a further 100 us. */
	for (tries = 0; tries < QUSB2_PLL_POLLS; tries++) {
		status = HREAD1(sc, QUSB2_PLL_STATUS);
		if (status & QUSB2_CORE_READY) {
			sc->sc_enabled = 1;
			return (0);
		}
		delay(QUSB2_PLL_POLL_US);
	}

	printf("%s: QUSB2PHY pll lock failed: status reg = %x\n",
	    DEVNAME(sc), status);
	qcqusb2phy_power_off(sc);
	return (EBUSY);
}

int
qcqusb2phy_enable(void *cookie, uint32_t *cells)
{
	struct qcqusb2phy_softc *sc = cookie;

	if (sc->sc_enabled)
		return (0);
	return (qcqusb2phy_power_on(sc));
}
