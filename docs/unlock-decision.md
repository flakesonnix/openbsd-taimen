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
>
> **D.5 refresh (2026-12-20):** C.9–C.12 landed (tag
> `v0.2-c12-serialfree` at `36aa7fe`); LineageOS discrepancy resolved
> as stock (D.1); serial-free USB (CDC ACM primary, FB0/ramoops
> fallback) supersedes any cereal-cable requirement (cereal/UARTDM
> optional fallback only). Backup checklist at **4/50**: owner-scope
> files (photos/videos, documents/downloads, contacts `.vcf`) copied
> and count-verified to P53 `/mnt/data/backup-pixel2xl-2026-12-20/`
> (phone Music explicitly excluded by owner); messages, app data,
> 2FA/authenticator, accounts, eSIM, Wi-Fi, second photo copy and
> final-verify pass still open. Factory archive now durable on the
> fastboot host (P53 `/mnt/data/taimen-factory/`, SHA-256 verified).
> Recommendation remains **NO-GO for execution** (§7: owner
> data-loss acknowledgement documented 2026-12-20 (D.7); execution
> release is a separate final decision).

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

**Phase C.9–C.12 — LANDED on the PR #1 branch (host-verified; HW unproven)**

- C.9 Qualcomm drivers (GCC/TLMM/UARTDM) landed, audited (C.10),
  VM-built; C.11 clock-enable wiring; C.12 serial-free DWC3
  peripheral + CDC ACM gadget (`patches/0006`), GCC USB clocks/resets
  (`patches/0002`), QUSB2 PHY (`patches/0007`). Patches 0001–0007
  apply sequentially on pristine OpenBSD 8.0; applied drivers are
  byte-identical to `kernel/*.c` (`tools/verify_patches.sh` PASS).
- Final QEMU EL1 TAIMENRD installer boot PASS (`bsd.rd.taimen`
  SHA-256 `0b2690ae…`). QEMU cannot emulate a DWC3 peripheral —
  real USB enumeration remains **UNPROVEN** (see §2 Gate 5).
- Frozen reference: tag `v0.2-c12-serialfree` (`36aa7fe`) + shim FB0
  splash heartbeat / ramoops record (HW-unvalidated fallbacks).

Net: the host chain (shim → TAIMENRD installer, EL1+EL2, bootimg
builder incl. all probe encodings, serial-free gadget) is proven
host-side. Everything that touches the real phone is still unprobed,
and the first USB enumeration is an unproven hardware path.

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
- **First-light diagnostics, serial-free (Gate 5).** Primary path
  is the C.12 DWC3 CDC ACM gadget over a normal USB-C cable — QEMU
  has no DWC3-peripheral model, so HS enumeration, GCC USB-clock
  and QUSB2-PHY sequencing on taimen HW are **[UNPROVEN]**. If USB
  never enumerates, independent fallbacks are the shim FB0 splash
  dots (visual heartbeat) and the shim ramoops record (warm reset
  only) — both HW-unvalidated. UARTDM over a cereal cable remains
  an *optional fallback only*, not a prerequisite; its firmware
  clock/pin state at ABL handoff is still **[UNKNOWN]** if used
  (`research/c9-hw-data.md` §7.4). Expected worst failure shape:
  bootloader output, then silence/no USB device — not a panic.
- **LineageOS-vs-stock discrepancy (Gate 8) — RESOLVED (D.1).**
  Read-only re-check found no LineageOS properties, identical stock
  fingerprint (system+vendor), `flash.locked=1`,
  `verifiedbootstate=green`, `ro.oem_unlock_supported=1` — verdict:
  stock Google firmware (commit `b2f88d3`,
  `device/hardware-report.md`). Identity and recovery build
  (`RP1A.201005.004.A1`) are settled; checklist §11 formal ticks and
  the §12 sign-off remain open (see §4).
- **OEM-unlock availability (Gate 9).** `ro.oem_unlock_supported=1`
  but `sys.oem_unlock_allowed=0` at last readback: the toggle
  exists on this unit (no Verizon-style absence). The owner
  confirmed 2026-12-20 (D.7) that *OEM unlocking* is now enabled in
  Developer options — **no new ADB/fastboot readback was performed
  for D.7** (previous readback: `allowed=0`); re-check
  `sys.oem_unlock_allowed=1` read-only at execution time (§8).
  ABL fastboot `getvar` is minimal (D.2: only `product` answered;
  `unlocked`/`current-slot`/`version-bootloader` unavailable), so
  toggle state is read from the Android prop, not getvar.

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

**Current status: 4/50 ticked, 46 open** (`tools/verify_backup.sh`
PASS, host-only). Verified 2026-12-20 (commit `b09c5b7`): S1
photos/videos copied with equal counts + spot-decode (3/4), S2
Download/Documents/Books/Librera/Audiobooks top-level files copied
with equal counts (1/3), contacts `.vcf` generated and count-verified
(57 VCARDs / 70 numbers; S3 formal tick still pending account-sync
verification). Destination:
`/mnt/data/backup-pixel2xl-2026-12-20/` on P53 (mode 700). **Owner
scope was files only — the phone Music folder is explicitly excluded
and was not copied.** Still open: second independent photo copy,
app-internal documents, sample-render checks, contacts account-sync,
messages, call history, app data (WhatsApp etc.), accounts/2FA
recovery codes, authenticator migration, eSIM/carrier info, Wi-Fi
passwords, final verify-by-opening pass, §0/§10/§11 formal ticks and
§12 sign-off. Gate 7's criterion is met via the §7 partial-sacrifice
declaration for everything in this remainder (owner typed
acknowledgement 2026-12-20, §7); the checklist itself remains 4/50
and no remaining category is thereby marked backed-up. The checklist explicitly does not authorize an unlock; it
only records that backups were made and verified by opening the files.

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
  (D.5, 2026-12-20: durable copy on the fastboot host P53 at
  `/mnt/data/taimen-factory/`, SHA-256 re-verified there via
  `tools/verify_backup.sh` with `FACTORY_ZIP=` PASS; the
  `/tmp/opencode/taimen-factory/` copy is ephemeral staging only,
  and ABL-dead recovery remains unsecured per plan §8.2). Factory scripts were listed/read only, never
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
  downloaded + SHA-verified on lasting storage (D.5: done on P53,
  see above), `adb`/`fastboot` tooling is present on P53
  (`android-tools`, used for D.1/D.2 and the backup), and the
  serial-free diagnostics are ready (CDC ACM primary; shim FB0 dots
  + ramoops fallbacks; cereal/UARTDM optional fallback only, not
  required). The plan on paper is DONE; ABL-dead recovery capability
  remains unsecured by design (above).

## 6. GO criteria (all must hold; mapped to hardware-readiness gates)

No box below may be ticked on assumption. Each maps to
[`docs/hardware-readiness.md`](hardware-readiness.md); gate numbers
are cited so the owner can audit the evidence behind each line.

Pre-unlock gates — must be DONE before signing GO:

- [x] **Gate 7 — Backup complete or device declared sacrificial.**
      `docs/backup-checklist.md` §0–§12 fully ticked/verified, or the
      sacrificial-device declaration signed in §7. (Status: met via
      the declaration alternative — checklist itself remains 4/50;
      owner typed acknowledgement 2026-12-20, §7; remainder per §4.)
- [x] **Gate 8 — LineageOS-vs-stock discrepancy resolved.** Fresh
      read-only re-check (`docs/debugging.md` Phase C set) appended,
      dated and sanitized to `device/hardware-report.md`; the
      resolution (stock / lineage / other slot-device) written down
      and the recovery build re-chosen from the resolved identity.
      (Status today: RESOLVED substantively by D.1 stock verdict;
      formal §11 ticks + §12 sign-off remain.)
- [x] **Gate 9 — OEM unlockability proven.** Phase D `fastboot
      getvar` set collected after explicit reboot consent
      (`docs/debugging.md` Phase D): `unlocked=[no]`,
      `current-slot` consistent with the `_b` fallback plan, and the
      OEM-unlocking toggle confirmed present/available on *this*
      unit (Verizon exclusion). (Status: met on owner confirmation —
      D.2 getvar done; ABL answers only `product`. `supported=1`
      (read), previous `allowed=0`, owner confirmed 2026-12-20 that
      OEM unlocking is now enabled (D.7; no new readback in D.7).
      Execution-time read-only `allowed=1` re-check remains in §8.)
- [x] **Gate 6 (possession) — Recovery capability in hand.** Resolved-
      build factory image downloaded + SHA-256 verified on durable
      storage (not only `/tmp`; D.5 durable P53 copy verified),
      `adb`/`fastboot` available, serial-free diagnostics in place
      (CDC ACM/FB0/ramoops; cereal optional only). (Plan: DONE.)

Pre-unlock risk acceptance — owner explicitly accepts, or the item
is landed first:

- [ ] **Gate 5 — Serial-free first-light risk accepted.** C.9–C.12
      are landed and VM-built (QEMU EL1 PASS), but DWC3 CDC ACM
      enumeration and the FB0/ramoops fallbacks are HW-unproven:
      the first boot may produce no USB device at all (§2). The
      owner accepts this blind-first-boot risk; cereal/UARTDM is
      optional fallback only, not a prerequisite. Per-risk decision
      form: [`docs/gate345-risk-audit.md`](gate345-risk-audit.md)
      (unsigned).
- [ ] **Gates 3/4 — Blind-first-boot risk accepted.** Owner accepts
      that ABL codec, load/DTB PAs, entry EL and cache state are
      unknown until the P1/P2/P0 probes measure them, and that the
      first `fastboot boot` attempts may simply produce no marker.
      (Status today: PENDING by construction — probe-only items;
      the acceptance, not the measurement, is due before GO.
      Per-risk decision form:
      [`docs/gate345-risk-audit.md`](gate345-risk-audit.md)
      (unsigned).)

Host gates already DONE (no action; recorded so the packet is
complete — see `docs/hardware-readiness.md` Gates 1–2):

- [x] **Gate 1 — TAIMEN kernel boots in QEMU** (C.7/C.8, host scope).
- [x] **Gate 2 — Bootimg builder tested** (C.8, host scope; ABL
      acceptance is Gate 3 above).

Any pre-unlock box unticked at signing ⇒ the decision is NO-GO,
whatever is written in §7.

## 7. Decision

**Recommendation (current default): NO-GO for execution.**
Data-loss consent is now documented (§7 acknowledgement below;
Gate 7 met via declaration, Gates 6/8/9 met per §6), but this D.7
audit is **not** an execution release: the §7 GO box, the Gate 5 /
Gates 3/4 risk acceptances, and the renewed consent line are still
unsigned, and Gate 5's serial-free first-light enumeration remains
HW-unproven. D.5 done; D.6 owner-confirmed enabled (no D.7
readback); next step is a separate final owner decision (D.7
signing), then the §8 sequence only on renewed consent.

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

> Partial-sacrifice declaration (relied on for the Gate 7 remainder):
> the backed-up scope (backup checklist 4/50: photos/videos,
> documents/downloads, contacts `.vcf` — phone Music intentionally
> excluded) is preserved on the P53. Everything else on the device
> is consciously waived and will be irretrievably lost at unlock:
> messages (SMS/RCS/messenger), WhatsApp and other app data and
> sessions, accounts' on-device state, 2FA recovery codes not
> migrated, authenticator data not migrated, eSIM/carrier state,
> saved Wi-Fi passwords, app-internal documents, and the phone
> Music folder. I accept total loss of all userdata beyond the
> backed-up scope.
>
> Declaration applies: ☑ yes ☐ no

**Owner acknowledgement (typed, given in conversation 2026-12-20;
no handwritten signature is claimed or invented here):**

> Ja, ich akzeptiere, dass beim Bootloader-Unlock sämtliche noch
> nicht gesicherten Daten auf meinem Pixel 2 XL unwiederbringlich
> gelöscht werden.

Scope as enumerated above (messages, WhatsApp/app data and
sessions, accounts, 2FA recovery codes and authenticator data not
migrated, eSIM/carrier state, Wi-Fi passwords, app-internal
documents, phone Music). The owner also confirmed 2026-12-20 that
"OEM unlocking" is enabled in Android Developer options (previous
readback `sys.oem_unlock_allowed=0`; **no new ADB/fastboot readback
was performed for this D.7 documentation step**). This
acknowledgement records data-loss consent only — it is not the §7
GO signature and not a renewed execution consent (the last line
below remains unsigned).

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
   per `docs/debugging.md` Phase D (D.2 result: ABL TMZ30m answers
   only `product`; `unlocked`/`current-slot`/`version-bootloader`
   are unavailable — toggle state comes from Android
   `sys.oem_unlock_allowed`, D.6). Never `unlock`/`flash`/`erase`/
   `set_active`/`oem` in this phase. Stop and
   return to NO-GO if Gate 9 fails (toggle unavailable / Verizon
   unit / slot inconsistent with the fallback plan) — before any
   wipe has occurred.
2. **Unlock (renewed consent, §7 last line).** With the on-device
   OEM-unlocking toggle enabled (owner-confirmed 2026-12-20;
   re-check `sys.oem_unlock_allowed=1` read-only first):
   `fastboot flashing unlock`.
   This wipes userdata (§3). Standard unlock only — never
   `unlock_critical`.
3. **Probes P1/P2/P0 (dummy payloads, RAM-only).** Stock-v0-header
   images varying ONE thing each, via `fastboot boot` only
   (`docs/hardware-test-plan.md`): **P1** gzip kernel field +
   appended stock DTB; **P2** LZ4-frame field + appended DTB;
   **P0** raw field + appended DTB (P3 legacy LZ4 expected-reject
   confirms frame-only). Payload prints tag + `x0..x3`,
   CurrentEL, SCTLR, own PC, DTB magic/totalsize, `/chosen`
   cmdline + initrd bounds to UARTDM (only if a cereal cable is
   attached — optional fallback) and to ramoops `0xb0000000`, then
   spins. Serial-free pass = ramoops dump after warm reset (FB0
   dots are shim-only, step 4, not in the probes). Record the
   measured contract: codec
   set, load PA, DTB PA, EL, cache state, initrd bounds.
4. **Shim boot (only on the probe-winning codec).**
   Image-header shim + OpenBSD payload via `fastboot boot`, per
   `docs/hardware-test-plan.md` §"Shim-on-device sequence": expect
   shim FB0 splash dots → DWC3 CDC ACM enumeration on the host
   (`dmesg`, `/dev/ttyACM*`) → kernel output on the CDC ACM console
   (serial-free primary; UARTDM/cereal optional fallback only).
   Triage: no marker →
   codec/PA issue, back to probes; marker + hang → DTB/memory-map
   issue; kernel prints then panic → driver/clock issue
   (GCC/BLSP next). Still no flashing — every experiment stays
   `fastboot boot` (RAM, non-persistent) with the stock slot
   untouched as fallback, per `research/recovery-plan.md` §3/§6.

Anything beyond this sequence — flashing any partition, slot
changes, a custom `vbmeta --flags 2`, relocking — needs its own
separate owner authorization and is out of scope for this packet.
