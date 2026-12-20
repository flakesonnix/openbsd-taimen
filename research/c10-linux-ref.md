# C.10 — Linux MSM8998 reference re-verification (Task A6)

Independent re-fetch, 2026-12-20. Scope: GCC BLSP1/2 UART+AHB clock
IDs/registers, hashed Android clock IDs and the 68-vs-69 mapping, TLMM
`pinctrl-msm8998` groups for gpio4/gpio5, `msm_serial` UARTDM v1.4
registers, and clock/pinctrl wiring for `serial@0c1b0000` in upstream,
downstream-mainline and Android-vendor DTS. Repo files were read at
`main` HEAD `2f6a375` plus the untracked worktree copies present at
fetch time (noted where used); no repo file except this one was touched.

**One load-bearing correction:** the console block `serial@0c1b0000`
is clocked by **GCC BLSP2 UART2** (upstream DT id **69**, branch
`0x29004` BIT0, hashed `0x1e1965a3`), not UART1 (id 68, `0x27004`).
All three Linux trees (torvalds master, msm8998-mainline
`taimen/stable`, Android wahoo 4.4) wire it that way. Everything else
checked in the repo drivers (`qcuartdm`, shim `uart.c`, `qc8998tlmm`)
matches upstream exactly.

## The naming trap (why 68 keeps appearing)

Three different naming layers collide at `0xc1b0000`:

| layer | name for the console block | hardware clock it implies |
|---|---|---|
| DM node label | `uartblsp2dm1` (Android), `blsp2_uart1` (upstream label) | — |
| GCC/HS numbering | **BLSP2 UART2** (second HS/DM block on BLSP2) | id 69, `0x29004`, SRC 28 |
| HS driver node at same PA | `blsp2_uart2_hs: uart@c1b0000` | `clk_gcc_blsp2_uart2_apps_clk` |

BLSP2 UART**1** in GCC numbering is a different block,
`uart@c1af000` (HS only), clocked by id 68 / `0x27004`. The same
offset-by-one holds on BLSP1: DM node `uartblsp1dm1` at
`0xc170000` is clocked by `clk_gcc_blsp1_uart2_apps_clk` (id 52).
So "BLSP2 UART1" in repo prose is correct only as a DM-node label;
deriving a clock branch from that label yields the wrong branch.

## 1. GCC clock IDs and registers (BLSP1/2 UART + AHB)

Sources: [U-hdr](https://github.com/torvalds/linux/blob/master/include/dt-bindings/clock/qcom,gcc-msm8998.h)
· [U-gcc](https://github.com/torvalds/linux/blob/master/drivers/clk/qcom/gcc-msm8998.c)
· [A-hwio](https://android.googlesource.com/kernel/msm/+/android-msm-wahoo-4.4-android10-qpr2/include/dt-bindings/clock/msm-clocks-hwio-8998.h)

| # | Claim | Source URL | Verdict |
|---|---|---|---|
| 1.1 | `GCC_BLSP1_AHB_CLK`=37, `GCC_BLSP2_AHB_CLK`=54 (`qcom,gcc-msm8998.h:46,63`) | https://github.com/torvalds/linux/blob/master/include/dt-bindings/clock/qcom,gcc-msm8998.h | **CONFIRMED** |
| 1.2 | UART branch IDs BLSP1: UART1=51, UART2=52, UART3=53; BLSP2: UART1=68, UART2=69, UART3=70 (`:60-62,77-79`) | https://github.com/torvalds/linux/blob/master/include/dt-bindings/clock/qcom,gcc-msm8998.h | **CONFIRMED** |
| 1.3 | SRC IDs BLSP1 UART1/2/3 = 12/13/14; BLSP2 UART1/2/3 = 27/28/29 (`:21-23,36-38`) | https://github.com/torvalds/linux/blob/master/include/dt-bindings/clock/qcom,gcc-msm8998.h | **CONFIRMED** |
| 1.4 | Sleep IDs: `GCC_BLSP1_SLEEP_CLK`=50, `GCC_BLSP2_SLEEP_CLK`=67 (`:59,76`). No UART DTS node references them (core+iface only, §5); no hashed sleep cell exists in the Android header (§2) | https://github.com/torvalds/linux/blob/master/include/dt-bindings/clock/qcom,gcc-msm8998.h | **CONFIRMED** (IDs) / **UNKNOWN** (hashed form, unused) |
| 1.5 | BLSP1 UART branch CBCR (enable=halt reg, BIT0): UART1 `0x1a004`, UART2 `0x1c004`, UART3 `0x1e004` (`gcc-msm8998.c:1691-1695,1709-1713,1727-1731`) | https://github.com/torvalds/linux/blob/master/drivers/clk/qcom/gcc-msm8998.c | **CONFIRMED** |
| 1.6 | BLSP2 UART branch CBCR BIT0: UART1 `0x27004`, **UART2 `0x29004`**, UART3 `0x2b004` (`:1987-1991,2005-2009,2023-2027`). Roadmap's "`0x27004` for the console" is the UART1 row | https://github.com/torvalds/linux/blob/master/drivers/clk/qcom/gcc-msm8998.c | **CONFIRMED** values; console use **CORRECTED** (§6 F1) |
| 1.7 | AHB branches are *voted*, not plain CBCR: enable reg is **`0x52004`** BIT17 (BLSP1) / BIT15 (BLSP2); `0x17004`/`0x25004` are only the halt-status regs (`:1449-1453,1745-1749`). Sleep votes share `0x52004` BIT16/BIT14 (`:1678-1682,1974-1978`). Writing the halt reg as enable would be wrong | https://github.com/torvalds/linux/blob/master/drivers/clk/qcom/gcc-msm8998.c | **CONFIRMED** |
| 1.8 | SRC RCG `cmd_rcgr`: BLSP1 UART1/2/3 = `0x1a00c/0x1c00c/0x1e00c` (`:674,688,702`); BLSP2 UART1/2/3 = `0x2700c/0x2900c/0x2b00c` (`:884,898,912`). All six share `ftbl_blsp1_uart1_apps_clk_src` (15 entries, XO 19.2 MHz at `src=0,prediv=1`, rest GPLL0_OUT_MAIN; `:654-671`) | https://github.com/torvalds/linux/blob/master/drivers/clk/qcom/gcc-msm8998.c | **CONFIRMED** |
| 1.9 | Reset IDs/regs: `GCC_BLSP2_UART1_BCR`=34→`0x27000`, UART2=35→`0x29000`, UART3=36→`0x2b000` (`qcom,gcc-msm8998.h:240-242`; `gcc-msm8998.c:3243-3245`); BLSP1 UART BCRs 28/29/30→`0x1a000/0x1c000/0x1e000`; block BCRs `GCC_BLSP1_BCR`=27→`0x17000`, `GCC_BLSP2_BCR`=33→`0x25000` | https://github.com/torvalds/linux/blob/master/drivers/clk/qcom/gcc-msm8998.c | **CONFIRMED** |
| 1.10 | GCC regmap `max_register=0x8f000` (`:3322`); probe pokes `0x52008` BIT21 (`:3349`). DT window `0x100000/0xb0000` covers the vote reg `0x52004` (§5) | https://github.com/torvalds/linux/blob/master/drivers/clk/qcom/gcc-msm8998.c | **CONFIRMED** |
| 1.11 | Android HWIO header agrees register-for-register: `GCC_BLSP2_UART1/2/3_APPS_CBCR` = `0x27004/0x29004/0x2b004` (`msm-clocks-hwio-8998.h:158-160`), BLSP1 `0x1a004/0x1c004/0x1e004` (`:141-143`), AHB CBCR (halt) `0x25004/0x17004` (`:144,127`), CMD_RCGRs (`:84-86,99-101`), vote `GCC_APCS_CLOCK_BRANCH_ENA_VOTE=0x52004` (`:61`); Android `clock-gcc-8998.c` AHB entries are `local_vote_clk` with that vote reg, BIT17/BIT15 | https://android.googlesource.com/kernel/msm/+/android-msm-wahoo-4.4-android10-qpr2/include/dt-bindings/clock/msm-clocks-hwio-8998.h | **CONFIRMED** |
| 1.12 | GPLL0 parent of the non-XO freq entries: alpha PLL enable `0x52000` BIT0, output assumed 600 MHz only by back-solving the freq table (not stated as a rate in the driver) | https://github.com/torvalds/linux/blob/master/drivers/clk/qcom/gcc-msm8998.c | **CONFIRMED** (reg) / **UNKNOWN** (actual rate on taimen, never read back) |

## 2. Hashed Android IDs → upstream mapping (the 69-vs-68 proof)

Source: [A-clk](https://android.googlesource.com/kernel/msm/+/android-msm-wahoo-4.4-android10-qpr2/include/dt-bindings/clock/msm-clocks-8998.h)
(`include/dt-bindings/clock/msm-clocks-8998.h`, branch
`android-msm-wahoo-4.4-android10-qpr2`). Note: this header is *not*
present in the msm8998-mainline tree (checked `taimen/stable`:
`include/dt-bindings/clock/msm-clocks-8998.h` → 404; that tree uses
the upstream numeric header). "Downstream" here = Android vendor.

| # | Claim | Source URL | Verdict |
|---|---|---|---|
| 2.1 | `clk_gcc_blsp2_uart1_apps_clk = 0x8c3512ff` (`:191`) → upstream `GCC_BLSP2_UART1_APPS_CLK` **68**, CBCR `0x27004` | https://android.googlesource.com/kernel/msm/+/android-msm-wahoo-4.4-android10-qpr2/include/dt-bindings/clock/msm-clocks-8998.h | **CONFIRMED** |
| 2.2 | **`clk_gcc_blsp2_uart2_apps_clk = 0x1e1965a3` (`:192`) → upstream `GCC_BLSP2_UART2_APPS_CLK` 69**, CBCR `0x29004` BIT0, SRC `BLSP2_UART2_APPS_CLK_SRC`=28 / `0x2900c`. Any repo text equating `0x1e1965a3` with UART1/68 is wrong | https://android.googlesource.com/kernel/msm/+/android-msm-wahoo-4.4-android10-qpr2/include/dt-bindings/clock/msm-clocks-8998.h | **CONFIRMED** |
| 2.3 | `clk_gcc_blsp2_uart3_apps_clk = 0x382415ab` (`:193`) → 70 / `0x2b004` | https://android.googlesource.com/kernel/msm/+/android-msm-wahoo-4.4-android10-qpr2/include/dt-bindings/clock/msm-clocks-8998.h | **CONFIRMED** |
| 2.4 | `clk_gcc_blsp2_ahb_clk = 0x8f283c1d` (`:178`) → 54, vote `0x52004` BIT15; `clk_gcc_blsp1_ahb_clk = 0x8caa5b4f` (`:162`) → 37, BIT17 | https://android.googlesource.com/kernel/msm/+/android-msm-wahoo-4.4-android10-qpr2/include/dt-bindings/clock/msm-clocks-8998.h | **CONFIRMED** |
| 2.5 | BLSP1 UART hashed: UART1 `0xc7c62f90`, UART2 `0xf8a61c96`, UART3 `0xc3298bd7` (`:175-177`) → upstream 51/52/53, CBCRs `0x1a004/0x1c004/0x1e004` | https://android.googlesource.com/kernel/msm/+/android-msm-wahoo-4.4-android10-qpr2/include/dt-bindings/clock/msm-clocks-8998.h | **CONFIRMED** |
| 2.6 | SRC hashed cells: BLSP2 UART1/2/3 src = `0x562c66dc/0xdd448080/0x46b2e90f` (`:138-140`); BLSP1 = `0xf8146114/0xfc9c2f73/0x600497f2` (`:123-125`) → SRC ids 27/28/29 and 12/13/14 (§1.3) | https://android.googlesource.com/kernel/msm/+/android-msm-wahoo-4.4-android10-qpr2/include/dt-bindings/clock/msm-clocks-8998.h | **CONFIRMED** |
| 2.7 | Stock-taimen console clock cells are `0x1e1965a3` (core) + `0x8f283c1d` (iface) per rows 2.2/2.4 — consistent with the merged-DT cells recorded in `research/taimen-dtb.md` (§5/§7b) and the C.9/C.10 clock docs. The stock cell is therefore upstream **69**, never 68 | https://android.googlesource.com/kernel/msm/+/android-msm-wahoo-4.4-android10-qpr2/include/dt-bindings/clock/msm-clocks-8998.h | **CONFIRMED** |

## 3. TLMM `pinctrl-msm8998` — gpio4/gpio5 (and gpio45–48)

Sources: [U-pin](https://github.com/torvalds/linux/blob/master/drivers/pinctrl/qcom/pinctrl-msm8998.c)
· [U-msm](https://github.com/torvalds/linux/blob/master/drivers/pinctrl/qcom/pinctrl-msm.c)
· [A-pin](https://android.googlesource.com/kernel/msm/+/android-msm-wahoo-4.4-android10-qpr2/arch/arm/boot/dts/qcom/msm8998-pinctrl.dtsi)

| # | Claim | Source URL | Verdict |
|---|---|---|---|
| 3.1 | Per-pin regs `ctl=base+0x1000*id`, `io=+4`, `intr_cfg=+8`, `intr_status=+0xc` (`pinctrl-msm8998.c:34-37`); bases WEST `0x100000`, NORTH `0x500000`, EAST `0x900000` (`:12-14`). Hence gpio4 ctl=`0x104000`, gpio5 ctl=`0x105000` (WEST), inside TLMM `0x03400000/0xc00000` | https://github.com/torvalds/linux/blob/master/drivers/pinctrl/qcom/pinctrl-msm8998.c | **CONFIRMED** |
| 3.2 | Bits: mux=2, pull=0, drv=6, oe=9, in=0, out=1, intr_target=5 (KPSS val 3), polarity=1, detection=2 width 2 (`:38-51`, `nfuncs=10` `:33`) | https://github.com/torvalds/linux/blob/master/drivers/pinctrl/qcom/pinctrl-msm8998.c | **CONFIRMED** |
| 3.3 | `PINGROUP(4..7, WEST, blsp_spi8, blsp_uart8_a, …)` (`:1343-1346`) ⇒ funcs[0]=gpio, [1]=`blsp_spi8`, **[2]=`blsp_uart8_a`** (`:21-31`); group `blsp_uart8_a_groups` = gpio4,gpio5,gpio6,gpio7 (`:637-639`). Repo `kernel/qc8998tlmm.c:139-142` (mux 2, pins 4–7) is exact | https://github.com/torvalds/linux/blob/master/drivers/pinctrl/qcom/pinctrl-msm8998.c | **CONFIRMED** |
| 3.4 | Android stock console state `uart_console_active`: mux pins **gpio4,gpio5** `function="blsp_uart8_a"`, config drive-strength `<2>`, `bias-disable` (`msm8998-pinctrl.dtsi:23-36`). Full HS block `blsp2_uart2_active` = gpio4–7, same function/drive/bias (`:1551-1562`) — console subset is TX/RX only. Repo `qc8998tlmm.c:142-146` matches | https://android.googlesource.com/kernel/msm/+/android-msm-wahoo-4.4-android10-qpr2/arch/arm/boot/dts/qcom/msm8998-pinctrl.dtsi | **CONFIRMED** |
| 3.5 | The console pins are **not** in `lge/msm8998-taimen-pinctrl.dtsi` (fetched in full: no `uart_console_active`, no gpio4/5 UART state). Correct Android source is the base `qcom/msm8998-pinctrl.dtsi` above. Repo pointers to `taimen-pinctrl.dtsi` for this state are wrong-file (§6 F3) | https://android.googlesource.com/kernel/msm/+/android-msm-wahoo-4.4-android10-qpr2/arch/arm64/boot/dts/lge/msm8998-taimen-pinctrl.dtsi | **CORRECTED** (source location only) |
| 3.6 | BT sibling for context: `PINGROUP(45..48, EAST, blsp_spi3, blsp_uart3_a, …)` (`:1384-1387`) ⇒ `blsp_uart3_a` also mux index 2, on gpio45–48 (EAST: ctl `0x92d000+`). Upstream DTS `blsp1_uart3_on` uses exactly gpio45–48/`blsp_uart3_a`/drv2/bias-disable (§5) | https://github.com/torvalds/linux/blob/master/drivers/pinctrl/qcom/pinctrl-msm8998.c | **CONFIRMED** |
| 3.7 | Drive-strength encoding: regval→mA is `(val+1)*2` (`pinctrl-msm.c:343-346`), i.e. val=mA/2−1 (drv<2> ⇒ field 0); pulls NO_PULL=0/PULL_DOWN=1/KEEPER=2/PULL_UP=3 (`:336-340`); mux mask `GENMASK(mux_bit+order_base_2(nfuncs)−1, mux_bit)` (`:197`) = 4 bits for nfuncs=10. Repo `qc8998tlmm.c` header fields match | https://github.com/torvalds/linux/blob/master/drivers/pinctrl/qcom/pinctrl-msm.c | **CONFIRMED** |
| 3.8 | `ngpios=150` (`:1514`), pins GPIO_0–149 plus specials SDC2_CLK/CMD/DATA (`0x999000`, pull 14/11/9, drv 6/3/0) and UFS_RESET (`0x19d000`) (`:1489-1492`). Repo window-compression table (`qc8998tlmm.c:308-329`) was machine-checked against all 150 upstream `PINGROUP` bases: **zero mismatches** | https://github.com/torvalds/linux/blob/master/drivers/pinctrl/qcom/pinctrl-msm8998.c | **CONFIRMED** |
| 3.9 | Only compatible upstream: `qcom,msm8998-pinctrl` (`:1525`) | https://github.com/torvalds/linux/blob/master/drivers/pinctrl/qcom/pinctrl-msm8998.c | **CONFIRMED** |

## 4. `msm_serial` UARTDM v1.4 registers vs repo drivers

Source: [U-ser](https://github.com/torvalds/linux/blob/master/drivers/tty/serial/msm_serial.c)
(Android 4.4 `msm_serial.c` defines are identical for every row below).

| # | Claim | Source URL | Verdict |
|---|---|---|---|
| 4.1 | `MR1=0x00, MR2=0x04, SR/CSR=0x08, CR=0x10, IMR/ISR=0x14, IPR=0x18, TFWR=0x1c, RFWR=0x20` (`msm_serial.c:33,41,56,61,86,99-101,115`). Note SR (read) and CSR (baud, write) share `0x08` | https://github.com/torvalds/linux/blob/master/drivers/tty/serial/msm_serial.c | **CONFIRMED** |
| 4.2 | SR bits TX_EMPTY=BIT3, TX_READY=BIT2, RX_READY=BIT0 (`:120-123`); CR cmds RESET_RX=(1<<4), RESET_TX=(2<<4), RESET_TX_READY=(3<<8), TX_ENABLE=BIT2, RX_ENABLE=BIT0 (`:63-64,79,81,83`); ISR_TX_READY=BIT7 (`:129`) | https://github.com/torvalds/linux/blob/master/drivers/tty/serial/msm_serial.c | **CONFIRMED** |
| 4.3 | DM regs: `UARTDM_TF=UARTDM_RF=0x70` (`:59,126`), `UARTDM_DMRX=0x34`, `RX_TOTAL_SNAP=0x38`, `NCF_TX=0x40`, `RXFS=0x50`, `DMEN=0x3c` (`:131-147`) | https://github.com/torvalds/linux/blob/master/drivers/tty/serial/msm_serial.c | **CONFIRMED** |
| 4.4 | v1.4 DMEN semantics: TX_BAM=BIT2 / RX_BAM=BIT3 are the **1P4** bits; TX_DM=BIT0 / RX_DM=BIT1 are <1P4 (`:139-143`); SC bits 4/5 (`:136-137`). Compatible `qcom,msm-uartdm-v1.4`→`UARTDM_1P4` (`:1794`). Repo writes DMEN=0 only, so this distinction cannot bite v0 | https://github.com/torvalds/linux/blob/master/drivers/tty/serial/msm_serial.c | **CONFIRMED** |
| 4.5 | Polled TX: `msm_wait_for_xmitr` spins SR.TX_EMPTY/ISR.TX_READY (500k×1µs timeout) then CR=RESET_TX_READY (`:409-421`); `msm_reset_dm_count` = wait + NCF_TX=count + readback (`:444-449`); `msm_poll_put_char` = IMR=0, reset_dm_count(1), spin SR.TX_READY, write TF, spin again, restore IMR (`:1519-1544`) | https://github.com/torvalds/linux/blob/master/drivers/tty/serial/msm_serial.c | **CONFIRMED** |
| 4.6 | Earlycon DM setup: DMEN=0, CR RESET_RX, CR RESET_TX, CR **TX_ENABLE only** (`:1751-1754`) | https://github.com/torvalds/linux/blob/master/drivers/tty/serial/msm_serial.c | **CONFIRMED** |
| 4.7 | Repo `kernel/qcuartdm.c:90-110` register defines (SR `0x08` bits 0/2/3, CR `0x10`, ISR/IMR `0x14` BIT7, TFWR `0x1c`, DMEN `0x3c`, NCF_TX `0x40`, TF/RF `0x70`, window `0x74`) match rows 4.1–4.3 exactly; its DMEN comment (`:163-164`, "bits 0/2 TX and 1/3 RX for <1.4/1.4") is the correct pairing. Shim `boot/uart.c:38-63,114-125` quoted defines likewise match (incl. `DMRX 0x34`, `RX_TOTAL_SNAP 0x38`, `RXFS 0x50`, CSR/SR both `0x08`) | https://github.com/torvalds/linux/blob/master/drivers/tty/serial/msm_serial.c | **CONFIRMED** |
| 4.8 | Repo *sequence* differences (offsets all correct): `qcuartdm_init_hw` also sets CR_RX_ENABLE (upstream earlycon sets TX only); poll loops are unbounded vs upstream timeout/restore-IMR. Both differences are acknowledged in `qcuartdm.c:161-188` and are behaviour, not register values | https://github.com/torvalds/linux/blob/master/drivers/tty/serial/msm_serial.c | **CONFIRMED** (offsets) — sequence **CORRECTED** if ever claimed identical to earlycon |

## 5. `serial@0c1b0000` wiring — upstream vs downstream vs Android

| # | Claim | Source URL | Verdict |
|---|---|---|---|
| 5.1 | Upstream: `blsp2_uart1: serial@c1b0000`, compat `qcom,msm-uartdm-v1.4`+`qcom,msm-uartdm`, reg `0x0c1b0000/0x1000`, IRQ SPI114 level-high, clocks **`GCC_BLSP2_UART2_APPS_CLK` (69) + `GCC_BLSP2_AHB_CLK` (54)**, names core/iface, `status="disabled"`, **no pinctrl-0, no dmas** (`msm8998.dtsi:2553-2561`) | https://github.com/torvalds/linux/blob/master/arch/arm64/boot/dts/qcom/msm8998.dtsi | **CONFIRMED** |
| 5.2 | Upstream sibling: `blsp1_uart3: serial@c171000` clocks `GCC_BLSP1_UART3_APPS_CLK`+AHB, dmas `blsp1_dma 4/5`, pinctrl `blsp1_uart3_on` (gpio45–48, §3.6), disabled (`:2298-2310,1145-1173`). Upstream has **no** BLSP1 DM node at `0xc170000` and **no** BLSP2-UART1 pinctrl state at all | https://github.com/torvalds/linux/blob/master/arch/arm64/boot/dts/qcom/msm8998.dtsi | **CONFIRMED** |
| 5.3 | Upstream GCC node: `gcc: clock-controller@100000`, `qcom,gcc-msm8998`, reg `0x00100000/0xb0000`, clocks rpmcc XO + sleep_clk (`:819-827`) | https://github.com/torvalds/linux/blob/master/arch/arm64/boot/dts/qcom/msm8998.dtsi | **CONFIRMED** |
| 5.4 | Downstream msm8998-mainline `taimen/stable` (`8b054d60`, 2021-05-17): its `msm8998.dtsi:2200-2205` has the identical `blsp2_uart1` node with `GCC_BLSP2_UART2_APPS_CLK`, and `msm8998-google-wahoo.dtsi` contains **no** `blsp2_uart1`/`serial@0c1b0000`/`uartblsp2dm1` override at all — no status, no clocks, no pinctrl. It only enables `&blsp1_uart3`+BT (`wahoo.dtsi:68-80`), leaves `/aliases` empty and no stdout-path (`:17-24`), and sets `&tlmm gpio-reserved-ranges=<0 4>,<81 4>` (`:306-308`). Console gap in downstream wahoo is real | https://gitlab.com/msm8998-mainline/linux/-/blob/taimen/stable/arch/arm64/boot/dts/qcom/msm8998-google-wahoo.dtsi | **CONFIRMED** |
| 5.5 | Android vendor base: `uartblsp2dm1: serial@0c1b0000` clocks `clk_gcc_blsp2_uart2_apps_clk` (hashed `0x1e1965a3`) + `clk_gcc_blsp2_ahb_clk`, IRQ `0 114 0`, disabled (`arch/arm/boot/dts/qcom/msm8998.dtsi:615-624`); `uartblsp1dm1: serial@0c170000` likewise uses `clk_gcc_blsp1_uart2_apps_clk` (`:605-613`). Taimen overlay enables it with pinctrl: `&uartblsp2dm1 {status="ok"; pinctrl-0=<&uart_console_active>;}` (`lge/msm8998-taimen.dtsi:178-182`) | https://android.googlesource.com/kernel/msm/+/android-msm-wahoo-4.4-android10-qpr2/arch/arm/boot/dts/qcom/msm8998.dtsi | **CONFIRMED** |
| 5.6 | Android HS numbering at the same PAs: `blsp2_uart1_hs: uart@c1af000`→`clk_gcc_blsp2_uart1` (`msm8998-blsp.dtsi:756-782`), `blsp2_uart2_hs: uart@c1b0000`→`clk_gcc_blsp2_uart2` (`:793-819`). Proves GCC-UART2-at-`0xc1b0000` is the vendor's own mapping, not an upstream bug | https://android.googlesource.com/kernel/msm/+/android-msm-wahoo-4.4-android10-qpr2/arch/arm/boot/dts/qcom/msm8998-blsp.dtsi | **CONFIRMED** |
| 5.7 | Interpretation: is the upstream UART2 clock for `blsp2_uart1` a bug/quirk? No — identical in vendor DTS+driver, downstream DTS, and hashed header. It is a DM-vs-GCC numbering offset (DM1 = GCC UART2). Silicon-design rationale for the naming: **UNKNOWN** from source alone, operationally irrelevant | https://github.com/torvalds/linux/blob/master/arch/arm64/boot/dts/qcom/msm8998.dtsi | **CORRECTED** (not a quirk) / naming rationale **UNKNOWN** |

## 6. Repo places relying on wrong Linux values

| # | Location | Problem | Correct value |
|---|---|---|---|
| F1 | `research/c8-roadmap-draft.md:115-119` (WP9.1a minimal list) | Prescribes `GCC_BLSP2_UART2…`'s slot as "`GCC_BLSP2_UART1_APPS_CLK` (id 68; CBCR `0x27004` bit0)" and "`GCC_BLSP2_UART1_BCR` (`0x27000`)". Its own ⚠ at `:127-130` already doubts this. Resolution (§§2,5): **69 is correct in all three trees** — implementing the 9.1a list literally ungates HS UART1 @`0xc1af000` and leaves the console gated. **Load-bearing** | id **69**, CBCR `0x29004` BIT0, SRC id 28 `0x2900c`, reset id 35 `0x29000` |
| F2 | `research/c8-roadmap-draft.md:111-113,280-281`; `kernel/TAIMEN:34`, `kernel/TAIMENRD` (GCC comment) | Match list "both `qcom,gcc-msm8998` and `qcom,gcc-8998-v2`" is incomplete: Android v1 string `qcom,gcc-8998` also exists (`msm8998.dtsi:925`); stock v2.1 chain is v2.1→v2 (`gcc-8998-v2`, `msm8998-v2.dtsi:320`). Window `0x100000/0xb0000` in the same text is correct | Match all three strings; stock taimen binds via `-v2` |
| F3 | `research/c8-roadmap-draft.md:181`; `docs/device-tree.md:37` | "`uart_console_active` … from Android `taimen-pinctrl.dtsi`" — wrong file (§3.5). The pin numbers in `kernel/qc8998tlmm.c:142-144` are nevertheless correct | Source: Android base `qcom/msm8998-pinctrl.dtsi:23-36` |
| F4 | `kernel/qcuartdm.c:24,38,87,369-370`; `boot/uart.c:111`; `docs/hardware.md:53`; `research/linux-references.md:42,188`; `kernel/TAIMEN:7` | "BLSP2 UART1" used for the console without layer qualification. True as DM label, wrong if read as GCC clock name (→68). Also `qcuartdm.c:369` calls BLSP1 BT UART3 a UARTDM example: in *stock* merged DT that block is HSUART (`qcom,msm-hsuart-v14`, frag102), so `qcuartdm` never binds it there; only upstream/downstream DTS model UART3@`0xc171000` as DM. No code impact (driver matches compatibles), but docs/comments should read "BLSP2 DM1 (GCC UART2)" | Label by layer (§0 table) |
| F5 | C9 branch only (not `main`): `kernel/qc8998gcc.c:69` comment "`GCC_BLSP2_UART1_APPS_CLK` (68, taimen console UART on BLSP2)" | Stale comment contradicting its own code: branch table `{68,0x27004},{69,0x29004}` (`:193-194`) and `xlate: 0x1e1965a3→69` (`:298`) are correct. On `main` there is no `qc8998gcc.c` yet (`git ls-tree HEAD kernel/`), so a 9.1a implementer on `main` must take 69 from this doc, not from the roadmap | Comment → UART2/69; code already right |
| F6 | `docs/msm8998-clock-dependencies.md` (untracked worktree copy at fetch time) | Values checked: 69/`0x29004`/`0x2900c`/SRC28, votes `0x52004` BIT15/BIT17, hashed `0x1e1965a3/0x8f283c1d/0xc3298bd7/0x8caa5b4f`, GPLL0 `0x52000` BIT0 — **all CONFIRMED** (§§1–2). Caveat only: it describes the C9-branch driver (`c40cf0d`), which is not on `main`; and its `:62-65` "downstream" citations are the Android vendor files of §2/§5.5, correctly numbered | No value change |

Confirmed-correct repo drivers (no action): `kernel/qcuartdm.c`
register map (§4.7), `boot/uart.c` register map and quoted upstream
sequence (§4.5–4.7), `kernel/qc8998tlmm.c` windows/bits/groups/drive
encoding (§3.3,3.7,3.8). `research/taimen-dtb.md` stock-DT UART/clock
cells agree with §2/§5.5.

## 7. UNKNOWNs

- Why silicon/GCC numbering offsets DM numbering by one (§5.7): source
  shows the mapping consistently; rationale not in-tree.
- Hashed forms of BLSP sleep clocks (ids 50/67): absent from
  `msm-clocks-8998.h`; no DTS UART node consumes them (§1.4).
- Actual GPLL0_OUT_MAIN rate and whether ABL left it enabled (§1.12):
  only the 19.2 MHz XO freq-table entry is proven on the console path.
- Intent behind downstream wahoo leaving `blsp2_uart1` disabled with
  no pinctrl (§5.4): fact confirmed, intent unknown.
- Whether ABL leaves branch 69 + vote 54 ungated at handoff (the
  standing `qcuartdm` assumption) is a hardware question, not settled
  by any Linux source above.

## Appendix — fetch provenance (2026-12-20)

GitHub raw returned HTTP 429 for two files; those were fetched from
the identical kernel.org mirror (sizes/hashes below = workspace copies
in `/tmp/opencode/c10-a6-linuxref/`).

| file | bytes | sha256 (prefix) |
|---|---|---|
| `drivers/clk/qcom/gcc-msm8998.c` | 88548 | `b76f60946140…` |
| `include/dt-bindings/clock/qcom,gcc-msm8998.h` | 11060 | `2a37bb6fe9e1…` |
| `drivers/pinctrl/qcom/pinctrl-msm8998.c` | 48633 | `4bd3be4db2a8…` |
| `drivers/tty/serial/msm_serial.c` | 48079 | `495b314a7b6a…` |
| `arch/arm64/boot/dts/qcom/msm8998.dtsi` | 77917 | `599a534535e7…` |
| Android `msm-clocks-8998.h` (decoded) | 22074 | googlesource TEXT endpoint above |
| msm8998-mainline `taimen/stable` | — | commit `8b054d60ba97…` (GitLab API) |
| Android kernel | — | sparse clone of `android-msm-wahoo-4.4-android10-qpr2` (`arch/arm/boot/dts/qcom/`, `lge/`, `drivers/clk/msm/clock-gcc-8998.c`, `msm-clocks-hwio-8998.h`) |

Key URLs: torvalds/linux master (gcc-msm8998.c, qcom,gcc-msm8998.h,
pinctrl-msm8998.c, pinctrl-msm.c, msm_serial.c, msm8998.dtsi via
github.com/torvalds/linux/blob/master/… and
git.kernel.org/pub/scm/linux/kernel/git/torvalds/linux.git/plain/…) ·
gitlab.com/msm8998-mainline/linux/-/blob/taimen/stable/… ·
android.googlesource.com/kernel/msm/+/android-msm-wahoo-4.4-android10-qpr2/…
