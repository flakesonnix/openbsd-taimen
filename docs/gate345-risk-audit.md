# Gate 3/4/5 risk-decision audit — what the owner is being asked to accept

Date: 2026-12-20. Documentation-only audit; **no device command was
run to produce it** (no `adb`/`fastboot`, no settings change). It is
the decision form for the three risk-acceptance gates in
[`docs/unlock-decision.md`](unlock-decision.md) §6 (Gates 3/4 and
Gate 5). Filling it in is **not** the §7 GO signature and **not** the
renewed consent at execution time — those remain separate.

Current state this audit sits on (D.7, commit `f3c6577`):

| Item | State |
|---|---|
| Data-loss acceptance (backup 4/50 + sacrificial remainder) | Documented, typed acknowledgement in unlock-decision §7 |
| OEM unlocking | Owner-confirmed enabled 2026-12-20 (no D.7 readback; previous `sys.oem_unlock_allowed=0`) |
| Factory image + host checks | Durable on P53, SHA-256 verified (`verify_backup.sh` PASS) |
| Gates 3/4/5 risk acceptances | **Open — this form** |
| §7 GO signature | Open (unsigned) |
| Renewed consent at execution | Outstanding (unsigned) |
| Bootloader unlock execution | **NO-GO** |

Evidence base: `docs/unlock-decision.md` §1/§2/§6/§8,
`docs/hardware-readiness.md` Gates 3–5 (note: its Gate 5
sub-statuses predate the C.9 landing; current C.9–C.12 state is as
recorded in unlock-decision §1), `docs/phase-d-plan.md` D.3,
`docs/serial-free-hardware-test.md` §3–§7,
`docs/recovery-procedure.md` §1/§6, `docs/boot-shim.md`.
Everything hardware-facing below is **[UNPROVEN]** until the probes
run; QEMU evidence is host-scope only.

## Cross-cutting frame (applies to all three gates)

- **RAM-only invariant.** The planned experiments are
  `fastboot boot` only: no partition is ever written, the stock slot
  stays untouched as fallback, and firmware/bootloader partitions
  are never flashed (`docs/serial-free-hardware-test.md` §0/§6,
  `docs/recovery-procedure.md` §3.4). Most failure shapes therefore
  end in "reset the phone and the stock system is still there".
- **The unlock wipe is already accounted for** by the D.7
  acknowledgement; this audit does not re-decide data loss. It only
  decides tolerance for the *technical* unknowns below.
- **No output is ambiguous.** Serial-free, "ABL rejected the codec",
  "payload hung before printing" and "update ran but no diagnostic
  channel reached the host" can all look like silence. The probe
  sweep (P1→P2→P0, one variable each) and the abort rules exist so
  that silence is treated as data per-variant — not retried blindly.
- **Catastrophic residual (ABL/EDL).** If ABL execution itself were
  lost (EDL/QDLoader 9008), **no recovery is known** on retail
  taimen (no signed firehose programmer known;
  `docs/recovery-procedure.md` §6 row 3,
  `docs/serial-free-hardware-test.md` §7). The RAM-only, never-flash
  procedure is designed so the probes should not be able to cause
  that, but the probability is not quantifiable from host evidence.
  Accepting Gates 3/4/5 therefore also means accepting this small,
  unquantifiable brick risk — or deferring. This is a separate
  decision line in the form below.

## Gate 3 — Will ABL accept our payload encoding? (codec)

**Question:** which kernel-field encoding does the shipped ABL
(TMZ30m) expand for *our* images — gzip, LZ4 frame, raw — and does
it accept the ARM64 Image-header wrapper the shim ships?

- Known: stock `boot.img` is LZ4-frame kernel + appended FDT
  (parsed C.2); elimination suggests the shipped ABL expands LZ4F,
  but public CAF BootLib is gzip-only. The host builder already
  emits all three encodings (`tools/mkbootimg_v0.py`); the shim
  needs no decompressor itself, but its decompressed form must
  start with a valid Image header or ABL may misclassify it as a
  32-bit kernel (`boot/image_header.S`).
- Unknown until probed: the accepted set for our payloads, and
  Image-header acceptance. Every first `fastboot boot` before the
  sweep is a blind codec guess.
- Failure shapes: ABL rejects (fastboot returns an error — that is
  a *result*, it identifies a non-working codec, cost is one reset);
  or ABL accepts the header but the payload never runs (indistinguishable
  from Gate 4/5 silence — handled by the sweep order and abort rules).
- Mitigation already in the plan: single-variable probes P1 (gzip)
  → P2 (LZ4F) → P0 (raw), (+P3 legacy-LZ4 expected-reject), stock-v0
  header cloned, manifest SHA-256s verified before any boot
  (`docs/serial-free-hardware-test.md` §2/§3).

**Decision needed:** accept spending the first boot attempts as a
blind codec sweep whose failures are expected, reset-only events —
or defer until codec acceptance can be known some other way (on
this hardware, it cannot be known pre-unlock).

## Gate 4 — Where does ABL put things, and in what CPU state?

**Question:** at `fastboot boot` handoff, what are the load PA of
the decompressed kernel, the DTB scratch PA, the ramdisk PA, the
final `x0` (DTB pointer), entry EL, and cache/MMU/DAIF state — and
does ABL leave our ramdisk where the shim expects it?

- Known: QEMU host-side state (MMU/D-cache off, DAIF masked, EL1
  and EL2 entry) is proven through the shim, and the shim handles
  VA-tagged ELFs and reserved-memory placement host-side. None of
  that says anything about ABL's real handoff.
- Unknown: `kernel_addr 0x8000` + DRAM base `0x80000000` is a
  hypothesis; the Android `tags 0x100` convention would collide
  with the kernel, so ABL must place the DTB elsewhere (where?);
  decompressed span vs ramdisk PA overlap; final `x0`; entry EL;
  cache/MMU state; ABL's runtime DT patching (memory node, chosen
  cmdline/initrd bounds, phandles, clock/pin state).
- Failure shapes: payload never entered (silence); payload entered
  in an unexpected EL/state and hangs or faults immediately
  (warm-reset recovery); worst realistic case is a hang requiring
  a forced power-button restart — still RAM-only, stock slot
  untouched. A wild-write outcome is not the expected shape (the
  shim's placement is reserved-aware and its entry state checks are
  host-proven), but it cannot be excluded from host evidence.
- Mitigation in the plan: the probes print their own PC, CurrentEL,
  SCTLR, `x0..x3` and DTB magic/totalsize *before* any kernel runs,
  so the sweep measures the contract (codec, load PA, DTB PA, EL,
  cache state, initrd bounds) instead of guessing it
  (`docs/unlock-decision.md` §8 step 3).

**Decision needed:** accept that the first payload executions are
measurements under unknown entry conditions, with hang/reset as the
expected failure cost — or defer.

## Gate 5 — Will we see anything at all? (serial-free first light)

**Question:** with no cereal cable (owner's serial-free
requirement), does any diagnostic channel reach the host on the
first real boot?

- CDC ACM (primary): the C.12 DWC3 gadget is VM-built and
  descriptor-tested, but QEMU cannot emulate a DWC3 peripheral, so
  HS enumeration on taimen is **[UNPROVEN]** — it depends on the
  GCC USB-clock branches, QUSB2 PHY sequencing, resets/power and
  the peripheral-role path (`dr_mode` is absent in the stock DT;
  the driver uses a negative gate). Failure shape: phone boots
  (or not) with no new USB device on the host.
- FB0 splash dots (fallback): the shim paints splash-region origin
  pixels before the jump, guarded by the DTB reserved-splash
  region; the display may be powered off or the framebuffer
  UBWC-tiled, making dots invisible even when written. Failure
  shape: invisible dots prove nothing either way.
- Ramoops record (fallback): the shim writes a diagnostic record
  that survives a *warm* reset only; a cold power loss erases it,
  and reading it back is a later, separately authorized step.
  Failure shape: no record after a power-cycle tells you little.
- UARTDM/cereal (optional fallback only): not a prerequisite and
  not planned to be attached; if it ever were used, firmware
  clock/pin state at handoff is **[UNKNOWN]** and a dead clock can
  turn console spins into a hang indistinguishable from Gate 3/4
  failures (historical Gate 5 risk, `docs/hardware-readiness.md`).
  Choosing serial-free also chooses not to have that channel.

**Decision needed:** accept that the first boots may produce zero
host-visible output, judge progress only by the combined
CDC-ACM/FB0/ramoops evidence plus the abort criteria
(`docs/serial-free-hardware-test.md` §5/§6), and stop at the end of
the sweep instead of retrying blindly — or defer (note: there is no
pre-unlock way to validate any of these channels on hardware;
deferring Gate 5 indefinitely means no first boot).

## Decision form (owner completes; unsigned until then)

Per gate, tick exactly one. This form records risk acceptance
only; it does not replace the §7 GO signature in
`docs/unlock-decision.md` or the renewed consent line there.

| Gate | Accept the risk as described | Defer (stays NO-GO) | Owner note / extra mitigation chosen |
|---|---|---|---|
| 3 — ABL codec blind sweep | ☐ | ☐ | |
| 4 — ABL load/entry-state unknowns | ☐ | ☐ | |
| 5 — Serial-free first light may be silent | ☐ | ☐ | |
| Cross-cutting — ABL/EDL loss has no known recovery | ☐ | ☐ | |

Owner name (printed): ________________________________________

Owner signature (typed or written): ________________________________________

Date/time: ________________________________________

Explicit non-effects of filling this form:

- It does **not** authorize `fastboot flashing unlock` or any
  `fastboot boot` run; the §7 GO box and the renewed consent line
  in `docs/unlock-decision.md` are still required at execution.
- It does **not** change the backup count (4/50) or mark any
  waived category as backed up.
- It does **not** waive the abort criteria
  (`docs/serial-free-hardware-test.md` §6) or the never-flash rule.

## Agent recommendation (for the owner's scale, not a decision)

Accepting Gates 3/4 is coherent *if* the owner accepts reset-only
failures and inconclusive first attempts as the expected cost of
measuring the ABL contract, because the RAM-only procedure bounds
nearly every failure shape to a reset with the stock slot intact.
Gate 5 is the real tolerance question: the owner must be willing
to run boots that may show nothing, and to stop when the sweep is
exhausted. The residual that cannot be mitigated by procedure —
ABL/EDL loss with no known recovery, and HW-unvalidated DWC3/FB0/
ramoops — is small but total, and is the honest price of a first
hardware boot without a cereal cable. Deferring any gate keeps the
current NO-GO exactly as documented.
