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
 * NOTE: contributor name/address above is a placeholder.  Replace it
 * with the actual author's name and address before any upstream
 * submission.
 */

#ifndef _QCUARTDM_H_
#define _QCUARTDM_H_

/*
 * External interface only.  The register definitions (including
 * the SR/MISR/ISR and IMR/CSR read/write overlays), softc, tty
 * wedge and console glue that used to live here are folded into
 * qcuartdm.c so that the OpenBSD tree patch
 * (patches/0001-qcuartdm-driver.patch) adds a single
 * self-contained file, sys/dev/fdt/qcuartdm_fdt.c, with no
 * separate header in the tree (cf. amluart.c, which keeps its
 * softc in the .c file).  Do not re-add the register defines
 * here; they would drift from the folded copy in qcuartdm.c.
 *
 * machdep.c declares qcuartdm_init_cons() locally, exactly as it
 * declares qcuart_init_cons() in OpenBSD 8.0, so this header is
 * not needed by the tree at all.  It is kept in this repository
 * only so out-of-tree consumers have the prototype in one place.
 * The tty wedge (open/close/read/write/ioctl/stop/tty via
 * cdev_tty_init, qcuartdm_intr at IPL_TTY) is likewise internal
 * to qcuartdm.c and needs no declaration here.
 */
void	qcuartdm_init_cons(void);

#endif /* _QCUARTDM_H_ */
