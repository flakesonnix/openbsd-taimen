# C.12 final review (F5) — READ-ONLY verification

Status: **review only, no code edited.** Owns only this file.
Repo: `/home/lucy/Documents/recreational/openbsd-ports/google/pixel/2xl`,
branch `c9-qualcomm-drivers`, HEAD `7b706fe`.

> **Snapshot warning — worktree was actively edited during this review.**
> `kernel/qcdwc3dev.c` changed at 12:17:53 CET on 2026-12-20 (993-line v1 →
> 1042-line v2, sha256 `78cc320f8737…3e462`); `patches/0006-qcdwc3dev.patch`
> regenerated same second. All line numbers below are **v2**. Fixes that
> landed in v2 mid-review (credit, not findings): `dr_mode="peripheral"`
> match gate (`kernel/qcdwc3dev.c:647-666`), `sc_rings[]` allocation + LINK
> TRBs (`:704-716`, v1 dereferenced never-allocated rings from TX), bulk-OUT
> RX handler + first-TRB arm (`:588-609`, `:470-479`), EP0 unsupported →
> stall fallthrough (`:517-525`). The mireo artifact in §1 **predates v2**
> and does not contain those fixes.

## 1. Mireo artifact — PASS (promotion landed during review)

```
$ ssh mireo sha256sum ~/taimen-c3/bsd.rd.taimen
ae061017e4599475b14cb0030197c6cc1b1c97375fd5f8c74972764e1ffeecc7  (15,859,897 B)
$ cmp ~/taimen-c3/bsd.rd.taimen ~/taimen-c3/bsd.rd.taimen.new8  → identical
```

Matches the expected promoted `new8` hash exactly, re-verified at 12:18 CET.
Honesty note on timing: the first probe in this review returned the stale
pre-promotion hash `07de93a5…` (the c11/new6 artifact) and a second probe
caught a mid-copy hash (`111e87f8…`); the file's mtime became 12:16:27 CET
with content `ae061017…` thereafter. So: **PASS at snapshot; the promotion
itself completed while the review was running.** Caveat from the snapshot
warning: `bsd.rd.taimen.new8` was built 12:12, before the 12:17:53 v2 source
edit — a rebuild + re-promotion is still owed before v2 can be called
VM-built.

## 2. Host tests — 136 run, **not** ~136 pass (3 pre-existing failures)

```
$ nix-shell --run 'python3 -m unittest discover -s tests'
Ran 136 tests — FAILED (failures=3, skipped=1)   → 132 passed
```

Plain `nix develop` fails (no `flake.nix` in repo; `shell.nix` is a classic
shell — `nix-shell` is the working form, cf. `README.md:128`).

The 3 failures are all in `tests/test_shim_negative.py` static shim guards
and are **pre-existing at HEAD, not C.12 regressions** — verified by
extracting `git archive HEAD` to `/tmp/opencode/head-check` and re-running:
132 tests, same 3 failures, 1 skip. Patterns are byte-identical HEAD vs
worktree (`blk = align_up(hi_end…)` not `block_base =…`; `str_eq(name,
"memory")` present in both; `ranges_overlap` count 7 in both):

| Failing test | Expectation | Actual |
|---|---|---|
| `test_entry_esym_and_block_asserts` (VA block placement) | `block_base = align_up(hi_end + 0x100000ul, 0x200000ul)` | source has `blk = align_up(…)` (`boot/shim_main.c:579`) |
| `test_known_gaps_pinned_on_disk` | no `str_eq(… "memory")` | present in HEAD and worktree |
| `test_overlap_guards_and_call_count` | 6 `ranges_overlap` sites | 7 (def + 6 calls) |

The uncommitted `boot/shim_main.c` diff (ramoops diag record, +26 lines)
touches none of these patterns. The 1 skip is
`test_mkbootimg.TestLz4Compression.test_lz4_kernel_field_and_dtb`
(optional lz4 module). New C.12 tests: `tests/test_cdc_acm_desc.py` **4/4 OK**.

## 3. `tools/verify_patches.sh` — PASS incl. 0006 (v1 and v2)

```
patches: applied=6 skipped=0 failed=0   (0001…0006, incl. 0006-qcdwc3dev)
drivers: checked=4 ok=4 fail=0          (qcdwc3dev.c == kernel/qcdwc3dev.c)
RESULT: PASS   (sys.tar.gz: /tmp/opencode_a1/sys.tar.gz)
```

Re-run after the v2 edit also PASS (patch and kernel file in sync at
snapshot). Cosmetic: script header still says `000{1..5}` (`tools/verify_patches.sh:2-3`)
while the sequence includes 0006 (`:148`, `:177`).

## 4. `kernel/qcdwc3dev.c` review (v2, 1042 lines)

### 4.1 Descriptors vs `research/c12-cdc-acm.md` — PASS, byte-exact

Full byte compare (script extracted the C arrays and compared against
§2/§7.1/§8 hex): device descriptor 18 B identical (IAD triple `EF 02 01`,
VID `1209`, PID `0001`, EP0 MPS 64); HS config 75 B identical (IAD, ctrl
iface, header `05 24 00 20 01`, call-mgmt `…00 01`, ACM caps `06`, union,
notify `81` HS interval 9, data iface, bulk IN `82`/OUT `02` MPS 512);
all 7 strings identical incl. LangID and texts (`taimen OpenBSD`,
`taimen CDC ACM Console`, `taimen0001`, …). `tests/test_cdc_acm_desc.py`
checks a subset (lengths/types/offsets/EP addresses/string bLength); the
full compare above covers the rest. HS-only by design (no FS/SS variants,
per pack §6.3/§7.2).

### 4.2 EP0 state machine — obvious bugs (still open in v2)

| # | Sev | Finding |
|---|---|---|
| B1 | High | **DALEPENA written with its own offset as data**: `wr4(sc, DWC3_DALEPENA, DWC3_DALEPENA \| bits)` (`:466-469`) writes `0xc720\|0x2c = 0xc72c` — ghost-enables phys EPs 9/10/14/15 on top of intended 2/3/5. Correct form exists at `:644` (`rd4(…) \| 0x3`). |
| B2 | High | **SET_LINE_CODING `wLength` unchecked** (`:497-500`): queues a DATA TRB of host-controlled `wLength` into the 512 B `ep0buf` (pack §9.1 requires `wLength==7` else STALL); completion then `memcpy`s 7 B unconditionally (`:546`). Fix: stall unless `wLength==7`, bound TRB len. |
| B3 | High? | **TX ring base vs indexed TRB** (`:984-986`): TRB written at `ring[idx]` (idx cycles 0–3 via `static next_buf`) but `STARTTRANSFER` always gets ring base — only idx 0 is certainly the TRB the hardware starts from (contrast `ep0_queue` `:394`, correctly offset). If the HW TRB pointer does not auto-advance across `LST=1` transfers, 3 of 4 chunks stall to the 1 s timeout (`:987-993`), after which the slot is reused while HW may still own it. Restructure to one outstanding TRB at `ring[0]` like RX, or prove pointer semantics on HW. |
| B4 | Med | **STATUS2/STATUS3 EP+type deviate from the pack** for 2-stage and DATA_IN cases: SET_ADDRESS queues STATUS3 on EP0-IN (`:456-457`), SET_CONFIGURATION / SET_CONTROL_LINE_STATE queue STATUS2 on EP0-OUT (`:482-483`, `:509-510`), DATA_IN completion queues STATUS2 on OUT (`:541-542`). Pack §10.3 (`research/c12-dwc3-registers.md`) says: opposite EP, STATUS3 if 3-stage else STATUS2 — only DATA_OUT completion (`:548-549`) matches. Either the pack simplification or the code is wrong for 2-stage; needs Linux `ep0.c` cross-check / HW. |
| B5 | Med | **Stall/reset recovery incomplete**: stalls issued on *both* EP0 EPs (`:410-413` vs pack §10.4 "OUT only, IN reset"); `CLEARSTALL` defined (`:102`) never used; `EP0_STALL` recovers only via default `arm_setup` (`:564-566`). USB-reset/disconnect (`:621-628`) clears DEVADDR/configured but does no ENDTRANSFER, no stall clear, no `sc_ev_rd` reset (HW ring write ptr resets, SW read offset goes stale → garbage events), no EP0 reconfigure. |
| B6 | Med | **SET_CONFIGURATION** (`:459-485`): no `DEPSTARTCFG` param 2 / TX FIFO flush before re-enabling class EPs (pack §10.3); `ep_config` failures cast to void; de-configure (`wValue=0`) leaves DALEPENA bits and armed transfers in place; re-configure re-runs SETCONFIG+SETTRANSFRESOURCE (resource leak in HW). |
| B7 | Med | **Advertised vs implemented class surface**: ACM caps `0x06` (D1+D2, pack §4.4) but SEND_BREAK (0x23) stalls via the NULL-buf path and the notify EP (phys 5, configured `:465`) is never queued — no SerialState (§10) ever sent. Standard GET_CONFIGURATION (8) / GET_INTERFACE (10) / CLEAR_FEATURE / SET_FEATURE likewise stall (`:517-520`). Hosts will likely still bind ACM (pack §12), but caps over-advertise and Windows `usbser` behaviour is unverified. |
| B8 | MLow | `sc_line_coding` is `uint16_t[7]` carrying 7 *bytes* (`:188`, `:503`, `:546`, `:719-721`, `:907-910`) — correct wire bytes only as a little-endian accident. Should be `uint8_t[7]`. |
| B9 | Low | `dwc3dev_sc()` indexes `cd_devs[minor(dev)]` unchecked (`:833`); ioctl/read/write deref `sc_tty` without NULL check (`:961-965`, `:999-1003`); RX `l_rint` loop runs without `spltty()` (`:598-600`); all EP0/TRB start failures are `(void)`-swallowed (`:394`, `:404`); event-count > buffer desync wraps silently instead of fatal (pack §12 checklist). |

### 4.3 Unbounded waits audit — none found

Every loop in the file is bounded (grep-verified): DEPCMD poll
100 000 × `CPU_BUSY_CYCLE` (`:312-316`); core-reset wait 1000 × 100 µs
(`:746-750`); halt-exit wait 2000 × 1 ms (`:792-796`, timeout prints but
attach continues and SUSPHY is still re-enabled `:797-806`); event drain
budget 64 (`:580`); TX completion 10 000 × 100 µs ≈ 1 s/chunk (`:987-993`);
tty write loop bounded by `uio_resid` (`:1014`), console-write by `len`
(`:1035`), `qcdwc3devstart` by the 512 B chunk (`:931` in v1 numbering).
No `while(1)`/`for(;;)`. Caveats: the 100k busy-poll has no `delay()` (may
be a too-short timeout for DEPCMD under load), and TX busy-polls up to ~1 s
per 512 B chunk inside the tty write path — bounded, but latency-hostile.

### 4.4 DMA alloc error paths — leaks on partial failure

`dwc3dev_dma_alloc` (`:280-306`): failure at `bus_dmamem_map`,
`bus_dmamap_create`, `bus_dmamap_load`, or the `dm_nsegs != 1` check returns
with **no cleanup** (no `bus_dmamem_free` / unmap / map destroy) — segment
and mapping leak per failed buffer. `dwc3dev_attach` (`:690-716`) likewise
returns on any allocation failure without freeing earlier buffers or
unmapping registers; there is no detach path and `activate` is a stub
(`:810-814`). Impact is limited to probe-failure leaks (device never
attaches), but it is exactly the path exercised when DMA memory is tight.
Single-segment enforcement and coherent mapping themselves are correct.

### 4.5 Other gaps vs the DWC3 pack

- **No Qualcomm glue in attach** (clocks/resets/GDSC, QSCRATCH UTMI-as-PIPE
  dance, VBUS override, QUSB2 PHY init — pack §11, §12 first checkbox).
  `ofw_clock.h` is included (`:46`) but never called. Per pack §10.1.1 the
  core registers may be unreachable until the wrapper clocks run; QEMU
  `virt` (no DWC3) masks this completely. Whether `qcdwusb` flavour glue
  covers it in the peripheral config is unverified.
- **ConnectDone ignored**: speed never read, EP0 MPS fixed at 64 (fine for
  HS; bulk MPS 512 would be FS-illegal if a host forces FS). HS-only scope
  is declared in the header, so this is a documented limitation, not a bug.
- NUMP derivation is a documented approximation (`:765-773`) vs the pack
  formula; `GSNPSID` is printed but no revision-gated quirks are applied;
  `GHWPARAMS0` read discarded. `ep_config` re-polls CMDBUSY with no new
  command issued (`:356`) — harmless no-op.

### 4.6 Boot fixture

`tests/fixtures/taimenrd-c12-boot.log` (4183 B, sha256 `6ce5f657…`):
TAIMENRD kernel `#1 Sun Dec 20 12:05:25 CET 2026` boots under QEMU to the
installer prompt, with **zero** qcdwc3/DWC3 lines — consistent with the
honest "inert on QEMU virt" claim (`README.md:75-85`). It proves the kernel
links and boots; it proves nothing about the gadget driver.

## 5. Git status inventory (snapshot 12:18 CET, branch `c9-qualcomm-drivers`)

Modified (8): `README.md`, `boot/shim_main.c` (ramoops diag, +26),
`docs/bringup-roadmap.md`, `docs/hardware-test-plan.md`, `docs/phase-d-plan.md`,
`kernel/TAIMEN` (+1 qcdwc3dev line), `kernel/TAIMENRD` (+1),
`tools/verify_patches.sh` (0006 in sequence).

Untracked (10 + this file): `kernel/qcdwc3dev.c`, `patches/0006-qcdwc3dev.patch`,
`tests/test_cdc_acm_desc.py`, `tests/fixtures/taimenrd-c12-boot.log`,
`docs/msm8998-usb-device-mode.md`, `docs/serial-free-bringup.md`,
`docs/serial-free-hardware-test.md`, `docs/usb-cdc-acm.md`, `docs/usb-debugging.md`,
`docs/usb-networking.md`, `research/c12-final-review.md` (this file).

Already committed: the five `research/c12-*.md` packs. No C.12 code is
committed yet; HEAD is `7b706fe`. (Inventory will drift — the tree was
being edited throughout this review.)

## 6. Verdict table for §14 report items 1–11

No §14 text exists in the repo (grep: no hits); items below are reconstructed
from the C.12 packs + `README.md:75-85` scope — parent to remap numbering if
§14 wording differs. Status scale: DONE / PARTIAL / NOT DONE / PENDING.

| # | Item | Feasibility / status | Evidence |
|---|---|---|---|
| 1 | OpenBSD 8.0 gadget framework exists? | **No — new native driver required; DONE as standalone** (no framework bus, EP0+class in one file) | `research/c12-openbsd-usbdev.md:25` §1; `kernel/qcdwc3dev.c` (single-file, 1042 lines) |
| 2 | DWC3 HS-only peripheral core feasible from register docs? | **PARTIAL** — written vs pack, HW-unverified; EP0 STATUS/stall/reset deviations (B4/B5) | `research/c12-dwc3-registers.md` §10–§12 vs `kernel/qcdwc3dev.c:431-635` |
| 3 | Qualcomm glue (clocks/GDSC/QSCRATCH/VBUS/QUSB2 PHY) before core access | **NOT DONE in driver** — no clock/reset calls in attach; may block enumeration on HW | pack §11.1–11.4, §12 item 1; `kernel/qcdwc3dev.c:668-808` (grep: no clk/QSCRATCH/VBUS) |
| 4 | CDC ACM descriptors byte-exact (pid.codes test PID) | **DONE** — full byte compare PASS vs pack §2/§7.1/§8; test-PID warning carried in header | `research/c12-cdc-acm.md`; `kernel/qcdwc3dev.c:208-256`; `tests/test_cdc_acm_desc.py` 4/4 OK |
| 5 | EP0 standard + class requests | **PARTIAL** — GET_DESCRIPTOR/SET_ADDRESS/SET_CONFIG/GET_STATUS + line-coding/control-line handled; B1 DALEPENA bug, B2 wLength overflow, B7 missing SEND_BREAK/GET_CONFIG/notifications | `kernel/qcdwc3dev.c:459-532`; pack §9 |
| 6 | Bulk tty TX/RX data path | **PARTIAL** — RX armed+handled in v2 (`:470-479`, `:588-609`); TX ring-base suspect (B3), 1 s timeouts, no HW run | `kernel/qcdwc3dev.c:974-994` |
| 7 | Serial-free primary console on ordinary USB-C cable (cereal superseded) | **NOT DEMONSTRABLE YET** — depends on 2+3+5+6 on real HW; QEMU virt has no DWC3, fixture inert | `README.md:75-85`; `docs/phase-d-plan.md` (superseded note); fixture §4.6 |
| 8 | USB networking follow-on (ECM yes, NCM defer, RNDIS reject) | **FEASIBLE LATER, not in C.12 driver** — sequence B0 core → B1 ACM → B2 ECM; no `ifnet` in driver | `research/c12-usb-networking.md:13-40` §0 verdict |
| 9 | Framebuffer fallback (FB1 simplefb target) | **FEASIBLE LATER, not implemented** — shim gains only a ramoops diag record; no fb node injection | `research/c12-framebuffer.md:14-31` ladder; `boot/shim_main.c` diff §5 |
| 10 | Build integration: TAIMEN/TAIMENRD + patch 0006 + VM artifact | **DONE for v1 artifact; v2 pending rebuild** — verify_patches PASS incl. 0006 byte-identical; mireo `ae061017…` == promoted new8 (§1) but predates v2 source | §3, §1; `kernel/TAIMEN:125`, `kernel/TAIMENRD:142` |
| 11 | Hardware verification (unlock → fastboot boot → host enumeration → ACM tty) | **PENDING** — gated on unlock authorization; nothing flashed/run on device; host binding (Linux `cdc_acm` expected, Windows IAD `EF 02 01` unverified) | `README.md:9-10`, `:97-101`; `research/c12-cdc-acm.md` §12 UNKNOWNs; `docs/hardware-test-plan.md` |

Host tests note for §14: suite is 132 pass / 3 pre-existing shim-guard
failures / 1 skip (§2) — do not report "~136 pass".

## 7. Bottom line

C.12 is **written, descriptor-exact, patch-verified, and VM-built (v1)**,
with v2 fixes applied but not yet rebuilt into the promoted artifact.
It is **not yet demonstrably working**: B1/B2 are concrete correctness bugs
in the EP0 path, B3 is a likely TX bug, Qualcomm glue (item 3) is absent,
and nothing has run on hardware. Recommended order before any hardware
attempt: fix B1+B2, resolve B3/B4 against Linux `ep0.c`, rebuild +
re-promote artifact, re-run §2/§3, then the gated hardware test (item 11).
