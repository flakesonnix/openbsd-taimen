# Serial-free hardware test — gated first-boot procedure (taimen)

First hardware boot using only a normal USB-C **data** cable:
fastboot + CDC ACM gadget (`kernel/qcdwc3dev.c`) + shim ramoops
record + splash framebuffer fallback. No cereal/UART cable is a
prerequisite. This procedure runs **no step until its gate passes**.
Paper plan until then; see “Status” in `docs/phase-d-plan.md`
(D.0 backup 4/50 + D.7 owner data-loss acknowledgement at last report; execution release still separate) and `docs/usb-debugging.md`.

> **NO-GO until §0 and §1 both pass.** Unlock wipes userdata once,
> irreversibly. A normal cable, a charged phone, or spare time does
> not waive either gate. Never `flash`/`erase`/`set_active`/
> `unlock_critical`, never relock with custom images. Iterate only
> via `fastboot boot` (RAM, non-persistent); stock slot untouched.

## 0. Gate A — backup satisfied (50/50 or signed declaration)

- [ ] `docs/backup-checklist.md` §0–§12 fully ticked and
      verify-by-opening done (or §12 sacrificial-device declaration
      signed). Host cross-check: `tools/verify_backup.sh`.
- [ ] Factory archive durable + SHA-256 re-verified *on the boot
      host*: `taimen-rp1a.201005.004.a1-factory-2f5c4987.zip`,
      `2f5c4987a8e1c29bb2843d7f7d36721d52f2eb25a0fe4c74b3590e34a06eb44f`
      (factory image ≠ backup; both required). Durable copy (D.5):
      P53 `/mnt/data/taimen-factory/<same file>`, SHA-256 verified
      there; `/tmp` copies are staging only. Run
      `tools/recovery_dryrun.sh` (host-only) — must PASS.
- [ ] LineageOS-vs-stock resolved (D.1: stock, done 2026-12-20;
      re-check fresh if device changed) and recovery build matches
      resolved identity. OEM-unlock toggle present on *this* unit
      (Verizon units can never unlock; owner confirmed 2026-12-20
      that OEM unlocking is enabled — no D.7 readback; previous
      `sys.oem_unlock_allowed=0`).

Any unticked item ⇒ **NO-GO**. Do not proceed to §1 “to test”.

## 1. Gate B — unlock, separate consent

- [ ] `docs/unlock-decision.md` §6 all pre-unlock boxes ticked and
      §7 signed **GO** (any unticked box ⇒ NO-GO regardless).
- [ ] Phase D read-only fastboot set recorded (D.2: only
      `product=taimen` answered on ABL TMZ30m; acceptable — record
      “not supported”, do not retry with `getvar all`).
- [ ] **Renewed consent at execution time** (separate signature,
      unlock-decision §7 last line), then only:
      `fastboot flashing unlock` + on-device confirm. Standard
      unlock only. This erases userdata; nothing afterwards
      restores it.

## 2. Preflight (host-only, after gates)

1. Verify every artifact hash before any boot:
   `bsd.rd.taimen` (promoted TAIMENRD; hash in
   `docs/hardware-test-plan.md`), shim image, `probes/manifest.txt`
   on mireo (`~/taimen-c3/probes/`). Rebuild probes via
   `tools/make_probes.py` if absent. Never boot unverified images.
2. Confirm `qcdwc3dev` in config actually built
   (`kernel/TAIMEN{,RD}`: `qcdwc3dev* at fdt?`, `simplefb*` +
   `wsdisplay*` present) and a **data** cable (charge-only ⇒ no
   fastboot, no CDC). Host: `adb`/`fastboot` (platform-tools ≥
   28.0.2 for any later recovery), `lsusb` ready.
3. Charge >50%. Note current slot (expect `_b` fallback; re-read —
   OTAs swap slots). Start logging every host command + SHA-256.

## 3. Fastboot boot probes (RAM-only, one codec each)

Enter bootloader (Power+Vol− or consented `adb reboot
bootloader`); confirm exactly one `taimen` in `fastboot devices`.

```sh
fastboot boot ~/taimen-c3/probes/probe_p1_gzip.img   # then p2, p0
```

Order P1→P2→P0 per `docs/phase-d-plan.md` (P3 legacy-LZ4 optional
negative control). Each `fastboot boot` is a fresh explicit use.

Pass (serial-free): ABL accepts (host returns OKAY) **and** one of:
ramoops “TAIM”-class probe record read back after warm reset, or
FB0-visible marker if the probe variant includes it. Note honestly:
stock probes print to UARTDM; without a tap, host acceptance +
ramoops/FB variants are the evidence. Record winning codec + load
PA/DTB PA/EL/cache/initrd bounds. Fail ⇒ §6 abort for that variant.

## 4. Shim + kernel boot (winning codec only)

```sh
# shim-image + raw stock bsd.rd baseline, then promoted bsd.rd.taimen
fastboot boot <boot.img>   # built per tests/build_bootimg_e2e.sh
```

Expect, in order: splash persists (FB0a) → optional FB0b/FB0c
patterns → ramoops diag written (warm-reset readable) → kernel
autoconf incl. `qc8998gcc0`, `qc8998tlmm0`, `qcdwc3dev0 … DWC3
peripheral running (polled CDC ACM)` → `root on rd0a swap on rd0b`
installer prompt. Kernel `printf` reaches CDC only if/when the
`console_write` consdev wiring has landed — otherwise judge kernel
progress by FB2/FB1 + CDC tty (`dmesg`), not by expecting a log
stream on CDC (`docs/usb-debugging.md` §2).

## 5. CDC ACM enumeration + installer checks

```sh
lsusb -d 1209:0001          # expect pid.codes TEST device, serial taimen0001
# open host ACM node raw (115200 8N1 no flow control is fine; baud virtual)
uname -a                    # expect OpenBSD TAIMENRD banner
```

Pass criteria: enumerates; shell `(S)hell?` → `#`; `uname -a`
answers; `dmesg` shows DWC3 running line; installer reachable via
CDC tty getty. Record: attach failures verbatim (`: no registers`
etc. = abort tty expectations, not necessarily boot). Non-115200
`stty` rejection is correct v0 behaviour, not a failure.

## 6. Abort criteria — stop, record, triage (do not retry blind)

“Abort” = stop sending boots, reset/power-cycle, keep log + image
SHA-256, triage via `docs/usb-debugging.md` §5 before any retry.

- No probe marker and no ramoops record after warm reset →
  abort variant (codec/PA/EL rejection). Do not reboot same image.
- Ramoops “TAIM” present but kernel silent → DTB/memory-map or
  stdout-target issue (F11/F12); capture ABL DTB via probe.
- Kernel prints/CCDC up then panic or watchdog loop → keep dumps
  verbatim; driver/clock (GCC/BLSP/DWC3) next, not a reflash.
- FB2 completely blind → bad `format` suppressed all consoles;
  reboot to ABL, roll back shim, re-probe FB0b/c.
- **Safety aborts (override all):** fastboot rejects image,
  verified-bootstate red/yellow, unexpected slot change, device
  vanishes or enumerates as QDLoader 9008 (`05c6:9008`, EDL) →
  stop at once, touch nothing else, follow recovery below.
  Never `flash`/`erase`/`set_active`/`unlock_critical` as reaction.

## 7. Recovery links (read before §3, use on any safety abort)

- Decision tree / ABL-alive restore / EDL stop:
  `research/recovery-plan.md` (§4, §5, §8 = STOP, no procedure).
- Stepwise manual restore + slot/relock rules:
  `docs/recovery-procedure.md` (every device-changing step there
  needs its own `[OWNER-AUTH REQUIRED]`; EDL row = stop).
- Probe/abort detail: `docs/hardware-test-plan.md`;
  observability/triage: `docs/usb-debugging.md`.

EDL (9008) has **no known recovery** on retail taimen — prevention
is the plan: `fastboot boot` only, stock slot untouched, firmware
partitions never flashed experimentally.
