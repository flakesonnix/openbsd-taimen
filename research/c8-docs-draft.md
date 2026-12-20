# C.8 documentation draft — ready-to-paste sections (TAIMENRD build+boot)

Status: DRAFT, read-only research output. Base tree: HEAD `6c59c01`
(Phase C.7) + untracked `kernel/TAIMENRD`. **Do not paste until every
`[FILL FROM A5]` placeholder is resolved** from the C.8 build/boot
agent's verified artifact + log.

Placeholders used below:

- `[FILL FROM A5: binary size/SHA256]` — `bsd.rd`/TAIMENRD ELF size (B)
  and SHA-256 from the VM build.
- `[FILL FROM A5: config delta]` — exact rd-root line landed in
  `kernel/TAIMENRD` (see blocker in Conflict list #1).
- `[FILL FROM A5: boot markers/log]` — exact serial markers reached and
  fixture log path (expected `tests/fixtures/taimenrd-qemu-boot.log`).
- `[FILL FROM A5: miniroot size]` — embedded miniroot size, if reported.

---

## 1. Paste into `docs/boot-shim.md` — new "Phase C.8" section

Insertion point: immediately after the C.7 section ends
(`docs/boot-shim.md:194`, "…this C.7 binary includes the fix).") and
before `## Phase C.3 implementation status` (`:196`).

<!-- PASTE BLOCK 1 START -->

## Phase C.8 — TAIMENRD: own ramdisk-root kernel through the shim (verified in QEMU)

Own TAIMENRD `bsd.rd` ([FILL FROM A5: binary size] B, SHA256
`[FILL FROM A5: SHA256]`, built in the OpenBSD 8.0 VM from repo
`kernel/TAIMENRD` + `kernel/qcuartdm.c`; config delta vs TAIMEN:
[FILL FROM A5: config delta — expected `config bsd root on rd0a swap
on rd0b`, embedded miniroot [FILL FROM A5: miniroot size]]) boots
through the shim on QEMU `virt` to the installer prompt:
`root on rd0a`, `(I)nstall, (U)pgrade, (A)utoinstall or (S)hell?`
[FILL FROM A5: boot markers/log — confirm exact lines + fixture path].

This supersedes the C.7 terminal state (`root device:` prompt, generic
root) and the C.7 note that "installer prompt requires stock `bsd.rd`":
the installer prompt is now reached from our own rd-root kernel on
QEMU; stock `bsd.rd` (C.4) remains only the historical first proof.
Raw ELF size vs the 40 MiB boot partition: [FILL FROM A5: size] B
(fits, [FILL FROM A5: slack]).

Unchanged limits: QEMU `virt` has no MSM UARTDM (`qcuartdm` cleanly
skipped, PL011 console — as C.7), so this is **not** a UARTDM hardware
test. Still gated on post-unlock probes: ABL load/DTB PAs, entry EL,
accepted kernel-field codec (P1/P2/P0), UARTDM clock state; GCC
clocks/TLMM remain future work. Shim unchanged in C.8 unless A5 states
otherwise [FILL FROM A5: shim diff — expected "none"].

<!-- PASTE BLOCK 1 END -->

---

## 2. Paste into `docs/bringup-roadmap.md` — C.8 bullet

Insertion point: with the C.7 bullet (`docs/bringup-roadmap.md:43-47`).
Preferred minimal edit: (a) amend the C.7 bullet's last sentence, then
(b) insert the C.8 bullet immediately after it. Amended C.7 tail:

> Cast audit `research/fdt-cons-audit.md`. Next (C.8): TAIMENRD
> ramdisk-root kernel (see below); GCC clocks/TLMM for UARTDM deferred
> past C.8, then hardware probes after explicit unlock decision.

(replacing current `:46-47`: "Next (C.8): GCC clocks/TLMM for UARTDM,
then hardware probes after explicit unlock decision.")

<!-- PASTE BLOCK 2 START -->

- ✅ Phase C.8 TAIMENRD first boot: own rd-root kernel
  (`[FILL FROM A5: binary size]` B, SHA256 `[FILL FROM A5: SHA256]`,
  VM-built from `kernel/TAIMENRD`;
  [FILL FROM A5: config delta]) through shim in QEMU virt →
  `root on rd0a` → installer prompt
  ([FILL FROM A5: boot markers/log]). Supersedes C.7 `root device:`
  terminal state and its "installer prompt requires stock `bsd.rd`"
  note. Next: hardware probes after explicit unlock decision;
  GCC clocks/TLMM for UARTDM deferred (was labelled C.8 in C.7 bullet).

<!-- PASTE BLOCK 2 END -->

Optional tidy (same commit OK, note in commit body): the C.7 bullet
currently sits before C.5/C.6 (`:43-53`); moving it below C.6 restores
chronology. Not required for correctness.

---

## 3. Paste into `docs/boot-process.md` — correction candidates

### 3a. rd-root / ramdisk-field line

Replace `:41-42`:

> - ramdisk field = OpenBSD `bsd.rd` ELF (bounds via ABL-patched
>   `/chosen linux,initrd-start/end`)

with:

<!-- PASTE BLOCK 3a START -->

- ramdisk field = **raw (uncompressed) TAIMENRD ELF** — our own
  rd-root kernel (`config bsd root on rd0a …` [FILL FROM A5: config
  delta], embedded miniroot), built in the OpenBSD VM (Phase C.8);
  stock `bsd.rd` was the C.4 QEMU reference only. Bounds via
  ABL-patched `/chosen linux,initrd-start/end`; the shim ELF-loads
  this field directly (no gunzip in the shim — `boot/shim_main.c`).

<!-- PASTE BLOCK 3a END -->

And replace the budget clause at `:68-69`:

> Kernel work stays ramdisk-only until UFS works (40 MiB fits gzipped
> `bsd.rd` **[VERIFY]**); `fastboot boot` is the iteration loop.

with:

<!-- PASTE BLOCK 3b START -->

- Kernel work stays ramdisk-only until UFS works (40 MiB fits raw
  TAIMENRD: [FILL FROM A5: binary size] B — QEMU-verified in C.8;
  on-device `fastboot boot` codec choice still probe-gated);
  `fastboot boot` is the iteration loop.

<!-- PASTE BLOCK 3b END -->

### 3b. Shim bootargs line

Replace/annotate `:44-46`:

> Shim: save ABL DTB → ELF-load ramdisk kernel → patch DTB copy
> (bootargs, `stdout-path`→`serial@c1b0000`, keep
> `/memory`+`/reserved-memory` verbatim) → polled UARTDM + ramoops
> logging → jump `x0=esym, x1=0, x2=DTB PA`.

with (implemented-vs-design split; verified against
`boot/shim_main.c:133,286-313`):

<!-- PASTE BLOCK 3c START -->

Shim v0 (implemented): save ABL DTB → ELF-load ramdisk kernel →
patch the ABL DTB **in place, `/chosen/bootargs` only** — overwrite
with literal `"bsd"` when the property is present and ≥4 B, otherwise
leave it untouched (QEMU logs `shim: bootargs: (none)`); no DTB
copy-to-scratch and no `stdout-path` patch yet (design targets in
`docs/boot-shim.md`) → polled UARTDM + ramoops logging → jump
`x0=esym, x1=0, x2=DTB PA`. `/memory` + `/reserved-memory` are never
touched by the shim and stay verbatim.

<!-- PASTE BLOCK 3c END -->

---

## 4. Conflict / stale-statement list

Severity: **BLOCKER** = must resolve before paste; **FIX-IN-C.8** =
address in the C.8 docs commit; **HISTORICAL** = point-in-time text,
leave or cross-ref; **ORDERING** = cosmetic.

1. **BLOCKER — `kernel/TAIMENRD` not yet differentiated.**
   At draft time `kernel/TAIMENRD` is untracked and byte-identical to
   `kernel/TAIMEN` (`diff` clean): `config bsd swap generic`
   (`kernel/TAIMENRD:72`, "no default rd root yet" `:11`). C.8 paste
   blocks assume an rd-root delta (`root on rd0a…`). A5/lead must land
   the real config + build first; fill `[FILL FROM A5: config delta]`
   from that diff, not from expectation.
2. **FIX-IN-C.8 — C.7 "installer prompt requires stock `bsd.rd`" now
   superseded.** `docs/boot-shim.md:182-184` + roadmap C.7 bullet
   (`docs/bringup-roadmap.md:43-47`). Superseded *iff* A5 log shows
   TAIMENRD reaching `(I)nstall…`. Paste blocks 1/2 already state the
   replacement; also amend/annotate C.7 text rather than silently
   rewriting history (e.g. "(superseded by C.8)" suffix).
3. **FIX-IN-C.8 — Roadmap C.7 "Next (C.8): GCC clocks/TLMM…"**
   (`docs/bringup-roadmap.md:46-47`). C.8 scope is TAIMENRD; GCC/TLMM
   deferred. Amended sentence supplied in §2. Conflict if left: two
   different "C.8"s in one file.
4. **FIX-IN-C.8 — `docs/boot-process.md:68-69` "gzipped `bsd.rd`
   [VERIFY]".** Shim loads *uncompressed* ELF from the ramdisk field
   (`boot/shim_main.c:1-3,315`); nothing gunzips it. "Gzipped" is
   wrong for the current shim (gzip applies to the ABL kernel-field
   codec probe, `:39-40`). Replacement in §3a/3b. Note: if A5 ships a
   compressed ramdisk payload, the shim needs inflate first — flag,
   don't paper over.
5. **FIX-IN-C.8 — `docs/boot-process.md:44-46` reads as done.**
   "Patch DTB copy (bootargs, stdout-path→…)" + title-line design
   text imply DTB copy/stdout-path exist. Implemented shim patches
   in place, bootargs-only (`boot/shim_main.c:299-313`; absent
   bootargs → untouched, `:286-297`). Replacement in §3b. Mirrors the
   same description in `docs/boot-shim.md:75-77,221-225` (C.3 gaps) —
   those are correctly framed as gaps there; boot-process.md is not.
6. **FIX-IN-C.8 — `docs/boot-shim.md:227` (C.3 "Known gaps" #5)**:
   "`bsd.rd` payload build … TAIMEN config from RAMDISK" listed as
   open. Post-C.8 this is done host-side (QEMU); device `fastboot
   boot` payload acceptance remains probe-gated. Annotate, don't
   delete (C.3 section is historical, grouped at file end `:196`).
7. **HISTORICAL — `docs/boot-shim.md:174-176`** (C.6 "Not yet done:
   TAIMEN bsd boot-tested…") superseded by C.7 directly below
   (`:178-188`). Point-in-time; optional "(done in C.7/C.8)"
   cross-ref suffix.
8. **HISTORICAL — `docs/boot-shim.md:120-122`** (C.4 "Remaining for
   device (unchanged): Image-header wrapper…") — wrapper + builder
   landed in C.5 (`:136-141`); ABL `text_offset`/codec acceptance
   still probe items. Leave as C.4 snapshot; C.5 text already
   corrects it.
9. **STALE (pre-existing, not C.8-caused) — `docs/boot-shim.md:1`**
   title "Phase E, not yet implemented": shim implemented since C.3.
   `:82` "header cloned from stock (likely v1)" contradicts verified
   v0 (`:24,50`); `:38-47` mixes C.2-era `[VERIFY]`/`[TODO]` codec +
   Image-header items since partially resolved in C.5. Recommend a
   separate tidy commit; C.8 commit should not silently rewrite
   C.2/C.3 history.
10. **STALE (pre-existing) — `docs/boot-process.md:37-38`** "header
    cloned from stock — unpack and record first **[VERIFY ON
    DEVICE]**" vs verified-offline v0 at `:53-60` (C.2). Internal
    inconsistency; fix opportunistically, not a C.8 blocker.
11. **STALE (wording) — roadmap M3 `docs/bringup-roadmap.md:84`**
    "Shim v0 → stock `bsd.rd`…" and risks `:125` "`bsd.rd` vs 40 MiB
    budget". Post-C.8 candidate payload is TAIMENRD; budget partially
    closed host-side once A5 size lands, still **[VERIFY]** on device.
    One-line updates recommended in C.8 commit if lead wants M3/M-risks
    touched; otherwise track as follow-up.
12. **ORDERING —** `docs/boot-shim.md` runs C.4→C.5→C.6→C.7→C.3
    (`:102,126,158,178,196`); roadmap runs C.4→C.7→C.5→C.6
    (`:37,43,48,54`). Paste blocks above assume insertion after C.7
    in both files (minimal diff). Reordering = separate tidy;
    do not renumber phases in the C.8 commit.

Open items C.8 does **not** close (keep explicit in pasted text):
ABL load/DTB-scratch PAs, entry EL, kernel-field codec (P1/P2/P0),
DTB copy-to-scratch + `stdout-path`, UARTDM clock/tty wedge,
GCC/TLMM, unlock decision. TAIMENRD QEMU success ≠ device boot.

---

## 5. A5 fill-in checklist (for lead before paste)

- [ ] Final `kernel/TAIMENRD` diff vs `kernel/TAIMEN` (rd-root line,
      miniroot options) — resolves Conflict #1.
- [ ] Artifact: path, size (B), SHA-256 (full), VM build provenance.
- [ ] Boot log fixture path + exact markers (`root on rd0a…`,
      `(I)nstall…` prompt, kernel banner `OpenBSD 8.0 (TAIMENRD)`?).
- [ ] 40 MiB arithmetic: raw size vs 41943040 B partition (+ slack).
- [ ] Shim/config diffs in C.8 = expected "config/build only, shim
      unchanged" — confirm or adjust Paste Block 1 last paragraph.
- [ ] Re-verify no other C.8 change (regression suite case added?)
      needs a roadmap/shim mention.
