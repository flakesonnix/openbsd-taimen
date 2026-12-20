# OpenBSD build VM on mireo

A throwaway OpenBSD 8.0/arm64 guest on **mireo** (the build host), used to
build and sanity-check OpenBSD kernels natively. Everything in this README
runs **on mireo** and never touches a physical Pixel.

## What / why

- QEMU `virt` machine, **TCG** emulation (`-accel tcg,thread=multi`,
  `cortex-a57` by default), EDK2 firmware (`-bios edk2-aarch64-code.fd`),
  no KVM and no GUI (`-nographic`, serial on a Unix socket).
- The guest is installed unattended from the OpenBSD 8.0 arm64 CDN sets:
  the installer fetches a generated `install.conf` over HTTP from the host
  (via QEMU slirp, guest-side address `10.0.2.2`). No sudo / loop-mount on
  mireo is needed — mireo has no passwordless sudo.
- Purpose: (a) prove the stock toolchain/kernel build (`RAMDISK`), and
  (b) build the taimen kernels `TAIMEN` (+ `qcuartdm` patch) and
  `TAIMENRD` (grafted with `rdsetroot`, see "Building kernels").
- Disk order matters: the install image is virtio-blk #1 (`sd0` in the
  guest), `root.qcow2` is #2 (`sd1`, encoded in the autoinstall template).

## Prerequisites (on mireo)

Checked by the script at startup; it dies naming anything missing:

- `qemu-system-aarch64`, `qemu-img`, `curl`, `sha256sum`, `ssh`, `ssh-keygen`
- `python3`: on `$PATH`, in the Nix store, or via `nix shell nixpkgs#python3`
  (fallback, in that order — mireo's `$PATH` may have none)
- aarch64 EDK2 firmware: found next to the QEMU binary
  (`edk2-aarch64-code.fd` / `QEMU_EFI.fd`), or set `OPENBSD_VM_EFI_CODE`
- `tools/vm/` rsynced to mireo — `autoinstall.conf` next to the script is
  required to generate `install.conf`
- network access to `cdn.openbsd.org` on first install only; verified
  downloads are reused afterwards

## First install / one-command boot

All commands below are on mireo, in `~/taimen-c3/vm/`:

```sh
# first time: download + unattended install + ssh check, then power off
~/taimen-c3/vm/build-openbsd-vm.sh

# subsequent boots: boot installed VM, ssh check, power off
~/taimen-c3/vm/build-openbsd-vm.sh --boot-only

# boot and leave QEMU running for interactive work
OPENBSD_VM_KEEP_RUNNING=1 ~/taimen-c3/vm/build-openbsd-vm.sh --boot-only
```

Useful flags: `--reinstall` (same as `OPENBSD_VM_REINSTALL=1`: moves
`root.qcow2` to `root.qcow2.bak.<timestamp>` and reinstalls from scratch),
`--skip-boot-check` (same as `OPENBSD_VM_SKIP_BOOT_CHECK=1`),
`-h`/`--help` (prints the script header). An installed VM (`.install-done`
marker) is never reinstalled unless you ask.

Env overrides (defaults in parentheses): `VM_DIR` (`~/taimen-c3/vm`),
`MEM_MB` (4096), `SMP` (4), `SSH_PORT` (2222), `HTTP_PORT` (18080),
`DISK_G` (16), `VM_HOSTNAME` (`taimen-vm`), `VM_USER` (`taimen`),
`VM_TIMEZONE` (`Europe/Berlin`), `VM_PASSWORD` / `VM_ROOT_PASSWORD`
(`taimen-vm`, falling back to each other), `VM_ROOT_DISK` (`sd1`),
`OPENBSD_VM_CPU` (`cortex-a57`), `OPENBSD_VM_EFI_CODE`,
`INSTALL_TIMEOUT_SEC` (3600), `SSH_WAIT_SEC` (900).

## Access

QEMU must be running for all of these (boot with `OPENBSD_VM_KEEP_RUNNING=1`).

### SSH (as `taimen`)

`localhost:2222` is **mireo's loopback** (QEMU slirp `hostfwd`). So first
`ssh mireo`, then on mireo:

```sh
ssh -i ~/taimen-c3/vm/id_vm_ed25519 -p 2222 taimen@localhost
```

Password login also works (default password `taimen-vm`). Root password
login over ssh is disabled by the autoinstall template.

### Serial console socket

The guest console is QEMU chardev socket `~/taimen-c3/vm/serial.sock`,
also mirrored to a logfile (`boot-serial.log` after install,
`install-serial.log` during install). The supported way to talk on it is
`--root-console` below, which is also the client that continuously drains
the socket (see Troubleshooting — a non-draining client deadlocks the guest).

### Root console (`--root-console`)

Fresh installs have **no `/etc/doas.conf`**, so `doas` is disabled even
though `taimen` is in `wheel`. Root is on the serial console:

```sh
~/taimen-c3/vm/build-openbsd-vm.sh --root-console 'id'
~/taimen-c3/vm/build-openbsd-vm.sh --root-console '<cmd1>' '<cmd2>' [...]
```

Each argument is sent as one line to the root shell (root password from
`VM_ROOT_PASSWORD`). One-time fix from that root shell, after which
`doas` works over ssh:

```sh
printf 'permit persist :wheel\n' > /etc/doas.conf
```

Traps:

- **One short line per command.** Each argument goes out as a single
  line; there is no multi-line mode. For anything long, write a script
  file, `scp` it in, and run the script. Quote with single quotes on the
  host so `$`/backticks are not expanded host-side before the guest sees them.
- **It does not wait for long commands.** The helper pumps serial output
  for ~3 s per command, then moves on and prints `[done]` — that does
  *not* mean a build finished. Launch long builds detached and poll the
  log over ssh, e.g. `nohup ksh /tmp/build.sh >/tmp/build.log 2>&1 </dev/null &`.
- **Never pipe `make` to `head`.** `head` exits early, `make` dies on
  SIGPIPE, and the failure looks like a compiler error. Redirect to a
  log file instead and `tail` the log afterwards.
- **`/tmp` is cleared at every boot.** Copy sources in *after* the VM is
  up, and re-copy after every reboot. Do not keep the only copy of build
  inputs in `/tmp` across boots.

## Building kernels

Files go in over ssh as `taimen`; builds run as root on the console.
Build in `/usr/obj/build` — `/usr` is ~86% full and `/usr/src` is only
part of what a build tree needs, so extract there, not in place.

```sh
# on mireo, VM running:
ssh-key=~/taimen-c3/vm/id_vm_ed25519
scp -P 2222 -i $ssh-key ~/taimen-c3/vm/sys.tar.gz taimen@localhost:/tmp/
ssh -p 2222 -i $ssh-key taimen@localhost 'mkdir -p /tmp/taimen'
scp -P 2222 -i $ssh-key kernel/qcuartdm.c kernel/TAIMEN \
    patches/0001-qcuartdm-driver.patch taimen@localhost:/tmp/taimen/
```

Unpack and build (stock proof first, then the taimen kernel):

```sh
~/taimen-c3/vm/build-openbsd-vm.sh --root-console \
  'mkdir -p /usr/obj/build && cd /usr/obj/build && tar -xzf /tmp/sys.tar.gz' \
  'cd /usr/obj/build/sys/arch/arm64/conf && config RAMDISK' \
  'cd ../compile/RAMDISK && make -j4 obj && make -j4'

~/taimen-c3/vm/build-openbsd-vm.sh --root-console \
  'cd /usr/obj/build && patch -p1 < /tmp/taimen/0001-qcuartdm-driver.patch' \
  'cp /tmp/taimen/qcuartdm.c sys/dev/fdt/qcuartdm_fdt.c' \
  'cp /tmp/taimen/TAIMEN sys/arch/arm64/conf/TAIMEN' \
  'cd sys/arch/arm64/conf && config TAIMEN' \
  'cd ../compile/TAIMEN && make -j4 obj && make -j4'
```

(Adjust `SMP`/`make -j` to taste.)

### TAIMENRD + `rdsetroot` (summary)

Same flow with `kernel/TAIMENRD` → `config TAIMENRD`, plus the ramdisk
graft. Two differences from the plain `TAIMEN` build above:

- `sys.tar.gz` alone is **not** enough: it has no `distrib/` tree and no
  `rdsetroot` source. `rdsetroot(8)` itself is a base tool
  (`/usr/sbin/rdsetroot` in the guest — use the installed binary, don't
  rebuild it), and `mr.fs` is built by `distrib/arm64/ramdisk/Makefile`
  from a full `src.tar.gz` tree. See `research/rdsetroot.md` §5 for the
  exact commands.
- Steps: build unstripped `obj/bsd` → check `rdsetroot -s obj/bsd`
  prints the capacity (12582912 for `MINIROOTSIZE=24576`) → build
  `mr.fs` (make sure the stock RAMDISK kernel is *not* rebuilt; trim
  Raspberry Pi `COPY` lines in the local `list` if those packages are
  absent) → size-gate `mr.fs` against the capacity →
  `cp -p bsd bsd.rd.taimen && rdsetroot -d bsd.rd.taimen mr.fs` →
  verify round-trip (`rdsetroot -s`, `rdsetroot -x` + `cmp` prefix,
  identical `wc -c`). **Never strip** `bsd.rd.taimen` before verifying.
- Copy the result back to mireo as `~/taimen-c3/bsd.rd.taimen` (outside
  the VM dir); that host path is what the boot tests consume.

### TAIMENRD C.9 build recipe (`qc8998gcc` + `qc8998tlmm` + `qcuartdm`)

Concrete form of the summary above, for the C.9 driver set. Verified
against `build-openbsd-vm.sh` as shipped: boot with
`OPENBSD_VM_KEEP_RUNNING=1 ... --boot-only`, drive the guest with
`--root-console '<one-liner>' [...]`, `ssh -p 2222` (`SSH_PORT`) /
`scp -P 2222` as `taimen` with `~/taimen-c3/vm/id_vm_ed25519`, stage in
`/tmp/taimen/`, build in `/usr/obj/build`. The script downloads
`sys.tar.gz` into `VM_DIR` (`~/taimen-c3/vm`) only — it never fetches
`src.tar.gz` (needed for `mr.fs`, see the `rdsetroot` note below).

Stage list (repo checkout on mireo → guest):

| Repo file (size) | Guest staging → in-tree destination |
|---|---|
| `kernel/qc8998gcc.c` (13976 B) | `/tmp/taimen/qc8998gcc.c` → `sys/dev/fdt/qc8998gcc.c` |
| `kernel/qc8998tlmm.c` (20485 B) | `/tmp/taimen/qc8998tlmm.c` → `sys/dev/fdt/qc8998tlmm.c` |
| `kernel/qcuartdm.c` (35916 B) | `/tmp/taimen/qcuartdm.c` → `sys/dev/fdt/qcuartdm_fdt.c` (renamed; header is folded into the `.c`, so `kernel/qcuartdm.h` is **not** staged or installed) |
| `kernel/TAIMENRD` (5865 B) | `/tmp/taimen/TAIMENRD` → `sys/arch/arm64/conf/TAIMENRD` (already carries `qc8998gcc*`/`qc8998tlmm*` `at fdt? early 1` and `qcuartdm* at fdt?`, `kernel/TAIMENRD:139-141`; standalone config, so the patches' `GENERIC` hunks do not affect it) |
| `patches/0001-qcuartdm-driver.patch` (42317 B), `patches/0002-qcgcc8998.patch` (18341 B), `patches/0003-qctlmm8998.patch` (25807 B) | `/tmp/taimen/` → applied in order 0001 → 0002 → 0003 with `patch -p1` (patch filenames keep the older `qcgcc`/`qctlmm` spelling; the drivers/devices are `qc8998gcc`/`qc8998tlmm`) |
| `~/taimen-c3/vm/sys.tar.gz` | `/tmp/sys.tar.gz` → extracted at `/usr/obj/build` |

Patches touch, in tree: `sys/dev/fdt/files.fdt` (all three: `device`/`attach`/`file` for `qcuartdm`, `qc8998gcc`, `qc8998tlmm`),
`sys/conf/files` (0003 only: `device qc8998tlmm`),
`sys/arch/arm64/conf/GENERIC` (all three; upstream completeness only),
and `sys/arch/arm64/arm64/machdep.c` (0001 only: `qcuartdm_init_cons()`
hook). The driver bodies embedded in the patches are byte-identical to
the `kernel/*.c` copies above, so the `cp` steps below are belt-and-braces
against `kernel/` drifting after patch regeneration — keep them anyway.

```sh
# on mireo, VM running (OPENBSD_VM_KEEP_RUNNING=1 ... --boot-only):
ssh-key=~/taimen-c3/vm/id_vm_ed25519
ssh -p 2222 -i $ssh-key taimen@localhost 'mkdir -p /tmp/taimen'
scp -P 2222 -i $ssh-key ~/taimen-c3/vm/sys.tar.gz taimen@localhost:/tmp/
scp -P 2222 -i $ssh-key \
    kernel/qc8998gcc.c kernel/qc8998tlmm.c kernel/qcuartdm.c \
    kernel/TAIMENRD \
    patches/0001-qcuartdm-driver.patch \
    patches/0002-qcgcc8998.patch \
    patches/0003-qctlmm8998.patch \
    taimen@localhost:/tmp/taimen/
```

Unpack, patch, copy drivers + config in (short lines, safe for
`--root-console`):

```sh
~/taimen-c3/vm/build-openbsd-vm.sh --root-console \
  'mkdir -p /usr/obj/build && cd /usr/obj/build && tar -xzf /tmp/sys.tar.gz' \
  'cd /usr/obj/build && patch -p1 < /tmp/taimen/0001-qcuartdm-driver.patch' \
  'cd /usr/obj/build && patch -p1 < /tmp/taimen/0002-qcgcc8998.patch' \
  'cd /usr/obj/build && patch -p1 < /tmp/taimen/0003-qctlmm8998.patch' \
  'cp /tmp/taimen/qcuartdm.c sys/dev/fdt/qcuartdm_fdt.c' \
  'cp /tmp/taimen/qc8998gcc.c sys/dev/fdt/qc8998gcc.c' \
  'cp /tmp/taimen/qc8998tlmm.c sys/dev/fdt/qc8998tlmm.c' \
  'cp /tmp/taimen/TAIMENRD sys/arch/arm64/conf/TAIMENRD'
```

Then `config` + `make`. `--root-console` only pumps ~3 s per command, so
never run `make` as an inline argument and never pipe it to `head`:
`scp` a build script in and launch it detached, then poll over ssh.

```sh
# guest build script /tmp/build-taimenrd-c9.sh (scp in, chmod +x):
#   #!/bin/ksh
#   cd /usr/obj/build/sys/arch/arm64/conf && config TAIMENRD \
#     && cd ../compile/TAIMENRD && make -j4 obj && make -j4 \
#     && echo MAKE_RC=0 || echo MAKE_RC=FAIL
#   ls -l obj/bsd; rdsetroot -s obj/bsd
~/taimen-c3/vm/build-openbsd-vm.sh --root-console \
  'nohup ksh /tmp/build-taimenrd-c9.sh >/tmp/taimenrd-c9-build.log 2>&1 </dev/null &'
# poll from mireo until MAKE_RC= appears:
ssh -p 2222 -i $ssh-key taimen@localhost \
  'tail -20 /tmp/taimenrd-c9-build.log; ls -l /usr/obj/build/sys/arch/arm64/compile/TAIMENRD/obj/bsd'
```

Timing / incremental vs full:

- **Full rebuild** (fresh extract + patches + `config TAIMENRD` +
  `make -j4` in a new compile dir): budget **~20 min** under TCG
  (`-accel tcg,thread=multi`, `SMP`=4 vCPUs by default; match `-j` to
  `SMP` if you raise it). Poll the log; no output != hung.
- **Incremental** (reuse the persisted compile tree at
  `/usr/obj/build/sys/arch/arm64/compile/TAIMENRD` on the guest disk —
  only `/tmp` staging is lost at reboot, restage and re-`cp` the `.c`
  files): rerun just `make -j4` there; only the touched driver object(s)
  plus the relink rebuild. Re-running `config TAIMENRD`, or any change
  to `TAIMENRD` / `files.fdt` / `sys/conf/files`, regenerates the build
  Makefiles and is effectively a full rebuild — budget it as such.
  `--reinstall` (new `root.qcow2`) also resets you to a full rebuild.

`rdsetroot` note: run the guest's installed `/usr/sbin/rdsetroot` (do not
rebuild it) on the **unstripped** `obj/bsd` only. `rdsetroot -s obj/bsd`
must print `12582912` (`MINIROOTSIZE=24576` × 512 B); `mr.fs` must fit
that capacity. Then `cp -p bsd bsd.rd.taimen && rdsetroot -d
bsd.rd.taimen mr.fs`, verify round-trip (`-s`, `-x` + `cmp` prefix,
identical `wc -c`) and never strip before verifying — full sequence in
`research/rdsetroot.md` §5. `mr.fs` needs a full `src.tar.gz` tree
(`distrib/arm64/ramdisk/`); the VM script does not fetch it, so get
`https://cdn.openbsd.org/pub/OpenBSD/8.0/src.tar.gz` separately (or reuse
an extracted stock `mr.fs`, as C.8 did). Copy out and promote on mireo:
`scp -P 2222 -i $ssh-key taimen@localhost:/tmp/bsd.rd.taimen
~/taimen-c3/bsd.rd.taimen` (after `cp` in the guest), i.e. outside
`VM_DIR`, where the boot tests consume it.

Expected artifacts + sizes:

| Artifact | Expected |
|---|---|
| `compile/TAIMENRD/obj/bsd` (unstripped ELF, `.symtab` present) | C.8 baseline was 15,854,272 B (`docs/boot-shim.md` C.8); C.9 adds GCC/TLMM text, so expect the same ~15.8–15.9 MB ballpark — record the exact `wc -c`/SHA256 from the build log, do not assume C.8's hash. Gate is the 64 MiB span (`tools/check_kernel_elf.py --require-rd`), not an exact byte count |
| `qcuartdm_fdt.o`, `qc8998gcc.o`, `qc8998tlmm.o` in the compile dir | present (proves `files.fdt`/`conf/files` wiring picked all three up) |
| `mr.fs` | ≤ 12,582,912 B; `rdsetroot -x` extracts exactly 12,582,912 B |
| `bsd.rd.taimen` | byte-size **identical** to `obj/bsd` (`rdsetroot` never changes file size/ELF headers) |
| `~/taimen-c3/bsd.rd.taimen` on mireo | the copied-out artifact; identical size to `obj/bsd` |

Log locations:

- Guest: `/tmp/taimenrd-c9-build.log` (the detached build; **`/tmp` is
  cleared at every boot** — `scp` it out before rebooting if you need it),
  plus the copied-in script `/tmp/build-taimenrd-c9.sh`.
- Host (`~/taimen-c3/vm/`): `boot-serial.log` (guest console record),
  `qemu-boot.{out,err}`, `ssh-check.log`, `qemu.pid`; during install
  only: `install-serial.log`, `install-driver.log`, `qemu-install.{out,err}`.
  The build log itself lives only in the guest until you copy it out.

## Shutdown

From the root console: `halt -p` (plain `poweroff` is not on the default
root `$PATH` in the guest). On a normal non-`KEEP_RUNNING` run the script
itself tries `doas -n poweroff` over ssh if `doas` was enabled, and
otherwise stops QEMU (FFS fscks clean on next boot). Emergency stop:
`kill $(cat ~/taimen-c3/vm/qemu.pid)` — check the pid really is QEMU first.

## Where things live (on mireo, `~/taimen-c3/vm/` unless noted)

| Path | What |
|---|---|
| `install80.img`, `base80.tgz`, `comp80.tgz`, `sys.tar.gz`, `SHA256` | verified CDN downloads (reused if sha256 matches) |
| `root.qcow2` | 16G guest system disk (`root.qcow2.bak.<ts>` after a reinstall) |
| `http/install.conf`, `http-server.log`/`http-server.pid` | generated autoinstall answer file + its HTTP server (install only) |
| `id_vm_ed25519` / `.pub` | generated ssh key for `taimen` |
| `serial.sock` | live serial console socket (exists only while QEMU runs) |
| `install-serial.log`, `boot-serial.log` | serial logs (the logfile is a record; matching uses socket data) |
| `install-driver.log`, `qemu-install.{out,err}`, `qemu-boot.{out,err}` | install driver / QEMU stdout+stderr |
| `ssh-check.log` | output of the post-boot ssh sanity check |
| `qemu.pid` | QEMU pid of the current/last run |
| `.install-done`, `.installed` | phase markers making runs idempotent |
| `serial_driver.py`, `console_root.py` | generated helpers (regenerated each run) |
| `~/taimen-c3/bsd.rd.taimen` | finished TAIMENRD ramdisk kernel (host artifact, copied out) |

## Troubleshooting

- **Stale `qemu.pid` / "port in use" / disk locked.** `qemu.pid` is only
  as fresh as the last run, and pids get reused. Before booting again,
  check whether that pid is really a live `qemu-system-aarch64`
  (`ps -p $(cat ~/taimen-c3/vm/qemu.pid)`) and whether something already
  listens on `SSH_PORT`. A second QEMU on the same `root.qcow2`/`2222`
  will fail or corrupt things — kill the leftover first, or just ssh to
  the already-running VM. `serial.sock` is removed by the script at each
  boot/install start; `--root-console` refuses to run without it, which
  means the VM is not actually running.
- **Serial deadlock (guest frozen mid-boot, e.g. in efiboot).** The
  serial client must *continuously* `recv()` from `serial.sock`. A
  send-only (or stopped) client lets QEMU's socket send queue fill
  (~208K observed; `ss` showed 213504 bytes queued), QEMU then blocks
  writing serial output, and the guest stalls. Don't attach a
  non-draining client to the socket and don't park the script's own
  helpers; use `--root-console` / the script's drivers, which drain.
- **`--boot-only` says no installed system.** `.install-done` is missing:
  run the script once without `--boot-only` to install first.
- **No EDK2 firmware / missing template / no python3.** Set
  `OPENBSD_VM_EFI_CODE`, rsync `tools/vm/` to mireo (the template must sit
  next to the script or in `VM_DIR`), or install `python3`/`nix`.
- **sshd never answered.** The boot check waited `SSH_WAIT_SEC` (900 s);
  read `boot-serial.log` and `qemu-boot.err`. Early QEMU exit is reported
  immediately with the same logs. Install failures land in
  `install-serial.log` + `install-driver.log` + `qemu-install.err`;
  also check `http-server.log` (the guest fetches `install.conf` from
  `10.0.2.2:HTTP_PORT`).
- **sha256 mismatch on download.** The file is re-downloaded automatically;
  a persistent mismatch means the CDN copy or the network path is broken —
  check `SHA256` in `VM_DIR` against cdn.openbsd.org.
