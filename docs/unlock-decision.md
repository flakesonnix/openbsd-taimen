# Unlock decision packet — go / no-go for bootloader unlock (taimen)

> **Current recommendation: NO-GO.** This packet is the document the
> device owner signs — GO or NO-GO — *before* any bootloader unlock.
> Until every GO criterion in §6 is ticked and the owner signs GO in
> §7, the README safety rules stay binding: no unlock, no flash, no
> erase, no slot changes, no relock; read-only diagnostics only.
>
> Signing GO here does not itself run any command. It authorizes the
> sequence in §8 (Phase D first, then probes, then shim boot — no
> flashing). The unlock command itself still needs renewed explicit
> owner consent at execution time (§7, last line).

Device: Google Pixel 2 XL (`taimen`, MSM8998, slot `_b` at last report,
bootloader `TMZ30m`, LOCKED, verified boot `green` — see
[`device/hardware-report.md`](../device/hardware-report.md), collected
2026-12-19; re-check before relying on it).

Companion gate documents — read all three before signing:

- [`docs/hardware-readiness.md`](hardware-readiness.md) — audited gate
  list (Gates 1–9) this packet's §6 checkboxes map to.
- [`docs/backup-checklist.md`](backup-checklist.md) — pre-unlock backup
  checklist (Gate 7).
- [`research/recovery-plan.md`](../research/recovery-plan.md) — factory
  recovery plan if a future experiment bricks a slot.
- [`docs/hardware-test-plan.md`](hardware-test-plan.md) — probe plan
  (P1/P2/P0) executed after GO.

## 1. Current evidence summary (host-verified state)

Nothing has run on real hardware: the bootloader is still locked,
nothing has been flashed, no `fastboot boot` has been attempted, and
no serial output has been seen from a phone (`README.md`).

**Phase C.8 — DONE, committed, host-verified**
(`3fa0308`; design/evidence in [`docs/boot-shim.md`](boot-shim.md) §C.8):

- Own `TAIMENRD` kernel (`kernel/TAIMENRD` + `rdsetroot`-embedded
  `mr.fs`) boots through the shim in QEMU `virt` to the OpenBSD
  installer prompt at **EL1 and EL2**, plus an interactive expect
  session reaching shell + `halt -p` powerdown
  (`tests/fixtures/taimenrd-qemu-boot.log`,
  `taimenrd-qemu-el2.log`, `taimenrd-expect.log`).
- Predecessors verified the same way: stock OpenBSD 8.0 `bsd.rd`
  through the shim (C.4), the EL2 entry path incl. the real `x29`
  VBAR_EL2 shim-bug fix (C.5), TAIMEN kernel build with `qcuartdm`
  linked (C.6), TAIMEN `bsd` boot to `root device:` (C.7).
- Bootimg builder (`tools/mkbootimg_v0.py`): clones the stock v0
  layout, emits all three probe encodings (`none`/`gzip`/`lz4`) plus
  appended DTB; end-to-end build test passes host-side
  (`tests/build_bootimg_e2e.sh`, C.8). Host python tests: 33 OK.
- Caveat: QEMU `virt` console is PL011 and has **no MSM UARTDM** —
  zero `qcuartdm` lines in any fixture log (clean skip). C.8 proves
  kernel/shim/host integration only, **not** real-UARTDM behaviour.
  Attach against fake UARTDM nodes is host-tested
  (`research/uartdm-attach-test.md`): stdout→UARTDM over a wrong
  window hangs in the unbounded `cnputc` spin; attach-only boots
  normally.

**Phase C.9 — IN FLIGHT, uncommitted, NOT yet host-build-verified**

Present in the working tree only (no C.9 commit at `HEAD` = C.8):

- GCC clock driver (`kernel/qc8998gcc.c`, patch
  `patches/0002-qcgcc8998.patch`), TLMM driver
  (`kernel/qc8998tlmm.c`, `patches/0003-qctlmm8998.patch`), and the
  `qcuartdm` tty wedge (`kernel/qcuartdm.c`, modified;
  `patches/0001-qcuartdm-driver.patch`, modified).
- `qcgcc8998*`/`qctlmm8998*` config lines now present in
  `kernel/TAIMEN` / `kernel/TAIMENRD` (working tree).
- Review snapshot `research/c9-review.md`: PASS for v0 scope,
  host syntax-compile rc=0, python tests 33 OK — but findings
  H1–H5 open (taimen-DT clock-ID unreachability, patch
  sequencing/staleness, tty TX unbounded spin at `spltty`, …).
- Patch headers state **NOT tree-compiled** (no `config(8)` run, no
  arm64 codegen/link, `git apply --check` only). No VM-built
  TAIMEN/TAIMENRD artifact from C.9 is recorded in the repo yet.
  Tasking claim "C.9 host-verified" is therefore **not** evidenced
  beyond syntax-check + review; the lead VM build is still owed.

Net: the host chain (shim → TAIMENRD installer, EL1+EL2, bootimg
builder incl. all probe encodings) is proven. Everything that
touches the real phone is still unprobed.

## 2. Unresolved hardware unknowns

These cannot be settled before unlock — the probes in §8 exist to
measure them — but the owner must sign knowing they are open:

- **ABL codec acceptance (Gate 3).** Stock ships an LZ4-frame kernel
  + appended FDT and elimination suggests the shipped ABL expands
  LZ4F, but public CAF BootLib is gzip-only. Which codec(s) ABL
  accepts for *our* payloads (gzip / LZ4F / raw), and whether the
  Image-header wrapper (`boot/image_header.S`) is accepted, is
  **[VERIFY by probe P1/P2/P0]** (`docs/boot-shim.md` §C.2;
  `docs/hardware-test-plan.md`). Until then every first
  `fastboot boot` is a blind codec guess.
- **ABL load addresses / entry state (Gate 4).** Decompressed-kernel
  load PA (`kernel_addr 0x8000` + DRAM base `0x80000000` is hypothesis
  only), DTB scratch PA (`tags 0x100` + base would collide with the
  kernel — ABL must place it elsewhere), ramdisk PA vs
  decompressed-kernel span overlap, final `x0` DTB PA, **entry EL**
  and cache/MMU state at handoff, ramdisk preservation — all unknown
  (`docs/boot-shim.md:52-57`). QEMU-measured shim state (MMU/D-cache
  off, DAIF masked, EL1/EL2 both proven host-side) says nothing about
  ABL's handoff.
- **UART clock / pin state at handoff (Gate 5).** The `qcuartdm`
  driver (and the shim's polled UARTDM path) assumes firmware left
  the BLSP2 UART1 clock and pinmux running at 115200n8. Clock/pin
  state at ABL handoff is **[UNKNOWN]** (`research/c9-hw-data.md`
  §7.4). Taimen's runtime DT references GCC clocks by downstream
  magic ID cells `>190`, which the C.9 GCC v0 driver cannot reach
  (review H1) — so even after C.9 lands, clock enable via taimen DT
  may no-op. If the clock is dead, the driver's unbounded TX/RX
  spins turn it into a hang **indistinguishable from a codec/PA
  failure** (expected failure shape: bootloader output, then
  silence — not a panic).
- **LineageOS-vs-stock discrepancy (Gate 8, BLOCKING).** Owner
  reports LineageOS installed (2026-12-19); the device self-reports
  stock `google/taimen:11/RP1A.201005.004.A1/6934943:user/release-keys`,
  `flash.locked=1`, `verifiedbootstate=green`, stock 4.4.223 kernel —
  none of which matches a LineageOS install. Possible explanations:
  reverted to stock, other slot/device, or misremembered
  (`device/hardware-report.md:7-14`). Backup scope, the correct
  recovery factory image, and which slot/device is being unlocked
  all depend on resolving this (§6, Gate 8 step).
- **OEM-unlock availability (Gate 9).** Fastboot-side state has never
  been collected (Phase D deferred). Whether this unit's OEM-unlock
  toggle is present/switchable — Verizon units can never unlock —
  is unproven until Phase D (§8 step 1).

## 3. Data-loss consequence statement

Signing GO and then running `fastboot flashing unlock` **erases the
userdata partition completely and irreversibly**: internal storage,
apps, app data, accounts and settings as they exist at that moment
(`docs/backup-checklist.md:8-14`; `docs/hardware-test-plan.md:15`).
There is no undo. Relocking the bootloader or reflashing stock later
does **not** bring that data back — a factory image restores the
stock OS only, never personal data. The wipe happens exactly once,
at unlock, before any probe runs; all information the probes return
is bought with this wipe, which is why the pre-unlock gates (§6)
must be airtight first.

## 4. Backup checklist status

[`docs/backup-checklist.md`](backup-checklist.md) exists and defines
the work (§0 device re-check, §1 photos/videos, §2 documents, §3
contacts/messages, §4 app data, §5 accounts/2FA, §6 authenticator
migration, §7 SIM/carrier, §8 Wi-Fi, §9 verify-by-opening, §10
factory image, §11 LineageOS discrepancy, §12 sign-off).

**Current status: nothing is done.** At writing, all 50 checklist
items are unticked (`- [ ]`, zero `- [x]`), the §0 re-check date
column is blank, and there is no backup-completion evidence anywhere
in the repo (Gate 7, **BLOCKED**). The checklist explicitly does not
authorize an unlock; it only records that backups were made and
verified by opening the files.

GO requires either (a) the checklist worked to completion and
verified, or (b) an explicit owner declaration in §7 that this
device is sacrificial (no data to preserve). A silent unticked item
is a NO-GO.

## 5. Recovery path summary

Full plan: [`research/recovery-plan.md`](../research/recovery-plan.md).
Summary — recovery exists **while ABL is alive**, and nothing in the
§8 sequence may put ABL/XBL at risk:

- Keep the stock slot (`_b` at last report — re-verify fresh) bootable
  as fallback; iterate only via `fastboot boot` (RAM, non-persistent).
  Never `flash`/`erase`/`set_active`/`unlock_critical`, never relock
  with custom images, never downgrade bootloader firmware (ARB brick
  risk). `boot`/`dtbo`/`vbmeta` are one slot-consistent set — never
  mix slots or builds.
- Verified stock factory archive for the self-reported build
  `RP1A.201005.004.A1` (bootloader `TMZ30m`):
  `taimen-rp1a.201005.004.a1-factory-2f5c4987.zip`, SHA-256
  `2f5c4987a8e1c29bb2843d7f7d36721d52f2eb25a0fe4c74b3590e34a06eb44f`
  (re-verified in `research/recovery-plan.md` §1; `/tmp` is ephemeral
  — re-verify on the host that will run fastboot, and keep a durable
  copy outside git). Factory scripts were listed/read only, never
  executed; recovery prefers the manual stepwise sequence in
  `research/recovery-plan.md` §5, stopping on first failure.
- Bricked slot + ABL alive → `set_active` to a *verified* stock slot
  (least destructive) or full stock factory flash (§5.4 of the plan).
  ABL dead / EDL (9008): **no known recovery on retail taimen** —
  signed firehose availability is UNKNOWN; treat as a stop, not a
  procedure (plan §8.2). Relock only after a full verified stock
  flash + confirmed stock boot, never with custom images (plan §7).
- Still owed before unlock (Gate 6 possession check): owner confirms
  the factory image matching the *resolved* build (Gate 8) is
  downloaded + SHA-verified on lasting storage, `adb`/`fastboot`
  tooling is present, and the USB-C cereal debug cable
  (BLSP2 UART1 `0xc1b0000` @115200n8, `docs/debugging.md`) is in hand.
  The plan on paper is DONE; recovery *capability* at unlock time is
  not yet evidenced.

## 6. GO criteria (all must hold; mapped to hardware-readiness gates)

No box below may be ticked on assumption. Each maps to
[`docs/hardware-readiness.md`](hardware-readiness.md); gate numbers
are cited so the owner can audit the evidence behind each line.

Pre-unlock gates — must be DONE before signing GO:

- [ ] **Gate 7 — Backup complete or device declared sacrificial.**
      `docs/backup-checklist.md` §0–§12 fully ticked/verified, or the
      sacrificial-device declaration signed in §7. (Status today:
      BLOCKED — all items unticked, §4 above.)
- [ ] **Gate 8 — LineageOS-vs-stock discrepancy resolved.** Fresh
      read-only re-check (`docs/debugging.md` Phase C set) appended,
      dated and sanitized to `device/hardware-report.md`; the
      resolution (stock / lineage / other slot-device) written down
      and the recovery build re-chosen from the resolved identity.
      (Status today: BLOCKED.)
- [ ] **Gate 9 — OEM unlockability proven.** Phase D `fastboot
      getvar` set collected after explicit reboot consent
      (`docs/debugging.md` Phase D): `unlocked=[no]`,
      `current-slot` consistent with the `_b` fallback plan, and the
      OEM-unlocking toggle confirmed present/available on *this*
      unit (Verizon exclusion). (Status today: PENDING — Phase D
      is step 1 of §8; if Phase D cannot be completed before
      signing, this box stays unticked and GO must wait, unless
      the owner explicitly signs GO for Phase-D-first and accepts
      that unlock execution (§7 last line) is re-gated on its
      result — see §7 note.)
- [ ] **Gate 6 (possession) — Recovery capability in hand.** Resolved-
      build factory image downloaded + SHA-256 verified on durable
      storage (not only `/tmp`), `adb`/`fastboot` available, cereal
      cable on hand. (Plan itself: DONE.)

Pre-unlock risk acceptance — owner explicitly accepts, or the item
is landed first:

- [ ] **Gate 5 — UARTDM/C.9 first-light risk accepted or mitigated.**
      Either C.9 is landed (GCC/TLMM/tty wedge integrated, lead VM
      build recorded, full QEMU regression green) or the owner
      accepts shim-polled-UARTDM + ramoops-only first light with
      the F1/F2 hang risk and the UNKNOWN firmware clock/pin state
      (§2). (Status today: PENDING — C.9 uncommitted, not
      tree-built, §1 above.)
- [ ] **Gates 3/4 — Blind-first-boot risk accepted.** Owner accepts
      that ABL codec, load/DTB PAs, entry EL and cache state are
      unknown until the P1/P2/P0 probes measure them, and that the
      first `fastboot boot` attempts may simply produce no marker.
      (Status today: PENDING by construction — probe-only items;
      the acceptance, not the measurement, is due before GO.)

Host gates already DONE (no action; recorded so the packet is
complete — see `docs/hardware-readiness.md` Gates 1–2):

- [x] **Gate 1 — TAIMEN kernel boots in QEMU** (C.7/C.8, host scope).
- [x] **Gate 2 — Bootimg builder tested** (C.8, host scope; ABL
      acceptance is Gate 3 above).

Any pre-unlock box unticked at signing ⇒ the decision is NO-GO,
whatever is written in §7.

## 7. Decision

**Recommendation (current default): NO-GO.** Do not authorize
bootloader unlock yet: Gates 7 and 8 BLOCK, Gate 9 is unverified,
and C.9 is not yet integrated or tree-built. Host work (C.9
integration, probe-payload preparation, backup execution) continues
unaffected.

Owner: tick exactly one decision, sign and date below. A GO
signature with any §6 pre-unlock box unticked is not a valid GO.

- [ ] **GO** — I confirm every §6 pre-unlock criterion holds (or, for
      Gate 9 only, I authorize §8 step 1 Phase D first and
      understand unlock execution remains re-gated on its result),
      I accept the §2 unknowns and Gate 5 first-light risk, and I
      authorize the §8 sequence: Phase D read-only re-check, then —
      on renewed consent at execution time — `fastboot flashing
      unlock` (userdata wipe, §3), probes P1/P2/P0, shim boot.
      No flashing, no `unlock_critical`, no slot changes, stock
      slot untouched as fallback.
- [ ] **NO-GO** (default) — Do not unlock. Continue host work and
      the §6 pre-unlock items; revisit this packet when they close.

Sacrificial-device declaration (only if relied on for Gate 7;
otherwise write "n/a — backup checklist completed"):

> This device is sacrificial: there is no personal data on it that
> must be preserved. I accept total loss of its current userdata
> at unlock.
>
> Declaration applies: ☐ yes ☐ no

Owner name (printed): ________________________________________

Owner signature (typed or written): ________________________________________

Date/time: ________________________________________

Renewed unlock consent (sign at execution time, after Phase D —
`fastboot flashing unlock` itself requires this separate explicit
consent; see `docs/hardware-readiness.md` condition 6):

Owner signature: ________________________________________  Date/time: ____________________

## 8. What happens after GO

In order. No step may be skipped, reordered, or extended without a
new owner decision. **No flashing at any point in this sequence.**

1. **Phase D first (read-only).** After explicit reboot consent,
   `adb reboot bootloader`, then read-only `fastboot getvar`
   (`product`, `unlocked`, `current-slot`, `version-bootloader`,
   `secure`, …) per `docs/debugging.md` Phase D. Never `unlock`/
   `flash`/`erase`/`set_active`/`oem` in this phase. Stop and
   return to NO-GO if Gate 9 fails (toggle unavailable / Verizon
   unit / slot inconsistent with the fallback plan) — before any
   wipe has occurred.
2. **Unlock (renewed consent, §7 last line).** With the on-device
   OEM-unlocking toggle enabled: `fastboot flashing unlock`.
   This wipes userdata (§3). Standard unlock only — never
   `unlock_critical`.
3. **Probes P1/P2/P0 (dummy payloads, RAM-only).** Stock-v0-header
   images varying ONE thing each, via `fastboot boot` only
   (`docs/hardware-test-plan.md`): **P1** gzip kernel field +
   appended stock DTB; **P2** LZ4-frame field + appended DTB;
   **P0** raw field + appended DTB (P3 legacy LZ4 expected-reject
   confirms frame-only). Payload prints tag + `x0..x3`,
   CurrentEL, SCTLR, own PC, DTB magic/totalsize, `/chosen`
   cmdline + initrd bounds to UARTDM (cereal cable @115200n8) and
   ramoops `0xb0000000`, then spins. Pass = marker on UART or
   ramoops dump after reset. Record the measured contract: codec
   set, load PA, DTB PA, EL, cache state, initrd bounds.
4. **Shim boot (only on the probe-winning codec).**
   Image-header shim + OpenBSD payload via `fastboot boot`, per
   `docs/hardware-test-plan.md` §"Shim-on-device sequence": expect
   shim UARTDM banner → kernel output (with `qcuartdm` integrated:
   OpenBSD autoconf on the cereal cable). Triage: no marker →
   codec/PA issue, back to probes; marker + hang → DTB/memory-map
   issue; kernel prints then panic → driver/clock issue
   (GCC/BLSP next). Still no flashing — every experiment stays
   `fastboot boot` (RAM, non-persistent) with the stock slot
   untouched as fallback, per `research/recovery-plan.md` §3/§6.

Anything beyond this sequence — flashing any partition, slot
changes, a custom `vbmeta --flags 2`, relocking — needs its own
separate owner authorization and is out of scope for this packet.
