# C.8 roadmap / driver-matrix delta — DRAFT (not applied)

Status: **DRAFT, read-only research output.** Owns only this file.
Base: HEAD `6c59c01` (Phase C.7) + untracked C.8 work seen at draft
time (`kernel/TAIMENRD`, `tests/run_taimenrd_boot.sh`,
`tests/el2_taimenrd_run.sh`, `tests/taimenrd_expect.py`,
`tests/fixtures/taimenrd-layout.json`, sibling draft
`research/c8-docs-draft.md`). **No edits to `docs/`** — paste blocks
below are proposals for the lead's C.8 commit. Companion paste-ready
boot-shim/boot-process text lives in `research/c8-docs-draft.md`;
this file covers only the roadmap checklist, C.9 packages, and the
driver-matrix delta.

Placeholders (resolve before calling C.8 done):

- `[FILL FROM A5: …]` — TAIMENRD VM build (artifact, log, checks).
- `[FILL FROM A6: …]` — QEMU boot runs (EL1/EL2, skip check, regression).

---

## 1. C.8 completion checklist vs user DoD

DoD decomposition: (a) TAIMENRD builds, (b) shim+RD → installer in
QEMU, (c) EL1 **and** EL2, (d) qcuartdm skip/attach behaviour,
(e) regression green. "Baseline" = already-proven C.4–C.7 evidence
that C.8 must re-confirm with the **TAIMENRD** payload, not inherit.

| # | DoD item | Status at draft time | Evidence pointer (baseline → C.8 fill) |
|---|---|---|---|
| 1 | **TAIMENRD builds** (OpenBSD 8.0 VM, `qcuartdm` linked) | **CONFIG READY / BUILD PENDING** `[FILL FROM A5]` | Config differentiated: `config bsd root on rd0a swap on rd0b dump on rd0b` (`kernel/TAIMENRD:88`), `RAMDISK_HOOKS`/`MINIROOTSIZE=24576`/`pseudo-device rd 1` (`:71-72`, tail) retained. mr.fs graft is a VM step, not in the config file: `rdsetroot` per `distrib/arm64/ramdisk/Makefile` (`kernel/TAIMENRD:17-20,55-59`). Baseline TAIMEN (not TAIMENRD): `bsd` 15,854,296 B, SHA256 `8975d828…23db` (C.7 rebuild) — `docs/boot-shim.md:178-194`. **Fill:** `[FILL FROM A5: bsd.rd.taimen path/size/SHA256, build log, MINIROOTSIZE fit, config(8) clean]`. Do not reuse TAIMEN numbers. |
| 2 | **shim + RD → installer prompt in QEMU (EL1)** | **PENDING** `[FILL FROM A6]` | Baseline (stock `bsd.rd`, C.4): `OpenBSD 8.0 (RAMDISK)`, `root on rd0a`, `(I)nstall…` — `tests/fixtures/obsd-qemu-boot.log:82-87`, `docs/boot-shim.md:102-110`. C.7 TAIMEN stopped at `root device:` (`tests/fixtures/taimen-qemu-boot.log:82`) — expected for generic root. C.8 runner exists: `tests/run_taimenrd_boot.sh` (exit 0 iff TAIMEN version line + `root on rd0a` + installer welcome, `:28-36`). **Fill:** `[FILL FROM A6: fixture log path (expected tests/fixtures/taimenrd-qemu-boot.log), exact markers, payload-kind banner]` |
| 3 | **EL1 and EL2 entry** | EL1 = row 2. **EL2 PENDING for TAIMENRD** `[FILL FROM A6]` | Baseline EL2 (stock RAMDISK, C.5): shim `EL=0x2`, PSCI 1.1, installer — `tests/fixtures/obsd-qemu-el2.log`, `docs/boot-shim.md:130-135` (x29/x30 zeroing fix). C.8 runner: `tests/el2_taimenrd_run.sh` (exit 0 iff EL=2 + PSCI SMC + `root on rd0a` + installer, `:27-34`). Caveat: QEMU fixture needs DTB `hvc→smc` patch (`tests/el2_taimenrd_run.sh:38-45`); taimen stock DTB is already `smc`, so this is test-only. **Fill:** `[FILL FROM A6: EL2 log path, shim state line, payload kind]` |
| 4a | **qcuartdm skip on QEMU virt** (no UARTDM node → no claim, no panic) | **BASELINE PASS, re-verify in C.8** `[FILL FROM A6: grep]` | C.7: zero qcuartdm lines, `pluart0: console` — `tests/fixtures/taimen-qemu-boot.log:74-75`, `docs/boot-shim.md:185-188`. Mechanism: `fdt_find_cons()` only succeeds on compatible stdout node (`kernel/qcuartdm.c:279-285`); attach match (`:293-294`). **Fill:** `[FILL FROM A6: count of qcuartdm lines in TAIMENRD EL1+EL2 logs (expect 0), pluart console line]` |
| 4b | **qcuartdm attach on taimen-like DTB** (console claim path) | **OPEN — not testable in QEMU virt; HW-gated** | QEMU has no MSM UARTDM model, so a QEMU PASS proves skip only, never attach. Attach code path (reviewed + linked in C.6/C.7, `docs/boot-shim.md:160-176`): reg window check ≥0x74, map, `pinctrl_byname` best-effort, H1 `stdout_node` self-resolve, `: console` printf, cnattach fallback (`kernel/qcuartdm.c:298-372`). Runtime attach = post-unlock HW probe (`docs/hardware-test-plan.md`). **Do not mark PASS from QEMU.** Optional C.8 extra: synthetic UARTDM-node DTB run hitting match-but-unmapped behaviour — only counts if A6 actually ran it `[FILL FROM A6: if done, log+markers; else "not run"]`. |
| 5 | **Regression green** | **PENDING** `[FILL FROM A6]` | Baseline 5/5 (C.5): `docs/boot-shim.md:152-153`, runner `tests/run_qemu_regression.sh:9-19` (host tests, shim build, physical, VA-tagged, real `bsd.rd` EL1). **Fill:** `[FILL FROM A6: host, command line, per-case PASS/FAIL/SKIP, total time]`. Two traps: (i) case 5 defaults to stock `~/taimen-c3/bsd.rd` — green there ≠ TAIMENRD booted unless `BSDRD=` pointed at the TAIMENRD artifact; (ii) the new TAIMENRD runners are **not yet cases** in `run_qemu_regression.sh` — lead to decide whether C.8 adds them (proposed: case 6 = EL1 TAIMENRD, case 7 = EL2, C.9 tidy). |

#### Cross-cutting gate for rows 2/3/5 (stock-fallback trap)

Both new runners fall back to stock `bsd.rd` **with a warning** when
the TAIMENRD payload is absent, and a PASS then proves only the
stock kernel (`tests/run_taimenrd_boot.sh:11-14`,
`tests/el2_taimenrd_run.sh:12-14`). C.8 is done only if the logs show
payload kind `TAIMENRD` **and** version line `OpenBSD 8.0 (TAIMEN…`
(not `(RAMDISK)`). Any stock-fallback PASS must be recorded as
"shim regression evidence", not C.8 completion.

Optional (not a DoD gate): interactive drive of the installer shell
via `tests/taimenrd_expect.py` (`(S)hell?` → `S` → `#` → `uname -a`
→ `halt -p`, `:2-10,236-257`) additionally proves PL011 RX input and
clean powerdown. Record as `[FILL FROM A6: expect-run transcript if run]`.

#### Proposed roadmap delta (paste after fills; insertion after C.7 bullet)

Current text to amend: `docs/bringup-roadmap.md:46-47` labels
"Next (C.8): GCC clocks/TLMM…" — C.8 scope is TAIMENRD, so GCC/TLMM
moves to C.9 (see §2). Proposed bullet (mirrors the paste block in
`research/c8-docs-draft.md` §2, kept in sync):

> - ✅ Phase C.8 TAIMENRD first boot: own rd-root kernel
>   (`[FILL FROM A5: size]` B, SHA256 `[FILL FROM A5: SHA256]`,
>   VM-built from `kernel/TAIMENRD`; `config bsd root on rd0a swap
>   on rd0b dump on rd0b` + embedded miniroot) through shim in QEMU
>   virt (EL1 `[FILL FROM A6: log]`; EL2 `[FILL FROM A6: log]`) →
>   `root on rd0a` → installer prompt. `qcuartdm` cleanly skipped
>   on virt DTB (PL011 console, as C.7); regression
>   `[FILL FROM A6: summary]`. Next (C.9): GCC minimal clocks +
>   TLMM console pins + UARTDM tty wedge (§2 of
>   `research/c8-roadmap-draft.md`), then hardware probes after
>   explicit unlock decision. TAIMENRD QEMU success ≠ device boot.

Also amend the "Risk tracked" line `docs/bringup-roadmap.md:125`
("`bsd.rd` vs 40 MiB budget") to the TAIMENRD size once A5 fills it
— budget closes host-side, stays **[VERIFY]** on device (ABL codec/
PA probes, `docs/boot-shim.md:52-57`).

---

## 2. Proposed C.9 work packages

Linux counts below fetched 2026-12-19 from torvalds/linux `master`
raw files; OpenBSD counts from openbsd/src `master` (`qcgcc.c` v1.1,
`qcgpio_fdt.c` v1.14 — future-dated mirror, see
`research/upstream-openbsd.md:19-21`). Re-count at C.9 start; counts
drift. Difficulty uses the matrix scale (S/M/L/XL,
`docs/driver-matrix.md:7`).

### WP9.1 — GCC `qcom,gcc-msm8998` clock (+reset) provider — **L overall (staged)**

Reference size: `drivers/clk/qcom/gcc-msm8998.c` = **3388 lines /
88,548 B**; `include/dt-bindings/clock/qcom,gcc-msm8998.h` = 316
lines / **305 defines**. Structure (line ranges in that file):

| Section | Lines | Content |
|---|---|---|
| includes/defines | 1–34 | — |
| alpha PLLs | 35–398 | 5× `clk_alpha_pll` + 20× alpha-pll-postdiv (+ fabia VCO table) |
| parent maps/data | 399–468 | 6 `gcc_parent_map_*` |
| RCG2 clocks | 469–1216 | 46× `clk_rcg2`, ~17 freq tables (`ftbl_*`), parents = XO/GPLL0-out-main/… |
| branch clocks | 1217–3012 | 111× `clk_branch` (CBCR enable+halt regs) — dominant cost |
| `gcc_msm8998_clocks[]` | 3013–3195 | 182 indexed entries |
| GDSCs | 3198–3203 | 5 (PCIE0, UFS, LPASS×2 vote, …) |
| resets | 3206–3315 | ~109 `qcom_reset_map` BCR offsets |
| regmap/desc/probe | 3318–3388 | `reg_bits=32, max_register=0x8f000`; probe pokes `0x52008` + MMSS/GPU misc, then `qcom_cc_really_probe` |

OpenBSD precedent is much smaller: `sys/dev/fdt/qcgcc.c` (**154
lines**) is enable-only — `clock_register()` with an enable table
for 3 clocks, no rates, everything else ignored. That is the right
C.9 shape; a full 182-clock port in one go is neither needed nor
reviewable.

- **9.1a minimal (M):** map GCC reg window (`0x100000/0xb0000`
  upstream; Android compatible is `qcom,gcc-8998-v2` —
  `research/taimen-dtb.md:145` — so match **both** strings, verify
  against merged DTB), `clock_register` enable/disable table for
  only the branch clocks first consumers need: `GCC_BLSP2_AHB_CLK`
  (DT id 54), `GCC_BLSP2_UART1_APPS_CLK` (id 68; CBCR enable
  `0x27004` bit0), BLSP1 AHB/UART clocks (BT UART3 path), sleep
  clocks. Reset provider (`reset_register`?) for
  `GCC_BLSP2_UART1_BCR` (`0x27000`) if attach wants deassert.
  Rates stay firmware-set (ABL leaves 19.2 MHz UART source);
  `cd_get_rate` returns the assumed input rate or ENODEV until
  9.1b — must be explicit, not silently wrong.
- **9.1b full (L):** RCG2 freq tables + alpha PLL/postdiv rate
  setting, remaining branches, GDSCs (5), full reset map. Needed
  before USB/UFS rate programming and before tty termios can pick
  arbitrary bauds (see WP9.3).
- ⚠ Flag: upstream `msm8998.dtsi` `blsp2_uart1` node clocks list
  `GCC_BLSP2_UART2_APPS_CLK` (not UART1) — verify against the
  Android/DTBO merged node before hardcoding UART1; possible
  upstream quirk. DT cell ids above are from the header defines.
- **Dependencies:** none for 9.1a (build/link testable in VM;
  QEMU virt has no GCC node → clean skip, same pattern as
  qcuartdm). Runtime validation HW-gated (post-unlock). Blocks:
  WP9.3 termios rates; UFS/USB clocks in M4 (`docs/driver-matrix.md:26,31-32`).
- **Difficulty:** 9.1a **M**, 9.1b **L** (matrix row stays L).

### WP9.2 — TLMM `qcom,msm8998-pinctrl` (extend `qcgpio_fdt`) — **M–L (staged)**

Reference size: `drivers/pinctrl/qcom/pinctrl-msm8998.c` = **1551
lines / 48,633 B**, and it is **data-only** atop the generic
`pinctrl-msm.c` core (1687 lines, not ported — OpenBSD has its own
core). Structure:

- `PINGROUP` macro (`:16-52`): per-pin regs at
  `base+0x1000*id` (+0x0 ctl, +0x4 io, +0x8 intr_cfg, +0xc
  intr_status); bits mux=2, pull=0, drv=6, oe=9, in=0, out=1,
  intr_target=5 (KPSS val 3), polarity=1, detection bits 2–3.
- `msm8998_pins[]` (`:102-257`): **154** `PINCTRL_PIN` —
  GPIO_0…149 plus SDC2_CLK/CMD/DATA (150–152), UFS_RESET (153);
  `.ngpios = 150` (`:1514`), so pins >149 are special-purpose.
- Per-GPIO single-pin arrays via `DECLARE_MSM_GPIO_PINS` macro
  (`:258ff`).
- Functions: `enum msm8998_functions` from `:417` (**178**
  `msm_mux_*` values); `msm8998_functions[]` `:1159-1336`;
  `msm8998_groups[]` `:1338-1493` = **150 PINGROUPs + 6**
  SDC/UFS special groups; probe is a one-line delegate (`:1519-1521`).

OpenBSD side: `qcgpio_fdt.c` (**574 lines**) already implements
the same register layout (`TLMM_GPIO_CFG(pin)=0x1000*pin`,
FUNC_SEL<<2 mask 0x7, DRV<<6, PULL, IN_OUT, INTR_CFG — verified
identical offsets), as gpio_controller + interrupt_controller +
`pinctrl_register()`. Gaps for 8998:

1. No `qcom,msm8998-pinctrl` in match list; `npins` is chosen
   per-compatible (175/230/239/250) → add 150.
2. **NFUNC mismatch:** OpenBSD `QCGPIO_FDT_NFUNC=8` funcs/pin;
   Linux 8998 `PINGROUP` offers **10** (gpio + 9 alternates).
   Full table port must raise the cap or store sparse func lists.
3. OpenBSD x1e80100 precedent lists only 2 mux pins ("a pin that
   isn't listed is left as firmware configured it") — the staged
   model to copy.
4. Interrupt target encoding: OpenBSD code sets
   `TLMM_GPIO_INTR_CFG_TARGET_PROC_RPM`; Linux 8998 uses KPSS
   val 3. Audit before enabling `intr_establish` on 8998 (stage
   9.2a may need pinmux-only attach with interrupts deferred —
   but current OpenBSD attach `goto unmap` on intr failure, so
   this needs a deliberate decision).

- **9.2a minimal (M):** compatible + `npins=150`, reuse
  gpio/intr logic, muxpins = **console pins only** (extract
  `uart_console_active` pin list from Android `taimen-pinctrl.dtsi`
  — `docs/device-tree.md:37`; numbers not in current research
  notes, do not invent). Respect wahoo reserved ranges
  `<0 4>,<81 4>` (`research/linux-references.md:35,82`).
  Unblocks `pinctrl_byname()` in `qcuartdm_fdt_attach`
  (`kernel/qcuartdm.c:329`), currently a no-op without a TLMM driver.
- **9.2b full (L):** complete func/group tables as *data*
  (generated from Linux tables, not copied code), NFUNC≥10,
  special pins 150–153, MPM map if needed.
- **Dependencies:** none hard (pins are firmware-default today,
  `docs/driver-matrix.md:25`); 9.2a validation HW-gated. Soft:
  WP9.3 non-console ports (BT UART3) want their pins muxed by 9.2b
  subset. PMIC GPIO (`qcpmicgpio`, 26 pins) is a **separate** SPMI
  driver (`docs/driver-matrix.md:20`), not this WP.
- **Difficulty:** 9.2a **M**, 9.2b **L** (matrix row stays M–L).

### WP9.3 — UARTDM tty wedge (PIO, IRQ-driven) — **M code, HW-gated test**

Today: `kernel/qcuartdm.c` is console-only — `DV_DULL`
(`:141-144`), `cn_dev` stays NODEV (`:256-261`), TODO spells out
the wedge (`:361-371`). Reference: Linux `msm_serial.c` = **1941
lines / 48,079 B**, of which the PIO path needed here is roughly:
reg defines `:33-152`, `msm_handle_rx` `:798`, `msm_handle_tx_pio`
`:848`, `msm_handle_tx` `:889`, `msm_uart_irq` `:952`,
`msm_set_baud_rate` `:1127`, `msm_init_clock` `:1191`,
`msm_startup/shutdown` `:1201-1270`, `msm_set_termios` `:1271`.
DMA/BAM half (`msm_request_*_dma`, `msm_start_rx_dma`,
`:249-720`) explicitly deferred.

- **Scope (PIO first):** softc += tty, rx ring, interrupt handler
  (establish from DT IRQ — upstream `blsp2_uart1` = GIC SPI 114,
  level-high), `IMR` RXLEV/RXSTALE/TXLEV programming, ISR ack,
  TFWR/RFWR watermarks + IPR stale timeout; cdevsw
  open/close/read/write/ioctl/start/param modelled on
  `qcuart.c` (as the in-file TODO directs); `DV_TTY` +
  `cn_dev = makedev(14, unit)`-style wiring at attach for the
  console instance; non-console instances (BLSP1 UART3/BT) get a
  plain tty once pins/clock exist.
- **Termios/baud:** MR1/MR2 format + CSR/MND divider maths need a
  real input-clock rate. Stage it: (i) fixed firmware rate
  (19.2 MHz source, 115200n8) with param() rejecting other bauds
  cleanly — landable without WP9.1b; (ii) arbitrary bauds once
  WP9.1 exposes `clock_get()` rates (or a fixed-rate table for the
  UART RCG from Linux `ftbl_blsp1_uart1_apps_clk_src`, 15 entries
  incl. 19.2 MHz/XO — data, re-derive).
- **Non-goals C.9:** DMA/BAM (needs `qcom,bam-v1.7.0` controller
  driver first), modem-control beyond CTS delta if trivial,
  IrDA/mode registers, power management beyond existing
  activate().
- **Dependencies:** soft on WP9.1a (clock enable at attach —
  replace the "no clock_enable yet" placeholder,
  `kernel/qcuartdm.c:320-324`) and WP9.2a (pinmux at attach,
  `:326-329`); neither blocks compiling/progressing the wedge.
  **Test dependency is hard:** QEMU virt has no UARTDM model, so
  validation = VM build + QEMU skip-still-clean + post-unlock HW
  probe (cereal cable, `research/linux-references.md:186-198`).
- **Difficulty:** **M** (matrix row), but verification is
  HW-gated — schedule it after 9.1a/9.2a so the HW test exercises
  clock+pinmux+tty together.

### Suggested C.9 order

```
C.8 (TAIMENRD QEMU EL1/EL2, this draft §1)
 └─ WP9.1a GCC minimal enable ─┐
 └─ WP9.2a TLMM console pins ──┼─► WP9.3 UARTDM tty wedge (PIO)
                               │      └─ WP9.3(ii) bauds ── WP9.1b rates
 └─ WP9.2b full TLMM tables (parallel, data-only)
 Hardware probes (post-unlock decision) gate all runtime validation.
 Critical path after C.9 (unchanged): GLINK-RPM/rpmpd (XL, M4).
```

---

## 3. Driver-matrix delta (proposed, not applied)

### 3a. Serial row — replace `docs/driver-matrix.md:29`

Current:

> | Serial `qcom,msm-uartdm-v1.4` … | Y | U `msm_serial.c` | NO (GENI `qcuart` only) | UARTDM driver (console first) | GCC clock (ABL-on hack first) | M | M3 (first light) |

Proposed:

> | Serial `qcom,msm-uartdm-v1.4` (fallback `qcom,msm-uartdm`; BLSP2-UART1 console @0xc1b0000, BLSP1-UART3 BT) | Y | U `msm_serial.c` | **PARTIAL-NEW `qcuartdm`** (in-tree `kernel/qcuartdm.c` + `patches/0001-qcuartdm-driver.patch`): polled early + runtime **console only** (`consinit` hook + attach `cn`, `DV_DULL`), built+linked into TAIMEN/TAIMENRD in the OpenBSD 8.0 VM (C.6/C.7); QEMU virt cleanly skips (no node → PL011 console). **Untested on HW** — no UARTDM model in QEMU, attach path never run against real regs | tty wedge: cdevsw + IRQ PIO RX/TX + termios (WP9.3); GCC clock enable + TLMM pinmux calls at attach (today: firmware-clock assumption, `pinctrl_byname` no-op) | GCC clock (ABL-on hack first) | M | M3 console-v0 ✅ (C.6/C.7); tty = C.9 |

Companion "Reading" line (`docs/driver-matrix.md:55`, first-light
set): append "(UARTDM console-v0 via `qcuartdm`, C.6; tty wedge
pending C.9)".

### 3b. Associated rows — one-line notes (optional, same commit)

- TLMM row (`:25`): Missing → "extend `qcgpio_fdt` (logic exists,
  layout identical): 9.2a console pins, `npins=150`; 9.2b full
  tables needs NFUNC 8→10. Intr-target encoding audit (RPM vs
  KPSS) before enabling interrupts."
- GCC row (`:26`): Missing → "staged: 9.1a enable-only provider
  (BLSP AHB/UART branches, cf. upstream `qcgcc` 154-line precedent),
  9.1b RCG2/PLL rates + GDSC/resets (Linux file 3388 lines,
  182 clocks). Match both `qcom,gcc-msm8998` and Android
  `qcom,gcc-8998-v2`."

No other matrix rows change in C.8. In particular the GLINK-RPM
critical-path note (`:56-57`) is untouched — C.9 does not unblock
UFS/USB rails.
