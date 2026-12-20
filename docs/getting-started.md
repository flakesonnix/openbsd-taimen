# Getting started — your first hour in this repo

Welcome. This walkthrough takes you from a fresh checkout through
four milestones — host tests pass (§1), the boot shim builds (§2),
the shim boots a synthetic payload under QEMU (§3), and the shim boots
a real stock OpenBSD `bsd.rd` (§4) — then points you at building your
own TAIMEN kernel in the OpenBSD VM (§5). Nothing here touches a
physical phone: no unlocking, no flashing (see `README.md`).

Commands are copy-pasteable from the repo root unless they say
otherwise. Where a command runs on mireo, you will see `ssh mireo …`;
run the rest wherever you are checked out.

## 0. Prerequisites

You need:

- **NixOS with `nix`**, either on this workstation or via SSH to mireo
  (`ssh mireo`, repo mirror at `~/taimen-c3/repo`). mireo is where the
  builds and QEMU runs are normally done.
- **`qemu-system-aarch64`** (QEMU `virt`, `cortex-a57`; on mireo it is
  the system install — do not use the OpenBSD VM for these boots).
- **`dtc`** (device-tree compiler) for building DTB fixtures.
- **`python3`** for the host tests — on mireo, `python3` may not be on
  `PATH`, which is why §1 uses `nix shell nixpkgs#python3`.
- **`ssh`, `rsync`, `curl`, `sha256sum`** for the mireo and download
  steps.

Check what you have:

```sh
qemu-system-aarch64 --version
command -v nix dtc ssh rsync curl sha256sum
```

If `dtc` is missing, the commands below fetch it with
`nix shell nixpkgs#dtc …`. Alternatively run `nix develop` once —
`shell.nix` gives you `qemu`, `dtc`, `python3` (+`lz4`) and `git` (but
its `gcc-arm-embedded` must **not** be used for the shim, §7.1; §2's
per-command `nix shell` forms are authoritative).

## 1. Host tests

First, prove the host-side Python tools work. Run:

```sh
nix shell nixpkgs#python3 --command python3 -m unittest discover -s tests
```

(If `python3` is already on your `PATH`, plain
`python3 -m unittest discover -s tests` is equivalent.)

What you should see: a line of dots, then `OK` — e.g. `Ran 33 tests …
OK` (the count grows as tests are added). If this fails, fix it before
going any further; every later step assumes a green host suite. The
tests cover the boot-image parser (`tools/bootimg_info.py`), the
miniroot extractor (`tools/extract_mrfs.py`) and negative cases
(`tests/test_negative.py`).

## 2. Build the shim

The shim in `boot/` is a freestanding AArch64 bare-metal program, so
it needs the `aarch64-none-elf-` cross toolchain — **not**
`gcc-arm-embedded` (§7.1). The canonical build runs on mireo (this is
the recipe from `boot/README.md`, the shim's own user guide):

```sh
rsync -a boot tests tools mireo:~/taimen-c3/repo/

# QEMU harness build (PL011 console, fake DTB address forced):
ssh mireo 'cd ~/taimen-c3/repo && nix shell nixpkgs#gnumake \
  nixpkgs#pkgsCross.aarch64-embedded.buildPackages.gcc \
  nixpkgs#pkgsCross.aarch64-embedded.buildPackages.binutils \
  nixpkgs#dtc --command sh -c \
  "make -C boot clean && make -C boot TEST_HARNESS=1 CROSS=aarch64-none-elf-"'
```

`TEST_HARNESS=1` matters under QEMU: it forces entry with
`x0 = 0x44000000` (your DTB fixture), because the QEMU loader passes
no DTB pointer (§7.2). Outputs: `boot/shim.elf` (harness form),
`boot/shim.bin`, `boot/shim-image.bin` (Image-header form). Locally,
drop the `rsync`/`ssh` wrappers and run the same inner `nix shell …`
command from the repo root.

For the eventual device boot, the variant is
`UART=UARTDM SHIM_BASE=0x80008000` (real DTB in `x0`, taimen UARTDM
console) — do not run that variant under the QEMU PL011 harness; see
`boot/README.md` for both recipes. Always `make clean` when switching
variants: objects are not rebuilt on flag-only changes.

## 3. Run the shim under QEMU with a synthetic payload

Now prove the shim can load a payload and jump to it. The synthetic
payload is `tests/payload.S`: it prints `PAYLOAD-ALIVE` plus its entry
registers (`x0=esym`, `x2=dtb`) and spins. The harness
(`tools/qemu_harness.sh`) loads the shim at `0x40000000`, your DTB
fixture at `0x44000000`, and the payload ELF at `0x48000000` on a
512 MiB QEMU `virt` machine.

Quick way — the regression runner builds the payload and DTB for you
in a temp dir and calls the harness (case 2 rebuilds the shim, case 3
is the synthetic physical payload):

```sh
RUN_CASES="2 3" bash tests/run_qemu_regression.sh
```

(on mireo: `ssh mireo 'cd ~/taimen-c3/repo && RUN_CASES="2 3" bash tests/run_qemu_regression.sh'`).
Expect `CASE 3 (qemu-synthetic-physical): PASS`.

To see the moving parts, here is the manual equivalent — this is
exactly what case 3 does (payload `p_paddr=0x50000000`, DTB
`/chosen linux,initrd-start/end` covering the payload at
`0x48000000`):

```sh
# 1. build the payload ELF
nix shell nixpkgs#pkgsCross.aarch64-embedded.buildPackages.gcc \
  nixpkgs#pkgsCross.aarch64-embedded.buildPackages.binutils \
  --command aarch64-none-elf-gcc -nostdlib -static \
  -T tests/payload.ld -o /tmp/payload_phys.elf tests/payload.S

# 2. build a tiny DTB whose initrd bounds cover that payload file
SZ=$(wc -c < /tmp/payload_phys.elf)
END_HEX=$(printf '0x%x' $(( (0x48000000 + SZ + 0xfff) & ~0xfff )))
cat > /tmp/test.dts <<EOF
/dts-v1/;
/ {
 #address-cells = <2>; #size-cells = <2>;
 compatible = "google,taimen", "qcom,msm8998";
 model = "QEMU Shim Test";
 memory@40000000 { device_type = "memory"; reg = <0x00000000 0x40000000 0x00000000 0x20000000>; };
 chosen {
  bootargs = "console=ttyMSM0,115200,n8 earlycon=msm_serial_dm,0xc1b0000 androidboot.hardware=taimen androidboot.dtbo_idx=12";
  linux,initrd-start = <0x00000000 0x48000000>;
  linux,initrd-end = <0x00000000 $END_HEX>;
  stdout-path = "serial0";
 };
 aliases { serial0 = "/serial@9000000"; };
 serial@9000000 { compatible = "arm,pl011"; reg = <0x00000000 0x09000000 0x00000000 0x00001000>; };
};
EOF
nix shell nixpkgs#dtc --command dtc -I dts -O dtb -o /tmp/test.dtb /tmp/test.dts

# 3. boot shim -> payload through the harness, then check the marker
bash tools/qemu_harness.sh boot/shim.elf /tmp/test.dtb /tmp/payload_phys.elf /tmp/case3.log
grep PAYLOAD-ALIVE /tmp/case3.log
```

`grep` printing `PAYLOAD-ALIVE` means you passed. (QEMU `rc=124` is
the harness timeout kill — the payload spins after printing, by
design.) The log should show the shim banner, `dtb_pa=0x…44000000`,
`PT_LOAD` lines, `shim: jumping to kernel`, then `PAYLOAD-ALIVE`.

## 4. Boot a real OpenBSD kernel (stock `bsd.rd`)

Next, boot the real thing: the stock OpenBSD 8.0 arm64 ramdisk kernel,
`bsd.rd`, through the unmodified shim. First download it and verify
its checksum against the CDN `SHA256` file (the script in §5 downloads
its own copies the same way):

```sh
mkdir -p ~/taimen-c3
curl -fL -o ~/taimen-c3/bsd.rd https://cdn.openbsd.org/pub/OpenBSD/8.0/arm64/bsd.rd
curl -fsSL -o ~/taimen-c3/SHA256 https://cdn.openbsd.org/pub/OpenBSD/8.0/arm64/SHA256
expected=$(sed -n 's/^SHA256 (bsd\.rd) = //p' ~/taimen-c3/SHA256)
actual=$(sha256sum ~/taimen-c3/bsd.rd | awk '{print $1}')
[ "$expected" = "$actual" ] && echo "bsd.rd SHA256 OK" || echo "SHA256 MISMATCH"
```

You should see `bsd.rd SHA256 OK` (at the time of writing the file is
19,851,545 B with SHA-256 starting `c22318df…`; see
`research/openbsd80-abi.md`). Then boot it. Setting `BSDRD`
explicitly pins the payload kind — without it, the script prefers
`~/taimen-c3/bsd.rd.taimen` if present and otherwise falls back to
stock with a `WARNING` (a PASS on that fallback proves stock, **not**
TAIMENRD):

```sh
BSDRD=$HOME/taimen-c3/bsd.rd bash tests/run_taimenrd_boot.sh --dry-run
BSDRD=$HOME/taimen-c3/bsd.rd bash tests/run_taimenrd_boot.sh
```

(on mireo: `ssh mireo 'cd ~/taimen-c3/repo && BSDRD=$HOME/taimen-c3/bsd.rd bash tests/run_taimenrd_boot.sh'`).
The `--dry-run` first checks that shim/payload/tools resolve without
starting QEMU. The full run regenerates a patched QEMU-`virt` DTB
fixture, boots shim → `bsd.rd`, and passes iff the serial log shows
`OpenBSD 8.0 (RAMDISK)`, `root on rd0a`, and `Welcome to the
OpenBSD/arm64 8.0 installation program.`. It burns the whole
`TAIMENRD_TIMEOUT` (default 240 s) because the guest waits at the
installer prompt and is killed by timeout — `rc=124` there is
expected, and the script prints `PASS` when the three markers match.
(Regression-suite equivalent: `RUN_CASES="5" bash
tests/run_qemu_regression.sh`, which defaults to
`~/taimen-c3/bsd.rd`.)

## 5. Build the TAIMEN kernel in the OpenBSD VM

An OpenBSD kernel must be built by OpenBSD's own toolchain, so you
build it inside a throwaway OpenBSD 8.0/arm64 VM on mireo. The full
guide is **`tools/vm/README.md`**; the condensed version:

```sh
# from your checkout: put the VM script on mireo
ssh mireo 'mkdir -p ~/taimen-c3/vm'
rsync -a tools/vm/ mireo:~/taimen-c3/vm/

# on mireo: first-time install (downloads + unattended install + ssh
# check, several minutes), then boot and leave QEMU running:
ssh mireo
~/taimen-c3/vm/build-openbsd-vm.sh
OPENBSD_VM_KEEP_RUNNING=1 ~/taimen-c3/vm/build-openbsd-vm.sh --boot-only

# copy the kernel sources in (guest /tmp is cleared every boot,
# so do this after the VM is up; run from the repo mirror):
cd ~/taimen-c3/repo
ssh-key=~/taimen-c3/vm/id_vm_ed25519
scp -P 2222 -i $ssh-key ~/taimen-c3/vm/sys.tar.gz taimen@localhost:/tmp/
ssh -p 2222 -i $ssh-key taimen@localhost 'mkdir -p /tmp/taimen'
scp -P 2222 -i $ssh-key kernel/qcuartdm.c kernel/TAIMEN \
    patches/0001-qcuartdm-driver.patch taimen@localhost:/tmp/taimen/
```

Then build as root on the guest serial console (the script sends each
quoted string as one line; long builds do **not** block — launch them
detached to a log and poll, as `tools/vm/README.md` explains):

```sh
# stock proof first:
~/taimen-c3/vm/build-openbsd-vm.sh --root-console \
  'mkdir -p /usr/obj/build && cd /usr/obj/build && tar -xzf /tmp/sys.tar.gz' \
  'cd /usr/obj/build/sys/arch/arm64/conf && config RAMDISK' \
  'cd ../compile/RAMDISK && make -j4 obj && make -j4'

# then the taimen kernel with the qcuartdm driver:
~/taimen-c3/vm/build-openbsd-vm.sh --root-console \
  'cd /usr/obj/build && patch -p1 < /tmp/taimen/0001-qcuartdm-driver.patch' \
  'cp /tmp/taimen/qcuartdm.c sys/dev/fdt/qcuartdm_fdt.c' \
  'cp /tmp/taimen/TAIMEN sys/arch/arm64/conf/TAIMEN' \
  'cd sys/arch/arm64/conf && config TAIMEN' \
  'cd ../compile/TAIMEN && make -j4 obj && make -j4'
```

The result is the guest's `compile/TAIMEN/bsd`. For the ramdisk
variant (`TAIMENRD` + `rdsetroot` graft producing
`~/taimen-c3/bsd.rd.taimen` on mireo), follow the summary in
`tools/vm/README.md` and the exact steps in `research/rdsetroot.md`
§5. Power the guest off from the root console with `halt -p` when you
are done.

## 6. Where things live

| Path | What it is |
|---|---|
| `boot/` | The shim: `entry.S`, `shim_main.c`, `uart.{c,h}`, `shim.ld`, `image_header.S`, `Makefile`; `boot/README.md` is its user guide. |
| `tools/` | Host-side helpers: `qemu_harness.sh` (QEMU runner), `bootimg_info.py`, `mkbootimg_v0.py`, `fdt_check.py`, `memcheck.py`, `check_taimen_fdt.py`, `check_kernel_elf.py`, `extract_mrfs.py`, `make_virt_fixture.py`. |
| `tools/vm/` | OpenBSD build VM: `build-openbsd-vm.sh`, `autoinstall.conf`, `README.md`. |
| `tests/` | `test_*.py` unit tests, `run_qemu_regression.sh` (cases 1–5), `run_taimenrd_boot.sh`, `el2_run.sh`, `el2_taimenrd_run.sh`, `build_bootimg_e2e.sh`, `taimenrd_expect.py`, synthetic payload (`payload.S`/`payload.ld`) and boot-log fixtures in `tests/fixtures/`. |
| `kernel/` | Kernel configs `TAIMEN` and `TAIMENRD`, plus the `qcuartdm` UARTDM console driver (`qcuartdm.c`/`.h`). |
| `patches/` | `0001-qcuartdm-driver.patch` — the upstream-ready form of the driver. |
| `docs/` | Design and status docs; start with `boot-shim.md`, then `bringup-roadmap.md`. (This file is `docs/getting-started.md`.) |
| `research/` | Deep-dive notes behind the docs (OpenBSD 8.0 ABI, DTB analysis, `rdsetroot`, bootargs handling, …). |
| `device/` | Read-only hardware reports from the real phone (`hardware-report.md`, `device-tree/`). |
| `shell.nix` | The `nix develop` shell described in §0. |

Build artifacts, downloaded payloads (`~/taimen-c3/bsd.rd`,
`~/taimen-c3/vm/`) and VM state live outside git by design.

## 7. Troubleshooting FAQ

### 7.1 `gcc-arm-embedded` cannot build the shim

**Symptom:** the build dies immediately with AArch32-flavoured errors
(e.g. unknown `-march=armv8-a` options) even though `shell.nix`
installed an ARM GCC.

**Why:** nixpkgs `gcc-arm-embedded` is **AArch32-only**. The shim is
AArch64 and needs the `aarch64-none-elf-` toolchain.

**Fix:** use
`nixpkgs#pkgsCross.aarch64-embedded.buildPackages.gcc` and
`…buildPackages.binutils` exactly as in §2 (the `Makefile` default
`CROSS` is already `aarch64-none-elf-`). The `gcc-arm-embedded` in
`shell.nix` is only there for other bootloader experiments.

### 7.2 `ERROR: shim: null dtb_pa` under QEMU

**Symptom:** the serial log shows one line and stops:
`ERROR: shim: null dtb_pa`, then silence (the shim spins forever on
error — that is by design).

**Why:** without `TEST_HARNESS=1`, the shim trusts `x0` to be the DTB
physical address. ABL really passes it that way on the phone, but the
QEMU loader used by the harness does not set `x0` to your fixture, so
the shim sees `0` and refuses to continue
(`boot/shim_main.c` does an explicit null check).

**Fix:** rebuild exactly as in §2 — `make -C boot TEST_HARNESS=1
CROSS=aarch64-none-elf-` — which forces `x0=0x44000000`. Keep the
device variant (`UART=UARTDM SHIM_BASE=0x80008000`, no
`TEST_HARNESS`) for real hardware only.

### 7.3 Empty serial log — the virt DTB overwrites the shim

**Symptom:** QEMU runs, exits `0`/`124`, the logfile is empty (or the
harness exits `1` with "no serial output"), and not even the shim
banner appears.

**Why:** QEMU's `virt` machine copies its own generated DTB as a ROM
blob at RAM base `0x40000000` *after* processing the CLI loaders — on
top of the shim head if the shim was loaded there with a `loader`
device. The cause is in `tools/qemu_harness.sh`'s header gotchas.

**Fix:** always pass the ELF form, `boot/shim.elf`, to the harness:
the harness detects the `*.elf` suffix and loads it via `-kernel`,
where virt places its DTB after the kernel image instead. Do not
hand-roll your own QEMU command line with a raw `shim.bin` + `loader`
(no `cpu-num=0`) — you will rediscover this bug. If it still happens
once in a blue moon on an identical rerun, treat it as this known
flake and rerun before suspecting a shim regression.

### 7.4 Stuck at `root device:` — that is a successful boot

**Symptom:** autostart looks healthy — `OpenBSD 8.0 (…)` banner,
`pluart0: console`, autoconf completes — then the kernel prints
`root device:` and waits forever until the harness timeout kills it.

**Why:** this is the expected terminal state for a generic-root
kernel such as `TAIMEN`/`GENERIC` (`config bsd swap generic`): there
is no default root device and no embedded ramdisk, so `mountroot`
asks you to name one and blocks (the harness serial is file-only, so
nobody answers). It is **not** a panic and not a shim failure — the
kernel got all the way through autoconf. Compare `bsd.rd`/`TAIMENRD`,
whose config is `config bsd root on rd0a …` with `pseudo-device rd`:
those print `root on rd0a` and reach the installer prompt (§4). See
`research/openbsd80-abi.md` §6 and the log in
`tests/fixtures/taimen-qemu-boot.log`.

**Fix:** none needed — if you see `root device:` on a TAIMEN boot,
your shim→kernel handoff worked; the harness `rc=124` timeout kill at
that point is the normal end of the test. To go further you need a
ramdisk-config kernel (§5, `TAIMENRD`), not a shim change.
