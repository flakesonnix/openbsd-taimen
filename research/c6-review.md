# C.6 independent review + regression — qcuartdm driver, boot-shim docs (Task A6)

Date: 2026-12-19 (review snapshot at start, local +0100). Reviewer scope:
read-only on all files except this one; tests executed on mireo.

## 0. Snapshot identity (what was reviewed)

Primary review target is the tree **at task start**, per task instruction
(C.5/A1 may update mid-flight):

| Item | Start snapshot |
|---|---|
| HEAD | `6702bcc618ab7d6dd0cfca64b64b9cea50c3b1bf` "Phase C.5: taimen platform integration" |
| git status at start | clean |
| `kernel/qcuartdm.c` | 9914 B, sha256 `5b504372514b8532…`, mtime 2026-12-19 14:54 +0100 |
| `kernel/qcuartdm.h` | 2679 B, sha256 `5a1b32efe4c716ee…`, mtime 14:53 +0100 |
| `boot/uart.c` | sha256 `2f51fc6ba5107e5d…` |
| `boot/shim_main.c` | 16335 B, sha256 `d1715d826b0ef0d…`, mtime 15:03 +0100 |
| `docs/boot-shim.md` | sha256 `594c6cdec69b3207…`, mtime 15:08 +0100 |

Line numbers below (`qcuartdm.c:NNN` etc.) are the **start snapshot**
unless marked [delta]. §5 records mid-flight changes observed at
15:12–15:23 +0100 and which findings they close; the fallback bug H1
persists in the delta.

Upstream OpenBSD 8.0 references used for pattern checks (local copies in
`/tmp/opencode/openbsd-src-research/`): `sys/dev/cons.h` (v1.20),
`sys/dev/ic/qcuart.c` (v1.2), `sys/dev/fdt/qcuart_fdt.c` (v1.2),
`sys/dev/fdt/com_fdt.c` (v1.11), `sys/arch/arm64/arm64/machdep.c`
(`fdt_find_cons`, `consinit`), `sys/arch/arm64/include/{fdt,bus}.h`,
`sys/arch/arm64/arm64/bus_space.c`, `sys/dev/ofw/fdt.h`.

Severity key: **High** = blocks a working console / wrong behaviour on
the documented path. **Medium** = functional gap or bring-up risk on
taimen. **Low** = robustness/cosmetic, upstream-parity tolerated.
**Nit** = style only.

## 1. Register cross-check: `kernel/qcuartdm.h` vs `boot/uart.c`

All offsets/bits agree. `boot/uart.c` (shim, TX-only) defines a subset
actively (lines 114–125) and quotes the full Linux `msm_serial.c` macro
block in its header comment (lines 38–63); the kernel header adds the
RX-side bits the shim never uses. No discrepancy found:

| Register/bit | qcuartdm.h (start) | boot/uart.c | Verdict |
|---|---|---|---|
| SR | `0x08` :31 | `0x0008` :114 | match |
| SR_TX_EMPTY | `1<<3` :34 | `1u<<3` :115 | match |
| SR_TX_READY | `1<<2` :33 | `1u<<2` :116 | match |
| SR_RX_READY | `1<<0` :32 | — (TX-only shim) | Linux `BIT(0)`, correct |
| CR | `0x10` :35 | `0x0010` :118 | match |
| CR_CMD_RESET_RX | `1<<4` :36 | — (comment quotes RESET_TX only) | Linux `(1<<4)`, correct |
| CR_CMD_RESET_TX | `2<<4` :37 | comment :44 | match |
| CR_CMD_RESET_TX_READY | `3<<8` :38 | `(3u<<8)` :119 | match |
| CR_TX_ENABLE / RX_ENABLE | `1<<2` / `1<<0` :39-40 | comment :46 (TX) | match |
| ISR / IMR | `0x14` :41-42 | `0x0014` :121, comment :47,:62 | match |
| ISR_TX_READY | `1<<7` :43 | `1u<<7` :122 | match |
| TFWR | `0x1c` :44 | comment :49 | match (defined, unused in driver) |
| DMEN | `0x3c` :45 | comment :51 | match |
| NCF_TX | `0x40` :46 | `0x0040` :124 | match |
| TF / RF | `0x70` / `0x70` :47-48 | `0x0070` :125; RF per comment :60 | match |
| window | `QCUARTDM_SPACE 0x74` :51 | — | `0x70+4`, covers TF/RF exactly |

Polled TX sequence parity is line-for-line: Linux
`msm_poll_put_char`/`msm_reset_dm_count` (quoted `boot/uart.c:71-94`) =
shim `uartdm_reset_dm_count_1`+`uart_raw_putc` (`boot/uart.c:141-161`) =
kernel `qcuartdm_reset_dm_count`+`qcuartdmcnputc` (`qcuartdm.c:122-149`):
wait TX_EMPTY (ISR TX_READY break-out), CR=RESET_TX_READY, NCF_TX=1 +
readback, wait SR TX_READY, write TF, wait SR TX_READY.

## 2. Kernel driver findings (start snapshot)

### High

- **H1 — Attach fallback can never fire in the case it exists for.**
  `qcuartdm.c:260,273-275`: `console = (faa->fa_node == stdout_node)`,
  and only inside that branch, `if (cn_tab == NULL) qcuartdmcnattach(...)`
  with comment "Fall back … if consinit() did not (e.g. machdep hook
  missing)". But `stdout_node` is set **only** by `fdt_find_cons()` on a
  compatible match (upstream `machdep.c:164-169` in the local 8.0 copy:
  parse `/chosen/stdout-path`, then `if (node && fdt_is_compatible(...))
  stdout_node = OF_finddevice(stdout)`). If the machdep hook is missing,
  no `fdt_find_cons("qcom,msm-uartdm*")` ever runs, `stdout_node` stays
  `0`, the console branch is never entered, and the fallback is dead
  code — the driver attaches as a non-console DV_DULL dud. Combined
  with H2 this means the start tree has **no working console
  registration path at all**. Lead fix (not applied, review-only):
  lazily resolve in attach, e.g. if `stdout_node == 0` call
  `fdt_find_cons()` for both compatibles first and re-test, or compare
  against `OF_finddevice()` of the resolved stdout path. [delta: bug
  carried unchanged into the folded file at new `qcuartdm.c:331,344-346`
  and into `patches/0001-qcuartdm-driver.patch:433-446`.]

- **H2 — "Early console" is asserted in code but no integration exists
  in the start tree.** `qcuartdm.c:23-26` ("consinit() probes …
  installs cn_tab before autoconf"), `qcuartdm.c:194-200` ("called
  from arm64 consinit()"), `qcuartdm.h:60` ("Called from consinit()
  (machdep glue)") all presuppose glue that is absent: no
  `qcuartdm_init_cons` call anywhere in the repo (grep: only
  `kernel/qcuartdm.*`), no `files.fdt` entry, no config line, nothing
  compiled (consistent with `docs/boot-shim.md:150-151` "NOT yet
  compiled against a real OpenBSD tree"). Upstream `consinit()` calls
  nine `*_init_cons` backends (`machdep.c:202-210` local copy);
  qcuartdm is not among them until H2 patches land in an OpenBSD tree.
  [delta: largely addressed on paper — header now documents the four
  integration hunks (`qcuartdm.c:55-65` delta) and
  `patches/0001-qcuartdm-driver.patch` appeared by 15:23 with machdep /
  GENERIC / files.fdt hunks; still requires applying that patch to a
  real tree to take effect, and the patch currently carries H1.]

### Medium

- **M1 — `cn_dev` stays `NODEV`; no tty wedge, no `/dev/console`.**
  `qcuartdm.c:81-84` (consdev init), `:186-189` (comment admitting it),
  `:279-289` (TODO). Kernel `printf`/DDB/mountroot via
  `cn_putc`/`cn_getc` work, but no `cdevsw` is registered and
  `constty` is never set, so userland `/dev/console` open (installer /
  init session I/O) cannot work through this driver. This mirrors
  `com_fdt` only transiently — upstream `com_attach_subr()` fills
  `cn_dev` at attach; qcuartdm never does. Documented as a TODO in-code,
  but `docs/boot-shim.md:149-151` "console-only v0" does not spell out
  the userland limitation; lead may want one sentence there.

- **M2 — Firmware clock/baud assumption is load-bearing and silent.**
  `qcuartdm.c:30-37,249-253`: no `clock_enable()` /
  `reset_deassert_all()` (contrast upstream `com_fdt_attach`
  `com_fdt.c:121-122`), baud registers never programmed, yet
  `sc_conspeed` records `stdout_speed` (`:262`) as if meaningful. If
  ABL does not leave BLSP2 UART1 clocked at 115200n8, first
  `cnputc` hangs forever in `qcuartdm_reset_dm_count` (see L2) with no
  diagnostic; if DT says a different speed, output still occurs at the
  firmware rate while the softc claims otherwise. Honestly commented
  and gated as a hardware probe in `docs/boot-shim.md:155-156`
  ("UARTDM clock state"), so this is a bring-up risk to track, not a
  code defect per se. Consider printing `sc_conspeed` divergence once
  at attach when it is not 115200.

### Low

- **L1 — TF write not masked to 8 bits.** `qcuartdm.c:146`
  `(uint32_t)c` vs shim `(unsigned char)c` (`boot/uart.c:158`). Benign
  with `NCF_TX=1` (only low byte counted) and callers pass chars, but
  mirroring the shim cast is a free consistency win.
- **L2 — All console spins are unbounded** (`:124-128`, `:144-145`,
  `:147-148`, `:157-158`). Deliberate and commented (`:117-119`),
  identical in spirit to upstream `qcuartcnputc`; differs from Linux
  (`udelay`+timeout, quoted `boot/uart.c:84-91`). Acceptable for a
  panic-path console; note it converts a dead clock (M2) into a hang.
- **L3 — `cnattach` overwrites `cn_tab` unconditionally** (`:184`)
  while the attach fallback guards `cn_tab == NULL` (`:273`):
  asymmetric. Safe in the consinit sweep because `fdt_find_cons` only
  succeeds for the stdout node's one compatible (upstream
  `machdep.c:166`), and identical to upstream
  `com_fdt_init_cons`/`qcuartcnattach`; a `cn_tab == NULL` guard in
  `cnattach` would be cheap defence-in-depth.
- **L4 — `qcuartdmcngetc` lacks the `ioh == 0` guard that
  `qcuartdmcnputc` has** (`:151-161` vs `:140-141`). `iot==NULL` would
  dereference in the `bus_space_read_4` macro. Reachable only via
  direct call (cn_tab is installed only after a successful map), so
  Low. [delta: fixed — new `qcuartdm.c:226-227` returns `(0)`; note
  returning NUL on unmapped hardware is itself a mild fiction, but
  preferable to a null-tag dereference.]
- **L5 — ": console" is printed before the fallback result is known**
  and the return is cast away (`:263-275`). Cosmetic mislabel if
  `cnattach` then fails (map failure) — output would claim console
  with none registered.
- **L6 — `sc_conspeed` doubles as the is-console flag**
  (`:262` set, `:298` tested in activate). Works today (console always
  gets B115200 fallback, softc is zero-initialised), but a dedicated
  flag is clearer; also resume (`:306`) re-inits hardware on the
  console unit even in the pathological case where another console
  won `cn_tab`.
- **L7 — Non-console units never mask interrupts.**
  `qcuartdm_init_hw` (IMR=0) runs only via the console `cnattach`
  path (`:181`). Attach maps registers and applies pinmux for every
  UARTDM (`:242-258`) but leaves IMR as firmware left it on
  non-console ports; upstream `qcuart_attach_common` disables IRQ
  enables for all units before the console check. Low probability
  (firmware + no clock enable), cheapest fix: write IMR=0 in attach
  for all units (the mapping is already there).
- **L8 — Mapping/detach hygiene (upstream parity).** Console path maps
  twice (cons handle + softc handle, same PA), neither ever unmapped;
  `ca_detach` is NULL (`:69`). Same pattern as upstream
  `com_fdt`/`qcuart`; leak only materialises if detach is ever wired.
- **L9 — Suspend touches only IMR** (`:302-307`): no CR TX/RX disable
  or TX drain; resume resets FIFOs. Fine for a polled console;
  concurrent `cnputc` during suspend is not quiesced (no locking
  anywhere in the console path — also upstream parity, `cnputc` may
  interleave across CPUs on SMP panic paths).

### Nit

- **N1 — Copyright line.** Start: `Copyright (c) 2026 OpenBSD
  contributors.` (`qcuartdm.c:2`, `.h:2`) — upstream drivers carry a
  named author. [delta: replaced by an explicit `TODO <TODO@openbsd.org>`
  placeholder plus a "replace before submission" note — better
  self-flagged, still a must-fix before any upstream submission.]
- **N2 — Global namespace.** `qcuartdmconsiot/consioh/consattached`
  (`:77-79`) and `qcuartdm_cons` (`:81`) are non-static without extern
  users; upstream `qcuart` uses a function-static consdev. Harmless.
- **N3 — Dead surface:** `QCUARTDM_TFWR` defined unused (`qcuartdm.h:44`);
  `<sys/tty.h>` included but no tty use in v0 (`qcuartdm.c:49`, also in
  upstream `qcuart_fdt.c`, harmless); no `$OpenBSD$` RCSID line.
- **N4 — `qcuartdm_init_cons` discards `cnattach` failure** (`:214`,
  `(void)`): upstream parity (`qcuart_init_cons` same); early boot has
  nowhere to report it anyway.

### Checked OK (no finding)

- **consdev initializer order** (`NULL,NULL,getc,putc,pollc,NULL,NODEV,CN_MIDPRI`,
  `:81-84`) matches `dev/cons.h:42-57` exactly
  (probe,init,getc,putc,pollc,bell,dev,pri) — same shape as upstream
  `qcuartcons`/`com_fdt_cons`.
- **cfattach/cfdriver positional initialisers** (`:67-75`) match
  upstream `qcuart_fdt_ca`/`com_fdt_ca` field order; `DV_DULL` correct
  until a tty wedge exists.
- **Header pairing:** `<machine/fdt.h>` (faa struct, `stdout_node`,
  `stdout_speed`, `fdt_cons_bs_tag`, `fdt_find_cons`) +
  `<dev/ofw/fdt.h>` (`fdt_reg`, `fdt_get_reg`, :43/:69 local copy) +
  `<dev/ofw/openfirm.h>` (`OF_is_compatible`) +
  `<dev/ofw/ofw_pinctrl.h>` — same set as `qcuart_fdt.c`. `B115200`
  (`:262`) arrives via the `<sys/tty.h>` chain (upstream `com_fdt.c:169`
  uses it the same way); confirm at first real compile.
- **bus_space usage:** flags `0` at both map sites (`:178`, `:243-244`)
  ⇒ default `PMAP_CACHE_DEV_NGNRNE` in `generic_space_map` — correct
  for MMIO; no `BUS_SPACE_MAP_CACHEABLE` anywhere. Alignment/size
  handling delegated to `generic_space_map` (DT addr is page-aligned
  in practice); explicit `size < QCUARTDM_SPACE` checks on both paths
  (`:174`, `:237`).
- **Barriers:** no explicit `bus_space_barrier` — defensible.
  Device-nGnRnE accesses to one peripheral are ordered, and the
  `NCF_TX` readback (`:131`) is the datasheet/Linus flush; comment
  `:115-116` is accurate. Full-word CR writes (including
  RESET_TX_READY with enable bits zero in the value, `:129`) mirror
  Linux's poll path and the shim exactly — empirical parity, accepted.
- **`qcuartdm_init_hw` sequence** (`:104-109`: IMR=0, DMEN=0,
  RESET_RX, RESET_TX, RX+TX enable) matches Linux earlycon setup;
  baud/format untouched per design (M2).
- **Attach error unwinding:** nothing allocated before the map;
  `fa_nreg<1` (`:233-236`) and small-window (`:237-240`) returns map
  nothing; map failure (`:243-247`) returns before `sc_conspeed` is
  set, so `activate`'s gate (`:298`) keeps the failed softc inert.
  `pinctrl_byname` failure ignored = upstream best-effort (`:258`).
- **`cnattach` error path:** map failure returns `ENOMEM` with
  `qcuartdmconsattached` still 0 and `cn_tab` untouched — retryable;
  the `consattached` guard (`:172`) correctly prevents a second
  `init_hw` (FIFO reset mid-line) when attach's fallback re-enters.
- **`fdt_find_cons` double probe** (`:208-210`): short-circuit means
  the second compatible is only tried on failure; `stdout_speed`
  re-parse side effects are idempotent (same `/chosen/stdout-path`
  string; speed set before the compatible check in upstream
  `machdep.c:145-166`, re-set identically on the second call).
- **Match/init_cons compatibles** (`qcom,msm-uartdm-v1.4` +
  `qcom,msm-uartdm`, `:208-209,:222-223`) match the taimen DTB node
  per `research/taimen-dtb.md`; hardcoding avoided — window comes
  from DT `reg` (`:211-214`).
- **RX path:** `SR_RX_READY` spin + `RF & 0xff` (`:157-160`) matches
  Linux getc; `RF==TF==0x70` in the UARTDM register map regardless of
  DMEN. `'\n'` expansion correctly left to the upper `cnputc()` layer
  (parity with `qcuartcnputc`/`comcnputc`); shim-side expansion in
  `boot/uart.c:188-194` is a freestanding-printf concern only.
- **Non-console attach** deliberately touches no hardware registers
  (TODO `:279-289`); only the IMR point is L7 above.

## 3. Regression results (mireo, current tree)

Method: `rsync -a boot tests tools kernel mireo:~/taimen-c3/repo/`
(twice: initial, then re-rsync after the 15:12 delta; mirror hashes
verified identical to local for `boot/shim_main.c`, `boot/uart.c`,
`kernel/qcuartdm.*`), then `tests/run_qemu_regression.sh` on mireo.
Local logs: `/tmp/opencode/c6-cases12.log`, `/tmp/opencode/c6-cases34.log`,
`/tmp/opencode/c6-case5.log`; case-5 rerun log captured mireo-side at
`/tmp/c6-case5-rerun.log`.

| Case | Command | Result |
|---|---|---|
| 1 host python unittests | `RUN_CASES="1 2"` (case 1) | **PASS** — 24 tests OK (`python3 -m unittest discover -s tests`, nix python3) |
| 2 shim build TEST_HARNESS=1 | same run, case 2 | **PASS** — clean build (entry/shim_main/uart + image_header + shim-image.bin); only the known binutils `RWX LOAD segment` warning from ld |
| 3 QEMU physical payload | `RUN_CASES="3 4"` (case 3) | **PASS** — `PAYLOAD-ALIVE`, `x0=0x500000c0`, `x2=0x44000000`, EL=1 state lines as expected (10 s harness timeout) |
| 4 QEMU VA-tagged payload | same run, case 4 | **PASS** — `PAYLOAD-ALIVE` + VA dst check: `paddr=0xffffff8000200000 dst=0x48400000` = block_base `0x48200000`+`0x200000` |
| 5 QEMU real bsd.rd EL1 | `RUN_CASES="5"` (bonus rerun) | **PASS on rerun** (241 s) — shim banner, VA loads, `OpenBSD 8.0 (RAMDISK)`, `pluart0: console`, `root on rd0a`, installer `(I)nstall…` prompt. First attempt produced an **empty serial log** (shim banner never printed; harness exit-1 path) and was inconclusive; identical rerun passed fully. Consistent with the documented QEMU-virt generated-DTB-overwrites-shim-head flake (`tools/qemu_harness.sh:28-31`, `-kernel` workaround `:118-123`). Log the flake, don't chase it as a shim regression: `boot/shim_main.c`/`boot/uart.c` are byte-identical to the C.5-tested HEAD (sha256 above; git status clean for `boot/`). |

Notes: cases 3–4 (the required QEMU scope) passed first-try in 20 s
total with no code changes since C.5 affecting them. The delta files
(`kernel/qcuartdm.*` rewrite, `kernel/TAIMEN`,
`tools/check_taimen_fdt.py`, `patches/0001-…`) are not exercised by
cases 1–4 — `check_taimen_fdt.py` lives in `tools/`, outside the
`tests/` unittest discover path, and the stock QEMU `bsd.rd` uses
PL011, not qcuartdm. **No regressions from current tree state.**

## 4. `docs/boot-shim.md` vs actual code

Answer to the pointed question first: **no, the shim does not patch
`stdout-path`.** `grep stdout boot/shim_main.c boot/entry.S boot/uart.c`
= no hits. The only `/chosen` handling in `shim_main.c` is
`linux,initrd-start/end` + `bootargs` capture (`:245-262`) and the
in-place bootargs overwrite (`:299-313`). Bootargs only — confirmed.

### Mismatches (doc says / implies one thing, code does another)

- **D1 (Medium) — "Shim responsibilities (v0)" § is a target spec, not
  current behaviour.** `docs/boot-shim.md:71-79` lists (1) DTB
  copy-to-scratch, (4) patch DTB copy incl. `stdout-path` +
  `/aliases serial0` → `serial@c1b0000`, (5) ramoops sink
  `@0xb0000000`. None of these exist: `entry.S:27` only saves `x0` in
  `x19`; the shim patches the ABL DTB **in place** at `dtb_pa`
  (`shim_main.c:152,299-313`) — bootargs only — and there is no
  ramoops code under `boot/` (grep: none). The doc contradicts itself:
  the accurate statements are at `:120-122` (C.4 remaining) and
  `:185-187` (known gaps: "shim currently patches ABL DTB in place,
  bootargs only"). Recommend the lead retitle/mark the
  responsibilities list as target design so a bring-up reader doesn't
  assume `stdout-path` patching will save a DTB that lacks it.
  Mitigating fact, correctly noted at `:142-145`: stock taimen DTB
  already carries `stdout-path="serial0"` → alias →
  `/soc/serial@0c1b0000` (`research/taimen-dtb.md:58-63`), so the
  device path may work unpatched **iff** ABL+DTBO preserve it —
  unverified on hardware.
- **D2 (Medium, start snapshot) — C.5 "integration steps in file
  header" pointer was dangling.** `docs/boot-shim.md:149-151` says the
  driver is "NOT yet compiled against a real OpenBSD tree — integration
  steps in file header/research notes", but the start file header
  contained no steps (it asserted the consinit hook as fact, H2).
  [delta: header `:55-65` now lists files.fdt / GENERIC / machdep
  hunks, and `patches/0001-qcuartdm-driver.patch` materialised by
  15:23 — pointer now resolves, modulo applying the patch upstream.]
- **D3 (Low) — Stale title.** `:1` "design spec (Phase E, not yet
  implemented)" contradicts the implemented/verified C.3–C.5 content
  in the same file.
- **D4 (Low) — "(likely v1)" header clone.** `:82` parenthetical
  contradicts the verified v0 stock header at `:24` and the actual
  `mkbootimg_v0.py` builder.
- **D5 (Low) — "drop `androidboot.*`"** (`:75`) understates the actual
  patch: whole-value replacement with `"bsd"` + zero-filled tail
  (`shim_main.c:301-307`). Functionally a superset; wording only.
- **D6 (Low) — Early-console expectations.** Nothing in
  `docs/boot-shim.md` itself claims a working early console (good),
  but neither C.5 bullet nor the gaps list states that qcuartdm
  registration is (a) hook-dependent (H1/H2) and (b) kernel-printf
  only, no `/dev/console` (M1). One sentence in the C.5 bullet would
  close the gap between "console-only v0" and what a tester on the
  cereal cable will actually observe pre-tty-wedge.

### Verified accurate (credit)

- Gaps `:121-122,:185-187` (DTB copy + stdout-path patch remaining;
  in-place bootargs-only patching) — matches code exactly.
- C.5 EL2 claim `:130-133` — `x29/x30` zeroed before jump at
  `shim_main.c:516-517`; PSCI-`smc` test-only note consistent with
  `tests/el2_run.sh` existing.
- Image-header claim `:136-139` — `boot/image_header.S:60-70`
  (branch to +64, `0x644d5241` @+56, registers untouched) +
  `boot/Makefile:59-60` cat step; 64-byte size enforced by Makefile.
- A4-P1 asserts `:147` — present at `shim_main.c:425-431`
  (entry `block+0x200000`, 64 MiB span).
- UART backends `:169-171` — compile-time PL011/UARTDM behind
  `uart_putc/puts/hex64` (`boot/uart.c:15-22,188-213`), UARTDM
  registers as quoted from Linux `msm_serial.c`.
- C.5 driver caveat `:150-151` "NOT yet compiled against a real
  OpenBSD tree" — still true at delta time (patch file exists;
  no compile-against-tree evidence in repo).

## 5. Mid-flight delta (observed 15:12–15:23 +0100, after start snapshot)

A1 (and A4, for TAIMEN) were actively editing during this review.
Changes observed, for the lead's awareness — this review's findings
above are against the start snapshot; delta impact noted inline:

- `kernel/qcuartdm.c` rewritten (sha256 `5cb63102fe62e3fc…`, 382 lines):
  header folded in (no separate register header in-tree), functions
  renamed `*_fdt_*` with `qcuartdm_fdt_ca`, integration hunks
  documented (`:55-65`), `cngetc` ioh guard added (**closes L4**).
  H1 fallback logic unchanged.
- `kernel/qcuartdm.h` reduced to a 40-line external-interface stub
  (sha256 `bd7cdb25c8e6bed9…`); copyright placeholder self-flagged
  in both files (**N1 softened**, still must-fix pre-submission).
- New `kernel/TAIMEN` config (144 lines; changed again at 15:23 —
  hash `742cbb7ae98f6b…` at last check): standalone RAMDISK-trimmed
  config with `qcuartdm* at fdt?` (`:122`), and its own stage-2 TODO
  still lists files.fdt entry + consinit hook (`:32-33`) — consistent
  with H2 (patch hunks are the mechanism). TAIMEN correctness itself
  is out of this task's scope (A4-owned).
- New `patches/0001-qcuartdm-driver.patch` (484 lines, appeared
  ~15:20): machdep consinit hunk, GENERIC `qcuartdm* at fdt?` hunk,
  files.fdt hunks, driver file — i.e. **D2's dangling pointer now
  resolves**. The patch carries H1 verbatim (`:433-446`).
- New `research/early-console.md` (435 lines, A3-owned): consinit
  sweep analysis, qcuartdm at position #9 — consistent with the
  upstream `machdep.c:202-210` order used above; not reviewed here.
- New `tools/check_taimen_fdt.py` (stdlib FDT stdout-path/uartdm/psci
  validator): not in unittest discover path; no regression impact
  (§3). At last check (15:23) A1/A4 work was still landing
  (TAIMEN hash changed between 15:12 and 15:23 checks).

## 6. Summary for lead

- **High:** H1 attach-fallback dead code (persists in delta patch);
  H2 early-console integration absent at start (delta documents +
  patch file now exists; still needs tree application + a real
  compile).
- **Medium:** M1 NODEV/no-tty `/dev/console` gap; M2 firmware
  clock/baud assumption; D1 boot-shim responsibilities § vs code
  (no DTB copy, no stdout-path patch, no ramoops — bootargs only),
  D2 dangling integration pointer at start (resolved in delta).
- **Low/Nit:** L1–L9, N1–N4, D3–D6 as listed. Register map (§1) and
  all upstream-pattern checks (§2 "Checked OK") are clean.
- **Regression:** cases 1–4 PASS first-try on mireo (24 unittests,
  TEST_HARNESS shim build, QEMU physical + VA payloads); case 5 PASS
  on rerun after one empty-log flake (documented QEMU harness
  gotcha). No regressions from current tree state.
- No code/docs edited by this review (this file only).
