"""Run the installed Chrome package in BasicOS under QEMU and save its screen."""
import argparse
import json
import os
from pathlib import Path
import select
import shutil
import socket
import subprocess
import sys
import time
from urllib.parse import urlsplit

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
from guest_proxy import start_gateway


def qmp(stream, command, **arguments):
    request = {"execute": command}
    if arguments:
        request["arguments"] = arguments
    stream.write(json.dumps(request).encode() + b"\r\n")
    while True:
        response = json.loads(stream.readline())
        if "error" in response:
            raise RuntimeError(response["error"])
        if "return" in response:
            return response["return"]


def screenshot(stream, path):
    qmp(stream, "screendump", filename=str(path.resolve()))
    if not path.is_file() or path.stat().st_size < 1000:
        raise RuntimeError("QEMU screendump was not created")


def trace_gateway(gateway, log_path):
    handler = gateway.RequestHandlerClass

    def log_request(self, code="-", size="-"):
        if self.command == "CONNECT":
            target = self.path
        else:
            parsed = urlsplit(self.path)
            target = parsed.hostname or "invalid-url"
            target += parsed.path or "/"
        with log_path.open("a", encoding="utf-8") as output:
            output.write(f"{self.command} {target} status={code}\n")

    handler.log_request = log_request


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("mode", choices=("web", "exe"))
    parser.add_argument("disk", nargs="?", default=str(ROOT / "build/chrome-file-test/system.img"))
    parser.add_argument("--timeout", type=int, default=900)
    parser.add_argument("--display", default="none", choices=("none", "gtk"))
    args = parser.parse_args()

    disk = Path(args.disk).resolve()
    if not disk.is_file():
        raise SystemExit(f"Disk image not found: {disk}")
    outdir = ROOT / "build"
    outdir.mkdir(exist_ok=True)
    log_path = outdir / f"chrome-{args.mode}-serial.log"
    net_path = outdir / "chrome-web-network.log"
    ppm_path = outdir / f"chrome-{args.mode}.ppm"
    png_path = outdir / f"chrome-{args.mode}.png"
    qmp_path = outdir / f"chrome-{args.mode}.sock"
    paths = (qmp_path, log_path, ppm_path, png_path)
    if args.mode == "web":
        paths += (net_path,)
    for path in paths:
        path.unlink(missing_ok=True)

    gateway = start_gateway() if args.mode == "web" else None
    if args.mode == "web" and not gateway:
        raise SystemExit("HTTP_PROXY must be available to reach the external website")
    if gateway:
        trace_gateway(gateway, net_path)

    qemu_root = ROOT / "build/qemu-root/usr"
    binary = qemu_root / "bin/qemu-system-x86_64"
    env = os.environ.copy()
    env["TMPDIR"] = str(outdir.resolve())
    if binary.is_file():
        library = qemu_root / "lib/x86_64-linux-gnu"
        env["LD_LIBRARY_PATH"] = str(library)
        env["QEMU_MODULE_DIR"] = str(library / "qemu")
        command = [str(binary), "-L", str(qemu_root / "share/qemu")]
    else:
        command = ["qemu-system-x86_64"]

    nic = "user,model=rtl8139"
    if gateway:
        nic += f",guestfwd=tcp:10.0.2.100:8080-tcp:127.0.0.1:{gateway.server_port}"
    command += ["-m", "2752", "-accel", "tcg,thread=multi", "-machine", "q35",
                "-serial", "stdio", "-display", args.display,
                "-qmp", f"unix:{qmp_path},server=on,wait=off", "-nic", nic,
                "-device", "virtio-rng-pci,disable-modern=on", "-no-reboot", "-snapshot",
                "-drive", f"format=raw,if=none,id=target,file={str(disk).replace(',', ',,')}",
                "-device", "ide-hd,drive=target,bus=ide.0"]
    if gateway:
        command += ["-fw_cfg", "name=opt/basicos/gateway,string=http://10.0.2.100:8080"]

    with subprocess.Popen(command, cwd=ROOT, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                          stderr=subprocess.STDOUT, env=env, bufsize=0) as process:
        deadline = time.monotonic() + args.timeout
        qmp_socket = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        qmp_socket.settimeout(15)
        try:
            while time.monotonic() < deadline:
                if qmp_path.exists():
                    try:
                        qmp_socket.connect(str(qmp_path))
                        break
                    except OSError:
                        pass
                if process.poll() is not None:
                    error = process.stdout.read().decode(errors="replace")[-2000:]
                    raise RuntimeError(f"QEMU exited before QMP startup: {error}")
                time.sleep(0.1)
            else:
                raise TimeoutError("QEMU did not create its monitor socket")

            with qmp_socket.makefile("rwb", buffering=0) as monitor, log_path.open("wb") as serial_log:
                json.loads(monitor.readline())
                qmp(monitor, "qmp_capabilities")
                buffer = bytearray()
                launched = False
                last_capture = time.monotonic()
                found_page = False
                while time.monotonic() < deadline:
                    ready, _, _ = select.select([process.stdout], [], [], 0.5)
                    if ready:
                        data = os.read(process.stdout.fileno(), 65536)
                        if not data:
                            break
                        serial_log.write(data)
                        serial_log.flush()
                        buffer.extend(data)
                        if args.mode == "web" and b"example domain" in buffer.lower():
                            found_page = True
                        if len(buffer) > 2_000_000:
                            del buffer[:-65536]
                        if not launched and b"orxan$ " in buffer:
                            launch = (
                                b"run /opt/google/chrome/chrome --no-sandbox https://example.com/\n"
                                if args.mode == "web" else b"run chrome.exe\n"
                            )
                            process.stdin.write(launch)
                            process.stdin.flush()
                            launched = True
                            buffer.clear()

                    if args.mode == "exe" and launched and b"orxan$ " in buffer:
                        screenshot(monitor, ppm_path)
                        break
                    if launched and time.monotonic() - last_capture >= 20:
                        screenshot(monitor, ppm_path)
                        last_capture = time.monotonic()
                        if args.mode == "web" and shutil.which("tesseract"):
                            text = subprocess.run(["tesseract", str(ppm_path), "stdout", "--psm", "11"],
                                                  capture_output=True, timeout=20, check=False).stdout
                            normalized = b" ".join(text.lower().split())
                            if b"example domain" in normalized:
                                found_page = True
                                break
                        if args.mode == "exe" and b"orxan$ " in buffer:
                            break

                if not launched:
                    raise RuntimeError("BasicOS shell prompt was not reached")
                if ppm_path.exists():
                    try:
                        from PIL import Image
                        Image.open(ppm_path).save(png_path)
                    except ImportError:
                        pass
                if args.mode == "web":
                    print("page_visible=" + str(found_page))
                    print("network_log=" + str(net_path))
                    print("screenshot=" + str(png_path if png_path.exists() else ppm_path))
                    connected = net_path.exists() and any(
                        line == "CONNECT example.com:443 status=200"
                        for line in net_path.read_text().splitlines()
                    )
                    print("https_proxy_connected=" + str(connected))
                    if not found_page or not connected:
                        raise SystemExit("Missing rendered page or successful HTTPS proxy connection")
                else:
                    print("chrome.exe serial log:", log_path)
                    output = log_path.read_text(errors="replace").split("run chrome.exe", 1)[-1]
                    print(output[-3000:])
                    for line in output.splitlines():
                        if line.startswith("Cikis kodu: "):
                            code = int(line.partition(":")[2])
                            raise SystemExit(f"chrome.exe exited with 0x{code:08X}")
                    raise SystemExit("chrome.exe launch was not verified")
        finally:
            qmp_socket.close()
            if process.poll() is None:
                process.terminate()
                try:
                    process.wait(timeout=10)
                except subprocess.TimeoutExpired:
                    process.kill()
                    process.wait()
            if gateway:
                gateway.shutdown()
                gateway.server_close()


if __name__ == "__main__":
    main()
