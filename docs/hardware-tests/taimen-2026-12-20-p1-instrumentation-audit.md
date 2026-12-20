# P1 probe instrumentation audit (host-only, 2026-12-20)

Question: if P1 is booted one day, what will we actually be able
to tell from the result — and what will be indistinguishable
silence? This audit is static: probe-assembly source
(`tools/make_probes.py`), the manifest on mireo, and **the stub
binary extracted from the as-built probe images themselves**
(P0 kernel field verbatim; P1 gzip-decompressed — byte-identical,
SHA-256 `7ad07e76f266ef0df4db14f3fd68adcaa9c0df5a5033efe667718a2263bf6d0a`
= manifest `stub_sha256`). Disassembly via cross-`objdump`.
No device command, no rebuild, no boot.

## What P1 actually is (as built)

- Image: `mireo:~/taimen-c3/probes/probe_p1_gzip.img`
  (SHA-256 `184750891f…711267013`, 41,943,040 B): bootimg v0,
  kernel field = gzip(stub) ‖ donor DTB, **ramdisk field empty**.
- Stub = `boot/shim-image.bin` from the mireo repo mirror at
  probe-build time (manifest `stub_file`), 7,424 B — an older
  shim build, **not** the current `boot/shim_main.c` (current
  shim-image built in CI was 10,608 B and additionally has the
  C.11 reserved-aware placement, C.12 RAMOOPS record, C.13 FB0
  dots and the GCC poke). The probe is therefore a *shim*, not a
  dedicated register-printing stub: there is no `ABL-PROBE-P1`
  string in the stub binary (tag exists only in manifest/bootimg
  metadata), and no PC/x1–x3 printouts anywhere in it.
- Donor DTB = `/tmp/taimen-base.dtb` (392,041 B) — the **base**
  DTB alone, not the merged tree. Base `/chosen` carries only
  `bootargs` + `stdout-path` (verified in the base decompile:
  zero `linux,initrd-*` properties), and base
  `/reserved-memory` has 14 children (vs 20 merged).
- UART: disassembly shows the stub's `putc` polling/writing
  `0xc1b0000` (movk `#0xc1b, lsl #16` sequences in the UARTDM
  routines) — the stub was built `UART=UARTDM`, i.e. its log
  goes to the real BLSP2 UART2, visible only on a cereal tap.

## The seven audit questions, answered for the as-built P1

### 1. Does P1 reliably recognize the passed DTB? — PARTIAL

Entry saves `x0` (`mov x19, x0` at stub+0x40) and prints
`shim: dtb_pa=0x…`, then validates FDT magic, totalsize
(≥ header, ≤16 MiB sanity), version, struct/strings bounds
(string table in the binary lists each die reason). That part
is reliable *on a UART tap*. Two caveats: (a) it prints nothing
about x1–x3 (never read back); (b) the DTB it walks in the probe
image is the *donor base DTB appended by ABL's loader*, i.e. the
tree ABL actually hands over is what gets walked only if ABL
passes that appended copy via x0 — the very Gate-4 unknown.
A bad-magic/short DTB dies with a named reason (UART only).

### 2. Output for PC, EL, SCTLR, x0–x3? — PARTIAL (UART only)

Present in the stub's string table and emitted on the success
path only, just before jumping: `shim: state EL=0x… SCTLR_EL1=0x…
DAIF=0x…`. `x0` is reported as `dtb_pa`. **PC is never printed;
x1–x3 are never printed** (entry discards them after saving x0).
All of this goes to UARTDM (`0xc1b0000`): without a cereal tap
the host sees none of it. The EL/SCTLR line is also *late* —
die() exits before it leave no EL/SCTLR record at all.

### 3. Is /memory fully evaluated? — NO (as built)

The as-built stub has no `mem_ranges=`/`resv_ranges=` output
(current-source placement prints both) and no reserved-memory
avoidance strings beyond PT_LOAD-vs-DTB overlap checks: its
VA placement is the pre-C.11 algorithm (block after ramdisk
source). `/memory/reg` is not parsed for containment in the
as-built stub — so F4 (static `0/0` → placement die) does not
apply to P1-as-built, but neither does P1 *measure* /memory.
The current `boot/shim_main.c` does parse `/memory` ranges and
reserved-memory (see DT contract audit F4/F5) — for a future
kernel boot, not for this probe image.

### 4. Are linux,initrd-start/end checked? — YES (die if missing)

Both as-built stub and current source require both properties
on `/chosen` and die (`missing linux,initrd-start/end in
/chosen`, `bad initrd range`) before any ELF work. With the
probe's empty ramdisk field, the expected outcome *if ABL
injects bounds for that empty field* is the next gate:
`ramdisk too small for ELF header` / `bad ELF magic` die.
If ABL does not inject the properties into the appended DTB
copy at all, the `missing …` die fires. Either way the shim
never reaches its jump on this image (see §6).

### 5. Safe abort on invalid DTB? — YES (spin, no jump)

Every validation failure calls `die()`/`die_overlap()`: print
`ERROR: shim: <reason>` to UARTDM, then `wfi` spin forever
(current source `boot/shim_main.c:105-120`; as-built stub has
the same strings and entry fallback `b .`). No reboot, no
return to ABL by itself, no kernel entry. Caveat: a `wfi` spin
with DAIF masked (ABL handoff) may need a forced power-button
restart — a hang the host must interpret via §7 below.
The DTB-scratch copy write happens only after successful FDT
walk + initrd validation (current source order `:472-526`;
as-built stub likewise only reaches `DTB copied to scratch`
after those checks, per its string order and code flow).

### 6. Guaranteed not to jump into OpenBSD? — YES for this image

The ramdisk field is empty, so there is no ELF payload to jump
to: validation dies at `ramdisk too small`/`bad ELF magic`
(or earlier at missing initrd props) before the single
`shim: jumping to kernel` site, which itself is guarded by
PT_LOAD/entry checks (`ELF entry not at block+0x200000`,
`ELF e_entry outside all PT_LOADs`, segment-overlap dies).
The only theoretical path to a jump would be ABL placing a
valid-looking ELF header in the "empty" ramdisk area — not a
realistic ABL behavior; and P1 contains no OpenBSD code by
construction. P1 can therefore never start OpenBSD, with or
without a cereal tap.

### 7. Can the host distinguish the outcomes? — mostly NO (serial-free)

| Outcome | Host-visible signal **with** cereal tap (UARTDM) | Host-visible signal **serial-free** (as planned) |
|---|---|---|
| Codec rejected by ABL | fastboot `FAILED`/error on the `boot` command — same | **same: distinguishable** |
| ABL accepts, stub enters, dies (bad/missing DTB props, bad ELF) | `ERROR: shim: <reason>` + earlier `dtb_pa`/FDT lines | **No message.** Device appears hung in fastboot screen; USB gadget drops when ABL jumps (weak, also true on success) |
| ABL accepts, stub reaches jump-gate checks | full log incl. EL/SCTLR/DAIF (then dies on empty ramdisk) | **No message** (as above) |
| Hang before first UART write (e.g. dead UART clock poll) | nothing | **No message — indistinguishable from row above** |
| Warm reset afterwards | — | **No record:** as-built stub has no ramoops writer (no "TAIM" record code; its one `0xb0000000` constant is in code, not a ramoops record), and no FB0 dots (pre-C.13 build) |

Bottom line: **serial-free, P1 distinguishes only
codec-reject vs accept-and-then-unknown.** It does not measure
the Gate-4 contract (entry EL/registers, `/memory`, initrd
injection). Those measurements exist only on the UARTDM wire.

## Options for the future authorized prep step (not done here)

- **A. Boot P1 as-is, codec-only goal.** Accept that a host-side
  accept is the whole result; Gate-4 questions stay open until
  a kernel boot is attempted with a diagnostic channel that
  works serial-free. No rebuild needed. (Cereal decision
  avoided, measurement bounded.)
- **B. Boot P1 as-is with a cereal tap attached just for this
  test.** Full shim log (dtb_pa, FDT totalsize/version, initrd
  bounds or die reason; EL/SCTLR only if it reaches the jump
  gate). Contradicts the serial-free preference for this one
  measurement; owner decision.
- **C. Rebuild probes from the current shim** (ramoops record +
  FB0 dots + reserved-aware placement). Still not sufficient
  serial-free for the *die* outcomes: in current source both
  diagnostics sit after all validation, immediately before the
  jump (`boot/shim_main.c:828-863`), so missing-initrd/bad-ELF
  deaths write no record and paint no dots. A genuinely
  diagnostic probe would need die()-path ramoops/FB0 signalling
  — a shim change + rebuild + QEMU retest, i.e. new code work
  requiring its own authorization. Not started here.
- **D. Dedicated minimal probe stub** (early UARTDM+ramoops
  register dump, then spin). Same authorization category as C.

## Closing confirmation

Static audit only: no device command, no rebuild, no boot.
The as-built P1 is a safe (never jumps to a kernel), UARTDM-only
instance of an older shim; its codec result is host-visible,
its Gate-4 measurements are not (serial-free). Gate 3/4/5 and
§7 remain unsigned; P1 remains BLOCKED in
`docs/hardware-tests/taimen-2026-12-20-test-1.md`, whose
"expected" text should be read with §7-B above in mind
(ramoops/FB0 evidence requires option C/D rebuilds, not the
as-built image).
