/* image_header.S - 64-byte ARM64 Linux Image header for ABL payloads.
 *
 * Prepended (by `cat`, see Makefile shim-image.bin) to the flat
 * shim.bin.  ABL's public BootLib classifies a kernel payload by the
 * "ARM\x64" magic at +56; without it the payload is misclassified as
 * a 32-bit kernel.  The decompressed shim image must therefore start
 * with this header, whose first instruction branches over it to the
 * shim _start (entry.S) at +64.
 *
 * Layout (all little-endian, offsets from image start):
 *   +0   code0       b _shim_entry      ; branch to +64, PC-relative
 *   +4   reserved    0
 *   +8   text_offset 0x80000            ; stock taimen value, see below
 *   +16  image_size  0                  ; placeholder, see below
 *   +24  flags       0
 *   +32  code1       b _shim_entry      ; branch to +64, PC-relative
 *   +36..55 reserved 0
 *   +56  magic       0x644d5241         ; bytes 41 52 4d 64 = "ARM\x64"
 *   +60  reserved    0
 *   +64  shim _start (entry.S, appended by the Makefile cat target)
 *
 * Magic note: the LE word for bytes 41 52 4d 64 is 0x644d5241 (what
 * bootimg_info.py and the stock kernel use); 0x64454401 would encode
 * the unrelated bytes 01 44 45 64 and fail ABL's magic check.
 *
 * Register contract: both branches are plain `b` (not `bl`) and touch
 * no registers, so x0 (DTB physical address from ABL) is preserved
 * verbatim into _start, as are x1-x3 and the stack pointer.  The
 * header contains no relocations: the branches target a label in
 * this same section, so the encoding is load-address independent.
 *
 * text_offset = 0x80000 is the stock taimen value (verified on the
 * factory boot.img, see docs/boot-shim.md).  REMAINING ABL UNKNOWN:
 * public BootLib reportedly only checks the +56 magic and jumps to
 * the image start (hence the +0 branch), but whether shipped ABL
 * also honours text_offset -- e.g. loads the image text_offset bytes
 * before the intended kernel PA, or jumps to base+text_offset --
 * is unverified.  Shim code actually sits at +64, not +0x80000, so
 * a loader that jumped to base+text_offset would land past the shim.
 * A post-unlock probe (dummy payload print) must confirm which
 * semantics shipped ABL uses before this value is trusted on device.
 *
 * image_size = 0 is a placeholder.  The Linux spec uses this field
 * for the total image size; a loader that requires it can patch
 * bytes +16..+23 after the cat step with 64 + len(shim.bin).  ABL's
 * public BootLib checks only the magic, so 0 is left here rather
 * than having the Makefile depend on a patching tool.
 *
 * This file must assemble to exactly 64 bytes (enforced by the
 * Makefile image_header.bin rule).  Position-independent asm only:
 * .org/.fill/.quad/.word plus the two local branches; no absolute
 * references, no literal pools.
 */

	.text
	.balign 4
	.global arm64_image_header
	.type arm64_image_header, %function
arm64_image_header:
	b	_shim_entry	/* +0 code0: to shim _start at +64 */
	.word	0		/* +4 reserved */
	.quad	0x80000		/* +8 text_offset (stock taimen) */
	.quad	0		/* +16 image_size: placeholder 0 (see above) */
	.quad	0		/* +24 flags */
	b	_shim_entry	/* +32 code1: to shim _start at +64 */
	.org	56, 0		/* +36..+55 reserved, zero-filled */
	.word	0x644d5241	/* +56 magic "ARM\x64" (LE bytes 41 52 4d 64) */
	.word	0		/* +60 reserved */
	.org	64, 0		/* header is exactly 64 bytes */
_shim_entry:			/* +64: shim _start follows (cat) */
	.size arm64_image_header, .-arm64_image_header

	.section .note.GNU-stack,"",%progbits
