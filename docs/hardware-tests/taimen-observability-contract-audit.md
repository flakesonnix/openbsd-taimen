# Observability contract audit — what each diagnostic channel can prove (host-only, 2026-12-20)

Purpose: before any mini-probe implementation, pin down exactly
which failures remain invisible on each channel, so the first
real RAM boot cannot end in uninterpretable silence. Host-only:
no device was contacted for this audit. Evidence: repo docs
(`docs/usb-debugging.md` §3/§4, `research/usb-c-serial.md` F1,
`docs/hardware-tests/taimen-early-probe-feasibility.md`,
`taimen-2026-12-20-p1-instrumentation-audit.md`, the Android
characterization) — external kernel-source fetches were
unavailable in this environment (HTTP 404 via proxy), so
Android ramoops internals are classified from local evidence
and explicitly UNKNOWN where the local record is silent.

Channel vocabulary used below: **VISIBLE** (host/owner can
actually observe it under the stated setup), **INVISIBLE**
(physically no signal), **PARTIAL** (signal exists but is
ambiguous or conditional), **UNKNOWN** (not established).

## Q1: Can ramoops records be read back after a warm reset?

**UNKNOWN — not demonstrated anywhere yet.** Documented facts:

- The shim's late record (current source) is documented in
  `docs/usb-debugging.md` §3 with the same caveat: warm reset
  only, cold boot may clear it **[VERIFY on device]**, readback
  *"needs a next-boot reader (probe/kernel ramoops support)
  that knows the PA from DTB … do not hardcode"*.
- Readback sub-paths, honestly separated:
  1. **Android pstore after rebooting stock Android** —
     whether `/sys/fs/pstore/console-ramoops-0` (or similar)
     is shell-readable under SELinux and whether a custom
     record at region offset 0 survives Android's ramoops
     initialization is **UNKNOWN** (DT values denied in A05;
     no pstore listing was attempted in the characterization;
     no local kernel source evidence). This is a two-minute
     *read-only* test in a future authorized characterization
     step (`ls`/head of `/sys/fs/pstore` as shell) — it needs
     no probe boot and should be done before relying on this
     path.
  2. **Second-stage probe reader**: warm-reset back into ABL,
     boot a reader probe that inspects the region and reports
     via UART/FB0. Feasible by construction (region address
     re-derived from the same DTB), but it is a second
     authorized boot and inherits every channel problem of
     the first. Viable fallback, not primary plan.
  3. **Kernel reader**: once OpenBSD boots far enough, its
     future ramoops/pstore support could read the record —
     circular for first-light purposes.
- Conclusion: design the probe so ramoops is **write-and-hope
  evidence**, never the sole channel. Any PASS criterion that
  needs ramoops content must name its readback path explicitly.

## Q2: Can Android overwrite existing ramoops records?

**UNKNOWN (specifics), risk is real (design-level).** The
region is Android's pstore persistent RAM (`ramoops_region`
2 MiB + meta 4 KiB). By construction the Android ramoops
driver owns this memory at every Android boot: persistent-RAM
drivers conventionally (re)initialize buffer headers/state on
probe while preserving *log data* semantics for their own
record format — a foreign struct at offset 0 sits exactly
where driver-owned header/state lives. Whether the custom
record survives byte-identical is **not established**; the
meta region (`ramoops_meta_region@affff000`) existing at all
implies Android-side persistent-state management of the zone.
Treat survival as *unlikely to be guaranteed*, possibly
partial (later offsets survive better than offset 0). Design
consequence: put the record checksum + stage fields in the
*last* bytes written and redundant magic at two offsets
(e.g. record start and start+4096) so partial survival is
detectable; never interpret a half-overwritten record as data
(checksum gate, feasibility T9/T10).

## Q3: Is FB0 reliable enough without known bpp?

**PARTIAL — a liveness/stage channel, not a data channel.**

- Known: splash region static `9d600000/0x2400000`; Android
  framebuffer 1440×2880 (A17/A18); stride 1472 px (A18);
  DRAM bpp/channel-order UNKNOWN (A16); DPU scanout state
  during fastboot-payload execution UNKNOWN; UBWC use in the
  splash buffer UNKNOWN.
- Robust pattern: first 256+ bytes filled `0xFF` is non-black
  under RGB/BGR at both 24 and 32 bpp (lane order only changes
  hue, not luminance visibility), *provided* the DPU is
  scanning that buffer and it is linear. At angles/UBWC it
  may smear or vanish — absence of dots never proves absence
  of execution.
- Stage encoding without format knowledge: place 256 B `0xFF`
  blocks at byte offsets 0, 1024, 2048, 3072 (all inside row 0
  at both 24bpp×1472=4416 B and 32bpp×1472=5888 B strides);
  the *count* of visible blocks encodes stages 1–4, and a
  byte-lane calibration block (FB0b pattern from
  `docs/usb-debugging.md` §4) at offset 4096 doubles as the
  format discriminator. This upgrades FB0 from binary
  liveness to a ~2-bit stage readout + format calibration,
  still eyeball-only.
- Safety: writes only inside the validated splash region
  (same gate as ramoops); no display registers touched.

Classification: **OPTIONAL-PARTIAL**. Never sole channel;
never a PASS criterion by itself.

## Q4: UARTDM with bounded polls — dead-clock behavior

**Feasible and necessary.** Repo evidence (`research/
usb-c-serial.md` F1): with the GCC clock dead, *"register
reads return 0 / SR never sets TX_EMPTY|TX_READY"* — i.e.
APB reads complete and return zeroes (no evidence of a
bus-level hang on this interconnect). Consequences:

- Unbounded poll (current shim `boot/uart.c:143-160`): first
  `TX_EMPTY` wait spins forever on zero reads → hang before
  any marker. This is the current shim's F1 shape.
- Bounded poll (iteration cap per char, then drop and
  continue): zero-reads exhaust the cap and output is lost,
  but execution proceeds to the next stage — markers already
  written (FB0/ramoops) remain the evidence. The kernel-side
  path already uses a 100k-poll bound (F1 note); the probe
  should use a similar per-char cap.
- All-ones reads (alternative dead-bus behavior): TX_READY
  bit reads 1, polls pass instantly, bytes vanish into a
  dead FIFO — bounded or not, output is lost but flow
  continues. Either way bounded polls convert "hang" into
  "dark but progressing", which the other channels then cover.
- Residual un-boundable case: a bus read that never completes
  (interconnect hang) would stall the first poll regardless
  of counting. No local evidence suggests this on MSM APB;
  it is mitigated structurally by doing FB0/ramoops markers
  *before* the first UART access, so even that pathological
  hang happens after the visible markers.
- Pinmux/DMEN/TX_ENABLE leftovers (F2/F9/F10 in repo research)
  produce silent-but-flowing UART: bounded polls don't hang,
  output simply never reaches a tap. Same handling.

Design rule: **no unbounded poll anywhere in the probe;
markers before first UART byte; UART is best-effort logging.**

## Q5 + Q6: Error-path × channel matrix

Setup assumed: mini-probe per feasibility §4 (snapshot →
bounded walk → validated FB0/ramoops flush → bounded UART →
spin), **no cereal tap** unless stated. UART column = with tap.

| Error path | Host fastboot result | UARTDM (with tap) | UARTDM (no tap) | FB0 dots | Ramoops write | Ramoops readback |
|---|---|---|---|---|---|---|
| Codec rejected by ABL | **VISIBLE** (FAILED) | — (never entered) | — | INVISIBLE (never ran) | none | — |
| Probe entry OK, snapshot taken | PARTIAL (OKAY return; USB drop on jump is weak evidence) | VISIBLE (full log) | INVISIBLE | VISIBLE* (stage-1 block, if DPU scanning) | after gate | UNKNOWN (Q1/Q2) |
| DTB magic/header invalid | PARTIAL (OKAY, then silent hang) | VISIBLE (`die` reason) | INVISIBLE | INVISIBLE (no validated region yet) | **none by design** (no validated region) | — |
| DTB truncated mid-walk | PARTIAL (as above) | VISIBLE (die reason) | INVISIBLE | PARTIAL (only if splash already validated before truncation point — ordering: walk collects regions before deeper validation, so possible) | PARTIAL (only if gate passed before truncation) | UNKNOWN |
| `/memory` missing or `0/0` | PARTIAL | VISIBLE (stage record) | INVISIBLE | **INVISIBLE by design** (containment gate fails) | **none by design** | — |
| Initrd props missing/invalid | PARTIAL | VISIBLE (distinct die codes) | INVISIBLE | VISIBLE* (stages before initrd check flushed) | VISIBLE* (record with initrd=ABSENT sentinel, if gate passed) | UNKNOWN |
| Success marker (all validated) | PARTIAL | VISIBLE (full dump) | INVISIBLE | VISIBLE* (stage blocks + calibration) | VISIBLE (valid checksum record) | UNKNOWN |
| Warm reset → readback attempt | — | VISIBLE (reader probe prints record, 2nd boot) | INVISIBLE | PARTIAL (reader can repaint result as dots) | (already written) | **UNKNOWN** via Android pstore; PARTIAL via reader-probe relay |

\* FB0 "VISIBLE" is conditional on DPU scanout + linear buffer
(Q3); treat as PARTIAL in any PASS criterion.

Definite blind spots without cereal (Q5): every distinction
that only the UART log carries — die *reason* among
DTB-truncated vs initrd-invalid vs region-gate failures when
FB0/ramoops are gated off; PC/x1–x3 values (FB0/ramoops only
help if their gates passed); and any hang *before* the region
gate (bad magic, `/memory` 0/0). With the stage-block FB0
encoding, the post-gate stages collapse to a visible count;
pre-gate failures remain a single "no dots" class — which is
itself a distinguishable result (codec/entry worked, walk
failed early) *only if* the host-side fastboot accept preceded
it.

Per-phase channel availability (Q6), condensed:

| Probe phase | Fastboot host | UARTDM+tap | FB0 | Ramoops |
|---|---|---|---|---|
| Entry snapshot (asm, pre-MMIO) | — | — (not yet printed) | — (not yet flushed) | — (not yet flushed) |
| FDT header/walk | accept only | ✔ | only after region validated | only after region validated |
| Memory/initrd verdicts | — | ✔ | ✔* if gate passed | ✔ if gate passed |
| Die/complete spin | — | ✔ (reason) | ✔* (stage count frozen) | ✔ (stage+die code, if written) |
| After warm reset | device mode change | reader-probe only | reader-probe can repaint | UNKNOWN (pstore) / relay |

## Design consequences (binding for any future implementation)

1. Markers before UART. First action after the snapshot is
   region discovery; FB0 stage blocks + ramoops flush happen
   *before* the first `uart_putc`. UART gets iteration caps.
2. Stage increments flush at every gate transition
   (entry → fdt-ok → memory-ok → initrd-verdict), so the
   frozen stage count is readable from FB0 blocks and, if it
   survives, the ramoops record — including on die paths
   after the gate.
3. Pre-gate failures are UART-only by necessity; accept and
   document that class explicitly (matrix above) instead of
   pretending coverage.
4. Ramoops record redundancy: magic at two offsets, checksum
   last, fields ordered so early fields (stage/die) sit at
   higher offsets less likely to be the first bytes Android
   reinitializes — placement is a guess until Q2 is tested;
   checksum decides trust either way.
5. FB0 calibration block (byte lanes) rides along on the
   success flush path, turning the first visible boot into a
   format measurement for all later boots.
6. Readback test owed (future authorized read-only step, no
   probe needed): `ls`/`head` `/sys/fs/pstore` as shell under
   stock Android to answer Q1/Q2 permissions/survival
   *before* the probe design relies on either. Until then:
   **ramoops readback = UNKNOWN, FB0 = PARTIAL, UARTDM+tapped
   = the only fully readable channel, host fastboot result =
   codec-only.**

## Closing confirmation

Host-only audit; no device command, no implementation, no
build. External ramoops/pstore sources were unavailable in
this environment (HTTP 404), so Android-side overwrite and
permission behavior is classified UNKNOWN rather than asserted.
Gate 3/4/5 + ABL/EDL and §7 remain unsigned; unlock remains
NO-GO; P1 and the mini-probe remain BLOCKED.
