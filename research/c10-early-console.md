# C.10: early-console initialization audit — qcuartdm vs stock OpenBSD 8.0 (Task A10)

Read-only audit. This file is the only artifact; no code was edited.
Question: on real taimen, does the patched `qcuartdm` early-console path
(`consinit` → `fdt_find_cons` → `qcuartdmcnattach` → polled `cn_putc`)
actually fire, in what order, with what side effects, and what does each
failure look like on the wire?

Method: independent re-read of the OpenBSD 8.0 trees already on this host
(`/tmp/opencode/a3-sys80/sys`, `sys.tar.gz` SHA-256 `964b1aed…aaf`, machdep
v1.101; `/tmp/opencode/c9review/sys`, same revs, for `ddb/`, `kern/subr_log.c`
absent from the a3 subset) against repo `kernel/qcuartdm.c`,
`patches/0001-qcuartdm-driver.patch`, `boot/shim_main.c`, `kernel/TAIMEN{,RD}`.
Prior notes re-verified, not trusted: `research/fdt-cons-audit.md`,
`research/early-console.md`, `research/uartdm-attach-test.md` (C.8 QEMU runs
A–D, logs on mireo only), `research/taimen-dtb.md` (stock DT values).

## 0. Verdict in one paragraph

The mechanism is **correct as designed** and matches upstream 8.0 patterns
(qcuart/com/pluart): patched slot-9 `qcuartdm_init_cons()` resolves the
stock `serial0` alias, maps the DT `reg` window through the bootstrap
bus-space tag, writes `IMR=0` before installing `cn_tab`, and every kernel
`printf` from `consinit()` onward is polled out that window. The risks are
not logic errors; they are (a) **unverified runtime inputs** — ABL may
rewrite `/chosen/stdout-path` and the UART clock state is assumed, neither
checked by the shim (which never reads `stdout-path` at all); (b)
**unbounded polled spins** that hang instead of failing visibly; and
(c) **silence by design** on every early failure path. Stock 8.0 GENERIC on
the taimen DTB claims nothing (GENI ≠ UARTDM) and boots dark — qcuartdm is
the only fix, and its early path has **no in-repo log evidence** (all
`tests/fixtures/*.log` have zero `qcuartdm` lines; QEMU `virt` has no
UARTDM node).

## 1. `consinit()` order — stock 8.0 vs patched

Stock `sys/arch/arm64/arm64/machdep.c:187-216` (v1.101), prototypes :187-195,
body calls :207-215, guarded once-only by `static int consinit_called`
(:200-205):

| # | stock call | patched |
|---|---|---|
| 1–7 | `amluart, cduart, com_fdt, exuart, imxuart, mvuart, pluart` (:207-213) | unchanged |
| 8 | `qcuart_init_cons()` (:214) — `qcom,geni-uart`/`geni-debug-uart` | unchanged |
| 9 | — | **`qcuartdm_init_cons()`** (`0001…patch:66,74`, after `qcuart`, before simplefb) |
| 10 | `simplefb_init_cons(&arm64_bs_tag)` (:215) | unchanged |

Context that makes the slot work (verified `machdep.c:1010-1017`):
`arm64_bs_tag._space_map` is swapped to `pmap_bootstrap_bs_map` around the
first `consinit()` (:1013), restored after (:1015), then
`pmap_avail_fixup()` (:1017). `consinit()` is called a second time from
`main()` (`kern/init_main.c:186`, after `config_init()`) — a no-op via the
once-flag. Do not add calls elsewhere.

Link-safety (verified): the machdep call is unconditional, so the device
must be configured. `kernel/TAIMEN:122` and `kernel/TAIMENRD:139` both carry
`qcuartdm* at fdt?`, and both keep all nine stock consinit backends
(`TAIMEN:101,106,123-130`) — a config missing one would fail at link time,
loudly, never silently. `kernel/qcuartdm.c` is byte-identical to the patch
body (393 lines, verified by extraction diff).

Ordering is cosmetic for exclusivity (each backend probes `fdt_find_cons`
with its own compatible; only the stdout node's own strings can match) —
**except** it is not arbitration when a node lists two claimable
compatibles, because every `*_cnattach` assigns `cn_tab` unconditionally
(§4, F6).

## 2. `fdt_find_cons()` — independent re-verification

Source: `machdep.c:139-185`; globals `stdout_node/stdout_speed`
(`machdep.c:71-72`, `extern int` in `include/fdt.h:37-38`); helpers
`fdt_find_node` (`dev/ofw/fdt.c:489-544`), `fdt_is_compatible` (:750-764),
`OF_finddevice` (:889-895 in c9review tree: `(char*)node - (char*)tree.header`,
i.e. a small int offset into the FDT block).

Algorithm: read `/chosen/stdout-path` (:149-151); strip `:speed` suffix at
first `:` into a 128-byte stack buf, `stdout_speed = atoi(rest)` (:152-158,
local `atoi` :115-137); non-`/`-prefixed ⇒ alias under `/aliases` (:160-164),
else full path; absent prop ⇒ default alias `"serial0"` (:142,169-172);
resolve node (:176-177); compat gate `fdt_is_compatible(node, name)`
(exact `strcmp` per NUL-separated entry, any position) (:178).

Side-effect inventory (the part `fdt-cons-audit.md` got right — confirmed):

| # | side effect | where | consequence |
|---|---|---|---|
| S1 | `stdout_node = OF_finddevice(stdout)` **only on compat match**; never cleared on failure | :178-180 | return value is the internal FDT node pointer (kernel VA into the mapped FDT), **not** the handle. Truncating it to `int` stores VA-tagged pointer bits as a fake handle — attach comparison `fa_node == stdout_node` can never match. `fdt-cons-audit.md` verdict ("neither pointer nor encoded handle — the assignment itself was wrong") is **correct**; strengthened: even a perfect pointer→handle decode is impossible from the return value, the offset is computed only inside `OF_finddevice`. |
| S2 | `stdout_speed` overwritten **before** the compat check, on every call whose string contains `:` | :152-158 | a failing probe still sets speed; no-colon ⇒ unchanged (0 initially). Harmless in the sweep (all probes parse the same string); qcuartdm only records it (`sc_conspeed`, `qcuartdm.c:344`), baud is never programmed. |
| S3 | `status` is **never consulted** | :176-182 | `status="disabled"` stdout UARTDM is still claimed early; only attach is skipped (§5 F5). `OF_is_enabled` (`fdt.c:1136-1148`: absent/`ok`/`okay`/garbage ⇒ enabled, exact `disabled`/`reserved` ⇒ not) gates attach at `simplebus.c:194` / `mainbus.c:303` only. |
| S4 | no `cn_tab` check, no claiming | whole fn | resolution only; the caller's `cnattach` installs. Exclusivity = compat uniqueness of the single stdout node. |
| S5 | repeated calls idempotent (S2 rewrites same value) | — | the two-probe pattern (`v1.4` then `msm-uartdm`, `qcuartdm.c:279-281`, cf. `qcuart_fdt.c:44-45`) and the attach fallback (:336-338) are safe. |

Attach fallback correctness (repo `qcuartdm.c:336-342,355-357`), re-checked
for the awkward orderings:

- Hook ran, console claimed: `stdout_node != 0`, re-probe skipped,
  `fa_node == stdout_node` true for the console unit, `cn_tab != NULL` so
  no re-attach. Correct.
- Hook missing, **non-console** UARTDM attaches first (e.g. Easel
  `serial@0c16f000` before the console unit in child order): probe sets
  `stdout_node` to the *console* handle as a global side effect;
  this unit correctly tests false; the console unit later matches. The
  side effect is order-independent. Correct.
- Hook missing, stdout is PL011: both probes fail, `stdout_node` stays 0,
  every UARTDM attach tests false. Correct.
- Latent bug retained from C.8: `qcuartdmcnattach` (:255) overwrites a
  foreign `cn_tab` unconditionally (guard is only its own once-flag
  :243-244). Multi-compatible node ⇒ steal (C.8 run A, proven hang).
  Reverse case also exists: `simplefb_init_cons` runs after qcuartdm and
  `wsdisplay_cnattach` (`wsdisplay.c:833-836`) would overwrite a qcuartdm
  `cn_tab` for a node listing both `qcom,msm-uartdm*` and
  `simple-framebuffer`. Stock nodes are single-compat; latent only (SV3).

## 3. `stdout-path` forms: stock DTB vs shim

Stock factory values (`taimen-dtb.md` §2, §5, §7b — shipped blobs):
`/chosen/stdout-path = "serial0"` (present, **no speed suffix**) →
`/aliases/serial0 = "/soc/serial@0c1b0000"` → node compatible
`qcom,msm-uartdm-v1.4` + `qcom,msm-uartdm`, `reg 0xc1b0000/0x1000`, base
`status="disabled"`, DTBO frag 106 ⇒ `status="ok"` + pinctrl. DTBO adds
`serial1` → Easel node; it never touches `stdout-path`. Header cmdline
carries Linux `console=ttyMSM0 … earlycon=…`, which the kernel ignores
(shim replaces bootargs anyway, below).

Accepted forms (from §2 code; "accepted" = resolves and compat-gates):

| form | result |
|---|---|
| absent prop or absent `/chosen` | default alias `serial0` (:142,169-172) |
| `"serial0"`, `"serial0:115200"`, `"serial0:115200n8"` | alias; suffix stripped pre-lookup, `atoi` stops at `n` |
| any alias name (`"uart0"`…) | whatever `/aliases` holds |
| `"/soc/serial@0c1b0000"`, `…:115200` | full path |
| `"/soc/serial"` (no unit) | **accepted via second pass** (`fdt.c:527-538`: child name with wanted prefix then `@`) — picks the *first* such child under `/soc`, so it is ambiguous, not a reliable shorthand (corrects `early-console.md` §1.2 "must match incl. unit-address") |
| `"//soc/serial@0c1b0000"` | accepted (`fdt.c:506` skips `/` runs) |
| `&label` phandle form | rejected — treated as alias, `/aliases` lookup fails |
| bare `"serial@0c1b0000"` (no `/`) | treated as alias ⇒ fails |
| alias *value* with speed (`/aliases/serial0="/soc/…:115200"`) | rejected — colon-splitting applies only to the `stdout-path` string, not the alias target; `fdt_find_node` finds no such child |
| partial unit `"/soc/serial@0c1b"` | rejected (neither pass matches) |
| path >127 chars with `:` | 128-byte `strlcpy` truncation (:153) ⇒ lookup fail, silent |

Shim behavior (`boot/shim_main.c`, verified by read + grep: zero
occurrences of `stdout` in `boot/`): the shim walks only depth-1 `/chosen`
for `linux,initrd-start/end` and the first `bootargs` (:213,245-261),
patches `bootargs` in place to `"bsd"` iff it fits (:299-313, else prints
`shim: WARNING: bootargs too short, keeping original` and keeps ABL's),
and passes the DTB otherwise verbatim — including `stdout-path` and
`/aliases`. It neither verifies nor repairs them. That is the right
default (an in-place fix is mostly impossible: `"serial0\0"` is 8 bytes,
the full path needs 22 — correcting it would require an FDT-copy/regrow
path the shim deliberately does not have), but it means **ABL rewriting
`/chosen/stdout-path` at runtime is uncaught** — the one runtime value
taimen-dtb §9.1 flags UNKNOWN. `tools/check_taimen_fdt.py` already checks
exactly this (stdout resolves → UARTDM compat + `0xc1b0000` + status) and
is the probe to run on a captured runtime DTB before first kernel boot.

Doc discrepancy (SV5): `docs/device-tree.md:26-37,55` still says the
downstream wahoo DTS lacks a console alias so "Shim/OpenBSD DT must add
`serial0=&blsp2_uart1`, `stdout-path="serial0:115200n8"`" and that
"efiboot's synthesized `stdout-path`/GOP-fb must be replicated by the
shim". Against stock factory DTB + kernel code this is wrong three ways:
the alias/path already exist; `serial@c1b0000` (their spelling, missing
the `0` after `@`) would fail `fdt_find_node` both passes; and the shim
path never runs efiboot (`efiboot.c:537-549` rewrites stdout-path to
serial *or* framebuffer by GOP — replicating that here would be actively
harmful). `serial0:115200n8` would work but is unnecessary.

## 4. `cnattach` mapping: `fdt_cons_bs_tag` window from DT `reg`

`qcuartdm_init_cons` (`qcuartdm.c:273-286`): probe(s) → node →
`fdt_get_reg(node, 0, &reg)` (:282-283, silent return on failure — same
shape as `qcuart_fdt.c:47-48`) → `qcuartdmcnattach(fdt_cons_bs_tag,
reg.addr, reg.size)` (:285, return discarded).

- `fdt_cons_bs_tag = &arm64_bs_tag` (`arch/arm64/arm64/bus_space.c:62`,
  decl `include/fdt.h:39`). During the `consinit()` window its
  `_space_map` is `pmap_bootstrap_bs_map` (`machdep.c:1186-1209`): steals
  `virtual_avail` KVA, `pmap_kenter_cache(DEV_NGNRNE)`, and **always
  returns 0** — the early map cannot fail with `ENOMEM`, unlike the
  attach-time `generic_space_map` (`bus_space.c:189-218`, `km_alloc`). The
  VA handle survives the `_space_map` restore (:1015) and
  `pmap_avail_fixup()` (:1017); this is the standard upstream pattern.
- `reg` is DT-derived, never hardcoded: parent `/soc` is 1/1 cells, stock
  `reg[0] = 0xc1b0000/0x1000`; `fdt_get_reg` (`fdt.c:712-747`) decodes
  parent cells and runs `fdt_translate_reg` (:636-706; no/`ranges`-empty
  on the path up ⇒ 1:1, else `ESRCH`/`EINVAL` ⇒ silent no-claim, §7 F8).
  `size < QCUARTDM_SPACE (0x74)` ⇒ silent `ENXIO` (`qcuartdm.c:245-246`);
  stock 0x1000 passes. The full DT size is mapped (page-rounded anyway).
- Handles are stashed in globals (`qcuartdmconsiot/ioh`,
  `qcuartdm.c:146-148`) because `cn_*` receive only `dev_t`
  (`cn_dev == NODEV`, :150-153); `ioh == 0` guards in putc/getc (:209,226).
- Order inside `qcuartdmcnattach` (:240-263) matters for §5:
  once-flag → size gate → `qcuartdmconsiot = iot` → `bus_space_map` →
  `qcuartdm_init_hw` → `consattached = 1` → `cn_tab = &qcuartdm_cons`.
  No `printf` can occur between `init_hw` and the `cn_tab` store (straight-
  line code, no printing callees), so the first `cnputc` always sees the
  post-init hardware state. A map failure leaves `consattached == 0` and
  `cn_tab` untouched — retryable from attach.
- `qcuartdm_init_hw` (:170-179): `IMR@0x14 = 0` **first**, then `DMEN=0`,
  `CR=RESET_RX`, `CR=RESET_TX`, `CR=TX_ENABLE|RX_ENABLE`. Baud/format
  (CSR/MR1/MR2) and TFWR untouched — firmware (ABL) state is assumed
  (:37-45 header). `IMR=0` is a hardware mask: with the UART IRQ never
  established anywhere in the driver (no `fdt_intr_establish` call
  exists), the device cannot assert a line into the GIC path at all.

## 5. Windows: pre-consinit, post-consinit/pre-attach, msgbuf

Definitions from 8.0 call sites (all verified): first `consinit()`
`machdep.c:1013`; `initmsgbuf()` via `cpu_startup()` `machdep.c:267`
(called from `main()` `init_main.c:204`); `cpu_configure()`
`init_main.c:342` → attach in `sc_early` passes 2,1,0 (`mainbus.c:153`,
`simplebus.c:142`); qcuartdm is loc 0 (`at fdt?`), pass 0 under `/soc`.

| window | span | wire | msgbuf |
|---|---|---|---|
| W0 | entry → `machdep.c:1013` | nothing (`cn_tab == NULL`; `cnputc` no-op `cons.c:213-214`) | **nothing** — region reserved (`msgbufaddr=vstart`, `pmap_steal_avail(MSGBUFSIZE)`, :952-954) but `msgbufmapped==0` until `initmsgbuf` (`kern/subr_log.c:124-160`, sets flag :159); `kputchar` skips buffering (`subr_prf.c:363-365`). Comment at :270-272: "everything printed earlier will not be buffered" |
| W1 | rest of `initarm` + `main()` prologue → `cpu_startup` | **wire only**, iff claimed | still off |
| W2 | `cpu_startup` → UART attach (pass 0) | wire (polled `cn_putc`) | wire + buffered (replayable via `/dev/klog` iff a console exists to run it) |
| W3 | post-attach | wire via same `cn_tab` (`constty` never set in v0 — no tty wedge — so `kputchar` always takes the `cnputc` branch, `subr_prf.c:366`) | buffered |

W0 contents that are lost forever: panics `initarm: no FDT` (:872) and
`initarm: corrupt FDT` (:882); `process_kernel_args()` prints
`bootargs: %s\n` / ``unknown option `%c'`` (:1153,1175). Note the shim
pre-validates magic/totalsize/version (`shim_main.c:150-190`), so a W0
kernel panic needs an FDT the shim accepts but `fdt_init` rejects.
W0/W1 panics with no console claimed are doubly lost (no wire, no buffer)
and `panic()` still ends in `reboot(bootopt)` (`subr_prf.c:231`) — the
wire signature is a bare reboot loop (§7 F3).

Post-consinit/pre-attach window (W1+W2) device state, from §4 order:

- **Interrupts:** `IMR=0` from the first `init_hw` write; no handler
  registered; GIC route for the UARTDM interrupt exists in DT but nothing
  enables it. There is no interrupt source to race the polled paths
  (§6). Interrupts-before-init_hw: between `bus_space_map` and the `IMR`
  write, firmware's IMR/ISR state is still live, but DAIF is masked from
  shim entry (`msr daifset,#0xf`, `shim_main.c:515`) through early
  `splraise` lowering in `main()`, and no handler exists regardless.
- **TX:** each `cnputc` (`qcuartdm.c:203-218`) = `reset_dm_count`
  (spin `SR_TX_EMPTY`, break on `ISR_TX_READY` bit7 — reading `0x14`
  reads ISR; it is write-only-as-IMR, so the read does not ack anything)
  → `CR=RESET_TX_READY`, `NCF_TX=1` + readback → spin `SR_TX_READY` →
  `TF=c` → spin `SR_TX_READY`. All spins unbounded (two more at
  :213-214, :216-217). No `splhigh()` wrapper — matches upstream
  `qcuartcnputc` (`dev/ic/qcuart.c:608-636`), differs from
  pluart/com which raise IPL around the char. Reentrancy: an
  interrupt-context `printf` landing inside a spin would re-enter
  `reset_dm_count` and interleave `NCF_TX` writes (garbled chars, not a
  hang); a panic taken inside the spin re-enters cleanly enough to print.
  Accepted upstream-style risk (SV7-low).
- **RX:** `CR_RX_ENABLE` set at init; FIFO flushed by `RESET_RX`, then
  **never drained** in v0 (no tty, `cn_dev==NODEV` ⇒ `cnopen` returns
  `ENXIO` `cons.c:67-69`, `cnread/cnwrite` dispatch to major(NODEV) —
  `/dev/console` is dead until a wedge sets `cn_dev`). Typed-ahead bytes
  accumulate (overflow drops silently; `cngetc` checks only `RX_READY`,
  ignores overrun bits) and are consumed verbatim by the first polled
  reader (DDB/UKC, §6) — see SV6.

Attach in W3 does not re-register: it maps its own `sc_ioh`, tests
`fa_node == stdout_node`, prints `: console` through the live `cn_tab`,
and calls `cnattach` only if `cn_tab == NULL` (`qcuartdm.c:342-357`).
Non-console attach never touches hardware (no `init_hw` call) — the fact
that made C.8 run B safe.

## 6. DDB interaction — `cn_getc` polling vs interrupt drain

**Shipped configs have no DDB.** `option DDB` is absent from both
`kernel/TAIMEN` and `kernel/TAIMENRD` (deliberate: "drop `DDB`",
`docs/boot-shim.md:165`; the `TAIMEN:17` provenance comment claiming DDB
arrives via GENERIC's include is stale — the config is standalone, no
include). Consequences: `panic()` never enters a debugger
(`subr_prf.c:225-230` compiled out) — panic text then reboot, blind;
`[ no symbol table formats found ]` (`machdep.c:1114` block) absent from
fixtures, which is itself a config discriminator. The analysis below is
conditional on DDB being re-added.

If DDB were present, the interaction is **safe today, by three
independent guards**, and matches upstream:

1. `db_ktrap` (`arch/arm64/arm64/db_interface.c:154-160`) does
   `s = splhigh(); db_active++; cnpollc(1); db_trap(...); cnpollc(0);
   db_active--; splx(s);` — all CPU interrupts masked for the whole DDB
   session, so no handler can drain RX underneath `cngetc`.
2. `qcuartdmcnpollc` is a no-op (`qcuartdm.c:234-238`) — identical to
   upstream `qcuartcnpollc`/`pluartcnpollc`/`comcnpollc` (all empty).
   The `cnpollc` refcount wrapper (`cons.c:224-236`) calls it once on
   0↔1 transitions; empty is the upstream convention because guard (1)
   does the work.
3. The device itself cannot interrupt: `IMR=0` (§4) and no handler is
   ever registered. There is no drainer to race.

Remaining DDB hazards (all pre-existing/upstream-shaped):

- `cngetc` is an unbounded `RX_READY` spin (`qcuartdm.c:228-229`) driven
  from `db_readline` (`ddb/db_input.c:345`) and `db_more`
  (`ddb/db_output.c:116`). Dead RX clock ⇒ prompt `ddb> ` (or `ddb{0}> `
  under MULTIPROCESSOR, `db_command.c:740-742`) prints via the still-working
  TX path, then input spins forever. Signature: frozen prompt (§7 F11).
- No break-to-DDB: `cnpollc` does not scan for break/^C, and normal-mode
  input is never polled outside DDB/UKC, so serial Ctrl-C does nothing.
  Entry paths are only `panic` (if `db_panic`), `RB_KDB` (`-d`),
  breakpoint/`brk` (e.g. `db_enter()` at `machdep.c:1117` — after
  consinit, so even that prompt is wired), or DDB IPI.
- Stale RX FIFO (§5): whatever was typed during boot is executed as DDB
  commands first. Signature: prompt immediately followed by echoed
  garbage / `unknown command` with nobody typing.
- `UKC>` prompt *does* exist in shipped configs (`option BOOT_CONFIG`,
  `TAIMEN:52`; `kern/subr_userconf.c:1330-1337` wraps `cnpollc(1)` +
  `getsn`→`cngetc`) but is unreachable today: the shim hardcodes
  `bootargs="bsd"` with no `-c` flag (`shim_main.c:133,302-308`).

Latent (v0.2 tty wedge): the moment an RX interrupt handler drains `RF`,
guard (1) still protects DDB (`splhigh`), but *normal-mode* polled
readers (UKC, any future `cngetc` user) would race the drainer unless
they also raise IPL. That is a wedge-design requirement, not a v0 bug.

## 7. Failure-mode table (exact wire signatures)

Wire = the serial tap on BLSP2 UART1. "Shim-only freeze" = log ends at
`shim: jumping to kernel\r\n` with zero kernel bytes (C.8 runs A/D were
exactly 782 B). `Copyright` = `Copyright (c) 1982, 1986, 1989, 1991, 1993`
(first kernel byte on success, from `main()` after consinit).

| # | trigger | exact signature on the wire | site |
|---|---|---|---|
| F1 | stdout→UARTDM-compat node over a non-UARTDM/unmapped window, or real window + dead clock: first `cnputc` spins in loop 1 | shim lines, then **silence forever**, zero kernel bytes. Indistinguishable on the wire from F3-no-panic and from a true early hang | `qcuartdm.c:193-197` (proven C.8 A/D) |
| F2 | `SR_TX_EMPTY` eventually set but `TX_READY` never (garbage SR pattern / clock starts then stops) | **frozen partial line** — output cut mid-line, no trailing CRLF (e.g. half of `Copyright (c) 1982, …`) | `qcuartdm.c:213-214` or `:216-217` |
| F3 | `cn_tab` never claimed: compat mismatch (stdout→PL011 with pluart absent, or non-UARTDM node), ABL repointed stdout to a non-UARTDM node, hook missing with no attach fallback rescue | total kernel silence after `shim: jumping to kernel`; machine alive, sits at invisible `root device:` prompt forever. If it panics first: **reboot loop** — shim banner … `shim: jumping to kernel` repeats, zero kernel bytes every cycle. W1/W2 output also unbuffered-or-unreachable (msgbuf has no reader) | `cons.c:213-214`; `machdep.c:149-184` |
| F4 | machdep hook missing, attach fallback rescues (W2) | first kernel bytes are a **bare `\r\n`** (the `printf(": console")` at `:345` was emitted while `cn_tab` was still NULL and lost; the trailing `printf("\n")` at `:359` is the first visible byte), then mid-autoconf lines. **No** `Copyright`, banner, `real mem`, or `bootargs:` ever appears on the wire (W0/W1 lost; W2 buffered but not replayed to wire) | `qcuartdm.c:343-359` |
| F5 | stdout UARTDM node `status="disabled"` (base DTB, DTBO frag 106 unapplied) | **complete** boot log from `Copyright` … `root device:`, with **zero** `qcuartdm` lines (`grep qcuartdm` = 0). Live console, skipped attach — correct behaviour, must not be diagnosed as dead console | `machdep.c:178` (no status check) vs `simplebus.c:194` |
| F6 | multi-compatible stdout node (`arm,pl011` + `qcom,msm-uartdm-v1.4`) | over PL011 window: F1 shim-only freeze (proven, C.8 run A). Over a real UARTDM window: normal-looking full log, qcuartdm silently owns the console | sweep `machdep.c:213-215` + overwrite `qcuartdm.c:255` |
| F7 | stdout repointed to a *different* real UARTDM (Easel `serial@0c16f000`) | tap on expected pins: F3 silence (or F1 freeze if that block is clockless). Tap on the wrong pins: fully normal log. Discriminator is DTB capture, not the wire: `check_taimen_fdt.py` canon path ≠ `/soc/serial@0c1b0000` | alias resolution `machdep.c:160-178` |
| F8 | `fdt_get_reg` fails (cells/`ranges` translation) or `reg.size < 0x74` at consinit | `stdout_node` already set (S1 precedes the failure) but `cn_tab` NULL ⇒ F3 silence; if attach later succeeds via `fa_reg`, degrades to the F4 bare-CRLF signature. No diagnostic exists on either path | `qcuartdm.c:245-246,282-283` |
| F9 | machdep hook present, `qcuartdm` absent from config | **build-time** link error `undefined reference to qcuartdm_init_cons`; never boots. Loud by design | patch GENERIC hunk + `TAIMEN:122` |
| F10 | pre-consinit panic (corrupt FDT past shim checks) | shim-only freeze or bare reboot loop (panic → `reboot()` with text lost in W0); **no distinguishing mark** vs F3-with-panic | `machdep.c:872,882`; `subr_prf.c:231` |
| F11 | (only if DDB re-added) dead RX clock / stale FIFO | panic text prints, `ddb> ` prompt freezes (input spin), or prompt instantly executes boot-time typed-ahead garbage | `qcuartdm.c:228-229`; `db_input.c:345` |
| F12 | `/dev/console` open in v0 (getty/single-user) | kernel log unaffected; open fails `ENXIO` (`cnopen`→`NODEV` test) — userspace console dead until tty wedge sets `cn_dev` | `cons.c:67-69`; `qcuartdm.c:150-153` |

Success signature on real hardware (for test assertions): shim lines …
`shim: jumping to kernel\r\n`, then immediately `Copyright (c) 1982, …`,
`OpenBSD 8.0 (TAIMEN) #N: …`, `real mem  = …`, autoconf containing
`qcuartdm* at simplebus0: console` (unit number **not** stable across DT
child order — key on the `: console` suffix), ending `root device:`
(TAIMEN) or the miniroot installer prompt (TAIMENRD). Absent by design:
`bootargs:` line (W0), `[ no symbol table formats found ]` (no DDB in
config). Any boot missing the `Copyright` first line is not a crash
signature — it is F1/F3/F4/F10, split by freeze-vs-reboot-loop-vs-bare-CRLF.

## 8. Severity findings

- **SV1/HIGH — unverified runtime console inputs.** ABL's runtime
  `stdout-path` value and the UART clock/pin state at handoff are UNKNOWN
  (taimen-dtb §9.1, §9.4); the shim passes the DTB verbatim and checks
  neither (§3). If ABL rewrites `stdout-path` or gates the BLSP2 UART
  clock, first boot is F3/F1-silent and indistinguishable from a kernel
  hang on the wire. Mitigation before trusting HW silence as a kernel
  result: capture the runtime DTB (dummy-payload probe), run
  `tools/check_taimen_fdt.py` on it, confirm canon =
  `/soc/serial@0c1b0000` with UARTDM compatibles. No driver change
  fixes an input the shim never looks at.
- **SV2/HIGH — unbounded polled spins.** Three TX loops + RX loop with no
  timeout (`qcuartdm.c:193,213,216,228`) convert every wrong-window /
  dead-clock case into a hang (F1/F2/F11) instead of a degraded boot.
  Upstream `qcuartcnputc` shares the stance, but qcuartdm's window is
  firmware-state-dependent in a way GENI-consoles are not. Recommended
  (lead, not applied): bounded spin that drops the char / returns 0 on
  expiry — turns F1/F2 into garbled-but-booting, keeps panic text flowing
  to msgbuf.
- **SV3/MEDIUM — unconditional `cn_tab` overwrite.** `qcuartdmcnattach`
  (:255) steals from an earlier backend on multi-compatible nodes
  (proven hang, C.8 run A); simplefb can steal back (§2). Stock DT is
  single-compat, so latent. Cheap hardening: refuse if
  `cn_tab != NULL && cn_tab != &qcuartdm_cons`.
- **SV4/MEDIUM — silent-by-design early failures.** Every early failure
  (compat, `fdt_get_reg`, size, map) returns silently with
  `cnputc/cngetc` no-ops (`cons.c:204-235`); F8 even leaves
  `stdout_node` set so attach *claims* console into the void until its
  fallback. The bare-CRLF F4 signature is the only tell. Acceptable for
  bring-up only because SV1's DTB check catches the input causes first.
- **SV5/MEDIUM (docs) — `docs/device-tree.md` console guidance is stale
  and partly wrong** (§3): misspelled `serial@c1b0000`, unnecessary
  `serial0:115200n8` synthesis, "replicate efiboot stdout-path". Followed
  literally it produces F3. `taimen-dtb.md` §8 has the correct facts;
  device-tree.md should point there. Related stale line:
  `docs/boot-shim.md:169` still describes the pre-A6 `void*` cast that
  `fdt-cons-audit.md` refuted.
- **SV6/LOW — RX FIFO never drained pre-reader.** Boot-time input sits in
  hardware FIFO and is executed by the first DDB/UKC session (F11);
  overflow drops silently. Only matters once DDB/UKC becomes reachable.
- **SV7/LOW — `cnputc` reentrancy.** No IPL raise around the char
  (matches `qcuartcnputc`, differs from pluart/com); interrupt-context
  printfs can interleave `NCF_TX` sequences. Garble, not hang.
- **SV8/INFO — no DDB in shipped configs** (deliberate). Panic = one-way
  reboot with text only if the console claimed. The §6 analysis shows
  re-adding DDB is safe re: interrupt-drain races (splhigh + IMR=0 + no
  handler); the cost would be the SV2 RX spin and SV6 stale input.
- **PASS items (verified, no action):** consinit slot/link-safety (§1);
  `fdt-cons-audit.md` verdict and the H1 attach fallback incl.
  non-console-first ordering (§2); `fdt_cons_bs_tag` bootstrap mapping
  and `IMR=0`-before-`cn_tab` ordering (§4); W0–W3 coverage claims (§5);
  patch ≡ `kernel/qcuartdm.c` (393 lines).

## Sources

- 8.0 `sys.tar.gz` (SHA-256 `964b1aed…aaf`): `arch/arm64/arm64/{machdep.c:v1.101,
  bus_space.c}`, `arch/arm64/include/fdt.h`, `arch/arm64/dev/{mainbus,simplebus}.c`,
  `arch/arm64/arm64/db_interface.c`, `dev/{cons.c:v1.31,ofw/fdt.c,ic/qcuart.c,
  ic/pluart.c,ic/com.c,fdt/{qcuart_fdt,simplefb}.c,wscons/wsdisplay.c}`,
  `kern/{init_main.c,subr_prf.c:v1.107,subr_log.c,subr_userconf.c}`,
  `ddb/{db_input,db_output,db_command}.c`.
- Repo: `kernel/qcuartdm.c`, `patches/0001-qcuartdm-driver.patch`,
  `kernel/TAIMEN{,RD}`, `boot/shim_main.c`, `boot/uart.c`,
  `tools/check_taimen_fdt.py`, `tests/fixtures/*.log` (zero qcuartdm lines).
- Prior research re-verified: `research/{fdt-cons-audit,early-console,
  uartdm-attach-test,taimen-dtb,openbsd80-abi}.md`, `docs/{device-tree,
  boot-shim}.md`.
