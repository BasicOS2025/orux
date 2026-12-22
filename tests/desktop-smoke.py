#!/usr/bin/env python3
"""Boot the real ISO in a disposable offline QEMU VM and require real desktop markers."""
import argparse
import pathlib
import re
import subprocess
import tempfile
import time

def main():
    p = argparse.ArgumentParser()
    p.add_argument("iso", type=pathlib.Path)
    p.add_argument("--qemu", default="qemu-system-x86_64")
    a = p.parse_args()
    image = a.iso.resolve(strict=True)
    with tempfile.TemporaryDirectory() as d:
        tmp = pathlib.Path(d)
        listing = subprocess.run(["xorriso", "-indev", str(image), "-find", "/live", "-type", "f", "-exec", "echo", "--"], check=True, capture_output=True, text=True).stdout
        paths = re.findall(r"'(/live/[^']+)'", listing)
        kernel = next((x for x in paths if pathlib.PurePosixPath(x).name.startswith("vmlinuz")), None)
        initrd = next((x for x in paths if pathlib.PurePosixPath(x).name.startswith("initrd.img")), None)
        if not kernel or not initrd:
            raise SystemExit(f"Kernel/initrd not found: {listing}")
        for src, dest in [(kernel, tmp/"vmlinuz"), (initrd, tmp/"initrd")]:
            subprocess.run(["xorriso", "-osirrox", "on", "-indev", str(image), "-extract", src, str(dest)], check=True)
        log = tmp / "serial.log"
        command = [a.qemu, "-m", "4096", "-smp", "4", "-machine", "q35", "-device", "virtio-vga",
                   "-device", "virtio-rng-pci", "-nic", "none", "-display", "none", "-no-reboot",
                   "-snapshot", "-cdrom", str(image), "-kernel", str(tmp/"vmlinuz"),
                   "-initrd", str(tmp/"initrd"),
                   "-append", "boot=live components username=orux hostname=orux nox11autologin console=tty0 console=ttyS0,115200n8 orux.smoke=1",
                   "-serial", f"file:{log}"]
        with subprocess.Popen(command) as proc:
            try:
                end = time.monotonic() + 900
                while time.monotonic() < end and proc.poll() is None:
                    output = log.read_text(errors="replace") if log.exists() else ""
                    if "ORUX_DESKTOP_SMOKE_OK" in output:
                        for marker in ("LXQT_WAYLAND_OK", "RUST_IO_OK", "CHROMIUM_WAYLAND_OK", "ELECTRON_OK", "DRIVERS_OK"):
                            assert marker in output, marker
                        print(output)
                        return
                    time.sleep(5)
                print(log.read_text(errors="replace") if log.exists() else "No serial output")
                raise SystemExit("Desktop smoke test failed or timed out")
            finally:
                if proc.poll() is None:
                    proc.terminate()
                    try: proc.wait(timeout=10)
                    except subprocess.TimeoutExpired: proc.kill()
if __name__ == "__main__":
    main()
