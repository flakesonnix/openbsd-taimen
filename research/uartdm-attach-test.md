# qcuartdm attachment behavior — analysis + QEMU empirical test (Task A10, Phase C.8)

Question: C.7 proved the TAIMEN kernel boots on QEMU `virt` with **zero**
qcuartdm lines (virt DTB has no UARTDM node — clean skip). What happens if the
DTB **does** carry a UARTDM-compatible node, as the taimen merged DTB does on
real hardware?

Answer, in one line per case:

| DTB situation | early console (`consinit`) | FDT attach | boot outcome |
|---|---|---|---|
| stdout node is UARTDM-compatible, window is real UARTDM + live clock (real taimen) | claims it, works (predicted) | `qcuartdmN at simplebus0: console` | full serial log |
| stdout node UARTDM-compatible, window is PL011 memory (QEMU) | claims it, **hangs on first char** | never reached | shim output only, total kernel silence |
| stdout points elsewhere, extra enabled UARTDM node (any window) | untouched (PL011 wins) | `qcuartdm0 at mainbus0` (no colon) | boots normally — attach touches no registers |
| extra UARTDM node, `status="disabled"`, not stdout | untouched | **skipped silently** (not even "not configured") | boots normally, zero qcuartdm lines |
| stdout node UARTDM-compatible but `status="disabled"` | **still claims it** (status never checked early) | skipped | live console with no attach line (real HW) / hang (garbage window) |

Method: (1) driver + OpenBSD 8.0 FDT source reading; (2) four empirical
variants on mireo QEMU (`virt`, cortex-a57), each `QEMU_HARNESS_TIMEOUT=60`,
DTBs edited only under mireo `/tmp/a10/` (never the repo). §4 has hashes and
reproduction commands; logs live on mireo `/tmp/a10/run{A,B,C,D}.log`.

Sources: repo `kernel/qcuartdm.c` (cited as `qcuartdm.c:NNN`); OpenBSD 8.0
tree extracted at `/tmp/opencode/a3-sys80/sys` (cited as `sys/…:NNN`, revs as
in `research/early-console.md` header); `research/taimen-dtb.md` for stock
taimen DT values; C.7 baseline `tests/fixtures/taimen-qemu-boot.log`.

## 1. Driver attach / console-claim paths (repo `kernel/qcuartdm.c`)

### 1.1 Match and attach (`qcuartdm_fdt_match` :288-295, `qcuartdm_fdt_attach` :297-372)

- Match: `OF_is_compatible(node, "qcom,msm-uartdm-v1.4")` **or**
  `"qcom,msm-uartdm"` (:293-294). Any position in the compatible list wins
  (`OF_is_compatible` → `fdt_is_compatible`, exact string compare per entry).
- Attach gates, in order, each printing `: <msg>\n` via the autoconf prefix
  and returning (device shell stays configured, unit consumed):
  `fa_nreg < 1` → `: no registers` (:304-307);
  `fa_reg[0].size < QCUARTDM_SPACE (0x74)` → `: register window too small`
  (:308-311); `bus_space_map` failure → `: can't map registers` (:314-318).
  No interrupt, clock, or reset handling anywhere in attach — `fa_intr` is
  never read, so an `interrupts`-less node still attaches (contrast 8.0
  `pluart_fdt_attach` `sys/dev/fdt/pluart_fdt.c:85-91`, which panics if IRQ
  setup/map fails; `qcuart_fdt_attach` `sys/dev/fdt/qcuart_fdt.c:82-87`
  bails if no IRQ).
- `pinctrl_byname(faa->fa_node, "default")` (:329) — best-effort, no-op
  without an MSM8998 TLMM driver.
- Console test: `console = (faa->fa_node == stdout_node)` (:342), with the
  C.6/A6 H1 fallback resolving `stdout-path` here if the machdep hook never
  ran (:336-338; `stdout_node` is the int OF handle set by `fdt_find_cons`,
  see `research/fdt-cons-audit.md`).
- On console: `printf(": console")` (:345) — so the full line is
  `qcuartdm0 at <parent>: console`. Attach-time `qcuartdmcnattach` runs
  **only if `cn_tab == NULL`** (:355-357). Every attach ends with a bare
  `printf("\n")` (:359): a **non-console** unit therefore prints
  `qcuartdm0 at <parent>` with **no trailing colon** (observed verbatim in
  §4 run B).
- **Non-console attach never touches the hardware**: no `qcuartdm_init_hw`
  call on that path (init_hw runs only via cnattach, :252, and resume).
  This single fact makes attach-only QEMU tests safe (§7).

### 1.2 Early console claim (`qcuartdm_init_cons` :273-286, `qcuartdmcnattach` :240-263)

- `fdt_find_cons("qcom,msm-uartdm-v1.4")`, falling back to
  `fdt_find_cons("qcom,msm-uartdm")` (:279-281). `fdt_find_cons`
  (`sys/arch/arm64/arm64/machdep.c:140-185`, 8.0) resolves
  `/chosen/stdout-path` (alias under `/aliases` if not `/`-prefixed,
  `:160-173`; default alias `serial0` if absent) and succeeds **only** if
  the resolved node's compatible list contains the probed string
  (`fdt_is_compatible`, :178). On success it sets `stdout_node` (:179) —
  the side effect attach later tests.
- `fdt_get_reg` failure → silent return (:282-283, same shape as upstream
  `qcuart_fdt.c:47-48`). `size < 0x74` → silent `ENXIO` (:245-246); map
  failure → silent `ENOMEM` (:249-250). No diagnostic exists on any early
  failure path.
- `qcuartdmcnattach` installs `cn_tab = &qcuartdm_cons` (:255)
  **unconditionally** (guarded only by the driver's own once-flag
  `qcuartdmconsattached`, :243-244). There is **no `cn_tab != NULL` check**:
  if an earlier consinit backend already claimed the same node, qcuartdm
  overwrites it. In the stock sweep order (patched machdep: `pluart_init_cons`
  slot 7 at `machdep.c:213`, `qcuart_init_cons` slot 8, then
  `qcuartdm_init_cons` slot 9 before `simplefb_init_cons` :215), a node
  listing **both** `arm,pl011` and `qcom,msm-uartdm-v1.4` is claimed by
  PL011 first and then **stolen** by qcuartdm (§4 run A). Exclusivity in
  practice rests entirely on compatibles being unique per node — true for
  stock taimen/virt DTBs, false for a hand-merged one.
- `cn_dev` stays `NODEV` (:150-153, CN_MIDPRI): polled `cn_putc/cn_getc`
  work (DDB, panic, printf), `/dev/console` open does not (v0 scope).

## 2. `status` handling in 8.0 FDT attach — verified

`OF_is_enabled(handle)` (`sys/dev/ofw/fdt.c:1136-1148`, 8.0): `status`
absent → enabled; `"disabled"` or `"reserved"` → 0; **anything else**
(`"ok"`, `"okay"`, garbage) → 1. Exact `strcmp`, no normalization.

Two distinct enforcement sites, same outcome:

- **mainbus** (nodes directly under `/`, e.g. QEMU virt `pl011@9000000`):
  `mainbus_attach_node` (`sys/arch/arm64/dev/mainbus.c:203-294`) does not
  check status itself; it passes `mainbus_match_status` as the
  `config_found_sm` submatch (:275-280). `mainbus_match_status`
  (:297-310) returns 0 immediately if `!OF_is_enabled(fa_node)` (:303-304),
  before the early-pass `cf_loc` gate (:306) and the driver match (:307).
  `mainbus_print` (:177-178) also returns QUIET for disabled nodes, so a
  disabled node produces **no line at all** — not even
  `"name" at mainbus0 not configured` (observed, §4 run C).
- **simplebus** (nodes under `/soc`, the taimen case):
  `simplebus_attach_node` (`sys/arch/arm64/dev/simplebus.c:183-275`)
  returns early if the node has no `compatible` prop (:191-192) or if
  `!OF_is_enabled(node)` (:194-195), *before* `config_found_sm`. Its
  submatch `simplebus_submatch` (:148-157) does no status check — the
  early return is the gate. `/soc` itself must match `simple-bus`
  (`simplebus_match` :62-69; taimen `/soc` is `simple-bus`, 1/1 cells,
  `taimen-dtb.md` §5).

Pass structure: both buses scan children in `sc_early = 2, 1, 0` passes
(`mainbus.c:153`, `simplebus.c:142`); `qcuartdm* at fdt?` has loc 0, so it
attaches only in pass 0, under whichever bus owns the node's parent
(`at mainbus0` on QEMU virt root children, `at simplebus0` under taimen
`/soc`). A node is offered only by its parent bus.

**Critical asymmetry:** `fdt_find_cons` never calls `OF_is_enabled`
(`machdep.c:176-182` — compat check only). A `status="disabled"` UARTDM
node that is the stdout target is **still claimed as early console**; only
the attach is skipped. `disabled` is therefore *not* a safe way to
neutralize a console node (§5 F5, §7).

## 3. TX spin behavior on a non-UARTDM window — exact loops

One-byte polled TX (`qcuartdmcnputc` :203-218) per character:

1. `qcuartdm_reset_dm_count` (:190-201) loop 1 (:193-197):
   `while (!(SR & TX_EMPTY)) { if (ISR & TX_READY) break; CPU_BUSY_CYCLE(); }`
   — SR is offset 0x08 bit 3; ISR is offset 0x14 bit 7.
2. `CR = CMD_RESET_TX_READY`, `NCF_TX = 1`, readback (:198-200).
3. Loop 2 (:213-214): `while (!(SR & TX_READY)) CPU_BUSY_CYCLE();`
   (bit 2), then `TF = c` (:215, offset 0x70).
4. Loop 3 (:216-217): loop 2 repeated.

All three loops are **unbounded** (no counter, no timeout — acknowledged at
:186-188, same stance as `qcuartcnputc`). `qcuartdmcngetc` has the symmetric
RX_READY spin (:228-229). `qcuartdm_init_hw` (:170-179) is writes only
(IMR@0x14=0, DMEN@0x3c=0, CR@0x10 resets + enables) — it cannot hang.

On a PL011 window (QEMU virt `serial@9000000`, regs per ARM PL011 TRM):

| UARTDM offset (driver) | PL011 register at same offset | effect |
|---|---|---|
| SR 0x08 (read) | reserved hole → reads 0 | TX_EMPTY/TX_READY **never set** |
| CR 0x10 (write) | reserved hole → ignored | resets/enables do nothing |
| ISR/IMR 0x14 | reserved hole → reads 0 | loop-1 break condition never true |
| TFWR 0x1c | reserved (FR is 0x18) | unused by TX path |
| DMEN 0x3c (write 0) | RIS (read-only status) | write ignored |
| NCF_TX 0x40 | MIS (read-only) | never reached (loop 1) |
| TF/RF 0x70 | beyond PL011 block (~0x48) | never reached (loop 1) |

Predicted hang site is therefore **loop 1, `qcuartdm.c:193`**: the first
`cnputc` after `consinit` spins forever before writing anything, so not one
kernel byte reaches the wire. Loops 2/3 (:213, :216) are the hang sites if
SR ever reads TX_EMPTY-but-not-TX_READY garbage (e.g. a window whose reads
return a fixed pattern with bit 3 set, bit 2 clear) — same unbounded-spin
shape, later in the same function.

## 4. Empirical runs (mireo QEMU, 60 s timeout each)

Setup (all on mireo, nothing written to the repo): decompiled mireo
`/tmp/virt2.dtb` (sha256 `ef6fdf927e40…69ba`, Appendix),
`stdout-path="/pl011@9000000"`, `pl011@9000000 { compatible="arm,pl011",
"arm,primecell"; reg=<0x9000000 0x1000>; }`) with `dtc` (nix), applied
single-variable edits in `/tmp/a10/`, booted
`~/taimen-c3/bsd.taimen` (15,854,296 B, sha256 `8975d828…23db` — the C.7
binary) through the harness shim (`TEST_HARNESS=1` build, sha256
`e15335df…4784`; see provenance note below):

```sh
ssh mireo 'cd ~/taimen-c3/repo && QEMU_HARNESS_TIMEOUT=60 \
  bash tools/qemu_harness.sh boot/shim.elf /tmp/a10/a10X.dtb \
  ~/taimen-c3/bsd.taimen /tmp/a10/runX.log'
```

Variants (DTB sha256 in Appendix):

| var | edit vs virt2.dtb | stdout-path |
|---|---|---|
| A | `pl011@9000000` compatible gains `"qcom,msm-uartdm-v1.4"` (both-compat node) | `/pl011@9000000` (unchanged) |
| B | **new** root node `uartdm@9000000 { compatible="qcom,msm-uartdm-v1.4"; reg=<0x9000000 0x1000>; }` (same PA as PL011) | unchanged (PL011) |
| C | as B, plus `status="disabled"` on the new node | unchanged (PL011) |
| D | new node `uartdm@c1b0000` (taimen PA, nothing on QEMU there), `compatible="qcom,msm-uartdm-v1.4","qcom,msm-uartdm"` | **`/uartdm@c1b0000`** |

Results (harness rc=0 in all runs; QEMU killed by the 60 s timeout, rc=124,
in all runs — expected: even a successful boot sits at the `root device:`
prompt):

- **A — hang, exactly as predicted.** Log is 782 B, shim lines only,
  ending `shim: jumping to kernel`; **zero kernel bytes** (no
  `Copyright`). Mechanism: slot-7 `pluart_init_cons` claims the node,
  slot-9 `qcuartdm_init_cons` steals `cn_tab` (§1.2), first post-consinit
  `cnputc` dies in loop 1 (§3). Autoconf is never reached, so no
  `qcuartdm0` attach line can appear. Log sha256 `989739b7…877`.
- **B — attach-only works, boot completes.** Kernel log reaches
  `root device:`; one new line vs baseline:
  `qcuartdm0 at mainbus0` (no colon — §1.1), immediately after
  `pluart0: console`. PL011 remains console; the UARTDM-matching node at
  the same PA attaches without a single register access (§1.1). 3839 B,
  sha256 `546ce75c…950`. (`dtc` warns `unique_unit_address` for the
  duplicate PA — expected, harmless.)
- **C — disabled = invisible.** Diff vs run B is exactly two lines: shim
  `FDT totalsize` and the missing `qcuartdm0 at mainbus0`. No
  `"uartdm@9000000" at mainbus0 not configured` line either (§2 mainbus
  print QUIET). Kernel portion is byte-identical to the C.7 baseline log
  (3816 B; sha256 `23b59635…7e3`).
- **D — hang on unmapped window.** Log is again 782 B shim-only (sha256
  `50a4cc34…24d`): stdout at the taimen PA `0xc1b0000` on QEMU `virt`
  hangs at the first `cnputc` identically to A. So on this machine reads
  of the unassigned window do **not** present as all-ones (which would
  have let cnputc "succeed" into the void and boot silently); they
  behave as zero/unready for the SR/ISR bits — or fault in a way that is
  serially indistinguishable from the loop-1 spin. (Discriminating
  zero-read vs abort would need QEMU `-d guest_errors`; not run — the
  hang itself is the deliverable-grade fact.)

Provenance note: mireo's `boot/shim.elf` was rebuilt by a concurrent
session between runs C and D (sha `e15335df…` → non-harness `8fba8781…`,
which dies with `shim: null dtb_pa` under the harness). Run D was
therefore executed with a harness shim rebuilt in isolation at
`/tmp/a10/build-boot`, byte-identical (same sha256 `e15335df…`) to the
shim used for runs A–C. All four logs are from the same shim + same
`bsd.taimen`; only the DTB varied.

What was **not** tested: a real UARTDM window (QEMU has no MSM UARTDM
model), `cngetc` spin (no DDB input sent), and the
disabled-stdout-node combination (§2/§5 F5 — analyzable statically:
`fdt_find_cons` has no status check, so it must behave like A/D early,
minus any attach attempt).

## 5. Expected dmesg on real taimen (merged DTB)

Runtime DTB = base + DTBO idx12 + ABL patches (`taimen-dtb.md` §7). The
UARTDM-relevant merged state:

- `/soc/serial@0c1b0000` (BLSP2 UART1): `qcom,msm-uartdm-v1.4` +
  `qcom,msm-uartdm`, reg `0xc1b0000/0x1000`, DTBO frag 106 flips
  `status disabled→ok` and adds `uart_console_active` pinctrl.
  `/chosen/stdout-path="serial0"` → `/aliases/serial0` →
  `/soc/serial@0c1b0000`. → slot-9 claim succeeds on the first probe,
  full serial output from consinit onward (assuming ABL left the UART
  clock/pins running, as stock Android boot does — the driver's standing
  assumption, `qcuartdm.c:37-45`).
- `/soc/serial@0c16f000` (Easel `esl_console`, added by DTBO frag 66):
  UARTDM-compatible, reg `0xc16f000/0x1000`, **no status prop → enabled**,
  `/aliases/serial1`. Not the stdout target → attach-only.
- `/soc/serial@0c170000`: UARTDM, `status="disabled"` (base, untouched by
  DTBO) → skipped silently by simplebus (§2). The HS nodes
  (`qcom,msm-hsuart-v14`) at overlapping addresses stay `disabled` too,
  and have no driver in the TAIMEN config regardless.

Expected autoconf lines (under `simplebus0`, since `/soc` is the parent):

```
qcuartdm0 at simplebus0: console
qcuartdm1 at simplebus0
```

exactly one of them `: console`-suffixed, the other bare (no colon). Unit
assignment follows merged-DTB child order under `/soc`, which host-side
analysis does not pin down (base order vs overlay-appended
`serial@0c16f000`): the console unit is *likely* `qcuartdm0`, but tests
must key on the `: console` suffix, not the unit number. The non-console
unit maps its window and is otherwise untouched (§1.1) — in v0 it is dead
weight, consuming a unit number only.

Divergent case — **base DTB without DTBO** (or ABL failing to apply
frag 106): `serial@0c1b0000` stays `disabled`, so simplebus skips attach,
but `fdt_find_cons` still claims the early console (§2). Expected
symptom: a complete serial boot log with **no qcuartdm line at all**.
That is correct behaviour for this driver, not a missed attach — test
plans must not require the attach line when the console is live (cf.
`early-console.md` §4.4 mode 6).

## 6. Failure modes

| # | trigger | symptom on the wire | site |
|---|---|---|---|
| F1 | stdout→UARTDM-compat node over PL011/garbage window (run A/D) | shim/bootloader output, then silence forever; no panic text possible | `qcuartdm.c:193` (loop 1); cn_tab steal :255 |
| F2 | stdout→UARTDM node, real window, dead clock (ABL gating) | frozen partial line at first char — indistinguishable from F1 externally | loops :193/:213/:216 |
| F3 | multi-compat stdout node (`arm,pl011` + `qcom,msm-uartdm-v1.4`) | pluart claims, qcuartdm steals, F1 hang (run A) | sweep order `machdep.c:213-215`, overwrite `qcuartdm.c:255` |
| F4 | `stdout-path`/alias repointed to a *different* UARTDM (e.g. `serial1`→Easel `@0c16f000`) | console on wrong pins: your serial tap stays dark (looks like silent boot), or F1/F2 hang if that block is clockless | `machdep.c:160-178` alias resolution |
| F5 | stdout UARTDM node `status="disabled"` treated as "safely off" | early console still claims it: works-with-no-attach-line on real HW, F1 hang on garbage window | `machdep.c:178` (no status check) vs `simplebus.c:194` |
| F6 | reg window `< 0x74` on stdout node | silent: no console claim, no hang; falls through to next backend / NULL → msgbuf-only boot | `qcuartdm.c:245-246,282-283` |
| F7 | no `reg` / window too small on non-console node | visible `: no registers` / `: register window too small`, boot continues | `qcuartdm.c:304-311` |
| F8 | DDB input on dead-clock/garbage console | hang in `cngetc` RX spin (no output needed) | `qcuartdm.c:228-229` |

F1/F2 are the operationally important ones: they are **hangs, not silent
boots** — the wire shows bootloader output and then nothing, with the
kernel spinning in polled TX. Do not debug them as crashes; there is no
panic path (the panic would have to print through the same broken
`cnputc`).

## 7. Safe-test recommendations

For any QEMU-side regression testing of this driver:

1. **Attach-path tests must keep stdout on PL011.** Add the UARTDM node as
   a *non-stdout* node (run B pattern): proves match/attach/printing with
   zero hang risk, because non-console attach performs no register
   accesses (§1.1). Prefer a distinct PA nothing else claims (run B
   reused the PL011 PA and worked, but shared-PA is needless confusion).
2. **`status="disabled"` is a valid negative control only for non-stdout
   nodes** (run C pattern: expect zero qcuartdm lines and a kernel log
   byte-identical to baseline modulo the shim totalsize line). Never use
   it on the stdout node expecting safety — §2/F5: the early claim
   ignores status.
3. **Hang tests are dedicated, short, and labelled as such.** Runs A/D
   prove the cnputc spin; in CI use a ~15 s timeout (the first
   post-consinit printf is immediate, so banner absence by then is
   conclusive) and assert: log ends at `shim: jumping to kernel`, no
   `Copyright`, no `qcuartdm` line. Never let a hang variant share a
   config with tests that need a full boot (60 s).
4. **Never construct multi-compatible UART nodes** (`arm,pl011` +
   `qcom,msm-uartdm-*` on one node): the result is deterministic
   console-steal-then-hang (F3), testing nothing about either driver.
5. Assertions that are stable across DT orderings: count of
   `qcuartdm` lines (0 baseline / 1 attach-only), presence of
   `: console` suffix, presence of `root device:` (boot completed).
   Unit numbers are not stable (§5).
6. On real hardware, before first boot capture the shim-passed DTB and
   verify the *resolved* stdout target is `/soc/serial@0c1b0000`
   specifically (path + compatible + merged status `ok`), not merely
   "a UARTDM node" (F4). If the console is live but no attach line
   appears, check DTBO application (`disabled` divergence, §5) before
   suspecting the driver.

Suggested driver hardening (for lead; not implemented — this task owns
only this file): (a) bound the three `cnputc` spins and the `cngetc`
spin with a counter that drops the character/returns on expiry — this
converts F1/F2/F8 from hangs into (visible) garbled-but-booting
consoles; (b) make `qcuartdmcnattach` refuse to overwrite a foreign
`cn_tab` (`EBUSY` if `cn_tab != NULL && cn_tab != &qcuartdm_cons`,
cf. `early-console.md` §4.1) — this alone turns run A from a hang into a
normal PL011 boot with an attach-only qcuartdm line.

## Appendix — fingerprints and reproduction

- Kernel: mireo `~/taimen-c3/bsd.taimen` sha256
  `8975d828fd763e22f729d41b2262a40a4c03259338ca37b9fe64e75c270123db`
  (matches C.7 docs).
- Shim (TEST_HARNESS=1): sha256
  `e15335dfe46fa51edd491fbcb6f3bc106783cf9abc9d87d97b1718a0c2684784`.
- Base DTB: mireo `/tmp/virt2.dtb` sha256
  `ef6fdf927e40d74cac85e595e53a6c9cf52c8873d34a29a13a9e25c8debf69ba`.
- Variant DTBs (mireo `/tmp/a10/`, sha256): A
  `938b1290b04335b556e30e2803f597b5aa57134cdd1df182ce85f552c330d241`,
  B `eb44f56adb3cf43884286d759bae2e9170c1b726dbc8608c4726f5a0b88b4120`,
  C `dd411e83698ea98b3c2eaba9d1cbb88922091ba36e990751680efd8bbbeea0f1`,
  D `0e9d1e2bbfd44495f7deebfda4fa8416c0e6347384bce56aea5aa81188b52c7b`
  (sizes 7885/7949/7980/7965 B).
- Logs (mireo `/tmp/a10/run{A,B,C,D}.log`, sha256): A
  `989739b723d359e6014e6818b8f8498b72aa1754bd4e76e9d6d02f5d2443f877`
  (782 B), B
  `546ce75c0c73b395f737677d710afd17b83ff1ebc5970bca68891b5fdbb39550`
  (3839 B), C
  `23b59635e05ff530d7eacb7d5d82484b03b5bf5088be656a2bc463f50187e3b8`
  (3816 B), D
  `50a4cc3465f4b6522c8188b10552d31817d5e9e9f310bd1c2c893ff625dff324`
  (782 B). No blobs or logs were copied into the repo.
- Variant edits (python, on the `dtc`-decompiled virt2.dts): A replaces
  the pl011 compatible string; B/C insert a `uartdm@9000000` node after
  it (C adds `status="disabled"`); D inserts `uartdm@c1b0000` and
  rewrites `/chosen/stdout-path`. Recompile each with
  `dtc -I dts -O dtb`; expected dtc output is only the pre-existing
  clocks/gpios warnings (plus `unique_unit_address` for B/C).
- Run B key lines (verbatim): `pluart0 at mainbus0: rev 1, 16 byte fifo`,
  `pluart0: console`, `qcuartdm0 at mainbus0`, … `root device:`.
  Run C is identical minus the qcuartdm line.
