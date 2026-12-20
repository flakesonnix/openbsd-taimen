# C.10 Hardware Preflight — summary

Status date: 2026-12-20. Scope: host/QEMU only. **The Pixel was not
touched in C.10** (no adb/fastboot/reboot/unlock). Recommendation:
**NO-GO for unlock yet** — see `docs/unlock-decision.md` and blockers
below. PR #1 (`c9-qualcomm-drivers`) is **not merged** by this phase;
C.10 fixes are committed on that branch for review.

## What is proven (host-side)

| Claim | Evidence |
|---|---|
| Shim boots stock + own kernels (EL1/EL2) | `tests/fixtures/obsd-qemu-*.log`, `taimenrd-*-boot.log` |
| TAIMENRD builds in OpenBSD 8.0 VM | artifact `bsd.rd.taimen` 15,858,036 B, sha256 `5280a30f…7391` (C.10 build); C.9 `48afe99a…` kept as backup |
| Patches 0001–0005 apply sequentially on pristine 8.0 | `tools/verify_patches.sh` PASS (drivers byte-identical) |
| Host tests green | 104 tests OK (2 skipped: lz4-env inverses) |
| Effective DTB (base+DTBO12) | `research/c10-effective-dtb.md`, `research/c10-dtbo12.md`; merged check PASS (`tools/merge_taimen_dtb.sh`) |

## Driver audit outcome (source level, not HW)

- **qc8998gcc**: registers/RCG math verified vs Linux; hashed-ID
  translation confirmed correct incl. `0x1e1965a3`→**69**
  (BLSP2 UART2 apps clk — taimen console is DM1 = GCC UART2).
  HIGH residuals: ROOT_EN split-refcount for SRC-direct enables;
  GPLL0 assumed 600 MHz (firmware rate never read back).
  (`research/c10-gcc-audit.md`, `research/c10-linux-ref.md`)
- **qc8998tlmm**: 150-pin table exact vs Linux; `uart_console_active`
  trace exact; interrupts KPSS target=3 verified. MEDIUM: OE-before-
  OUT glitch window (console unaffected), attach-order dependency on
  `early 1` + GIC sibling order. (`research/c10-tlmm-audit.md`,
  `research/c10-gpio-irq.md`)
- **qcuartdm**: register map/sequences match Linux; tty wedge present
  on PR branch. BLOCKERS for HW console: no `clock_enable` call (GCC
  unwired — relies on firmware-left clocks), baud only via firmware
  CSR at 115200 (19.2 MHz assumption is **disproven** for the proven
  115200 handoff — source is one of 4 combos, see
  `research/c10-baud.md`), TFWR=0 TX completion unproven, RX packing
  `RF & 0xff` risk, bounded polls landed. (`research/c10-uartdm-audit.md`)

## Clock dependency (first console path)

`BLSP2 UART2 core (69 / hashed 0x1e1965a3) ← RCG SRC28 (0x2900c) ←
XO 19.2 MHz | GPLL0 600 MHz(assumed)` + `BLSP2 AHB vote 54/0x52004`.
`qcuartdm` never enables it today — works only while ABL left it on.
Full graph: `docs/msm8998-clock-dependencies.md`.

## Remaining blockers before unlock (GO criteria)

1. ABL probe sweep P0/P1/P2 (+P3 negative): codec acceptance, load
   PAs, DTB scratch PA, entry EL — all still **[UNKNOWN]**.
2. Backup checklist completed by owner (50 items, currently 0 ticked)
   and LineageOS-vs-stock discrepancy resolved.
3. Phase D read-only fastboot vars (needs reboot consent).
4. UARTDM clock wiring decision (call `clock_enable` in qcuartdm once
   GCC provider attaches first) + baud source readback plan (IPR/RCG
   registers at HW1).
5. Shim block placement vs merged reserved-memory (candidate-search
   placement recommended, `research/c10-shim-audit.md` F1).

## Regression matrix (C.10, mireo QEMU)

EL1 stock PASS · EL2 stock PASS · TAIMENRD-C10 EL1 PASS · EL2 PASS ·
interactive expect PASS (details in agent reports; logs under
`tests/fixtures/c10-*.log`). QEMU has no MSM8998 devices: driver
absence on virt is expected and proves only clean skipping.
