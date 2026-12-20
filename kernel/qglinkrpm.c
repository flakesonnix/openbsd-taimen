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
 * Qualcomm MSM8998 GLINK-RPM transport, v0 probe-only.
 *
 * This is the msg-ram fifo transport between the AP and the RPM
 * (Hexagon) coprocessor on MSM8998/taimen: the Table of Contents
 * (TOC) in shared msg-ram describes an AP->RPM fifo ("ap2r") and an
 * RPM->AP fifo ("r2ap"); GLINK native control/data frames ride in
 * those fifos; the AP rings the RPM's doorbell through the APCS
 * mailbox register; the RPM signals the AP on SPI168.
 *
 * v0 scope -- read before relying on this:
 *
 *   1. PROBE-ONLY at attach.  attach() parses and dumps the TOC,
 *      resets the fifo head/tail registers exactly as Linux probe
 *      does (the only fifo writes besides frame transmission),
 *      runs a bounded poll for the GLINK VERSION exchange, then a
 *      bounded poll OPEN of the single channel "rpm_requests", and
 *      logs every control frame it sees.  No SMD-RPM packet is
 *      ever built or sent by the probe: no clock/rpmpd/regulator
 *      vote exists in v0, in any form.  The TX_DATA sender below
 *      (qglinkrpm_tx_data()) is implemented and ready for the SMD
 *      client in the next phase; the v0 probe deliberately never
 *      calls it, so the only payloads on the wire are VERSION,
 *      VERSION_ACK, OPEN and OPEN_ACK control frames.
 *   2. RX at probe time is polled, single-threaded, with bounded
 *      loops everywhere (VERSION 5 s, OPEN 5 s, TX-space wait
 *      10 s, at most QGLINK_DRAIN_MAX frames per drain pass).
 *      Control replies (VERSION_ACK / OPEN_ACK) are therefore
 *      only ever transmitted from that poll context, never from
 *      hard interrupt.  After the handshake the RX interrupt is
 *      established (see the APCS contract below); its handler
 *      drains and logs/discards frames and never transmits a
 *      reply -- a peer-initiated VERSION/OPEN arriving after
 *      probe is logged and dropped in v0.  A deferred (softintr)
 *      drain that may TX is the v1 replacement, mirroring the
 *      Linux deferred-work design.
 *   3. Intentless edge only (features=0): no RX intents are ever
 *      advertised, TX_DATA carries iid=0, received TX_DATA
 *      fragments are reassembled into sc_rxbuf until left_size
 *      reaches 0 and then logged (first 32 bytes + length) rather
 *      than delivered -- there is no consumer in v0.  INTENT
 *      frames from the peer are logged and dropped after
 *      advancing past them.
 *   4. Unknown RX commands: the frame is logged and 8 bytes are
 *      skipped (Linux instead stalls).  This is a deliberate v0
 *      probe divergence so one bad word cannot wedge the fifo
 *      for the whole dump; the drain is still frame-bounded.
 *
 * Wire format (Linux drivers/rpmsg/qcom_glink_native.c and
 * qcom_glink_rpm.c, master; no Linux code copied):
 *   header  {le16 cmd, le16 param1, le32 param2}, 8 bytes, then
 *   payload; every consumed frame advances ALIGN(len, 8).
 *   cmds: 0 VERSION, 1 VERSION_ACK, 2 OPEN, 3 CLOSE, 4 OPEN_ACK,
 *   5 INTENT, 6 RX_DONE, 7 RX_INTENT_REQ, 8 RX_INTENT_REQ_ACK,
 *   9 TX_DATA, 11 CLOSE_ACK, 12 TX_DATA_CONT, 13 READ_NOTIF,
 *   14 RX_DONE_W_REUSE, 15 SIGNALS.
 *   VERSION: param1=version(1), param2=features (0 here).
 *   OPEN: param1=lcid, param2=name_len (incl. NUL, low 16 bits;
 *   upper bits are prio), payload = name in a 32-byte field.
 *   OPEN_ACK: param1=cid being acked, param2=0.
 *   TX_DATA: param1=lcid, param2=iid(=0 intentless), then
 *   {le32 chunk_size, le32 left_size} + payload.
 *
 * Msg-ram fifos (Linux qcom_glink_rpm.c): TOC is the last 256
 * bytes of the msg-ram window: {le32 magic "grt0"=0x67727430,
 * le32 count, entries {le32 id, le32 offset, le32 size}}.
 * "ap2r"=0x61703272 is AP->RPM, "r2ap"=0x72326170 is RPM->AP.
 * Each fifo descriptor at its TOC offset is {le32 tail, le32 head,
 * fifo bytes...}; the TOC size is the wrap length for head/tail
 * positions into the fifo byte area.  Access is word-granular:
 * RX peek copies whole words (a trailing partial word is taken
 * from the low bytes of the last word, little-endian), RX
 * advance writes tail, TX writes header+payload as words, parks
 * any unaligned payload tail in a zero padding chunk so the
 * frame total is 8-byte aligned, writes head, then kicks.
 *
 * DT shapes (research/rpm-glink-plan.md sec.2):
 *   stock taimen: "qcom,glink-rpm-native-xprt", reg[0] "msgram"
 *   0x778000/0x7000, reg[1] "irq-reg-base" 0x17911008/4 (the APCS
 *   IPC doorbell register itself), "qcom,irq-mask"=<1>,
 *   interrupts SPI168.  reg-names are honoured when present.
 *   upstream Linux: "qcom,glink-rpm" glink-edge node with
 *   "qcom,rpm-msg-ram" phandle to the sram node and an "mboxes"
 *   property.  The msg-ram side of that shape is supported here
 *   (phandle lookup); the "mboxes" kick path is NOT: in v0 the
 *   kick is the weak qcapcs8998 hook or the direct register
 *   write below, and an upstream-shaped node with neither gets
 *   logged kick failures and a timed-out handshake.  Wiring
 *   mbox_channel_idx()/mbox_send() (dev/ofw/ofw_misc.h) once the
 *   APCS provider exists is a one-line addition to
 *   qglinkrpm_kick_locked() and is left to that phase.
 *
 * ------------------------------------------------------------------
 * APCS / qcapcs8998 contract (header-less, DEFINED HERE)
 *
 * The companion APCS mailbox driver (qcapcs8998, a separate file
 * owned by another task; this file must not edit it and must not
 * include any private header of its) is expected to provide the
 * following two symbols.  They are declared weak in this file so
 * qglinkrpm.c links and runs standalone when qcapcs8998 is absent:
 *
 *   extern int qcapcs8998_kick(uint32_t idx);
 *     Ring the APCS doorbell for mailbox index `idx' (GLINK-RPM
 *     always uses idx 0, i.e. write BIT(0) to the APCS IPC
 *     register at HMSS-global + 8).  Returns 0 when the write was
 *     performed, nonzero (e.g. ENXIO) when no channel is ready
 *     yet, in which case this driver falls back to its own direct
 *     register write if DT gave it an irq-reg-base window.
 *     Must be safe to call from probe/poll context; if it is ever
 *     called from the RX interrupt handler (READ_NOTIF re-kick)
 *     it must be async-signal safe (a single MMIO write).
 *
 *   extern int qcapcs8998_register_rx(int (*cb)(void *), void *arg);
 *     Register `cb' as the SPI168/GLINK-RPM receive hook.  The
 *     APCS side owns interrupt dispatch and calls cb(arg) when
 *     the RPM signals; cb is qglinkrpm_intr() below (OpenBSD
 *     handler convention: return nonzero if the fifo had data).
 *     Returns 0 on success -- this driver then does NOT also
 *     establish the DT interrupt itself (no double dispatch) --
 *     nonzero if dispatch is unavailable, in which case this
 *     driver falls back to fdt_intr_establish_idx() on its own
 *     DT interrupts[0].  Registration happens only AFTER the
 *     polled probe handshake completes, so the hook can never
 *     race the single-threaded poll.
 *
 * If neither weak symbol exists, behaviour degrades exactly as
 * the stock-DT v0 design intends: kick = direct write of
 * qcom,irq-mask (default 1) to the mapped irq-reg-base register,
 * RX = DT interrupt established directly.  The lead must keep
 * these two prototypes byte-identical in qcapcs8998.c; there is
 * deliberately no shared header in v0.
 * ------------------------------------------------------------------
 *
 * Polling note: the probe handshake busy-polls with delay()
 * (1 ms slices, bounded as above).  attach() therefore runs in
 * normal autoconf context only -- never before the scheduler/
 * delay() path is usable, and never from early console init.
 *
 * Integration (lead, not done here -- this file only):
 *   sys/dev/fdt/files.fdt gains, qcaoss-style:
 *       device          qglinkrpm
 *       attach          qglinkrpm at fdt
 *       file            dev/fdt/qglinkrpm.c         qglinkrpm
 *   and the config needs `qglinkrpm* at fdt?' (GENERIC, and
 *   TAIMEN must not duplicate it when derived from GENERIC).
 */

#include <sys/param.h>
#include <sys/systm.h>
#include <sys/device.h>

#include <machine/bus.h>
#include <machine/cpu.h>
#include <machine/fdt.h>

#include <dev/ofw/openfirm.h>
#include <dev/ofw/fdt.h>

/* Weak APCS contract -- see the header comment block above. */
extern int	qcapcs8998_kick(uint32_t) __attribute__((weak));
extern int	qcapcs8998_register_rx(int (*)(void *), void *)
		    __attribute__((weak));

#define	QGLINK_TOC_SIZE		256
#define	QGLINK_TOC_MAGIC	0x67727430U	/* "grt0" */
#define	QGLINK_TOC_MAXENTRIES	((QGLINK_TOC_SIZE - 8) / 12)
#define	QGLINK_FIFO_TX_ID	0x61703272U	/* "ap2r" */
#define	QGLINK_FIFO_RX_ID	0x72326170U	/* "r2ap" */
#define	QGLINK_FIFO_HDR		8		/* tail + head words */

#define	QGLINK_NAME_SIZE	32
#define	QGLINK_CHAN_NAME	"rpm_requests"
#define	QGLINK_LCID		1
#define	QGLINK_VERSION		1
#define	QGLINK_FEATURES		0

#define	QGLINK_CMD_VERSION		0
#define	QGLINK_CMD_VERSION_ACK		1
#define	QGLINK_CMD_OPEN			2
#define	QGLINK_CMD_CLOSE		3
#define	QGLINK_CMD_OPEN_ACK		4
#define	QGLINK_CMD_INTENT		5
#define	QGLINK_CMD_RX_DONE		6
#define	QGLINK_CMD_RX_INTENT_REQ	7
#define	QGLINK_CMD_RX_INTENT_REQ_ACK	8
#define	QGLINK_CMD_TX_DATA		9
#define	QGLINK_CMD_CLOSE_ACK		11
#define	QGLINK_CMD_TX_DATA_CONT		12
#define	QGLINK_CMD_READ_NOTIF		13
#define	QGLINK_CMD_RX_DONE_W_REUSE	14
#define	QGLINK_CMD_SIGNALS		15

/* Bounded polls: 1 ms delay() slices, hard iteration caps. */
#define	QGLINK_VERSION_POLLS	5000	/* 5 s for VERSION_ACK */
#define	QGLINK_OPEN_POLLS	5000	/* 5 s for OPEN handshake */
#define	QGLINK_TX_POLLS		10000	/* 10 s for TX fifo space */
#define	QGLINK_VERSION_SENDS_MAX 3	/* VERSION re-offer cap */
#define	QGLINK_DRAIN_MAX	64	/* frames per drain pass */
#define	QGLINK_TX_CHUNK		8192	/* Linux intentless chunk */
#define	QGLINK_RXBUF_SIZE	1024

#define	QG_ALIGN8(x)		(((x) + 7) & ~7U)

struct qglinkrpm_softc {
	struct device		 sc_dev;
	bus_space_tag_t		 sc_iot;

	bus_space_handle_t	 sc_msgram_ioh;
	bus_size_t		 sc_msgram_size;

	bus_space_handle_t	 sc_kick_ioh;	/* irq-reg-base window */
	int			 sc_has_kick_reg;
	uint32_t		 sc_kick_mask;

	void			*sc_ih;

	/* FIFO geometry from the TOC (offsets inside msg-ram). */
	uint32_t		 sc_tx_off, sc_tx_len;	/* ap2r */
	uint32_t		 sc_rx_off, sc_rx_len;	/* r2ap */

	uint32_t		 sc_features;	/* negotiated, always 0 */
	int			 sc_version_sends;
	int			 sc_version_seen;   /* peer VERSION rx */
	int			 sc_version_ack_seen;
	int			 sc_version_failed; /* version 0 seen */
	int			 sc_open_ack;	    /* our OPEN acked */
	int			 sc_open_req;	    /* peer OPEN rx */
	int			 sc_open_ack_sent;  /* our OPEN_ACK tx */
	int			 sc_tx_ready;	    /* open fully done */
	uint16_t		 sc_lcid;	    /* always 1 in v0 */
	uint16_t		 sc_rcid;	    /* peer's id for us */
	char			 sc_remote_name[QGLINK_NAME_SIZE + 1];

	uint8_t			 sc_rxbuf[QGLINK_RXBUF_SIZE];
	size_t			 sc_rxbuf_len;
	int			 sc_rxbuf_drop;	/* discarding a msg */
	int			 sc_badframes;
	int			 sc_kick_warned;
};

int	qglinkrpm_match(struct device *, void *, void *);
void	qglinkrpm_attach(struct device *, struct device *, void *);
int	qglinkrpm_intr(void *);
int	qglinkrpm_tx_data(struct qglinkrpm_softc *, const void *, size_t);

const struct cfattach qglinkrpm_ca = {
	sizeof(struct qglinkrpm_softc), qglinkrpm_match, qglinkrpm_attach
};

struct cfdriver qglinkrpm_cd = {
	NULL, "qglinkrpm", DV_DULL
};

#define	MREAD4(sc, off)	\
	(bus_space_read_4((sc)->sc_iot, (sc)->sc_msgram_ioh, (off)))
#define	MWRITE4(sc, off, val) \
	bus_space_write_4((sc)->sc_iot, (sc)->sc_msgram_ioh, (off), (val))

static uint16_t
qg_le16(const uint8_t *p)
{
	return ((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t
qg_le32(const uint8_t *p)
{
	return ((uint32_t)p[0] | ((uint32_t)p[1] << 8) |
	    ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24));
}

static void
qg_put16le(uint8_t *p, uint16_t v)
{
	p[0] = v & 0xff;
	p[1] = (v >> 8) & 0xff;
}

static void
qg_put32le(uint8_t *p, uint32_t v)
{
	p[0] = v & 0xff;
	p[1] = (v >> 8) & 0xff;
	p[2] = (v >> 16) & 0xff;
	p[3] = (v >> 24) & 0xff;
}

/*
 * Ring the RPM doorbell.  Preferred path is the weak qcapcs8998
 * hook; fallback is the direct irq-reg-base write from stock DT.
 * Only the fallback write is unconditional MMIO; see the header
 * contract for the context requirements placed on the hook.
 */
static int
qglinkrpm_kick(struct qglinkrpm_softc *sc)
{
	int rv;

	if (qcapcs8998_kick != NULL) {
		rv = qcapcs8998_kick(0);
		if (rv == 0)
			return (0);
		if (!sc->sc_kick_warned) {
			sc->sc_kick_warned = 1;
			printf("%s: qcapcs8998_kick(0) = %d, %s\n",
			    sc->sc_dev.dv_xname, rv,
			    sc->sc_has_kick_reg ? "direct write fallback" :
			    "no fallback, kick failing");
		}
	}
	if (sc->sc_has_kick_reg) {
		bus_space_write_4(sc->sc_iot, sc->sc_kick_ioh, 0,
		    sc->sc_kick_mask);
		return (0);
	}
	if (!sc->sc_kick_warned) {
		sc->sc_kick_warned = 1;
		printf("%s: no APCS kick path (no qcapcs8998 hook, "
		    "no irq-reg-base reg)\n", sc->sc_dev.dv_xname);
	}
	return (ENXIO);
}

/* Bytes available in the RPM->AP fifo (head - tail, wrapping). */
static uint32_t
qglinkrpm_rx_avail(struct qglinkrpm_softc *sc)
{
	uint32_t head, tail;

	head = MREAD4(sc, sc->sc_rx_off + 4);
	tail = MREAD4(sc, sc->sc_rx_off);
	if (head >= sc->sc_rx_len || tail >= sc->sc_rx_len)
		return (0);	/* corrupt pointers: caller logs */
	if (head < tail)
		return (sc->sc_rx_len - tail + head);
	return (head - tail);
}

/* Bytes available in the AP->RPM fifo (Linux tx_avail formula). */
static uint32_t
qglinkrpm_tx_avail(struct qglinkrpm_softc *sc)
{
	uint32_t head, tail;

	head = MREAD4(sc, sc->sc_tx_off + 4);
	tail = MREAD4(sc, sc->sc_tx_off);
	if (head >= sc->sc_tx_len || tail >= sc->sc_tx_len)
		return (0);
	if (tail <= head)
		return (sc->sc_tx_len - head + tail);
	return (tail - head);
}

/*
 * Copy `count' fifo bytes starting `offset' bytes past tail.
 * Word-granular (the fifo is MMIO words); a trailing partial
 * word is taken from the low bytes of its little-endian word.
 * Caller guarantees offset+count <= rx fifo avail.
 */
static void
qglinkrpm_rx_peek(struct qglinkrpm_softc *sc, uint8_t *dst,
    uint32_t offset, size_t count)
{
	uint32_t pos, w;

	pos = (MREAD4(sc, sc->sc_rx_off) + offset) % sc->sc_rx_len;
	while (count >= 4) {
		w = MREAD4(sc, sc->sc_rx_off + QGLINK_FIFO_HDR + pos);
		memcpy(dst, &w, 4);
		dst += 4;
		count -= 4;
		pos += 4;
		if (pos >= sc->sc_rx_len)
			pos -= sc->sc_rx_len;
	}
	if (count > 0) {
		w = MREAD4(sc, sc->sc_rx_off + QGLINK_FIFO_HDR + pos);
		memcpy(dst, &w, count);
	}
}

/* Advance the RX tail by `count' bytes, wrapping at fifo length. */
static void
qglinkrpm_rx_advance(struct qglinkrpm_softc *sc, size_t count)
{
	uint32_t tail;

	tail = MREAD4(sc, sc->sc_rx_off);
	tail = (tail + count) % sc->sc_rx_len;
	MWRITE4(sc, sc->sc_rx_off, tail);
}

/*
 * Write one word multiple into the TX fifo at `head', returning
 * the wrapped next head.  `count' must be a multiple of 4 except
 * for the final partial word, which is zero-padded in its word.
 */
static int
qglinkrpm_tx_write_one(struct qglinkrpm_softc *sc, uint32_t head,
    const uint8_t *src, size_t count, uint32_t *out_head)
{
	uint32_t w;

	if (head >= sc->sc_tx_len || (head & 3) != 0)
		return (EINVAL);
	while (count >= 4) {
		memcpy(&w, src, 4);
		MWRITE4(sc, sc->sc_tx_off + QGLINK_FIFO_HDR + head, w);
		src += 4;
		count -= 4;
		head += 4;
		if (head >= sc->sc_tx_len)
			head -= sc->sc_tx_len;
	}
	if (count > 0) {
		w = 0;
		memcpy(&w, src, count);
		MWRITE4(sc, sc->sc_tx_off + QGLINK_FIFO_HDR + head, w);
		head += 4;
		if (head >= sc->sc_tx_len)
			head -= sc->sc_tx_len;
	}
	*out_head = head;
	return (0);
}

/*
 * Write hdr+data into the TX fifo and publish the new head, but
 * do not kick (caller kicks, as Linux separates write/kick).
 * The unaligned payload tail is parked in a zero padding chunk
 * so the whole frame occupies ALIGN(hlen+dlen, 8) fifo bytes.
 */
static int
qglinkrpm_tx_write(struct qglinkrpm_softc *sc, const uint8_t *hdr,
    size_t hlen, const uint8_t *data, size_t dlen)
{
	uint8_t padding[8];
	size_t aligned_dlen, pad, tlen;
	uint32_t head;
	int rv;

	if ((hlen & 3) != 0)
		return (EINVAL);	/* headers here are 8/16 bytes */
	if (hlen + dlen >= sc->sc_tx_len)
		return (EINVAL);
	memset(padding, 0, sizeof(padding));
	aligned_dlen = dlen & ~3U;
	if (aligned_dlen != dlen)
		memcpy(padding, data + aligned_dlen, dlen - aligned_dlen);

	head = MREAD4(sc, sc->sc_tx_off + 4);
	rv = qglinkrpm_tx_write_one(sc, head, hdr, hlen, &head);
	if (rv != 0)
		return (rv);
	if (aligned_dlen > 0) {
		rv = qglinkrpm_tx_write_one(sc, head, data, aligned_dlen,
		    &head);
		if (rv != 0)
			return (rv);
	}
	tlen = hlen + dlen;
	pad = QG_ALIGN8(tlen) - (tlen & ~3U);
	if (pad > 0) {
		rv = qglinkrpm_tx_write_one(sc, head, padding, pad, &head);
		if (rv != 0)
			return (rv);
	}
	MWRITE4(sc, sc->sc_tx_off + 4, head);
	return (0);
}

/*
 * Bounded wait for `need' bytes of TX fifo space.  Sends one
 * READ_NOTIF if the fifo stays full (Linux flow control), then
 * polls with a hard cap; never called from interrupt context.
 */
static int
qglinkrpm_tx_wait(struct qglinkrpm_softc *sc, size_t need)
{
	uint8_t hdr[8];
	int i, notified = 0;

	if (need >= sc->sc_tx_len)
		return (EINVAL);
	for (i = 0; i < QGLINK_TX_POLLS; i++) {
		if (qglinkrpm_tx_avail(sc) >= need)
			return (0);
		if (!notified) {
			notified = 1;
			memset(hdr, 0, sizeof(hdr));
			qg_put16le(hdr, QGLINK_CMD_READ_NOTIF);
			if (qglinkrpm_tx_write(sc, hdr, sizeof(hdr),
			    NULL, 0) == 0)
				(void)qglinkrpm_kick(sc);
		}
		delay(1000);
	}
	printf("%s: TX fifo space timeout (need %u, have %u)\n",
	    sc->sc_dev.dv_xname, (unsigned int)need,
	    qglinkrpm_tx_avail(sc));
	return (ETIMEDOUT);
}

/* Send one GLINK control frame (header only cmds and OPEN). */
static int
qglinkrpm_send_ctrl(struct qglinkrpm_softc *sc, uint16_t cmd,
    uint16_t param1, uint32_t param2, const uint8_t *data, size_t dlen)
{
	uint8_t hdr[8];
	int rv;

	memset(hdr, 0, sizeof(hdr));
	qg_put16le(hdr + 0, cmd);
	qg_put16le(hdr + 2, param1);
	qg_put32le(hdr + 4, param2);
	rv = qglinkrpm_tx_wait(sc, sizeof(hdr) + dlen);
	if (rv != 0)
		return (rv);
	rv = qglinkrpm_tx_write(sc, hdr, sizeof(hdr), data, dlen);
	if (rv != 0)
		return (rv);
	printf("%s: tx cmd=%u param1=%u param2=%u plen=%u\n",
	    sc->sc_dev.dv_xname, cmd, param1, param2, (unsigned int)dlen);
	return (qglinkrpm_kick(sc));
}

static int
qglinkrpm_send_version(struct qglinkrpm_softc *sc)
{
	sc->sc_version_sends++;
	return (qglinkrpm_send_ctrl(sc, QGLINK_CMD_VERSION,
	    QGLINK_VERSION, sc->sc_features, NULL, 0));
}

/* OPEN_ACK, but only when both halves of the open dance are in. */
static void
qglinkrpm_maybe_open_ack(struct qglinkrpm_softc *sc, int from_irq)
{
	if (sc->sc_open_ack_sent || !sc->sc_open_ack || !sc->sc_open_req)
		return;
	if (from_irq) {
		/* v0: never TX a reply from hard interrupt (header). */
		printf("%s: OPEN complete rcid=%u; OPEN_ACK deferred "
		    "(IRQ context, not sent in v0)\n",
		    sc->sc_dev.dv_xname, sc->sc_rcid);
		return;
	}
	if (qglinkrpm_send_ctrl(sc, QGLINK_CMD_OPEN_ACK, sc->sc_rcid, 0,
	    NULL, 0) == 0) {
		sc->sc_open_ack_sent = 1;
		sc->sc_tx_ready = 1;
	}
}

/* Dump a delivered (reassembled) data message.  Log-only in v0. */
static void
qglinkrpm_rx_deliver(struct qglinkrpm_softc *sc, int from_irq)
{
	unsigned int i, n;

	if (from_irq)
		return;	/* routine logging stays out of hard IRQ */

	n = sc->sc_rxbuf_len < 32 ? (unsigned int)sc->sc_rxbuf_len : 32;
	printf("%s: rx data len=%u first=%u:",
	    sc->sc_dev.dv_xname, (unsigned int)sc->sc_rxbuf_len, n);
	for (i = 0; i < n; i++)
		printf(" %02x", sc->sc_rxbuf[i]);
	printf("\n");
}

/*
 * Handle one RX frame.  Returns 1 if a frame was consumed, 0 if
 * the fifo is empty, -1 if more bytes are needed (EAGAIN: stop
 * draining this pass, do not advance).  Control replies are sent
 * only when from_irq is 0.
 */
static int
qglinkrpm_rx_frame(struct qglinkrpm_softc *sc, int from_irq)
{
	uint8_t hdr[8];
	uint16_t cmd, param1;
	uint32_t param2, avail, chunk, left, nlen;

	avail = qglinkrpm_rx_avail(sc);
	if (avail < 8)
		return (0);
	qglinkrpm_rx_peek(sc, hdr, 0, 8);
	cmd = qg_le16(hdr);
	param1 = qg_le16(hdr + 2);
	param2 = qg_le32(hdr + 4);
	if (!from_irq)
		printf("%s: rx cmd=%u param1=%u param2=%u avail=%u\n",
		    sc->sc_dev.dv_xname, cmd, param1, param2, avail);

	switch (cmd) {
	case QGLINK_CMD_VERSION:
		qglinkrpm_rx_advance(sc, 8);
		if (param1 == 0) {
			sc->sc_version_failed = 1;
			printf("%s: VERSION 0: negotiation failure\n",
			    sc->sc_dev.dv_xname);
		} else if (param1 == QGLINK_VERSION) {
			sc->sc_version_seen = 1;
			sc->sc_features &= param2;
			if (!from_irq)
				(void)qglinkrpm_send_ctrl(sc,
				    QGLINK_CMD_VERSION_ACK, QGLINK_VERSION,
				    sc->sc_features, NULL, 0);
		} else {
			sc->sc_version_seen = 1;
			if (!from_irq)
				(void)qglinkrpm_send_ctrl(sc,
				    QGLINK_CMD_VERSION_ACK, QGLINK_VERSION,
				    sc->sc_features, NULL, 0);
		}
		return (1);

	case QGLINK_CMD_VERSION_ACK:
		qglinkrpm_rx_advance(sc, 8);
		if (param1 == 0) {
			sc->sc_version_failed = 1;
			printf("%s: VERSION_ACK 0: negotiation failure\n",
			    sc->sc_dev.dv_xname);
			return (1);
		}
		sc->sc_version_ack_seen = 1;
		if (param1 == QGLINK_VERSION && param2 == sc->sc_features)
			return (1);	/* negotiated */
		sc->sc_features &= param2;
		if (!from_irq &&
		    sc->sc_version_sends < QGLINK_VERSION_SENDS_MAX) {
			printf("%s: VERSION_ACK v%u feat=%u: re-offer\n",
			    sc->sc_dev.dv_xname, param1, param2);
			(void)qglinkrpm_send_version(sc);
		}
		return (1);

	case QGLINK_CMD_OPEN: {
		char name[QGLINK_NAME_SIZE + 1];

		nlen = param2 & 0xffff;
		if (nlen == 0 || nlen > QGLINK_NAME_SIZE) {
			printf("%s: OPEN bad name_len %u, drain stopped\n",
			    sc->sc_dev.dv_xname, nlen);
			return (-1);
		}
		if (avail < QG_ALIGN8(8 + nlen))
			return (-1);	/* payload not fully here yet */
		memset(name, 0, sizeof(name));
		qglinkrpm_rx_peek(sc, (uint8_t *)name, 8, nlen);
		name[sizeof(name) - 1] = '\0';
		qglinkrpm_rx_advance(sc, QG_ALIGN8(8 + nlen));
		sc->sc_rcid = param1;
		strlcpy(sc->sc_remote_name, name, sizeof(sc->sc_remote_name));
		printf("%s: OPEN rcid=%u name='%s'\n",
		    sc->sc_dev.dv_xname, param1, name);
		if (strcmp(name, QGLINK_CHAN_NAME) == 0) {
			sc->sc_open_req = 1;
			qglinkrpm_maybe_open_ack(sc, from_irq);
		} else {
			printf("%s: OPEN for unknown channel (v0: "
			    "%s only), not acking\n",
			    sc->sc_dev.dv_xname, QGLINK_CHAN_NAME);
		}
		return (1);
	}

	case QGLINK_CMD_OPEN_ACK:
		qglinkrpm_rx_advance(sc, 8);
		if (param1 == sc->sc_lcid) {
			sc->sc_open_ack = 1;
			qglinkrpm_maybe_open_ack(sc, from_irq);
		} else {
			printf("%s: OPEN_ACK for unexpected lcid %u\n",
			    sc->sc_dev.dv_xname, param1);
		}
		return (1);

	case QGLINK_CMD_TX_DATA:
	case QGLINK_CMD_TX_DATA_CONT: {
		uint8_t extra[8];
		int keep;

		if (avail < 16)
			return (-1);
		qglinkrpm_rx_peek(sc, extra, 8, 8);
		chunk = qg_le32(extra);
		left = qg_le32(extra + 4);
		if (16U + chunk > avail)
			return (-1);	/* chunk not fully here yet */
		keep = (!sc->sc_rxbuf_drop &&
		    (sc->sc_rcid == 0 || param1 == sc->sc_rcid));
		if (keep && sc->sc_rxbuf_len + chunk <= QGLINK_RXBUF_SIZE) {
			qglinkrpm_rx_peek(sc, sc->sc_rxbuf + sc->sc_rxbuf_len,
			    16, chunk);
			sc->sc_rxbuf_len += chunk;
		} else if (left > 0 || chunk > 0) {
			/* Oversize / wrong cid: drop to end of message. */
			if (!sc->sc_rxbuf_drop)
				printf("%s: rx data chunk=%u left=%u "
				    "dropped (v0 buf %u)\n",
				    sc->sc_dev.dv_xname, chunk, left,
				    QGLINK_RXBUF_SIZE);
			sc->sc_rxbuf_drop = 1;
		}
		qglinkrpm_rx_advance(sc, QG_ALIGN8(16 + chunk));
		if (left == 0) {
			if (!sc->sc_rxbuf_drop && sc->sc_rxbuf_len > 0)
				qglinkrpm_rx_deliver(sc, from_irq);
			sc->sc_rxbuf_len = 0;
			sc->sc_rxbuf_drop = 0;
		}
		return (1);
	}

	case QGLINK_CMD_CLOSE:
		qglinkrpm_rx_advance(sc, 8);
		printf("%s: CLOSE rcid=%u (channel torn down)\n",
		    sc->sc_dev.dv_xname, param1);
		sc->sc_open_req = 0;
		sc->sc_open_ack_sent = 0;
		sc->sc_tx_ready = 0;
		return (1);

	case QGLINK_CMD_CLOSE_ACK:
		qglinkrpm_rx_advance(sc, 8);
		printf("%s: CLOSE_ACK lcid=%u\n",
		    sc->sc_dev.dv_xname, param1);
		return (1);

	case QGLINK_CMD_READ_NOTIF:
		qglinkrpm_rx_advance(sc, 8);
		/* Doorbell re-kick only; safe in both contexts. */
		(void)qglinkrpm_kick(sc);
		return (1);

	case QGLINK_CMD_INTENT: {
		uint32_t mlen;

		if (param2 > 128) {
			printf("%s: INTENT count %u bogus, drain stopped\n",
			    sc->sc_dev.dv_xname, param2);
			return (-1);
		}
		mlen = 8 + param2 * 8;
		if (avail < mlen)
			return (-1);
		qglinkrpm_rx_advance(sc, QG_ALIGN8(mlen));
		printf("%s: INTENT count=%u dropped (intentless edge)\n",
		    sc->sc_dev.dv_xname, param2);
		return (1);
	}

	case QGLINK_CMD_RX_DONE:
	case QGLINK_CMD_RX_DONE_W_REUSE:
	case QGLINK_CMD_RX_INTENT_REQ:
	case QGLINK_CMD_RX_INTENT_REQ_ACK:
	case QGLINK_CMD_SIGNALS:
		qglinkrpm_rx_advance(sc, 8);
		printf("%s: cmd %u param1=%u param2=%u logged+dropped\n",
		    sc->sc_dev.dv_xname, cmd, param1, param2);
		return (1);

	default:
		/* v0 divergence (header note 4): skip one aligned word. */
		qglinkrpm_rx_advance(sc, 8);
		sc->sc_badframes++;
		printf("%s: unknown rx cmd=%u, skipped 8 bytes "
		    "(badframes=%d)\n",
		    sc->sc_dev.dv_xname, cmd, sc->sc_badframes);
		return (1);
	}
}

/* Drain at most QGLINK_DRAIN_MAX frames; returns frames consumed. */
static int
qglinkrpm_rx_drain(struct qglinkrpm_softc *sc, int from_irq)
{
	int i, rv, consumed = 0;

	for (i = 0; i < QGLINK_DRAIN_MAX; i++) {
		rv = qglinkrpm_rx_frame(sc, from_irq);
		if (rv <= 0)
			break;
		consumed++;
	}
	return (consumed);
}

/*
 * RX interrupt entry (OpenBSD handler signature).  Used both as
 * the qcapcs8998_register_rx() callback and as the DT interrupt
 * handler.  Drains/logs only; never transmits a control reply.
 */
int
qglinkrpm_intr(void *arg)
{
	struct qglinkrpm_softc *sc = arg;

	if (qglinkrpm_rx_avail(sc) < 8)
		return (0);
	(void)qglinkrpm_rx_drain(sc, 1);
	return (1);
}

/*
 * Send one GLINK data message on the rpm_requests channel
 * (intentless TX_DATA, iid=0, 8 KiB chunks).  This is the
 * transport entry point the SMD-RPM client will call in the
 * next phase; the v0 probe never calls it (header note 1), so
 * no votes can be cast by this version.  Poll/thread context
 * only (bounded busy-wait in qglinkrpm_tx_wait()); returns
 * ENXIO until the OPEN handshake has completed in both
 * directions and our OPEN_ACK has been sent.
 */
int
qglinkrpm_tx_data(struct qglinkrpm_softc *sc, const void *data,
    size_t len)
{
	uint8_t hdr[16];
	size_t off, chunk;
	int rv;

	if (data == NULL || len == 0)
		return (EINVAL);
	if (!sc->sc_tx_ready)
		return (ENXIO);
	for (off = 0; off < len; off += chunk) {
		chunk = len - off;
		if (chunk > QGLINK_TX_CHUNK)
			chunk = QGLINK_TX_CHUNK;
		memset(hdr, 0, sizeof(hdr));
		qg_put16le(hdr + 0,
		    off == 0 ? QGLINK_CMD_TX_DATA : QGLINK_CMD_TX_DATA_CONT);
		qg_put16le(hdr + 2, sc->sc_lcid);
		qg_put32le(hdr + 4, 0);	/* iid: intentless */
		qg_put32le(hdr + 8, (uint32_t)chunk);
		qg_put32le(hdr + 12, (uint32_t)(len - off - chunk));
		rv = qglinkrpm_tx_wait(sc, sizeof(hdr) + chunk);
		if (rv != 0)
			return (rv);
		rv = qglinkrpm_tx_write(sc, hdr, sizeof(hdr),
		    (const uint8_t *)data + off, chunk);
		if (rv != 0)
			return (rv);
		rv = qglinkrpm_kick(sc);
		if (rv != 0)
			return (rv);
	}
	return (0);
}

int
qglinkrpm_match(struct device *parent, void *match, void *aux)
{
	struct fdt_attach_args *faa = aux;

	/* Stock taimen spelling and upstream Linux spelling (header). */
	return (OF_is_compatible(faa->fa_node, "qcom,glink-rpm-native-xprt") ||
	    OF_is_compatible(faa->fa_node, "qcom,glink-rpm"));
}

/*
 * Index of `want' in the node's reg-names list, or `fallback'
 * when reg-names is absent/unparseable.  Bounded stack parse.
 */
static int
qglinkrpm_reg_index(int node, const char *want, int fallback)
{
	char names[128];
	int len, idx;
	char *p, *end;

	len = OF_getprop(node, "reg-names", names, sizeof(names));
	if (len <= 0)
		return (fallback);
	end = names + len;
	idx = 0;
	for (p = names; p < end; p += strlen(p) + 1) {
		if (p + strlen(p) >= end)
			break;	/* unterminated tail string: stop */
		if (strcmp(p, want) == 0)
			return (idx);
		idx++;
		if (idx > 16)
			break;
	}
	return (fallback);
}

void
qglinkrpm_attach(struct device *parent, struct device *self, void *aux)
{
	struct qglinkrpm_softc *sc = (struct qglinkrpm_softc *)self;
	struct fdt_attach_args *faa = aux;
	struct fdt_reg reg;
	uint32_t toc[QGLINK_TOC_SIZE / 4];
	uint32_t magic, count, i, toc_off;
	uint32_t tx_head0, tx_tail0, rx_head0, rx_tail0;
	int msgram_idx, kick_idx, node, rv, hooked;

	sc->sc_lcid = QGLINK_LCID;
	sc->sc_features = QGLINK_FEATURES;

	/* --- locate msg-ram: reg[msgram], or rpm-msg-ram phandle --- */
	node = faa->fa_node;
	msgram_idx = qglinkrpm_reg_index(node, "msgram", 0);
	if (msgram_idx < faa->fa_nreg) {
		reg.addr = faa->fa_reg[msgram_idx].addr;
		reg.size = faa->fa_reg[msgram_idx].size;
	} else {
		uint32_t phandle;
		void *fnode;

		phandle = OF_getpropint(node, "qcom,rpm-msg-ram", 0);
		fnode = fdt_find_phandle(phandle);
		if (fnode == NULL || fdt_get_reg(fnode, 0, &reg) != 0) {
			printf(": no msg-ram (no msgram reg, no "
			    "qcom,rpm-msg-ram phandle)\n");
			return;
		}
	}
	if (reg.size < QGLINK_TOC_SIZE + QGLINK_FIFO_HDR) {
		printf(": msg-ram window too small (%u)\n",
		    (unsigned int)reg.size);
		return;
	}

	sc->sc_iot = faa->fa_iot;
	if (bus_space_map(sc->sc_iot, reg.addr, reg.size, 0,
	    &sc->sc_msgram_ioh)) {
		printf(": can't map msg-ram\n");
		return;
	}
	sc->sc_msgram_size = reg.size;
	printf(": msg-ram %llx/%llx\n",
	    (unsigned long long)reg.addr, (unsigned long long)reg.size);

	/* --- optional direct kick window (stock reg[irq-reg-base]) --- */
	node = faa->fa_node;
	kick_idx = qglinkrpm_reg_index(node, "irq-reg-base", 1);
	if (kick_idx < faa->fa_nreg &&
	    faa->fa_reg[kick_idx].size >= 4 &&
	    !(kick_idx == msgram_idx &&
	    reg.addr == faa->fa_reg[kick_idx].addr)) {
		if (bus_space_map(sc->sc_iot, faa->fa_reg[kick_idx].addr,
		    faa->fa_reg[kick_idx].size, 0, &sc->sc_kick_ioh) == 0) {
			sc->sc_has_kick_reg = 1;
			sc->sc_kick_mask = OF_getpropint(node,
			    "qcom,irq-mask", 1);
			if (sc->sc_kick_mask == 0)
				sc->sc_kick_mask = 1;
		} else {
			printf("%s: can't map irq-reg-base, kick via "
			    "qcapcs8998 hook only\n", sc->sc_dev.dv_xname);
		}
	}

	/* --- TOC parse + dump (no writes yet) --- */
	toc_off = reg.size - QGLINK_TOC_SIZE;
	for (i = 0; i < QGLINK_TOC_SIZE / 4; i++)
		toc[i] = MREAD4(sc, toc_off + i * 4);
	magic = toc[0];
	count = toc[1];
	printf("%s: TOC magic=%08x count=%u\n",
	    sc->sc_dev.dv_xname, magic, count);
	if (magic != QGLINK_TOC_MAGIC) {
		printf("%s: TOC magic mismatch (expected %08x), "
		    "probe stops (no writes)\n",
		    sc->sc_dev.dv_xname, QGLINK_TOC_MAGIC);
		return;
	}
	if (count > QGLINK_TOC_MAXENTRIES) {
		printf("%s: TOC count %u > max %u, probe stops\n",
		    sc->sc_dev.dv_xname, count, QGLINK_TOC_MAXENTRIES);
		return;
	}
	for (i = 0; i < count; i++) {
		uint32_t id, off, size;
		const char *which;

		id = toc[2 + i * 3];
		off = toc[3 + i * 3];
		size = toc[4 + i * 3];
		which = "";
		if (id == QGLINK_FIFO_RX_ID)
			which = " (r2ap: RPM->AP)";
		else if (id == QGLINK_FIFO_TX_ID)
			which = " (ap2r: AP->RPM)";
		printf("%s: TOC[%u] id=%08x off=%u size=%u%s\n",
		    sc->sc_dev.dv_xname, i, id, off, size, which);
		if (off > reg.size || size > reg.size - off ||
		    size < QGLINK_FIFO_HDR + 8 ||
		    (uint64_t)off + QGLINK_FIFO_HDR + size > reg.size ||
		    (size & 3) != 0) {
			printf("%s: TOC[%u] invalid geometry, skipped\n",
			    sc->sc_dev.dv_xname, i);
			continue;
		}
		if (id == QGLINK_FIFO_RX_ID) {
			sc->sc_rx_off = off;
			sc->sc_rx_len = size;
		} else if (id == QGLINK_FIFO_TX_ID) {
			sc->sc_tx_off = off;
			sc->sc_tx_len = size;
		}
	}
	if (sc->sc_rx_len == 0 || sc->sc_tx_len == 0) {
		printf("%s: TOC missing ap2r/r2ap fifo, probe stops "
		    "(no writes)\n", sc->sc_dev.dv_xname);
		return;
	}
	printf("%s: fifo rx off=%u len=%u, tx off=%u len=%u\n",
	    sc->sc_dev.dv_xname, sc->sc_rx_off, sc->sc_rx_len,
	    sc->sc_tx_off, sc->sc_tx_len);

	tx_tail0 = MREAD4(sc, sc->sc_tx_off);
	tx_head0 = MREAD4(sc, sc->sc_tx_off + 4);
	rx_tail0 = MREAD4(sc, sc->sc_rx_off);
	rx_head0 = MREAD4(sc, sc->sc_rx_off + 4);
	printf("%s: fifo pre-reset tx head=%u tail=%u, "
	    "rx head=%u tail=%u (rx avail=%u)\n",
	    sc->sc_dev.dv_xname, tx_head0, tx_tail0, rx_head0, rx_tail0,
	    qglinkrpm_rx_avail(sc));

	/*
	 * Linux probe parity: the only fifo writes in v0 besides
	 * frame transmission.  Any ABL-left frames are discarded
	 * here; the pre-reset dump above is the v0 evidence for
	 * whether that assumption holds on hardware.
	 */
	MWRITE4(sc, sc->sc_tx_off + 4, 0);
	MWRITE4(sc, sc->sc_rx_off, 0);

	/* --- drain anything already queued (e.g. peer VERSION) --- */
	(void)qglinkrpm_rx_drain(sc, 0);

	/* --- VERSION exchange (bounded poll) --- */
	rv = qglinkrpm_send_version(sc);
	if (rv != 0)
		printf("%s: send VERSION failed (%d)\n",
		    sc->sc_dev.dv_xname, rv);
	for (i = 0; i < QGLINK_VERSION_POLLS; i++) {
		(void)qglinkrpm_rx_drain(sc, 0);
		if (sc->sc_version_ack_seen || sc->sc_version_failed)
			break;
		delay(1000);
	}
	printf("%s: VERSION result ack=%d seen=%d failed=%d "
	    "features=%u polls=%u\n",
	    sc->sc_dev.dv_xname, sc->sc_version_ack_seen,
	    sc->sc_version_seen, sc->sc_version_failed,
	    sc->sc_features, i);
	if (sc->sc_version_failed) {
		printf("%s: probe stops after VERSION failure "
		    "(no OPEN, no votes)\n", sc->sc_dev.dv_xname);
		return;
	}

	/* --- OPEN rpm_requests (bounded poll, no TX_DATA) --- */
	{
		uint8_t name[QGLINK_NAME_SIZE];
		size_t nlen;

		memset(name, 0, sizeof(name));
		nlen = strlen(QGLINK_CHAN_NAME) + 1;	/* incl. NUL */
		memcpy(name, QGLINK_CHAN_NAME, nlen);
		rv = qglinkrpm_send_ctrl(sc, QGLINK_CMD_OPEN,
		    sc->sc_lcid, (uint32_t)nlen, name, nlen);
		if (rv != 0)
			printf("%s: send OPEN failed (%d)\n",
			    sc->sc_dev.dv_xname, rv);
	}
	for (i = 0; i < QGLINK_OPEN_POLLS; i++) {
		(void)qglinkrpm_rx_drain(sc, 0);
		if (sc->sc_open_ack_sent)
			break;
		delay(1000);
	}
	(void)qglinkrpm_rx_drain(sc, 0);
	printf("%s: OPEN result lcid=%u rcid=%u ack=%d req=%d "
	    "remote='%s' ack_sent=%d polls=%u\n",
	    sc->sc_dev.dv_xname, sc->sc_lcid, sc->sc_rcid,
	    sc->sc_open_ack, sc->sc_open_req, sc->sc_remote_name,
	    sc->sc_open_ack_sent, i);

	/*
	 * --- RX interrupt hook (only now that the poll is done) ---
	 * Preferred: register with qcapcs8998 if linked (weak hook,
	 * header contract).  Fallback: DT interrupts[0] (SPI168).
	 * Either way the handler drains/logs only in v0.
	 */
	hooked = 0;
	if (qcapcs8998_register_rx != NULL) {
		rv = qcapcs8998_register_rx(qglinkrpm_intr, sc);
		if (rv == 0) {
			hooked = 1;
			printf("%s: RX via qcapcs8998_register_rx hook\n",
			    sc->sc_dev.dv_xname);
		} else {
			printf("%s: qcapcs8998_register_rx = %d, "
			    "falling back to DT interrupt\n",
			    sc->sc_dev.dv_xname, rv);
		}
	}
	if (!hooked) {
		if (faa->fa_nintr < 1) {
			printf("%s: no DT interrupt and no APCS hook: "
			    "RX stays polled-out (probe only)\n",
			    sc->sc_dev.dv_xname);
		} else {
			sc->sc_ih = fdt_intr_establish_idx(faa->fa_node, 0,
			    IPL_TTY, qglinkrpm_intr, sc,
			    sc->sc_dev.dv_xname);
			if (sc->sc_ih == NULL)
				printf("%s: can't establish DT interrupt\n",
				    sc->sc_dev.dv_xname);
			else
				printf("%s: RX via DT interrupt\n",
				    sc->sc_dev.dv_xname);
		}
	}

	printf("%s: probe v0 done (VERSION ack=%d, OPEN ack=%d "
	    "req=%d rcid=%u, no SMD-RPM votes sent)\n",
	    sc->sc_dev.dv_xname, sc->sc_version_ack_seen,
	    sc->sc_open_ack, sc->sc_open_req, sc->sc_rcid);
}
