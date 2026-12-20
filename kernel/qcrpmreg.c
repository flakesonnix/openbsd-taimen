/*
 * Copyright (c) 2026 TODO <TODO@openbsd.org>
 *
 * Permission to use, copy, modify, and distribute this software for any
 * purpose with or without fee is hereby granted, provided that the above
 * copyright notice and this permission notice appear in all copies.
 *
 * THE SOFTWARE IS PROVIDED "AS IS" AND "THE AUTHOR DISCLAIMS ALL WARRANTIES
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
 * Qualcomm MSM8998 SMD-RPM client skeleton: packet encode/decode plus
 * regulator / rpmcc-clock / rpmpd provider callbacks, with NO hardware
 * access yet.
 *
 * STATUS: SKELETON -- DO NOT wire into kernel/TAIMEN yet.
 *   - All packet encode/decode functions below are implemented pure
 *     functions (caller buffer in/out, no MMIO, no transport calls)
 *     and are unit-testable against the golden vectors in this header.
 *   - There is no GLINK transport in this tree yet, so every send
 *     path returns ENOTSUP (see "Transport contract").  Provider
 *     callbacks cache state and then fail honestly with ENOTSUP
 *     instead of pretending a vote reached the RPM.
 *   - Provider *registration* is stubbed: qcrpmreg_register_*_provider()
 *     return ENOTSUP until the lead lands the transport and the DT
 *     enumeration decision (see plan SS2).  The callbacks themselves
 *     are implemented so registration is a one-line change per
 *     provider once the transport exists.
 *   - attach() only initialises tables/cache state and logs the
 *     skeleton state.  It maps no registers and sends no packets.
 *
 * Sources (no Linux code copied; constants cross-checked):
 *   - research/rpm-glink-plan.md SS3.4-SS6, SS9 (RPM phases), App. B.
 *   - Linux drivers/soc/qcom/smd-rpm.c (packet header, <256 byte cap,
 *     msg_id from 1, ack/error decode semantics) and
 *     include/linux/soc/qcom/smd-rpm.h (resource 4CCs, keys).
 *   - Linux drivers/clk/qcom/clk-smd-rpm.c (branch vs RATE votes,
 *     DIV_ROUND_UP(rate,1000) to kHz, 8998 XO/LN_BB/PCNOC entries).
 *   - Linux drivers/regulator/qcom_smd-regulator.c (swen/uv/ma triple
 *     batching rules mirrored in qcrpmreg_encode_regulator()).
 *   - Linux drivers/pmdomain/qcom/rpmpd.c (vlvl/vfl/corn/vfc keys,
 *     8998 CX/MX/SSC cells; dummy in this skeleton, see below).
 *   - OpenBSD sys/dev/ofw/ofw_{clock,regulator,power}.{h,c} (provider
 *     APIs; in particular ofw_regulator.c register-time voltage clamp,
 *     which forces cache-only rd_set_voltage, see callbacks).
 *
 * Corrections to plan shorthand (verified against Linux above):
 *   - XO (BI_TCXO) and scaling-enable use key Enab 0x62616e45, NOT
 *     swen.  swen 0x6e657773 is the XO-buffer key (LN_BB/RF/...).
 *     The plan's "swen" wording for XO is generic shorthand.
 *   - KEY_FLOOR_CORNER is 0x636676 ("vfc"; numerically the plan's
 *     0x00636676).  Unused on MSM8998 either way.
 *
 * Wire format (SMD-RPM packet, one GLINK message on rpm_requests):
 *   le32 service = 'req\0' 0x00716572
 *   le32 length  = 20 + payload_len        (bytes after this header)
 *   le32 msg_id  (from 1, incrementing; acks do not match on it)
 *   le32 flags   (0 = ACTIVE_STATE, 1 = SLEEP_STATE)
 *   le32 type    (resource 4CC, e.g. '0kl\0' MISC_CLK 0x306b6c63)
 *   le32 id      (resource id)
 *   le32 data_len (= payload_len)
 *   payload: nkv triples { le32 key, le32 nbytes=4, le32 value }
 *   Total packet size MUST be < 256 bytes (smd-rpm.c rejects >= 256).
 *
 * Response (same service header, then stacked messages):
 *   le32 msg_type, le32 length (payload bytes after this 8-byte msg
 *   header), then payload; stride = ALIGN(8 + length, 4).
 *   msg# 0x2367736d = ack (payload is the msg_id; ignored).
 *   err\0 0x00727265 = error text; "resource does not exist" maps to
 *   ENXIO, any other text to EINVAL.  Unknown types keep status 0.
 *
 * Transport contract (lead integrates the GLINK driver against this):
 *   The future qcglinkrpm transport driver MUST provide:
 *     struct qcrpmreg_transport {
 *         int (*write)(void *cookie, const void *buf, size_t len);
 *         void *cookie;
 *     };
 *     int qcrpmreg_bind_transport(const struct qcrpmreg_transport *);
 *   write() semantics required of the transport:
 *     - Serialize: single-outstanding request (mutex + wait).  Ack
 *       attribution in SMD-RPM does not match msg_id, so concurrent
 *       writes would corrupt each other's status (plan SS3.4).
 *     - Send buf[0..len) as one intentless GLINK TX_DATA message on
 *       the rpm_requests channel, kick APCS, then wait <= 5 s for the
 *       response message and decode it with
 *       qcrpmreg_decode_response() (or equivalent logic).
 *     - Return 0 on msg# ack, ENXIO/EINVAL from decode on err text,
 *       ETIMEDOUT on timeout, other errno on GLINK TX failure.
 *     - Return errno in OpenBSD positive form (no Linux negation).
 *   The transport driver calls qcrpmreg_bind_transport() once, after
 *   the GLINK channel is open.  Until then (write == NULL) every
 *   qcrpmreg_write_*() helper returns ENOTSUP.  Binding twice returns
 *   EBUSY.  There is deliberately no fallback polling path here.
 *   NOTE vs the landed v0 transport (kernel/qglinkrpm.c): its
 *   qglinkrpm_tx_data(sc, data, len) sender already exists (ENXIO
 *   until the channel is open), but RX delivery (qglinkrpm_rx_deliver)
 *   is log-only -- there is no consumer callback and no ack waiter.
 *   The lead's adapter therefore lives in qglinkrpm.c: add a consumer
 *   callback hook at rx_deliver, a serialized smd_write wrapper
 *   around qglinkrpm_tx_data()+ack-wait (<=5 s, decode via
 *   qcrpmreg_decode_response()), and bind that wrapper here.  This
 *   file deliberately does not reference qglinkrpm internals.
 *
 * Provider registration TODO (lead, once transport lands):
 *   1. Clock: find the rpmcc child node (upstream compatible
 *      "qcom,rpmcc-msm8998", or synthesized/internal node per plan
 *      SS2 option (a)), set sc_cd {cd_node, cd_cookie=sc,
 *      cd_get_frequency/cd_set_frequency/cd_enable as below} and call
 *      clock_register(&sc->sc_cd) inside
 *      qcrpmreg_register_clock_provider().  Stock taimen DT has no
 *      rpmcc node and consumer phandles point at GCC (plan SS2.3), so
 *      registration alone does not reach UFS; the internal vote
 *      helpers remain the bringup path by clock name.
 *   2. Regulators: enumerate rails (stock vendor tree under
 *      "qcom,rpm-glink" per plan SS9/RPM2, skipping *-level*,
 *      *-pin-ctrl and disabled children; or upstream-shaped tree if
 *      the shim synthesizes one -- do not build both), assign each
 *      rail its node, then regulator_register(&rail->rd) per rail in
 *      qcrpmreg_register_regulator_providers().  Parent-first enable
 *      (plan SS6 map: s3/s4/s5/s7/BOB parents, vph_pwr always on) is
 *      NOT implemented in rd_enable yet; add it there when the table
 *      is wired, before the child's first vote.
 *   3. rpmpd: dummy for now (plan SS9/RPM2): assign the rpmpd child
 *      node, set sc_pd.pd_enable = qcrpmreg_rpmpd_enable (a no-op;
 *      firmware corner stands, never vote 0), power_domain_register()
 *      it in qcrpmreg_register_rpmpd_provider().  Real corner votes
 *      need an ofw_power performance API that does not exist; the
 *      pure encoders below are ready for that later work.
 *   files.fdt / config lines are also lead work, e.g.:
 *       device          qcrpmreg
 *       attach          qcrpmreg at fdt
 *       file            dev/fdt/qcrpmreg.c        qcrpmreg
 *       qcrpmreg*       at fdt?   (early 1 only if T1 votes become
 *                                  load-bearing, plan SS10.2)
 *
 * Unit-test golden vectors (all little-endian; "apply" = call the
 * named encoder with the named arguments and memcmp the buffer):
 *
 *  V1 qcrpmreg_encode_xo_vote(buf,sz, msg_id=1, ACTIVE, on=1), 40 B:
 *     72657100 20000000 | 01000000 00000000 636c6b30 00000000 0c000000
 *     456e6162 04000000 01000000
 *     (service 'req\0', hdr len 32; type MISC_CLK; key Enab=1)
 *  V2 qcrpmreg_encode_lnbb1_vote(buf,sz, msg_id=2, SLEEP, on=1), 40 B:
 *     72657100 20000000 | 02000000 01000000 636c6b61 01000000 0c000000
 *     77656e6e 04000000 01000000
 *     (type CLK_BUF_A; key swen=1)
 *  V3 qcrpmreg_encode_pcnoc_rate_hz(buf,sz, msg_id=3, ACTIVE, 19200000):
 *     type BUS_CLK 636c6b31, id 0, key RATE 4b487a00, value 19200
 *     (00 4b 00 00) -- i.e. DIV_ROUND_UP(19200000,1000).
 *  V4 qcrpmreg_encode_reg_enable(buf,sz, msg_id=4, ACTIVE, LDOA 0x616f646c,
 *     id=20 (l20), enable=1, uv=2960000, ma=0), 52 B, hdr len 44:
 *     triples {swen=1} then {uv 75760000 = 2960000}, data_len 24.
 *  V5 qcrpmreg_encode_reg_enable(..., msg_id=5, SMPA 0x61706d73, id=4 (s4),
 *     enable=0): single triple {swen=0}, 40 B total.
 *  V6 qcrpmreg_encode_rpmpd_enable(buf,sz, msg_id=6, RWCX 0x78637772,
 *     id=0, on=1): type bytes 72776378, key swen=1, ACTIVE, 40 B.
 *  D1 ack: hdr len 12, one msg {msg# 6d736723, len 4, msg_id 1} -> 0.
 *  D2 err "resource does not exist" (23 chars): msg {65727200, len 23,
 *     text} -> ENXIO.  D3 err any other text -> EINVAL.
 *  Negative: xo_vote(on=0) -> EINVAL; encoders with buflen < total or
 *  total >= 256 -> EINVAL; decode truncated/bad service -> EINVAL;
 *  all qcrpmreg_write_*() before bind -> ENOTSUP; register hooks -> ENOTSUP.
 *
 * Scope limits (skeleton, deliberate):
 *   - Clocks: XO (never voted off), LN_BB_CLK1, PCNOC RATE only.
 *     RF_CLK2_PIN and all other rpmcc IDs are absent (get_frequency
 *     returns 0, enable is a silent no-op) until consumers need them.
 *   - Sleep-state simplification (plan SS10.5 v1 divergence): non-A
 *     cells vote ACTIVE then SLEEP with the same value; A cells vote
 *     ACTIVE only.  Linux peer max() merging is reduced to a plain
 *     per-resource refcount, like qcgcc8998 branch counting.
 *   - Regulators: 11-rail subset table (parents s3/s4/s5/s7/BOB +
 *     UFS/USB l1/l2/l12/l20/l24/l26 per plan SS7).  Switch rails (vsa,
 *     no uv) and PM8005 S1 (SPMI, not RPM) are out of scope.
 *   - rpmpd: encoders implemented, provider is a dummy no-op (T0).
 *     No corner/power writes are ever issued by the dummy path.
 *   - No suspend/idle vote retraction, no RPM SSR handling (plan
 *     SS10.4/SS10.6), no parent chaining (see registration TODO).
 */

#include <sys/param.h>
#include <sys/systm.h>
#include <sys/device.h>

#include <machine/fdt.h>

#include <dev/ofw/openfirm.h>
#include <dev/ofw/fdt.h>
#include <dev/ofw/ofw_clock.h>
#include <dev/ofw/ofw_regulator.h>
#include <dev/ofw/ofw_power.h>

/* SMD-RPM packet constants (smd-rpm.h / smd-rpm.c, plan SS3.4). */
#define	QCRPMREG_SERVICE	0x00716572U	/* "req\0" */
#define	QCRPMREG_MSG_ACK	0x2367736dU	/* "msg#" */
#define	QCRPMREG_MSG_ERR	0x00727265U	/* "err\0" */
#define	QCRPMREG_HDR_LEN	8		/* service + length */
#define	QCRPMREG_REQ_LEN	20		/* msg_id..data_len */
#define	QCRPMREG_TRIPLE_LEN	12		/* key + nbytes + value */
#define	QCRPMREG_PKT_MAX	256		/* total must be < 256 */
#define	QCRPMREG_STATE_ACTIVE	0
#define	QCRPMREG_STATE_SLEEP	1

/* Payload keys (LE32 of ASCII, as stored by the RPM). */
#define	QCRPMREG_KEY_RATE	0x007a484bU	/* "KHZ\0", value in kHz */
#define	QCRPMREG_KEY_ENABLE	0x62616e45U	/* "Enab": XO/scaling */
#define	QCRPMREG_KEY_SWEN	0x6e657773U	/* "swen": XO buffers, regs, pd */
#define	QCRPMREG_KEY_PCCB	0x62636370U	/* "pccb": pin-ctrl buffers */
#define	QCRPMREG_KEY_UV		0x00007675U	/* "uv\0\0", value in uV */
#define	QCRPMREG_KEY_MA		0x0000616dU	/* "ma\0\0", value in mA */
#define	QCRPMREG_KEY_VLVL	0x6c766c76U	/* "vlvl": rpmpd level */
#define	QCRPMREG_KEY_VFL	0x006c6676U	/* "vfl\0": rpmpd floor level */
#define	QCRPMREG_KEY_CORN	0x6e726f63U	/* "corn": unused on 8998 */
#define	QCRPMREG_KEY_VFC	0x00636676U	/* "vfc\0": unused on 8998 */

/* Resource types used by this skeleton (smd-rpm.h). */
#define	QCRPMREG_TYPE_MISC_CLK	0x306b6c63U	/* "0kl" + pad */
#define	QCRPMREG_TYPE_CLK_BUF_A	0x616b6c63U	/* "clkA" buffers */
#define	QCRPMREG_TYPE_BUS_CLK	0x316b6c63U	/* "1kl" bus clocks */
#define	QCRPMREG_TYPE_SMPA	0x61706d73U
#define	QCRPMREG_TYPE_LDOA	0x616f646cU
#define	QCRPMREG_TYPE_BOBB	0x62626f62U
#define	QCRPMREG_TYPE_RWCX	0x78637772U
#define	QCRPMREG_TYPE_RWMX	0x786d7772U
#define	QCRPMREG_TYPE_RWSC	0x63737772U
#define	QCRPMREG_TYPE_RWSM	0x6d737772U

#define	QCRPMREG_XO_RATE	19200000	/* MSM8998 BI_TCXO */
#define	QCRPMREG_SCALING_ID	2		/* MISC_CLK scaling-enable */

/*
 * rpmpd corner/level enum (qcom-rpmpd.h): the only values the RPM
 * accepts for vlvl/vfl on MSM8998.  fudge-corner values beyond
 * TURBO_HIGH do not apply to the 8998 CX/MX/SSC cells.
 */
static const uint32_t qcrpmreg_rpmpd_levels[] = {
	16, 32, 48, 64, 128, 192, 256, 320, 384, 448, 512
};

/* One key/value payload triple, host order (encoder adds nbytes=4). */
struct qcrpmreg_kv {
	uint32_t key;
	uint32_t value;
};

/*
 * Planned GLINK transport binding (see header "Transport contract").
 * The transport driver fills this in and calls
 * qcrpmreg_bind_transport(); until then write == NULL and every send
 * returns ENOTSUP.
 */
struct qcrpmreg_transport {
	int	(*write)(void *cookie, const void *buf, size_t len);
	void	*cookie;
};
static struct qcrpmreg_transport qcrpmreg_xport;

/* ---- pure encode/decode helpers (no HW, no transport) ---- */

static void
qcrpmreg_put32(uint8_t *p, uint32_t v)
{
	p[0] = (uint8_t)(v & 0xff);
	p[1] = (uint8_t)((v >> 8) & 0xff);
	p[2] = (uint8_t)((v >> 16) & 0xff);
	p[3] = (uint8_t)((v >> 24) & 0xff);
}

static uint32_t
qcrpmreg_get32(const uint8_t *p)
{
	return ((uint32_t)p[0] | ((uint32_t)p[1] << 8) |
	    ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24));
}

/*
 * Encode one complete SMD-RPM packet into buf.  Returns the total
 * packet length (> 0) or EINVAL (NULL buffer, no triples, buflen too
 * small, or total >= 256 bytes).  Byte-wise LE stores keep this
 * alignment-safe and host-testable.
 */
int
qcrpmreg_encode_packet(void *buf, size_t buflen, uint32_t msg_id,
    uint32_t flags, uint32_t type, uint32_t id,
    const struct qcrpmreg_kv *kvs, uint32_t nkv)
{
	uint8_t *p = buf;
	size_t payload, total;
	uint32_t i;

	if (buf == NULL || kvs == NULL || nkv == 0)
		return (EINVAL);
	payload = (size_t)nkv * QCRPMREG_TRIPLE_LEN;
	total = QCRPMREG_HDR_LEN + QCRPMREG_REQ_LEN + payload;
	if (total >= QCRPMREG_PKT_MAX || buflen < total)
		return (EINVAL);

	qcrpmreg_put32(p + 0, QCRPMREG_SERVICE);
	qcrpmreg_put32(p + 4, (uint32_t)(QCRPMREG_REQ_LEN + payload));
	qcrpmreg_put32(p + 8, msg_id);
	qcrpmreg_put32(p + 12, flags);
	qcrpmreg_put32(p + 16, type);
	qcrpmreg_put32(p + 20, id);
	qcrpmreg_put32(p + 24, (uint32_t)payload);
	for (i = 0; i < nkv; i++) {
		uint8_t *t = p + QCRPMREG_HDR_LEN + QCRPMREG_REQ_LEN +
		    (size_t)i * QCRPMREG_TRIPLE_LEN;

		qcrpmreg_put32(t + 0, kvs[i].key);
		qcrpmreg_put32(t + 4, sizeof(uint32_t));
		qcrpmreg_put32(t + 8, kvs[i].value);
	}
	return ((int)total);
}

/* Single-triple packet: the shape of every clock/rpmpd vote. */
int
qcrpmreg_encode_vote(void *buf, size_t buflen, uint32_t msg_id,
    uint32_t flags, uint32_t type, uint32_t id,
    uint32_t key, uint32_t value)
{
	struct qcrpmreg_kv kv;

	kv.key = key;
	kv.value = value;
	return (qcrpmreg_encode_packet(buf, buflen, msg_id, flags, type, id,
	    &kv, 1));
}

/*
 * Branch-clock vote: value booleanised to 0/1 (Linux prepare() does
 * !!rate for branch clocks, then DIV_ROUND_UP to kHz keeps 0/1).  Key
 * must be one of the three enable keys actually used on 8998.
 */
int
qcrpmreg_encode_clock_branch(void *buf, size_t buflen, uint32_t msg_id,
    uint32_t flags, uint32_t type, uint32_t id, uint32_t key, int on)
{
	if (key != QCRPMREG_KEY_ENABLE && key != QCRPMREG_KEY_SWEN &&
	    key != QCRPMREG_KEY_PCCB)
		return (EINVAL);
	return (qcrpmreg_encode_vote(buf, buflen, msg_id, flags, type, id,
	    key, on ? 1 : 0));
}

/*
 * RATE-clock vote: value is the rate in kHz, DIV_ROUND_UP(rate_hz,
 * 1000) like Linux clk_smd_rpm_set_rate_*.  rate_hz == 0 encodes a
 * zero vote (Linux sleep/disabled-peer votes), it is not an error.
 * Note: the Linux handoff sentinel INT_MAX is written raw (not via
 * this DIV_ROUND_UP path); callers needing it use encode_vote().
 */
int
qcrpmreg_encode_clock_rate_hz(void *buf, size_t buflen, uint32_t msg_id,
    uint32_t flags, uint32_t type, uint32_t id, uint32_t rate_hz)
{
	uint32_t khz = (uint32_t)(((uint64_t)rate_hz + 999) / 1000);

	return (qcrpmreg_encode_vote(buf, buflen, msg_id, flags, type, id,
	    QCRPMREG_KEY_RATE, khz));
}

/*
 * XO vote (MISC_CLK id 0, key Enab).  on=0 is refused at encode time:
 * BI_TCXO is CLK_IS_CRITICAL in Linux and voting it off can gate the
 * root clock source of the whole SoC.  Provider disable paths must
 * not call this with on=0.
 */
int
qcrpmreg_encode_xo_vote(void *buf, size_t buflen, uint32_t msg_id,
    uint32_t flags, int on)
{
	if (!on)
		return (EINVAL);
	return (qcrpmreg_encode_clock_branch(buf, buflen, msg_id, flags,
	    QCRPMREG_TYPE_MISC_CLK, 0, QCRPMREG_KEY_ENABLE, 1));
}

/* LN_BB_CLK1 vote (CLK_BUF_A id 1, key swen); UFS ref clock source. */
int
qcrpmreg_encode_lnbb1_vote(void *buf, size_t buflen, uint32_t msg_id,
    uint32_t flags, int on)
{
	return (qcrpmreg_encode_clock_branch(buf, buflen, msg_id, flags,
	    QCRPMREG_TYPE_CLK_BUF_A, 1, QCRPMREG_KEY_SWEN, on));
}

/* Scaling-enable vote (MISC_CLK id 2, key Enab = 1, Linux handoff). */
int
qcrpmreg_encode_scaling_enable(void *buf, size_t buflen, uint32_t msg_id,
    uint32_t flags)
{
	return (qcrpmreg_encode_clock_branch(buf, buflen, msg_id, flags,
	    QCRPMREG_TYPE_MISC_CLK, QCRPMREG_SCALING_ID,
	    QCRPMREG_KEY_ENABLE, 1));
}

/* PCNOC bus-clock RATE vote (BUS_CLK id 0); ICC-kickstart only on 8998. */
int
qcrpmreg_encode_pcnoc_rate_hz(void *buf, size_t buflen, uint32_t msg_id,
    uint32_t flags, uint32_t rate_hz)
{
	return (qcrpmreg_encode_clock_rate_hz(buf, buflen, msg_id, flags,
	    QCRPMREG_TYPE_BUS_CLK, 0, rate_hz));
}

/*
 * Regulator packet, mirroring Linux rpm_reg_write_active() batching:
 *   swen triple iff swen_triple (value enable ? 1 : 0);
 *   uv triple   iff uv_triple && is_enabled (value in uV);
 *   ma triple   iff ma_triple && is_enabled (value ma_uA / 1000, mA,
 *               truncating like Linux load/1000).
 * Triples are emitted in swen, uv, ma order.  No triples -> EINVAL
 * (Linux silently returns 0 for an empty write; the caller here must
 * check its updated flags so an empty packet is never sent).
 * flags should be QCRPMREG_STATE_ACTIVE: regulators never vote the
 * sleep set in the Linux driver.
 */
int
qcrpmreg_encode_regulator(void *buf, size_t buflen, uint32_t msg_id,
    uint32_t flags, uint32_t type, uint32_t id,
    int swen_triple, int enable,
    int uv_triple, uint32_t uv_uV,
    int ma_triple, uint32_t ma_uA,
    int is_enabled)
{
	struct qcrpmreg_kv kv[3];
	uint32_t nkv = 0;

	if (swen_triple) {
		kv[nkv].key = QCRPMREG_KEY_SWEN;
		kv[nkv].value = enable ? 1 : 0;
		nkv++;
	}
	if (uv_triple && is_enabled) {
		kv[nkv].key = QCRPMREG_KEY_UV;
		kv[nkv].value = uv_uV;
		nkv++;
	}
	if (ma_triple && is_enabled) {
		kv[nkv].key = QCRPMREG_KEY_MA;
		kv[nkv].value = ma_uA / 1000;
		nkv++;
	}
	if (nkv == 0)
		return (EINVAL);
	return (qcrpmreg_encode_packet(buf, buflen, msg_id, flags, type, id,
	    kv, nkv));
}

/*
 * Convenience: enable a rail with a voltage (and optional load), or
 * disable it.  Enable emits {swen=1, uv?, ma?} (uv/ma triples only
 * when the argument is non-zero); disable emits {swen=0} only, uv/ma
 * arguments ignored.  For a pure set_voltage on an already-enabled
 * rail (Linux emits {uv} alone) use qcrpmreg_encode_regulator() with
 * swen_triple=0; qcrpmreg_write_regulator() below does exactly that
 * from cached rail state.
 */
int
qcrpmreg_encode_reg_enable(void *buf, size_t buflen, uint32_t msg_id,
    uint32_t flags, uint32_t type, uint32_t id,
    int enable, uint32_t uv_uV, uint32_t ma_uA)
{
	if (!enable)
		return (qcrpmreg_encode_regulator(buf, buflen, msg_id, flags,
		    type, id, 1, 0, 0, 0, 0, 0, 0));
	return (qcrpmreg_encode_regulator(buf, buflen, msg_id, flags,
	    type, id, 1, 1, uv_uV != 0, uv_uV, ma_uA != 0, ma_uA, 1));
}

int
qcrpmreg_rpmpd_level_valid(uint32_t level)
{
	size_t i;

	for (i = 0; i < sizeof(qcrpmreg_rpmpd_levels) /
	    sizeof(qcrpmreg_rpmpd_levels[0]); i++) {
		if (qcrpmreg_rpmpd_levels[i] == level)
			return (1);
	}
	return (0);
}

/*
 * rpmpd single-triple vote with key/value validation: swen must be
 * 0/1; vlvl/vfl must be a known MSM8998 level; corn/vfc (unused on
 * 8998) pass through.  Unknown keys are EINVAL.  The dummy provider
 * below never sends these; they exist for the planned RPM2/RPM3
 * real-vote work (swen-only first, plan SS9).
 */
int
qcrpmreg_encode_rpmpd_vote(void *buf, size_t buflen, uint32_t msg_id,
    uint32_t flags, uint32_t type, uint32_t id,
    uint32_t key, uint32_t value)
{
	switch (key) {
	case QCRPMREG_KEY_SWEN:
		if (value > 1)
			return (EINVAL);
		break;
	case QCRPMREG_KEY_VLVL:
	case QCRPMREG_KEY_VFL:
		if (!qcrpmreg_rpmpd_level_valid(value))
			return (EINVAL);
		break;
	case QCRPMREG_KEY_CORN:
	case QCRPMREG_KEY_VFC:
		break;
	default:
		return (EINVAL);
	}
	return (qcrpmreg_encode_vote(buf, buflen, msg_id, flags, type, id,
	    key, value));
}

/* rpmpd power-on/off: swen vote, ACTIVE set only (Linux rpmpd.c). */
int
qcrpmreg_encode_rpmpd_enable(void *buf, size_t buflen, uint32_t msg_id,
    uint32_t type, uint32_t id, int on)
{
	return (qcrpmreg_encode_rpmpd_vote(buf, buflen, msg_id,
	    QCRPMREG_STATE_ACTIVE, type, id, QCRPMREG_KEY_SWEN,
	    on ? 1 : 0));
}

/* rpmpd performance level: vlvl vote (caller picks ACTIVE/SLEEP). */
int
qcrpmreg_encode_rpmpd_level(void *buf, size_t buflen, uint32_t msg_id,
    uint32_t flags, uint32_t type, uint32_t id, uint32_t level)
{
	return (qcrpmreg_encode_rpmpd_vote(buf, buflen, msg_id, flags,
	    type, id, QCRPMREG_KEY_VLVL, level));
}

/*
 * Decode one SMD-RPM response packet (pure).  Returns 0 on ack,
 * ENXIO for "resource does not exist", EINVAL for any other err text
 * or for a malformed packet (short buffer, bad service, truncated
 * stacked message).  Unlike the Linux callback this bounds-checks
 * every stacked length against hdr.length and the buffer size.
 * errbuf/errlen (either may be unused when errbuf==NULL) receive the
 * NUL-terminated error text, truncated to errlen-1, for logging.
 * msg# messages and unknown types do not change the status; a later
 * err message overrides an earlier one, mirroring Linux.  The msg_id
 * in msg# payloads is deliberately not matched (Linux does not).
 */
int
qcrpmreg_decode_response(const void *buf, size_t len,
    char *errbuf, size_t errlen)
{
	const uint8_t *p = buf;
	size_t hdrlen, end, off;
	int status = 0;

	if (buf == NULL || len < QCRPMREG_HDR_LEN)
		return (EINVAL);
	if (qcrpmreg_get32(p + 0) != QCRPMREG_SERVICE)
		return (EINVAL);
	hdrlen = qcrpmreg_get32(p + 4);
	if (hdrlen < 2 * sizeof(uint32_t) || hdrlen > len - QCRPMREG_HDR_LEN)
		return (EINVAL);
	end = QCRPMREG_HDR_LEN + hdrlen;

	for (off = QCRPMREG_HDR_LEN; off < end; ) {
		uint32_t mtype, mlen;
		size_t stride;

		if (end - off < 2 * sizeof(uint32_t))
			return (EINVAL);
		mtype = qcrpmreg_get32(p + off);
		mlen = qcrpmreg_get32(p + off + 4);
		if ((size_t)mlen > end - off - 2 * sizeof(uint32_t))
			return (EINVAL);

		if (mtype == QCRPMREG_MSG_ERR) {
			char text[32];
			size_t tlen = mlen < sizeof(text) - 1 ?
			    mlen : sizeof(text) - 1;

			memcpy(text, p + off + 2 * sizeof(uint32_t), tlen);
			text[tlen] = '\0';
			if (errbuf != NULL && errlen > 0) {
				size_t n = tlen < errlen - 1 ?
				    tlen : errlen - 1;

				memcpy(errbuf, text, n);
				errbuf[n] = '\0';
			}
			if (mlen == strlen("resource does not exist") &&
			    strcmp(text, "resource does not exist") == 0)
				status = ENXIO;
			else
				status = EINVAL;
		}
		/* msg# ack and unknown types: status unchanged. */
		stride = 2 * sizeof(uint32_t) + (((size_t)mlen + 3) & ~(size_t)3);
		off += stride;
	}
	return (status);
}

/* ---- transport binding + send helpers (ENOTSUP until bound) ---- */

int
qcrpmreg_bind_transport(const struct qcrpmreg_transport *xp)
{
	if (xp == NULL || xp->write == NULL)
		return (EINVAL);
	if (qcrpmreg_xport.write != NULL)
		return (EBUSY);
	qcrpmreg_xport = *xp;
	return (0);
}

static int
qcrpmreg_send(const void *buf, size_t len)
{
	if (qcrpmreg_xport.write == NULL)
		return (ENOTSUP);
	return (qcrpmreg_xport.write(qcrpmreg_xport.cookie, buf, len));
}

/* ---- provider state tables ---- */

struct qcrpmreg_softc;

struct qcrpmreg_clock_desc {
	uint32_t cell;		/* DT ID of the non-A clock */
	uint32_t cell_a;	/* DT ID of the active-only peer */
	uint32_t type;
	uint32_t id;
	uint32_t key;		/* branch key (unused for RATE entries) */
	int branch;		/* 1 = swen-style vote, 0 = RATE vote */
	int critical;		/* never vote off (XO) */
	uint32_t rate_default;
	const char *name;
};

/* MSM8998 subset (plan SS4): XO, PCNOC (RATE demo/kickstart), LN_BB1. */
static const struct qcrpmreg_clock_desc qcrpmreg_clocks[] = {
	{ 0, 1, QCRPMREG_TYPE_MISC_CLK, 0, QCRPMREG_KEY_ENABLE,
	    1, 1, QCRPMREG_XO_RATE, "xo" },
	{ 2, 3, QCRPMREG_TYPE_BUS_CLK, 0, QCRPMREG_KEY_RATE,
	    0, 0, QCRPMREG_XO_RATE, "pcnoc" },
	{ 80, 81, QCRPMREG_TYPE_CLK_BUF_A, 1, QCRPMREG_KEY_SWEN,
	    1, 0, QCRPMREG_XO_RATE, "ln_bb_clk1" },
};
#define	QCRPMREG_NCLKS	(sizeof(qcrpmreg_clocks) / sizeof(qcrpmreg_clocks[0]))

/* rpmpd cells 0..9 (plan SS5); peer/key used by future real votes. */
struct qcrpmreg_rpmpd_desc {
	uint32_t cell;
	uint32_t type;
	uint32_t id;
	uint32_t level_key;
	const char *name;
};
static const struct qcrpmreg_rpmpd_desc qcrpmreg_rpmpds[] = {
	{ 0, QCRPMREG_TYPE_RWCX, 0, QCRPMREG_KEY_VLVL, "cx" },
	{ 1, QCRPMREG_TYPE_RWCX, 0, QCRPMREG_KEY_VLVL, "cx_ao" },
	{ 2, QCRPMREG_TYPE_RWCX, 0, QCRPMREG_KEY_VFL,  "cx_vfl" },
	{ 3, QCRPMREG_TYPE_RWMX, 0, QCRPMREG_KEY_VLVL, "mx" },
	{ 4, QCRPMREG_TYPE_RWMX, 0, QCRPMREG_KEY_VLVL, "mx_ao" },
	{ 5, QCRPMREG_TYPE_RWMX, 0, QCRPMREG_KEY_VFL,  "mx_vfl" },
	{ 6, QCRPMREG_TYPE_RWSC, 0, QCRPMREG_KEY_VLVL, "ssc_cx" },
	{ 7, QCRPMREG_TYPE_RWSC, 0, QCRPMREG_KEY_VFL,  "ssc_cx_vfl" },
	{ 8, QCRPMREG_TYPE_RWSM, 0, QCRPMREG_KEY_VLVL, "ssc_mx" },
	{ 9, QCRPMREG_TYPE_RWSM, 0, QCRPMREG_KEY_VFL,  "ssc_mx_vfl" },
};
#define	QCRPMREG_NRPMPDS	(sizeof(qcrpmreg_rpmpds) / \
				sizeof(qcrpmreg_rpmpds[0]))

/*
 * Regulator subset (plan SS6/SS7): parents s3/s4/s5/s7/BOB first
 * (enable order matters once parent chaining lands), then the
 * UFS/USB rails.  Ranges are the Linux desc limits:
 *   hfsmps 320000 + 8mV*215, nldo 312000 + 8mV*127,
 *   pldo 1664000 + 8mV*255, pldo_lv 1256000 + 8mV*127,
 *   bob 1824000 + 32mV*83.
 */
struct qcrpmreg_rail_desc {
	const char *name;
	uint32_t type;
	uint32_t id;
	uint32_t uv_min;
	uint32_t uv_max;
};
static const struct qcrpmreg_rail_desc qcrpmreg_rail_descs[] = {
	{ "s3",  QCRPMREG_TYPE_SMPA, 3,  320000, 2040000 },
	{ "s4",  QCRPMREG_TYPE_SMPA, 4,  320000, 2040000 },
	{ "s5",  QCRPMREG_TYPE_SMPA, 5,  320000, 2040000 },
	{ "s7",  QCRPMREG_TYPE_SMPA, 7,  320000, 2040000 },
	{ "bob", QCRPMREG_TYPE_BOBB, 1, 1824000, 4480000 },
	{ "l1",  QCRPMREG_TYPE_LDOA, 1,  312000, 1328000 },
	{ "l2",  QCRPMREG_TYPE_LDOA, 2,  312000, 1328000 },
	{ "l12", QCRPMREG_TYPE_LDOA, 12, 1256000, 2272000 },
	{ "l20", QCRPMREG_TYPE_LDOA, 20, 1664000, 3704000 },
	{ "l24", QCRPMREG_TYPE_LDOA, 24, 1664000, 3704000 },
	{ "l26", QCRPMREG_TYPE_LDOA, 26,  312000, 1328000 },
};
#define	QCRPMREG_NRAILS	(sizeof(qcrpmreg_rail_descs) / \
				sizeof(qcrpmreg_rail_descs[0]))

struct qcrpmreg_rail {
	const struct qcrpmreg_rail_desc *desc;
	struct qcrpmreg_softc *sc;
	struct regulator_device rd;
	uint32_t uv;		/* cached, uV (0 until set/clamped) */
	uint32_t ma_ua;		/* cached load, uA */
	int enabled;
	int enabled_updated;
	int uv_updated;
	int ma_updated;
};

struct qcrpmreg_softc {
	struct device sc_dev;
	int sc_node;
	struct clock_device sc_cd;
	struct power_domain_device sc_pd;
	uint32_t sc_msg_id;
	uint32_t sc_clk_rate[QCRPMREG_NCLKS];
	int sc_clk_count[QCRPMREG_NCLKS];
	int sc_vote_warned;
	struct qcrpmreg_rail sc_rails[QCRPMREG_NRAILS];
};

/* ---- send wrappers (encode + transport; ENOTSUP when unbound) ---- */

static uint32_t
qcrpmreg_next_msg_id(struct qcrpmreg_softc *sc)
{
	uint32_t id = sc->sc_msg_id;

	if (id == 0)
		id = 1;
	sc->sc_msg_id = id + 1;
	return (id);
}

int
qcrpmreg_write_clock(struct qcrpmreg_softc *sc, uint32_t type, uint32_t id,
    uint32_t flags, uint32_t key, uint32_t value)
{
	uint8_t buf[QCRPMREG_PKT_MAX];
	int len;

	len = qcrpmreg_encode_vote(buf, sizeof(buf),
	    qcrpmreg_next_msg_id(sc), flags, type, id, key, value);
	if (len < 0)
		return (len);
	return (qcrpmreg_send(buf, (size_t)len));
}

int
qcrpmreg_write_regulator(struct qcrpmreg_softc *sc, uint32_t type,
    uint32_t id, int swen_triple, int enable, int uv_triple,
    uint32_t uv_uV, int ma_triple, uint32_t ma_uA, int is_enabled)
{
	uint8_t buf[QCRPMREG_PKT_MAX];
	int len;

	len = qcrpmreg_encode_regulator(buf, sizeof(buf),
	    qcrpmreg_next_msg_id(sc), QCRPMREG_STATE_ACTIVE, type, id,
	    swen_triple, enable, uv_triple, uv_uV, ma_triple, ma_uA,
	    is_enabled);
	if (len < 0)
		return (len);
	return (qcrpmreg_send(buf, (size_t)len));
}

int
qcrpmreg_write_rpmpd(struct qcrpmreg_softc *sc, uint32_t type, uint32_t id,
    uint32_t flags, uint32_t key, uint32_t value)
{
	uint8_t buf[QCRPMREG_PKT_MAX];
	int len;

	len = qcrpmreg_encode_rpmpd_vote(buf, sizeof(buf),
	    qcrpmreg_next_msg_id(sc), flags, type, id, key, value);
	if (len < 0)
		return (len);
	return (qcrpmreg_send(buf, (size_t)len));
}

/* Write rail state honouring Linux updated-flag batching. */
static int
qcrpmreg_reg_write_state(struct qcrpmreg_rail *rail)
{
	int err;

	err = qcrpmreg_write_regulator(rail->sc, rail->desc->type,
	    rail->desc->id, rail->enabled_updated, rail->enabled,
	    rail->uv_updated, rail->uv, rail->ma_updated, rail->ma_ua,
	    rail->enabled);
	if (err == 0) {
		rail->enabled_updated = 0;
		rail->uv_updated = 0;
		rail->ma_updated = 0;
	}
	return (err);
}

/* ---- rpmcc clock provider callbacks ---- */

static int
qcrpmreg_clock_lookup(uint32_t cell, int *is_a)
{
	uint32_t i;

	for (i = 0; i < QCRPMREG_NCLKS; i++) {
		if (qcrpmreg_clocks[i].cell == cell) {
			*is_a = 0;
			return ((int)i);
		}
		if (qcrpmreg_clocks[i].cell_a == cell) {
			*is_a = 1;
			return ((int)i);
		}
	}
	return (-1);
}

/*
 * Cast one vote for a clock resource.  Branch clocks vote 0/1 with
 * their table key; RATE clocks vote the cached rate (or 0 when off).
 * Non-A cells vote ACTIVE then SLEEP with the same value; A cells
 * vote ACTIVE only (documented v1 simplification, header note).
 * Returns ENOTSUP when the transport is unbound; callers with a void
 * API (cd_enable) drop the write but keep the refcount consistent.
 */
static int
qcrpmreg_clock_vote(struct qcrpmreg_softc *sc, int idx, int is_a, int on)
{
	const struct qcrpmreg_clock_desc *d = &qcrpmreg_clocks[idx];
	uint32_t key, value, flags[2];
	uint32_t nflags = 1, i;
	int err;

	if (d->branch) {
		key = d->key;
		value = on ? 1 : 0;
	} else {
		key = QCRPMREG_KEY_RATE;
		value = on ? sc->sc_clk_rate[idx] : 0;
	}
	flags[0] = QCRPMREG_STATE_ACTIVE;
	if (!is_a) {
		flags[1] = QCRPMREG_STATE_SLEEP;
		nflags = 2;
	}
	for (i = 0; i < nflags; i++) {
		if (d->branch) {
			err = qcrpmreg_write_clock(sc, d->type, d->id,
			    flags[i], key, value);
		} else {
			uint8_t buf[QCRPMREG_PKT_MAX];
			int len;

			len = qcrpmreg_encode_clock_rate_hz(buf, sizeof(buf),
			    qcrpmreg_next_msg_id(sc), flags[i], d->type,
			    d->id, value);
			if (len < 0)
				return (len);
			err = qcrpmreg_send(buf, (size_t)len);
		}
		if (err != 0)
			return (err);
	}
	return (0);
}

uint32_t
qcrpmreg_clock_get_frequency(void *cookie, uint32_t *cells)
{
	struct qcrpmreg_softc *sc = cookie;
	const struct qcrpmreg_clock_desc *d;
	int is_a, idx;

	idx = qcrpmreg_clock_lookup(cells[0], &is_a);
	if (idx < 0)
		return (0);	/* unknown ID: no honest rate in skeleton */
	d = &qcrpmreg_clocks[idx];
	if (d->branch)
		return (d->rate_default);
	if (sc->sc_clk_rate[idx] != 0)
		return (sc->sc_clk_rate[idx]);
	return (d->rate_default);
}

int
qcrpmreg_clock_set_frequency(void *cookie, uint32_t *cells, uint32_t freq)
{
	struct qcrpmreg_softc *sc = cookie;
	const struct qcrpmreg_clock_desc *d;
	int is_a, idx;

	idx = qcrpmreg_clock_lookup(cells[0], &is_a);
	if (idx < 0)
		return (EINVAL);
	d = &qcrpmreg_clocks[idx];
	if (d->branch) {
		/* Branch clocks have fixed rate; accept only the XO rate. */
		return (freq == d->rate_default ? 0 : EINVAL);
	}
	sc->sc_clk_rate[idx] = freq;
	if (sc->sc_clk_count[idx] > 0)
		return (qcrpmreg_clock_vote(sc, idx, is_a, 1));
	return (0);	/* cache only while disabled (Linux set_rate) */
}

/*
 * cd_enable is void in ofw_clock: it cannot report ENOTSUP.  Refcounts
 * are kept per resource (A/non-A merged), votes that cannot be sent
 * are dropped after a single loud log line, and critical clocks
 * (XO) are never voted off.  Once the transport is bound this path
 * needs no change except that the dropped votes start landing.
 */
void
qcrpmreg_clock_enable(void *cookie, uint32_t *cells, int on)
{
	struct qcrpmreg_softc *sc = cookie;
	const struct qcrpmreg_clock_desc *d;
	int is_a, idx, err;

	idx = qcrpmreg_clock_lookup(cells[0], &is_a);
	if (idx < 0)
		return;		/* dummy no-op for unlisted IDs (v0) */
	d = &qcrpmreg_clocks[idx];

	if (on) {
		if (sc->sc_clk_count[idx] == 0) {
			err = qcrpmreg_clock_vote(sc, idx, is_a, 1);
			if (err == ENOTSUP && !sc->sc_vote_warned) {
				sc->sc_vote_warned = 1;
				printf("%s: clock vote dropped, "
				    "GLINK transport unbound (ENOTSUP)\n",
				    d->name);
			}
		}
		sc->sc_clk_count[idx]++;
		return;
	}

	if (sc->sc_clk_count[idx] > 0)
		sc->sc_clk_count[idx]--;
	if (sc->sc_clk_count[idx] == 0 && !d->critical)
		(void)qcrpmreg_clock_vote(sc, idx, is_a, 0);
	/* Critical (XO): disable is a no-op in every tier, by design. */
}

/* ---- RPM regulator provider callbacks ---- */

uint32_t
qcrpmreg_reg_get_voltage(void *cookie)
{
	struct qcrpmreg_rail *rail = cookie;

	return (rail->uv);
}

/*
 * Cache-only while disabled -- required by ofw_regulator, whose
 * regulator_register() clamp calls rd_set_voltage(min) at probe time
 * (ofw_regulator.c:66-70); writing hardware then would power every
 * rail at its minimum.  While enabled, sends {uv} (plus swen iff an
 * enable is still pending) and returns ENOTSUP if unbound, with the
 * cache updated so a later retry writes the new voltage.
 */
int
qcrpmreg_reg_set_voltage(void *cookie, uint32_t uv_uV)
{
	struct qcrpmreg_rail *rail = cookie;

	if (uv_uV < rail->desc->uv_min || uv_uV > rail->desc->uv_max)
		return (EINVAL);
	rail->uv = uv_uV;
	rail->uv_updated = 1;
	if (!rail->enabled)
		return (0);
	return (qcrpmreg_reg_write_state(rail));
}

int
qcrpmreg_reg_enable(void *cookie, int on)
{
	struct qcrpmreg_rail *rail = cookie;
	int err;

	if (on) {
		/*
		 * TODO (lead, with registration): parent-first enable
		 * per plan SS6 (l1/l4/l5<-s7, l2/l17/l26<-s3,
		 * l7/l12<-s5, BOB children<-bob, lvs<-s4; s1..s13<-vph).
		 * vph_pwr is a fixed always-on regulator: no RPM write.
		 */
		rail->enabled = 1;
		rail->enabled_updated = 1;
		if (rail->uv != 0)
			rail->uv_updated = 1;
		err = qcrpmreg_reg_write_state(rail);
		if (err != 0) {
			/* Linux clears is_enabled on write failure. */
			rail->enabled = 0;
			return (err);
		}
		return (0);
	}

	rail->enabled = 0;
	rail->enabled_updated = 1;
	err = qcrpmreg_reg_write_state(rail);
	if (err != 0)
		return (err);
	return (0);
}

uint32_t
qcrpmreg_reg_get_current(void *cookie)
{
	struct qcrpmreg_rail *rail = cookie;

	return (rail->ma_ua);
}

int
qcrpmreg_reg_set_current(void *cookie, uint32_t ma_uA)
{
	struct qcrpmreg_rail *rail = cookie;

	rail->ma_ua = ma_uA;
	rail->ma_updated = 1;
	if (!rail->enabled)
		return (0);	/* cache only, like set_voltage */
	return (qcrpmreg_reg_write_state(rail));
}

/* ---- rpmpd dummy provider ---- */

/*
 * Dummy (T0, plan SS8/SS9): pd_enable is void and this intentionally
 * does nothing -- no swen write, no corner write, firmware votes
 * stand.  This is the safe RPM2 state because ofw_power cannot
 * express a performance state and voting 0/corner-0 under running
 * consumers could drop CX/MX.  Real votes, when an API exists, go
 * through qcrpmreg_write_rpmpd(); the encoders are already tested.
 */
void
qcrpmreg_rpmpd_enable(void *cookie, uint32_t *cells, int on)
{
	(void)cookie;
	(void)on;
	if (cells == NULL || cells[0] >= QCRPMREG_NRPMPDS)
		return;
	/* dummy no-op: see comment above */
}

/* ---- provider registration hooks (stubs until transport lands) ---- */

/*
 * Each hook below is a documented stub: it returns ENOTSUP and
 * registers nothing.  The lead replaces the body (only) once the
 * transport binds and the DT enumeration is decided; see the header
 * registration TODO for the exact node/callback wiring per provider.
 */
int
qcrpmreg_register_clock_provider(struct qcrpmreg_softc *sc)
{
	(void)sc;
	return (ENOTSUP);
}

int
qcrpmreg_register_regulator_providers(struct qcrpmreg_softc *sc)
{
	(void)sc;
	return (ENOTSUP);
}

int
qcrpmreg_register_rpmpd_provider(struct qcrpmreg_softc *sc)
{
	(void)sc;
	return (ENOTSUP);
}

/* ---- cfattach skeleton ---- */

int	qcrpmreg_match(struct device *, void *, void *);
void	qcrpmreg_attach(struct device *, struct device *, void *);

const struct cfattach qcrpmreg_ca = {
	sizeof(struct qcrpmreg_softc), qcrpmreg_match, qcrpmreg_attach
};

struct cfdriver qcrpmreg_cd = {
	NULL, "qcrpmreg", DV_DULL
};

int
qcrpmreg_match(struct device *parent, void *match, void *aux)
{
	struct fdt_attach_args *faa = aux;

	(void)parent;
	(void)match;
	/* Upstream rpm-requests node (plan SS2); stock node has no
	 * matching compatible yet -- shim/lookup is lead work. */
	return (OF_is_compatible(faa->fa_node, "qcom,glink-smd-rpm") ||
	    OF_is_compatible(faa->fa_node, "qcom,rpm-msm8998"));
}

void
qcrpmreg_attach(struct device *parent, struct device *self, void *aux)
{
	struct qcrpmreg_softc *sc = (struct qcrpmreg_softc *)self;
	struct fdt_attach_args *faa = aux;
	uint32_t i;
	int err;

	(void)parent;
	sc->sc_node = faa->fa_node;
	sc->sc_msg_id = 1;

	/* Clock provider fields ready for clock_register() (stubbed). */
	sc->sc_cd.cd_node = faa->fa_node;
	sc->sc_cd.cd_cookie = sc;
	sc->sc_cd.cd_get_frequency = qcrpmreg_clock_get_frequency;
	sc->sc_cd.cd_set_frequency = qcrpmreg_clock_set_frequency;
	sc->sc_cd.cd_enable = qcrpmreg_clock_enable;
	for (i = 0; i < QCRPMREG_NCLKS; i++)
		sc->sc_clk_rate[i] = qcrpmreg_clocks[i].rate_default;

	/* rpmpd dummy provider fields ready for registration (stubbed). */
	sc->sc_pd.pd_node = faa->fa_node;
	sc->sc_pd.pd_cookie = sc;
	sc->sc_pd.pd_enable = qcrpmreg_rpmpd_enable;

	/* Regulator rail state ready for regulator_register() (stubbed). */
	for (i = 0; i < QCRPMREG_NRAILS; i++) {
		struct qcrpmreg_rail *rail = &sc->sc_rails[i];

		rail->desc = &qcrpmreg_rail_descs[i];
		rail->sc = sc;
		rail->rd.rd_node = 0;	/* per-rail node set at registration */
		rail->rd.rd_cookie = rail;
		rail->rd.rd_get_voltage = qcrpmreg_reg_get_voltage;
		rail->rd.rd_set_voltage = qcrpmreg_reg_set_voltage;
		rail->rd.rd_get_current = qcrpmreg_reg_get_current;
		rail->rd.rd_set_current = qcrpmreg_reg_set_current;
		rail->rd.rd_enable = qcrpmreg_reg_enable;
	}

	err = qcrpmreg_register_clock_provider(sc);
	if (err == ENOTSUP)
		printf(": SMD-RPM skeleton, clock provider unregistered "
		    "(ENOTSUP stub)\n");
	err = qcrpmreg_register_regulator_providers(sc);
	if (err == ENOTSUP)
		printf(": regulator providers unregistered (ENOTSUP stub)\n");
	err = qcrpmreg_register_rpmpd_provider(sc);
	if (err == ENOTSUP)
		printf(": rpmpd provider unregistered (ENOTSUP stub)\n");
	if (qcrpmreg_xport.write == NULL)
		printf(": GLINK transport unbound, votes return ENOTSUP\n");
}
