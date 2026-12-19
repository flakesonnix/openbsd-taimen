# Early console design (pre-autoconfig) — OpenBSD 8.0 arm64 (Task A3, Phase C.6)

Read-only research. This file is the only artifact; the machdep hunk in §3 is
for lead/A1 to apply. Repo driver under discussion: `kernel/qcuartdm.c`
(v0 polled console, no tty wedge yet).

Method: CDN `pub/OpenBSD/8.0/sys.tar.gz`, SHA-256
`964b1aed…c2aaf` (matches CDN `SHA256` for `sys.tar.gz`), extracted subset to
`/tmp/opencode/a3-sys80/`. All `sys/…:line` citations are that 8.0 tree.

| file | 8.0 rev |
|---|---|
| `sys/arch/arm64/arm64/machdep.c` | v1.101 |
| `sys/arch/arm64/dev/mainbus.c` | v1.37 |
| `sys/arch/arm64/dev/simplebus.c` | v1.25 |
| `sys/dev/fdt/qcuart_fdt.c` | v1.2 |
| `sys/dev/fdt/com_fdt.c` | v1.11 |
| `sys/dev/fdt/simplefb.c` | v1.23 |
| `sys/dev/ofw/fdt.c` | v1.41 |
| `sys/dev/ic/qcuart.c` | v1.2 |
| `sys/dev/ic/com.c` | v1.184 |
| `sys/kern/init_main.c` | v1.331 |
| `sys/kern/subr_prf.c` | v1.107 |
| `sys/dev/cons.c` / `sys/dev/cons.h` | v1.31 / v1.20 |
| `sys/dev/wscons/wsdisplay.c` | v1.157 |
| `sys/arch/arm64/conf/GENERIC`, `files.fdt` | v1.318 / v1.220 |

## 0. TL;DR

- 8.0 `consinit()` tries **9 backends in fixed order** (§1). `qcuartdm_init_cons`
  belongs slot 9, immediately after `qcuart_init_cons()` and before
  `simplefb_init_cons()` — the UART-before-framebuffer convention.
- Wire coverage comes from the **consinit hook (a) only** + polled `cn_putc`.
  A tty attach (b) adds nothing to kernel-message coverage that (a) lacks;
  it adds `/dev/console` open/read/write and interrupt input. **v0.1 = (a) only** (§2).
- Panic **before** `consinit()` (`machdep.c:1013`) is invisible on serial and
  unbuffered — neither (a) nor (b) fixes that (§2, window W0).
- Biggest failure mode is **silent boot**: `stdout-path` → UARTDM node but no
  driver reaches `cn_tab` ⇒ kernel boots, serial wire stays dark, output exists
  only in msgbuf (§4).

## 1. `consinit()` in 8.0 — exact order, `fdt_find_cons()` contract

### 1.1 Prototypes and call order (`sys/arch/arm64/arm64/machdep.c`)

Prototypes `machdep.c:187-195`, body `machdep.c:197-216`:

| # | prototype (`:187-195`) | call (`:207-215`) | matching FDT compatible(s) |
|---|---|---|---|
| 1 | `amluart_init_cons` | `amluart_init_cons():207` | `amlogic,meson-gx-uart` |
| 2 | `cduart_init_cons` | `cduart_init_cons():208` | `cdns,uart-r1p8`, `cdns,uart-r1p12` |
| 3 | `com_fdt_init_cons` | `com_fdt_init_cons():209` | `ns16550a`, `snps,dw-apb-uart`, `brcm,bcm2835-aux-uart`, `intel,xscale-uart`, `marvell,armada-38x-uart`, `mediatek,mt6577-uart`, `ti,omap3-uart`, `ti,omap4-uart` (`com_fdt.c:57-64`) |
| 4 | `exuart_init_cons` | `exuart_init_cons():210` | `apple,s5l-uart`, `samsung,exynos4210-uart` |
| 5 | `imxuart_init_cons` | `imxuart_init_cons():211` | `fsl,imx21-uart`, `fsl,imx6q-uart` |
| 6 | `mvuart_init_cons` | `mvuart_init_cons():212` | `marvell,armada-3700-uart` |
| 7 | `pluart_init_cons` | `pluart_init_cons():213` | `arm,pl011` |
| 8 | `qcuart_init_cons` | `qcuart_init_cons():214` | `qcom,geni-uart`, `qcom,geni-debug-uart` (`qcuart_fdt.c:44-45`) |
| 9 | `simplefb_init_cons(bus_space_tag_t)` | `simplefb_init_cons(&arm64_bs_tag):215` | `simple-framebuffer` (`simplefb.c:363`) |

**`qcuartdm_init_cons` goes at #9, after `qcuart_init_cons()` (`:214`), before
`simplefb_init_cons()` (`:215`)** (§3 hunk). Rationale:

- Alphabetic in the prototype block (`qcuart` < `qcuartdm` < `simplefb`),
  matching the existing ordering.
- All 8 UARTs precede the framebuffer. Order is *not* load-bearing for
  exclusivity (see §1.3 — only the stdout node's own compatible can win),
  but serial-before-fb is the established preference if a pathological node
  listed both a UARTDM and `simple-framebuffer` compatible.
- Against the repo driver this matches `kernel/qcuartdm.c:273-286`
  (`qcuartdm_init_cons`, two `fdt_find_cons` probes:
  `"qcom,msm-uartdm-v1.4"` then `"qcom,msm-uartdm"` — same shape as
  `qcuart_fdt.c:39-51`).

Guards/caller context:

- `consinit()` is once-only: `static int consinit_called` (`machdep.c:200-205`).
  It is called **twice** in a boot: from `initarm()` at `machdep.c:1013` and
  again from `main()` at `sys/kern/init_main.c:186` (after `config_init()`).
  The `main()` call is a no-op. **Do not add a call to `init_main.c`.**
- The `initarm()` call wraps the bootstrap bus map:
  `arm64_bs_tag._space_map = pmap_bootstrap_bs_map` (`machdep.c:1010-1011`),
  `consinit()` (`:1013`), restore (`:1015`), then `pmap_avail_fixup()` (`:1017`).
  Every backend maps its registers under this swap, using
  `fdt_cons_bs_tag` (`= &arm64_bs_tag`, `sys/arch/arm64/arm64/bus_space.c:62`,
  declared `sys/arch/arm64/include/fdt.h:39`). Repo driver does the same
  (`kernel/qcuartdm.c:285`). The cons handle must be stashed in globals
  (`qcuartdmconsiot/ioh`, `kernel/qcuartdm.c:146-147`) because `cn_putc`
  receives only `dev_t`.

### 1.2 What `fdt_find_cons(name)` needs (`machdep.c:140-185`)

Globals: `stdout_node`, `stdout_speed` (`machdep.c:71-72`, extern in
`sys/arch/arm64/include/fdt.h:37-38`); declared `fdt_find_cons` at `fdt.h:41`.

Resolution algorithm (`machdep.c:148-184`):

1. Read **`/chosen/stdout-path`** (`:149-151`). If absent → default alias
   `"serial0"` (`:142,169-172`).
2. **Speed suffix**: if the string contains `:` anywhere, copy to a 128-byte
   stack buf, split at the **first** `:`, NUL-terminate the path part, and
   `stdout_speed = atoi(rest)` (`:152-158`; local `atoi` at `:115-137` stops
   at the first non-digit). So all of these parse:
   `serial0:115200`, `/soc/serial@0c1b0000:115200`, `serial0:115200n8`
   (→ 115200, `n8` ignored), `serial0:115200,arg` (→ 115200).
   No colon ⇒ `stdout_speed` is **left unchanged** (0 at first boot probe).
   Callers default it: `com_fdt.c:169` and repo `kernel/qcuartdm.c:333` use
   `stdout_speed ? stdout_speed : B115200`; `qcuart_fdt.c:80` does not
   (stores 0). For qcuartdm v0.1 the value is recorded only (`sc_conspeed`) —
   baud is never programmed (firmware-configured, `kernel/qcuartdm.c:30-37`
   header comment), so suffix handling is shim-compat, not functional.
3. **Alias vs path**: if the (suffix-stripped) string does **not** start with
   `/`, it is treated as an **alias name** and looked up under `/aliases`
   (`:160-164,169-173`). If it starts with `/`, it is a full FDT path
   (`fdt_find_node` requires leading `/`, `sys/dev/ofw/fdt.c:498-499`).
4. Compat gate: the resolved node must satisfy
   `fdt_is_compatible(node, name)` — **exact `strcmp` against each
   NUL-separated entry** of the node's `compatible` list, any position wins
   (`sys/dev/ofw/fdt.c:750-764`). Only on success: `stdout_node =
   OF_finddevice(stdout)` and return the node (`machdep.c:178-181`).
   Attach later tests `fa_node == stdout_node` (`qcuart_fdt.c:79`,
   `com_fdt.c:165`, repo `kernel/qcuartdm.c:331`).

Accepted `stdout-path` forms (all equivalent once resolved):

| form | example | notes |
|---|---|---|
| alias (taimen stock) | `"serial0"` → `/aliases/serial0` = `"/soc/serial@0c1b0000"` | `research/taimen-dtb.md` §2/§8 |
| alias + speed | `"serial0:115200"` | suffix stripped pre-lookup |
| any alias | `"uart0"`, `"serial1"` → whatever `/aliases` says | alias **name** is taken from the string, not hardcoded |
| full path | `"/soc/serial@0c1b0000"` | must match node name incl. unit-address |
| full path + speed | `"/soc/serial@0c1b0000:115200"` | |
| absent | (no prop) | falls back to alias `"serial0"` |

Not accepted: phandle form (`&label`), a bare node name without `/`
(treated as alias, fails `/aliases` lookup), path with trailing junk that
isn't `:digits…`.

Quirks that matter for shim/ABL DTB handling:

- **`status` is not consulted.** `fdt_find_cons` never checks
  `status="disabled"`. Early console will claim a disabled UARTDM node;
  attach will not (see §4). Stock taimen base DTB has the node disabled,
  DTBO frag 106 flips it to `ok` — early path works either way.
- `stdout_speed` is overwritten **before** the compat check (`:156`), so a
  failing probe still sets it; re-parsed identically by the next probe —
  harmless. `stdout_node` is set **only on success** and never cleared by
  later failing probes in the same `consinit()` sweep.
- Alias-with-colon: the alias pointer refers to the stack `buf`
  (`:153-163`) — fine, used only inside the call.
- 128-byte truncation (`strlcpy(buf, …, 128)`, `:153`) — taimen paths are short.

Taimen stock values (verify at runtime, ABL may rewrite — `taimen-dtb.md` §9.1):
`/chosen/stdout-path = "serial0"` (no speed suffix ⇒ `stdout_speed==0` ⇒
115200 default), `/aliases/serial0 = "/soc/serial@0c1b0000"`, node
compatible includes `qcom,msm-uartdm-v1.4` + `qcom,msm-uartdm`. First repo
probe (`kernel/qcuartdm.c:279`) therefore succeeds; the second is a
fallback-only call (same pattern as `qcuart_fdt.c:44-45`).

### 1.3 Exclusivity: why order among UARTs is cosmetic

Each backend calls `fdt_find_cons` with **its own** compatible string(s).
Only a backend whose string appears in the *single* stdout node's
`compatible` list installs `cn_tab`. All others return NULL and touch
nothing. No `cn_tab==NULL` pre-check exists in any 8.0 backend
(`qcuartcnattach` `sys/dev/ic/qcuart.c:551-574`, `com_fdt_init_cons`
`com_fdt.c:88-92`, repo `kernel/qcuartdm.c:240-263` — the repo adds its own
`qcuartdmconsattached` once-flag instead, §4). `cn_pri` (`CN_MIDPRI`, repo
`:152`; `cons.h` values) is **not** consulted on this FDT path — it belongs
to the legacy `constab[]`/`cninit()` selection, unused on arm64
(`cninit()` appears only in efiboot, `efiboot.c:748`). Priority only matters
if two backends match the same node — effectively impossible.

## 2. (a) consinit-hook console vs (b) normal attach tty

### 2.1 What each mechanism is

| | (a) early console (`*_init_cons` → `cn_tab`) | (b) normal attach tty |
|---|---|---|
| When | `consinit()` in `initarm()` (`machdep.c:1013`), before `pmap_avail_fixup()`, before autoconf | `mainbus_attach` → `simplebus` → UART attach (`main()` `cpu_configure()`, `init_main.c:342`) |
| Registration | `cn_tab = &qcuartdm_cons` (`kernel/qcuartdm.c:255`); `cn_dev = NODEV` (repo `:257-261`, cf. `com_fdt_cons` `com_fdt.c:45-48,92`) | tty wedge (cdevsw), IRQ handler; attach fills `cn_tab->cn_dev = makedev(maj, unit)` — `qcuart.c:106`, `com.c:1561`; upstream early backends keep the **same** `consdev` object and only patch `cn_dev` |
| I/O path | polled `cn_putc/cn_getc/cn_pollc` (no-op pollc, repo `:234-238`) called directly via `cnputc` (`cons.c:209-221`) | `tputchar`/tty write path; `constty` preferred by `kputchar` when set and not in DDB (`subr_prf.c:356-366`) |
| Input for kernel | DDB `cngetc` works (ignores `dev`), spins poll | `/dev/console` open/read needs valid `cn_dev`: `cnopen` returns `ENXIO` when `cn_dev==NODEV` (`cons.c:67-69`); `cnread/cnwrite/cnioctl` likewise (`cons.c:118-140,174-178`) |
| Interrupts/clock | none; firmware baud/clock assumed | IRQ established in attach (`qcuart_fdt.c:82-89`, `com_fdt.c:182-183`); baud from clock provider (absent on 8998 ⇒ v0.1 cannot do this honestly) |

Key point: **(b) adds no kernel-message coverage over (a).** Kernel `printf`
goes `kputchar → (*v_putc)(c) → cnputc → cn_tab->cn_putc`
(`subr_prf.c:134,366`, `cons.c:210-221`) whenever `constty==NULL` or DDB is
active — regardless of whether a tty exists. The tty path matters for
`/dev/console` semantics (getty, single-user shell, `ddb` via tty), not for
seeing boot/panic text.

### 2.2 Message coverage windows

Timestamps that define the windows (8.0):

- `initarm()` FDT panics: `machdep.c:872` (`no FDT`), `:882` (`corrupt FDT`);
  `process_kernel_args()` prints `bootargs:`/`unknown option` at `:1153,1175`.
- First `consinit()`: `machdep.c:1013` (inside `initarm`, bs-map swapped).
- `initmsgbuf()`: `machdep.c:267` inside `cpu_startup()`, called from
  `main()` at `init_main.c:204`. Before this, `msgbufmapped==0` and
  `kputchar` skips buffering (`subr_prf.c:364-365`). Note `initarm` reserves
  the msgbuf region early (`machdep.c:952-954`) but does not initialise it.
- `cpu_configure()`: `init_main.c:342` → `mainbus_attach` (`mainbus.c:100-166`):
  PSCI (`:131`), EFI (`:132`), primary CPUs (`:135`), secondary CPUs (`:138`),
  firmware (`:140`), reserved-memory (`:141`), APM (`:150`), whole-tree scan
  passes `sc_early=2,1,0` (`:153-156`), framebuffer deferred to mountroot
  (`:163`). `/soc` is a `simple-bus` child; `simplebus` re-runs passes
  `2,1,0` over its children (`simplebus.c:142-145`, `cf_loc` match `:154`).
  A plain `qcuartdm* at fdt?` (no `early` loc) attaches in pass 0 under soc.
  Disabled nodes are skipped (`simplebus.c:194`, `mainbus.c:303-304`).

| window | span | with (a) only | with (b) only (no hook) | with neither |
|---|---|---|---|---|
| **W0** pre-consinit | entry → `machdep.c:1013` | **nothing on wire, nothing buffered** (pre-`initmsgbuf` too) | same | same |
| **W1** consinit → `cpu_startup` | rest of `initarm` (`/memory` panic `:1054` lives here) + `main()` prologue, copyright `init_main.c:188` | wire only (not yet buffered) | **lost** — `cn_tab==NULL` ⇒ `cnputc` no-op (`cons.c:213-214`), msgbuf not live yet | lost |
| **W2** `cpu_startup` → UART attach | version/real-mem prints (`machdep.c:273,275,297`), all autoconf before soc pass 0 | wire **and** msgbuf (`dmesg` replay if later console appears) | msgbuf only; recoverable *iff* boot reaches a console/DDB via another path, else invisible | msgbuf only |
| **W3** post-attach | tty open sets `constty` (`tty.c:809`); normal output via tty | (a) polled path remains panic/DDB fallback (`panicstr` clears `constty`, `subr_prf.c:353-354`) | tty path; panic in DDB still needs a `cn_tab` backend | — |

So: panic in W0 is the irreducible blind spot of the upstream design (shim
polled UART in `boot/uart.c` covers only pre-jump; ramoops would need the
text buffered, which it never is in W0/W1-without-(a)). Panics in W1/W2 are
exactly what (a) buys: live wire output from `consinit()` onward.

### 2.3 Recommended v0.1 scope

**Ship (a) only.** Concretely, as in the repo driver today:

- `qcuartdm_init_cons()` in the consinit sweep (§3) → `qcuartdmcnattach`
  maps registers via `fdt_cons_bs_tag`, `qcuartdm_init_hw` (IMR=0, DMEN=0,
  FIFO resets, RX+TX enable; baud untouched), installs the single
  `qcuartdm_cons` with `cn_dev=NODEV, CN_MIDPRI`
  (`kernel/qcuartdm.c:146-153,240-263`).
- Polled `putc/getc`, no-op `pollc`; **no tty cdevsw, no IRQ, no DMA, no
  clock/pinctrl programming** beyond firmware state (no MSM8998 GCC/TLMM
  upstream). Attach (when it runs) maps its own handle, prints `: console`
  via the already-live (a) path, and does **not** re-register (§4).
- Accept explicitly: no `/dev/console` open until a future tty wedge sets
  `cn_dev` (getty/single-user dead in v0.1; DDB polled input works).
- v0.2 (b): tty wedge + IRQ + termios/baud once a clock source exists;
  attach then only patches `cn_dev` on the existing consdev
  (`qcuart.c:97-106` / `com.c:1552-1564` pattern), never replaces it.

Success criterion for v0.1 on HW: `OpenBSD 8.0 (GENERIC/TAIMEN)` banner +
autoconf + `qcuartdm0: console` + any panic, all on the real serial wire —
i.e. coverage from W1 onward. Absence of *all* serial output = §4 silent-boot
checklist, not assumed crash.

## 3. Exact `machdep.c` hunk for 8.0 (lead/A1 applies)

Context is 8.0 `sys/arch/arm64/arm64/machdep.c` v1.101. Two additions only —
prototype after `qcuart_init_cons` (`:194`), call after `qcuart_init_cons();`
(`:214`), before `simplefb_init_cons` (`:215`). No change to `init_main.c`
(its `consinit()` at `:186` is the guarded no-op, §1.1).

```diff
--- sys/arch/arm64/arm64/machdep.c.orig
+++ sys/arch/arm64/arm64/machdep.c
@@ -191,6 +191,7 @@
 void	imxuart_init_cons(void);
 void	mvuart_init_cons(void);
 void	pluart_init_cons(void);
 void	qcuart_init_cons(void);
+void	qcuartdm_init_cons(void);
 void	simplefb_init_cons(bus_space_tag_t);
 
 void
@@ -211,5 +212,6 @@
 	imxuart_init_cons();
 	mvuart_init_cons();
 	pluart_init_cons();
 	qcuart_init_cons();
+	qcuartdm_init_cons();
 	simplefb_init_cons(&arm64_bs_tag);
 }
```

Companion changes that **must land with it** (not machdep, lead/A1):

- Config: `qcuartdm*	at fdt?` in GENERIC-derived TAIMEN config
  (repo `kernel/TAIMEN:122` already drafts this line; upstream GENI sits at
  `GENERIC:365`). No `early` loc — pass-0 attach is fine and matches
  `qcuart* at fdt?`.
- `sys/dev/fdt/files.fdt`: `device qcuartdm` / `attach qcuartdm at fdt` /
  `file dev/fdt/qcuartdm_fdt.c qcuartdm_fdt` (cf. `files.fdt:756-757` for
  `qcuart_fdt`; repo plan folds driver+glue into one file,
  `kernel/qcuartdm.h:24-37`).

Why together: the call is unconditional, like all 9 upstream backends.
`machdep.c` is built unconditionally (`files.arm64:21`), so a config without
the `qcuartdm` device ⇒ **link error: undefined `qcuartdm_init_cons`** — loud
at build time, never a silent runtime failure. Guarding with
`#if NQCUARTDM > 0` would deviate from upstream style; either TAIMEN always
configures qcuartdm (recommended) or lead accepts the guard consciously.

Text-snippet placement check (8.0, verbatim):

```c
/* machdep.c:187-195 */
void	amluart_init_cons(void);
void	cduart_init_cons(void);
void	com_fdt_init_cons(void);
void	exuart_init_cons(void);
void	imxuart_init_cons(void);
void	mvuart_init_cons(void);
void	pluart_init_cons(void);
void	qcuart_init_cons(void);
void	qcuartdm_init_cons(void);	/* <-- new */
void	simplefb_init_cons(bus_space_tag_t);

/* machdep.c:207-215 */
	amluart_init_cons();
	cduart_init_cons();
	com_fdt_init_cons();
	exuart_init_cons();
	imxuart_init_cons();
	mvuart_init_cons();
	pluart_init_cons();
	qcuart_init_cons();
	qcuartdm_init_cons();		/* <-- new */
	simplefb_init_cons(&arm64_bs_tag);
```

## 4. Risks

### 4.1 Double registration

- Upstream `*_cnattach` functions assign `cn_tab` **unconditionally**
  (`qcuart.c:570`, `com.c:1224`); exclusivity comes solely from
  `fdt_find_cons` compat (§1.3). The repo driver likewise overwrites
  `cn_tab` (`kernel/qcuartdm.c:255`) but first checks its own once-flag
  `qcuartdmconsattached` (`:148,243-244,253`) — a second call is a no-op
  returning 0. Keep that flag; without it a second call leaks the first
  `bus_space_map` handle, re-runs `qcuartdm_init_hw` (FIFO reset mid-output),
  and orphans the TX state.
- Attach-time re-registration is the realistic double-register path.
  Repo attach is safe today: it calls `qcuartdmcnattach` only when
  `cn_tab == NULL` (`kernel/qcuartdm.c:344-346`) — i.e. only as a
  missed-hook fallback — and only for the console node (`:331`).
  **v0.2 rule:** when the tty wedge lands, attach must reuse the same
  `qcuartdm_cons` object and only set `cn_dev` (upstream pattern:
  `qcuart_attach_common` `qcuart.c:97-106`; `com_attach_subr` `com.c:1561`).
  Installing a second `consdev` at attach risks a window with `cn_dev==NODEV`
  or a stale `cn_tab` during panic.
- Residual hazard in the repo fallback: if some *other* backend legitimately
  claimed `cn_tab` (simplefb, §4.3), an attach `qcuartdmcnattach` with the
  consattached flag unset would overwrite it, since `cnattach` itself has no
  `cn_tab` guard. Cheap insurance for lead (deviation from upstream, optional):
  in `qcuartdmcnattach`, `if (cn_tab != NULL && cn_tab != &qcuartdm_cons)
  return EBUSY;` before mapping.

### 4.2 The `cn_tab` guard — silence by design

Every consumer null-checks `cn_tab` and otherwise does nothing:
`cnputc` returns (`cons.c:213-214`), `cngetc` returns 0 (`:204-205`),
`cnpollc` returns (`:228-229`), `cnopen` returns 0 success-noop (`:59-60`,
note: *not* an error — opens silently go nowhere), `cnread/cnwrite` return
`ENXIO` (`:118-119,135-136`). There is **no diagnostic anywhere** when no
console claimed the slot. Combined with `kputchar` buffering to msgbuf once
live (`subr_prf.c:364-365`), a console-less boot is indistinguishable on the
wire from a hung boot. This is the central bring-up trap (§4.4).

### 4.3 simplefb fallback interaction

- `simplefb_init_cons` (`simplefb.c:355-388`) probes the **same** stdout
  node for `"simple-framebuffer"` and installs wsdisplay via
  `wsdisplay_cnattach`, which sets `cn_tab=&wsdisplay_cons` only if
  `!wsdisplay_console_initted` (`wsdisplay.c:833-836`). On taimen the stdout
  node is a UARTDM, so simplefb's probe fails compat and runs last as a
  no-op — ordering (§1.1) is belt-and-braces, not arbitration.
- Real interaction risk is **bootloader rewriting `stdout-path`**. efiboot's
  `efi_console()` (`efiboot.c:537-549`) repoints stdout at the serial node
  *or* at `/chosen/framebuffer` depending on its own GOP console. The taimen
  shim path uses no efiboot, but if lead ever boots this kernel via UEFI,
  GOP presence can flip the console to simplefb and the UART goes dark —
  correct kernel behaviour, wrong expectation. Shim must preserve stock
  `stdout-path="serial0"` + `/aliases/serial0` verbatim (`taimen-dtb.md` §8).
- Framebuffer *attach* is deferred to mountroot (`mainbus.c:163,411-433`)
  and `simplefb_attach` only becomes console if `fa_node==stdout_node`
  (`simplefb.c:150`) — it cannot steal `cn_tab` from an early UARTDM console.

### 4.4 Silent boot: `stdout-path` → UARTDM, driver absent/failing

Failure modes, in build-to-wire order:

1. **Machdep hook present, device absent from config** ⇒ link error
   (loud, build time; §3). Not silent.
2. **Device present (attaches), machdep hook absent** (e.g. stock 8.0
   GENERIC + driver added, hunk forgotten): attach runs, repo fallback
   (`kernel/qcuartdm.c:344`) registers `cn_tab` *at attach*, so output
   appears only from pass-0 attach onward (W2 tail/W3); W1/W2-early lost.
   With a **tty-only** v0.2-style driver and no hook, `qcuart_attach_common`
   would dereference `cn_tab` unconditionally (`qcuart.c:106`) — crash, not
   silence. Repo v0.1 avoids this via its `cn_tab==NULL` guard.
3. **Neither hook nor attach-fallback fires** (compat mismatch, resolved
   node is not labelled `qcom,msm-uartdm*`, ABL rewrote `stdout-path`):
   `cn_tab` stays NULL, system boots fully, wire dark forever, evidence
   only in msgbuf (reachable only via another console). **This is the
   expected symptom set; do not debug it as a hang.**
4. **`fdt_get_reg` fails** after a successful compat match (parent cells /
   `ranges` translation, `fdt.c:712-747`): `qcuartdm_init_cons` returns
   silently (`kernel/qcuartdm.c:282-283`, upstream same shape
   `qcuart_fdt.c:47-48`), `stdout_node` is set but no console. Shim-side
   pre-check of the resolved node + `reg` under `/soc` (1/1 cells) mitigates.
5. **Wrong UARTDM node claimed**: DT contains a second UARTDM
   (`serial@0c16f000`, Easel console, `taimen-dtb.md` §7b). If ABL/shim ever
   points stdout there, the driver claims it happily (same compatible) and
   the expected pins stay dark. Shim must verify the resolved path is
   `/soc/serial@0c1b0000` specifically (§1.2, `taimen-dtb.md` §8).
6. **`status` divergence**: node `disabled` (base DTB without DTBO frag 106)
   ⇒ early console still works (§1.2) but attach is skipped
   (`simplebus.c:194`), so `qcuartdm0: console` never prints even though the
   console is live. Test expectations must not require the attach line.
7. **Dead firmware clock** (if ABL left the UART clock gate off): repo
   `cnputc/cngetc` spin unbounded waiting for `SR_TX_READY/TX_EMPTY`
   (`kernel/qcuartdm.c:191-201,213-217`) — output *hangs* rather than going
   silent. Distinct symptom from modes 2–5; log will show a frozen partial
   line, distinguishable from total silence.

Bring-up checklist implied by 2–7: (i) confirm shim-passed DTB keeps
`stdout-path`/`serial0` alias and resolves to `serial@0c1b0000` with
UARTDM compatibles; (ii) confirm TAIMEN config actually contains
`qcuartdm* at fdt?` + `files.fdt` entry; (iii) confirm machdep hunk is in the
built kernel (`strings`/nm for `qcuartdm_init_cons`); (iv) only then treat
wire silence as a kernel/HW hang.

## Sources

- 8.0 `sys.tar.gz` (CDN `pub/OpenBSD/8.0/arm64/SHA256` ⇒ `sys.tar.gz`
  `964b1aed…c2aaf`): `arch/arm64/arm64/{machdep.c,bus_space.c}`,
  `arch/arm64/dev/{mainbus.c,simplebus.c}`, `arch/arm64/conf/{GENERIC,files.arm64}`,
  `arch/arm64/stand/efiboot/efiboot.c`, `dev/fdt/{qcuart_fdt.c,com_fdt.c,simplefb.c,files.fdt,pluart_fdt.c,…}`,
  `dev/ofw/fdt.c`, `dev/ic/{qcuart.c,com.c}`, `dev/{cons.c,cons.h}`,
  `dev/wscons/wsdisplay.c`, `kern/{init_main.c,subr_prf.c,tty.c}`.
- Repo: `kernel/qcuartdm.c`, `kernel/qcuartdm.h`, `kernel/TAIMEN` (draft, lead-owned);
  `research/taimen-dtb.md` (stock `stdout-path`, alias, UART compatibles/status).
