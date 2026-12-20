/*
 * Copyright (c) 2026 Lucy <l+openbsd@gelbetasse.org>
 *
 * Permission to use, copy, modify, and distribute this software for any
 * purpose with or without fee is hereby granted, provided that the above
 * copyright notice and this permission notice appear in all copies.
 *
 * THE SOFTWARE IS PROVIDED "AS IS" AND THE AUTHOR DISCLAIMS ALL WARRANTIES
 * WITH REGARD TO THIS SOFTWARE ANY EXPRESS OR IMPLIED WARRANTIES.
 *
 */

/*
 * Qualcomm MSM8998 Global Clock Controller (GCC), enable-only v0
 * plus stage-2 UART RCG programming.
 *
 * Why this exists: MSM8998 has no GCC provider in OpenBSD 8.0
 * (/tmp/opencode_a1/src sys/dev/fdt has no qcgcc*.c; the upstream
 * qcgcc.c that landed later matches only "qcom,x1e80100-gcc").
 * Downstream drivers (qcuartdm first) need to enable the BLSP UART
 * clocks and learn their input frequency.  This driver provides
 * exactly that subset and deliberately nothing else (see scope).
 *
 * Sources (all fetched for this file, no Linux code copied):
 *   - Linux drivers/clk/qcom/gcc-msm8998.c (master): branch/RCG
 *     register offsets, gcc_parent_map_0 (XO cfg 0, GPLL0_OUT_MAIN
 *     cfg 1, PLL0_EARLY_DIV cfg 6) and the shared UART source
 *     frequency table ftbl_blsp1_uart1_apps_clk_src (reused for all
 *     six UART sources: blsp1_uart{1,2,3}, blsp2_uart{1,2,3}).
 *   - Linux drivers/clk/qcom/clk-rcg2.c (master): RCG2 register
 *     layout (CMD +0x0, CFG +0x4, M +0x8, N +0xc, D +0x10 from
 *     cmd_rcgr), F() pre-divider encoding (reg = 2*h - 1), M/N/D
 *     register values in __clk_rcg2_configure_mnd, CFG fields
 *     (SRC_DIV bits 0..4, SRC_SEL bits 8..10, MODE bits 12..13,
 *     HW_CLK_CTRL bit 20), CMD bits (UPDATE bit 0, ROOT_EN bit 1,
 *     ROOT_OFF bit 31) and update_config()'s poll of CMD UPDATE
 *     (500 x udelay(1), then -EBUSY).
 *   - Linux include/dt-bindings/clock/qcom,gcc-msm8998.h (master):
 *     every clock ID below.
 *   - Linux arch/arm64/boot/dts/qcom/msm8998.dtsi (master): GCC node
 *     clock-controller@100000, compatible "qcom,gcc-msm8998",
 *     reg <0x100000 0xb0000>, #clock-cells=<1>, inputs "xo" (via
 *     rpmcc RPM_SMD_XO_CLK_SRC upstream; xo_board fixed-clock on
 *     stock Android DTs is the equivalent) and "sleep_clk".
 *   - OpenBSD sys/dev/fdt/qcgcc.c (current, X1E80100): the
 *     enable-only clock provider pattern followed here (match,
 *     map reg, cd_enable HSET/HCLR, clock_register()).
 *   - OpenBSD 8.0 sys/dev/ofw/ofw_clock.{h,c}: provider API.
 *     struct clock_device { cd_node, cd_cookie,
 *     cd_get_frequency(void *, uint32_t *), cd_set_frequency(void *,
 *     uint32_t *, uint32_t), cd_set_parent(...), cd_enable(void *,
 *     uint32_t *, int on) }; clock_register() reads #clock-cells
 *     and phandle from the node.  There is no enable-count
 *     callback in this API (see refcount note in enable below).
 *
 * Clock IDs used (dt-bindings header, sequential from 0):
 *   BLSP1_UART1_APPS_CLK_SRC 12, BLSP1_UART2 13, BLSP1_UART3 14
 *   BLSP2_UART1_APPS_CLK_SRC 27, BLSP2_UART2 28, BLSP2_UART3 29
 *   GCC_BLSP1_AHB_CLK        37
 *   GCC_BLSP1_UART1_APPS_CLK 51, GCC_BLSP1_UART2 52, GCC_BLSP1_UART3 53
 *   GCC_BLSP2_AHB_CLK        54
 *   GCC_BLSP2_UART1_APPS_CLK 68, GCC_BLSP2_UART2 69, GCC_BLSP2_UART3 70
 *   highest ID GCC_MSS_Q6_BIMC_AXI_CLK 189, so NUM_CLKS = 190
 *   (Linux gcc_msm8998_desc.num_clks = ARRAY_SIZE of the ID-indexed
 *   array, i.e. 190).  The first two downstream consumers are
 *   GCC_BLSP1_UART3_APPS_CLK (53, taimen BT UART on BLSP1) and
 *   GCC_BLSP2_UART2_APPS_CLK (69, taimen console UART on BLSP2).
 *   There is no XO clock ID in these bindings: XO is a GCC input
 *   ("xo"/xo_board), provided by the fixed-clock/rpmcc node, never
 *   by this driver.
 *
 * Scope -- read before relying on this:
 *   1. REAL branch enable for 8 IDs only: the six gated UART clocks
 *      (enable_reg == halt_reg, BIT(0), BRANCH_HALT in Linux data)
 *      and the two voted BLSP AHB clocks (vote register 0x52004,
 *      BIT(17)/BIT(15)).  enable sets the bit, disable clears it
 *      (provider-side refcount, see below).  No halt polling: if a
 *      branch is still halting, the clock starts asynchronously,
 *      as in the X1E qcgcc pattern.  For the six UART clocks,
 *      enable (0->1) also sets CMD ROOT_EN (bit 1) of the UART's
 *      RCG and disable (1->0) clears it again; enabling a UART
 *      SRC ID directly just sets/clears that ROOT_EN bit.  AHB
 *      clocks have no RCG here and only toggle their vote bit.
 *   2. DUMMY enable for every other ID < 190: cd_enable is a silent
 *      no-op.  This is pragmatic, not correct: firmware (ABL) left
 *      system clocks running and Linux marks several GCC clocks
 *      "protected" in DT, so programming unknown branches could
 *      lock the SoC up.  A consumer of any other clock gets no
 *      error and possibly no clock; a later stage must replace
 *      dummies with per-clock branch data (offsets are in
 *      gcc-msm8998.c).
 *   3. Frequencies: for the 12 UART IDs (6 SRC + 6 gated, gated
 *      returns its SRC rate) get_frequency returns the rate last
 *      programmed by set_frequency, else the XO rate (19.2MHz
 *      default assumption, see attach()).  This matches how ABL
 *      leaves the console UART running (XO/div1, cf.
 *      kernel/qcuartdm.c header).  All other IDs return 0.
 *      set_frequency accepts only exact matches in the Linux UART
 *      table below (no ceil/floor search) and programs the real
 *      RCG2: M/N/D registers (MND entries only), CFG (source
 *      select, dual-edge MODE for M/N entries with m != n,
 *      pre-divider), then CMD UPDATE with a bounded poll of the
 *      UPDATE bit (EBUSY on timeout, rate not cached).  Only on
 *      success is the rate cached.  ASSUMPTIONS: the table is
 *      written for a nominal 19.2MHz XO (the P_XO entry) and for
 *      GPLL0_OUT_MAIN = 600MHz (every P_GPLL0_OUT_MAIN entry
 *      checks out against 600MHz, e.g. 3686400 = 600M*96/15625);
 *      GPLL0 itself is neither programmed nor read back here, it
 *      is assumed left running at 600MHz by firmware.  If the
 *      real XO/GPLL0 rates differ, the output scales with them
 *      while get_frequency still reports the nominal table rate.
 *      cmd_rcgr: 0x1a00c/0x1c00c/0x1e00c (BLSP1 UART1..3),
 *      0x2700c/0x2900c/0x2b00c (BLSP2 UART1..3).
 *   4. RESETS (USB subset only): reset_register() is called in
 *      attach() with qc8998gcc_reset(), a generic BCR
 *      read-modify-write of BIT(0) (set = assert, clear =
 *      deassert; Linux qcom_reset_ops with the reset map's
 *      default bit 0).  Only the seven USB-related BCRs in the
 *      table below are implemented; every other ID is a silent
 *      no-op, like the dummy clocks.  ID SPACE DEPENDS ON
 *      COMPATIBLE: upstream DTs ("qcom,gcc-msm8998") use
 *      dt-bindings IDs, but the stock taimen DT presents
 *      "qcom,gcc-8998-v2" with downstream IDs (msm-clocks-8998.h
 *      "GCC block resets"; verified against the stock pairs in
 *      research/c9-hw-data.md: ssusb reset <phandle 0x3e, 7>,
 *      qusb <0>, ssphy <8, 9>, ufshc <6>).  The spaces collide
 *      (upstream 7 = GCC_BLSP2_QUP2_BCR, not USB), so attach()
 *      picks the space from the compatible: "qcom,gcc-msm8998"
 *      -> upstream, anything else that matched -> downstream.
 *      A shim DT that rewrites reset cells to upstream IDs must
 *      also present the upstream compatible, or its USB resets
 *      (18, 69..) fall outside the downstream table and boot
 *      keeps relying on firmware state.  RISK: asserting a BCR
 *      sets BIT(0) on live firmware state.  Mitigation: the
 *      DWC3 wrapper (qcdwusb) only deasserts at attach, and
 *      deassert (clear BIT(0)) is idempotent on an
 *      already-deasserted BCR; the only in-tree assert caller
 *      is qcqusb2phy's power_on pulse (assert, 100us,
 *      deassert, before PHY init with clocks already on).
 *      Never assert a USB BCR while its block is live or
 *      before its clocks/power domain are up (Linux
 *      gdsc_enable deasserts resets only after power-up).
 *   5. GDSC POWER DOMAINS (stub): power_domain_register() is
 *      called in attach() (ofw_power.h API fits:
 *      pd_enable(cookie, cells, on) void) but
 *      qc8998gcc_pd_enable() is a no-op for every ID and never
 *      touches GDSCR.  Upstream IDs/regs (gcc_msm8998_gdscs,
 *      all VOTABLE): PCIE_0_GDSC 0 @0x6b004, UFS_GDSC 1
 *      @0x75004, USB_30_GDSC 2 @0xf004, LPASS_ADSP_GDSC 3
 *      @0x7d034, LPASS_CORE_GDSC 4 @0x7d038; the stock DT has
 *      no #power-domain-cells and no power-domains props, so
 *      on stock boot nothing calls this.  TODO real
 *      USB_30_GDSC: gdsc_init clears HW_CONTROL BIT(1) |
 *      SW_OVERRIDE BIT(2) and programs the EN_REST/EN_FEW/
 *      CLK_DIS wait fields in GDSCR 0xf004; gdsc_enable
 *      (PWRSTS_RET_ON, VOTABLE) clears SW_COLLAPSE BIT(0) and
 *      polls PWR_ON BIT(31); gdsc_disable is a no-op for
 *      RET_ON.  Until that lands, domains are assumed powered
 *      by firmware, same as the dummy clocks.  No parent
 *      selection either (cd_set_parent stays NULL); firmware
 *      deasserted the UART resets before boot (UART nodes
 *      carry no resets prop in stock or upstream DTs).
 *
 * Integration (lead, not done here -- this file only):
 *   sys/dev/fdt/files.fdt gains, qccpu-style (no `with' suffix;
 *   cfdriver name is qc8998gcc, distinct from upstream qcgcc so
 *   the X1E driver can coexist):
 *       device          qc8998gcc
 *       attach          qc8998gcc at fdt
 *       file            dev/fdt/qc8998gcc.c          qc8998gcc
 *   and the config needs `qc8998gcc* at fdt?' (GENERIC, and TAIMEN
 *   must not duplicate it when derived from GENERIC).
 *   Upstreaming later should fold this into qcgcc.c as a second
 *   compatible table instead of keeping a separate driver.
 */

#include <sys/param.h>
#include <sys/systm.h>
#include <sys/device.h>

#include <machine/bus.h>
#include <machine/cpu.h>
#include <machine/fdt.h>

#include <dev/ofw/openfirm.h>
#include <dev/ofw/ofw_clock.h>
#include <dev/ofw/ofw_power.h>
#include <dev/ofw/fdt.h>

/* Linux dt-bindings IDs (qcom,gcc-msm8998.h), see header comment. */
#define	QCGCC8998_NUM_CLKS		190	/* IDs 0..189 */
#define	QCGCC8998_XO_FREQ_DEFAULT	19200000
#define	QCGCC8998_MIN_SIZE		0x52008	/* covers vote reg 0x52004 */

/*
 * RCG2 layout from cmd_rcgr (Linux clk-rcg2.c): CMD +0x0, CFG +0x4,
 * M +0x8, N +0xc, D +0x10.  CMD bits: UPDATE 0, ROOT_EN 1,
 * ROOT_OFF 31 (status; never written here).  CFG bits: SRC_DIV
 * 0..4 (hid_width 5), SRC_SEL 8..10, MODE 12..13 (0=off/bypass,
 * 2=dual edge), HW_CLK_CTRL 20 (not used on msm8998, cleared).
 * UART RCGs use mnd_width 16, so M/N/D fields are 16 bits wide.
 */
#define	QCGCC8998_RCG_CMD_OFF		0x00
#define	QCGCC8998_RCG_CFG_OFF		0x04
#define	QCGCC8998_RCG_M_OFF		0x08
#define	QCGCC8998_RCG_N_OFF		0x0c
#define	QCGCC8998_RCG_D_OFF		0x10
#define	QCGCC8998_RCG_SIZE		0x14	/* through D register */
#define	QCGCC8998_CMD_UPDATE		(1U << 0)
#define	QCGCC8998_CMD_ROOT_EN		(1U << 1)
#define	QCGCC8998_CFG_SRC_DIV_MASK	(0x1fU << 0)
#define	QCGCC8998_CFG_SRC_SEL_MASK	(0x7U << 8)
#define	QCGCC8998_CFG_MODE_MASK		(0x3U << 12)
#define	QCGCC8998_CFG_MODE_DUAL_EDGE	(0x2U << 12)
#define	QCGCC8998_CFG_HW_CLK_CTRL	(1U << 20)
#define	QCGCC8998_MND_MASK		0xffffU
/* Source-select cfg values from gcc_parent_map_0 (UART entries). */
#define	QCGCC8998_SRC_XO		0
#define	QCGCC8998_SRC_GPLL0		1	/* P_GPLL0_OUT_MAIN */

/* Branch clocks with real enable: GCC register + enable bit. */
struct qc8998gcc_branch {
	uint32_t		 id;
	uint32_t		 reg;
	uint32_t		 bit;
};

static const struct qc8998gcc_branch qc8998gcc_branches[] = {
	/* GCC_BLSP1_UART1/2/3_APPS_CLK: enable=halt 0x1a004/1c004/1e004 */
	{ 51, 0x1a004, (1U << 0) },
	{ 52, 0x1c004, (1U << 0) },
	{ 53, 0x1e004, (1U << 0) },
	/* GCC_BLSP2_UART1/2/3_APPS_CLK: 0x27004/29004/2b004 */
	{ 68, 0x27004, (1U << 0) },
	{ 69, 0x29004, (1U << 0) },
	{ 70, 0x2b004, (1U << 0) },
	/* GCC_BLSP1_AHB_CLK / GCC_BLSP2_AHB_CLK: voted, reg 0x52004 */
	{ 37, 0x52004, (1U << 17) },
	{ 54, 0x52004, (1U << 15) },
	/* USB HS branches (C.13/A1 audit, all BIT(0), enable==halt reg):
	 * 71 CFG_NOC_USB3_AXI, 32 AGGRE1_USB3_AXI (both parented to the
	 * usb30 master RCG, root cmd 0xf014), 116 USB30_MASTER (+ROOT_EN
	 * 0xf014), 117 USB30_MOCK_UTMI (+ROOT_EN 0xf028), 118 SLEEP,
	 * 121 PHY_CFG_AHB2PHY, 170 RX1_USB2_CLKREF. */
	{ 71,  0x5018,  (1U << 0) },
	{ 32,  0x82024, (1U << 0) },
	{ 116, 0xf008,  (1U << 0) },
	{ 117, 0xf010,  (1U << 0) },
	{ 118, 0xf00c,  (1U << 0) },
	{ 121, 0x6a004, (1U << 0) },
	{ 170, 0x88014, (1U << 0) },
};
#define	QCGCC8998_NBRANCHES	(sizeof(qc8998gcc_branches) / \
				sizeof(qc8998gcc_branches[0]))

/*
 * USB-related BCRs: {upstream ID, downstream ID (-1 = none),
 * register}, BIT(0) is the reset bit in every row (Linux
 * qcom_reset_map entries carry no explicit bit, so bit 0;
 * downstream gcc_8998_resets likewise).  Registers are
 * identical in both ID spaces.
 *   GCC_USB_30_BCR            18 /  7   0x0f000  ssusb "core_reset"
 *   GCC_USB3_PHY_BCR          69 /  8   0x50020  ssphy "phy"
 *   GCC_USB3PHY_PHY_BCR       70 /  9   0x50024  ssphy "phy_phy"
 *   GCC_USB3_DP_PHY_BCR       71 /  -   0x50028  upstream only
 *   GCC_USB_PHY_CFG_AHB2PHY_BCR 74 / -  0x6a000  upstream only
 *   GCC_QUSB2PHY_PRIM_BCR     106 /  0  0x12000  qusb reset
 *   GCC_QUSB2PHY_SEC_BCR      107 /  1  0x12004  qusb sec phy
 * Upstream: qcom,gcc-msm8998.h IDs + gcc_msm8998_resets[] in
 * gcc-msm8998.c.  Downstream: msm-clocks-8998.h "GCC block
 * resets" IDs + gcc_8998_resets[] in downstream-gcc8998.c
 * (14 entries 0..13; no DP/cfg-ahb rows, hence -1 above).
 */
#define	QCGCC8998_BCR_BIT	(1U << 0)

struct qc8998gcc_reset {
	uint32_t		 upstream;
	int			 downstream;
	uint32_t		 reg;
};

static const struct qc8998gcc_reset qc8998gcc_resets[] = {
	{ 18,   7, 0x0f000 },	/* GCC_USB_30_BCR / USB_30_BCR */
	{ 69,   8, 0x50020 },	/* GCC_USB3_PHY_BCR / USB3_PHY_BCR */
	{ 70,   9, 0x50024 },	/* GCC_USB3PHY_PHY_BCR / USB3PHY_PHY_BCR */
	{ 71,  -1, 0x50028 },	/* GCC_USB3_DP_PHY_BCR (upstream only) */
	{ 74,  -1, 0x6a000 },	/* GCC_USB_PHY_CFG_AHB2PHY_BCR (upstream only) */
	{ 106,  0, 0x12000 },	/* GCC_QUSB2PHY_PRIM_BCR / QUSB2PHY_PRIM_BCR */
	{ 107,  1, 0x12004 },	/* GCC_QUSB2PHY_SEC_BCR / QUSB2PHY_SEC_BCR */
};
#define	QCGCC8998_NRESETS	(sizeof(qc8998gcc_resets) / \
				sizeof(qc8998gcc_resets[0]))

/*
 * cmd_rcgr per UART slot (BLSP1 UART1..3, BLSP2 UART1..3), from the
 * blsp*_uart*_apps_clk_src clk_rcg2 definitions in gcc-msm8998.c.
 * Each gated branch register above is cmd_rcgr - 8 (0x1a004 etc.).
 */
static const uint32_t qc8998gcc_uart_cmd_rcgr[6] = {
	0x1a00c, 0x1c00c, 0x1e00c, 0x2700c, 0x2900c, 0x2b00c,
};

/*
 * Linux ftbl_blsp1_uart1_apps_clk_src, shared by all six UART
 * sources in gcc-msm8998.c.  Fields are the register-ready form:
 * src is the CFG source-select value (gcc_parent_map_0), prediv is
 * the CFG SRC_DIV register value 2*h-1 for Linux's F(..., h, ...)
 * half-integer divider h (h=1 -> 1, h=5 -> 9, h=15 -> 29,
 * h=12.5 -> 24, h=10 -> 19, h=9.5 -> 18; rate factor is
 * 2/(prediv+1)), and m/n are the M/N counter values (n==0 means
 * M/N bypass: MODE=0, M/N/D registers untouched, as in Linux).
 * The table assumes XO=19.2MHz and GPLL0_OUT_MAIN=600MHz.
 */
struct qc8998gcc_uart_freq {
	uint32_t	 freq;
	uint32_t	 src;
	uint32_t	 prediv;
	uint32_t	 m;
	uint32_t	 n;
};

static const struct qc8998gcc_uart_freq qc8998gcc_uart_freqs[] = {
	{ 3686400,  QCGCC8998_SRC_GPLL0, 1,  96,   15625 },
	{ 7372800,  QCGCC8998_SRC_GPLL0, 1,  192,  15625 },
	{ 14745600, QCGCC8998_SRC_GPLL0, 1,  384,  15625 },
	{ 16000000, QCGCC8998_SRC_GPLL0, 9,  2,    15 },
	{ 19200000, QCGCC8998_SRC_XO,    1,  0,    0 },
	{ 24000000, QCGCC8998_SRC_GPLL0, 9,  1,    5 },
	{ 32000000, QCGCC8998_SRC_GPLL0, 1,  4,    75 },
	{ 40000000, QCGCC8998_SRC_GPLL0, 29, 0,    0 },
	{ 46400000, QCGCC8998_SRC_GPLL0, 1,  29,   375 },
	{ 48000000, QCGCC8998_SRC_GPLL0, 24, 0,    0 },
	{ 51200000, QCGCC8998_SRC_GPLL0, 1,  32,   375 },
	{ 56000000, QCGCC8998_SRC_GPLL0, 1,  7,    75 },
	{ 58982400, QCGCC8998_SRC_GPLL0, 1,  1536, 15625 },
	{ 60000000, QCGCC8998_SRC_GPLL0, 19, 0,    0 },
	{ 63157895, QCGCC8998_SRC_GPLL0, 18, 0,    0 },
};
#define	QCGCC8998_NUART_FREQS	(sizeof(qc8998gcc_uart_freqs) / \
				sizeof(qc8998gcc_uart_freqs[0]))

struct qc8998gcc_softc {
	struct device		 sc_dev;
	bus_space_tag_t		 sc_iot;
	bus_space_handle_t	 sc_ioh;
	bus_size_t		 sc_size;
	struct clock_device	 sc_cd;
	struct reset_device	 sc_rd;
	struct power_domain_device sc_pd;
	/* Reset ID space: 1 = downstream (stock), 0 = upstream. */
	int			 sc_downstream_resets;
	uint32_t		 sc_xo_freq;
	/* Requested rates per UART slot: BLSP1 U1..U3, BLSP2 U1..U3. */
	uint32_t		 sc_uart_freq[6];
	/* Provider-side enable refcount per qc8998gcc_branches[] row. */
	int			 sc_branch_count[16];
	/* Shared ROOT_EN refcount per UART slot (gated + SRC paths). */
	int			 sc_root_count[6];
	/* USB RCG ROOT_EN refcounts: [0]=master (71/32/116/163 @0xf014),
	 * [1]=mock UTMI (117/164 @0xf028). */
	int			 sc_usb_root_count[2];
};

#define	HREAD4(sc, reg)	(bus_space_read_4((sc)->sc_iot, (sc)->sc_ioh, (reg)))
#define	HWRITE4(sc, reg, val) \
	bus_space_write_4((sc)->sc_iot, (sc)->sc_ioh, (reg), (val))
#define	HSET4(sc, reg, bits) \
	HWRITE4((sc), (reg), HREAD4((sc), (reg)) | (bits))
#define	HCLR4(sc, reg, bits) \
	HWRITE4((sc), (reg), HREAD4((sc), (reg)) & ~(bits))

int	qc8998gcc_match(struct device *, void *, void *);
void	qc8998gcc_attach(struct device *, struct device *, void *);
uint32_t qc8998gcc_get_frequency(void *, uint32_t *);
int	qc8998gcc_set_frequency(void *, uint32_t *, uint32_t);
void	qc8998gcc_enable(void *, uint32_t *, int);
void	qc8998gcc_reset(void *, uint32_t *, int);
void	qc8998gcc_pd_enable(void *, uint32_t *, int);

const struct cfattach qc8998gcc_ca = {
	sizeof(struct qc8998gcc_softc), qc8998gcc_match, qc8998gcc_attach
};

struct cfdriver qc8998gcc_cd = {
	NULL, "qc8998gcc", DV_DULL
};

/*
 * Stock taimen DTs (ABL runtime, verified in research/c9-hw-data.md)
 * use hashed Android clock IDs, not upstream dt-bindings numbering:
 *   BLSP2 UART2 core 0x1e1965a3, iface 0x8f283c1d
 *   BLSP1 UART3 core 0xc3298bd7, iface 0x8caa5b4f
 * Translate those four to the upstream branch IDs above; every other
 * ID passes through unchanged (upstream DTs already use 0..189).
 */
static uint32_t
qc8998gcc_xlate(uint32_t id)
{
	switch (id) {
	case 0x1e1965a3U: return (69);	/* BLSP2_UART2_APPS_CLK (taimen console uartdm1) */
	case 0x8f283c1dU: return (54);	/* BLSP2_AHB_CLK */
	case 0xc3298bd7U: return (53);	/* BLSP1_UART3_APPS_CLK */
	case 0x8caa5b4fU: return (37);	/* BLSP1_AHB_CLK */
	/* Stock hashed USB IDs (MD5(clock-name)[:4]BE, C.13/A1): */
	case 0xb3b4e2cbU: return (116);	/* gcc_usb30_master_clk */
	case 0x9ea4c2d9U: return (71);	/* gcc_cfg_noc_usb3_axi_clk */
	case 0xc5c3fbe8U: return (32);	/* gcc_aggre1_usb3_axi_clk */
	case 0xa800b65aU: return (117);	/* gcc_usb30_mock_utmi_clk */
	case 0xd0b65c92U: return (118);	/* gcc_usb30_sleep_clk */
	case 0x53351d25U: return (170);	/* gcc_rx1_usb2_clkref_clk */
	case 0xd1231a0eU: return (121);	/* gcc_usb_phy_cfg_ahb2phy_clk */
	default: return (id);
	}
}

/*
 * Map a UART clock ID to its slot 0..5 (BLSP1 UART1..3, BLSP2
 * UART1..3), or -1.  SRC IDs 12,13,14 / 27,28,29 and gated IDs
 * 51,52,53 / 68,69,70 share a slot (and one RCG), so a rate set
 * on either name programs and is reported for both.
 */
static int
qc8998gcc_uart_slot(uint32_t id)
{
	if (id >= 12 && id <= 14)
		return ((int)id - 12);
	if (id >= 27 && id <= 29)
		return ((int)id - 27 + 3);
	if (id >= 51 && id <= 53)
		return ((int)id - 51);
	if (id >= 68 && id <= 70)
		return ((int)id - 68 + 3);
	return (-1);
}

/*
 * Latch a new CFG/M/N/D configuration into the RCG, mirroring
 * Linux update_config(): set CMD UPDATE (preserving ROOT_EN and
 * the ROOT_OFF status bit), then poll UPDATE until hardware
 * clears it, 1us x 500 at most.  Returns EBUSY on timeout, as
 * Linux's -EBUSY.
 */
static int
qc8998gcc_rcg_update(struct qc8998gcc_softc *sc, uint32_t cmd_rcgr)
{
	int count;

	HSET4(sc, cmd_rcgr + QCGCC8998_RCG_CMD_OFF, QCGCC8998_CMD_UPDATE);
	for (count = 500; count > 0; count--) {
		if ((HREAD4(sc, cmd_rcgr + QCGCC8998_RCG_CMD_OFF) &
		    QCGCC8998_CMD_UPDATE) == 0)
			return (0);
		DELAY(1);
	}
	printf(": UART RCG at %#x did not update its configuration\n",
	    cmd_rcgr);
	return (EBUSY);
}

/*
 * Program one UART source RCG from a table entry, mirroring Linux
 * __clk_rcg2_configure_mnd() + clk_rcg2_configure():
 *   - M/N/D entries (n != 0): M=m, N=~(n-m), D=~clamp(n, m, 2*(n-m)),
 *     all masked to 16 bits (mnd_width=16);
 *   - CFG: source select, pre-divider, dual-edge MODE when an
 *     M/N entry has m != n (MODE=0 bypass otherwise), HW_CLK_CTRL
 *     cleared; unrelated CFG bits preserved;
 *   - CMD UPDATE via qc8998gcc_rcg_update().
 * The caller has already matched freq exactly against the table.
 */
static int
qc8998gcc_program_uart(struct qc8998gcc_softc *sc, int slot,
    const struct qc8998gcc_uart_freq *entry)
{
	uint32_t cmd_rcgr = qc8998gcc_uart_cmd_rcgr[slot];
	uint32_t cfg, d_val, tmp;

	if (cmd_rcgr + QCGCC8998_RCG_SIZE > sc->sc_size)
		return (EINVAL);

	if (entry->n != 0) {
		HWRITE4(sc, cmd_rcgr + QCGCC8998_RCG_M_OFF,
		    (HREAD4(sc, cmd_rcgr + QCGCC8998_RCG_M_OFF) &
		    ~QCGCC8998_MND_MASK) | (entry->m & QCGCC8998_MND_MASK));
		HWRITE4(sc, cmd_rcgr + QCGCC8998_RCG_N_OFF,
		    (HREAD4(sc, cmd_rcgr + QCGCC8998_RCG_N_OFF) &
		    ~QCGCC8998_MND_MASK) |
		    (~(entry->n - entry->m) & QCGCC8998_MND_MASK));
		d_val = entry->n;
		tmp = (entry->n - entry->m) * 2;
		if (d_val > tmp)
			d_val = tmp;
		if (d_val < entry->m)
			d_val = entry->m;
		HWRITE4(sc, cmd_rcgr + QCGCC8998_RCG_D_OFF,
		    (HREAD4(sc, cmd_rcgr + QCGCC8998_RCG_D_OFF) &
		    ~QCGCC8998_MND_MASK) | (~d_val & QCGCC8998_MND_MASK));
	}

	cfg = HREAD4(sc, cmd_rcgr + QCGCC8998_RCG_CFG_OFF);
	cfg &= ~(QCGCC8998_CFG_SRC_DIV_MASK | QCGCC8998_CFG_SRC_SEL_MASK |
	    QCGCC8998_CFG_MODE_MASK | QCGCC8998_CFG_HW_CLK_CTRL);
	cfg |= (entry->prediv & QCGCC8998_CFG_SRC_DIV_MASK) |
	    ((entry->src << 8) & QCGCC8998_CFG_SRC_SEL_MASK);
	if (entry->n != 0 && entry->m != entry->n)
		cfg |= QCGCC8998_CFG_MODE_DUAL_EDGE;
	HWRITE4(sc, cmd_rcgr + QCGCC8998_RCG_CFG_OFF, cfg);

	return (qc8998gcc_rcg_update(sc, cmd_rcgr));
}

int
qc8998gcc_match(struct device *parent, void *match, void *aux)
{
	struct fdt_attach_args *faa = aux;

	/* Upstream Linux and stock Android (taimen) spellings. */
	return (OF_is_compatible(faa->fa_node, "qcom,gcc-msm8998") ||
	    OF_is_compatible(faa->fa_node, "qcom,gcc-8998-v2"));
}

void
qc8998gcc_attach(struct device *parent, struct device *self, void *aux)
{
	struct qc8998gcc_softc *sc = (struct qc8998gcc_softc *)self;
	struct fdt_attach_args *faa = aux;
	uint32_t cells;
	int i;

	if (faa->fa_nreg < 1) {
		printf(": no registers\n");
		return;
	}
	cells = OF_getpropint(faa->fa_node, "#clock-cells", 0);
	if (cells != 1) {
		printf(": #clock-cells=%u, expected 1\n", cells);
		return;
	}
	if (faa->fa_reg[0].size < QCGCC8998_MIN_SIZE) {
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
	 * XO rate seed for the UART defaults: ask the "xo" input
	 * (xo_board fixed-clock on Android DTs, rpmcc upstream;
	 * ofw_clock resolves both).  If the parent provider is not
	 * registered yet rpmcc returns 0 here; fall back to the
	 * MSM8998 XO rate, which is also what firmware assumed.
	 * XO itself is not provided by this driver (no binding ID).
	 */
	sc->sc_xo_freq = clock_get_frequency(faa->fa_node, "xo");
	if (sc->sc_xo_freq == 0)
		sc->sc_xo_freq = QCGCC8998_XO_FREQ_DEFAULT;
	for (i = 0; i < 6; i++)
		sc->sc_uart_freq[i] = 0;

	/*
	 * Reset ID space follows the compatible (header note 4):
	 * stock "qcom,gcc-8998-v2" DTs use downstream IDs,
	 * upstream "qcom,gcc-msm8998" uses dt-bindings IDs.
	 * match() guarantees one of the two spellings matched.
	 */
	sc->sc_downstream_resets =
	    !OF_is_compatible(faa->fa_node, "qcom,gcc-msm8998");

	printf("\n");

	sc->sc_cd.cd_node = faa->fa_node;
	sc->sc_cd.cd_cookie = sc;
	sc->sc_cd.cd_get_frequency = qc8998gcc_get_frequency;
	sc->sc_cd.cd_set_frequency = qc8998gcc_set_frequency;
	sc->sc_cd.cd_enable = qc8998gcc_enable;
	clock_register(&sc->sc_cd);

	sc->sc_rd.rd_node = faa->fa_node;
	sc->sc_rd.rd_cookie = sc;
	sc->sc_rd.rd_reset = qc8998gcc_reset;
	reset_register(&sc->sc_rd);

	/* GDSC stub: registered, but the callback is a no-op
	 * (header note 5).  Both register() calls silently skip
	 * registration when the node has no phandle. */
	sc->sc_pd.pd_node = faa->fa_node;
	sc->sc_pd.pd_cookie = sc;
	sc->sc_pd.pd_enable = qc8998gcc_pd_enable;
	power_domain_register(&sc->sc_pd);
}

uint32_t
qc8998gcc_get_frequency(void *cookie, uint32_t *cells)
{
	struct qc8998gcc_softc *sc = cookie;
	uint32_t id = qc8998gcc_xlate(cells[0]);
	int slot;

	if (id >= QCGCC8998_NUM_CLKS)
		return (0);
	slot = qc8998gcc_uart_slot(id);
	if (slot < 0)
		return (0);	/* dummy clocks: no honest rate */
	if (sc->sc_uart_freq[slot] != 0)
		return (sc->sc_uart_freq[slot]);
	return (sc->sc_xo_freq);
}

int
qc8998gcc_set_frequency(void *cookie, uint32_t *cells, uint32_t freq)
{
	struct qc8998gcc_softc *sc = cookie;
	uint32_t id = qc8998gcc_xlate(cells[0]);
	int slot, ret;
	uint32_t i;

	if (id >= QCGCC8998_NUM_CLKS)
		return (EINVAL);
	slot = qc8998gcc_uart_slot(id);
	if (slot < 0)
		return (EINVAL);
	for (i = 0; i < QCGCC8998_NUART_FREQS; i++) {
		if (qc8998gcc_uart_freqs[i].freq == freq) {
			/*
			 * Program the real divider/M/N and SRC_SEL
			 * (see header scope note 3 for the nominal
			 * 19.2MHz XO / 600MHz GPLL0 assumptions); only
			 * cache the rate once hardware accepted it.
			 */
			ret = qc8998gcc_program_uart(sc, slot,
			    &qc8998gcc_uart_freqs[i]);
			if (ret != 0)
				return (ret);
			sc->sc_uart_freq[slot] = freq;
			return (0);
		}
	}
	return (EINVAL);
}

void
qc8998gcc_enable(void *cookie, uint32_t *cells, int on)
{
	struct qc8998gcc_softc *sc = cookie;
	uint32_t id = qc8998gcc_xlate(cells[0]);
	uint32_t i, cmd_rcgr, usb_cmd = 0;
	int slot, usb_root = -1;

	if (id >= QCGCC8998_NUM_CLKS)
		return;
	slot = qc8998gcc_uart_slot(id);
	if (id == 71 || id == 32 || id == 116) {
		usb_root = 0;	/* shared usb30 master RCG */
		usb_cmd = 0xf014;
	} else if (id == 117) {
		usb_root = 1;	/* mock UTMI RCG */
		usb_cmd = 0xf028;
	}
	for (i = 0; i < QCGCC8998_NBRANCHES; i++) {
		if (qc8998gcc_branches[i].id != id)
			continue;
		if (qc8998gcc_branches[i].reg + 4 > sc->sc_size)
			return;	/* window checked in attach; be safe */
		/*
		 * ofw_clock has no refcounting (one consumer's
		 * disable would clear a clock another still uses,
		 * e.g. shared BLSP AHB), so count here: program the
		 * bit on the 0->1 transition, clear it at 1->0; a
		 * bare disable still clears a firmware-left-on bit.
		 * UART gated clocks additionally toggle ROOT_EN in
		 * their RCG's CMD register on the same transitions
		 * (set before the branch bit, cleared after it);
		 * AHB votes have no RCG and toggle only the vote bit.
		 */
		cmd_rcgr = (slot >= 0) ? qc8998gcc_uart_cmd_rcgr[slot] : 0;
		if (on) {
			if (sc->sc_branch_count[i] == 0) {
				HSET4(sc, qc8998gcc_branches[i].reg,
				    qc8998gcc_branches[i].bit);
				if (slot >= 0 && sc->sc_root_count[slot] == 0 &&
				    cmd_rcgr + 4 <= sc->sc_size)
					HSET4(sc, cmd_rcgr +
					    QCGCC8998_RCG_CMD_OFF,
					    QCGCC8998_CMD_ROOT_EN);
			}
			sc->sc_branch_count[i]++;
			if (usb_root >= 0) {
				if (sc->sc_usb_root_count[usb_root] == 0 &&
				    usb_cmd + 4 <= sc->sc_size)
					HSET4(sc, usb_cmd,
					    QCGCC8998_CMD_ROOT_EN);
				sc->sc_usb_root_count[usb_root]++;
			}
			if (slot >= 0)
				sc->sc_root_count[slot]++;
		} else {
			if (sc->sc_branch_count[i] > 0)
				sc->sc_branch_count[i]--;
			if (sc->sc_branch_count[i] == 0) {
				HCLR4(sc, qc8998gcc_branches[i].reg,
				    qc8998gcc_branches[i].bit);
				if (slot >= 0) {
					if (sc->sc_root_count[slot] > 0)
						sc->sc_root_count[slot]--;
					if (sc->sc_root_count[slot] == 0 &&
					    cmd_rcgr + 4 <= sc->sc_size)
						HCLR4(sc, cmd_rcgr +
						    QCGCC8998_RCG_CMD_OFF,
						    QCGCC8998_CMD_ROOT_EN);
				}
				if (usb_root >= 0) {
					if (sc->sc_usb_root_count[usb_root] > 0)
						sc->sc_usb_root_count[usb_root]--;
					if (sc->sc_usb_root_count[usb_root] == 0 &&
					    usb_cmd + 4 <= sc->sc_size)
						HCLR4(sc, usb_cmd,
						    QCGCC8998_CMD_ROOT_EN);
				}
			}
		}
		return;
	}
	/* USB master/mock SRC IDs: ROOT_EN only (shared refcount). */
	if (id == 163 || id == 164) {
		int ridx = (id == 163) ? 0 : 1;
		uint32_t c = ridx ? 0xf028 : 0xf014;
		if (c + 4 > sc->sc_size)
			return;
		if (on) {
			if (sc->sc_usb_root_count[ridx] == 0)
				HSET4(sc, c, QCGCC8998_CMD_ROOT_EN);
			sc->sc_usb_root_count[ridx]++;
		} else {
			if (sc->sc_usb_root_count[ridx] > 0)
				sc->sc_usb_root_count[ridx]--;
			if (sc->sc_usb_root_count[ridx] == 0)
				HCLR4(sc, c, QCGCC8998_CMD_ROOT_EN);
		}
		return;
	}
	/*
	 * UART SRC IDs (12..14, 27..29) have no branch register of
	 * their own: enabling one just force-enables its RCG root.
	 * The gated branch remains authoritative for the clock
	 * itself; ROOT_EN is not refcounted against it.
	 */
	if (slot >= 0) {
		cmd_rcgr = qc8998gcc_uart_cmd_rcgr[slot];
		if (cmd_rcgr + 4 > sc->sc_size)
			return;
		if (on) {
			if (sc->sc_root_count[slot] == 0)
				HSET4(sc, cmd_rcgr + QCGCC8998_RCG_CMD_OFF,
				    QCGCC8998_CMD_ROOT_EN);
			sc->sc_root_count[slot]++;
		} else {
			if (sc->sc_root_count[slot] > 0)
				sc->sc_root_count[slot]--;
			if (sc->sc_root_count[slot] == 0)
				HCLR4(sc, cmd_rcgr + QCGCC8998_RCG_CMD_OFF,
				    QCGCC8998_CMD_ROOT_EN);
		}
		return;
	}
	/* All other IDs < NUM_CLKS: dummy-enabled no-op. */
}

/*
 * Reset provider callback (ofw_clock reset_device): cells[0]
 * is the reset ID in the flavor selected at attach (header
 * note 4).  Assert sets the BCR BIT(0), deassert clears it;
 * no delay here -- consumers that pulse a reset time the
 * assert/deassert pair themselves (qcqusb2phy does 100us).
 * IDs outside qc8998gcc_resets[] are a silent no-op.
 */
void
qc8998gcc_reset(void *cookie, uint32_t *cells, int assert)
{
	struct qc8998gcc_softc *sc = cookie;
	uint32_t id, i;

	if (cells == NULL)
		return;
	id = cells[0];
	for (i = 0; i < QCGCC8998_NRESETS; i++) {
		if (sc->sc_downstream_resets) {
			if (qc8998gcc_resets[i].downstream < 0 ||
			    (uint32_t)qc8998gcc_resets[i].downstream != id)
				continue;
		} else if (qc8998gcc_resets[i].upstream != id)
			continue;
		if (qc8998gcc_resets[i].reg + 4 > sc->sc_size)
			return;	/* window checked in attach; be safe */
		if (assert)
			HSET4(sc, qc8998gcc_resets[i].reg,
			    QCGCC8998_BCR_BIT);
		else
			HCLR4(sc, qc8998gcc_resets[i].reg,
			    QCGCC8998_BCR_BIT);
		return;
	}
	/* Every other ID: dummy no-op (see header note 4). */
}

/*
 * GDSC power-domain provider callback: registered so an
 * upstream DT consumer's power_domain_enable() (e.g. the
 * DWC3 wrapper's <&gcc USB_30_GDSC>) resolves to this
 * provider, but deliberately a no-op -- GDSCR is never
 * touched and domains stay in their firmware state (header
 * note 5 has the real USB_30_GDSC sequence as TODO).
 * cells[0] is the GDSC ID (USB_30_GDSC = 2); both enable
 * and disable are no-ops until then.
 */
void
qc8998gcc_pd_enable(void *cookie, uint32_t *cells, int on)
{
	(void)cookie;
	(void)cells;
	(void)on;
}
