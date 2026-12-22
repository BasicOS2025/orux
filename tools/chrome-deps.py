#!/usr/bin/env python3
"""Check the Orux guest sysroot for actual Chrome ABI files, never host libraries."""
import argparse
from pathlib import Path

def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("sysroot", type=Path)
    args=parser.parse_args()
    root=args.sysroot.resolve(strict=True)
    if root==Path("/") or not root.is_dir():
        raise SystemExit("Supply a staged Orux guest filesystem, not the host root.")
    manifest=Path(__file__).resolve().parents[1]/"assets/chrome-dependencies.tsv"
    missing=[]
    def present(candidate):
        try:
            resolved=candidate.resolve(strict=True)
            return resolved.is_relative_to(root) and resolved.exists()
        except (OSError,RuntimeError):
            return False
    for line in manifest.read_text().splitlines():
        if not line or line.startswith("#"):continue
        original,pkg,spec=line.split("\t")
        found=False
        for name in spec.split("|"):
            if "/" in name:
                found |= present(root/name)
            else:
                for folder in ("lib","lib64","usr/lib","usr/lib64","lib/x86_64-linux-gnu","usr/lib/x86_64-linux-gnu"):
                    found |= present(root/folder/name)
        print(("FOUND" if found else "MISSING")+" "+original+" -> "+pkg)
        if not found:missing.append(pkg)
    if missing:
        print("Missing package candidates: "+", ".join(missing))
    print("Presence is not proof of minimum package versions, dynamic linking or runtime compatibility.")
    return bool(missing)
if __name__=="__main__":
    raise SystemExit(main())
