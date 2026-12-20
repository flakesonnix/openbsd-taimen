#!/usr/bin/env python3
"""taimenrd_expect.py -- interactive serial expect runner (Phase C.8).

Spawns qemu-system-aarch64 with the same args as tools/qemu_harness.sh
(shim via -kernel, DTB/payload via force-raw loaders at
0x44000000/0x48000000, virt,acpi=off, cortex-a57, 512M) but an
interactive serial transport instead of -serial file:, then drives
the ramdisk installer: wait "(S)hell?" -> "S" -> wait "#" ->
"uname -a" (assert echo-stripped output shows OpenBSD) ->
"halt -p" (expect QEMU powerdown/exit). Transcript to stdout/--log.
Stock bsd.rd has no uname binary (crunched /bin,/usr/bin probed on
mireo: "sh: uname: not found"), so on not-found we fall back to
"dmesg" (/sbin in rd) whose first line shows the OpenBSD version;
exit 0 still requires OpenBSD in that echo-stripped output.

Modes: socket (default) -chardev socket,server=on,wait=on (no boot
output lost); pty -serial pty (parse /dev/pts/N banner, termios raw).
Both poll the fd with select(2). Stdlib only, no pexpect. Guest
input is echoed by the PL011 line discipline, so echoed command
lines are stripped before assertions (strip_echo).

  nix shell nixpkgs#python3 --command python3 tests/taimenrd_expect.py \
      --shim boot/shim.elf --dtb /tmp/virt2.dtb --payload ~/taimen-c3/bsd.rd

Exit 0 iff uname/dmesg shows OpenBSD and halt -p powers QEMU down;
1 on expect/assert/powerdown failure; 2 on usage/pre-flight error.
"""
import argparse, os, re, select, shutil, socket, subprocess, sys
import tempfile, termios, time, tty

DTB_ADDR, PAYLOAD_ADDR = 0x44000000, 0x48000000
RAM_END = 0x40000000 + 512 * 1024 * 1024
INSTALLER_RE = re.compile(rb"\(S\)hell\?")
SHELL_RE = re.compile(rb"(?:^|[\r\n])#(?:[ \t]|$)")
POWERDOWN_RE = re.compile(rb"halted|powerdown|powering off", re.I)
PTS_RE = re.compile(rb"/dev/pts/\d+")


class ExpectError(Exception):
    pass


def die2(msg):
    print(f"taimenrd_expect: error: {msg}", file=sys.stderr)
    raise SystemExit(2)


def strip_echo(text, sent):
    """Remove lines that are just the echoed form of a sent command."""
    sent = sent.strip()
    return "\n".join(ln for ln in text.replace("\r\n", "\n").split("\n")
                     if ln.strip() != sent)


class Runner:
    def __init__(self, proc, fd, sock, stderr_fd, log_fh):
        self.proc, self.fd, self.sock = proc, fd, sock
        self.stderr_fd, self.log_fh = stderr_fd, log_fh
        self.buf, self.cursor, self.qemu_stderr = bytearray(), 0, bytearray()

    def send(self, line):
        data = line.encode() + b"\n"
        if self.sock is not None:
            self.sock.sendall(data)
        else:
            view = memoryview(data)
            while view:
                view = view[os.write(self.fd, view):]

    def _read_once(self):
        try:
            return self.sock.recv(65536) if self.sock else os.read(self.fd, 65536)
        except (BlockingIOError, InterruptedError):
            return None
        except OSError:
            return b""  # pty EIO == EOF

    def _feed(self, chunk):
        self.buf += chunk
        text = chunk.decode("utf-8", "replace")
        sys.stdout.write(text); sys.stdout.flush()
        if self.log_fh:
            self.log_fh.write(text); self.log_fh.flush()

    def _pump(self, timeout):
        """Select on serial (+QEMU stderr in pty mode); feed any input."""
        fds = [self.fd] + ([self.stderr_fd] if self.stderr_fd >= 0 else [])
        ready, _, _ = select.select(fds, [], [], max(0.0, timeout))
        if not ready:
            return False
        if self.stderr_fd in ready:
            try:
                self.qemu_stderr += os.read(self.stderr_fd, 65536)
            except OSError:
                self.stderr_fd = -1
        if self.fd in ready:
            chunk = self._read_once()
            if chunk:
                self._feed(chunk); return True
            if chunk == b"":
                return False
        return True

    def expect(self, pattern, label, timeout):
        deadline = time.monotonic() + timeout
        while True:
            m = pattern.search(bytes(self.buf), self.cursor)
            if m:
                self.cursor = m.end(); return m
            left = deadline - time.monotonic()
            if left <= 0 or (self.proc.poll() is not None and not self._pump(0.2)):
                tail = bytes(self.buf[self.cursor:])[-200:]
                raise ExpectError(f"timeout/EOF waiting for {label} "
                                  f"(rc={self.proc.poll()}); tail={tail!r}")
            self._pump(min(left, 0.5))

    def segment_since(self, start):
        return bytes(self.buf[start:self.cursor]).decode("utf-8", "replace")

    def wait_powerdown(self, timeout):
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline and self.proc.poll() is None:
            self._pump(0.5)
        if self.proc.poll() is not None:
            self._pump(0.2)
        return self.proc.poll() is not None, bool(POWERDOWN_RE.search(bytes(self.buf)))

    def close(self):
        if self.proc.poll() is None:
            self.proc.terminate()
            try:
                self.proc.wait(timeout=5)
            except subprocess.TimeoutExpired:
                self.proc.kill(); self.proc.wait(timeout=5)
        if self.sock is not None:
            try: self.sock.close()
            except OSError: pass
        elif self.fd >= 0:
            try: os.close(self.fd)
            except OSError: pass


def connect_socket(proc, path, timeout=15):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        if proc.poll() is not None:
            die2(f"qemu exited early rc={proc.returncode}")
        s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        try:
            s.connect(path); s.setblocking(False); return s
        except OSError:
            s.close(); time.sleep(0.1)
    die2(f"timed out connecting to qemu socket {path}")


def open_pty(proc, timeout=15):
    """Parse QEMU's 'redirected to /dev/pts/N' banner; return raw fd."""
    fd = proc.stderr.fileno(); os.set_blocking(fd, False)
    data, deadline = bytearray(), time.monotonic() + timeout
    while time.monotonic() < deadline:
        m = PTS_RE.search(bytes(data))
        if m:
            raw = os.open(m.group(0).decode(), os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
            tty.setraw(raw); termios.tcflush(raw, termios.TCIOFLUSH)
            return raw, fd
        if proc.poll() is not None:
            break
        ready, _, _ = select.select([fd], [], [], 0.5)
        if ready:
            try: chunk = os.read(fd, 4096)
            except OSError: break
            if not chunk: break
            data += chunk
    die2(f"no pty banner (rc={proc.poll()}) data={bytes(data)!r}")


def check_file(label, path, max_size):
    if "," in path:
        die2(f"{label} path has a comma (QEMU parsing): {path}")
    if not os.path.isfile(path) or not os.access(path, os.R_OK):
        die2(f"{label} not found/readable: {path}")
    size = os.path.getsize(path)
    if size == 0: die2(f"{label} is empty: {path}")
    if size > max_size: die2(f"{label} {size} > {max_size}-byte region: {path}")


def build_argv(args, serial_args):
    """Same machine/loader args as tools/qemu_harness.sh."""
    shim = (["-kernel", args.shim] if args.shim.endswith(".elf") else
            ["-device", f"loader,file={args.shim},addr=0x40000000,cpu-num=0"])
    return [args.qemu, "-machine", "virt,acpi=off", "-cpu", "cortex-a57",
            "-m", "512M", "-monitor", "none", "-display", "none", *shim,
            "-device", f"loader,file={args.dtb},addr={DTB_ADDR:#x},force-raw=on",
            "-device", f"loader,file={args.payload},addr={PAYLOAD_ADDR:#x},force-raw=on",
            *serial_args]


def main(argv=None):
    repo = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    p = argparse.ArgumentParser(description="Drive bsd.rd installer via QEMU serial.")
    p.add_argument("--shim", default=os.path.join(repo, "boot", "shim.elf"))
    p.add_argument("--dtb", default=os.environ.get("DTB", "/tmp/virt2.dtb"))
    p.add_argument("--payload", default=os.environ.get(
        "BSDRD", os.path.expanduser("~/taimen-c3/bsd.rd")))
    p.add_argument("--qemu", default=shutil.which("qemu-system-aarch64") or "qemu-system-aarch64")
    p.add_argument("--timeout", type=float, default=120.0, help="installer prompt wait (s)")
    p.add_argument("--step-timeout", type=float, default=30.0, help="shell/uname wait (s)")
    p.add_argument("--halt-timeout", type=float, default=30.0, help="powerdown wait (s)")
    p.add_argument("--serial-mode", choices=("socket", "pty"), default="socket")
    p.add_argument("--log", help="also tee transcript to FILE")
    args = p.parse_args(argv)
    if not os.path.exists(args.qemu) and shutil.which(args.qemu) is None:
        die2(f"qemu binary not found: {args.qemu} (see shell.nix)")
    check_file("shim", args.shim, DTB_ADDR - 0x40000000)
    check_file("dtb", args.dtb, PAYLOAD_ADDR - DTB_ADDR)
    check_file("payload", args.payload, RAM_END - PAYLOAD_ADDR)

    log_fh = open(args.log, "w") if args.log else None
    tmpdir = tempfile.mkdtemp(prefix="taimenrd-expect.")
    stderr_fh, proc, runner = tempfile.TemporaryFile(mode="w+b"), None, None
    try:
        if args.serial_mode == "socket":
            sock_path = os.path.join(tmpdir, "serial.sock")
            serial = ["-chardev", f"socket,id=ser0,path={sock_path},server=on,wait=on",
                      "-serial", "chardev:ser0"]
            argv = build_argv(args, serial)
            print(f"taimenrd_expect: {' '.join(argv)}", file=sys.stderr)
            proc = subprocess.Popen(argv, stdin=subprocess.DEVNULL,
                                    stdout=subprocess.DEVNULL, stderr=stderr_fh)
            sock = connect_socket(proc, sock_path)
            runner = Runner(proc, sock.fileno(), sock, -1, log_fh)
        else:
            argv = build_argv(args, ["-serial", "pty"])
            print(f"taimenrd_expect: {' '.join(argv)}", file=sys.stderr)
            proc = subprocess.Popen(argv, stdin=subprocess.DEVNULL,
                                    stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)
            raw_fd, err_fd = open_pty(proc)
            runner = Runner(proc, raw_fd, None, err_fd, log_fh)

        runner.expect(INSTALLER_RE, "'(S)hell?' prompt", args.timeout)
        print("\ntaimenrd_expect: installer prompt; sending S", file=sys.stderr)
        runner.send("S")
        runner.expect(SHELL_RE, "shell prompt '#'", args.step_timeout)
        # uname first (per spec); stock rd lacks the binary, so fall
        # back to dmesg. Pass still requires OpenBSD in the output.
        uname_out = ""
        for cmd in ("uname -a", "dmesg"):
            seg = runner.cursor
            runner.send(cmd)
            runner.expect(SHELL_RE, f"prompt after {cmd}", args.step_timeout)
            uname_out = strip_echo(runner.segment_since(seg), cmd)
            if "OpenBSD" in uname_out or "not found" not in uname_out:
                break
        print(f"--- identity cmd output (echo stripped) ---\n{uname_out}--- end ---",
              file=sys.stderr)
        if "OpenBSD" not in uname_out:
            print("taimenrd_expect: FAIL: identity output lacks OpenBSD", file=sys.stderr)
            return 1
        runner.send("halt -p")
        exited, saw = runner.wait_powerdown(args.halt_timeout)
        print(f"\ntaimenrd_expect: halt -p -> exited={exited} rc={proc.poll()} "
              f"powerdown_text={saw}", file=sys.stderr)
        if not (exited or saw):
            print("taimenrd_expect: FAIL: no powerdown/exit after halt -p", file=sys.stderr)
            return 1
        print("taimenrd_expect: PASS (identity=OpenBSD, halt -p powered down)", file=sys.stderr)
        return 0
    except ExpectError as exc:
        print(f"\ntaimenrd_expect: FAIL: {exc}", file=sys.stderr)
        return 1
    finally:
        if runner is not None:
            runner.close()
        elif proc is not None and proc.poll() is None:
            proc.terminate()
        if proc is not None and args.serial_mode == "socket":
            stderr_fh.seek(0)
            err = stderr_fh.read().decode("utf-8", "replace").strip()
            if err: print(f"taimenrd_expect: qemu stderr: {err}", file=sys.stderr)
        if runner is not None and runner.qemu_stderr:
            print(f"taimenrd_expect: qemu stderr: {bytes(runner.qemu_stderr)!r}", file=sys.stderr)
        stderr_fh.close()
        if log_fh: log_fh.close()
        shutil.rmtree(tmpdir, ignore_errors=True)


if __name__ == "__main__":
    raise SystemExit(main())
