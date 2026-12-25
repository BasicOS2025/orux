#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Real BasicOS/LXQt Chrome display and local silent-video regression.

Uses a disposable QEMU disk snapshot, actual GUI by default, no browser
headless/unsandboxed mode, and no external website or media source.
"""
import argparse
from datetime import datetime, timezone
import json
import re
import socket
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
URL = "http://10.0.2.2:39185/"


def text(path):
    try:
        return path.read_text(errors="replace")
    except FileNotFoundError:
        return ""


def wait_for(probe, timeout, what, process=None):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        result = probe()
        if result:
            return result
        if process is not None and process.poll() is not None:
            raise RuntimeError(f"QEMU stopped while waiting for {what}: {process.returncode}")
        time.sleep(0.25)
    raise TimeoutError(f"Timed out waiting for {what}")


def local_port():
    with socket.socket() as sock:
        sock.bind(("127.0.0.1", 0))
        return sock.getsockname()[1]


class QMP:
    def __init__(self, port, process):
        self.sock = None

        def connect():
            try:
                return socket.create_connection(("127.0.0.1", port), 0.5)
            except OSError:
                return None

        self.sock = wait_for(connect, 30, "QMP connection", process)
        self.sock.settimeout(20)
        self.stream = self.sock.makefile("rwb", buffering=0)
        hello = json.loads(self.stream.readline())
        if "QMP" not in hello:
            raise RuntimeError("Unexpected QMP greeting")
        self.command("qmp_capabilities")

    def command(self, name, arguments=None):
        message = {"execute": name}
        if arguments is not None:
            message["arguments"] = arguments
        self.stream.write((json.dumps(message) + "\n").encode())
        while True:
            raw = self.stream.readline()
            if not raw:
                raise RuntimeError("QMP disconnected")
            reply = json.loads(raw)
            if "error" in reply:
                raise RuntimeError(f"QMP {name}: {reply['error']}")
            if "return" in reply:
                return reply["return"]

    def screenshot(self, filename):
        self.command("screendump", {"filename": str(filename.resolve())})
        return filename

    def move(self, start, target):
        x, y = start
        target_x, target_y = target
        while (x, y) != target:
            dx = max(-40, min(40, target_x - x))
            dy = max(-40, min(40, target_y - y))
            events = [{"type": "rel", "data": {"axis": axis, "value": delta}}
                      for axis, delta in (("x", dx), ("y", dy)) if delta]
            self.command("input-send-event", {"events": events})
            x += dx
            y += dy
            time.sleep(0.15)

    def click(self):
        for down in (True, False):
            self.command("input-send-event", {"events": [{"type": "btn", "data": {
                "down": down, "button": "left"}}]})
            time.sleep(0.3)

    def key(self, *keys):
        self.command("send-key", {"keys": [{"type": "qcode", "data": key} for key in keys]})
        time.sleep(0.15)

    def navigate_fixture(self):
        self.key("ctrl", "l")
        for char in URL:
            if char == ":":
                self.key("shift", "semicolon")
            elif char == "/":
                self.key("slash")
            elif char == ".":
                self.key("dot")
            elif char.isalnum():
                self.key(char)
            else:
                raise ValueError(f"Unsupported diagnostic character: {char}")
        self.key("ret")

    def close(self):
        if self.sock:
            self.stream.close()
            self.sock.close()


def ppm(path):
    data = path.read_bytes()
    offset = 0
    tokens = []
    while len(tokens) < 4:
        while offset < len(data) and data[offset] in b" \r\n\t":
            offset += 1
        if offset < len(data) and data[offset] == ord("#"):
            offset = data.index(b"\n", offset) + 1
            continue
        match = re.match(rb"[^ \r\n\t]+", data[offset:])
        if not match:
            raise ValueError("Incomplete PPM header")
        tokens.append(match.group())
        offset += len(match.group())
    if tokens[0] != b"P6" or tokens[3] != b"255":
        raise ValueError("Unsupported screenshot format")
    width, height = map(int, tokens[1:3])
    if offset >= len(data) or data[offset] not in b" \r\n\t":
        raise ValueError("Missing PPM pixel separator")
    offset += 2 if data[offset:offset+2] == b"\r\n" else 1
    pixels = data[offset:]
    if len(pixels) != width * height * 3:
        raise ValueError("Incomplete screenshot")
    return width, height, pixels


def visible_delta(before, after):
    """A real central-screen difference, excluding the panel and cursor.

    The actual Chrome SHM frame log is independently required. A desktop
    screenshot or HTML/video callback alone is never accepted.
    """
    w, h, old = ppm(before)
    nw, nh, new = ppm(after)
    if (w, h) != (nw, nh):
        return 0.0
    total = changed = 0
    for y in range(h // 5, h * 4 // 5, 3):
        for x in range(w // 5, w * 4 // 5, 3):
            i = (y * w + x) * 3
            total += 1
            if sum(abs(old[i+j] - new[i+j]) for j in range(3)) > 60:
                changed += 1
    return changed / max(total, 1)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--iso", type=Path, required=True)
    parser.add_argument("--disk", type=Path, required=True, help="raw test disk; QEMU writes go to a temporary snapshot")
    parser.add_argument("--qemu", default="qemu-system-x86_64")
    parser.add_argument("--firmware", type=Path)
    parser.add_argument("--bios", type=Path)
    parser.add_argument("--accel", default="tcg")
    parser.add_argument("--display", default="default", help="default: visible QEMU window; 'none' only for explicit CI")
    parser.add_argument("--ram-mib", type=int, default=5120)
    parser.add_argument("--cpus", type=int, default=2)
    parser.add_argument("--boot-timeout", type=int, default=1200)
    parser.add_argument("--browser-timeout", type=int, default=3600)
    parser.add_argument("--fixture-timeout", type=int, default=1800)
    parser.add_argument("--out", type=Path, default=Path("build/chrome-visible-evidence") / datetime.now(timezone.utc).strftime("%Y%m%dT%H%M%S.%fZ"))
    parser.add_argument("--cursor-start", type=int, nargs=2, help="observed cursor x y for optional auto click")
    parser.add_argument("--chrome-icon", type=int, nargs=2, help="observed Chrome icon x y; omit for manual launch")
    parser.add_argument("--initial-fixture", action="store_true", help="launcher already starts the local fixture URL")
    parser.add_argument("--keep-open", action="store_true", help="leave the owned QEMU display open for inspection")
    args = parser.parse_args()
    if not args.iso.is_file() or not args.disk.is_file():
        parser.error("ISO and raw disk must exist")
    if "," in str(args.disk.resolve()):
        parser.error("Raw disk path cannot contain a comma in the QEMU drive option")
    if bool(args.cursor_start) != bool(args.chrome_icon):
        parser.error("Auto click requires both observed cursor and icon coordinates")
    if args.ram_mib < 1024 or args.cpus < 1:
        parser.error("Invalid VM resource configuration")
    if args.display == "none" and not args.chrome_icon:
        parser.error("A non-visible VM requires observed auto-click coordinates")
    if args.out.exists() and any(args.out.iterdir()):
        parser.error("Evidence directory must be empty; previous runs are preserved")
    args.out.mkdir(parents=True, exist_ok=True)
    # Never silently connect to a stale listener from another VM.
    with socket.socket() as check:
        check.settimeout(0.5)
        if check.connect_ex(("127.0.0.1", 39185)) == 0:
            parser.error("Local fixture port 39185 is already in use")
    port = local_port()
    serial = args.out / "serial.log"
    http_log = args.out / "http.log"
    fixture_output = http_log.open("wb")
    qemu_output = serial.open("wb")
    fixture = subprocess.Popen([sys.executable, "-u", str(ROOT / "tests/tcp-http-fixture.py")],
                               stdout=fixture_output, stderr=subprocess.STDOUT)
    process = None
    qmp = None
    result = {"status": "failed", "url": URL, "events_seconds": {}, "screenshots": []}
    start = time.monotonic()

    def record(name):
        result["events_seconds"][name] = round(time.monotonic() - start, 3)
        print(name, result["events_seconds"][name], flush=True)

    def shot(name):
        path = qmp.screenshot(args.out / (name + ".ppm"))
        if str(path) not in result["screenshots"]:
            result["screenshots"].append(str(path))
        return path

    try:
        def fixture_ready():
            if fixture.poll() is not None:
                raise RuntimeError("Local fixture failed to start")
            try:
                with socket.create_connection(("127.0.0.1", 39185), 0.25):
                    return True
            except OSError:
                return False

        wait_for(fixture_ready, 10, "local fixture")
        cmd = [args.qemu, "-machine", f"pc,accel={args.accel}", "-cpu", "max",
               "-m", str(args.ram_mib), "-smp", str(args.cpus), "-serial", "stdio",
               "-monitor", "none", "-no-reboot", "-qmp", f"tcp:127.0.0.1:{port},server=on,wait=off",
               "-nic", "user,model=e1000", "-cdrom", str(args.iso.resolve()), "-boot", "d",
               "-drive", f"if=none,id=system,format=raw,file={args.disk.resolve()},snapshot=on",
               "-device", "ich9-ahci,id=ahci", "-device", "ide-hd,drive=system,bus=ahci.0"]
        if args.display != "default":
            cmd += ["-display", args.display]
        if args.firmware:
            cmd += ["-L", str(args.firmware.resolve())]
        if args.bios:
            cmd += ["-bios", str(args.bios.resolve())]
        process = subprocess.Popen(cmd, stdin=subprocess.DEVNULL, stdout=qemu_output, stderr=subprocess.STDOUT)
        qmp = QMP(port, process)
        wait_for(lambda: "BASICOS_DISK_METRICS lxqt-desktop-ready" in text(serial),
                 args.boot_timeout, "real LXQt desktop", process)
        record("lxqt_ready")
        desktop = shot("desktop")
        if args.chrome_icon:
            qmp.move(tuple(args.cursor_start), tuple(args.chrome_icon))
            shot("cursor_on_launcher")
            qmp.click()
            record("launcher_clicked")
        else:
            print("Open the real Chrome icon in the visible VM now.", flush=True)
        wait_for(lambda: "ELF exec path /opt/google/chrome/chrome" in text(serial),
                 args.browser_timeout, "Chrome executable", process)
        record("chrome_exec")
        wait_for(lambda: "Wayland SHM frame ready (toplevel) Google Chrome" in text(serial),
                 args.browser_timeout, "Chrome compositor frame", process)
        record("chrome_shm_frame")

        def visible():
            frame = shot("chrome_visible")
            delta = visible_delta(desktop, frame)
            result["central_screen_delta"] = delta
            return delta >= 0.10

        wait_for(visible, 60, "actual visible Chrome region", process)
        record("chrome_visible_region")
        if not args.initial_fixture:
            qmp.navigate_fixture()
            record("fixture_navigation_sent")
        wait_for(lambda: "BASICOS_LOCAL_BROWSER_RESULT http=ok" in text(http_log),
                 args.fixture_timeout, "real HTTP/JS payload verification", process)
        record("http_js_ok")
        wait_for(lambda: "BASICOS_LOCAL_BROWSER_RESULT video=12" in text(http_log),
                 args.fixture_timeout, "real original silent video callbacks", process)
        record("video_callbacks_ok")
        shot("video_final")
        result["status"] = "frame_and_local_fixture_pass"
        print("Actual compositor frame + visible region + local HTTP/JS/video callbacks passed.", flush=True)
        print("Inspect screenshots: this is not a Google or YouTube test.", flush=True)
    except (OSError, RuntimeError, TimeoutError, ValueError) as exc:
        result["error"] = str(exc)
        print(f"FAIL: {exc}", file=sys.stderr)
    finally:
        if qmp:
            try:
                shot("final")
            except (OSError, RuntimeError, ValueError):
                pass
            if not args.keep_open:
                try:
                    qmp.command("quit")
                except (OSError, RuntimeError, ValueError):
                    pass
            qmp.close()
        if process and not args.keep_open:
            try:
                process.wait(timeout=5)
            except subprocess.TimeoutExpired:
                process.terminate()
                try:
                    process.wait(timeout=5)
                except subprocess.TimeoutExpired:
                    process.kill()
                    process.wait()
        fixture.terminate()
        try:
            fixture.wait(timeout=5)
        except subprocess.TimeoutExpired:
            fixture.kill()
            fixture.wait()
        fixture_output.close()
        qemu_output.close()
        (args.out / "result.json").write_text(json.dumps(result, indent=2) + "\n")
    return 0 if result["status"] == "frame_and_local_fixture_pass" else 1


if __name__ == "__main__":
    raise SystemExit(main())
