/*
 * Copyright (c) 2026 TODO <TODO@openbsd.org>
 *
 * Permission to use, copy, modify, and distribute this software for any
 * purpose with or without fee is hereby granted, provided that the above
 * copyright notice and this permission notice appear in all copies.
 *
 * THE SOFTWARE IS PROVIDED "AS IS" AND THE AUTHOR DISCLAIMS ALL WARRANTIES
 * WITH REGARD TO THIS SOFTWARE INCLUDING ALL IMPLIED WARRANTIES OF
 * MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE IS DISCLAIMED. IN NO
 * EVENT SHALL THE AUTHOR BE LIABLE FOR ANY SPECIAL, DIRECT, INDIRECT, OR
 * CONSEQUENTIAL DAMAGES OR ANY DAMAGES WHATSOEVER RESULTING FROM LOSS OF USE,
 * DATA OR PROFITS, WHETHER IN AN ACTION OF CONTRACT, NEGLIGENCE OR OTHER
 * TORTIOUS ACTION, ARISING OUT OF OR IN CONNECTION WITH THE USE OR PERFORMANCE
 * OF THIS SOFTWARE.
 *
 * NOTE: contributor name/address above is a placeholder.  Replace it
 * with the actual author's name and address before any upstream
 * submission.  Licence text is the ISC-style grant used by the other
 * drivers in this repository.
 */

/*
 * STMicroelectronics FTS touchscreen, taimen variant (FTM4), v0.
 *
 * Hardware/DT identity (research/taimen-dtb.md sec.7c):
 *   node ftm4_fts@49 under /soc/i2c@c179000 (i2c_5) on taimen,
 *   compatible "stm,ftm4_fts", 7-bit I2C address 0x49, status "ok"
 *   after DTBO idx12 fragments 46+111 merge.  The alternate touch
 *   variant in the same DTBO (lge,sw49408 on SPI, disabled parent)
 *   is a different chip on a different bus and never matches here.
 *
 * Compatible strings: taimen/Android uses "stm,ftm4_fts", but
 * upstream Linux drivers/input/touchscreen/stmfts.c binds ONLY
 * "st,stmfts" (its stmfts_of_match table has that single entry).
 * Match both spellings so the same driver works on upstream DTs
 * (st,stmfts) and on the taimen runtime DTB (stm,ftm4_fts).
 *
 * Probe in v0 -- exactly one bounded I2C transaction, no others:
 *   Linux stmfts_read_system_info() issues
 *   i2c_smbus_read_i2c_block_data(client, STMFTS_READ_INFO=0x80,
 *   8, reg) and decodes reg[0]=chip_ver, BE16 reg[2..3]=fw_ver,
 *   reg[4]=config_id, reg[5]=config_ver, BE16 reg[6..7]=chip_id.
 *   That is a 1-byte command write (0x80), repeated start, 8-byte
 *   read -- in OpenBSD terms one iic_exec(I2C_OP_READ_WITH_STOP,
 *   cmd=&0x80/1, buf/8, I2C_F_POLL) on the acquired bus (cf.
 *   iic_smbus_read_byte() in dev/i2c/i2c_exec.c, same op shape).
 *   No retries, no sleeps, no other commands: if the chip NACKs
 *   (unpowered, in sleep, wrong/no chip) attach logs and returns.
 *
 * What v0 deliberately does NOT do (Linux stmfts_power_on() /
 * stmfts_configure() steps, all deferred -- see TODO below):
 * regulator_bulk_enable(vdd, avdd), reset-GPIO pulse (assert
 * 20 ms, deassert, wait 50 ms; plus 20 ms power-on wait), IRQ
 * enable, SYSTEM_RESET (0xa0), SLEEP_OUT (0x91), CX tuning
 * (0xa3/0xa4), FULL_FORCE_CALIBRATION (0xa2), SLEEP_IN (0x90),
 * sense-on/off, event reads.  With no power sequencing of our
 * own, the READ_INFO above only succeeds if ABL left the chip
 * powered and answerable; a failure is a clean log line, never
 * a hang or a half-configured chip.  Linux validates nothing
 * about the returned chip_id (it stores and exports it via
 * sysfs), and no FTM4-specific expected value is verified in
 * any source consulted here, so v0 likewise gates only on
 * transfer success -- plus rejecting an all-0x00/all-0xff reply
 * as implausible/absent (v0 sanity, not a chip-id match).
 *
 * Reporting is DISABLED in v0: no interrupt is established and
 * no wsmouse child is attached.  Exact next steps, in order:
 *   1. Prerequisite controller: taimen's i2c@c179000 is a QUPv2
 *      block (Linux "qcom,i2c-qup-v2.2.1"); OpenBSD 8.0 has no
 *      QUPv2 I2C driver (qciic_fdt.c matches only
 *      "qcom,geni-i2c"), so this driver cannot attach on taimen
 *      until that controller lands.  It can attach today on a
 *      GENI-i2c board carrying a st,stmfts node.
 *   2. Power/reset: regulators "vdd"/"avdd" (and "ledvdd" only
 *      if touch-key-connected) via ofw_regulator, reset GPIO
 *      via gpio_controller, then Linux sequencing verbatim:
 *      enable regulators, sleep 20 ms, reset pulse (1, 20 ms,
 *      0, 50 ms).  Taimen DT property names/phandles for these
 *      supplies are UNKNOWN from research/taimen-dtb.md (it
 *      records only compatible/reg/status) -- read them from
 *      the ABL runtime DTB before wiring this up.
 *   3. Interrupt + configure: take the interrupt from DT
 *      (ia_intr, iic_intr_establish at IPL_TTY; the interrupts
 *      value on the taimen node is likewise not recorded in
 *      research/taimen-dtb.md -- verify at runtime), request it
 *      masked (Linux IRQF_ONESHOT|IRQF_NO_AUTOEN), then run
 *      stmfts_configure(): each command is a 1-byte SMBus write
 *      (SYSTEM_RESET 0xa0, SLEEP_OUT 0x91, optional tuning
 *      0xa3/0xa4 warn-only, FULL_FORCE_CALIBRATION 0xa2)
 *      followed by waiting up to 1000 ms for a completion event
 *      (EV_CONTROLLER_READY 0x10 / EV_SLEEP_OUT_CONTROLLER_READY
 *      0x11 / EV_STATUS 0x16) delivered by the IRQ handler.
 *   4. Event path: on interrupt, read all events with command
 *      STMFTS_READ_ALL_EVENT (0x86), 8 bytes x 32 slots (256 B:
 *      STMFTS_EVENT_SIZE/ STMFTS_STACK_DEPTH in Linux).  Parse:
 *      MT enter/motion (0x03/0x05): slot=(b0>>4), x=b1 |
 *      ((b2&0x0f)<<8), y=(b2>>4) | (b3<<4), major=b4, minor=b5,
 *      orientation=b6, pressure=b7; MT leave (0x04): slot
 *      inactive; stop at NO_EVENT (0x00)/DEBUG (0xdb)/
 *      controller-ready completions.  Hover (0x07..0x09) and
 *      touch-key (0x0e) events only if the board DT enables
 *      them (Linux "touch-key-connected" prop; taimen UNKNOWN).
 *      Coordinate maxima are NOT hardcoded: take them from
 *      touchscreen properties / DT size props as Linux
 *      touchscreen_parse_properties() does (panel is 1440x2880,
 *      but the FTS report range is a chip-config value).
 *   5. wsmouse: config_found() a wsmouse child (model:
 *      dev/i2c/iatp.c -- wsmousedev_attach_args + accessops),
 *      type WSMOUSE_TYPE_TPANEL via wsmouse_configure(), scale
 *      via struct tsscale and WSMOUSEIO_SCALIBCOORDS/
 *      GCALIBCOORDS (include <dev/wscons/wsconsio.h> +
 *      <dev/wscons/wsmousevar.h>, currently not included so
 *      this file stays reporting-free).  enable = write
 *      MS_MT_SENSE_ON (0x93) (+ hover/key sense-on 0x95/0x9b
 *      if enabled); disable = sense-off (0x92/0x94/0x9a).
 *      Report contacts with wsmouse_mtstate() +
 *      wsmouse_buttons() + wsmouse_input_sync() at spltty.
 *   6. Power management/detach: SLEEP_IN (0x90) on suspend/
 *      runtime-suspend, SLEEP_OUT (0x91) on resume, regulator
 *      + reset teardown on detach, config_detach() the
 *      wsmouse child.  v0 activate/detach below are stubs.
 *
 * Integration (lead, not done by this file -- repo file only):
 *   copy to sys/dev/fdt/stmfts.c (FDT I2C client drivers such
 *   as cwfg/dapmic live there); sys/dev/fdt/files.fdt gains
 *       device          stmfts
 *       attach          stmfts at i2c
 *       file            dev/fdt/stmfts.c          stmfts
 *   and the kernel config gains `stmfts* at i2c?' (GENERIC;
 *   a TAIMEN config derived from GENERIC must not duplicate
 *   it).  No OpenBSD 8.0 driver named stmfts exists to clash.
 *   Note the i2c bus scan is DT-driven: qciic-style controllers
 *   pass the node's compatible list in ia_name/ia_namelen and
 *   the node handle in ia_cookie/ia_intr, which match/attach
 *   below rely on (via iic_is_compatible(), dev/i2c/i2c.c).
 */

#include <sys/param.h>
#include <sys/systm.h>
#include <sys/device.h>

#include <dev/i2c/i2cvar.h>

/* Linux stmfts.c commands; only READ_INFO is issued in v0. */
#define	STMFTS_READ_INFO		0x80
#define	STMFTS_INFO_LEN			8
/* Taimen DTBO node ftm4_fts@49; DT reg is authoritative. */
#define	STMFTS_TAIMEN_ADDR		0x49

struct stmfts_softc {
	struct device	 sc_dev;
	i2c_tag_t	 sc_tag;
	i2c_addr_t	 sc_addr;
	int		 sc_node;	/* DT node via ia_cookie; v0: stored
					 * only, for the TODO steps above */

	uint16_t	 sc_chip_id;	/* BE16 reg[6..7], Linux decode */
	uint8_t		 sc_chip_ver;	/* reg[0] */
	uint16_t	 sc_fw_ver;	/* BE16 reg[2..3] */
	uint8_t		 sc_config_id;	/* reg[4] */
	uint8_t		 sc_config_ver;	/* reg[5] */
};

int	stmfts_match(struct device *, void *, void *);
void	stmfts_attach(struct device *, struct device *, void *);
int	stmfts_detach(struct device *, int);
int	stmfts_activate(struct device *, int);
int	stmfts_read_info(struct stmfts_softc *);

const struct cfattach stmfts_ca = {
	sizeof(struct stmfts_softc), stmfts_match, stmfts_attach,
	stmfts_detach, stmfts_activate
};

struct cfdriver stmfts_cd = {
	NULL, "stmfts", DV_DULL
};

int
stmfts_match(struct device *parent, void *match, void *aux)
{
	struct i2c_attach_args *ia = aux;

	(void)parent;
	(void)match;
	if (ia->ia_name == NULL)
		return (0);
	/* Taimen/Android string, then upstream Linux string. */
	return (iic_is_compatible(ia, "stm,ftm4_fts") ||
	    iic_is_compatible(ia, "st,stmfts"));
}

/*
 * The single bounded probe transfer (see header): write the
 * READ_INFO command byte, repeated-start, read 8 bytes, stop.
 * I2C_F_POLL throughout so attach can never sleep on the bus;
 * exactly one attempt -- no retry loop.
 */
int
stmfts_read_info(struct stmfts_softc *sc)
{
	uint8_t cmd = STMFTS_READ_INFO;
	uint8_t reg[STMFTS_INFO_LEN];
	int error, allzero = 1, allones = 1, i;

	iic_acquire_bus(sc->sc_tag, I2C_F_POLL);
	error = iic_exec(sc->sc_tag, I2C_OP_READ_WITH_STOP, sc->sc_addr,
	    &cmd, sizeof(cmd), reg, sizeof(reg), I2C_F_POLL);
	iic_release_bus(sc->sc_tag, I2C_F_POLL);
	if (error != 0)
		return (error);

	for (i = 0; i < STMFTS_INFO_LEN; i++) {
		if (reg[i] != 0x00)
			allzero = 0;
		if (reg[i] != 0xff)
			allones = 0;
	}
	if (allzero || allones)
		return (EIO);

	/* Linux stmfts_read_system_info() field decode, verbatim. */
	sc->sc_chip_ver = reg[0];
	sc->sc_fw_ver = (reg[2] << 8) | reg[3];
	sc->sc_config_id = reg[4];
	sc->sc_config_ver = reg[5];
	sc->sc_chip_id = (reg[6] << 8) | reg[7];
	return (0);
}

void
stmfts_attach(struct device *parent, struct device *self, void *aux)
{
	struct stmfts_softc *sc = (struct stmfts_softc *)self;
	struct i2c_attach_args *ia = aux;

	(void)parent;
	sc->sc_tag = ia->ia_tag;
	sc->sc_addr = ia->ia_addr;
	/* FDT I2C controllers pass &node here (qciic/dwiic scan). */
	sc->sc_node = (ia->ia_cookie != NULL) ? *(int *)ia->ia_cookie : 0;

	if (sc->sc_tag == NULL || sc->sc_addr == 0 ||
	    sc->sc_addr > 0x7f) {
		printf(": bad i2c addr 0x%x\n", sc->sc_addr);
		return;
	}

	if (stmfts_read_info(sc) != 0) {
		printf(": no FTS chip answered READ_INFO "
		    "(addr 0x%x, unpowered/asleep/absent?)\n", sc->sc_addr);
		return;
	}

	printf(": STMicroelectronics FTS touchscreen, "
	    "chip_id 0x%04x chip_ver %u fw_ver %u "
	    "config 0x%02x/%u at 0x%x%s, reporting disabled (v0)\n",
	    sc->sc_chip_id, sc->sc_chip_ver, sc->sc_fw_ver,
	    sc->sc_config_id, sc->sc_config_ver, sc->sc_addr,
	    sc->sc_addr == STMFTS_TAIMEN_ADDR ? "" : " (not taimen 0x49!)");
}

int
stmfts_detach(struct device *self, int flags)
{
	/* v0: nothing was powered, configured, or registered. */
	(void)self;
	(void)flags;
	return (0);
}

int
stmfts_activate(struct device *self, int act)
{
	/* v0: no interrupt/wsmouse/power state to quiesce or resume. */
	(void)self;
	(void)act;
	return (0);
}
