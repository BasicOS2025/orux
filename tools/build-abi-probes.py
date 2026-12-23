#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Build native BasicOS Linux-ABI regression executables into an isolated guest tree."""
import argparse
from pathlib import Path
import subprocess

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("guest_tree", type=Path)
    parser.add_argument("--cc", default="gcc", help="x86_64 Linux target compiler")
    args = parser.parse_args()
    tree = args.guest_tree.resolve(strict=True)
    if tree == Path("/") or not (tree / "boot/orux.id").is_file():
        raise SystemExit("Use an existing isolated BasicOS guest tree.")
    compiler_target = subprocess.check_output([args.cc, "-dumpmachine"], text=True).strip()
    if not compiler_target.startswith("x86_64") or "linux" not in compiler_target:
        raise SystemExit("An x86_64 Linux target compiler is required.")
    apps = tree / "apps"
    apps.mkdir(exist_ok=True)
    if not apps.resolve().is_relative_to(tree) or apps.is_symlink():
        raise SystemExit("Unsafe guest apps directory.")
    tools = Path(__file__).resolve().parent
    assembly = sorted(tools.glob("*-probe.S")) + sorted(tools.glob("*-supervisor.S"))
    for source in assembly:
        out = apps / (source.stem + ".elf")
        if out.is_symlink():
            raise SystemExit("Unsafe probe destination: " + str(out))
        subprocess.run([args.cc, "-nostdlib", "-static", "-no-pie", str(source), "-o", str(out)], check=True)
        # Pad the dedicated pressure probe to exercise the real large-app
        # loader budget without changing its ELF loadable segments.
        if source.name == "nested-cow-probe.S":
            with out.open("ab") as executable:
                executable.truncate(128 << 20)
    for source in sorted(tools.glob("apt-*-probe.c")):
        out = apps / (source.stem + ".elf")
        if out.is_symlink():
            raise SystemExit("Unsafe probe destination: " + str(out))
        subprocess.run([args.cc, "-O2", str(source), "-ldl", "-o", str(out)], check=True)
    print(f"Built {len(assembly)} assembly ABI executables and Debian library probes.")

if __name__ == "__main__":
    main()
