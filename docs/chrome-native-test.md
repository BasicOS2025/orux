# Native Chrome verification

Orux remains a freestanding kernel. Debian packages below provide only the application ABI files, not a Linux kernel or distribution.

Verified on QEMU x86_64, December 22, 2026:

- Google Chrome 159.0.8154.112-1 amd64 official DEB installed successfully via the native package manager.
- First execution reported missing `/lib64/ld-linux-x86-64.so.2`.
- Signed Debian trixie dependency resolution downloaded actual packages. With the real glibc loader and 115+ ELF libraries staged, `run /opt/google/chrome/chrome --version` printed `Google Chrome 159.0.8154.112`, exit code 0.
- A Wayland GUI attempt with sandbox enabled reached a virtual-address reservation ENOMEM. The allocator now searches lower gaps rather than abandoning available address space when a high hint consumes the monotonic cursor; `make verify-native` tests the wraparound case. GUI rendering remains to be verified.
- Native standalone Wayland SHM ELF demo rendered real pixels via memfd/SCM_RIGHTS. Network (RTL8139, DHCP, DNS and external ICMP) verified separately.

## Reproduce the staged application test

Use an isolated directory and trusted, signed package indexes to resolve the official Chrome DEB's Depends. Download the packages only; extract them into a dedicated dependency root with `dpkg-deb -x` (never execute maintainer scripts in the host). Extract the Chrome DEB into a separate directory. Run:

```sh
python3 tools/chrome-runtime.py extracted-deps extracted-chrome/opt/google/chrome build/disk-tools/tree
python3 tools/chrome-deps.py build/disk-tools/tree
python3 tools/disk-image.py build/disk-tools build/boot/install.img --system-only
```

Boot the generated system.img in QEMU with sufficient guest RAM. The original native installer and normal ISO build remain unchanged. Package file presence and version output do not establish full Chromium or LXQt GUI, Mach-O, foreign driver, or process sandbox compatibility. Do not browse the web with Chromium sandbox protections disabled.
