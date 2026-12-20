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
 * ACTION OF CONTRACT, NEGLIGENCE OR OTHER TORTIOUS ACTION; ARISING OUT OF
 * OR IN CONNECTION WITH THE USE OR PERFORMANCE OF THIS SOFTWARE.
 *
 * NOTE: contributor name/address above is a placeholder.  Replace it
 * with the actual author's name and address before any upstream
 * submission.  Licence text is the ISC-style grant used by
 * qcgpio_fdt.c / qcuartdm.c in OpenBSD 8.0.
 */

/*
 * Qualcomm MSM8998 TLMM (Top Level Mode Multiplexer) gpio/pinctrl
 * driver, v0 -- the SoC pin controller at /soc/pinctrl@03400000 on
 * taimen (compatible "qcom,msm8998-pinctrl", reg <0x3400000
 * 0xc00000>, "#gpio-cells = <2>", interrupt-controller in DT).
 *
 * This is a single-file driver modelled on OpenBSD 8.0
 * sys/dev/fdt/qcgpio_fdt.c (sc7280/sc8280xp/x1e80100) for the
 * gpio_controller(9) side, plus the pinctrl provider hook from
 * OpenBSD 8.0 dev/ofw/ofw_pinctrl.c (pinctrl_register() ->
 * pinctrl_byphandle()/pinctrl_byname()).
 *
 * Registers/values (Linux drivers/pinctrl/qcom/pinctrl-msm8998.c,
 * PINGROUP macro + msm8998_pinctrl_soc_data, fetched from torvalds/
 * linux master for this file; no Linux code copied):
 *
 *   per pin `id`, ctl_reg  = base(id) + 0x1000 * id
 *                 io_reg   = base(id) + 0x4 + 0x1000 * id
 *                 intr_cfg = base(id) + 0x8 + 0x1000 * id
 *                 intr_stat= base(id) + 0xc + 0x1000 * id
 *
 *   base(id) is NOT 0: three register windows inside the TLMM
 *   resource -- WEST 0x100000, NORTH 0x500000, EAST 0x900000.
 *   (qcgpio_fdt.c's stride-from-0 layout only works for its SoCs;
 *   applying it here would address the wrong/nonexistent windows.)
 *   The pin -> window ranges table below is the contiguous
 *   compression of the 150 PINGROUP(id, WINDOW, ...) entries.
 *
 *   ctl_reg bits: pull [1:0] (0=none, 1=pull-down, 2=keeper,
 *                 3=pull-up), mux [5:2] (function index; width 4
 *                 because nfuncs=10, i.e. GENMASK(mux_bit +
 *                 order_base_2(10) - 1, mux_bit) in pinctrl-msm.c
 *                 msm_pinctrl_set_mux()), drive-strength [8:6]
 *                 (value mA/2-1; msm_regval_to_drive inverse),
 *                 oe [9] (output enable).
 *   io_reg bits:  in [0], out [1].
 *   intr_cfg bits: enable [0], polarity [1], detection [3:2]
 *                 (0=level, 1=edge-rising, 2=edge-falling,
 *                 3=both-edges), raw_status_en [4],
 *                 target [7:5] (value 3 = KPSS/APPS for
 *                 msm8998, Linux intr_target_kpss_val -- the
 *                 same numeric 3 is named "RPM" in
 *                 qcgpio_fdt.c for its SoCs; on msm8998 it
 *                 routes to the APPS processor, see Interrupts).
 *   intr_stat bit: status [0].
 *
 * ngpios = 150 (GPIO_0..GPIO_149), from Linux
 * msm8998_pinctrl_soc_data.ngpios.  It is deliberately NOT derived
 * from the DT reg size: the taimen window is 0xc00000 bytes
 * (0xc00000 / 0x1000 = 3072) because it spans the three sparse
 * windows above plus gaps -- a DT-size quotient would be wrong
 * by 20x.  Instead the Linux value is validated at attach: the
 * DT window must cover the highest GPIO register touched
 * (EAST pin 149: 0x900000 + 149*0x1000 + 0x8).
 *
 * Pins 150..153 in Linux (SDC2_CLK 0x999000 pull bit 14 drv bit 6,
 * SDC2_CMD 0x999000 pull 11 drv 3, SDC2_DATA 0x999000 pull 9
 * drv 0, UFS_RESET 0x19d000 io+0x4 out [0] pull 3 drv 0) are
 * shared-register special functions, not GPIOs.  v0 does not
 * implement them; they stay at their ABL/Linux-default state.
 *
 * Match: only "qcom,msm8998-pinctrl".  Verified in both sources:
 * Linux msm8998_pinctrl_of_match has exactly that one entry, and
 * the taimen runtime DT node /soc/pinctrl@03400000 carries exactly
 * that compatible (research/taimen-dtb.md sec.6).  No fallback
 * compatible is accepted, so an sc7280-style node can never bind
 * this driver (and qcgpio_fdt.c likewise never binds msm8998).
 *
 * GPIO (gpio_controller in OpenBSD 8.0, dev/ofw/ofw_gpio.h):
 * config = direction only (oe bit), following every in-tree
 * FDT gpio driver (qcgpio_fdt.c, plgpio.c, bcm2835_gpio.c):
 * it does not touch the mux field.  Consumers that need a pin
 * as GPIO must first apply a pinctrl state with function="gpio"
 * (v0 supports that, see below), or rely on ABL having left
 * the pin muxed as GPIO.  get/set use io_reg in/out bits with
 * GPIO_ACTIVE_LOW handled exactly as in qcgpio_fdt.c.
 *
 * Interrupts: the TLMM summary interrupt (DT interrupt 0;
 * upstream MSM8998 GIC SPI 208, level-high) is established at
 * attach with fdt_intr_establish_idx() when DT provides one,
 * and an FDT interrupt-controller is registered, so both DT
 * interrupt consumers (<&tlmm pin type>) and gpio_controller
 * consumers (gc_intr_establish, forced both-edges as in
 * qcgpio_fdt.c, so the GPIO_ACTIVE_LOW flag cell is moot for
 * edge choice) work through the same per-pin path.  Per-pin
 * handlers live in sc_pin_ih[]; the summary handler (IPL_BIO,
 * as in qcgpio_fdt.c) walks registered pins, acks a set
 * intr_status (write 0: Linux msm_ack_intr_status with
 * intr_ack_high=0 on msm8998) and calls the consumer.
 * intr_cfg programming follows Linux pinctrl-msm.c
 * msm_gpio_irq_set_type() for the msm8998 width-2 detection
 * encoding above, with intr_target_kpss_val=3 at bit 5
 * programmed by direct MMIO -- msm8998 has no separate
 * intr_target_reg and intr_target_use_scm is ipq8064-only in
 * Linux, so no SCM call is needed.  (Value 3 is KPSS/APPS
 * here; qcgpio_fdt.c's "RPM" name for the same bits on its
 * SoCs must not be copied as a semantic claim.)  RAW_STATUS_EN
 * follows Linux mask/unmask: set on establish/unmask, cleared
 * on mask for level interrupts only (edge toggling can latch
 * spuriously).  Fallback: with no DT interrupt (e.g. a
 * synthetic QEMU virt DT) or a failed parent establish,
 * attach still completes, no interrupt-controller is
 * registered, and gc_intr_establish returns NULL (logged),
 * so boot is unaffected -- unlike qcgpio_fdt.c, which fails
 * attach without its parent.  All pins are quiesced
 * (ENABLE cleared, status acked) before the parent is
 * established so firmware leftovers cannot storm the summary
 * line.  Unverified on hardware; see the return notes.
 *
 * Pinctrl (pinmux/pinconf, v0 minimal): registers a provider
 * with pinctrl_register() (dev/ofw/ofw_pinctrl.c: every DT
 * child carrying a phandle registers this callback).  The
 * callback walks the state's mux{}/config{} subnodes (taimen
 * style; a flat state carrying pins itself is also accepted)
 * and applies, read-modify-write on ctl_reg:
 *   - "function" = "gpio"          -> mux 0, any GPIO pin
 *     (function index 0 in every Linux PINGROUP funcs[]).
 *   - "function" = "blsp_uart8_a"  -> mux 2, pins gpio4..gpio7
 *     only (Linux blsp_uart8_a group = gpio4,gpio5,gpio6,gpio7;
 *     PINGROUP(4..7, WEST, blsp_spi8, blsp_uart8_a, ...) makes
 *     blsp_uart8_a index 2).  This is the taimen console state
 *     (uart_console_active: gpio4/gpio5, drive-strength <2>,
 *     bias-disable), applied when e.g. qcuartdm.c calls
 *     pinctrl_byname(node, "default"); it is idempotent against
 *     the ABL-configured pins.
 *   - "drive-strength" (mA, even, 2..16) -> drv field mA/2-1.
 *   - bias-disable/pull-down/bus-hold/pull-up (empty props)
 *     -> pull field 0/1/2/3 (pinctrl-msm.c MSM_NO_PULL /
 *     MSM_PULL_DOWN / MSM_KEEPER / MSM_PULL_UP).
 * Anything else (other functions/pins, unknown pin names such
 * as "sdc2_clk", bad drive-strength) is logged and rejected
 * with -1 before that group touches hardware; other groups in
 * the same state may already have been applied (states are
 * mux+config pairs for the same pins in taimen DT, so a v0
 * fail-stop here still leaves the ABL state intact for the
 * rejected group).  input-enable and friends are ignored
 * (Linux's historical OE-clearing quirk for them is NOT
 * replicated).  If no TLMM provider is attached yet when a
 * consumer calls pinctrl_byname() (attach order vs DT node
 * order), the framework returns -1 and the consumer keeps
 * ABL's pin state -- which is how the console works today.
 * Full function/group tables are the TODO for v1.
 *
 * OpenBSD 8.0 integration (lead/VM, not done by this file):
 * add as sys/dev/fdt/qc8998tlmm_fdt.c; files.fdt gains
 * `device qc8998tlmm' + `attach qc8998tlmm at fdt with
 * qc8998tlmm_fdt' + `file dev/fdt/qc8998tlmm_fdt.c qc8998tlmm_fdt'
 * next to qcgpio; GENERIC/TAIMEN gains `qc8998tlmm* at fdt?'
 * (mind qcgpio's `early 1' priority in GENERIC: this driver
 * must not claim qcgpio compatibles, and it does not).
 */

#include <sys/param.h>
#include <sys/malloc.h>
#include <sys/systm.h>
#include <sys/device.h>

#include <machine/bus.h>
#include <machine/fdt.h>
#include <machine/intr.h>

#include <dev/ofw/fdt.h>
#include <dev/ofw/openfirm.h>
#include <dev/ofw/ofw_gpio.h>
#include <dev/ofw/ofw_pinctrl.h>

/* TLMM windows (offsets inside the DT reg resource), Linux above. */
#define	TLMM_WEST_BASE		0x00100000
#define	TLMM_NORTH_BASE		0x00500000
#define	TLMM_EAST_BASE		0x00900000
#define	TLMM_PIN_STRIDE		0x1000

#define	TLMM_GPIO_CFG(pin)	(0x0000 + 0x1000 * (pin))	/* + base */
#define	TLMM_GPIO_IN_OUT(pin)	(0x0004 + 0x1000 * (pin))	/* + base */
#define	TLMM_GPIO_INTR_CFG(pin)	(0x0008 + 0x1000 * (pin))	/* + base */
#define	TLMM_GPIO_INTR_STATUS(pin) (0x000c + 0x1000 * (pin))/* + base */

/* ctl_reg fields (Linux PINGROUP .pull_bit=0 .mux_bit=2 .drv_bit=6 .oe_bit=9). */
#define	TLMM_CFG_PULL_MASK	(0x3 << 0)
#define	TLMM_CFG_PULL_NONE	(0x0 << 0)	/* MSM_NO_PULL */
#define	TLMM_CFG_PULL_DOWN	(0x1 << 0)	/* MSM_PULL_DOWN */
#define	TLMM_CFG_PULL_KEEPER	(0x2 << 0)	/* MSM_KEEPER */
#define	TLMM_CFG_PULL_UP	(0x3 << 0)	/* MSM_PULL_UP */
#define	TLMM_CFG_MUX_MASK	(0xf << 2)	/* 4 bits: nfuncs=10 */
#define	TLMM_CFG_DRV_MASK	(0x7 << 6)
#define	TLMM_CFG_OE		(1 << 9)

/* io_reg fields (Linux .in_bit=0 .out_bit=1). */
#define	TLMM_IO_IN		(1 << 0)
#define	TLMM_IO_OUT		(1 << 1)

/* intr_cfg fields (Linux .intr_enable_bit=0 .intr_polarity_bit=1
 * .intr_detection_bit=2/width=2 .intr_raw_status_bit=4
 * .intr_target_bit=5, .intr_target_kpss_val=3). */
#define	TLMM_INTR_CFG_ENABLE	(1 << 0)
#define	TLMM_INTR_CFG_POLARITY	(1 << 1)
#define	TLMM_INTR_CFG_DETECT_MASK (0x3 << 2)
#define	TLMM_INTR_CFG_DETECT_LEVEL (0x0 << 2)
#define	TLMM_INTR_CFG_DETECT_EDGE_RISE (0x1 << 2)
#define	TLMM_INTR_CFG_DETECT_EDGE_FALL (0x2 << 2)
#define	TLMM_INTR_CFG_DETECT_EDGE_BOTH (0x3 << 2)
#define	TLMM_INTR_CFG_RAW_EN	(1 << 4)
#define	TLMM_INTR_CFG_TARGET_MASK (0x7 << 5)
#define	TLMM_INTR_CFG_TARGET_KPSS (0x3 << 5)
#define	TLMM_INTR_STATUS_BIT	(1 << 0)

/* Linux msm8998_pinctrl_soc_data.ngpios (see header: not DT-derived). */
#define	QCTLMM8998_NGPIOS	150

/*
 * Smallest DT window covering every register touched:
 * EAST pin 149 intr_status = 0x900000 + 149*0x1000 + 0xc (+4 bytes).
 */
#define	QCTLMM8998_MIN_REG	\
	(TLMM_EAST_BASE + (QCTLMM8998_NGPIOS - 1) * TLMM_PIN_STRIDE + 0x10)

/* Function indices used by the v0 pinctrl provider (see header). */
#define	TLMM_FUNC_GPIO		0	/* index 0 in every PINGROUP */
#define	TLMM_FUNC_BLSP_UART8_A	2	/* pins 4..7 only */

struct qc8998tlmm_intrhand {
	int (*ih_func)(void *);
	void			*ih_arg;
	void			*ih_sc;
	int			 ih_pin;
	int			 ih_level;	/* level (vs edge) type */
	int			 ih_wakeup;
};

struct qc8998tlmm_softc {
	struct device		sc_dev;

	bus_space_tag_t		sc_iot;
	bus_space_handle_t	sc_ioh;
	bus_size_t		sc_reg_size;

	void			*sc_ih;		/* TLMM summary intr */
	struct qc8998tlmm_intrhand *sc_pin_ih;
	uint32_t		*sc_pin_intr_cfg;

	struct gpio_controller	sc_gc;
	struct interrupt_controller sc_ic;
};

int	qc8998tlmm_fdt_match(struct device *, void *, void *);
void	qc8998tlmm_fdt_attach(struct device *, struct device *, void *);
int	qc8998tlmm_fdt_activate(struct device *, int);

const struct cfattach qc8998tlmm_fdt_ca = {
	sizeof(struct qc8998tlmm_softc), qc8998tlmm_fdt_match,
	qc8998tlmm_fdt_attach, NULL, qc8998tlmm_fdt_activate
};

struct cfdriver qc8998tlmm_cd = {
	NULL, "qc8998tlmm", DV_DULL
};

void	qc8998tlmm_config_pin(void *, uint32_t *, int);
int	qc8998tlmm_get_pin(void *, uint32_t *);
void	qc8998tlmm_set_pin(void *, uint32_t *, int);
void	*qc8998tlmm_intr_establish_pin(void *, uint32_t *, int,
	    struct cpu_info *, int (*)(void *), void *, char *);

void	*qc8998tlmm_intr_establish(void *, int *, int, struct cpu_info *,
	    int (*)(void *), void *, char *);
void	qc8998tlmm_intr_disestablish(void *);
void	qc8998tlmm_intr_enable(void *);
void	qc8998tlmm_intr_disable(void *);
void	qc8998tlmm_intr_barrier(void *);
int	qc8998tlmm_intr(void *);

int	qc8998tlmm_pinctrl(uint32_t, void *);

#define	HREAD4(sc, reg)						\
	(bus_space_read_4((sc)->sc_iot, (sc)->sc_ioh, (reg)))
#define	HWRITE4(sc, reg, val)					\
	bus_space_write_4((sc)->sc_iot, (sc)->sc_ioh, (reg), (val))
#define	HSET4(sc, reg, bits)					\
	HWRITE4((sc), (reg), HREAD4((sc), (reg)) | (bits))
#define	HCLR4(sc, reg, bits)					\
	HWRITE4((sc), (reg), HREAD4((sc), (reg)) & ~(bits))

/*
 * Pin -> TLMM window, compressed from the 150 Linux
 * PINGROUP(id, WINDOW, ...) entries (contiguous 0..149).
 */
static const struct {
	uint32_t		first;
	uint32_t		last;
	uint32_t		base;
} qc8998tlmm_windows[] = {
	{   0,   3, TLMM_EAST_BASE },
	{   4,   7, TLMM_WEST_BASE },
	{   8,  34, TLMM_EAST_BASE },
	{  35,  37, TLMM_NORTH_BASE },
	{  38,  39, TLMM_WEST_BASE },
	{  40,  48, TLMM_EAST_BASE },
	{  49,  52, TLMM_NORTH_BASE },
	{  53,  84, TLMM_WEST_BASE },
	{  85,  96, TLMM_EAST_BASE },
	{  97, 104, TLMM_WEST_BASE },
	{ 105, 113, TLMM_NORTH_BASE },
	{ 114, 116, TLMM_WEST_BASE },
	{ 117, 126, TLMM_EAST_BASE },
	{ 127, 129, TLMM_WEST_BASE },
	{ 130, 131, TLMM_NORTH_BASE },
	{ 132, 149, TLMM_WEST_BASE },
};

static uint32_t
qc8998tlmm_pin_base(uint32_t pin)
{
	int i;

	for (i = 0; i < nitems(qc8998tlmm_windows); i++) {
		if (pin >= qc8998tlmm_windows[i].first &&
		    pin <= qc8998tlmm_windows[i].last)
			return (qc8998tlmm_windows[i].base);
	}
	return (0);
}

/* ctl_reg offset for `pin`, or 0 if out of range / outside DT window. */
static uint32_t
qc8998tlmm_ctl_off(struct qc8998tlmm_softc *sc, uint32_t pin)
{
	uint32_t off;

	if (pin >= QCTLMM8998_NGPIOS)
		return (0);
	off = qc8998tlmm_pin_base(pin) + TLMM_GPIO_CFG(pin);
	/* io_reg at +4 must also be inside the mapped window. */
	if (off + 0x8 > sc->sc_reg_size)
		return (0);
	return (off);
}

/* intr_cfg offset for `pin` (status at +4), or 0 if invalid. */
static uint32_t
qc8998tlmm_intr_cfg_off(struct qc8998tlmm_softc *sc, uint32_t pin)
{
	uint32_t off;

	if (pin >= QCTLMM8998_NGPIOS)
		return (0);
	off = qc8998tlmm_pin_base(pin) + TLMM_GPIO_INTR_CFG(pin);
	/* intr_status at +0xc (4 bytes) must be inside the window. */
	if (off + 0x8 > sc->sc_reg_size)
		return (0);
	return (off);
}

/*
 * Clear ENABLE and ack status on every pin, so no firmware
 * leftover can assert the summary line before any pin is
 * established by a consumer.  Runs before the parent IRQ is
 * established; establish() re-enables per pin on demand.
 */
static void
qc8998tlmm_intr_quiesce(struct qc8998tlmm_softc *sc)
{
	uint32_t pin, off;

	for (pin = 0; pin < QCTLMM8998_NGPIOS; pin++) {
		if ((off = qc8998tlmm_intr_cfg_off(sc, pin)) == 0)
			continue;
		HCLR4(sc, off, TLMM_INTR_CFG_ENABLE);
		HWRITE4(sc, off + 0x4, 0);
	}
}

int
qc8998tlmm_fdt_match(struct device *parent, void *match, void *aux)
{
	struct fdt_attach_args *faa = aux;

	/* Only compatible verified in taimen DT + Linux (see header). */
	return (OF_is_compatible(faa->fa_node, "qcom,msm8998-pinctrl"));
}

void
qc8998tlmm_fdt_attach(struct device *parent, struct device *self, void *aux)
{
	struct fdt_attach_args *faa = aux;
	struct qc8998tlmm_softc *sc = (struct qc8998tlmm_softc *)self;

	if (faa->fa_nreg < 1) {
		printf(": no registers\n");
		return;
	}
	if (faa->fa_reg[0].size < QCTLMM8998_MIN_REG) {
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

	sc->sc_pin_ih = mallocarray(QCTLMM8998_NGPIOS,
	    sizeof(*sc->sc_pin_ih), M_DEVBUF, M_WAITOK | M_ZERO);
	sc->sc_pin_intr_cfg = mallocarray(QCTLMM8998_NGPIOS,
	    sizeof(*sc->sc_pin_intr_cfg), M_DEVBUF, M_WAITOK | M_ZERO);

	/* No firmware leftover may assert the summary line. */
	qc8998tlmm_intr_quiesce(sc);

	/*
	 * TLMM summary interrupt (DT interrupt 0, via fa_intr).
	 * Absent or failed: keep the GPIO/pinctrl attach and let
	 * gc_intr_establish fail cleanly per pin (see header), so
	 * a DT without interrupts (QEMU virt) still boots.
	 */
	if (faa->fa_nintr >= 1)
		sc->sc_ih = fdt_intr_establish_idx(faa->fa_node, 0, IPL_BIO,
		    qc8998tlmm_intr, sc, sc->sc_dev.dv_xname);

	sc->sc_gc.gc_node = faa->fa_node;
	sc->sc_gc.gc_cookie = sc;
	sc->sc_gc.gc_config_pin = qc8998tlmm_config_pin;
	sc->sc_gc.gc_get_pin = qc8998tlmm_get_pin;
	sc->sc_gc.gc_set_pin = qc8998tlmm_set_pin;
	sc->sc_gc.gc_intr_establish = qc8998tlmm_intr_establish_pin;
	gpio_controller_register(&sc->sc_gc);

	if (sc->sc_ih != NULL) {
		sc->sc_ic.ic_node = faa->fa_node;
		sc->sc_ic.ic_cookie = sc;
		sc->sc_ic.ic_establish = qc8998tlmm_intr_establish;
		sc->sc_ic.ic_disestablish = qc8998tlmm_intr_disestablish;
		sc->sc_ic.ic_enable = qc8998tlmm_intr_enable;
		sc->sc_ic.ic_disable = qc8998tlmm_intr_disable;
		sc->sc_ic.ic_barrier = qc8998tlmm_intr_barrier;
		fdt_intr_register(&sc->sc_ic);
	}

	pinctrl_register(faa->fa_node, qc8998tlmm_pinctrl, sc);

	printf(": %u gpios", QCTLMM8998_NGPIOS);
	if (sc->sc_ih == NULL) {
		if (faa->fa_nintr < 1)
			printf(", no interrupt in DT");
		else
			printf(", can't establish interrupt");
	}
	printf("\n");
}

int
qc8998tlmm_fdt_activate(struct device *self, int act)
{
	struct qc8998tlmm_softc *sc = (struct qc8998tlmm_softc *)self;
	uint32_t pin, off;

	switch (act) {
	case DVACT_SUSPEND:
		for (pin = 0; pin < QCTLMM8998_NGPIOS; pin++) {
			if (sc->sc_pin_ih[pin].ih_func == NULL)
				continue;
			if ((off = qc8998tlmm_intr_cfg_off(sc, pin)) == 0)
				continue;
			sc->sc_pin_intr_cfg[pin] = HREAD4(sc, off);
			if (!sc->sc_pin_ih[pin].ih_wakeup)
				HCLR4(sc, off, TLMM_INTR_CFG_ENABLE);
		}
		break;
	case DVACT_RESUME:
		for (pin = 0; pin < QCTLMM8998_NGPIOS; pin++) {
			if (sc->sc_pin_ih[pin].ih_func == NULL)
				continue;
			if ((off = qc8998tlmm_intr_cfg_off(sc, pin)) == 0)
				continue;
			HWRITE4(sc, off, sc->sc_pin_intr_cfg[pin]);
		}
		break;
	}

	return (0);
}

void
qc8998tlmm_config_pin(void *cookie, uint32_t *cells, int config)
{
	struct qc8998tlmm_softc *sc = cookie;
	uint32_t pin = cells[0];
	uint32_t off;

	if ((off = qc8998tlmm_ctl_off(sc, pin)) == 0)
		return;

	/* Direction only; mux is the pinctrl provider's job. */
	if (config & GPIO_CONFIG_OUTPUT)
		HSET4(sc, off, TLMM_CFG_OE);
	else
		HCLR4(sc, off, TLMM_CFG_OE);
}

int
qc8998tlmm_get_pin(void *cookie, uint32_t *cells)
{
	struct qc8998tlmm_softc *sc = cookie;
	uint32_t pin = cells[0];
	uint32_t flags = cells[1];
	uint32_t off, reg;
	int val;

	if ((off = qc8998tlmm_ctl_off(sc, pin)) == 0)
		return (0);

	reg = HREAD4(sc, off + 0x4);	/* TLMM_GPIO_IN_OUT */
	val = !!(reg & TLMM_IO_IN);
	if (flags & GPIO_ACTIVE_LOW)
		val = !val;
	return (val);
}

void
qc8998tlmm_set_pin(void *cookie, uint32_t *cells, int val)
{
	struct qc8998tlmm_softc *sc = cookie;
	uint32_t pin = cells[0];
	uint32_t flags = cells[1];
	uint32_t off;

	if ((off = qc8998tlmm_ctl_off(sc, pin)) == 0)
		return;

	if (flags & GPIO_ACTIVE_LOW)
		val = !val;

	if (val)
		HSET4(sc, off + 0x4, TLMM_IO_OUT);
	else
		HCLR4(sc, off + 0x4, TLMM_IO_OUT);
}

/*
 * gpio_controller entry: cells = {pin, flags}.  As in
 * qcgpio_fdt_intr_establish_pin(), force both-edges (DT type
 * 3) and delegate to the interrupt-controller path, so the
 * ACTIVE_LOW flag does not select a polarity; consumers read
 * the level in their handler.  Without a parent interrupt
 * this fails cleanly with NULL (the ENOTSUP equivalent).
 */
void *
qc8998tlmm_intr_establish_pin(void *cookie, uint32_t *cells, int ipl,
    struct cpu_info *ci, int (*func)(void *), void *arg, char *name)
{
	struct qc8998tlmm_softc *sc = cookie;
	int icells[2];

	icells[0] = cells[0];
	icells[1] = 3; /* both edges */
	return (qc8998tlmm_intr_establish(sc, icells, ipl, ci, func, arg, name));
}

/*
 * interrupt_controller entry: cells = {pin, DT type} with
 * type 1=edge-rising, 2=edge-falling, 3=edge-both,
 * 4=level-high, 8=level-low (qcgpio_fdt.c cases).
 * Programs intr_cfg per Linux pinctrl-msm.c width-2 rules:
 * detection 0=level/1=rise/2=fall/3=both, polarity set for
 * every edge type and for level-high, clear for level-low.
 * (Linux sets polarity for both-edges too; qcgpio_fdt.c
 * leaves it clear in that case -- followed Linux here, as
 * msm8998 declares detection width 2.)  Unsupported types
 * and bad pins return NULL without touching hardware.
 */
void *
qc8998tlmm_intr_establish(void *cookie, int *cells, int ipl,
    struct cpu_info *ci, int (*func)(void *), void *arg, char *name)
{
	struct qc8998tlmm_softc *sc = cookie;
	struct qc8998tlmm_intrhand *ih;
	uint32_t reg, off;
	int pin = cells[0];
	int type = cells[1];
	int level;

	(void)ci;
	(void)name;
	if (sc->sc_ih == NULL) {
		printf("%s: gpio interrupt pin %d: no parent interrupt\n",
		    sc->sc_dev.dv_xname, pin);
		return (NULL);
	}
	if (pin < 0 || (off = qc8998tlmm_intr_cfg_off(sc, pin)) == 0) {
		printf("%s: bad gpio interrupt pin %d\n",
		    sc->sc_dev.dv_xname, pin);
		return (NULL);
	}
	switch (type) {
	case 1:	/* edge rising */
	case 2:	/* edge falling */
	case 3:	/* edge both */
		level = 0;
		break;
	case 4:	/* level high */
	case 8:	/* level low */
		level = 1;
		break;
	default:
		printf("%s: gpio interrupt pin %d: unsupported type %d\n",
		    sc->sc_dev.dv_xname, pin, type);
		return (NULL);
	}

	ih = &sc->sc_pin_ih[pin];
	ih->ih_func = func;
	ih->ih_arg = arg;
	ih->ih_sc = sc;
	ih->ih_pin = pin;
	ih->ih_level = level;
	ih->ih_wakeup = 0;
	if (ipl & IPL_WAKEUP) {
		ih->ih_wakeup = 1;
		intr_set_wakeup(sc->sc_ih);
	}

	/* Route to KPSS/APPS, latch raw status, keep ENABLE off
	 * until the stale latch below is acked (Linux set_type). */
	reg = HREAD4(sc, off);
	reg &= ~(TLMM_INTR_CFG_ENABLE | TLMM_INTR_CFG_DETECT_MASK |
	    TLMM_INTR_CFG_POLARITY | TLMM_INTR_CFG_TARGET_MASK);
	reg |= TLMM_INTR_CFG_TARGET_KPSS | TLMM_INTR_CFG_RAW_EN;
	switch (type) {
	case 1:
		reg |= TLMM_INTR_CFG_DETECT_EDGE_RISE |
		    TLMM_INTR_CFG_POLARITY;
		break;
	case 2:
		reg |= TLMM_INTR_CFG_DETECT_EDGE_FALL |
		    TLMM_INTR_CFG_POLARITY;
		break;
	case 3:
		reg |= TLMM_INTR_CFG_DETECT_EDGE_BOTH |
		    TLMM_INTR_CFG_POLARITY;
		break;
	case 4:
		reg |= TLMM_INTR_CFG_DETECT_LEVEL |
		    TLMM_INTR_CFG_POLARITY;
		break;
	case 8:
		reg |= TLMM_INTR_CFG_DETECT_LEVEL;
		break;
	}
	HWRITE4(sc, off, reg);
	HWRITE4(sc, off + 0x4, 0);	/* ack stale status */
	HSET4(sc, off, TLMM_INTR_CFG_ENABLE);

	return (ih);
}

void
qc8998tlmm_intr_disestablish(void *cookie)
{
	struct qc8998tlmm_intrhand *ih = cookie;

	qc8998tlmm_intr_disable(cookie);
	ih->ih_func = NULL;
}

void
qc8998tlmm_intr_enable(void *cookie)
{
	struct qc8998tlmm_intrhand *ih = cookie;
	struct qc8998tlmm_softc *sc = ih->ih_sc;
	uint32_t off;

	if ((off = qc8998tlmm_intr_cfg_off(sc, ih->ih_pin)) == 0)
		return;
	/* Linux unmask: RAW must be on for edges to latch and
	 * for a level still asserted at re-enable to fire. */
	HSET4(sc, off, TLMM_INTR_CFG_RAW_EN | TLMM_INTR_CFG_ENABLE);
}

void
qc8998tlmm_intr_disable(void *cookie)
{
	struct qc8998tlmm_intrhand *ih = cookie;
	struct qc8998tlmm_softc *sc = ih->ih_sc;
	uint32_t off;

	if ((off = qc8998tlmm_intr_cfg_off(sc, ih->ih_pin)) == 0)
		return;
	HCLR4(sc, off, TLMM_INTR_CFG_ENABLE);
	/* Linux mask: stop level re-latch while masked; edge
	 * RAW stays on so edges latch (toggling it can latch
	 * spurious status on edge types). */
	if (ih->ih_level)
		HCLR4(sc, off, TLMM_INTR_CFG_RAW_EN);
}

void
qc8998tlmm_intr_barrier(void *cookie)
{
	struct qc8998tlmm_intrhand *ih = cookie;
	struct qc8998tlmm_softc *sc = ih->ih_sc;

	if (sc->sc_ih != NULL)
		intr_barrier(sc->sc_ih);
}

/*
 * TLMM summary handler.  Walks registered pins only, acks a
 * set status (write 0) before calling the consumer, as Linux
 * irq_ack precedes the handler: an edge arriving during the
 * consumer then latches fresh status for the next summary
 * instead of being erased by a post-call ack.  (qcgpio_fdt.c
 * acks after the call; followed Linux here.)
 */
int
qc8998tlmm_intr(void *arg)
{
	struct qc8998tlmm_softc *sc = arg;
	struct qc8998tlmm_intrhand *ih;
	uint32_t off, stat;
	int pin, handled = 0;

	for (pin = 0; pin < QCTLMM8998_NGPIOS; pin++) {
		ih = &sc->sc_pin_ih[pin];
		if (ih->ih_func == NULL)
			continue;
		if ((off = qc8998tlmm_intr_cfg_off(sc, pin)) == 0)
			continue;
		stat = HREAD4(sc, off + 0x4);
		if (stat & TLMM_INTR_STATUS_BIT) {
			HWRITE4(sc, off + 0x4, 0);
			ih->ih_func(ih->ih_arg);
			handled = 1;
		}
	}

	return (handled);
}

/* Parse a DT pin name "gpio<N>" (taimen/Linux pinctrl string form). */
static int
qc8998tlmm_parse_pin(const char *s, uint32_t *pin)
{
	uint32_t val = 0;
	int digits = 0;

	if (strncmp(s, "gpio", 4) != 0)
		return (-1);
	s += 4;
	while (*s >= '0' && *s <= '9') {
		val = val * 10 + (*s - '0');
		if (val >= QCTLMM8998_NGPIOS)
			return (-1);
		s++;
		digits++;
	}
	if (digits == 0 || *s != '\0')
		return (-1);
	*pin = val;
	return (0);
}

/*
 * Apply one mux{}/config{} subnode (or a flat state node).
 * Returns 0 on success (or if the node carries no "pins"),
 * -1 on a v0-unsupported/invalid group (nothing in this
 * group was written).  Sets *applied if any field was written.
 */
static int
qc8998tlmm_pinctrl_group(struct qc8998tlmm_softc *sc, int node, int *applied)
{
	char *pins, *p, *end;
	char func[64];
	uint32_t len, strength, pull = 0, mux = 0;
	int has_func = 0, has_strength = 0, has_pull = 0, rv = 0;

	len = OF_getproplen(node, "pins");
	if (len <= 0)
		return (0);

	/* Function (mux) part: only the two v0-supported forms. */
	if (OF_getproplen(node, "function") > 0) {
		if (OF_getprop(node, "function", func, sizeof(func)) <= 0) {
			printf("%s: pinctrl: bad function prop\n",
			    sc->sc_dev.dv_xname);
			return (-1);
		}
		func[sizeof(func) - 1] = '\0';
		has_func = 1;
		if (strcmp(func, "gpio") == 0) {
			mux = TLMM_FUNC_GPIO;
		} else if (strcmp(func, "blsp_uart8_a") == 0) {
			mux = TLMM_FUNC_BLSP_UART8_A;
		} else {
			printf("%s: pinctrl: unsupported function '%s' "
			    "(v0: gpio, blsp_uart8_a only)\n",
			    sc->sc_dev.dv_xname, func);
			return (-1);
		}
	}

	/* Pinconf part. */
	if (OF_getproplen(node, "drive-strength") > 0) {
		strength = OF_getpropint(node, "drive-strength", 0);
		/* Linux msm_config_group_set(): even, 2..16 mA. */
		if (strength < 2 || strength > 16 || (strength & 1)) {
			printf("%s: pinctrl: bad drive-strength %u\n",
			    sc->sc_dev.dv_xname, strength);
			return (-1);
		}
		has_strength = 1;
	} else {
		strength = 0;
	}
	if (OF_getproplen(node, "bias-disable") == 0) {
		pull = TLMM_CFG_PULL_NONE;
		has_pull = 1;
	} else if (OF_getproplen(node, "bias-pull-down") == 0) {
		pull = TLMM_CFG_PULL_DOWN;
		has_pull = 1;
	} else if (OF_getproplen(node, "bias-pull-up") == 0) {
		pull = TLMM_CFG_PULL_UP;
		has_pull = 1;
	} else if (OF_getproplen(node, "bias-bus-hold") == 0) {
		pull = TLMM_CFG_PULL_KEEPER;
		has_pull = 1;
	}
	/* input-enable/input-disable etc.: ignored in v0 (see header). */

	if (!has_func && !has_strength && !has_pull)
		return (0);

	pins = malloc(len, M_TEMP, M_WAITOK);
	if (OF_getprop(node, "pins", pins, len) <= 0) {
		free(pins, M_TEMP, len);
		return (-1);
	}
	end = pins + len;

	/* Pass 1: validate every pin name (and uart8_a range). */
	for (p = pins; p < end; p += strlen(p) + 1) {
		uint32_t pin;

		if (qc8998tlmm_parse_pin(p, &pin) != 0 ||
		    qc8998tlmm_ctl_off(sc, pin) == 0) {
			printf("%s: pinctrl: bad/unsupported pin '%s'\n",
			    sc->sc_dev.dv_xname, p);
			rv = -1;
			break;
		}
		if (has_func && mux == TLMM_FUNC_BLSP_UART8_A &&
		    (pin < 4 || pin > 7)) {
			printf("%s: pinctrl: pin %u not in "
			    "blsp_uart8_a group\n", sc->sc_dev.dv_xname, pin);
			rv = -1;
			break;
		}
	}

	/* Pass 2: read-modify-write ctl_reg for each pin. */
	if (rv == 0) {
		for (p = pins; p < end; p += strlen(p) + 1) {
			uint32_t pin, off, val;

			(void)qc8998tlmm_parse_pin(p, &pin);
			off = qc8998tlmm_ctl_off(sc, pin);
			val = HREAD4(sc, off);
			if (has_func) {
				val &= ~TLMM_CFG_MUX_MASK;
				val |= (mux << 2);
			}
			if (has_pull) {
				val &= ~TLMM_CFG_PULL_MASK;
				val |= pull;
			}
			if (has_strength) {
				val &= ~TLMM_CFG_DRV_MASK;
				val |= ((strength / 2 - 1) << 6);
			}
			HWRITE4(sc, off, val);
		}
		*applied = 1;
	}

	free(pins, M_TEMP, len);
	return (rv);
}

int
qc8998tlmm_pinctrl(uint32_t phandle, void *cookie)
{
	struct qc8998tlmm_softc *sc = cookie;
	int node, child, applied = 0, rv = 0;

	node = OF_getnodebyphandle(phandle);
	if (node == 0)
		return (-1);

	for (child = OF_child(node); child; child = OF_peer(child)) {
		if (qc8998tlmm_pinctrl_group(sc, child, &applied) != 0)
			rv = -1;
	}
	/* Flat state (no mux{}/config{} subnodes): pins on the state itself. */
	if (!applied && OF_getproplen(node, "pins") > 0) {
		if (qc8998tlmm_pinctrl_group(sc, node, &applied) != 0)
			rv = -1;
	}

	return ((rv == 0 && applied) ? 0 : -1);
}
