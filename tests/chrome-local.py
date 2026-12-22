"""Run with python3 tests/chrome-local.py installed-test-disk.img.
Requires the current BasicOS kernel, Chrome and fonts installed in the image.
Uses an offline, disposable QEMU snapshot. Never use --no-sandbox for web browsing.
"""
import socket
import json
import os
from pathlib import Path
import select
import subprocess
import sys
import time

COMMAND = (
    "run /opt/google/chrome/chrome --no-sandbox --disable-breakpad --no-zygote --single-process "
    "--enable-features=NetworkServiceInProcess2 --no-first-run --ozone-platform=headless "
    "--ozone-dump-file=/tmp --disable-gpu --in-process-gpu --js-flags=--jitless "
    "--disable-dev-shm-usage --window-size=800,600 --disable-background-networking "
    "--disable-component-update --disable-extensions --disable-sync --no-default-browser-check "
    "--no-proxy-server --disable-features=OptimizationHints,MediaRouter "
    "data:text/html,%3Ch1%3EBasicOS-42%3C/h1%3E"
)


def qmp(stream, command, **args):
    stream.write(json.dumps(dict(execute=command, arguments=args)).encode() + b"\r\n")
    stream.flush()
    while True:
        response = json.loads(stream.readline())
        if "error" in response:
            raise RuntimeError(response)
        if "return" in response:
            return


def capture(proc, stream):
    stream.readline()
    qmp(stream, "qmp_capabilities")
    pending = b""
    launched = False
    count = 0
    deadline = time.monotonic() + 900
    while time.monotonic() < deadline:
        if not select.select([proc.stdout], [], [], 1)[0]:
            continue
        data = os.read(proc.stdout.fileno(), 8192)
        if not data:
            break
        sys.stdout.buffer.write(data)
        sys.stdout.buffer.flush()
        pending += data
        if not launched and b"orxan$ " in pending:
            proc.stdin.write(COMMAND.encode() + b"\n")
            proc.stdin.flush()
            pending = b""
            launched = True
        if b"Ozone frame ready" in pending:
            count += 1
            frame = Path(f"build/chrome-local-{count}.ppm").resolve()
            qmp(stream, "screendump", filename=str(frame))
            pending = pending.split(b"Ozone frame ready")[-1]
            text = subprocess.check_output(["tesseract", str(frame), "stdout", "--psm", "11"])
            if any(line.strip() == b"BasicOS-42" for line in text.splitlines()):
                print("HTML heading detected in", frame)
                return
        if launched and b"orxan$ " in pending:
            break
        pending = pending[-128:]
    raise SystemExit("No standalone BasicOS-42 heading detected")


def main(disk):
    Path("build").mkdir(exist_ok=True)
    root = Path("build/qemu-root/usr").resolve()
    binary = root / "bin/qemu-system-x86_64"
    env = os.environ.copy()
    env["TMPDIR"] = str(Path("build").resolve())
    cmd = ["qemu-system-x86_64"]
    if binary.is_file():
        lib = root / "lib/x86_64-linux-gnu"
        env["LD_LIBRARY_PATH"] = str(lib)
        env["QEMU_MODULE_DIR"] = str(lib / "qemu")
        cmd = [str(binary), "-L", str(root / "share/qemu")]
    control, guest = socket.socketpair()
    with control, guest:
        control.settimeout(15)
        cmd += ["-m", "2752", "-machine", "q35", "-serial", "stdio", "-display", "none",
                "-chardev", f"socket,id=monitor,fd={guest.fileno()}", "-mon", "chardev=monitor,mode=control",
                "-nic", "none", "-device", "virtio-rng-pci,disable-modern=on",
                "-no-reboot", "-snapshot", "-drive",
                "format=raw,if=none,id=target,file="+disk.replace(",", ",,"),
                "-device", "ide-hd,drive=target,bus=ide.0"]
        with subprocess.Popen(cmd, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                              env=env, pass_fds=(guest.fileno(),)) as proc:
            guest.close()
            try:
                with control.makefile("rwb") as stream:
                    capture(proc, stream)
            finally:
                proc.terminate()
                try:
                    proc.wait(timeout=15)
                except subprocess.TimeoutExpired:
                    proc.kill()


if __name__ == "__main__":
    main(sys.argv[1])
