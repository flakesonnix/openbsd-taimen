# C.9 documentation draft 2 — `docs/boot-shim.md` C.9 section (paste-ready)

Status: **DRAFT, read-only research output.** Owns only this file; no edits
to `docs/` made. Base tree: HEAD `3fa0308` (Phase C.8) + uncommitted C.9
working tree at verification time (2026-12-20 ~04:10 CET):

- modified: `kernel/qcuartdm.c` + `kernel/qcuartdm.h` (tty wedge),
  `kernel/TAIMEN` + `kernel/TAIMENRD` (+2 lines each, see §0),
  `patches/0001-qcuartdm-driver.patch` (regenerated, `DV_TTY` wedge)
- untracked-new: `kernel/qc8998gcc.c`, `kernel/qc8998tlmm.c`,
  `patches/0002-qcgcc8998.patch`, `patches/0003-qctlmm8998.patch`
  (patch *filenames* still use the old `qcgcc8998`/`qctlmm8998`
  spellings; embedded driver names are the new `qc8998gcc`/
  `qc8998tlmm` — lead may rename files or note the trap)
- a parallel `kernel/qcapcs8998.c` (APCS mailbox) appeared during this
  review; it is **not** C.9 scope and has no patch — ignored below.

**Do not paste §1 until every `[FILL FROM LEAD]` placeholder is resolved**
from a real VM build (see §5 checklist). Code-on-disk ≠ built ≠ booted:
no C.9 kernel artifact, build log, or QEMU log exists in the repo yet
(`kernel/` holds only `.c` sources + configs; latest fixture logs are
C.8, 2026-12-19/20 03:32–03:34). Patch preambles asserting VM
verification (`patches/0001…:62-64` "VM-build-verified at C.9
integration") are anticipatory and must not be cited as evidence in the
pasted text until the lead build actually lands.

## 0. Disk snapshot (verified during this draft)

| Artifact | Lines | SHA-256 (full) | Identity |
|---|---|---|---|
| `kernel/qc8998gcc.c` | 381 | `9aa6e434dd522580642f38f91e344f203238cf488c7a8d0ebdfca1b31b3dba72` | cfdriver `qc8998gcc` (`DV_DULL`, `:192-193`), cfattach `qc8998gcc_ca` (no `with`), match `qcom,gcc-msm8998` \| `qcom,gcc-8998-v2` (`:242-243`) |
| `kernel/qc8998tlmm.c` | 609 | `ac28f4d5c82106202d227f606a7688eaeb6005ad56d0728a40f9bde8298ca945` | cfdriver `qc8998tlmm` (`DV_DULL`, `:235-236`), cfattach `qc8998tlmm_fdt_ca` (needs `with qc8998tlmm_fdt`), match `qcom,msm8998-pinctrl` only (`:317`) |
| `kernel/qcuartdm.c` | 1221 | `b1924636765d38b362a8e77a4ab73a4f934e2d3dabc38e9081e5409589c30f8f` | cfdriver `qcuartdm` **`DV_TTY`** (`:257-258`), `cdevsw` `cdev_tty_init(3, qcuartdm)` (`:245`) |
| `kernel/TAIMEN` | 154 | `3ee93e87…` (modified, uncommitted) | lines 122–123 now `qc8998gcc* at fdt? early 1` / `qc8998tlmm* at fdt? early 1` before `qcuartdm*` (`:124`) |
| `kernel/TAIMENRD` | 171 | `02882c35…` (modified, uncommitted) | same two lines at `:139-140`, before `qcuartdm*` (`:141`) |
| `patches/0001-qcuartdm-driver.patch` | — | `03de1539…` (regenerated) | embedded `qcuartdm_fdt.c` **byte-identical** to `kernel/qcuartdm.c` (extracted `+` lines, `cmp` clean); preamble C.9 UPDATE `:58-64` |
| `patches/0002-qcgcc8998.patch` | — | `59fd74ef…` | embedded `sys/dev/fdt/qc8998gcc.c` (381 lines) **byte-identical** to `kernel/qc8998gcc.c`, incl. `qc8998gcc_xlate()`; GENERIC hunk `qc8998gcc* at fdt?` (plain, no `early 1`) |
| `patches/0003-qctlmm8998.patch` | — | `5e9e91f4…` | embedded `sys/dev/fdt/qc8998tlmm.c` (609 lines) **byte-identical** to `kernel/qc8998tlmm.c`; GENERIC hunk context already carries `qc8998gcc*` (sequenced after 0002), adds plain `qc8998tlmm* at fdt?` |

Method: full reads of all three drivers + `research/c9-hw-data.md`,
`research/c9-config-audit.md`, `research/c9-review.md`,
`research/uartdm-tty-test.md` (plan), `research/c8-docs-draft.md`
(format); `git status`/`git diff` (TAIMEN{,RD} diff = exactly the two
config lines each); patch-embedded extraction + `cmp` (all three
identical — the c9-review H2 stale-0001 finding is **closed** on disk;
H3 sequencing is closed in the hunks, preambles still say
`git apply --check` which held standalone — apply order in 0001 C.9
UPDATE is `0001 -> 0002 -> 0003`).

Remaining name drift (preamble-only, hunks correct): 0002 preamble
still says `kernel/qcgcc8998.c`, SHA `c47ef6ed…`, `device qcgcc8998`
(`patches/0002…:16-44`); 0003 preamble still says `kernel/qctlmm8998.c`,
SHA `90614236…`, `qctlmm8998_fdt` forms (`patches/0003…:9-50`). Fix
preambles in the same lead commit as the VM build; do not quote them
in `boot-shim.md`. Config-vs-patch `early 1` divergence stands:
repo TAIMEN{,RD} use `early 1` (accepted per
`research/c9-config-audit.md` §1.3 recommendation), patch GENERIC
hunks are plain — both builds must still succeed; record the choice.

Placeholders used in §1:

- `[FILL FROM LEAD: TAIMEN bsd size/SHA256]` / `[FILL FROM LEAD:
  TAIMENRD size/SHA256]` — VM-built artifact sizes + full SHA-256.
- `[FILL FROM LEAD: build provenance]` — VM tree state (patches
  0001→0002→0003 applied how: `patch -p1` vs `git apply`), `config
  TAIMEN{,RD}` + `make` result, `.o` files present
  (`qcuartdm_fdt.o`, `qc8998gcc.o`, `qc8998tlmm.o`).
- `[FILL FROM LEAD: QEMU result]` — skip-clean log path + markers
  (expected: PL011 console, zero `qc8998gcc`/`qc8998tlmm`/`qcuartdm`
  lines or clean-skip lines on `virt`; full regression rerun result).
- `[FILL FROM LEAD: host tests]` — `python3 -m unittest discover -s
  tests` count after C.9 (was 33 at C.8).

---

## 1. Paste into `docs/boot-shim.md` — new "Phase C.9" section

Insertion point: immediately after the C.8 section ends
(`docs/boot-shim.md:219`, "…`research/uartdm-attach-test.md`: … GCC
clocks/TLMM (C.9).") and before `## Phase C.3 implementation status`
(`:221`). This keeps C.4→C.9 chronological with the C.3 appendix last.

<!-- PASTE BLOCK START -->

## Phase C.9 — GCC + TLMM drivers + UARTDM tty wedge (code landed, VM build pending)

Three drivers land together (all on disk, patches regenerated;
VM build/QEMU evidence in this section's fill-ins):

- **GCC (`kernel/qc8998gcc.c`, 381 lines)** — MSM8998 clock
  controller, enable-only v0, modelled on upstream X1E `qcgcc.c`
  but a distinct cfdriver (`qc8998gcc`, `DV_DULL`) matching
  `qcom,gcc-msm8998` or `qcom,gcc-8998-v2` (the shipped taimen
  spelling), `#clock-cells=<1>`, register window `0x100000`
  size ≥ `0x52008`. Real branch enable for 8 IDs only: the six
  gated BLSP UART clocks (51/52/53 BLSP1, 68/69/70 BLSP2,
  `enable==halt` regs `0x1a004…0x2b004` BIT(0)) and the two
  voted BLSP AHB clocks (37/54, reg `0x52004` bits 17/15),
  with a provider-side refcount (ofw_clock has none). Every
  other ID <190 is dummy-enabled (silent no-op, freq 0) —
  firmware left system clocks running and several are
  `protected`, so programming unknown branches could lock the
  SoC. UART frequencies (12 SRC+gated IDs): requested rate
  **cached, not programmed** (no RCG/PLL writes in v0; cached
  non-XO rate is a promise hardware may not keep), else the
  XO rate (input `xo` if resolvable, else 19.2 MHz default —
  taimen's GCC node carries no `clocks` prop, so the default
  always wins on taimen). No resets, GDSCs, or parent
  selection (`cd_set_parent` NULL).
- **Clock-ID translation decision (taimen hashed IDs):** stock
  taimen DT does not use upstream `qcom,gcc-msm8998.h` numbering
  (IDs 0..189) — console UART `clocks` cells are downstream
  magic values (`research/c9-hw-data.md` §3/§5). The driver
  therefore translates exactly the four v0-relevant hashed IDs
  to upstream branch IDs in `get/set_frequency` and `enable`
  (`qc8998gcc_xlate()`, `kernel/qc8998gcc.c:204-214`): BLSP2
  UART1 core `0x1e1965a3`→68, iface `0x8f283c1d`→54 (BLSP2
  AHB), BLSP1 UART3 core `0xc3298bd7`→53, iface `0x8caa5b4f`→37
  (BLSP1 AHB); **every other ID passes through unchanged**.
  Rationale: v0's only real consumers are the console UART
  (BLSP2 UART1) and (prepared, no driver yet) the BT UART
  (BLSP1 UART3, an HSUART node — different compatible, not
  UARTDM); the remaining ~338 GCC clock pairs (166 nodes)
  stay dummy/freq-0 until stage-2 per-clock branch data
  replaces the dummies. IDs ≥190 return freq 0 / `EINVAL` /
  no-op (bounds-checked, never a wild write).
- **TLMM (`kernel/qc8998tlmm.c`, 609 lines)** — MSM8998 pin
  controller at `pinctrl@03400000` (`qcom,msm8998-pinctrl`
  only), 150 GPIOs from the Linux pin table (DT carries no
  `ngpio`; reg size `0xc00000` spans three sparse windows
  WEST `0x100000` / NORTH `0x500000` / EAST `0x900000`, stride
  `0x1000` — the qcgpio stride-from-0 layout would be wrong
  here). `gpio_controller` direction-only (`oe` bit;
  `GPIO_ACTIVE_LOW` as in `qcgpio_fdt.c`) plus a minimal
  `pinctrl_register()` provider: `function="gpio"` (mux 0,
  any pin) and `function="blsp_uart8_a"` (mux 2, pins 4–7
  only — the taimen `uart_console_active` state, gpio4/gpio5,
  drive-strength ⟨2⟩, bias-disable), drive-strength even
  2..16 → `mA/2-1`, pull none/down/keeper/up → 0/1/2/3.
  Anything else is logged/rejected before that group touches
  hardware. GPIO interrupts are an explicit ENOTSUP stub
  (`gc_intr_establish` → NULL); no interrupt-controller
  registered; SDC2/UFS shared-register pins 150–153 untouched.
- **UARTDM tty wedge (`kernel/qcuartdm.c`, now 1221 lines)** —
  the C.6 polled console gains a normal `tty(4)` path:
  cfdriver `DV_DULL`→`DV_TTY`, `cdevsw` via `cdev_tty_init`,
  open/close/read/write/ioctl/start/param/stop, hard IRQ
  (DT index 0, `IPL_TTY`) + soft interrupt delivery,
  `cn_dev` filled from the driver's own major at attach so
  `/dev/console` runs the wedge. Early polled console is
  unchanged and independent (separate mapping/`cnputc`); a
  `POLLED FALLBACK` drains TX synchronously when no interrupt
  could be established (marked for removal once TXLEV is
  HW-verified). PIO only: 1-char DM transfers (`NCF_TX`=1 +
  `TF`), `TFWR=0`/`RFWR=1`, stale-RX rearm; no DMA/BAM, no
  modem pins (carrier always asserted). **Baud gate:** no
  GCC rate is consulted (`QCUARTDM_SRC_FREQ` 19.2 MHz
  hardcoded) — 115200 runs on the firmware CSR/IPR
  (special-cased), table hits program CSR/IPR, everything
  else is `EINVAL`. Attach calls `pinctrl_byname("default")`
  best-effort but **not** `clock_enable*` — correct only via
  firmware-left-on clocks/pins (see HW gates).

Integration: `kernel/TAIMEN`/`TAIMENRD` gain
`qc8998gcc* at fdt? early 1` + `qc8998tlmm* at fdt? early 1`
before `qcuartdm*` (both files, sync-checked); patches
`0001` (regenerated `DV_TTY` driver) → `0002` (GCC) → `0003`
(TLMM) apply in order to pristine OpenBSD 8.0 (embedded
driver files byte-identical to `kernel/` copies —
`cmp`-verified host-side [FILL FROM LEAD: re-verify in VM]).
VM build: [FILL FROM LEAD: build provenance — e.g. "TAIMEN
`bsd` NNN B, SHA256 `…`, built in the OpenBSD 8.0 VM on mireo
from repo `kernel/TAIMEN` + `kernel/qc8998gcc.c` +
`kernel/qc8998tlmm.c` + `kernel/qcuartdm.c`; `TAIMENRD`
likewise NNN B, SHA256 `…` (rdsetroot size gate PASS)";
if the build has not happened, replace this bullet with
"**PENDING lead VM build** — no tree-build evidence yet
(host syntax-compile vs 8.0 headers rc=0 only, per
`research/c9-review.md` §5)"]. QEMU: [FILL FROM LEAD: QEMU
result — expected skip-clean on `virt` (no GCC/TLMM/UARTDM
nodes; PL011 console), log `tests/fixtures/…`; host tests
[FILL FROM LEAD: host tests]]. QEMU `virt` has no MSM
UARTDM/GCC/TLMM model, so **no C.9 driver is exercised by
QEMU** — skip-clean is the only QEMU-provable property;
tty function remains hardware-gated (plan:
`research/uartdm-tty-test.md`).

**Remaining hardware gates (unchanged in kind by C.9 code):**
ABL probe (load/DTB PAs, entry EL, codec P1/P2/P0); firmware
handoff state (GCC core/iface clocks enabled at what rate,
gpio4/gpio5 mux actually programmed — DT prescribes, ABL
state UNKNOWN); UARTDM first-light semantics at 115200
(`TFWR=0` TXLEV-at-empty, RX packing/stale behaviour,
unbounded TX spins in console + tty `start()` at `spltty`
if the firmware-clock assumption fails); GCC stage 2
(RCG programming for non-115200 bauds, per-clock branch
data replacing dummies, BCR/GDSC); TLMM stage 2 (full
function/group tables, GPIO interrupts + summary IRQ,
attach-order: late/absent provider keeps ABL pin state);
unlock decision before any device contact beyond read-only
diagnostics. Review tracker: `research/c9-review.md`
(H1 clock-ID reachability closed by the translation above;
H2/H3/H4 closed on disk; H5 tty-spin + M1/M2/M3 carried as
HW gates). Hardware data: `research/c9-hw-data.md`. Config
audit: `research/c9-config-audit.md`.

<!-- PASTE BLOCK END -->

---

## 2. Stale lines in current `docs/boot-shim.md` needing fixes

Severity: **FIX-IN-C.9** = must fix/annotate in the C.9 docs commit;
**ANNOTATE** = point-in-time text, add a superseded-by cross-ref
rather than rewriting history; **TIDY** = separate commit OK.
Line numbers are the current 252-line file (HEAD `3fa0308`).

1. **FIX-IN-C.9 — C.7 installer sentence (headline).** `:182-184`:
   "…(no embedded rd image yet; installer prompt requires stock
   `bsd.rd` as in C.4)." **Superseded by C.8** (`:198-215`: own
   TAIMENRD reaches the installer through the shim, EL1+EL2+
   interactive). Minimal fix: append "(superseded by C.8 below:
   own TAIMENRD reaches the installer prompt)" to the C.7
   sentence; do not delete the C.7 terminal-state claim itself
   (generic-root TAIMEN prompting `root device:` remains true
   for that config). Related: roadmap C.7 bullet carries the
   same sentence — out of scope here, track with it.
2. **FIX-IN-C.9 — C.6 "Not yet done" triple.** `:174-176`:
   "Not yet done: TAIMEN bsd boot-tested on QEMU virt … or
   taimen …; tty wedge for UARTDM; GCC/TLMM clocks (UART clock
   still assumed firmware-on)." All three limbs moved: boot
   done C.7 (`:178-188`), tty wedge **code** done C.9 (HW
   untested), GCC/TLMM **code** done C.9 (UART clock still
   firmware-assumed — `qcuartdm` calls no `clock_enable`).
   Annotate: "(boot/QEMU: done C.7; tty wedge + GCC/TLMM:
   code in C.9, HW-gated)". Also note C.6 artifact SHA
   (`dae0ca5e…`, `:162-163`) ≠ C.7 artifact SHA (`8975d828…`,
   `:180`) — distinct historical builds, both correctly
   recorded; do not "reconcile" them.
3. **FIX-IN-C.9 — C.8 still-open sentence.** `:216-219`:
   "UARTDM on real hardware (attach-tested only against fake
   nodes …), GCC clocks/TLMM (C.9)." Update to: tty wedge
   code landed C.9 but remains fake-node/QEMU-negative only
   (`research/uartdm-attach-test.md`, `research/uartdm-tty-test.md`
   tiers 2–3); GCC/TLMM code landed C.9, HW gates unchanged.
   The sentence is otherwise the correct C.8 snapshot.
4. **ANNOTATE — C.5 UARTDM compile claim.** `:149-151`:
   "`kernel/qcuartdm.c`, console-only v0 … NOT yet compiled
   against a real OpenBSD tree". Superseded directly by C.6
   (`:160-172`, VM-linked TAIMEN). Add "(compiled/linked in
   C.6 below)" — leave the C.5 point-in-time claim intact.
5. **ANNOTATE — C.4 remaining-for-device list.** `:120-122`:
   "Image-header wrapper + codec probe, DTB copy-to-scratch +
   `stdout-path` patch, kernel-side `msm-uartdm` console
   driver, ABL PAs." Wrapper+builder landed C.5 (`:136-141`);
   DTB copy + `stdout-path` patch landed **VA-tagged mode
   only** (`boot/shim_main.c:386-412`: scratch copy, patch in
   copy; physical mode still patches bootargs in place,
   `:311-322` — lead to confirm wording); console driver
   landed C.6/C.9 as `qcuartdm`. Only ABL PAs + codec
   acceptance remain fully open as written.
6. **ANNOTATE — C.3 tail "Known gaps" (file end).** `:246-252`
   items (1) Image-header wrapper — done C.5; (3) DTB copy +
   `stdout-path` + "`msm-uartdm` driver needed" — see #5;
   (5) "`bsd.rd` payload build" — done host-side C.8
   (device acceptance still probe-gated). Items (2) codec
   choice and (4) ABL state remain correct. This section sits
   **after** C.8 (`:221` header) — annotate in place; moving
   it above C.4 is a TIDY reorder, not C.9 scope.
7. **TIDY — Title/design-spec framing.** `:1` "design spec
   (Phase E, not yet implemented)" — shim implemented since
   C.3 (`:221` ff.). `:82` "header cloned from stock (likely
   v1)" contradicts verified v0 (`:24`, `:50`). `:75-79`
   responsibilities list reads as implemented fact (DTB-copy
   `stdout-path` patch, `/memory` verbatim) — implemented
   split is VA-copy vs physical-in-place (see #5). `:99-100`
   Non-goals "later in-kernel `msm-uartdm` driver" — exists
   as `qcuartdm` since C.6. Fix in a separate tidy commit;
   C.9 paste must not silently rewrite C.2/C.3 history.
8. **TIDY — Image-layout sentence.** `:82-85` "ramdisk=`bsd.rd`
   ELF (raw preferred; stock arm64 `bsd.rd` raw 18.93 MiB fits
   …)" — now measured exactly: TAIMENRD raw 15,854,272 B
   (`:204-206`). One-line update optional in C.9 commit.
9. **Still correct — do not "fix":** `:155-156` C.5 HW-gate
   list (ABL PAs, entry EL, codec, UARTDM clock state) remains
   true in kind after C.9 (GCC driver exists but handoff
   state still UNKNOWN); `:196-219` C.8 build/boot claims
   (TAIMENRD artifact `d7e82520…`, EL1/EL2/interactive logs)
   are the current baseline C.9 builds on.

Adjacent stale text **outside** `boot-shim.md` (lead-owned,
note in C.9 commit body, not paste targets here):
`kernel/TAIMEN:24,29,32-33` + `TAIMENRD:36,41,44-45`
comments still say "qcuartdm is v0 polled early console only
(no tty/IRQ/DMA yet)" / "never touches baud dividers" —
false post-wedge (IRQ tty exists; baud claim needs rewording
to the 115200-firmware-CSR special case); `kernel/qcuartdm.c:1096-1105`
attach comment says "no MSM8998 TLMM driver yet" while
calling `pinctrl_byname()` — drivers now exist, `clock_enable`
still deliberately uncalled; `patches/0002`/`0003` preambles
old names/SHAs (§0). None of these block the §1 paste once
VM placeholders are filled, but all four should land in the
same lead commit for a bisectable diff.

## 3. Lead fill-in checklist (before paste, §5 of draft = this list)

- [ ] VM: apply 0001→0002→0003 to pristine 8.0 (record
      `patch -p1` vs `git apply -p1` actually used; hunks are
      sequenced, standalone-only `git apply --check` claims in
      0002/0003 preambles are stale); `cmp` tree files vs
      `kernel/qc8998gcc.c` / `qc8998tlmm.c` / `qcuartdm.c`.
- [ ] `config TAIMEN` + `config TAIMENRD` exit 0; active-line
      diff TAIMEN↔TAIMENRD shows only the `config` line
      (`research/c9-config-audit.md` §5.3); `qc8998gcc.o` /
      `qc8998tlmm.o` / `qcuartdm_fdt.o` in compile dirs;
      TAIMENRD `rdsetroot` size gate.
- [ ] Artifact size + full SHA-256 for both `bsd`/`bsd.rd`;
      replace both placeholders in §1 (or use the PENDING
      fallback wording verbatim — never paste half-filled).
- [ ] QEMU `virt` boot of both new kernels (skip-clean:
      PL011 console, no GCC/TLMM/UARTDM lines expected);
      save fixture log(s); rerun `tests/run_qemu_regression.sh`
      in full; record host-test count.
- [ ] Fix patch 0002/0003 preambles (new names/SHAs) + TAIMEN
      header comments + `qcuartdm.c:1096-1105` attach comment
      in the same commit (§2 adjacent list); decide patch
      *filenames* (`0002-qcgcc8998.patch` vs rename to
      `0002-qc8998gcc.patch`) and keep `docs/` references
      consistent either way.
- [ ] Apply §2 fixes #1–#3 (C.7/C.6/C.8 annotations) in the
      same docs commit as the §1 paste; leave #7/#8 for tidy.

Open items C.9 does **not** close (keep explicit in pasted
text): ABL probe (P1/P2/P0, PAs, EL), firmware clock/pin
handoff state, UARTDM tty on hardware (TXLEV/RX packing/
spins/baud), GCC RCG programming + resets/GDSC, TLMM
interrupts + full tables, unlock decision. C.9 QEMU
skip-clean ≠ device boot; VM-linked ≠ HW-tested.
