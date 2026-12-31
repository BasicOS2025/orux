# Optional native SVGA II 2D command offload

This is a distinct first-stage acceleration path, not the VirtIO GPU 2D
canvas mirror. It uses the virtual SVGA device's legacy command FIFO, so
supported `RECT_FILL`/`RECT_COPY` operations are performed by the virtual
device rather than copying each of those pixels from guest CPU memory. The
existing BasicOS CPU compositor still draws its canvas, including LXQt and
Wayland surfaces. The driver identifies identical adjacent 64x64 tiles and
solid tiles, sends validated FIFO copy/fill commands for those the device
actually advertises, and writes only other tiles to VRAM with the ordinary
CPU copy. An UPDATE command presents the complete frame. The FIFO is drained
synchronously; commands never expose guest-process memory, arbitrary user
addresses, GMR, 3D, shaders or DMA surfaces. This does not implement hardware
3D acceleration, DRM/KMS, video decode, passthrough, or physical GPU drivers.
QEMU performs these operations in its software emulator. No throughput or
full boot acceleration claim is made.

## Activation and fallback

Default boot is unchanged. Use the explicit kernel command line `gpu=svga2d`
(on the existing GRUB `multiboot2 /boot/orux64.elf` line) to enable it before
LXQt, or `drivers svga2d` in the native shell. `drivers svga2d-copy` only
admits advertised copy capability, allowing a fill-less test. The device
must be a sole `15ad:0405` VGA-class SVGA II controller in QEMU TCG/KVM or
VirtualBox (`VBoxVBoxVBox`) and the existing firmware framebuffer must have
exact 1024x768, 32-bit XRGB-compatible geometry and match its VRAM base.
Other modes, absent/ambiguous devices, unrecognized hypervisors, unsupported
capabilities, and existing SVGA ownership fail closed. Physical GPUs and
VBoxVGA/VBoxSVGA PCI identifiers are never programmed. The checked PCI BARs
are sized only on the selected device, with decoding temporarily disabled and
original values restored; mapped framebuffer/FIFO apertures stay below 4GiB.
The driver does not enable PCI bus mastering. No new full-size framebuffer
allocation is added; FIFO staging is bounded to 1,349 words on the kernel stack.
The initial 64KiB-or-smaller FIFO uses only its four legacy registers, leaving
unused extended capabilities untouched. It checks ring bounds/alignment and
waits for device STOP and BUSY completion with a time and spin budget.

The first frame uses CPU writes plus only UPDATE and subsequent blits wait
at least 500 ms, allowing the VMM to commit the mode before offload. This is
necessary for headless QEMU's asynchronous display-surface refresh. After
this warmup the first frame with any eligible offloaded tiles is automatically
verified: the guest deliberately alters one pixel in each offload target
before submission and checks every VRAM pixel against the canvas after the
FIFO drains; this proves that the device actually restored them. The debug
`drivers svga2d-test` repeats that validation on the current screen and logs
`SVGA2D_FRAME_VERIFY_OK` with fill, copy, CPU tile counts or `NO_OFFLOAD` if
none are suitable. `drivers svga2d-off` disables the FIFO and restores the
previous firmware VGA path. A mode failure, FIFO error, timeout or verification
mismatch releases SVGA ownership and returns to the original CPU framebuffer
copy; a stuck device cannot be re-enabled. All 3D capability bits are ignored.

Public primary references (independent protocol implementation, no imported
vendor code): [QEMU v10.0.13 VMware VGA](https://github.com/qemu/qemu/blob/v10.0.13/hw/display/vmware_vga.c),
[VirtualBox VMSVGA](https://github.com/VirtualBox/virtualbox/blob/main/src/VBox/Devices/Graphics/DevVGA-SVGA.cpp),
[Linux vmwgfx driver](https://github.com/torvalds/linux/tree/master/drivers/gpu/drm/vmwgfx).
QEMU advertises both fill and copy; VirtualBox source advertises copy without
fill. The driver never issues fill on the copy-only profile. Actual local
VirtualBox operation must be independently validated; source code alone does
not establish hardware or host driver acceleration.

## Actual isolated QEMU verification

QEMU 10.0.13 q35 TCG, 1536 MiB RAM, two vCPUs, standard virtual VMware SVGA
and disposable disk snapshot, NIC disabled, no host GPU. Both kernels and
`make verify-native` (including bounded range, rectangle and wrap host tests)
passed. The full browser-window render after poisoned-destination testing
reported 786,432 exact pixels, 84 copied tiles and one filled tile (107 CPU);
copy-only reported 84 copies, zero fills and 108 CPU. Each tile is 4,096
pixels (16 KiB). Thus the fill+copy case offloaded 1,392,640 bytes, copy-only
1,376,256 bytes of guest framebuffer writes; these are counts, not measured
speed. QMP screenshot of the offline built-in Basic Web window before and
with acceleration was byte-identical, and the stop/fallback screenshot was
also byte-identical. Device PCI inventory before and after stop matched.
The wallpaper-only desktop had no qualifying tiles and validated exact CPU
pixels, not an offload claim. The absent-device test kept standard BGA.
The actual boot-option test reached shell, logged a CPU warmup update, and
then correctly verified 84 copies and one fill after a headless QMP refresh
and app-window change; no premature blits after warmup was added.

Optional portable test with a bootable native recovery ISO/system disk and
Pillow (QMP only on localhost):

```sh
python3 tests/svga2d-qemu.py BasicOS.iso --disk fixture/system.img \
  --output results --mode present --label present
python3 tests/svga2d-qemu.py BasicOS.iso --disk fixture/system.img \
  --output results --mode copy --label copy
python3 tests/svga2d-qemu.py BasicOS.iso --disk fixture/system.img \
  --output results --mode absent --label absent
# Boot variant: add gpu=svga2d on the 64-bit multiboot2 line only.
python3 tests/svga2d-qemu.py BasicOS-svga2d-boot.iso --disk fixture/system.img \
  --output results --mode boot --label boot
```

### VirtualBox legacy reset-ID negotiation
Actual VirtualBox 7.2.22 with VMSVGA, 256 MiB VRAM and the KVM guest interface reported the exact legacy 15ad:0405 adapter and firmware framebuffer but an initial ID of zero with ENABLE, CONFIG_DONE and BUSY all zero. The optional driver now tries the documented SVGA ID2 negotiation only on this exact quiescent 1024x768x32 legacy aperture profile, after existing PCI and hypervisor validation. ID2 must read back successfully, and the device must remain unowned. On fallback the unsupported reset sentinel is never written back; a successfully negotiated ID2 may remain but the driver does not retain ownership. Other initial IDs and already configured devices continue to fail safely. This is a protocol compatibility change, not a 3D implementation.

### Conservative pointer damage

The original pointer path marked the entire 1024×768 desktop dirty, including
unpressed mouse moves. The new path records all evaluated hover predicates
during the last full composition, up to 128 exact rectangles. The production
path is restricted to a ready layered LXQt desktop; the native recovery
browser is eligible only after explicit diagnostics are enabled. If any recorded
predicate changes, recording overflows, button/grab/menu/modal/lock/installer
state is involved, scale differs, or any other damage is pending, use the
original full composition. A proven clean move restores the old cursor's
10×17 underlay, captures the new underlay, and copies only the two clipped
rectangles from the final canvas. Overlap is harmless; no shadow frame or
hash-based skipping. The auxiliary state is under 4 KiB. Each pointer-only
move writes at most 1,360 bytes to primary VRAM instead of logical full-frame
coverage of 3,145,728 bytes, not including any display-controller or mirror
overhead. SVGA uses existing UPDATE commands only; failure requests immediate
full fallback. VirtIO mirror receives the exact same rectangle bounds.

`drivers ui-damage` prints cumulative full/partial counters, last actual
partial scanout bytes, and coarse guest millisecond timing (measurement is
enabled by the first query; zero can mean below resolution). This explicit
query forces a full redraw for pixel-equivalence checking. QEMU test modes
`damage` and `damage-fallback` exercise five absolute pointer moves,
clipping/overlap, a hover transition and normal window close/reopen,
compare each optimized screenshot against forced full rendering and check
that no pixels outside the proven cursor rectangles changed.
