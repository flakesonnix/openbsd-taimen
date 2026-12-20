/* Copyright (c) 2026 Lucy <l+openbsd@gelbetasse.org> */
/*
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
 * Synopsys DWC3 USB peripheral (device-mode) driver + CDC ACM class,
 * minimal polled implementation for MSM8998 (taimen) bring-up.
 *
 * Scope (v0, deliberately small):
 *  - HS-only operation (QUSB2 UTMI path; SS/QMP deferred).
 *  - Polled event handling (no IRQ yet): callers drain events from
 *    tty read/write paths; attach arms EP0 and connects.
 *  - EP0 control transfers (standard + CDC class requests) and one
 *    bulk IN / bulk OUT pair carrying a CDC ACM tty.
 *  - All waits bounded; no unbounded spins anywhere.
 *
 * Register facts: Linux drivers/usb/dwc3/core.h, gadget.c, ep0.c
 * (see research/c12-dwc3-registers.md).  Descriptor bytes:
 * research/c12-cdc-acm.md (VID 0x1209 PID 0x0001 = pid.codes TEST
 * PID; claim a real PID before any redistribution).
 */
#include <sys/param.h>
#include <sys/systm.h>
#include <sys/device.h>
#include <sys/kernel.h>
#include <sys/malloc.h>
#include <sys/tty.h>
#include <sys/conf.h>
#include <sys/fcntl.h>
#include <sys/proc.h>
#include <sys/signalvar.h>
#include <sys/timeout.h>
#include <machine/bus.h>
#include <machine/fdt.h>
#include <dev/ofw/openfirm.h>
#include <dev/ofw/fdt.h>
#include <dev/ofw/ofw_clock.h>
#include <dev/ofw/ofw_misc.h>

#define DWC3_GCTL		0xc110
#define DWC3_GSNPSID		0xc120
#define DWC3_GHWPARAMS0		0xc140
#define DWC3_GHWPARAMS3		0xc14c
#define DWC3_GUSB2PHYCFG0	0xc200
#define DWC3_GUSB3PIPECTL0	0xc2c0
#define DWC3_GRXTHRCFG		0xc10c
#define DWC3_GEVNTADRLO0	0xc400
#define DWC3_GEVNTADRHI0	0xc404
#define DWC3_GEVNTSIZ0		0xc408
#define DWC3_GEVNTCOUNT0	0xc40c
#define DWC3_DCFG		0xc700
#define DWC3_DCTL		0xc704
#define DWC3_DEVTEN		0xc708
#define DWC3_DSTS		0xc70c
#define DWC3_DALEPENA		0xc720
#define DWC3_DEV_IMOD0		0xca00
#define DWC3_EP_CMD_BASE	0xc800

#define DWC3_GCTL_PRTCAPDIR_DEVICE	(2U << 12)
#define DWC3_GCTL_PRTCAPDIR_MASK		(3U << 12)
#define DWC3_GUSB2PHYCFG_SUSPHY		(1U << 6)
#define DWC3_GUSB2PHYCFG_PHYIF_UTMIW	(1U << 3)
#define DWC3_GUSB2PHYCFG_TRDTIM(n)	(((n) & 0xf) << 10)
/* UTMIW personality (Linux core.h): 16-bit UTMI = PHYIF(1) + TRDTIM(5).
 * Both fields must be mask-cleared before being set (Linux
 * dwc3_hs_phy_setup); OR-ing TRDTIM(5) over a reset value of e.g. 9
 * would yield 13. */
#define DWC3_GUSB2PHYCFG_PHYIF_MASK	DWC3_GUSB2PHYCFG_PHYIF_UTMIW
#define DWC3_GUSB2PHYCFG_TRDTIM_MASK	(0xfU << 10)
#define DWC3_GUSB3PIPECTL_SUSPHY	(1U << 17)
#define DWC3_GUSB3PIPECTL_UX_EXIT_PX	(1U << 27)
#define DWC3_GHWPARAMS3_HSPHY_IFC_MASK	(3U << 2)
/* Qualcomm QSCRATCH (wrapper reg0 + 0xf8800; Linux dwc3-qcom.c). */
#define DWC3_QSCRATCH_BASE_OFF		0xf8800
#define DWC3_QSCRATCH_SIZE		0x400
#define DWC3_QSCRATCH_GENERAL_CFG	0x08
#define DWC3_QSCRATCH_HS_PHY_CTRL		0x10
#define DWC3_QSCRATCH_SS_PHY_CTRL		0x30
#define DWC3_QSCRATCH_PIPE_UTMI_CLK_SEL	(1U << 0)
#define DWC3_QSCRATCH_PIPE3_PHYSTATUS_SW	(1U << 3)
#define DWC3_QSCRATCH_PIPE_UTMI_CLK_DIS	(1U << 8)
#define DWC3_QSCRATCH_UTMI_OTG_VBUS_VALID	(1U << 20)
#define DWC3_QSCRATCH_LANE0_PWR_PRESENT	(1U << 24)
#define DWC3_QSCRATCH_SW_SESSVLD_SEL	(1U << 28)
#define DWC3_GRXTHRCFG_PKTCNTSEL	(1U << 29)
#define DWC3_DCFG_DEVADDR(a)		(((a) & 0x7f) << 3)
#define DWC3_DCFG_SPEED_HS		0
#define DWC3_DCFG_NUMP(n)		(((n) & 0x1f) << 17)
#define DWC3_DCTL_RUN_STOP		(1U << 31)
#define DWC3_DCTL_CSFTRST		(1U << 30)
#define DWC3_DCTL_CS_ACTIVE		(1U << 16)
/* Any DCTL RMW must clear ULSTCHNGREQ[8:5] first or the write is
 * interpreted as a link-state-change request (Linux
 * dwc3_gadget_dctl_write_safe). */
#define DWC3_DCTL_ULSTCHNGREQ_MASK	(0xfU << 5)
#define DWC3_DSTS_DEVCTRLHLT		(1U << 22)
#define DWC3_DSTS_CONNECTSPD_MASK	7U
#define DWC3_DSTS_SPEED_HS		0U
#define DWC3_DSTS_SPEED_FS		1U
#define DWC3_DSTS_SPEED_SS		4U
#define DWC3_DSTS_SPEED_SSPLUS		5U
#define DWC3_DEVTEN_DISC		(1U << 0)
#define DWC3_DEVTEN_USBRST		(1U << 1)
#define DWC3_DEVTEN_CONNECTDONE		(1U << 2)
#define DWC3_DEVTEN_ULSTCHNG		(1U << 3)
#define DWC3_DEVTEN_WKUP		(1U << 4)
#define DWC3_DEVTEN_CMDCPLT		(1U << 10)
#define DWC3_DEVTEN_OVFLOW		(1U << 11)
#define DWC3_GEVNTCOUNT_EHB		(1U << 31)
#define DWC3_GEVNTCOUNT_MASK		0xfffcU
#define DWC3_GEVNTSIZ_INTMASK		(1U << 31)

#define DWC3_DEPCMD_CMD(p)		((p) & 0xf)
#define DWC3_DEPCMD_CMDIOC		(1U << 8)
#define DWC3_DEPCMD_CMDBUSY		(1U << 10)
#define DWC3_DEPCMD_PARAM(p)		(((p) & 0x7f) << 16)
#define DWC3_DEPCMD_RSCIDX(p)		(((p) >> 16) & 0x7f)
#define DWC3_DEPCMD_STATUS(c)		(((c) >> 12) & 0xf)
#define DWC3_CMD_SETEPCONFIG		0x01
#define DWC3_CMD_SETTRANSFRESOURCE	0x02
#define DWC3_CMD_SETSTALL		0x04
#define DWC3_CMD_CLEARSTALL		0x05
#define DWC3_CMD_STARTTRANSFER		0x06
#define DWC3_CMD_ENDTRANSFER		0x08
#define DWC3_CMD_DEPSTARTCFG		0x09

#define DWC3_DEPCFG_TYPE(p)		(((p) & 3) << 1)
#define DWC3_DEPCFG_MPS(m)		(((m) & 0x7ff) << 3)
#define DWC3_DEPCFG_FIFO(n)		(((n) & 0x1f) << 17)
#define DWC3_DEPCFG_XFERCOMPLETE_EN	(1U << 8)
#define DWC3_DEPCFG_XFERNOTREADY_EN	(1U << 10)
#define DWC3_DEPCFG_EPNUM(n)		(((n) & 0x1f) << 25)

#define DWC3_TRB_CTRL_HWO		(1U << 0)
#define DWC3_TRB_CTRL_LST		(1U << 1)
#define DWC3_TRB_CTRL_CHN		(1U << 2)
#define DWC3_TRB_CTRL_CSP		(1U << 3)
#define DWC3_TRB_CTRL_TYPE(t)		(((t) & 0x3f) << 4)
#define DWC3_TRB_CTRL_ISP_IMI		(1U << 10)
#define DWC3_TRB_CTRL_IOC		(1U << 11)
#define DWC3_TRBCTL_NORMAL		1
#define DWC3_TRBCTL_CTRL_SETUP		2
#define DWC3_TRBCTL_CTRL_STATUS2		3
#define DWC3_TRBCTL_CTRL_STATUS3		4
#define DWC3_TRBCTL_CTRL_DATA		5
#define DWC3_TRBCTL_LINK		8
#define DWC3_TRB_SIZE_MAX		0xffffffU

#define DWC3_EVT_TYPE_DEV		0
#define DWC3_EVT_IS_EP(e)		(((e) & 1) != 0)
#define DWC3_EVT_DEVTYPE(e)		(((e) >> 8) & 0xf)
#define DWC3_EVT_EPNUM(e)		(((e) >> 1) & 0x1f)
#define DWC3_EVT_EPTYPE(e)		(((e) >> 6) & 0xf)
#define DWC3_EVT_STATUS(e)		(((e) >> 12) & 0xf)
#define DWC3_DEPEVT_XFERCOMPLETE		1
#define DWC3_DEPEVT_XFERNOTRDY		3
#define DWC3_EVTDEV_DISCONNECT		0
#define DWC3_EVTDEV_RESET		1
#define DWC3_EVTDEV_CONNECTDONE		2

#define DWC3_POLL_MAX			100000UL

/* Physical endpoints: 0=EP0-OUT, 1=EP0-IN, 2=bulk-OUT, 3=bulk-IN,
 * 4=notify-IN (logical interface endpoints 0,1,2 as below). */
#define DWC3_PHYS_EP0_OUT		0
#define DWC3_PHYS_EP0_IN		1
#define DWC3_PHYS_BULK_OUT		4	/* descriptor EP 0x02 */
#define DWC3_PHYS_BULK_IN		5	/* descriptor EP 0x82 */
#define DWC3_PHYS_NOTIFY_IN		3	/* descriptor EP 0x81 */
#define DWC3_EP_RING_TRBS		8

struct dwc3_trb {
	uint32_t		 dw_bpl;
	uint32_t		 dw_bph;
	uint32_t		 dw_size;
	uint32_t		 dw_ctrl;
} __packed;

struct dwc3_dma {
	caddr_t			va;
	bus_addr_t		 pa;
	bus_dmamap_t		 map;
	bus_dma_segment_t	 seg[1];
	int			 nseg;
};

struct dwc3dev_softc {
	struct device		 sc_dev;
	struct fdt_attach_args	*sc_faa;
	bus_space_tag_t		 sc_iot;
	bus_space_handle_t	 sc_ioh;
	bus_size_t		 sc_size;

	struct dwc3_dma		 sc_evbuf;	/* 4 KiB events */
	uint32_t		 sc_ev_rd;	/* byte read offset */
	struct dwc3_dma		 sc_ep0ring;	/* 4 TRBs */
	struct dwc3_dma		 sc_rings[3];	/* notify,bulk-in,bulk-out */
	struct dwc3_dma		 sc_ep0buf;	/* setup+data bounce 512B */
	struct dwc3_dma		 sc_bulkin[4];
	struct dwc3_dma		 sc_bulkout[2];
	int			 sc_rscidx[6];	/* by physical ep */

	/* EP0 state */
	int			 sc_ep0_state;
	uint8_t			 sc_setup[8];
	uint8_t			 sc_addr_pending;
	int			 sc_configured;
	uint16_t		 sc_line_coding[7];
	uint16_t		 sc_ctrl_line_state;

	struct tty		*sc_tty;
	int			 sc_open;
	uint8_t			 sc_rxbuf[512];
	unsigned int		 sc_rxlen;
	unsigned int		 sc_rxpos;
	struct timeout		 sc_to;
	int			 sc_polltx;
	int			 sc_polling;
	int			 sc_speed;	/* DSTS.CONNECTSPD, -1 unknown */
	int			 sc_ready;	/* attach completed the run step */
};

/* EP0 states */
#define EP0_SETUP		0
#define EP0_DATA_IN		1
#define EP0_DATA_OUT		2
#define EP0_STATUS_IN		3	/* device->host status (type2) */
#define EP0_STATUS_OUT		4	/* host->device status (type3) */
#define EP0_STALL		5

static const uint8_t dwc3_dev_desc[18] = {
	0x12, 0x01, 0x00, 0x02, 0xEF, 0x02, 0x01, 0x40,
	0x09, 0x12, 0x01, 0x00, 0x00, 0x01, 0x01, 0x02, 0x03, 0x01
};
/* 75-byte HS config (research/c12-cdc-acm.md section 7.1) */
static const uint8_t dwc3_cfg_desc[75] = {
	0x09, 0x02, 0x4b, 0x00, 0x01, 0x01, 0x00, 0x80, 0xfa,
	0x08, 0x0b, 0x00, 0x02, 0x02, 0x02, 0x01, 0x06,
	0x09, 0x04, 0x00, 0x00, 0x01, 0x02, 0x02, 0x01, 0x04,
	0x05, 0x24, 0x00, 0x20, 0x01,
	0x05, 0x24, 0x01, 0x00, 0x01,
	0x04, 0x24, 0x02, 0x06,
	0x05, 0x24, 0x06, 0x00, 0x01,
	0x07, 0x05, 0x81, 0x03, 0x0a, 0x00, 0x09,
	0x09, 0x04, 0x01, 0x00, 0x02, 0x0a, 0x00, 0x00, 0x05,
	0x07, 0x05, 0x82, 0x02, 0x00, 0x02, 0x00,
	0x07, 0x05, 0x02, 0x02, 0x00, 0x02, 0x00
};
static const uint8_t dwc3_str_lang[4] = { 0x04, 0x03, 0x09, 0x04 };
static const uint8_t dwc3_str_mfr[30] = {
	0x1e,0x03,0x74,0x00,0x61,0x00,0x69,0x00,0x6d,0x00,0x65,0x00,0x6e,0x00,
	0x20,0x00,0x4f,0x00,0x70,0x00,0x65,0x00,0x6e,0x00,0x42,0x00,0x53,0x00,
	0x44,0x00
};
static const uint8_t dwc3_str_prod[46] = {
	0x2e,0x03,0x74,0x00,0x61,0x00,0x69,0x00,0x6d,0x00,0x65,0x00,0x6e,0x00,
	0x20,0x00,0x43,0x00,0x44,0x00,0x43,0x00,0x20,0x00,0x41,0x00,0x43,0x00,
	0x4d,0x00,0x20,0x00,0x43,0x00,0x6f,0x00,0x6e,0x00,0x73,0x00,0x6f,0x00,
	0x6c,0x00,0x65,0x00
};
static const uint8_t dwc3_str_ser[22] = {
	0x16,0x03,0x74,0x00,0x61,0x00,0x69,0x00,0x6d,0x00,0x65,0x00,0x6e,0x00,
	0x30,0x00,0x30,0x00,0x30,0x00,0x31,0x00
};
static const uint8_t dwc3_str_if0[66] = {
	0x42,0x03,0x43,0x00,0x44,0x00,0x43,0x00,0x20,0x00,0x41,0x00,0x62,0x00,
	0x73,0x00,0x74,0x00,0x72,0x00,0x61,0x00,0x63,0x00,0x74,0x00,0x20,0x00,
	0x43,0x00,0x6f,0x00,0x6e,0x00,0x74,0x00,0x72,0x00,0x6f,0x00,0x6c,0x00,
	0x20,0x00,0x4d,0x00,0x6f,0x00,0x64,0x00,0x65,0x00,0x6c,0x00,0x20,0x00,
	0x28,0x00,0x41,0x00,0x43,0x00,0x4d,0x00,0x29,0x00
};
static const uint8_t dwc3_str_if1[26] = {
	0x1a,0x03,0x43,0x00,0x44,0x00,0x43,0x00,0x20,0x00,0x41,0x00,0x43,0x00,
	0x4d,0x00,0x20,0x00,0x44,0x00,0x61,0x00,0x74,0x00,0x61,0x00
};
static const uint8_t dwc3_str_func[22] = {
	0x16,0x03,0x43,0x00,0x44,0x00,0x43,0x00,0x20,0x00,0x53,0x00,0x65,0x00,
	0x72,0x00,0x69,0x00,0x61,0x00,0x6c,0x00
};

int	 dwc3dev_match(struct device *, void *, void *);
void	 dwc3dev_attach(struct device *, struct device *, void *);
int	 dwc3dev_activate(struct device *, int);

const struct cfattach qcdwc3dev_ca = {
	sizeof(struct dwc3dev_softc), dwc3dev_match, dwc3dev_attach,
	NULL, dwc3dev_activate
};
struct cfdriver qcdwc3dev_cd = { NULL, "qcdwc3dev", DV_TTY };

static uint32_t
rd4(struct dwc3dev_softc *sc, bus_size_t off)
{
	return (bus_space_read_4(sc->sc_iot, sc->sc_ioh, off));
}
static void
wr4(struct dwc3dev_softc *sc, bus_size_t off, uint32_t v)
{
	bus_space_write_4(sc->sc_iot, sc->sc_ioh, off, v);
}

/* Linux dwc3_gadget_dctl_write_safe(): clear ULSTCHNGREQ[8:5] (value
 * "none") so an RMW write is not mistaken for a link-state request. */
static void
dwc3dev_dctl_write_safe(struct dwc3dev_softc *sc, uint32_t v)
{
	v &= ~DWC3_DCTL_ULSTCHNGREQ_MASK;
	wr4(sc, DWC3_DCTL, v);
}

/*
 * Qualcomm wrapper QSCRATCH pokes (Linux dwc3-qcom.c): UTMI-as-PIPE
 * reselection + peripheral VBUS override.  The proper home for this
 * is qcdwusb_attach() (patch 0004 territory; runs before the core is
 * probed), but qcdwusb.c is an upstream file not owned here, so this
 * driver does the pokes itself -- strictly evidence-gated and
 * non-fatal: parent DT node must be the qcom DWC3 wrapper, its reg[0]
 * must cover the whole QSCRATCH window, and the UTMI dance runs only
 * when the parent carries qcom,select-utmi-as-pipe-clk (present on
 * taimen's merged DTBO wrapper; absent on the stock base DT).  Any
 * failed check skips the poke and attach continues on the core alone
 * (enumeration may then fail on HW -- documented v0 risk, §11 of
 * research/c12-dwc3-registers.md).  Must run before the PRTCAPDIR
 * switch; wrapper clocks are already enabled by the qcdwusb parent,
 * as on the Linux glue->core probe path.
 */
static void
dwc3dev_qcom_qscratch_poke(struct dwc3dev_softc *sc)
{
	uint32_t cells[4], acells, scells, per, i, v;
	uint64_t base = 0, size = 0;
	bus_space_handle_t ioh;
	int parent, gp, len;

	parent = OF_parent(sc->sc_faa->fa_node);
	if (parent <= 0)
		return;
	if (!OF_is_compatible(parent, "qcom,dwc-usb3-msm") &&
	    !OF_is_compatible(parent, "qcom,dwc3"))
		return;
	gp = OF_parent(parent);
	if (gp <= 0)
		return;
	acells = OF_getpropint(gp, "#address-cells", 2);
	scells = OF_getpropint(gp, "#size-cells", 1);
	if (acells == 0 || acells > 2 || scells > 2)
		return;
	per = acells + scells;
	len = OF_getpropintarray(parent, "reg", cells, sizeof(cells));
	if (len < (int)(per * sizeof(uint32_t)))
		return;
	for (i = 0; i < acells; i++)
		base = (base << 32) | cells[i];
	for (i = 0; i < scells; i++)
		size = (size << 32) | cells[acells + i];
	if (size < DWC3_QSCRATCH_BASE_OFF + DWC3_QSCRATCH_SIZE) {
		printf(": wrapper reg0 too small for QSCRATCH, skipping poke\n");
		return;
	}
	if (bus_space_map(sc->sc_iot, base + DWC3_QSCRATCH_BASE_OFF,
	    DWC3_QSCRATCH_SIZE, 0, &ioh)) {
		printf(": can't map QSCRATCH window, skipping poke\n");
		return;
	}

	if (OF_getpropbool(parent, "qcom,select-utmi-as-pipe-clk")) {
		/* UTMI-as-PIPE dance (Linux dwc3_qcom_select_utmi_clk);
		 * each RMW followed by a readback flush. */
		v = bus_space_read_4(sc->sc_iot, ioh,
		    DWC3_QSCRATCH_GENERAL_CFG);
		v |= DWC3_QSCRATCH_PIPE_UTMI_CLK_DIS;
		bus_space_write_4(sc->sc_iot, ioh,
		    DWC3_QSCRATCH_GENERAL_CFG, v);
		(void)bus_space_read_4(sc->sc_iot, ioh,
		    DWC3_QSCRATCH_GENERAL_CFG);
		delay(1000);
		v |= DWC3_QSCRATCH_PIPE_UTMI_CLK_SEL |
		    DWC3_QSCRATCH_PIPE3_PHYSTATUS_SW;
		bus_space_write_4(sc->sc_iot, ioh,
		    DWC3_QSCRATCH_GENERAL_CFG, v);
		(void)bus_space_read_4(sc->sc_iot, ioh,
		    DWC3_QSCRATCH_GENERAL_CFG);
		delay(1000);
		v &= ~DWC3_QSCRATCH_PIPE_UTMI_CLK_DIS;
		bus_space_write_4(sc->sc_iot, ioh,
		    DWC3_QSCRATCH_GENERAL_CFG, v);
		(void)bus_space_read_4(sc->sc_iot, ioh,
		    DWC3_QSCRATCH_GENERAL_CFG);
	}

	/* VBUS override (Linux dwc3_qcom_vbus_override_enable):
	 * peripheral role is guaranteed by dwc3dev_match (dr_mode). */
	v = bus_space_read_4(sc->sc_iot, ioh, DWC3_QSCRATCH_SS_PHY_CTRL);
	v |= DWC3_QSCRATCH_LANE0_PWR_PRESENT;
	bus_space_write_4(sc->sc_iot, ioh, DWC3_QSCRATCH_SS_PHY_CTRL, v);
	(void)bus_space_read_4(sc->sc_iot, ioh, DWC3_QSCRATCH_SS_PHY_CTRL);
	v = bus_space_read_4(sc->sc_iot, ioh, DWC3_QSCRATCH_HS_PHY_CTRL);
	v |= DWC3_QSCRATCH_UTMI_OTG_VBUS_VALID |
	    DWC3_QSCRATCH_SW_SESSVLD_SEL;
	bus_space_write_4(sc->sc_iot, ioh, DWC3_QSCRATCH_HS_PHY_CTRL, v);
	(void)bus_space_read_4(sc->sc_iot, ioh, DWC3_QSCRATCH_HS_PHY_CTRL);

	bus_space_unmap(sc->sc_iot, ioh, DWC3_QSCRATCH_SIZE);
}

static int
dwc3dev_dma_alloc(struct dwc3dev_softc *sc, struct dwc3_dma *d,
    bus_size_t size)
{
	int r;
	size = (size + 15) & ~15ul;
	r = bus_dmamem_alloc(sc->sc_faa->fa_dmat, size, 16, 0, d->seg, 1,
	    &d->nseg, BUS_DMA_NOWAIT | BUS_DMA_64BIT);
	if (r)
		return r;
	r = bus_dmamem_map(sc->sc_faa->fa_dmat, d->seg, d->nseg, size,
	    &d->va, BUS_DMA_NOWAIT | BUS_DMA_COHERENT);
	if (r)
		return r;
	d->map = NULL;
	r = bus_dmamap_create(sc->sc_faa->fa_dmat, size, 1, size, 0,
	    BUS_DMA_NOWAIT, &d->map);
	if (r)
		return r;
	r = bus_dmamap_load(sc->sc_faa->fa_dmat, d->map, d->va, size, NULL,
	    BUS_DMA_NOWAIT);
	if (r)
		return r;
	if (d->map->dm_nsegs != 1)
		return (EIO);
	d->pa = d->map->dm_segs[0].ds_addr;
	return (0);
}

static int
dwc3dev_cmd_poll(struct dwc3dev_softc *sc, bus_size_t off)
{
	unsigned long i;
	for (i = 0; i < DWC3_POLL_MAX; i++) {
		if ((rd4(sc, off) & DWC3_DEPCMD_CMDBUSY) == 0)
			return (0);
		CPU_BUSY_CYCLE();
	}
	return (ETIMEDOUT);
}

static int
dwc3dev_ep_cmd(struct dwc3dev_softc *sc, int phys, uint32_t cmd,
    uint32_t par0, uint32_t par1, uint32_t par2, uint32_t param)
{
	bus_size_t base = DWC3_EP_CMD_BASE + phys * 16;
	wr4(sc, base + 8, par0);
	wr4(sc, base + 4, par1);
	wr4(sc, base + 0, par2);
	wr4(sc, base + 12, DWC3_DEPCMD_CMD(cmd) | DWC3_DEPCMD_CMDBUSY |
	    DWC3_DEPCMD_PARAM(param) | DWC3_DEPCMD_CMDIOC);
	if (dwc3dev_cmd_poll(sc, base + 12))
		return (ETIMEDOUT);
	if (DWC3_DEPCMD_STATUS(rd4(sc, base + 12)) != 0)
		return (EIO);
	return (0);
}

static int
dwc3dev_ep_config(struct dwc3dev_softc *sc, int phys, uint32_t type,
    uint32_t mps, uint32_t fifo)
{
	uint32_t p0 = DWC3_DEPCFG_TYPE(type) | DWC3_DEPCFG_MPS(mps);
	uint32_t p1 = DWC3_DEPCFG_XFERCOMPLETE_EN |
	    DWC3_DEPCFG_EPNUM(phys);
	int r;

	if (phys & 1)
		p0 |= DWC3_DEPCFG_FIFO(fifo);
	if (phys <= 1)
		p1 |= DWC3_DEPCFG_XFERNOTREADY_EN;
	r = dwc3dev_ep_cmd(sc, phys, DWC3_CMD_SETEPCONFIG, p0, p1, 0, 0);
	if (r)
		return r;
	r = dwc3dev_ep_cmd(sc, phys, DWC3_CMD_SETTRANSFRESOURCE, 1, 0, 0, 0);
	if (r)
		return r;
	r = dwc3dev_cmd_poll(sc, DWC3_EP_CMD_BASE + phys * 16 + 12);
	if (r)
		return r;
	sc->sc_rscidx[phys] = DWC3_DEPCMD_RSCIDX(
	    rd4(sc, DWC3_EP_CMD_BASE + phys * 16 + 12));
	return (0);
}

static void
dwc3dev_trb_init(struct dwc3_trb *t, bus_addr_t buf, uint32_t size,
    uint32_t type, int hwo, int lst, int chn, int ioc)
{
	t->dw_bpl = (uint32_t)buf;
	t->dw_bph = (uint32_t)(buf >> 32);
	t->dw_size = size & DWC3_TRB_SIZE_MAX;
	t->dw_ctrl = DWC3_TRB_CTRL_TYPE(type) |
	    DWC3_TRB_CTRL_ISP_IMI |
	    (hwo ? DWC3_TRB_CTRL_HWO : 0) |
	    (lst ? DWC3_TRB_CTRL_LST : 0) |
	    (chn ? DWC3_TRB_CTRL_CHN : 0) |
	    (ioc ? DWC3_TRB_CTRL_IOC : 0);
}

static int
dwc3dev_startxfer(struct dwc3dev_softc *sc, int phys, bus_addr_t ring)
{
	return (dwc3dev_ep_cmd(sc, phys, DWC3_CMD_STARTTRANSFER,
	    (uint32_t)(ring >> 32), (uint32_t)ring, 0,
	    (uint32_t)sc->sc_rscidx[phys]));
}

static void
dwc3dev_ep0_queue(struct dwc3dev_softc *sc, uint32_t type,
    bus_addr_t buf, uint32_t len, int phys)
{
	struct dwc3_trb *ring = (struct dwc3_trb *)sc->sc_ep0ring.va;
	/* Single-TRB queue per stage at ring[1] (ring[0] = pin setup). */
	dwc3dev_trb_init(&ring[1], buf, len, type, 1, 1, 0, 1);
	(void)dwc3dev_startxfer(sc, phys, sc->sc_ep0ring.pa + sizeof(*ring));
}

static void
dwc3dev_ep0_arm_setup(struct dwc3dev_softc *sc)
{
	struct dwc3_trb *ring = (struct dwc3_trb *)sc->sc_ep0ring.va;
	dwc3dev_trb_init(&ring[0], sc->sc_ep0ring.pa, 8,
	    DWC3_TRBCTL_CTRL_SETUP, 1, 1, 0, 1);
	sc->sc_ep0_state = EP0_SETUP;
	(void)dwc3dev_startxfer(sc, DWC3_PHYS_EP0_OUT, sc->sc_ep0ring.pa);
}

static void
dwc3dev_ep0_stall(struct dwc3dev_softc *sc)
{
	(void)dwc3dev_ep_cmd(sc, DWC3_PHYS_EP0_OUT, DWC3_CMD_SETSTALL,
	    0, 0, 0, 0);
	(void)dwc3dev_ep_cmd(sc, DWC3_PHYS_EP0_IN, DWC3_CMD_SETSTALL,
	    0, 0, 0, 0);
	(void)dwc3dev_ep_cmd(sc, DWC3_PHYS_EP0_OUT, DWC3_CMD_CLEARSTALL,
	    0, 0, 0, 0);
	(void)dwc3dev_ep_cmd(sc, DWC3_PHYS_EP0_IN, DWC3_CMD_CLEARSTALL,
	    0, 0, 0, 0);
	sc->sc_ep0_state = EP0_STALL;
	dwc3dev_ep0_arm_setup(sc);
}

static const uint8_t *dwc3dev_get_string(int idx, int *len)
{
	switch (idx) {
	case 0: *len = sizeof(dwc3_str_lang); return dwc3_str_lang;
	case 1: *len = sizeof(dwc3_str_mfr); return dwc3_str_mfr;
	case 2: *len = sizeof(dwc3_str_prod); return dwc3_str_prod;
	case 3: *len = sizeof(dwc3_str_ser); return dwc3_str_ser;
	case 4: *len = sizeof(dwc3_str_if0); return dwc3_str_if0;
	case 5: *len = sizeof(dwc3_str_if1); return dwc3_str_if1;
	case 6: *len = sizeof(dwc3_str_func); return dwc3_str_func;
	default: return NULL;
	}
}

/* Handle one EP0 setup packet; queue DATA or STATUS stage. */
static void
dwc3dev_ep0_setup(struct dwc3dev_softc *sc)
{
	uint8_t *s = sc->sc_setup;
	uint8_t reqtype = s[0], req = s[1];
	uint16_t wvalue = s[2] | (s[3] << 8);
	uint16_t windex = s[4] | (s[5] << 8);
	uint16_t wlength = s[6] | (s[7] << 8);
	const uint8_t *buf = NULL;
	int buflen = 0, expect_in = (reqtype & 0x80) != 0;

	if ((reqtype & 0x60) == 0x00) {	/* standard */
		switch (req) {
		case 6:	/* GET_DESCRIPTOR */
			switch (wvalue >> 8) {
			case 1: buf = dwc3_dev_desc; buflen = sizeof(dwc3_dev_desc); break;
			case 2: buf = dwc3_cfg_desc; buflen = sizeof(dwc3_cfg_desc); break;
			case 3: buf = dwc3dev_get_string(wvalue & 0xff, &buflen); break;
			default: break;
			}
			break;
		case 5:	/* SET_ADDRESS: apply after status */
			sc->sc_addr_pending = wvalue & 0x7f;
			sc->sc_ep0_state = EP0_STATUS_IN;
			dwc3dev_ep0_queue(sc, DWC3_TRBCTL_CTRL_STATUS3,
			    sc->sc_ep0buf.pa, 0, DWC3_PHYS_EP0_IN);
			return;
		case 9: {	/* SET_CONFIGURATION */
			sc->sc_configured = (wvalue & 0xff) != 0;
			if (sc->sc_configured) {
				/* bulk endpoints: phys 2 (out), 3 (in), 5 (notify in) */
				(void)dwc3dev_ep_config(sc, DWC3_PHYS_BULK_OUT, 2, 512, 0);
				(void)dwc3dev_ep_config(sc, DWC3_PHYS_BULK_IN, 2, 512, 2);
				(void)dwc3dev_ep_config(sc, DWC3_PHYS_NOTIFY_IN, 3, 10, 1);
				wr4(sc, DWC3_DALEPENA,
				    rd4(sc, DWC3_DALEPENA) |
				    (1U << DWC3_PHYS_BULK_OUT) |
				    (1U << DWC3_PHYS_BULK_IN) |
				    (1U << DWC3_PHYS_NOTIFY_IN));
				/* Arm first bulk-OUT TRB (ring[2][0]). */
				{
					struct dwc3_trb *ring =
					    (struct dwc3_trb *)sc->sc_rings[2].va;
					dwc3dev_trb_init(&ring[0],
					    sc->sc_bulkout[0].pa, 512,
					    DWC3_TRBCTL_NORMAL, 1, 1, 0, 1);
					(void)dwc3dev_startxfer(sc,
					    DWC3_PHYS_BULK_OUT, sc->sc_rings[2].pa);
				}
			}
			sc->sc_ep0_state = EP0_STATUS_IN;
			dwc3dev_ep0_queue(sc, DWC3_TRBCTL_CTRL_STATUS3,
			    sc->sc_ep0buf.pa, 0, DWC3_PHYS_EP0_IN);
			return;
		}
		case 0:	/* GET_STATUS: 2 zero bytes */
			((uint8_t *)sc->sc_ep0buf.va)[0] = 0;
			((uint8_t *)sc->sc_ep0buf.va)[1] = 0;
			buf = sc->sc_ep0buf.va; buflen = 2;
			break;
		default:
			break;
		}
	} else if ((reqtype & 0x60) == 0x20 &&
	    (windex & 0xff) == 0) {	/* CDC class, control iface 0 */
		switch (req) {
		case 0x20:	/* SET_LINE_CODING: DATA OUT follows */
			if (wlength != 7) {
				dwc3dev_ep0_stall(sc);
				return;
			}
			sc->sc_ep0_state = EP0_DATA_OUT;
			dwc3dev_ep0_queue(sc, DWC3_TRBCTL_CTRL_DATA,
			    sc->sc_ep0buf.pa, wlength, DWC3_PHYS_EP0_OUT);
			return;
		case 0x21:	/* GET_LINE_CODING */
			memcpy(sc->sc_ep0buf.va, &sc->sc_line_coding[0], 7);
			buf = sc->sc_ep0buf.va; buflen = 7;
			break;
		case 0x22:	/* SET_CONTROL_LINE_STATE: store */
			sc->sc_ctrl_line_state = wvalue;
			sc->sc_ep0_state = EP0_STATUS_IN;
			dwc3dev_ep0_queue(sc, DWC3_TRBCTL_CTRL_STATUS3,
			    sc->sc_ep0buf.pa, 0, DWC3_PHYS_EP0_IN);
			return;
		default:
			break;
		}
	}

	if (buf == NULL) {
		/* Unsupported request: stall both directions (Linux ep0). */
		dwc3dev_ep0_stall(sc);
		return;
	}
	if (!expect_in) {
		dwc3dev_ep0_stall(sc);
		return;
	}
	if (buflen > wlength)
		buflen = wlength;
	memcpy(sc->sc_ep0buf.va, buf, buflen);
	sc->sc_ep0_state = EP0_DATA_IN;
	dwc3dev_ep0_queue(sc, DWC3_TRBCTL_CTRL_DATA, sc->sc_ep0buf.pa,
	    buflen, DWC3_PHYS_EP0_IN);
}

static void
dwc3dev_ep0_complete(struct dwc3dev_softc *sc, int state)
{
	switch (state) {
	case EP0_DATA_IN:
		/* status stage: host sends empty OUT (STATUS2) */
		sc->sc_ep0_state = EP0_STATUS_OUT;
		dwc3dev_ep0_queue(sc, DWC3_TRBCTL_CTRL_STATUS2,
		    sc->sc_ep0buf.pa, 0, DWC3_PHYS_EP0_OUT);
		break;
	case EP0_DATA_OUT:
		/* line coding received (7 bytes in ep0buf): store */
		memcpy(&sc->sc_line_coding[0], sc->sc_ep0buf.va, 7);
		sc->sc_ep0_state = EP0_STATUS_IN;
		dwc3dev_ep0_queue(sc, DWC3_TRBCTL_CTRL_STATUS3,
		    sc->sc_ep0buf.pa, 0, DWC3_PHYS_EP0_IN);
		break;
	case EP0_STATUS_IN:
		if (sc->sc_addr_pending != 0) {
			uint32_t d = rd4(sc, DWC3_DCFG);
			d &= ~(0x7fU << 3);
			d |= DWC3_DCFG_DEVADDR(sc->sc_addr_pending);
			wr4(sc, DWC3_DCFG, d);
			sc->sc_addr_pending = 0;
		}
		dwc3dev_ep0_arm_setup(sc);
		break;
	case EP0_STATUS_OUT:
		dwc3dev_ep0_arm_setup(sc);
		break;
	default:
		dwc3dev_ep0_arm_setup(sc);
		break;
	}
}

/* Drain device events; bounded. Returns events handled. */
static int
dwc3dev_poll_events(struct dwc3dev_softc *sc)
{
	uint32_t cnt;
	uint32_t *ev;
	int budget = 64, handled = 0;

	if (sc->sc_evbuf.va == NULL || sc->sc_polling)
		return (0);
	sc->sc_polling = 1;
	cnt = rd4(sc, DWC3_GEVNTCOUNT0) & DWC3_GEVNTCOUNT_MASK;
	ev = (uint32_t *)sc->sc_evbuf.va;

	if (cnt == 0) {
		sc->sc_polling = 0;
		return 0;
	}
	while (cnt >= 4 && budget-- > 0) {
		uint32_t e = ev[sc->sc_ev_rd >> 2];
		sc->sc_ev_rd = (sc->sc_ev_rd + 4) % 4096;
		cnt -= 4;
		handled++;
		if (DWC3_EVT_IS_EP(e)) {
			int phys = DWC3_EVT_EPNUM(e);
			int type = DWC3_EVT_EPTYPE(e);
			if (phys == DWC3_PHYS_BULK_OUT &&
			    type == DWC3_DEPEVT_XFERCOMPLETE) {
				struct dwc3_trb *ring =
				    (struct dwc3_trb *)sc->sc_rings[2].va;
				uint32_t resid = ring[0].dw_size & 0xffffff;
				uint32_t got = resid <= 512 ? 512 - resid : 0;
				struct tty *tp = sc->sc_tty;
				uint32_t k;
				if (tp != NULL) {
					uint8_t *buf = sc->sc_bulkout[0].va;
					int s = spltty();
					for (k = 0; k < got; k++)
						(*linesw[tp->t_line].l_rint)
						    (buf[k], tp);
					splx(s);
				}
				/* Re-arm single RX TRB. */
				dwc3dev_trb_init(&ring[0],
				    sc->sc_bulkout[0].pa, 512,
				    DWC3_TRBCTL_NORMAL, 1, 1, 0, 1);
				(void)dwc3dev_startxfer(sc,
				    DWC3_PHYS_BULK_OUT, sc->sc_rings[2].pa);
				continue;
			}
			if (phys <= 1 && type == DWC3_DEPEVT_XFERCOMPLETE) {
				if (sc->sc_ep0_state == EP0_SETUP) {
					/* SETUP packet DMA'd into ring[0] memory. */
					memcpy(sc->sc_setup, sc->sc_ep0ring.va, 8);
					dwc3dev_ep0_setup(sc);
				} else {
					dwc3dev_ep0_complete(sc, sc->sc_ep0_state);
				}
			}
		} else {
			int dt = DWC3_EVT_DEVTYPE(e);
			if (dt == DWC3_EVTDEV_CONNECTDONE) {
				/* Linux dwc3_gadget_conndone_interrupt():
				 * EP0 MPS follows DSTS.CONNECTSPD (HS/FS
				 * = 64, SS = 512).  EP0 is already
				 * programmed 64 in dwc3dev_reset_ep0(),
				 * correct for this HS-only driver; do not
				 * rewrite DEPCFG mid-arm (Linux uses
				 * ACTION_MODIFY, not available here).
				 * GCTL.RAMCLKSEL is never changed from
				 * its reset value, so nothing to redo. */
				uint32_t spd = rd4(sc, DWC3_DSTS) &
				    DWC3_DSTS_CONNECTSPD_MASK;
				sc->sc_speed = (int)spd;
				if (spd == DWC3_DSTS_SPEED_SS ||
				    spd == DWC3_DSTS_SPEED_SSPLUS)
					printf("%s: ConnectDone SS speed "
					    "%u on HS-only driver; EP0 MPS "
					    "stays 64 [VERIFY]\n",
					    sc->sc_dev.dv_xname, spd);
			} else if (dt == DWC3_EVTDEV_RESET ||
			    dt == DWC3_EVTDEV_DISCONNECT) {
				uint32_t d = rd4(sc, DWC3_DCFG);
				wr4(sc, DWC3_DCFG, d & ~(0x7fU << 3));
				sc->sc_addr_pending = 0;
				sc->sc_configured = 0;
				sc->sc_speed = -1;
				dwc3dev_ep0_arm_setup(sc);
			}
		}
	}
	/* Release consumed bytes, re-arm handler busy bit. */
	wr4(sc, DWC3_GEVNTCOUNT0,
	    (handled * 4) | DWC3_GEVNTCOUNT_EHB);
	sc->sc_polling = 0;
	return handled;
}

static void
dwc3dev_reset_ep0(struct dwc3dev_softc *sc)
{
	(void)dwc3dev_ep_cmd(sc, DWC3_PHYS_EP0_OUT, DWC3_CMD_DEPSTARTCFG,
	    0, 0, 0, 0);
	(void)dwc3dev_ep_config(sc, DWC3_PHYS_EP0_OUT, 0, 64, 0);
	(void)dwc3dev_ep_config(sc, DWC3_PHYS_EP0_IN, 0, 64, 0);
	wr4(sc, DWC3_DALEPENA, rd4(sc, DWC3_DALEPENA) | 0x3);
}

static void
dwc3dev_timeout(void *arg)
{
	struct dwc3dev_softc *sc = arg;
	(void)dwc3dev_poll_events(sc);
	timeout_add_msec(&sc->sc_to, 10);
}

int
dwc3dev_match(struct device *parent, void *match, void *aux)
{
	struct fdt_attach_args *faa = aux;
	char buf[16];
	int len;

	if (!OF_is_compatible(faa->fa_node, "snps,dwc3"))
		return (0);
	/*
	 * xhci_fdt also matches snps,dwc3 (host) and forces host mode.
	 * Claim the node when DT says peripheral OR is silent
	 * (stock taimen DT has no dr_mode at all — C.13/A4); reject
	 * only explicit host/otg roles.  TAIMEN configs additionally
	 * omit xhci entirely, so no host driver competes there.
	 */
	len = OF_getprop(faa->fa_node, "dr_mode", buf, sizeof(buf));
	if (len <= 0)
		return (1);
	buf[sizeof(buf) - 1] = '\0';
	return (strcmp(buf, "host") != 0 && strcmp(buf, "otg") != 0);
}

void
dwc3dev_attach(struct device *parent, struct device *self, void *aux)
{
	struct dwc3dev_softc *sc = (struct dwc3dev_softc *)self;
	struct fdt_attach_args *faa = aux;
	uint32_t v;
	unsigned long i;
	int r;

	sc->sc_faa = faa;
	if (faa->fa_nreg < 1 || faa->fa_reg[0].size < 0xcb00) {
		printf(": no/undersized registers\n");
		return;
	}
	sc->sc_iot = faa->fa_iot;
	sc->sc_size = faa->fa_reg[0].size;
	if (bus_space_map(sc->sc_iot, faa->fa_reg[0].addr, sc->sc_size, 0,
	    &sc->sc_ioh)) {
		printf(": can't map registers\n");
		return;
	}
	/* DMA buffers (event ring, EP0 ring, bounce, bulk rings). */
	if (dwc3dev_dma_alloc(sc, &sc->sc_evbuf, 4096) ||
	    dwc3dev_dma_alloc(sc, &sc->sc_ep0ring, 4 * sizeof(struct dwc3_trb)) ||
	    dwc3dev_dma_alloc(sc, &sc->sc_ep0buf, 512)) {
		printf(": can't alloc DMA buffers\n");
		return;
	}
	for (i = 0; i < 4; i++) {
		if (dwc3dev_dma_alloc(sc, &sc->sc_bulkin[i], 512) ||
		    (i < 2 && dwc3dev_dma_alloc(sc, &sc->sc_bulkout[i], 512))) {
			printf(": can't alloc bulk buffers\n");
			return;
		}
	}
	/* TRB rings: [0]=notify-in (unused v0), [1]=bulk-in, [2]=bulk-out. */
	for (i = 0; i < 3; i++) {
		struct dwc3_trb *ring;
		if (dwc3dev_dma_alloc(sc, &sc->sc_rings[i],
		    DWC3_EP_RING_TRBS * sizeof(struct dwc3_trb))) {
			printf(": can't alloc TRB rings\n");
			return;
		}
		ring = (struct dwc3_trb *)sc->sc_rings[i].va;
		memset(ring, 0, DWC3_EP_RING_TRBS * sizeof(struct dwc3_trb));
		/* LINK TRB at last index pointing back to ring base (HWO=1). */
		dwc3dev_trb_init(&ring[DWC3_EP_RING_TRBS - 1],
		    sc->sc_rings[i].pa, 0, DWC3_TRBCTL_LINK, 1, 0, 1, 0);
	}
	memset(&sc->sc_line_coding[0], 0, sizeof(sc->sc_line_coding));
	/* 115200 8N1 default: 0x0001c200, 0, 0, 8 */
	sc->sc_line_coding[0] = 0xc200;
	sc->sc_line_coding[1] = 0x0001;
	sc->sc_line_coding[3] = 8;
	sc->sc_ev_rd = 0;
	sc->sc_configured = 0;
	sc->sc_addr_pending = 0;
	sc->sc_speed = -1;
	sc->sc_ready = 0;

	printf(": DWC3 rev %08x\n", rd4(sc, DWC3_GSNPSID));

	/* Best-effort HS PHY power-on via DT phys (QUSB2); no provider
	 * (virt/stock-absent) is fine — firmware-trained state assumed. */
	(void)phy_enable_prop_idx(faa->fa_node, "usb-phy", 0);
	v = rd4(sc, DWC3_GHWPARAMS0);
	{
		uint32_t hsifc = (rd4(sc, DWC3_GHWPARAMS3) &
		    DWC3_GHWPARAMS3_HSPHY_IFC_MASK) >> 2;
		if (hsifc != 1 && hsifc != 3)	/* 1=UTMI, 3=UTMI+ULPI */
			printf(": GHWPARAMS3 HSPHY_IFC %u not UTMI [VERIFY]\n",
			    hsifc);
	}

	/*
	 * Init order follows Linux (research/c12-dwc3-registers.md
	 * §10.1): QSCRATCH glue pokes -> clear SUSPHY around the
	 * PRTCAPDIR switch (DRD cores only) -> DCTL core soft reset ->
	 * PHYCFG (UTMIW) programming.  SUSPHY is re-enabled after the
	 * gadget is running, below.  ENBLSLPM is left at its reset
	 * value: Linux clears it only under a quirk DT property whose
	 * presence/spelling on taimen is [VERIFY --needs DT dump].
	 */
	dwc3dev_qcom_qscratch_poke(sc);

	if ((v & 3) == 2) {	/* GHWPARAMS0.MODE = DRD */
		v = rd4(sc, DWC3_GUSB2PHYCFG0);
		v &= ~DWC3_GUSB2PHYCFG_SUSPHY;
		wr4(sc, DWC3_GUSB2PHYCFG0, v);
		v = rd4(sc, DWC3_GUSB3PIPECTL0);
		v &= ~DWC3_GUSB3PIPECTL_SUSPHY;
		wr4(sc, DWC3_GUSB3PIPECTL0, v);
	}
	v = rd4(sc, DWC3_GCTL);
	v = (v & ~DWC3_GCTL_PRTCAPDIR_MASK) | DWC3_GCTL_PRTCAPDIR_DEVICE;
	wr4(sc, DWC3_GCTL, v);

	/* Core soft reset (Linux dwc3_core_soft_reset), bounded poll. */
	v = rd4(sc, DWC3_DCTL);
	v &= ~DWC3_DCTL_RUN_STOP;
	v |= DWC3_DCTL_CSFTRST;
	dwc3dev_dctl_write_safe(sc, v);
	for (i = 0; i < 1000; i++) {
		if ((rd4(sc, DWC3_DCTL) & DWC3_DCTL_CSFTRST) == 0)
			break;
		delay(100);
	}
	if (i >= 1000) {
		printf(": core soft reset timeout\n");
		return;
	}

	/* PHY setup after soft reset (Linux dwc3_hs/ss_phy_setup). */
	v = rd4(sc, DWC3_GUSB2PHYCFG0);
	v &= ~DWC3_GUSB2PHYCFG_SUSPHY;
	v &= ~(DWC3_GUSB2PHYCFG_PHYIF_MASK | DWC3_GUSB2PHYCFG_TRDTIM_MASK);
	v |= DWC3_GUSB2PHYCFG_PHYIF_UTMIW | DWC3_GUSB2PHYCFG_TRDTIM(5);
	wr4(sc, DWC3_GUSB2PHYCFG0, v);
	v = rd4(sc, DWC3_GUSB3PIPECTL0);
	v &= ~(DWC3_GUSB3PIPECTL_SUSPHY | DWC3_GUSB3PIPECTL_UX_EXIT_PX);
	wr4(sc, DWC3_GUSB3PIPECTL0, v);

	/* Event buffer 0. */
	wr4(sc, DWC3_GEVNTADRLO0, (uint32_t)sc->sc_evbuf.pa);
	wr4(sc, DWC3_GEVNTADRHI0, (uint32_t)(sc->sc_evbuf.pa >> 32));
	wr4(sc, DWC3_GEVNTSIZ0, 4096);
	wr4(sc, DWC3_GEVNTCOUNT0, rd4(sc, DWC3_GEVNTCOUNT0) |
	    DWC3_GEVNTCOUNT_EHB);

	/* DCFG: HS, NUMP from RX FIFO0 depth (bounded, documented approx). */
	{
		uint32_t depth = rd4(sc, DWC3_DCFG) ; /* placeholder read */
		uint32_t f0 = rd4(sc, 0xc380);
		uint32_t nump = (f0 & 0xffff) / 1024;
		(void)depth;
		if (nump == 0)
			nump = 1;
		if (nump > 15)
			nump = 15;
		wr4(sc, DWC3_DCFG, DWC3_DCFG_DEVADDR(0) |
		    DWC3_DCFG_SPEED_HS | DWC3_DCFG_NUMP(nump) |
		    (1U << 23)); /* IGNSTRMPP */
	}
	wr4(sc, DWC3_GRXTHRCFG, rd4(sc, DWC3_GRXTHRCFG) &
	    ~DWC3_GRXTHRCFG_PKTCNTSEL);
	wr4(sc, DWC3_DEV_IMOD0, 0);

	dwc3dev_reset_ep0(sc);
	dwc3dev_ep0_arm_setup(sc);

	/* Device enables + run. */
	wr4(sc, DWC3_DEVTEN, DWC3_DEVTEN_DISC | DWC3_DEVTEN_USBRST |
	    DWC3_DEVTEN_CONNECTDONE | DWC3_DEVTEN_WKUP |
	    DWC3_DEVTEN_CMDCPLT | DWC3_DEVTEN_OVFLOW);
	v = rd4(sc, DWC3_DCTL);
	v |= DWC3_DCTL_RUN_STOP;
	dwc3dev_dctl_write_safe(sc, v);
	for (i = 0; i < 2000; i++) {
		if ((rd4(sc, DWC3_DSTS) & DWC3_DSTS_DEVCTRLHLT) == 0)
			break;
		delay(1000);
	}
	if (i >= 2000) {
		/* Linux soft_connect propagates -ETIMEDOUT here;
		 * do not arm the poll timeout or set SUSPHY. */
		printf(": DWC3 did not leave halt state\n");
		return;
	}
	printf(": DWC3 peripheral running (polled CDC ACM)\n");
	sc->sc_ready = 1;
	timeout_set(&sc->sc_to, dwc3dev_timeout, sc);
	timeout_add_msec(&sc->sc_to, 10);

	/* Re-enable SUSPHY now that gadget is running (Linux parity). */
	v = rd4(sc, DWC3_GUSB2PHYCFG0) | DWC3_GUSB2PHYCFG_SUSPHY;
	wr4(sc, DWC3_GUSB2PHYCFG0, v);
	v = rd4(sc, DWC3_GUSB3PIPECTL0) | DWC3_GUSB3PIPECTL_SUSPHY;
	wr4(sc, DWC3_GUSB3PIPECTL0, v);
	(void)r;
}

int
dwc3dev_activate(struct device *self, int act)
{
	return (0);
}

/* ---- CDC ACM tty (device side) ---- */
static int qcdwc3devopen(dev_t, int, int, struct proc *);
static int qcdwc3devclose(dev_t, int, int, struct proc *);
static int qcdwc3devread(dev_t, struct uio *, int);
static int qcdwc3devwrite(dev_t, struct uio *, int);
static int qcdwc3devioctl(dev_t, u_long, caddr_t, int, struct proc *);
static int qcdwc3devparam(struct tty *, struct termios *);
static int qcdwc3devstop(struct tty *, int);

cdev_decl(qcdwc3dev);

struct cdevsw qcdwc3devdev = cdev_tty_init(3, qcdwc3dev);


static struct dwc3dev_softc *
dwc3dev_sc(dev_t dev)
{
	return (qcdwc3dev_cd.cd_devs[minor(dev)]);
}

struct tty *qcdwc3devtty(dev_t dev)
{
	struct dwc3dev_softc *sc = dwc3dev_sc(dev);
	return (sc != NULL ? sc->sc_tty : NULL);
}

static void qcdwc3devstart(struct tty *);
static int dwc3dev_tx_chunk(struct dwc3dev_softc *, const uint8_t *, int);

static int
qcdwc3devopen(dev_t dev, int flag, int mode, struct proc *p)
{
	struct dwc3dev_softc *sc = dwc3dev_sc(dev);
	struct tty *tp;
	int s;

	if (sc == NULL || !sc->sc_ready)
		return (ENXIO);	/* attach failed before the run step */
	s = spltty();
	if (sc->sc_tty == NULL)
		tp = sc->sc_tty = ttymalloc(0);
	else
		tp = sc->sc_tty;
	splx(s);

	tp->t_oproc = qcdwc3devstart;
	tp->t_param = qcdwc3devparam;
	tp->t_dev = dev;

	if (!ISSET(tp->t_state, TS_ISOPEN)) {
		ttychars(tp);
		tp->t_iflag = TTYDEF_IFLAG;
		tp->t_oflag = TTYDEF_OFLAG;
		tp->t_cflag = TTYDEF_CFLAG;
		tp->t_lflag = TTYDEF_LFLAG;
		tp->t_ispeed = tp->t_ospeed = B115200;
		(void)qcdwc3devparam(tp, &tp->t_termios);
		ttsetwater(tp);
		SET(tp->t_state, TS_CARR_ON);
	}
	return ((*linesw[tp->t_line].l_open)(dev, tp, p));
}

static int
qcdwc3devclose(dev_t dev, int flag, int mode, struct proc *p)
{
	struct dwc3dev_softc *sc = dwc3dev_sc(dev);
	struct tty *tp;
	int s;

	if (sc == NULL)
		return (ENXIO);
	tp = sc->sc_tty;
	if (tp == NULL)
		return (0);
	(*linesw[tp->t_line].l_close)(tp, flag, p);
	s = spltty();
	CLR(tp->t_state, TS_BUSY | TS_FLUSH);
	splx(s);
	return (0);
}

static int
qcdwc3devparam(struct tty *tp, struct termios *t)
{
	struct dwc3dev_softc *sc = dwc3dev_sc(tp->t_dev);

	if (t->c_ospeed == 0 || t->c_ospeed != t->c_ispeed)
		return (EINVAL);
	if (t->c_ospeed != B115200)
		return (EINVAL);	/* v0: firmware/virtual 115200 only */
	sc->sc_line_coding[0] = 0xc200;
	sc->sc_line_coding[1] = 0x0001;
	sc->sc_line_coding[2] = 0;
	sc->sc_line_coding[3] = 8;
	tp->t_ispeed = tp->t_ospeed = t->c_ospeed;
	return (0);
}

static void
qcdwc3devstart(struct tty *tp)
{
	struct dwc3dev_softc *sc = dwc3dev_sc(tp->t_dev);
	uint8_t chunk[512];
	int n = 0, s, c;

	if (sc == NULL)
		return;
	s = spltty();
	if (ISSET(tp->t_state, TS_BUSY) ||
	    ISSET(tp->t_state, TS_TIMEOUT | TS_TTSTOP)) {
		splx(s);
		return;
	}
	SET(tp->t_state, TS_BUSY);
	while (tp->t_outq.c_cc > 0 && n < (int)sizeof(chunk)) {
		c = getc(&tp->t_outq);
		if (c < 0)
			break;
		chunk[n++] = (uint8_t)c;
	}
	splx(s);
	if (n > 0)
		(void)dwc3dev_tx_chunk(sc, chunk, n);
	s = spltty();
	CLR(tp->t_state, TS_BUSY);
	splx(s);
	ttwakeupwr(tp);
}

static int
qcdwc3devstop(struct tty *tp, int flag)
{
	int s = spltty();
	if (ISSET(tp->t_state, TS_BUSY))
		if (!ISSET(tp->t_state, TS_TTSTOP))
			SET(tp->t_state, TS_FLUSH);
	splx(s);
	return (0);
}

static int
qcdwc3devioctl(dev_t dev, u_long cmd, caddr_t data, int flags,
    struct proc *p)
{
	struct dwc3dev_softc *sc = dwc3dev_sc(dev);
	struct tty *tp = sc->sc_tty;
	int error;

	error = (*linesw[tp->t_line].l_ioctl)(tp, cmd, data, flags, p);
	if (error >= 0)
		return (error);
	error = ttioctl(tp, cmd, data, flags, p);
	return (error);
}

/* Queue one bulk-IN TRB from bounce buffer idx; bounded completion wait. */
static int
dwc3dev_tx_chunk(struct dwc3dev_softc *sc, const uint8_t *buf, int len)
{
	static int next_buf;
	struct dwc3_dma *d = &sc->sc_bulkin[next_buf & 3];
	struct dwc3_trb *ring = (struct dwc3_trb *)sc->sc_rings[1].va;
	unsigned long i;
	int idx = next_buf & 3;

	next_buf++;
	memcpy(d->va, buf, len);
	dwc3dev_trb_init(&ring[idx], d->pa, len, DWC3_TRBCTL_NORMAL,
	    1, 1, 0, 1);
	(void)dwc3dev_startxfer(sc, DWC3_PHYS_BULK_IN,
	    sc->sc_rings[1].pa + idx * sizeof(struct dwc3_trb));
	for (i = 0; i < 10000; i++) {
		(void)dwc3dev_poll_events(sc);
		if ((ring[idx].dw_ctrl & DWC3_TRB_CTRL_HWO) == 0)
			return (0);
		delay(100);
	}
	return (ETIMEDOUT);
}

static int
qcdwc3devread(dev_t dev, struct uio *uio, int flags)
{
	struct dwc3dev_softc *sc = dwc3dev_sc(dev);
	struct tty *tp = sc->sc_tty;

	(void)dwc3dev_poll_events(sc);
	return ((*linesw[tp->t_line].l_read)(tp, uio, flags));
}

static int
qcdwc3devwrite(dev_t dev, struct uio *uio, int flags)
{
	struct dwc3dev_softc *sc = dwc3dev_sc(dev);
	uint8_t chunk[512];
	int error = 0;

	(void)dwc3dev_poll_events(sc);
	while (uio->uio_resid > 0) {
		int n = uio->uio_resid > (int)sizeof(chunk) ?
		    (int)sizeof(chunk) : uio->uio_resid;
		error = uiomove(chunk, n, uio);
		if (error)
			break;
		error = dwc3dev_tx_chunk(sc, chunk, n);
		if (error)
			break;
	}
	return (error);
}

/*
 * Polled console output helper for future cons(4) wiring:
 * transmits buf on bulk-IN; bounded, best-effort (drops on timeout).
 */
int
qcdwc3dev_console_write(struct dwc3dev_softc *sc, const char *buf, int len)
{
	int off = 0;
	while (off < len) {
		int n = len - off > 512 ? 512 : len - off;
		if (dwc3dev_tx_chunk(sc, (const uint8_t *)buf + off, n))
			return (off);
		off += n;
	}
	return (off);
}
