# C.12 Phase C — framebuffer fallback feasibility (ABL splash → simplefb)

Scope: read-only research, no code. Question: can the ABL/XBL splash
framebuffer, still live on the panel at handoff, be reused as an OpenBSD
`simplefb`/`wsdisplay` console (early text, stage dots, panic visibility)
without programming DPU/DSI/MMCC? Sources: merged base+DTBO-idx12 DT
(`research/taimen-dtb.md`, `research/c10-effective-dtb.md`,
`research/c10-dtbo12.md`; host merge `/tmp/opencode/c10-dtbo12/mergework/`),
OpenBSD 8.0 sources in `/tmp/opencode_a1/src/sys`, downstream Android wahoo
kernel sparse clone `/tmp/opencode/android-wahoo/` (labelled downstream
where used), repo `boot/shim_main.c`, `kernel/TAIMEN`.
Everything runtime is **[VERIFY ON DEVICE]** — nothing here has run on HW.

## 0. Verdict (ladder summary)

| Rung | What | Console text? | Blocking unknowns |
|---|---|---|---|
| FB0a | Do nothing; panel GRAM holds ABL splash | No (static image only) | None to *try*; any MDSS-touching driver can kill it |
| FB0b | Shim writes dot/byte-lane patterns pre-jump, no DT change | No (diagnostic dots) | DPU still scanning? which buffer offset? cache flush |
| FB0c | Shim full-frame bars/lines → measure stride/bpp/format | No | Same + pattern interpretation needs a human eye/photo |
| FB1 | Shim injects `/chosen/framebuffer` simplefb node, `stdout-path` stays serial | Userspace tty text at mountroot only; kernel msg stays serial | Format/stride probed; `no-map` reservation (blocker, §4); FDT-insertion machinery in shim |
| FB2 | Same node, `stdout-path` → fb | Full kernel console incl. panic, from `consinit()` | All FB1 + sacrifices serial early console and DDB input (§5) |

FB1 is feasible and is the right target (serial stays primary, per
`research/mdss-plan.md` §7 console policy). FB2 is feasible mechanically
but trades away the only reliable debug channel on this project — only
worth it if the serial cable is unavailable. FB0b/FB0c are cheap,
high-information probes that must come first: **format/stride/offset/
DPU-state are all currently [UNKNOWN]**, and §6 shows exactly how each
guess fails on screen.

## 1. The memory: `cont_splash_mem` in the merged DTB

Verified in base (`taimen-dtb.md:84`, `c10-effective-dtb.md:120`) and
**unchanged by DTBO idx12 except `status="disabled"`**
(`c10-dtbo12.md:199`, frag 95; merged tree re-checked on host):

```
/reserved-memory/splash_region@9d600000 {
    status = "disabled";            // added by DTBO frag95 only
    reg = <0x00 0x9d600000 0x00 0x2400000>;
    label = "cont_splash_mem";
    // NO compatible, NO no-map, NO linux,contiguous-region prop here
};
```

- PA `0x9d600000`, size `0x2400000` = 37,748,736 B = **36 MiB**, end
  `0x9fa00000`. Root cells are 2/2, so `reg` is 4 cells.
- The consumer link exists in base only as
  `/soc/qcom,mdss_mdp@c900000/qcom,mdss_fb_primary/qcom,cont-splash-memory`
  with `linux,contiguous-region = <0x184>` (phandle → splash_region).
  DTBO frags 16/18/20/24 re-merge that child with an **empty**
  `linux,contiguous-region;` — in the merged tree the phandle link is
  cleared (host merge check). So merged runtime DT does **not** tie
  fb0 to this region; treats of "Android cont-splash handoff reuses
  this buffer" do not apply automatically. The region is, at runtime,
  an unclaimed labelled reservation with `status="disabled"`.
- `bootloader-analysis.md:77-78`: ABL exposes no UEFI/GOP to the
  payload; the XBL/ABL splash frame "remains in `cont_splash_mem`".
  That the panel is still lit at payload jump is the working premise
  (`mdss-plan.md` DISP0a/b); whether the DPU pipe is still *scanning*
  that buffer, stopped after a cmd-mode GRAM push, or scanning a
  different buffer entirely is **[UNKNOWN]** (§7 probes settle it).

### 1.1 Size arithmetic against panel geometry

Panel nodes (both taimen variants, host decompile of DTBO frags 15–21,
e.g. `entry12.dts:879-893`): width `0x5a0`=1440, height `0xb40`=2880,
`mdss-dsi-bpp=<0x18>`=24, `color-order="rgb_swap_rgb"`, DSC 1.1,
cmd-mode, 60 Hz (matches `docs/hardware.md:61-64`,
`mdss-plan.md` §2). Tight-packed frame sizes at 1440×2880:

| bpp | frame bytes | hex | frames in 36 MiB |
|---|---|---|---|
| 32 (4 B/px) | 16,588,800 | `0xfd2000` | 2 (slack `0x45c000`, 4.36 MiB) |
| 24 (3 B/px) | 12,441,600 | `0xbdd800` | 3 (2 frames leave 12.3 MiB slack) |
| 16 (2 B/px) | 8,294,400 | `0x7e9000` | 4 |

Conclusions are limited: the region comfortably holds a double-buffered
32 bpp full frame, or 24 bpp with room to spare. It does **not**
discriminate bpp, and says nothing about stride padding (e.g. 32-px
alignment is already tight at 1440; 256 B-aligned stride would be 5888,
still fits twice: `2×5888×2880=0x2058000`).

One weak circumstantial data point: `crash_fb_mem@0xb0200000`
size `0xc00000` (12 MiB, DTBO frag 95, `taimen-dtb.md:189`) is **smaller**
than a tight 32 bpp frame but fits a tight 24 bpp frame with only
`0x22800` (141,312 B) to spare. If crash_fb is a full-frame native-res
buffer that hints 24 bpp — but its res/format/crop are unstated, so
this is not evidence to pick `r8g8b8`. Flagged here only so nobody
"discovers" it later as proof.

## 2. What the DTB does and does not say about format/stride

**There are no framebuffer format/stride/width/height properties
anywhere in the merged stock DT.** Grep over the host-merged decompile:
no `simple-framebuffer` compatible, no bare `format`/`stride`/`width`/
`height` props on any display node. Specifically:

| Node | Props present | Relevance |
|---|---|---|
| `splash_region@9d600000` | `reg`, `label="cont_splash_mem"`, `status="disabled"` | Address/size only (§1). No `no-map` — see §4 blocker. |
| `mdss_fb_primary` (`qcom,mdss-fb`) | `cell-index=<0>`, `qcom,cont-splash-memory` child (link cleared by DTBO, §1) | No geometry/format. |
| `qcom,mdss_mdp@c900000` | `reg 0xc900000/0x90000` + vbif, `qcom,mdss-mdp-reg-offset=<0x1000>`, `qcom,mdss-pipe-vig-off=<0x5000 0x7000 0x9000 0xb000>`, max-pipe/mixer width `0xa00` (2560, a hardware cap, not an fb width) | Register-probe base/offsets for §7; nothing about the splash layout. |
| Panel nodes (sw43402 ×3, sw49408, + 20 others) | width/height/bpp/color-order/DSC/timings/backlight | **DSI-link** description after DPU+DSC, see trap below. |

**Trap: panel `bpp=24` is not the DRAM framebuffer bpp.** The panel
node describes what the DSI host sends to the panel (DSC-compressed,
cmd-mode). The DRAM buffer the DPU scans is in whatever format the
producer (ABL/XBL splash code) programmed into the SSPP pipe — an
independent choice. Android's own stack proves the decoupling:
downstream `mdss_fb.c:1300` defaults `fb_imgType = MDP_RGBA_8888`
(32 bpp) regardless of panel bpp 24. Choosing OpenBSD format string
`r8g8b8` (24 bpp) from the panel node alone would be a coin flip
against the more likely 32 bpp.

Downstream-only evidence (Android wahoo kernel, **not** ABL, use as
priors not facts):

- Android fb0 stride rule: `mdss_mdp_fb_stride()` returns
  `ALIGN(xres,32)*bpp` for fb0 (`mdss_mdp.c:272-282` downstream) —
  for xres 1440 that equals the tight stride at any bpp. If ABL's
  splash writer follows the same convention (EDK2 GOP
  `PixelsPerScanLine` is also normally == width), **tight stride is
  the best prior** — but padded strides (128 B/256 B alignment) remain
  possible and §6 shows even a 128 B/row error is destructive.
- ABL is an EDK2 application (`LinuxLoader.efi`,
  `bootloader-analysis.md` §2); UEFI GOP pixel formats are always
  32 bpp (`PixelBlueGreenRedReserved8BitPerColor` /
  `PixelRedGreenBlueReserved8BitPerColor`, cf. efiboot's table at
  `efiboot.c:450-458`). If the splash was rendered through a GOP-like
  path it is 32 bpp with a reserved/x byte; if XBL's LK-derived display
  driver wrote it directly, 24 bpp RGB888 is equally plausible.
  **[UNKNOWN]** — probe, don't guess (§7).

So from DT alone the honest statement is: `width=1440, height=2880`
are *likely* (native panel res, bootloader splash normally unscaled),
everything else — bpp, channel order, alpha/x semantics, stride,
linear vs UBWC/tiled, live buffer offset — is unknown.

## 3. OpenBSD 8.0 `simplefb` requirements (exact)

Source: `/tmp/opencode_a1/src/sys/dev/fdt/simplefb.c` (v1.23).
`kernel/TAIMEN:131-132` already has `simplefb* at fdt?` +
`wsdisplay* at simplefb?`; the `simplefb` device definition pulls in
rasops15/16/24/32 automatically (`sys/dev/fdt/files.fdt:28`), so all
depths below are compiled in.

### 3.1 Node properties actually read

`simplefb_match` (`simplefb.c:117-130`): needs `fa_nreg ≥ 1` with
`reg[0].size != 0`, compatible contains **`simple-framebuffer`**, and
the base PA must not already be claimed by another rasops fb
(`rasops_check_framebuffer`, matters once a real MDSS driver exists).

`simplefb_init` (`simplefb.c:222-255`) fills `rasops_info` from:

| Prop | Type | Failure if absent/wrong |
|---|---|---|
| `compatible` | string list incl. `simple-framebuffer` | no match, driver silent |
| `reg` | addr+size per parent cells (root is 2/2 here → 4 cells `<0 0x9d600000 0 0x2400000>` for the whole region) | no match (size 0) / map fails |
| `format` | string, **must exactly equal** one table entry (below) | `simplefb_init` returns the string; attach prints `unsupported format`, no wsdisplay (`:144-148`); early-cons path silently installs nothing (`:376-377`) |
| `width` | u32 cells (`OF_getpropint`, default 0) | 0 → degenerate rasops geometry; effectively mandatory |
| `height` | u32 | same |
| `stride` | u32 **bytes per scanline** (not pixels) | 0/mismatch → §6 shear; also used for the `RI_CLEAR` memset of `stride×height` bytes (`rasops.c:398-402` in reconfig) — over-claim can write past the mapped reg |

Depth/channel layout derive **only** from `format` (`:49-60`):

```
r5g6b5 (16)  x1r5g5b5/a1r5g5b5 (15)  r8g8b8 (24)
x8r8g8b8/a8r8g8b8 (32)  x8b8g8r8/a8b8g8r8 (32)  x2r10g10b10/a2r10g10b10 (32)
```

Naming is MSB→LSB within the pixel word (matches rasops defaults for
the layout-less entries, `rasops32.c:49-57`: `x8b8g8r8` ⇒ word
`0xXXBBGGRR`, LE memory bytes R,G,B,X). Depth 24 (`r8g8b8`) is
supported via rasops24. `status` is not read by simplefb itself but
the fdt match path skips disabled nodes (§4 placement relies on
`status="okay"` like efiboot, below).

### 3.2 Where the node must live

Two distinct discovery paths, both stock:

1. **Deferred attach (the normal path):** `mainbus_attach_framebuffer`
   (`sys/arch/arm64/dev/mainbus.c:411-437`) scans **children of
   `/chosen` only** for `compatible=simple-framebuffer` and attaches
   them via `config_mountroot` — i.e. at mountroot time, explicitly
   "to give other drivers a chance to claim it" (`mainbus.c:160-163`).
   A node placed under `/soc` or `/` is *not* found by this scan
   (efiboot checks `/` for firmware-placed nodes, `efiboot.c:427-440`,
   but the kernel deferred path does not).
2. **Early console:** `simplefb_init_cons()` (`simplefb.c:354-396`),
   called last in the `consinit()` sweep (`machdep.c:215`), probes via
   `fdt_find_cons("simple-framebuffer")` — succeeds only if
   `/chosen/stdout-path` resolves (alias or full path) to a node whose
   compatible includes `simple-framebuffer` (`machdep.c:140-185`).
   On success it maps `reg`, runs `simplefb_init` + `rasops_init`
   immediately (with `RI_CLEAR` set, so the whole claimed frame is
   memset at consinit), and `wsdisplay_cnattach`s.
   `fdt_find_cons` ignores `status` (early-console.md §1.2), but the
   deferred path does not.

Canonical placement is therefore a **child of `/chosen`**, exactly as
efiboot synthesizes it from GOP (`efiboot.c:504-516`): node named
`framebuffer`, props `status="okay"`, `format`, `stride`, `height`,
`width`, `reg`, `compatible="simple-framebuffer"`. That is the shape
the shim should replicate (§4).

## 4. Can the shim inject such a node?

**Shape: proven. Machinery: not yet present. Plus a reservation blocker.**

### 4.1 The reservation blocker (must fix for any kernel-visible fb)

`splash_region` has **no `no-map`** (§1). OpenBSD's allocator setup
removes only `no-map` children from `/memory`
(`machdep.c:1065-1079`: skip if `no-map` prop absent). Therefore the
36 MiB at `0x9d600000` will be handed to UVM as ordinary RAM. If the
kernel then also maps it as a framebuffer, fb writes corrupt heap
pages and heap writes corrupt the display — silent memory corruption,
not just a garbled screen. The current shim has the same blind spot:
its placement search only avoids `no-map` ranges
(`boot/shim_main.c:295-301` collects only no-map children;
`:575-576` comment/logic), so the 64 MiB kernel block could in
principle be placed over the splash region too (in practice placement
starts just past the ramdisk/DTB and climbs in 2 MiB steps, so overlap
with `0x9d600000` is unlikely but not excluded by construction).

Fix options (report-level, no code chosen here):

- **(a)** Shim adds an empty `no-map` prop to `splash_region` in its
  DTB copy. The string `"no-map"` already exists in the merged DTB
  strings block (nameoff reusable, verified on host), so this is one
  small struct-insertion — but it is still an insertion (§4.2).
  Note the shim walks the *original* DTB before copying
  (`boot/shim_main.c:485-497`), so shim-side placement in the same
  boot would not see the added `no-map` unless the shim also records
  the splash range explicitly in its avoid-list from the same walk
  (it already parses every reserved child's `reg`).
- **(b)** Kernel machdep fork: treat the `cont_splash_mem`-labelled
  region as reserved regardless of `no-map`. Smaller shim change,
  but forks upstream allocator logic and must be carried forever.
- (a) is cleaner and is the same primitive needed for the fb node.

### 4.2 Insertion machinery today vs needed

Current shim (`boot/shim_main.c`): walks the FDT struct block once,
records `/chosen` props, then **only overwrites existing prop values
in place if the new string fits** (bootargs `:537-556`, stdout-path
`:511-532`, and only on the scratch copy in VA mode / original in
physical mode). It copies the DTB verbatim at `totalsize`
(`:485-497`). There is no node/property insertion, no strings-block
growth, no header-size fixup.

Injecting `/chosen/framebuffer` needs, in the copy:

- Grow the struct block: insert `BEGIN_NODE "framebuffer"` + 7 PROP
  records (`compatible`, `reg`, `width`, `height`, `stride`, `format`,
  `status`) + padded values + `END_NODE` just before `/chosen`'s
  `END_NODE` — roughly 150 bytes.
- Strings block: prop *names* `width`/`height`/`stride`/`compatible`/
  `reg`/`status` already exist as strings in the merged DTB; **`format`
  does not** (host check of merged blob: `format\0` absent) and
  neither do the values `simple-framebuffer` / `x8r8g8b8` etc.
  Values live inline in the struct block, so only the `format` *name*
  (~7 bytes) must be appended to the strings block (or reused if a
  runtime ABL DTB happens to contain it — must check at runtime, not
  assume).
- Update header `totalsize`, `size_dt_struct`, `size_dt_strings`;
  shift strings block by the struct growth. Kernel side then
  relocates the FDT by `fdt_get_size` (`machdep.c:963-977`), so a
  grown blob is fine *if* the shim's scratch allocation is grown to
  match (today it is exactly `totalsize`).
- `reg` cells: parent `/chosen` carries no own `#address-cells` in
  stock DT, so root 2/2 applies → 4 cells. (`mainbus_attach_framebuffer`
  already special-cases `/chosen` cell overrides, `mainbus.c:420-436` —
  irrelevant here, but it means whatever the shim writes must match
  the cells the kernel will assume.)

Estimated new shim logic: an insertion routine (bounds-checked,
freestanding) + two call sites (fb node, `no-map` prop) + placement
avoid-list tweak + QEMU fixtures proving the OF parser accepts the
grown tree. Order of 150–250 LOC (consistent with `mdss-plan.md`
DISP0 estimate) and a **rollback requirement**: a malformed grown DTB
= no boot at all, so this lands behind the FB0 probes (§6) and after
a known-good shim `fastboot boot` baseline exists. Do not combine the
insertion landing with format guessing — probe format first with
FB0c, then hardcode the probed values.

Alternative that avoids shim FDT surgery entirely: a kernel-side
quirk driver that synthesizes a rasops fb from the `splash_region`
`reg` + hardcoded probed geometry. Cheaper to land, but forks
simplefb, sidesteps the deferred-attach design, and still needs the
allocator fix (machdep fork (b)). Listed for completeness; not
recommended as the primary path.

## 5. Early console text: what is actually possible

Font rendering is **not** a blocker. `rasops_init` selects from
built-in wsfont fonts compiled into the kernel by default on arm64
(`wsfont.c:88-104`: spleen 8×16, 12×24, 16×32, 32×64 unless
`SMALL_KERNEL`); no rootfs/font file is needed. For width 1440 the
picker (`rasops.c:213-233`) chooses the 12 px font (requires
width > 960, < 1920), height 24. simplefb caps the text grid request
at 160×50 (`SIMPLEFB_WIDTH/HEIGHT`, `simplefb.c:34-35`), so at
1440×2880 the console is ≈120 cols × 50 rows, centered (`RI_CENTER`)
— perfectly readable, large black margins top/bottom.

The three console configurations differ in `stdout-path` only:

| Mode | `stdout-path` | When text appears | Kernel msg | DDB input |
|---|---|---|---|---|
| Serial (stock, recommended) | `serial0` (unchanged) | serial from `consinit()` (`machdep.c:1013`) | serial only | serial |
| FB deferred (FB1) | `serial0` (unchanged) | wsdisplay attaches at **mountroot** (`mainbus.c:163`) | none — fb is a plain wsdisplay; only userspace tty writes (getty, `dmesg` redirected, etc.) appear | serial |
| FB console (FB2) | `/chosen/framebuffer` (or alias to it) | `simplefb_init_cons` in `consinit()` sweep, last probe (`machdep.c:215`) — text from W1 onward incl. copyright/autoconf/panic | framebuffer only | **none in practice**: no keyboard until a USB HID attaches (`ukbd_cnattach` hook exists at `simplefb.c:392-395`); taimen touch has no driver. FB console is write-only. |

Key constraints:

- **Mutual exclusivity is by design.** `fdt_find_cons` sets
  `stdout_node` only for the one node matching the requested
  compatible; UART probes and the simplefb probe cannot both win.
  `wsdisplay_cnattach` installs `cn_tab` once. There is no stock
  fan-out to "serial + fb both get kernel text". A dual-output
  console would need a custom consdev (fork), listed in §8 as
  optional later work — do not promise it in FB1/FB2.
- **Note (FB1):** in deferred mode the attach runs
  `rasops_init` with `RI_CLEAR` (console=0 path keeps the flag;
  `simplefb.c:165-169` only clears it for the console node), so the
  ABL splash (and any FB0 dots still on screen) are blanked at
  mountroot until a getty/user writes. Expect a visible blink late
  in boot in FB1 — that is correct behaviour, not a crash.
- **W0 blindness is unchanged.** Panics before `consinit()` are
  invisible on *both* serial and fb (early-console.md §2.2). FB does
  not widen the console window; the shim's own UART remains the only
  pre-jump channel, and FB0 shim dots (§6) are pre-kernel markers,
  not kernel text.
- Wrong-format safety asymmetry: if FB2 is misconfigured (bad
  `format` string), `simplefb_init_cons` installs nothing and,
  because `stdout-path` points at the fb, no UART probe wins either
  — **completely blind boot** (msgbuf unreachable). FB1 with a bad
  format string merely loses the display; serial keeps working.
  This alone justifies FB1-before-FB2 ordering.

## 6. The honest ladder: FB0 patterns first

All FB0 variants write directly to DRAM at `0x9d600000+offset` from
the shim (MMU off at ABL handoff, physical writes; existing
`clean_dcache`+`dsb` pattern in `boot/shim_main.c:131-151,754-758`
must cover the written range before the kernel/DPU reads it). No DT
changes, no kernel involvement, fully reversible by reset. Costs:
nothing persists — kernel allocation (§4.1) may overwrite the pattern
seconds-to-minutes into boot, and FB1 attach blanks it (§5). That is
fine: FB0 patterns are observed during early boot, by eye.

### 6.1 What breaks, per unknown (the core honesty table)

Assumed (shim/kernel) vs true (ABL/DPU) layout. Offset written for
intended pixel `(x,y)` is `y·Sa + x·Ba` (`Sa`=assumed stride bytes,
`Ba`=assumed bytes/px); it lands at true row `⌊offset/St⌋`, true x
`(offset mod St)/Bt`.

| Unknown | If wrong, what the human sees | Detection |
|---|---|---|
| **Stride** (Sa≠St) | Progressive shear: error accumulates `y·(Sa−St)` bytes. Vertical features slant; rows wrap when the accumulated error exceeds a row. A 128 B/row error (e.g. assumed-tight 5760 vs true 256 B-aligned 5888, or vice versa) = one full true row of drift every 46 rows — glyphs above ~row 46 look right, below that text is destroyed; at the bottom (y=2880) the pattern is displaced by 368,640 B ≈ 63 true rows. Dots near the top survive; a dot intended for the bottom appears ~60 rows off and wrapped in x. **Nothing crashes** (writes stay inside the 36 MiB region for any plausible stride) — it just looks like confetti/diagonal streaks. | Horizontal lines at increasing assumed y: displacement grows linearly with y ⇒ stride ratio = observed÷assumed y. |
| **bpp** (24 vs 32 assumed) | Catastrophic byte misalignment on top of shear: 4-byte pixels written into a 3-byte stream cycle channel alignment every 3 px; colours smear into rainbowing bands and the pattern runs past the true frame end at assumed y≈2160 (5760·2160=0xBDD800). | Byte-lane test at row 0 (§6.2) identifies bpp immediately — row 0 offset is stride-independent. |
| **Channel order** (R↔B etc.) | Geometry perfect, hues permuted (red↔blue). **White-on-black text/dots are invariant** under R↔B swap and most permutations — FB0 dots must use a saturated single-channel colour to diagnose, white dots cannot. | Byte-lane blocks (§6.2): which byte position lights which colour. |
| **Alpha/x byte** | If DPU pipe format treats the 4th byte as alpha and rasops writes 0 there, an assumed-opaque write can render black/transparent depending on pipe blending; conversely 0xFF in a true X byte is normally ignored. Sample the ABL splash bytes: opaque logo pixels show whether the top byte is `00` or `FF` in the live buffer. | Dump + pattern with 4th byte 00 vs FF. |
| **Buffer offset** (live frame ≠ region base) | Pattern written to the wrong frame: screen unchanged (splash persists), no error anywhere. 36 MiB fits two 32 bpp frames — ABL may scan the second. | Repeat pattern at candidate offsets (`0`, `0xfd2000`, `0xbdd800`…); or read SSPP `SRC0_ADDR` (§7) — definitive. |
| **DPU not scanning** (cmd-mode GRAM holds frame, pipe stopped) | Screen unchanged regardless of everything above. Indistinguishable from wrong-offset by eye alone. | SSPP/current-addr + enable-bit register dump (§7); or accept and stop at FB0a. |
| **UBWC/tiled layout** | Linear writes land interleaved in tiles: pattern appears as scrambled blocks/stripes, no coherent geometry at any stride. | Register dump shows tile/UBWC format; memory autocorrelation looks non-linear. FB1 impossible without detiling (→ DISP2 territory). |
| **Width/height not 1440×2880** (cropped/scaled splash) | Pattern clipped or wrapped at the true width; full-frame patterns look windowed. | SSPP `SRC_SIZE` register (§7). |

Note the ordering gift: **row 0 is stride-independent**. Byte-lane
patterns placed at offset 0 diagnose bpp+channel order with zero
stride uncertainty; lines at depth then pin stride. Dots at the very
top-left are visible under *every* stride hypothesis — a single
top-left block is therefore the cheapest possible "is anything
scanning buffer 0 at all" test, and its colour (if written
single-channel) simultaneously tests byte lane 0.

### 6.2 Pattern set (diagnostic intent, no code)

1. **FB0b-1 — origin block:** solid block (e.g. 128×128 assumed px) at
   offset 0, pure single-channel in assumed encoding (one byte lane
   = `0xFF`, others `0x00`). Outcomes: nothing → DPU idle or wrong
   offset (→ §7 register dump); red block → lane mapping as assumed;
   blue/green block → permutation (record which); rainbow/stripe
   block → bpp mismatch or tiling. Even a white block is useful here
   purely for liveness (hue-invariant), then repeat single-channel.
2. **FB0b-2 — byte lanes:** four adjacent blocks down the first rows,
   each lighting exactly one byte position (0,1,2,3) at `0xFF`.
   The panel shows, per block, which colour (or nothing/black for
   the ignored X lane, or a 3-of-4 repetition for 24 bpp) that lane
   drives. This one image determines `format` among
   `x8r8g8b8`/`a8r8g8b8`/`x8b8g8r8`/`a8b8g8r8`/`r8g8b8` candidates —
   *provided* the blocks are at the live offset.
3. **FB0c — stride lines:** thin horizontal lines at assumed
   y ∈ {0, 100, 500, 1000, 2000, 2879} across the full assumed width,
   plus one vertical line at x=720. Line displacement vs y gives
   `St = Sa · (assumed y / observed y)` to pixel accuracy; the
   vertical line's slant confirms the sign. Repeat at the second
   candidate buffer offset if FB0b-1 was invisible at base.
4. **FB0c — alpha check:** same block written twice, 4th byte `00`
   vs `FF` (two halves of the screen). Any brightness difference
   tells whether the pipe cares about that byte.

Each pattern is one shim boot + one human observation (photo
recommended for the byte-lane colours). Total HW time is small
compared to guessing wrong in FB1 and debugging shear in kernel
text.

## 7. Settling the unknowns: probe order

1. **Register dump (definitive, read-only).** From the shim over its
   existing UART, or preferably from a small kernel probe once
   UARTDM console works (kernel reads are safer than bare-metal MMIO
   if a clock gate is off — a powered-down block can return garbage
   or stall the bus; ABL-left state is exactly what is being tested,
   so dump **before** any driver touches MDSS clocks/resets).
   Targets, using DT facts only: `mdss_mdp@c900000` +
   `qcom,mdss-mdp-reg-offset` (0x1000) + `qcom,mdss-pipe-vig-off[0]`
   (0x5000) = VIG0 SSPP block [VERIFY base arithmetic against
   downstream driver usage before trusting absolute addresses].
   Within SSPP (downstream `mdss_mdp_hwio.h:243-300`):
   `SRC_SIZE` (+0x000), `SRC0_ADDR` (+0x014), `SRC_YSTRIDE0` (+0x024),
   `SRC_FORMAT` (+0x030), `SRC_OP_MODE` (+0x038),
   `CURRENT_SRC0_ADDR` (+0x0a4). Check VIG1 (off 0x7000) too if split
   pipes are configured (panel config is lm-split 720/720,
   `mdss-plan.md` §2 — two pipes may each scan a half-width slice of
   the same buffer, which would show up here as two src addrs/strides
   and would change the FB1 geometry model!). Interpretation:
   - `SRC0_ADDR`/`CURRENT_SRC0_ADDR` ∈ splash region (or = IOVA if an
     SMMU translation is live — compare against `0x9d600000`) ⇒ live
     buffer offset known to the byte.
   - `SRC_YSTRIDE0` ⇒ true stride directly. `SRC_FORMAT` decoded
     against the downstream format table ⇒ bpp/channel order/tile.
   - `SRC_SIZE` ⇒ true width/height (catches cropped/scaled splash).
   - All-zero / op-mode stopped ⇒ DPU idle at handoff: FB0b+ writes
     are invisible; only FB0a (GRAM persistence) is available and
     FB1/FB2 are dead until DISP1/DISP2. This outcome must be
     distinguished from a bus/clock read failure (compare a known-
     alive register in the same block, e.g. a version/id read if
     available, and repeat cold-boot vs warm-boot).
2. **Memory samples (corroboration).** Dump small windows (serial
   hexdump at 115200 baud makes sampling mandatory — never the whole
   36 MiB) at region base, at the SSPP-indicated live offset, and at
   a few row offsets under each stride hypothesis. Correlate with
   the known ABL splash (white/red logo on black, orange unlocked-
   warning text per `bootloader-analysis.md:134`): the byte values
   at opaque pixels give channel order + alpha-byte value; row
   periodicity in the samples gives an independent stride estimate.
   Look for two dissimilar valid images (double buffer).
3. **FB0 patterns (§6.2)** to confirm liveness end-to-end (registers
   can lie if the pipe was reprogrammed between dump and boot —
   cold boot each test).
4. Only then: **FB1** — shim DT grows the probed values + `no-map`
   (§4), kernel config already has simplefb/wsdisplay. Gate:
   cold-boot serial log shows `simplefb0: 1440x2880, 32bpp`
   (non-console) **and** a getty/user tty write renders legibly on
   the panel. Warm-boot alone never passes (ABL state may differ).
5. **FB2** only on explicit decision (§5 tradeoffs). Gate additionally:
   kernel banner + a panic (deliberate `ddb` breakpoint via serial
   *before* switching, or a forced panic in a test kernel) visible
   on panel.

## 8. Blockers, risks, and non-goals

- **Allocator reservation is the only hard blocker for FB1** (§4.1)
  and it is fixable in the same DT surgery. FB0 is unaffected
  (pre-kernel, short observation window).
- **Shim DT-grow is the riskiest code change in this ladder** — a
  corrupt blob bricks the boot path that everything else depends on.
  Mitigations: grow only on the scratch copy (physical/QEMU mode
  untouched, mirroring today's VA-mode split), runtime-check for
  existing strings, validate grown tree with the repo FDT checker in
  fixtures before HW, keep a known-good shim image for `fastboot boot`
  rollback. Land FB0 probes first so the surgery is done once, with
  probed values.
- **ABL-left state fragility:** FB1/FB2 rely on ABL's DPU/DSI/PHY/
  MMCC/GDSC programming surviving untouched. OpenBSD has no clock GC
  that would reap unused branches (same assumption UARTDM already
  makes), but the first future MDSS-clock driver (DISP1) or any
  reset assertion will take the panel black until DISP2 scans out
  again. `rasops_check_framebuffer` then protects the simplefb PA
  from double-claim (`simplefb.c:126-128`).
- **No backlight/brightness control, no blank/unblank, no suspend:**
  simplefb's video ioctls are no-ops and burn hook is NULL
  (`simplefb.c:312-314,341-346`). Panel stays at ABL brightness
  forever in FB1/FB2. Acceptable for a fallback console; DISP3 owns
  backlight.
- **SMMU:** CPU writes go to PA directly regardless; DPU reads go
  through whatever ABL left in the MMSS SMMU stream. If ABL tore the
  translation down, FB1 renders to memory nobody scans (indistinguishable
  from wrong-offset). The §7 register dump (src addr value) is the
  first evidence; no OpenBSD `smmu-mmss` claim is in scope here.
- **Optional later:** a custom dual-output consdev (serial + rasops
  fan-out) would give FB2's panic visibility without losing serial
  DDB input. That is a kernel fork item, explicitly *not* stock
  simplefb, and should not be conflated with FB1/FB2 estimates.
- **Explicit non-goals:** programming DPU/DSI/DSC (DISP1/DISP2,
  `mdss-plan.md`), detecting which panel variant is installed
  (FB1 doesn't care — it inherits ABL's choice), touching
  `crash_fb_mem` (separate 12 MiB region; a future panic-fb could
  reuse this same machinery with a different `reg`, but its format
  is equally unknown and it is **not** the live splash buffer).

## Appendix — key citations

| Claim | Source |
|---|---|
| Splash PA/size/label, no no-map, no compatible | `research/taimen-dtb.md:84`; `research/c10-effective-dtb.md:120`; host merged tree re-check |
| DTBO adds only `status="disabled"`; cont-splash phandle cleared | `research/c10-dtbo12.md:199,253-254`; `taimen-dtb.md:191-195,248` |
| Panel 1440×2880, bpp 24, rgb_swap_rgb, DSC, cmd | host DTBO decompile frag15 (`entry12.dts:879-893`); `docs/hardware.md:61-64`; `research/mdss-plan.md` §2 |
| simplefb props/formats/match | `/tmp/opencode_a1/src/sys/dev/fdt/simplefb.c:49-60,117-130,222-255` |
| Deferred `/chosen` scan at mountroot | `sys/arch/arm64/dev/mainbus.c:160-163,411-437` |
| Early cons path + stdout exclusivity | `sys/arch/arm64/arm64/machdep.c:140-185,197-216,1013`; `sys/dev/fdt/simplefb.c:354-396` |
| Allocator removes only no-map regions | `sys/arch/arm64/arm64/machdep.c:1065-1079` |
| efiboot node synthesis shape | `sys/arch/arm64/stand/efiboot/efiboot.c:450-458,504-516,541-548` |
| Built-in fonts, 12 px pick at 1440 | `sys/dev/wsfont/wsfont.c:88-104`; `sys/dev/rasops/rasops.c:213-233` |
| Shim: in-place patches only, no insertion; no-map-only avoid list | `boot/shim_main.c:295-301,485-497,511-556,575-576` |
| Config already present | `kernel/TAIMEN:131-132`; `sys/dev/fdt/files.fdt:28` |
| Downstream priors (stride rule, 32 bpp default, SSPP regs) | android-wahoo clone: `mdss_mdp.c:272-282`, `mdss_fb.c:1300`, `mdss_mdp_hwio.h:243-300` (labelled downstream, not ABL evidence) |
| ABL leaves splash in cont_splash_mem, no GOP to payload | `research/bootloader-analysis.md:77-78` |
