#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
import importlib.util
import tempfile
from pathlib import Path

root = Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location("probe", root / "tools/verify-chrome-visible.py")
probe = importlib.util.module_from_spec(spec)
spec.loader.exec_module(probe)
with tempfile.TemporaryDirectory() as directory:
    p = Path(directory)
    def ppm(name, width, height, color):
        path = p / name
        path.write_bytes(f"P6\n# actual screenshot format\n{width} {height}\n255\n".encode() + bytes(color) * width * height)
        return path
    a = ppm("a.ppm", 32, 32, (8, 20, 33))
    b = ppm("b.ppm", 32, 32, (255, 255, 255))
    c = ppm("c.ppm", 32, 32, (8, 20, 33))
    d = ppm("d.ppm", 31, 32, (255, 255, 255))
    assert probe.visible_delta(a, c) == 0
    assert probe.visible_delta(a, b) == 1
    assert probe.visible_delta(a, d) == 0
    a.write_bytes(b"P6\n32 32\n255\n\x00")
    try:
        probe.ppm(a)
    except ValueError:
        pass
    else:
        raise AssertionError("Truncated screenshot accepted")
print("CHROME_VISIBLE_EVIDENCE_METRIC_OK")
