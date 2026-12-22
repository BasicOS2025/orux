# Orux desktop compatibility profile (amd64)
 
This is a separate **real Linux kernel** desktop target, not a claim that the
freestanding Orux kernel implements the Linux kernel ABI. The native 32/64-bit
ISO remains available with `make iso`; `make desktop-iso` builds
`build/Orux-Desktop.iso`, a bootable Debian 13 live image. It starts the actual
LXQt 2.1 session under labwc/Wayland; XWayland is available for older clients.
SDDM autologin is confined to the disposable live user; do not use this live
profile as an unattended multi-user or production installation.

## Build and boot

On a dedicated Debian 13 amd64 build VM (or a disposable privileged container):

```sh
sudo apt-get update
sudo apt-get install -y live-build debootstrap xorriso squashfs-tools dosfstools \
  isolinux syslinux-common grub-efi-amd64-bin grub-pc-bin curl unzip ca-certificates
sudo make desktop-iso
make run-desktop
```

The build uses signed Debian package metadata (including non-free firmware),
and verifies the official Electron distribution with a pinned SHA-256.
Chromium, Node.js/npm, Rust/Cargo, Wine64, PipeWire, network and graphics
drivers and the Chrome dependency list are installed in the image.
The obsolete libcurl3/libcurl3-nss names are not available on Debian 13;
modern Chrome's alternatives are libcurl4t64/libcurl3t64-gnutls. No ABI
symlinks are created. Dependencies are resolved by APT, not mocked.

Run `chromium` for the Wayland browser, `orux-electron /path/to/app`
for an Electron application directory (or run the application's own packaged
Linux binary), and `cargo run` for Rust source. Use `wine64`/ `wine` for
supported 64-bit Windows user applications. Win32 support requires the
matching Wine i386 userspace (not included). macOS/Unix portable source
that targets POSIX/Linux can be rebuilt for this profile. Darwin Mach-O
binaries, IOKit and macOS kernel extensions are not implemented.

## Drivers and security

The desktop profile uses real Linux kernel modules, udev, DRM/KMS, ALSA,
USB, network drivers and firmware. `orux-drivers` or the desktop Drivers
entry reports detected PCI/USB devices, active bindings, Linux modalias and
module candidates, and Windows hardware IDs for vendor lookup.
`orux-drivers --missing --json` restricts the report to unbound devices.
Not every unbound interface requires a driver. Install vendor-supported
Linux drivers built for `uname -r` if needed; never load foreign .sys or
untrusted .ko files into the kernel. Windows INF/SYS and macOS kext drivers
do not run natively on Linux. Windows drivers require a separate Windows VM
or an explicitly implemented hardware-specific compatibility backend.

Chromium and Electron run unprivileged with sandboxing enabled. Neither
the native Orux Chrome interpreter's no-sandbox experimental flags nor any
host filesystem passthrough are used. The ISO is live/temporary: changes
are lost at reboot, unless a separate persistence arrangement is configured.

## Tests and Windows QEMU

CI creates and uploads the ISO and SHA256, then boots an isolated QEMU VM
with an explicit smoke boot parameter. It verifies a Wayland socket and
running LXQt panel, a real Rust file/socket/thread/vectored I/O test, a
Chromium page, a sandboxed Electron renderer, and a bound PCI driver.
The test does not require Internet access in the guest. An incomplete boot
or missing success marker fails the job.

On Windows, after downloading and verifying the ISO, run this command in
PowerShell (adjust the EXE path to your QEMU install):

```powershell
& 'C:\Program Files\qemu\qemu-system-x86_64.exe' -m 4096 -smp 4 -machine q35 -device virtio-vga -device virtio-rng-pci -nic user,model=virtio-net-pci -cdrom .\Orux-Desktop.iso -boot d -display gtk -snapshot
```

There is no raw physical drive argument. The VM appears in a visible window.
Physical hardware GPU, external drivers, application-specific compatibility,
and Windows kernel driver emulation require separate verification.
