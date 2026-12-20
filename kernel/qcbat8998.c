/*
 * Copyright (c) 2026 TODO <TODO@openbsd.org>
 *
 * Permission to use, copy, modify, and distribute this software for any
 * purpose with or without fee is hereby granted, provided that the above
 * copyright notice and this permission notice appear in all copies.
 *
 * THE SOFTWARE IS PROVIDED "AS IS" AND THE AUTHOR DISCLAIMS ALL WARRANTIES
 * WITH REGARD TO THIS SOFTWARE INCLUDING ALL IMPLIED WARRANTIES OF
 * MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE DISCLAIMED.
 *
 * NOTE: contributor name/address above is a placeholder (same ISC
 * text as kernel/qcuartdm.c).  Replace before upstream submission.
 */

/*
 * Qualcomm PMI8998 charger + fuel-gauge (FG), SPMI child, probe-only v0.
 *
 * Why this exists: the PMI8998 (SPMI slave id 2 on taimen) carries the
 * SMB2 switch-mode charger and the FG in hardware, left running by
 * ABL/Android firmware at handoff.  OpenBSD 8.0 has no driver for
 * either function (sys/dev/fdt has qcspmi/qcpmic/qcpmicgpio/qcpon only;
 * see research/upstream-openbsd.md).  v0 attaches to both register
 * blocks and prints a read-only dump (charger state, battery
 * voltage/current/temperature, JEITA status/thresholds, SOC) so the
 * values ABL left programmed can be validated on hardware before any
 * control is implemented.  There is deliberately NO SPMI write in
 * this file (grep for it: none) -- no charging enable, no current or
 * voltage programming, no JEITA enforcement, no FG algorithm control.
 * Firmware state is observed, never touched.
 *
 * Compatibles matched (one driver, two kinds, distinguished at attach):
 *
 *   charger "qcom,pmi8998-charger"
 *     Upstream Linux arch/arm64/boot/dts/qcom/pmi8998.dtsi (master):
 *     charger@1000, reg <0x1000>, status "disabled", bound by Linux
 *     drivers/power/supply/qcom_smbx.c (of_match_table entry
 *     "qcom,pmi8998-charger").  Register offsets/bits below follow
 *     qcom_smbx.c (BATTERY_CHARGER_STATUS_1/2, POWER_PATH_STATUS,
 *     APSD_STATUS/RESULT, ICL_STATUS, *_CURRENT_CFG, FLOAT_VOLTAGE_CFG)
 *     and were cross-checked against Android smb-reg.h, which uses
 *     the same hardware bases (CHGR 0x1000, USBIN 0x1300, MISC 0x1600).
 *   charger "qcom,qpnp-smb2"
 *     Factory taimen/Android spelling.  Verified in the shipped base
 *     DTB decompiled on this host (/tmp/opencode/c9-hw/base.dts,
 *     qpnp-smb2 node under qcom,pmi8998@2, subnodes qcom,chgr@1000,
 *     qcom,otg@1100, qcom,bat-if@1200, qcom,usb-chgpth@1300,
 *     qcom,dc-chgpth@1400, qcom,chgr-misc@1600) -- the same tree
 *     research/taimen-dtb.md sec.6/7f summarises (battery/charger/FG
 *     prop sets, DTBO frags 7-11 and 115).  NOTE on the task pointer:
 *     research/c9-hw-data.md sec.6 explicitly puts SPMI/PMIC out of
 *     scope and contains NO charger/FG compatibles; verification was
 *     therefore done against taimen-dtb.md plus the factory DTB
 *     decompilation above, not c9-hw-data.md.  Same silicon, same
 *     registers as "qcom,pmi8998-charger"; only the DT shape differs
 *     (no "reg" on the charger node itself, bases on subnodes).
 *   fg "qcom,pmi8998-fg"
 *     Downstream msm8998-mainline fuel-gauge driver qcom_fg.c, per
 *     research/linux-references.md and docs/driver-matrix.md.
 *     HONEST GAP: qcom_fg.c itself could not be fetched for this
 *     file (404 for drivers/power/supply/qcom_fg.c and .../qcom/qcom_fg.c
 *     on branch taimen/stable of msm8998-mainline/linux and of
 *     calebccff/linux-wahoo, tried 2026-12-20).  Its compatible string
 *     and register bases are therefore [VERIFY] items; when the source
 *     is reachable, confirm the FG base registers and the PM8998-family
 *     VBATT/IBATT byte order (see v0 scope) against it.
 *   fg "qcom,fg-gen3"
 *     Factory taimen/Android spelling, verified in the same base DTB
 *     decompilation (qpnp,fg node, subnodes qcom,fg-batt-soc@4000,
 *     qcom,fg-batt-info@4100, qcom,fg-memif@4400).  Register map and
 *     conversions below follow Android drivers/power/supply/qcom/
 *     qpnp-fg-gen3.c + fg-reg.h (BATT_INFO VBATT/IBATT/BATT_TEMP,
 *     JEITA threshold registers, fg_get_battery_voltage/current/temp),
 *     which is the downstream driver for this exact DT.  No Linux
 *     code is copied; offsets/scales are hardware facts.
 *
 * JEITA / battery data (factory DTBO entry 12, frag 8 on the FG node
 * and frag 2 /soc/qcom,battery-data; flagged in research/taimen-dtb.md
 * sec.7f, values verified in decompiled dtbo12.dts):
 *   qcom,fg-jeita-thresholds = <0 20 45 55> (degC, order too-cold,
 *     cold, warm/hot-soft, hot/hard per qpnp-fg-gen3.c JEITA_* enum),
 *   qcom,fg-jeita-hyst-temp = <2>, qcom,fg-cutoff-voltage = <3400>,
 *   qcom,fg-empty-voltage = <2650> (mV).
 *   Battery profiles: lge_blt35_tocad_3620mah (batt-id 56 kohm) and
 *   lge_blt35_lgc_3620mah (batt-id 20 kohm), both max-voltage-uv
 *   4400000, fastchg 500 mA, fg-cc-cv-threshold 4390 mV, beta 4150
 *   (identical to Android arch/arm64/boot/dts/lge/lge_blt35_*.dtsi;
 *   research/linux-references.md).  If the thresholds prop is absent
 *   the Android driver defaults <0 5 45 50> apply and are used here
 *   for the printed zone classification only.  Hardware JEITA
 *   threshold registers (BATT_INFO +0x62..0x65) encode
 *   (threshold_C + 30) * 2 (0.5 degC steps, -30 degC base); v0 decodes
 *   and prints them so DT intent can be compared with what ABL
 *   actually programmed [UNKNOWN until hardware dump].
 *
 * v0 scope -- read before relying on this:
 *   1. Read-only attach dump only.  No interrupts are established
 *      (DT interrupt lists are ignored), no sensordev/power-supply
 *      registration, no periodic polling.  A failed register read is
 *      printed with its error and aborts the rest of that block's dump
 *      (the other device instance, if any, is unaffected).
 *   2. Register bases come from DT where the DT shape carries them
 *      (node "reg" -- upstream charger form; or a child subnode whose
 *      first reg cell equals the expected peripheral base -- factory
 *      form).  If neither is present the documented hardware bases
 *      (charger 0x1000, FG soc 0x4000/info 0x4100) are used and the
 *      dump says "(fallback)".  "status" is not filtered: qcpmic's
 *      child enumeration does not check it either, the upstream
 *      charger node is status="disabled", and a read-only probe is
 *      harmless; the status string is printed when present.
 *   3. FG temperature is the raw conversion only (11-bit value,
 *      DIV_ROUND_CLOSEST(/4) to Kelvin, then deci-degC).  The DT also
 *      carries qcom,fg-batt-temp-compensation with fg-temp-info /
 *      fg-temp-comp-factor tables (DTBO frag 8) that Android applies
 *      in calc_tuned_temp(); v0 does not, so the printed temperature
 *      can differ from Android's tuned value by a few degrees.  TODO v1.
 *   4. VBATT/IBATT byte order assumes the normal little-endian order
 *      (buf[1]<<8|buf[0]).  Android has a PMI8998-v1 erratum workaround
 *      (PMI8998_V1_REV_WA) that swaps the bytes on affected revisions;
 *      v0 does not apply it.  If the printed voltage/current are
 *      implausible but byte-swapped values are not, that is the first
 *      thing to revisit.  The revid check itself needs SRAM/revid
 *      plumbing -- TODO v1.
 *   5. SOC is the FG monotonic shadow pair (soc+0x09/0x0a) read once;
 *      Android retries until both bytes match.  v0 prints both bytes
 *      and whether they matched.
 *   6. Reachability: this driver attaches under qcpmic (SPMI child of
 *      the pmi8998@2 node, sid 2), so it needs qcspmi + qcpmic working
 *      first (research: qcspmi v5 layout and qcpmic PMIC_TYPE gate are
 *      still hardware-unvalidated).  If qcpmic bails on PMIC_TYPE, no
 *      child -- including this one -- ever probes.  That is inherited,
 *      not something v0 can fix.
 *
 * Integration (lead, not done here -- this file only):
 *   sys/dev/fdt/files.fdt gains, next to qcpmicgpio/qcpon:
 *       device          qcbat8998
 *       attach          qcbat8998 at spmi
 *       file            dev/fdt/qcbat8998.c          qcbat8998
 *   and the config needs `qcbat8998* at qcpmic?' (GENERIC/TAIMEN;
 *   parent is the qcpmic device, bus is the spmi pseudo-bus, exactly
 *   like qcpmicgpio/qcpon/qcrtc).
 */

#include <sys/param.h>
#include <sys/systm.h>
#include <sys/device.h>

#include <machine/bus.h>
#include <machine/fdt.h>

#include <dev/fdt/spmivar.h>

#include <dev/ofw/openfirm.h>
#include <dev/ofw/fdt.h>

enum qcbat8998_kind {
	QCBAT8998_CHARGER = 0,
	QCBAT8998_FG
};

/* Charger (SMB2, base = CHGR peripheral; USBIN = base+0x300,
 * MISC = base+0x600: Android smb-reg.h / upstream qcom_smbx.c). */
#define	SMB2_CHGR_STATUS_1	0x06	/* state [2:0], step-chg [5:3] */
#define	SMB2_CHGR_STATUS_2	0x07	/* bat-ov b5, temp-status [3:0] */
#define	SMB2_CHGR_STATUS_4	0x0a	/* post-JEITA charge current */
#define	SMB2_CHGR_STATUS_7	0x0d	/* phase enables [7:4], temp ADC [3:0] */
#define	SMB2_CHARGING_ENABLE_CMD 0x42	/* bit 0 (read-only here) */
#define	SMB2_PRE_CHARGE_CURRENT	0x60	/* bits [5:0] */
#define	SMB2_FAST_CHARGE_CURRENT 0x61	/* bits [7:0] */
#define	SMB2_FLOAT_VOLTAGE_CFG	0x70	/* bits [7:0] */
#define	SMB2_USBIN_BASE_OFF	0x300
#define	SMB2_APSD_STATUS	0x07	/* + USBIN base; done = bit 0 */
#define	SMB2_APSD_RESULT	0x08	/* + USBIN base; type mask 0x7f */
#define	SMB2_USBIN_ILIMIT_CFG	0x70	/* + USBIN base */
#define	SMB2_MISC_BASE_OFF	0x600
#define	SMB2_ICL_STATUS		0x07	/* + MISC base */
#define	SMB2_POWER_PATH_STATUS	0x0b	/* + MISC base; usbin b4, valid b0 */

/* Current settings are in 1/40 A units (25000 uA per LSB). */
#define	SMB2_CURRENT_SCALE_UA	25000
/* Float voltage: 3487500 uV + sel * 7500 uV (upstream qcom_smbx.c). */
#define	SMB2_FLOAT_VOLTAGE_MIN_UV 3487500
#define	SMB2_FLOAT_VOLTAGE_STEP_UV 7500

/* FG (bases = BATT_SOC / BATT_INFO peripherals; Android fg-reg.h). */
#define	FG_SOC_ALG_STS		0x06
#define	FG_SOC_MONOTONIC_LO	0x09	/* shadow pair with +0x0a */
#define	FG_SOC_MONOTONIC_HI	0x0a
#define	FG_INFO_TEMP_STS	0x06
#define	FG_INFO_SYS_BATT	0x07
#define	FG_INFO_FG_STS		0x09
#define	FG_INFO_TEMP_LSB	0x50	/* 11-bit, MSB mask 0x07 */
#define	FG_INFO_JEITA_TOO_COLD	0x62
#define	FG_INFO_JEITA_COLD	0x63
#define	FG_INFO_JEITA_HOT	0x64
#define	FG_INFO_JEITA_TOO_HOT	0x65
#define	FG_INFO_VBATT_LSB	0xa0	/* 16-bit LE (see v0 scope 4) */
#define	FG_INFO_IBATT_LSB	0xa2	/* signed 16-bit LE */

/* JEITA threshold register encoding: (degC + 30) * 2. */
#define	FG_JEITA_REG_TO_C(raw)	(((int)(raw) / 2) - 30)

struct qcbat8998_softc {
	struct device		sc_dev;
	int			sc_node;
	spmi_tag_t		sc_tag;
	uint8_t			sc_sid;
	enum qcbat8998_kind	sc_kind;
	uint16_t		sc_chgr_base;	/* charger kind */
	uint16_t		sc_soc_base;	/* fg kind */
	uint16_t		sc_info_base;	/* fg kind */
	int32_t			sc_jeita_thr[4]; /* too-cold,cold,warm,hot degC */
};

int	qcbat8998_match(struct device *, void *, void *);
void	qcbat8998_attach(struct device *, struct device *, void *);

const struct cfattach qcbat8998_ca = {
	sizeof(struct qcbat8998_softc), qcbat8998_match, qcbat8998_attach
};

struct cfdriver qcbat8998_cd = {
	NULL, "qcbat8998", DV_DULL
};

/* Read one byte.  Returns 0 on success. */
static int
qcbat8998_read8(struct qcbat8998_softc *sc, uint16_t addr, uint8_t *val)
{
	return (spmi_cmd_read(sc->sc_tag, sc->sc_sid, SPMI_CMD_EXT_READL,
	    addr, val, sizeof(*val)));
}

/* Read a 16-bit little-endian (LSB register first) value. */
static int
qcbat8998_read16le(struct qcbat8998_softc *sc, uint16_t addr, uint16_t *val)
{
	uint8_t buf[2];
	int error;

	error = spmi_cmd_read(sc->sc_tag, sc->sc_sid, SPMI_CMD_EXT_READL,
	    addr, buf, sizeof(buf));
	if (error)
		return (error);
	*val = ((uint16_t)buf[1] << 8) | buf[0];
	return (0);
}

/*
 * First reg cell of a DT node, or 0 if the node has no "reg" prop.
 * (Factory charger/FG container nodes carry none; upstream forms do.)
 */
static uint32_t
qcbat8998_node_reg(int node)
{
	uint32_t reg[2];

	if (OF_getpropintarray(node, "reg", reg, sizeof(reg)) < 4)
		return (0);
	return (reg[0]);
}

/*
 * Peripheral base for `want`: a direct child's first reg cell equal
 * to `want` (factory subnode form), else the node's own reg cell
 * (upstream form), else `fallback` (documented hardware base).
 * *from_dt is set when the value came from DT.
 */
static uint16_t
qcbat8998_find_base(int node, uint32_t want, uint16_t fallback, int *from_dt)
{
	int child;
	uint32_t reg;

	for (child = OF_child(node); child; child = OF_peer(child)) {
		if (qcbat8998_node_reg(child) == want) {
			*from_dt = 1;
			return ((uint16_t)want);
		}
	}
	reg = qcbat8998_node_reg(node);
	if (reg != 0) {
		*from_dt = 1;
		return ((uint16_t)reg);
	}
	*from_dt = 0;
	return (fallback);
}

static const char * const qcbat8998_chgr_states[] = {
	"trickle", "pre-charge", "fast-charge", "fullon",
	"taper", "terminate", "inhibit", "disable"
};

static void
qcbat8998_dump_charger(struct qcbat8998_softc *sc)
{
	uint8_t st1, st2, st4, st7, en, pre, fast, floatsel;
	uint8_t apsd_sts, apsd_res, ilim_cfg, icl_sts, ppath;
	uint32_t uv, ma;
	int error;

#define	READ_CHGR(reg, dst, name) do {					\
	error = qcbat8998_read8(sc, (sc)->sc_chgr_base + (reg), &(dst));	\
	if (error) {							\
		printf("%s: %s=err(%d)\n", (sc)->sc_dev.dv_xname,	\
		    (name), error);					\
		return;							\
	}								\
} while (0)

	/* Core charger state. */
	READ_CHGR(SMB2_CHGR_STATUS_1, st1, "status1");
	READ_CHGR(SMB2_CHGR_STATUS_2, st2, "status2");
	printf("%s: charger state=%s step-chg=%u cc-soft-term=%u "
	    "bvr-ramp=%u | bat-ov=%u term-missing=%u sft-expire=%u "
	    "input-limited=%u bat-temp-status=0x%x "
	    "(hot-sl=%u cold-sl=%u too-hot=%u too-cold=%u)\n",
	    sc->sc_dev.dv_xname,
	    qcbat8998_chgr_states[st1 & 0x07], (st1 >> 3) & 0x07,
	    !!(st1 & (1 << 6)), !!(st1 & (1 << 7)),
	    !!(st2 & (1 << 5)), !!(st2 & (1 << 4)), !!(st2 & (1 << 6)),
	    !!(st2 & (1 << 7)), st2 & 0x0f,
	    !!(st2 & (1 << 3)), !!(st2 & (1 << 2)),
	    !!(st2 & (1 << 1)), !!(st2 & (1 << 0)));

	READ_CHGR(SMB2_CHGR_STATUS_7, st7, "status7");
	READ_CHGR(SMB2_CHARGING_ENABLE_CMD, en, "charging-enable-cmd");
	printf("%s: phases trickle=%u pre=%u fast=%u fullon=%u "
	    "temp-adc(too-cold=%u too-hot=%u hot-sl=%u cold-sl=%u) "
	    "charging-enable-cmd=%u\n",
	    sc->sc_dev.dv_xname,
	    !!(st7 & (1 << 7)), !!(st7 & (1 << 6)),
	    !!(st7 & (1 << 5)), !!(st7 & (1 << 4)),
	    !!(st7 & (1 << 3)), !!(st7 & (1 << 2)),
	    !!(st7 & (1 << 1)), !!(st7 & (1 << 0)), en & 1);

	/* Programmed currents/voltages (read back, never written). */
	READ_CHGR(SMB2_PRE_CHARGE_CURRENT, pre, "pre-charge-current");
	READ_CHGR(SMB2_FAST_CHARGE_CURRENT, fast, "fast-charge-current");
	READ_CHGR(SMB2_FLOAT_VOLTAGE_CFG, floatsel, "float-voltage");
	READ_CHGR(SMB2_CHGR_STATUS_4, st4, "status4");
	uv = SMB2_FLOAT_VOLTAGE_MIN_UV + (uint32_t)floatsel *
	    SMB2_FLOAT_VOLTAGE_STEP_UV;
	printf("%s: pre-charge=%u mA fast-charge=%u mA "
	    "post-jeita-current=%u mA float-voltage=%u uV (sel %u)\n",
	    sc->sc_dev.dv_xname,
	    (pre & 0x3f) * (SMB2_CURRENT_SCALE_UA / 1000),
	    fast * (SMB2_CURRENT_SCALE_UA / 1000),
	    st4 * (SMB2_CURRENT_SCALE_UA / 1000), uv, floatsel);

	/* USB input path. */
	error = qcbat8998_read8(sc, sc->sc_chgr_base + SMB2_USBIN_BASE_OFF +
	    SMB2_APSD_STATUS, &apsd_sts);
	if (error == 0)
		error = qcbat8998_read8(sc, sc->sc_chgr_base +
		    SMB2_USBIN_BASE_OFF + SMB2_APSD_RESULT, &apsd_res);
	if (error == 0)
		error = qcbat8998_read8(sc, sc->sc_chgr_base +
		    SMB2_USBIN_BASE_OFF + SMB2_USBIN_ILIMIT_CFG, &ilim_cfg);
	if (error == 0)
		error = qcbat8998_read8(sc, sc->sc_chgr_base +
		    SMB2_MISC_BASE_OFF + SMB2_ICL_STATUS, &icl_sts);
	if (error == 0)
		error = qcbat8998_read8(sc, sc->sc_chgr_base +
		    SMB2_MISC_BASE_OFF + SMB2_POWER_PATH_STATUS, &ppath);
	if (error) {
		printf("%s: apsds/powerpath=err(%d)\n",
		    sc->sc_dev.dv_xname, error);
		return;
	}
	ma = ilim_cfg * (SMB2_CURRENT_SCALE_UA / 1000);
	printf("%s: usbin %s (valid=%u suspend=%u) apsd done=%u "
	    "result=0x%x ilimit-cfg=%u mA icl-status=%u mA\n",
	    sc->sc_dev.dv_xname,
	    (ppath & (1 << 4)) ? "in-use" : "not-in-use",
	    !!(ppath & (1 << 0)), !!(ppath & (1 << 6)),
	    !!(apsd_sts & (1 << 0)), apsd_res & 0x7f, ma,
	    icl_sts * (SMB2_CURRENT_SCALE_UA / 1000));

#undef	READ_CHGR
}

static void
qcbat8998_dump_fg_battery_data(struct qcbat8998_softc *sc)
{
	uint32_t phandle;
	int node, child;

	phandle = OF_getpropint(sc->sc_node, "qcom,battery-data", 0);
	if (phandle == 0) {
		printf("%s: battery-data: none in DT\n",
		    sc->sc_dev.dv_xname);
		return;
	}
	node = OF_getnodebyphandle(phandle);
	if (node == 0) {
		printf("%s: battery-data: bad phandle 0x%x\n",
		    sc->sc_dev.dv_xname, phandle);
		return;
	}
	for (child = OF_child(node); child; child = OF_peer(child)) {
		char type[48];
		uint32_t maxuv, idkohm;

		if (OF_getprop(child, "qcom,battery-type", type,
		    sizeof(type)) <= 0)
			continue;
		type[sizeof(type) - 1] = '\0';
		maxuv = OF_getpropint(child, "qcom,max-voltage-uv", 0);
		idkohm = OF_getpropint(child, "qcom,batt-id-kohm", 0);
		printf("%s: battery-data: %s max=%u uV batt-id=%u kohm\n",
		    sc->sc_dev.dv_xname, type, maxuv, idkohm);
	}
}

static void
qcbat8998_dump_fg(struct qcbat8998_softc *sc)
{
	uint16_t vbatt_raw, ibatt_raw, temp_raw;
	uint8_t sts, sysbatt, fgsts, soc_lo, soc_hi;
	uint8_t jeita_hw[4];
	uint64_t vbatt_uv;
	int64_t ibatt_ua;
	int32_t kelvin, deci_c, sraw;
	const char *zone;
	int error, i;

	/* Temperature status + battery presence. */
	error = qcbat8998_read8(sc, sc->sc_info_base + FG_INFO_TEMP_STS, &sts);
	if (error == 0)
		error = qcbat8998_read8(sc, sc->sc_info_base +
		    FG_INFO_SYS_BATT, &sysbatt);
	if (error == 0)
		error = qcbat8998_read8(sc, sc->sc_info_base +
		    FG_INFO_FG_STS, &fgsts);
	if (error) {
		printf("%s: fg status=err(%d)\n", sc->sc_dev.dv_xname, error);
		return;
	}
	printf("%s: fg temp-sts=0x%02x (too-hot=%u hot=%u cold=%u "
	    "too-cold=%u avail=%u) sys-batt=0x%02x (missing=%u) "
	    "fg-sts=0x%02x\n",
	    sc->sc_dev.dv_xname, sts,
	    !!(sts & (1 << 7)), !!(sts & (1 << 6)),
	    !!(sts & (1 << 5)), !!(sts & (1 << 4)), !!(sts & (1 << 0)),
	    sysbatt, sysbatt & 0x07, fgsts);

	/* Battery temperature (raw conversion only; see v0 scope 3). */
	error = qcbat8998_read16le(sc, sc->sc_info_base +
	    FG_INFO_TEMP_LSB, &temp_raw);
	if (error) {
		printf("%s: batt-temp=err(%d)\n", sc->sc_dev.dv_xname, error);
		return;
	}
	kelvin = (((temp_raw & 0x07ff) + 2) / 4);
	deci_c = (kelvin - 273) * 10;
	if (deci_c < sc->sc_jeita_thr[0] * 10)
		zone = "too-cold";
	else if (deci_c < sc->sc_jeita_thr[1] * 10)
		zone = "cold";
	else if (deci_c > sc->sc_jeita_thr[3] * 10)
		zone = "too-hot";
	else if (deci_c > sc->sc_jeita_thr[2] * 10)
		zone = "hot";
	else
		zone = "normal";
	printf("%s: batt-temp %s%d.%d C (raw=0x%x K=%d, jeita-zone=%s "
	    "dt-thr=%d/%d/%d/%d C)\n",
	    sc->sc_dev.dv_xname, deci_c < 0 ? "-" : "",
	    deci_c < 0 ? -(deci_c / 10) : deci_c / 10,
	    deci_c < 0 ? -(deci_c % 10) : deci_c % 10,
	    temp_raw, kelvin, zone,
	    sc->sc_jeita_thr[0], sc->sc_jeita_thr[1],
	    sc->sc_jeita_thr[2], sc->sc_jeita_thr[3]);

	/* Hardware-programmed JEITA thresholds (decoded). */
	for (i = 0; i < 4; i++) {
		error = qcbat8998_read8(sc, sc->sc_info_base +
		    FG_INFO_JEITA_TOO_COLD + i, &jeita_hw[i]);
		if (error)
			break;
	}
	if (error) {
		printf("%s: jeita-hw=err(%d)\n", sc->sc_dev.dv_xname, error);
		return;
	}
	printf("%s: jeita-hw too-cold=%d cold=%d hot=%d too-hot=%d C "
	    "(regs 0x%02x/0x%02x/0x%02x/0x%02x)\n",
	    sc->sc_dev.dv_xname,
	    FG_JEITA_REG_TO_C(jeita_hw[0]), FG_JEITA_REG_TO_C(jeita_hw[1]),
	    FG_JEITA_REG_TO_C(jeita_hw[2]), FG_JEITA_REG_TO_C(jeita_hw[3]),
	    jeita_hw[0], jeita_hw[1], jeita_hw[2], jeita_hw[3]);

	/* Battery voltage/current. */
	error = qcbat8998_read16le(sc, sc->sc_info_base +
	    FG_INFO_VBATT_LSB, &vbatt_raw);
	if (error == 0)
		error = qcbat8998_read16le(sc, sc->sc_info_base +
		    FG_INFO_IBATT_LSB, &ibatt_raw);
	if (error) {
		printf("%s: vbatt/ibatt=err(%d)\n", sc->sc_dev.dv_xname, error);
		return;
	}
	vbatt_uv = (uint64_t)vbatt_raw * 122070 / 1000;
	sraw = ibatt_raw;
	if (sraw & 0x8000)
		sraw -= 0x10000;
	ibatt_ua = (int64_t)sraw * 488281 / 1000;
	printf("%s: vbatt=%llu uV (%llu mV raw=0x%04x) ibatt=%lld uA "
	    "(%lld mA raw=0x%04x)\n",
	    sc->sc_dev.dv_xname,
	    (unsigned long long)vbatt_uv,
	    (unsigned long long)(vbatt_uv / 1000), vbatt_raw,
	    (long long)ibatt_ua, (long long)(ibatt_ua / 1000), ibatt_raw);

	/* State of charge (monotonic shadow pair, single read). */
	error = qcbat8998_read8(sc, sc->sc_soc_base +
	    FG_SOC_MONOTONIC_LO, &soc_lo);
	if (error == 0)
		error = qcbat8998_read8(sc, sc->sc_soc_base +
		    FG_SOC_MONOTONIC_HI, &soc_hi);
	if (error) {
		printf("%s: soc=err(%d)\n", sc->sc_dev.dv_xname, error);
		return;
	}
	printf("%s: monotonic-soc=0x%02x/0x%02x (%s, ~%u%% if matched)\n",
	    sc->sc_dev.dv_xname, soc_lo, soc_hi,
	    soc_lo == soc_hi ? "matched" : "MISMATCH (shadow changed)",
	    soc_lo == soc_hi ? (unsigned int)soc_lo * 100 / 255 : 0);

	qcbat8998_dump_fg_battery_data(sc);
}

int
qcbat8998_match(struct device *parent, void *match, void *aux)
{
	struct spmi_attach_args *saa = aux;

	/* Charger: upstream Linux + factory Android spellings. */
	if (OF_is_compatible(saa->sa_node, "qcom,pmi8998-charger") ||
	    OF_is_compatible(saa->sa_node, "qcom,qpnp-smb2"))
		return (1);
	/* Fuel gauge: downstream qcom_fg.c + factory Android spellings. */
	if (OF_is_compatible(saa->sa_node, "qcom,pmi8998-fg") ||
	    OF_is_compatible(saa->sa_node, "qcom,fg-gen3"))
		return (1);
	return (0);
}

void
qcbat8998_attach(struct device *parent, struct device *self, void *aux)
{
	struct spmi_attach_args *saa = aux;
	struct qcbat8998_softc *sc = (struct qcbat8998_softc *)self;
	char status[32];
	uint32_t thr[4];
	int from_dt;

	sc->sc_node = saa->sa_node;
	sc->sc_tag = saa->sa_tag;
	sc->sc_sid = saa->sa_sid;

	if (OF_is_compatible(saa->sa_node, "qcom,pmi8998-charger") ||
	    OF_is_compatible(saa->sa_node, "qcom,qpnp-smb2"))
		sc->sc_kind = QCBAT8998_CHARGER;
	else
		sc->sc_kind = QCBAT8998_FG;

	if (OF_getprop(sc->sc_node, "status", status, sizeof(status)) > 0) {
		status[sizeof(status) - 1] = '\0';
		printf("%s: status=\"%s\"", sc->sc_dev.dv_xname, status);
	}

	if (sc->sc_kind == QCBAT8998_CHARGER) {
		sc->sc_chgr_base = qcbat8998_find_base(sc->sc_node, 0x1000,
		    0x1000, &from_dt);
		printf(": pmi8998 charger (probe-only v0, chgr base 0x%x%s)\n",
		    sc->sc_chgr_base, from_dt ? " from DT" : " (fallback)");
		qcbat8998_dump_charger(sc);
		return;
	}

	/* FG: JEITA thresholds from DT, else Android driver defaults. */
	sc->sc_jeita_thr[0] = 0;
	sc->sc_jeita_thr[1] = 5;
	sc->sc_jeita_thr[2] = 45;
	sc->sc_jeita_thr[3] = 50;
	if (OF_getpropintarray(sc->sc_node, "qcom,fg-jeita-thresholds",
	    thr, sizeof(thr)) == sizeof(thr)) {
		sc->sc_jeita_thr[0] = (int32_t)thr[0];
		sc->sc_jeita_thr[1] = (int32_t)thr[1];
		sc->sc_jeita_thr[2] = (int32_t)thr[2];
		sc->sc_jeita_thr[3] = (int32_t)thr[3];
	}
	sc->sc_soc_base = qcbat8998_find_base(sc->sc_node, 0x4000,
	    0x4000, &from_dt);
	sc->sc_info_base = qcbat8998_find_base(sc->sc_node, 0x4100,
	    (uint16_t)(sc->sc_soc_base + 0x100), &from_dt);
	printf(": pmi8998 fuel gauge (probe-only v0, soc base 0x%x "
	    "info base 0x%x)\n", sc->sc_soc_base, sc->sc_info_base);
	qcbat8998_dump_fg(sc);
}
