# Actual BasicOS Chrome visual regression

`tools/verify-chrome-visible.py` starts a real QEMU system with a disposable
snapshot of a raw BasicOS/LXQt/Chrome runtime disk. The default QEMU display
is **visible**, not browser headless mode. The script starts the repository's
original silent VP9/HTTP fixture on loopback, never an external media site.

For a local run with QEMU installed:

```
python tools/verify-chrome-visible.py --iso basicos.iso --disk test-system.img --ram-mib 5120 --keep-open
```

Use only a dedicated raw test image, not a physical drive. The harness uses
QEMU's temporary disk snapshot rather than modifying the input image.
Wait for the genuine LXQt panel and click its Chrome icon manually in the
visible VM. The normal launcher opens `about:blank`; once the actual
Chrome compositor frame appears, the harness navigates to the deterministic
local fixture. For a disposable diagnostic launcher whose initial URL is
already the fixture, add `--initial-fixture`.

Optional `--qemu`, `--firmware`, `--bios` and `--accel` select the existing
QEMU installation. An automated CI test can use `--display none` only with
both **observed** cursor and launcher coordinates, e.g. `--cursor-start 732
499 --chrome-icon 558 737` for the known 1024×768 test layout. Don't assume
these coordinates for another desktop or resolution. The unique evidence
folder contains actual QMP screenshots, real serial and HTTP logs, and
`result.json`. `--keep-open` leaves the owned QEMU display for inspection;
the controlled local HTTP fixture ends when the harness exits.

## Success criteria

1. The real native LXQt desktop reports readiness.
2. The original Chrome ELF actually executes, and the compositor accepts a
   Chrome SHM toplevel frame. Merely starting a process does not pass.
3. A real QMP screenshot has a material change in the central window region
   relative to the desktop; inspect the saved screenshot to confirm Chrome.
4. The browser's JS verifies all 65,536 payload bytes, and the original silent
   video reports twelve frame callbacks.
5. The final actual screenshot is saved. These criteria are for the controlled
   local fixture only, **not** Google, YouTube or external Internet playback.

A timeout, unchanged desktop, missing frame, missing JavaScript/video callback
or QEMU error produces a nonzero exit code with evidence. No fake frame,
headless browser or disabled security sandbox is substituted. The screenshot
metric is tested separately by `make verify-native`.
