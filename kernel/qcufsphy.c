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
 * ANY SPECIAL, DIRECT, AND CONSEQUENTIAL DAMAGES OR ANY DAMAGES
 * WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR PROFITS, WHETHER IN AN
 * ACTION OF CONTRACT, NEGLIGENCE OR OTHER TORTIOUS ACTION, ARISING OUT OF
 * OR IN CONNECTION WITH THE USE OR PERFORMANCE OF THIS SOFTWARE.
 *
 * NOTE: contributor name/address above is a placeholder (same ISC
 * text as kernel/qcuartdm.c).  Replace before upstream submission.
 */

/*
 * Qualcomm MSM8998 QMP v3 UFS PHY provider (enable-only v0).
 *
 * Registers as an OpenBSD FDT PHY provider (struct phy_device,
 * pd_enable callback, ofw_misc.h) for the UFS PHY block at
 * 0x1da7000.  The OpenBSD 8.0 ufshci_fdt glue calls
 * phy_enable(node, "ufsphy") during its attach and ignores the
 * result; when the PHY node has attached first, pd_enable runs
 * the (minimal) turn-on sequence below.  Compatibles matched:
 * "qcom,msm8998-qmp-ufs-phy" (upstream) and the factory runtime
 * alias "qcom,ufs-phy-qmp-v3" (stock taimen DTB).
 *
 * Sources (all fetched for this file, no Linux code copied):
 *   - Linux drivers/phy/qualcomm/phy-qcom-qmp-ufs.c (master):
 *     "qcom,msm8998-qmp-ufs-phy" reuses sdm845_ufsphy_cfg
 *     (:2382-2383; cfg :1478-1503, tables :423-500, offsets
 *     qmp_ufs_offsets :1300-1307, sequence :2037-2113).
 *   - Linux headers (master), fetched for exact offsets:
 *     phy-qcom-qmp-qserdes-com-v3.h, phy-qcom-qmp-qserdes-txrx-v3.h
 *     (incl. QSERDES_V3_RX_RX_MODE_00 = 0x164, absent from the
 *     vendor header), phy-qcom-qmp-pcs-ufs-v3.h, phy-qcom-qmp.h
 *     (SW_PWRDN = SERDES_START = BIT(0)).
 *   - Android wahoo drivers/phy/phy-qcom-ufs-qmp-v3.{c,h}:
 *     vendor register map; every offset used below matches the
 *     upstream headers exactly.  Two table VALUES differ from
 *     upstream (vendor rate-A 3.1.0: PLL_IVCO 0x0f vs upstream
 *     0x07; RX_EQU_ADAPTOR_CNTRL4 0x1d vs 0x1b) -- this driver
 *     uses the upstream sdm845 values per the task direction;
 *     the PCS_READY poll is the arbiter.  [VERIFY ON DEVICE]
 *   - Factory DTB (research/c9-hw-data.md, taimen-base.dts:4067):
 *     ONE reg window <0x1da7000 0xda8>, #phy-cells=<0>, no
 *     resets property; DTBO frag103 adds only supplies/status.
 *   - Upstream arch/arm64/boot/dts/qcom/msm8998.dtsi:1054-1070:
 *     ONE reg window <0x1da7000 0x1000>, #phy-cells=<0>,
 *     resets=<&ufshc 0>.
 *   - OpenBSD 8.0 sys/dev/ofw/ofw_misc.{h,c} (phy_device /
 *     phy_register) and sys/dev/fdt/amlpciephy.c (provider
 *     pattern: clock_set_assigned + clock_enable_all in
 *     pd_enable), ufshci_fdt.c (consumer).
 *
 * Register map: both real DTs give a SINGLE reg entry, so the
 * "windows" are sub-blocks of one mapping (upstream's modern
 * qmp_ufs_parse_dt path): COM/serdes @0x000, TX0 @0x400,
 * RX0 @0x600, TX1 @0x800, RX1 @0xa00, PCS @0xc00.  Upstream's
 * legacy multi-resource binding (child-node tx/rx/pcs windows)
 * does not apply to any msm8998 DT.
 *
 * v0 scope -- read before relying on this:
 *   1. pd_enable merges upstream's three callbacks into one
 *      (power_on -> calibrate): clocks via clock_enable_all()
 *      (no-op without a GCC/RPM provider, see research/ufs-plan.md
 *      SS2.1/SS2.4), regulators NOT touched (vdda-phy/vdda-pll
 *      hang off the RPM rails; no provider exists, firmware left
 *      them on), PCS+POWER_DOWN_CONTROL |= SW_PWRDN, init tables,
 *      PCS+PHY_START |= SERDES_START, bounded PCS_READY poll
 *      (50 x 200us = 10ms, upstream PHY_INIT_COMPLETE_TIMEOUT).
 *   2. Reset NOT toggled: upstream calibrate() asserts/deasserts
 *      the PHY's reset -- which on msm8998 is <&ufshc 0>, i.e.
 *      GCC_UFS_BCR, the HOST CONTROLLER reset.  Skipped here:
 *      the factory PHY node has no resets property at all (so
 *      reset_assert_all() would no-op anyway), and resetting the
 *      controller would destroy the firmware-programmed state
 *      this driver is designed to preserve (below).
 *   3. Tables: upstream sdm845 serdes/tx/rx/pcs (36+3+16+8 = 63
 *      entries, tx/rx applied to both lanes) written as data.
 *      The 1-entry HS-Gear-B serdes overlay (VCO_TUNE_MAP=0x44)
 *      is omitted: it only applies to PWM gear-B mode, which
 *      OpenBSD's ufshci core never selects (no DME gear support).
 *      No symbol-clock provider registration either (upstream
 *      registers tx0/rx0/rx1 dividers for the host; OpenBSD's
 *      ufshci_fdt does not consume them in v0).
 *   4. Every table write is bounds-checked against the mapped
 *      DT window.  The factory 0xda8 window ends before PCS
 *      TX_MID_TERM_CTRL1 (abs 0xdbc) and MULTI_LANE_CTRL1
 *      (abs 0xdc4); those two writes are skipped with one printf
 *      and the firmware values persist.  The upstream 0x1000
 *      window covers everything.  [VERIFY ON DEVICE] whether the
 *      factory-window omission ever matters on a cold PHY.
 *   5. No power-off hook exists in the OpenBSD PHY API (single
 *      pd_enable callback).  qcufsphy_power_off() is provided as
 *      an uncalled stub mirroring upstream power_off (clear
 *      SW_PWRDN); it is deliberately never invoked -- dropping
 *      SW_PWRDN would power down a link the consumer still uses.
 *
 * Firmware-trained safety (the design point of v0): ABL must
 * leave this PHY powered, calibrated and training a live link
 * (it boots from UFS; see research/ufs-plan.md SS3).  pd_enable
 * therefore probes first: if POWER_DOWN_CONTROL.SW_PWRDN and
 * PHY_START.SERDES_START read set AND READY_STATUS reads
 * exactly PCS_READY, the PHY is treated as already trained and
 * pd_enable returns 0 WITHOUT rewriting any calibration
 * register -- a true no-op, idempotent under repeat calls.
 * The strict ready==PCS_READY test rejects a floating/all-ones
 * bus (unclocked window reads 0xffffffff, which would pass a
 * plain masked test).  Only a cold PHY takes the full sequence
 * and the bounded poll; ranging out returns ETIMEDOUT (which
 * ufshci_fdt ignores anyway).
 *
 * cells is ignored: #phy-cells=<0> on both DTs, so the cells
 * argument from phy_enable_cells() points past the phandle-only
 * property; dereferencing cells[0] would read out of bounds.
 * (PHY_TYPE_UFS exists in ofw_misc.h for future typed PHYs.)
 *
 * Integration (lead, not done here -- this file only):
 *   sys/dev/fdt/files.fdt gains, amlpciephy-style:
 *       device          qcufsphy
 *       attach          qcufsphy at fdt
 *       file            dev/fdt/qcufsphy.c            qcufsphy
 *   plus `qcufsphy* at fdt?' in GENERIC (TAIMEN derives from
 *   it).  FDT attach order puts the PHY node before ufshc on
 *   factory DTBs; if reversed, phy_enable() returns ENXIO and
 *   firmware state carries the boot, as today.
 */

#include <sys/param.h>
#include <sys/errno.h>
#include <sys/systm.h>
#include <sys/device.h>

#include <machine/bus.h>
#include <machine/fdt.h>

#include <dev/ofw/openfirm.h>
#include <dev/ofw/ofw_clock.h>
#include <dev/ofw/ofw_misc.h>
#include <dev/ofw/fdt.h>

/* Sub-block bases inside the single DT reg window (upstream
 * qmp_ufs_offsets for the v3 layout). */
#define	QCUFSPHY_COM_BASE	0x000	/* serdes/COM */
#define	QCUFSPHY_TX0_BASE	0x400
#define	QCUFSPHY_RX0_BASE	0x600
#define	QCUFSPHY_TX1_BASE	0x800
#define	QCUFSPHY_RX1_BASE	0xa00
#define	QCUFSPHY_PCS_BASE	0xc00

/* PCS-relative control register offsets (v3 layout). */
#define	QCUFSPHY_PCS_PHY_START		0x000
#define	 QCUFSPHY_SERDES_START		(1U << 0)
#define	QCUFSPHY_PCS_POWER_DOWN		0x004
#define	 QCUFSPHY_SW_PWRDN		(1U << 0)
#define	QCUFSPHY_PCS_READY_STATUS	0x160
#define	 QCUFSPHY_PCS_READY		(1U << 0)

/* Smallest window that can service the READY_STATUS poll. */
#define	QCUFSPHY_MIN_SIZE \
	(QCUFSPHY_PCS_BASE + QCUFSPHY_PCS_READY_STATUS + 4)

/* Upstream PHY_INIT_COMPLETE_TIMEOUT: 10ms in 200us steps. */
#define	QCUFSPHY_POLL_TRIES	50
#define	QCUFSPHY_POLL_DELAY_US	200

struct qcufsphy_init {
	uint32_t		 off;	/* block-relative */
	uint32_t		 val;
};

/*
 * Upstream sdm845_ufsphy_serdes (COM-relative), sdm845_ufsphy_tx
 * / _rx (lane-relative, applied to both lanes), sdm845_ufsphy_pcs
 * (PCS-relative).  Values as in upstream; see header note on the
 * two vendor divergences (PLL_IVCO, RX_EQU_ADAPTOR_CNTRL4).
 */
static const struct qcufsphy_init qcufsphy_serdes_tbl[] = {
	{ 0x03c, 0x02 },	/* COM_SYS_CLK_CTRL */
	{ 0x034, 0x04 },	/* COM_BIAS_EN_CLKBUFLR_EN */
	{ 0x00c, 0x0a },	/* COM_BG_TIMER */
	{ 0x048, 0x07 },	/* COM_PLL_IVCO */
	{ 0x15c, 0x06 },	/* COM_CMN_CONFIG */
	{ 0x080, 0xd5 },	/* COM_SYSCLK_EN_SEL */
	{ 0x088, 0x20 },	/* COM_RESETSM_CNTRL */
	{ 0x138, 0x30 },	/* COM_CLK_SELECT */
	{ 0x13c, 0x00 },	/* COM_HSCLK_SEL */
	{ 0x090, 0x01 },	/* COM_LOCK_CMP_EN */
	{ 0x0ec, 0x00 },	/* COM_VCO_TUNE_CTRL */
	{ 0x154, 0x00 },	/* COM_CORE_CLK_EN */
	{ 0x0f0, 0x04 },	/* COM_VCO_TUNE_MAP */
	{ 0x164, 0x05 },	/* COM_SVS_MODE_CLK_SEL */
	{ 0x104, 0xff },	/* COM_VCO_TUNE_INITVAL1 */
	{ 0x108, 0x00 },	/* COM_VCO_TUNE_INITVAL2 */
	{ 0x0b0, 0x82 },	/* COM_DEC_START_MODE0 */
	{ 0x060, 0x06 },	/* COM_CP_CTRL_MODE0 */
	{ 0x068, 0x16 },	/* COM_PLL_RCTRL_MODE0 */
	{ 0x070, 0x36 },	/* COM_PLL_CCTRL_MODE0 */
	{ 0x0d8, 0x3f },	/* COM_INTEGLOOP_GAIN0_MODE0 */
	{ 0x0dc, 0x00 },	/* COM_INTEGLOOP_GAIN1_MODE0 */
	{ 0x0f4, 0xda },	/* COM_VCO_TUNE1_MODE0 */
	{ 0x0f8, 0x01 },	/* COM_VCO_TUNE2_MODE0 */
	{ 0x098, 0xff },	/* COM_LOCK_CMP1_MODE0 */
	{ 0x09c, 0x0c },	/* COM_LOCK_CMP2_MODE0 */
	{ 0x0b4, 0x98 },	/* COM_DEC_START_MODE1 */
	{ 0x064, 0x06 },	/* COM_CP_CTRL_MODE1 */
	{ 0x06c, 0x16 },	/* COM_PLL_RCTRL_MODE1 */
	{ 0x074, 0x36 },	/* COM_PLL_CCTRL_MODE1 */
	{ 0x0e0, 0x3f },	/* COM_INTEGLOOP_GAIN0_MODE1 */
	{ 0x0e4, 0x00 },	/* COM_INTEGLOOP_GAIN1_MODE1 */
	{ 0x0fc, 0xc1 },	/* COM_VCO_TUNE1_MODE1 */
	{ 0x100, 0x00 },	/* COM_VCO_TUNE2_MODE1 */
	{ 0x0a4, 0x32 },	/* COM_LOCK_CMP1_MODE1 */
	{ 0x0a8, 0x0f },	/* COM_LOCK_CMP2_MODE1 */
};

static const struct qcufsphy_init qcufsphy_tx_tbl[] = {
	{ 0x08c, 0x06 },	/* TX_LANE_MODE_1 */
	{ 0x044, 0x04 },	/* TX_RES_CODE_LANE_OFFSET_TX */
	{ 0x048, 0x07 },	/* TX_RES_CODE_LANE_OFFSET_RX */
};

static const struct qcufsphy_init qcufsphy_rx_tbl[] = {
	{ 0x108, 0x24 },	/* RX_SIGDET_LVL */
	{ 0x104, 0x0f },	/* RX_SIGDET_CNTRL */
	{ 0x10c, 0x1e },	/* RX_SIGDET_DEGLITCH_CNTRL */
	{ 0x11c, 0x40 },	/* RX_RX_INTERFACE_MODE */
	{ 0x030, 0x0b },	/* RX_UCDR_FASTLOCK_FO_GAIN */
	{ 0x07c, 0x5b },	/* RX_RX_TERM_BW */
	{ 0x0d4, 0x06 },	/* RX_RX_EQU_ADAPTOR_CNTRL2 */
	{ 0x0d8, 0x04 },	/* RX_RX_EQU_ADAPTOR_CNTRL3 */
	{ 0x0dc, 0x1b },	/* RX_RX_EQU_ADAPTOR_CNTRL4 */
	{ 0x024, 0x04 },	/* RX_UCDR_SVS_SO_GAIN_HALF */
	{ 0x028, 0x04 },	/* RX_UCDR_SVS_SO_GAIN_QUARTER */
	{ 0x02c, 0x04 },	/* RX_UCDR_SVS_SO_GAIN */
	{ 0x034, 0x4b },	/* RX_UCDR_SO_SATURATION_AND_ENABLE */
	{ 0x044, 0x81 },	/* RX_UCDR_PI_CONTROLS */
	{ 0x03c, 0x80 },	/* RX_UCDR_FASTLOCK_COUNT_LOW */
	{ 0x164, 0x59 },	/* RX_RX_MODE_00 */
};

static const struct qcufsphy_init qcufsphy_pcs_tbl[] = {
	{ 0x140, 0x6e },	/* PCS_RX_SIGDET_CTRL2 */
	{ 0x02c, 0x0a },	/* PCS_TX_LARGE_AMP_DRV_LVL */
	{ 0x034, 0x02 },	/* PCS_TX_SMALL_AMP_DRV_LVL */
	{ 0x134, 0x03 },	/* PCS_RX_SYM_RESYNC_CTRL */
	{ 0x1bc, 0x43 },	/* PCS_TX_MID_TERM_CTRL1 */
	{ 0x13c, 0x0f },	/* PCS_RX_SIGDET_CTRL1 */
	{ 0x138, 0x9a },	/* PCS_RX_MIN_HIBERN8_TIME (8us) */
	{ 0x1c4, 0x02 },	/* PCS_MULTI_LANE_CTRL1 */
};

#define	QCUFSPHY_NENT(tbl)	(sizeof(tbl) / sizeof((tbl)[0]))

struct qcufsphy_softc {
	struct device		 sc_dev;
	bus_space_tag_t		 sc_iot;
	bus_space_handle_t	 sc_ioh;
	bus_size_t		 sc_size;

	struct phy_device	 sc_pd;
};

#define	HREAD4(sc, reg)	(bus_space_read_4((sc)->sc_iot, (sc)->sc_ioh, (reg)))
#define	HWRITE4(sc, reg, val) \
	bus_space_write_4((sc)->sc_iot, (sc)->sc_ioh, (reg), (val))
#define	HSET4(sc, reg, bits) \
	HWRITE4((sc), (reg), HREAD4((sc), (reg)) | (bits))
#define	HCLR4(sc, reg, bits) \
	HWRITE4((sc), (reg), HREAD4((sc), (reg)) & ~(bits))

int	qcufsphy_match(struct device *, void *, void *);
void	qcufsphy_attach(struct device *, struct device *, void *);
int	qcufsphy_enable(void *, uint32_t *);
int	qcufsphy_power_off(void *);

const struct cfattach qcufsphy_ca = {
	sizeof(struct qcufsphy_softc), qcufsphy_match, qcufsphy_attach
};

struct cfdriver qcufsphy_cd = {
	NULL, "qcufsphy", DV_DULL
};

/*
 * Write one init table at block base `base`.  Entries landing
 * outside the mapped DT window (factory 0xda8 window vs the two
 * top PCS registers, see header scope note 4) are skipped and
 * counted; firmware values persist there.
 */
static int
qcufsphy_apply(struct qcufsphy_softc *sc, uint32_t base,
    const struct qcufsphy_init *tbl, size_t n)
{
	size_t i;
	int skipped = 0;

	for (i = 0; i < n; i++) {
		uint32_t reg = base + tbl[i].off;

		if (reg + 4 > sc->sc_size) {
			skipped++;
			continue;
		}
		HWRITE4(sc, reg, tbl[i].val);
	}
	return (skipped);
}

int
qcufsphy_match(struct device *parent, void *match, void *aux)
{
	struct fdt_attach_args *faa = aux;

	/* Upstream Linux spelling and factory (taimen) alias. */
	return (OF_is_compatible(faa->fa_node, "qcom,msm8998-qmp-ufs-phy") ||
	    OF_is_compatible(faa->fa_node, "qcom,ufs-phy-qmp-v3"));
}

void
qcufsphy_attach(struct device *parent, struct device *self, void *aux)
{
	struct qcufsphy_softc *sc = (struct qcufsphy_softc *)self;
	struct fdt_attach_args *faa = aux;

	if (faa->fa_nreg < 1) {
		printf(": no registers\n");
		return;
	}
	if (faa->fa_reg[0].size < QCUFSPHY_MIN_SIZE) {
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

	printf("\n");

	sc->sc_pd.pd_node = faa->fa_node;
	sc->sc_pd.pd_cookie = sc;
	sc->sc_pd.pd_enable = qcufsphy_enable;
	phy_register(&sc->sc_pd);
}

/*
 * Power-on + calibrate, merged into the single OpenBSD
 * pd_enable callback (see header).  `cells' is ignored:
 * #phy-cells=<0> on every real DT for this block.
 */
int
qcufsphy_enable(void *cookie, uint32_t *cells)
{
	struct qcufsphy_softc *sc = cookie;
	uint32_t pdc, start, ready, reg;
	int i, skipped;

	(void)cells;
	clock_set_assigned(sc->sc_pd.pd_node);
	clock_enable_all(sc->sc_pd.pd_node);

	/*
	 * Firmware-trained fast path: keep hands off a live PHY
	 * (see header).  ready must read exactly PCS_READY so an
	 * unclocked all-ones bus cannot masquerade as trained.
	 * All three PCS regs are inside QCUFSPHY_MIN_SIZE by the
	 * attach() size check.
	 */
	pdc = HREAD4(sc, QCUFSPHY_PCS_BASE + QCUFSPHY_PCS_POWER_DOWN);
	start = HREAD4(sc, QCUFSPHY_PCS_BASE + QCUFSPHY_PCS_PHY_START);
	ready = HREAD4(sc, QCUFSPHY_PCS_BASE + QCUFSPHY_PCS_READY_STATUS);
	if (ready == QCUFSPHY_PCS_READY &&
	    (pdc & QCUFSPHY_SW_PWRDN) &&
	    (start & QCUFSPHY_SERDES_START)) {
		printf("%s: already trained, skipping calibration\n",
		    sc->sc_dev.dv_xname);
		return (0);
	}

	/* Upstream power_on(): assert SW_PWRDN ("power on"). */
	HSET4(sc, QCUFSPHY_PCS_BASE + QCUFSPHY_PCS_POWER_DOWN,
	    QCUFSPHY_SW_PWRDN);

	/*
	 * Upstream calibrate() without its reset dance (header
	 * scope note 2): serdes, then tx/rx on both lanes (the
	 * 8998 PHY is 2-lane), then PCS.
	 */
	skipped = 0;
	skipped += qcufsphy_apply(sc, QCUFSPHY_COM_BASE,
	    qcufsphy_serdes_tbl, QCUFSPHY_NENT(qcufsphy_serdes_tbl));
	skipped += qcufsphy_apply(sc, QCUFSPHY_TX0_BASE,
	    qcufsphy_tx_tbl, QCUFSPHY_NENT(qcufsphy_tx_tbl));
	skipped += qcufsphy_apply(sc, QCUFSPHY_RX0_BASE,
	    qcufsphy_rx_tbl, QCUFSPHY_NENT(qcufsphy_rx_tbl));
	skipped += qcufsphy_apply(sc, QCUFSPHY_TX1_BASE,
	    qcufsphy_tx_tbl, QCUFSPHY_NENT(qcufsphy_tx_tbl));
	skipped += qcufsphy_apply(sc, QCUFSPHY_RX1_BASE,
	    qcufsphy_rx_tbl, QCUFSPHY_NENT(qcufsphy_rx_tbl));
	skipped += qcufsphy_apply(sc, QCUFSPHY_PCS_BASE,
	    qcufsphy_pcs_tbl, QCUFSPHY_NENT(qcufsphy_pcs_tbl));
	if (skipped != 0)
		printf("%s: %d table writes skipped (outside DT window)\n",
		    sc->sc_dev.dv_xname, skipped);

	/* Start the SerDes and wait (bounded) for PCS_READY. */
	reg = QCUFSPHY_PCS_BASE + QCUFSPHY_PCS_PHY_START;
	HSET4(sc, reg, QCUFSPHY_SERDES_START);
	reg = QCUFSPHY_PCS_BASE + QCUFSPHY_PCS_READY_STATUS;
	for (i = 0; i < QCUFSPHY_POLL_TRIES; i++) {
		if (HREAD4(sc, reg) & QCUFSPHY_PCS_READY)
			return (0);
		delay(QCUFSPHY_POLL_DELAY_US);
	}
	printf("%s: timeout waiting for PCS_READY\n",
	    sc->sc_dev.dv_xname);
	return (ETIMEDOUT);
}

/*
 * Power-off stub: upstream qmp_ufs_power_off() minus its clock
 * and regulator handling (no providers exist for either here).
 * The OpenBSD PHY API has no disable callback, so nothing calls
 * this; it exists so a future suspend/disable path has the
 * register-level half ready.  Deliberately NOT invoked in v0:
 * clearing SW_PWRDN under a live ufshci would drop the link.
 */
int
qcufsphy_power_off(void *cookie)
{
	struct qcufsphy_softc *sc = cookie;

	HCLR4(sc, QCUFSPHY_PCS_BASE + QCUFSPHY_PCS_POWER_DOWN,
	    QCUFSPHY_SW_PWRDN);
	return (0);
}
