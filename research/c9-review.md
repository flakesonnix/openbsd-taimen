# C.9 review (snapshot) — GCC + TLMM + UARTDM tty, DoD tracker

Date: 2026-12-20 ~03:46 CET (live snapshot — parallel agents landed during
this review). Scope: read-only except this file. Method: full reads of all
four artifacts; register maps re-derived from fetched upstream Linux
(`gcc-msm8998.c`, `qcom,gcc-msm8998.h`, `pinctrl-msm8998.c`,
`pinctrl-msm.c`, `msm_serial.c`, `msm8998.dtsi`, all torvalds/linux master);
OpenBSD 8.0 APIs spot-checked in `/tmp/opencode_a1/src` (see §4);
host syntax-compile of all three drivers vs real 8.0 headers; patch
apply trials on a pristine `/tmp` copy; python unittests re-run.
No QEMU runs, no VM builds, no Pixel contact.

## 0. Snapshot (start → end of review)

At review start (~03:42): G1/G2 present untracked; G3 still v0 console
byte-identical to HEAD; G4 (`research/c9-hw-data.md`) absent. At ~03:43
G3 tty wedge, G4, and `patches/0002`/`0003` landed; `qcuartdm.c` changed
once more at 03:44 (line count/internal lines unchanged; shas below are
the 03:46 state). `research/c9-config-audit.md` and
`research/uartdm-tty-test.md` also landed concurrently — cited, not
reviewed line-by-line here.

| Artifact | sha256 (short) | size / lines |
|---|---|---|
| `kernel/qcgcc8998.c` (G1, untracked) | `c47ef6ed…` | 13202 B / 359 |
| `kernel/qctlmm8998.c` (G2, untracked) | `90614236…` | 20485 B / 609 |
| `kernel/qcuartdm.c` (G3, tracked-modified) | `b1924636…` | 35916 B / 1221 |
| `kernel/qcuartdm.h` (G3, tracked-modified) | — (comment-only diff) | 2021 B / 40+ |
| `research/c9-hw-data.md` (G4, untracked) | `3d37a7e4…` | 14139 B / 238 |
| `patches/0001-qcuartdm-driver.patch` | `5f33d5d7…` | 18599 B (v0-era, stale — H2) |
| `patches/0002-qcgcc8998.patch` | `981600fe…` | 17528 B |
| `patches/0003-qctlmm8998.patch` | `8d488e7b…` | 25540 B |
| `kernel/TAIMEN` / `TAIMENRD` | unchanged since C.8 (no G1/G2 lines) | 4730 B / 5810 B |

Tracked diff vs HEAD (`992321a`, C.8): `kernel/qcuartdm.c`, `kernel/qcuartdm.h`
only. Everything else above is untracked-new (plus unrelated parallel-agent
docs/tools).

## 1. DoD tracker — C.9

| # | DoD item | Status | Evidence / gap |
|---|---|---|---|
| 1 | GCC (`qcgcc8998`) builds | **PENDING lead VM build** | No tree-build evidence in repo (0002 preamble: "NOT tree-compiled", `git apply --check` only). Host syntax-compile vs real 8.0 headers: rc=0 (§5). Patch applies standalone on pristine copy and applied `qcgcc8998.c` is cmp-identical to `kernel/qcgcc8998.c` (§5). Blocked additionally by H3 (sequencing) and H4 (no TAIMEN config line). Registers/IDs verified (§4). |
| 2 | TLMM (`qctlmm8998`) builds | **PENDING lead VM build** | Same shape as #1: syntax rc=0; 0003 applies standalone (pristine) and via `patch` fuzz in sequence; applied file cmp-identical. Window table script-verified vs Linux (§4). Blocked by H3/H4. |
| 3 | UARTDM tty (`qcuartdm`) builds | **PENDING lead VM build; patch artifact BLOCKED** | Kernel file now carries the tty wedge (1221 lines, `DV_TTY` `kernel/qcuartdm.c:256-258`, cdevsw `:244`), syntax rc=0. But `patches/0001` still embeds the v0 `DV_DULL` driver and claims `== kernel/qcuartdm.c` — applying it yields console-only, no tty (H2). Regenerate 0001 from current kernel file before any VM build can prove the wedge. |
| 4 | QEMU regression still green | **PARTIAL (python case only)** | Case 1 re-run by me: `unittest discover -s tests` → **33 tests OK**. Cases 2–5 (QEMU shim/bsd.rd) not re-run in this review (quick-python-only per task; mirrors A9-style rerun). Suite has no C.9 case (`tests/run_qemu_regression.sh:373-377`, cases 1–5 only), and QEMU `virt` has no UARTDM/GCC/TLMM nodes — the only QEMU-provable C.9 property is skip-clean with a VM-built TAIMEN{,RD} kernel, which does not exist yet. Link: rerun full `run_qemu_regression.sh` after #1–#3 land in a built kernel. |
| 5 | No Pixel changes | **PASS** | Tracked diff = `qcuartdm.c/.h` only; all else untracked-new repo files. No `adb`/`fastboot`/flash executed (this review: host reads, `/tmp` patch trials, python tests, curl fetches of upstream sources only). |

## 2. Findings by severity

### High

- **H1 — G1 clock IDs unreachable on taimen runtime DT (G1×G4 mismatch).**
  Taimen shipped DT references GCC clocks by downstream magic cells, e.g.
  console UART `clocks = <0x3e 0x1e1965a3 0x3e 0x8f283c1d>`
  (`research/c9-hw-data.md:126-127`, spot-verified in
  `/tmp/opencode/c9-hw/base.dts:2022`). G1 caps IDs at `NUM_CLKS=190`
  (`kernel/qcgcc8998.c:124`) and silently no-ops/freq-0 above it
  (`:286,303,330`), so on the ABL-merged runtime tree none of the 8 real
  branch enables (`:135-147`) or UART rates can ever be reached by a
  DT-driven consumer; they only work with an upstream-style DTB. G1's
  header motivation ("Downstream drivers need to enable the BLSP UART
  clocks", `kernel/qcgcc8998.c:21-23`) is therefore false on taimen DT
  as written. Mitigations that keep this from being a crash: bounds
  checks prevent wild writes, and clocks are firmware-left-on (state
  itself UNKNOWN, `research/c9-hw-data.md:220-224`). Lead decision needed
  and must be written into G1's header: (a) accept HW-unusable v0 for
  taimen (upstream-DTB only), or (b) a magic-ID→upstream-ID translation
  derived from downstream sources (not present in G4). Note G3 currently
  never calls `clock_enable` (M1), so H1 is masked today by the firmware
  assumption.

- **H2 — `patches/0001` is stale: still v0, not the G3 tty wedge.**
  Embedded driver is `DV_DULL` polled-console-only (patch `+NULL,
  "qcuartdm", DV_DULL`, TODO tty at old `:361-371` position) while its
  preamble claims it is `== kernel/qcuartdm.c`. Verified on a pristine
  copy: applied `sys/dev/fdt/qcuartdm_fdt.c` differs from
  `kernel/qcuartdm.c` at byte 1292/line 29 and contains no cdevsw wedge.
  Regenerate 0001 (driver + preamble date/scope) and re-verify
  apply+cmp before the VM build; DoD #3 cannot be evidenced until then.

- **H3 — Patches 0002/0003 do not sequence under `git apply`.** Both
  GENERIC hunks touch the overlapping `qcdwusb* … qciic*` context
  (0002 inserts after `qcdwusb*`, `patches/0002…:62-66`; 0003 inserts
  after `qcgpio* at fdt? early 1`, `patches/0003…:63-69`). Verified on
  pristine copies in `/tmp/opencode/c9review{,2}`: order
  0001→0002→0003 fails `git apply` at 0003's GENERIC hunk; reverse order
  fails at 0002's. GNU `patch -p1` (default fuzz) succeeds in both
  orders (verified) — so this works iff the lead uses `patch`, despite
  both preambles advertising `git apply --check` (true only standalone).
  Fix: regenerate one GENERIC hunk on top of the other, or state the
  `patch`-fuzz requirement in both preambles. files.fdt hunks are
  disjoint and sequence fine (verified).

- **H4 — Repo configs `kernel/TAIMEN{,RD}` have no G1/G2 lines.**
  `grep qcgcc8998|qctlmm8998 kernel/TAIMEN kernel/TAIMENRD` → no hits.
  Both patches add lines only to upstream GENERIC, and their preambles
  warn "a TAIMEN-derived config must not duplicate" — but the repo
  TAIMEN files are standalone trimmed configs with no `include`
  (`kernel/TAIMEN:13-15`), so a VM build from repo TAIMEN{,RD} excludes
  G1/G2 even with all patches applied. `research/c9-config-audit.md`
  §1.3/§5.3 (parallel agent) already specifies the exact lines for both
  files and the open `early 1` question vs the patches' plain lines —
  lead to apply and record the choice. Until then DoD #1/#2 builds from
  repo configs are impossible.

- **H5 — G3 tty TX unbounded-spin at `spltty` (new hang surface).**
  Pre-existing console spins are documented as such
  (`kernel/qcuartdm.c:313-315`; unchanged from v0). The wedge extends
  the same unbounded `CPU_BUSY_CYCLE()` wait into `qcuartdm_start()`
  called at tty IPL: IRQ path spins for `SR_TX_READY` at
  `kernel/qcuartdm.c:826-827`, and the no-IRQ POLLED FALLBACK drains the
  entire output queue synchronously under the initial `spltty()`
  (`:773,786-813`, spins `:803-809`). If the firmware-clock/pin
  assumption fails on HW (explicitly UNKNOWN, `research/c9-hw-data.md:220-224`),
  any `/dev/console` write now wedges the machine with tty interrupts
  masked — broader than v0, where only console printk hung. Upstream
  com/qcuart `start()` never spins. Recommend bounded spin with
  char-drop + TX disable (or a timeout that clears BUSY) before HW.

### Medium

- **M1 — G1/G2 not wired into G3; stale attach comments.** Attach still
  says "No clock_enable()… Add both calls here once that driver exists"
  and "there is no MSM8998 TLMM driver yet"
  (`kernel/qcuartdm.c:1096-1104`) although G1/G2 now exist; only
  `pinctrl_byname` is called (`:1105`), never `clock_enable*` /
  `clock_get_frequency*`, and baud still assumes hardcoded
  `QCUARTDM_SRC_FREQ 19200000` (`:201`). Consequences today: (a) correct
  only via firmware state; (b) `param()` accepts 115200 via the
  firmware-CSR special case and rejects essentially all other standard
  bauds with `EINVAL` (`:652-665`, lookup verified against Linux table
  at fixed 19.2 MHz in §4) — documented in the driver header
  (`:46-57`), honest but HW-visible (`stty 9600` fails). If wiring to
  G1 is added, note G1's cached-rate lie: `set_frequency` returns 0
  without programming any RCG (`kernel/qcgcc8998.c:311-317`, documented
  scope 3 `:78-90`) — the tty must not treat a cached GCC rate as a
  programmed baud source until G1 stage 2 exists. And per H1,
  `clock_enable` via taimen DT cells would no-op anyway; decide
  explicitly rather than wiring blindly.

- **M2 — TX watermark deviation risks a permanent BUSY wedge.**
  `param()` programs `TFWR=0` / `RFWR=1` (`kernel/qcuartdm.c:742-743`);
  Linux `msm_set_baud_rate` uses `TFWR=10`, `RFWR=3/4×64`
  (`msm_serial.c:1168-1171` in fetched master). The driver documents
  this as unconfirmed (`:736-741`), but there is no timeout anywhere:
  if `TFWR=0` does not produce a TXLEV-at-empty interrupt on UARTDM
  1.4 HW, the first tty write sets `TS_BUSY` forever. HW-verify gate;
  consider Linux values + chunked-DM TODO already noted (`:71-82`).

- **M3 — RX PIO path ignores DM packing counts; high-water unused.**
  RX drain polls `SR_RX_READY` per byte (`kernel/qcuartdm.c:518-533`)
  whereas Linux counts via `RX_TOTAL_SNAP`/`RFWR` and reads that many
  (`msm_handle_rx_dm`, fetched `msm_serial.c:726ff`). `RXFS` is defined
  (`:188`) but never used; trailing short input held in the packing
  buffer depends on the stale timeout, whose IPR is only programmed on
  a baud-table hit — at 115200 (the firmware special case) the
  firmware IPR is retained, value unknown. Driver documents the
  residue TODO (`:542-548`). Separately, `sc_ibufhigh` is maintained
  (`:610,873`) but never consulted to throttle RX interrupts (qcuart
  uses its high-water); on overrun bytes are counted/dropped
  (`:528-531`). HW-verify gate, first-light acceptable if documented
  as such in the C.9 commit.

- **M4 — G1 dummy-enable scope is load-bearing beyond UART.**
  All IDs `<190` except the 8 table rows silently succeed on enable
  (`kernel/qcgcc8998.c:71-77,358`) and return freq 0 (`:290`). That is
  the documented v0 trade-off, but on taimen DT it compounds with H1:
  even sleep/QUP clocks a future consumer enables get no error and no
  clock. Stage-2 per-clock branch data (offsets exist in Linux
  `gcc-msm8998.c`) must replace dummies before any non-UART consumer
  attaches; keep the header warning verbatim in the commit notes.

- **M5 — G3 attach now resets every unit's UART.** `qcuartdm_init_hw()`
  at attach (`kernel/qcuartdm.c:1107-1109`, flushes FIFOs via CR
  reset commands `:298-306`) is new vs v0 (which touched HW only via
  consinit/copy). For the console unit this is a second reset after
  the consinit one — harmless for output, but input received between
  consinit and attach is dropped. Note in commit; no code change
  required for v0.

### Low

- **L1 — G1:** `sc_branch_count[8]` hardcodes the table size
  (`kernel/qcgcc8998.c:171`); growing `qcgcc8998_branches[]`/`:135-147`
  without touching `:171` overflows. Size it from `QCGCC8998_NBRANCHES`.
- **L2 — G1 XO seed:** taimen GCC node has no `clocks`/`clock-names`
  prop at all (`research/c9-hw-data.md:49-54`, verified
  `base.dts:2532-2542`), so `clock_get_frequency(node,"xo")` (`:264`)
  always returns 0 on taimen and the 19.2 MHz fallback (`:265-266`)
  always wins — works, but the header's "xo_board fixed-clock on stock
  Android DTs is the equivalent" (`:33-35`) is not true of taimen's
  shipped node. Upstream `msm8998.dtsi` does carry `xo` via rpmcc
  (verified), so the rpmcc half of the comment is right.
- **L3 — G2:** pinctrl rejection return is swallowed by the framework:
  `pinctrl_byid()` discards the callback result and returns 0
  (`/tmp/opencode_a1/src/sys/dev/ofw/ofw_pinctrl.c:93-96`), so the
  header claim at `kernel/qctlmm8998.c:138-141` ("framework returns -1
  and the consumer keeps ABL state") holds only for the no-provider /
  no-`pinctrl-names` cases, not attached-but-rejecting. Behaviour is
  still safe (consumer ignores it, ABL state remains for the rejected
  group); fix the comment. Also: ENOTSUP printf per GPIO-intr attempt
  (`:434-436`) can spam if a consumer retries; sign-compare warning at
  `:288` (benign).
- **L4 — G3:** `qcuartdmcnpollc` comment "Interrupts are never enabled"
  (`kernel/qcuartdm.c:362-365`) is stale post-wedge (IMR is enabled at
  open, `:877-879`); the empty body itself matches
  `qcuartcnpollc`/`comcnpollc` idiom in 8.0, and DDB input via the tty
  softintr `db_rint` path (`:621-630`) is the operative route.
  `open()` calling `param()` with a zeroed `t_termios` (`:869`) is
  inherited verbatim from `qcuartopen` (8.0 `qcuart.c:374`);
  `l_open` re-params with real defaults, so the transient CS5-style
  programming is pre-existing-pattern, not a G3 regression.
- **L5 — Naming drift:** G2 header anticipates installation as
  `qctlmm8998_fdt.c` (`kernel/qctlmm8998.c:144-150`); 0003 installs
  `dev/fdt/qctlmm8998.c` tagged `qctlmm8998_fdt` (explained in the
  patch preamble; config keys on tag/cfattach). Pick one form at apply
  time (see `research/c9-config-audit.md` §1.2) — mixing them fails
  the build loudly, so risk is low.
- **L6 — Copyright placeholders:** all three drivers carry
  `Copyright (c) 2026 TODO <TODO@openbsd.org>` + replace-before-upstream
  notes (`qcgcc8998.c:2,11-12`, `qctlmm8998.c:2,16-19`,
  `qcuartdm.c:2,16-19`). Must be resolved before any upstream/repo-final
  submission; consistent with repo precedent.
- **L7 — G4:** §5 HSUART3 `interrupt-map` left as decode-[VERIFY]
  (`research/c9-hw-data.md:173,228-229`) — correctly flagged UNKNOWN,
  no C.9 driver impact (HSUART is a different compatible, untouched).

## 3. Console/tty separation (G3 criterion)

Separation is sound: early console keeps its own mapping/handle
(`qcuartdmconsiot/consioh`, `kernel/qcuartdm.c:260-262`) and polled
`cnputc/cngetc` (`:330-359`) independent of the tty softc mapping;
`cn_dev` stays `NODEV` until attach fills it from this driver's own
major at the device unit (`:1147-1154`, guarded `cn_tab ==
&qcuartdm_cons` and `maj < nchrdev` — slightly safer than the qcuart
pattern it copies). `DV_TTY` (`:255-258`) makes console and tty coexist
on the console unit as with com(4). Residual interlock note (inherent
to the qcuart pattern, not G3-specific): a `cnputc` during an
interrupt-driven tty TX interleaves a 1-char DM transfer with the
tty's — at worst garbled interleaved output in kernel-printk-during-write
windows, no state corruption beyond the documented 1-char transfer
design. No unbounded-spin *regression in the console path itself*
(spins identical to v0, documented `:313-315`); the new spin surface
is the tty path (H5).

## 4. Verified accurate (spot-checks run)

Register maps vs Linux (fetched master, this review):

- **GCC IDs** (`kernel/qcgcc8998.c:47-54`): 12/13/14, 27/28/29, 37,
  51/52/53, 54, 68/69/70, max 189 → `NUM_CLKS=190` — exact vs fetched
  `qcom,gcc-msm8998.h`.
- **GCC branches**: enable=halt `0x1a004/0x1c004/0x1e004`,
  `0x27004/0x29004/0x2b004` bit 0; voted AHB `0x52004` bits 17 (BLSP1) /
  15 (BLSP2) — exact vs fetched `gcc-msm8998.c` (`gcc_blsp1_ahb_clk`
  `:1448-1455`, uart branches `:1690ff,1986ff` in fetched file).
- **GCC freq table**: all 15 entries incl. `19200000 P_XO div1` —
  identical to `ftbl_blsp1_uart1_apps_clk_src` (fetched `:654-670`);
  RCG `cmd_rcgr` offsets cited in G1 header scope (`0x1a00c…0x2b00c`)
  correct vs fetched `:674ff,883ff`.
- **TLMM windows**: script-parsed all 150 `PINGROUP(id, WINDOW, …)`
  entries from fetched `pinctrl-msm8998.c` → 16 contiguous ranges,
  identical to `kernel/qctlmm8998.c:265-280` (int values modulo
  WEST/NORTH/EAST names). Bases `0x100000/0x500000/0x900000`, stride
  `0x1000`, ctl/io/intr_cfg/intr_status `+0/+4/+8/+0xc`, bits
  pull=0/mux=2/drv=6/oe=9/in=0/out=1, `intr_target_kpss_val=3`,
  `nfuncs=10` → 4-bit mux mask `0xf<<2` — all exact vs fetched
  `pinctrl-msm8998.c:16-52`. Specials deferred correctly: SDC2 regs
  `0x999000` pull 14/11/9 drv 6/3/0, `UFS_RESET 0x19d000`, `ngpios=150`,
  single compatible `qcom,msm8998-pinctrl` — exact (fetched
  `:1489-1492,1514,1524-1525`). `blsp_uart8_a` is func index 2 on pins
  4–7 (fetched PINGROUPs 4–7: gpio, blsp_spi8, blsp_uart8_a…) — G2's
  mux-2/pins-4..7 restriction (`kernel/qctlmm8998.c:491-492,550-556`)
  correct, and matches G4's `uart_console_active` (gpio4/5,
  drive-strength 2, bias-disable).
- **TLMM pinconf**: drive-strength even 2..16 → `mA/2-1`; pull
  0/1/2/3 = none/down/keeper/up — exact vs fetched `pinctrl-msm.c`
  (`msm_config_group_set`, `MSM_*_PULL` defines). Empty-prop bias
  detection `OF_getproplen(...)==0` is the correct 8.0 idiom
  (absent = negative, `sys/dev/ofw/fdt.c:940ff`; precedent
  `ofw_gpio.c:59`).
- **UARTDM regs**: MR1/MR2 fields, SR bits, CR commands
  (`RESET_STALE_INT 8<<4`, `STALE_EVENT_ENABLE 80<<4`,
  `RESET_TX_READY 3<<8`, break cmds), IMR bits TXLEV/RXSTALE/RXLEV,
  IPR masks, `DMRX 0x34`, `DMEN 0x3c`, `NCF_TX 0x40`, `RXFS 0x50`,
  TF/RF `0x70`, MISR/ISR overlays — all exact vs fetched
  `msm_serial.c:33-152`. Baud table 16/16 entries identical
  (fetched `:1066-1083`); IPR encoding matches `msm_set_baud_rate`;
  stale-rearm sequence matches `msm_handle_rx_dm` epilogue.
  Known-upstream quirk confirmed: `msm8998.dtsi` `blsp2_uart1` lists
  `GCC_BLSP2_UART2_APPS_CLK` as core clock (fetched dtsi) — flagged in
  `research/c8-roadmap-draft.md:127-130`, irrelevant on taimen DT (H1).

OpenBSD 8.0 APIs (spot-checked 3+ sites in `/tmp/opencode_a1/src`):

- `ofw_clock.h/c`: `struct clock_device` field order/signatures,
  `clock_register()` reads `#clock-cells`+phandle, callbacks receive
  `&cells[1]`, missing provider → freq 0 / enable no-op,
  NULL `cd_set_parent` safe (`ofw_clock.c:32-41,55-56,88-89,105-106,122-123`).
  G1 usage conforms.
- `ofw_gpio.h/c` + `qcgpio_fdt.c`: `gc_config/get/set/intr_establish`
  signatures, direction-only config, `GPIO_ACTIVE_LOW` handling
  (G2 `:392-393,408-409` mirrors `qcgpio_fdt.c:241-242,256-257`
  exactly), NULL intr return = framework failure path
  (`ofw_gpio.c:159-164`). G2 interrupt stub is API-correct.
- `ofw_pinctrl.h/c`: `pinctrl_register()` recurses children registering
  phandles (`:38-61`); G2 callback signature `(uint32_t, void *)->int`
  conforms (return-value caveat L3). Note upstream `qcgpio_fdt.c`
  registers no pinctrl provider at all — G2's provider hook is new
  surface, correctly modelled on the framework, not on qcgpio.
- tty wedge: `cdev_decl`+`cdev_tty_init(3, …)`, `DV_TTY`, major lookup
  loop + `makedev`, `softintr_establish(IPL_TTY)`, open/close/softintr
  shape — all mirror 8.0 `dev/ic/qcuart.c` (`:71-81,101-117,241-259,341-455`),
  which G3 follows closely (with the NULL-guards noted). Hard IRQ via
  `fdt_intr_establish_idx(...,0,IPL_TTY,...)` matches `amluart.c:174`
  precedent in 8.0.

G4 data spot-verified against `/tmp/opencode/c9-hw/base.dtb` extraction
(sha256 `81879379…286b0d9`, 392041 B — matches G4 §0; dtbo12
`902a61e3…1c32e9b0`, 120390 B — matches): GCC node props incl. absent
`clocks` (base.dts:2532-2542), TLMM node (`:10059-10068`), console UART
clocks/interrupts (`:2017-2026`), `uart_console_active` mux+config
(`:10070-10083`). G4's UNKNOWN flags (runtime phandles, ABL patching,
handoff clock/pin state, ngpio) are the right epistemic calls and are
load-bearing for H1/M1.

## 5. Checks run (this review)

- `gcc -fsyntax-only -nostdinc -D_KERNEL -I<8.0 sys> -Imachine→arm64/include`
  on all three drivers: **rc=0, zero errors**; `-Wall -Wextra` shows
  only benign classes (missing-field-initializers on cfattach/cfdriver
  — upstream-wide idiom, unused params, one sign-compare L3).
  Host syntax only — not a tree build (no config(8)/codegen/link).
- Patch trials on pristine `/tmp` copies: 0001 applies; 0002 applies
  standalone + after 0001 (`git apply`), result cmp-identical to
  `kernel/qcgcc8998.c`; 0003 applies standalone, cmp-identical after
  `patch`-fuzz sequencing; sequential `git apply` fails per H3;
  0001-vs-kernel `cmp` fails per H2.
- `python3 -m unittest discover -s tests` → **33 OK** (0.02 s).
- `grep -c qcuartdm`-style skip checks not applicable (no new kernel
  built); `git status`/`diff HEAD` for pixel-safety (DoD #5).
- Linux sources fetched to `/tmp/opencode/{gcc-msm8998.c,pinctrl-msm8998.c,pinctrl-msm.c,msm_serial.c,msm8998.dtsi}`.

## 6. Verdict

**Code review: PASS for v0 scope, with H1–H5 to close before C.9 can be
called done.** Register maps, clock IDs, pin windows, baud table, and
OpenBSD API usage all verified against upstream sources; the drivers
are honest about their v0 limits (dummy clocks, ENOTSUP GPIO IRQs,
fixed-baud tty, documented TODOs) and fail safe (bounds checks, no-op
providers, ABL-state preservation) rather than corrupting state.

PENDING before commit-as-C.9-done:

1. Regenerate `patches/0001` from the G3 kernel file (H2); fix
   0002/0003 GENERIC sequencing or mandate `patch` fuzz explicitly (H3).
2. Add `qcgcc8998*`/`qctlmm8998*` lines to `kernel/TAIMEN` and
   `TAIMENRD` (settle `early 1` per `research/c9-config-audit.md`) (H4).
3. Lead VM builds: `config TAIMEN` + `config TAIMENRD` with all three
   patches, TAIMENRD `rdsetroot` size gate, record artifact sha/size;
   then QEMU skip-clean + full `run_qemu_regression.sh` rerun (DoD #4).
4. Record the H1 decision in G1's header (taimen-DT unreachability)
   and the M1 wiring decision in G3's attach comment (clock enable:
   when/if, given H1+G1-cached-rates).
5. HW gates before claiming tty function: TXLEV-at-`TFWR=0` (M2),
   RX packing/stale behaviour at 115200 (M3), firmware clock+pin
   handoff state (G4 §7.4), tty TX spin bound (H5).
