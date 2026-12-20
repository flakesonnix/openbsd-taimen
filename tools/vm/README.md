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
