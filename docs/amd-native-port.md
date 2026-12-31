# Native AMD graphics port: prerequisites and validation gates

**Status:** source assessment only, not an accelerated GPU driver. Assessed
against BasicOS V199 `08c1b050ad28dd428dfa05669980259c59b3948c` and Linux
`f69035c81d74357401522b7e4275fa6d7f482a85`; the upstream AMDGPU driver source
was retrieved by commit and matched the inspected `master` copy byte for byte.

## What the reference actually supports

The Linux DRM AMDGPU documentation describes GCN, RDNA and CDNA coverage.
GCN generations SI (Southern Islands) and CIK (Sea Islands) have build-time
support gates, and the upstream probe excludes certain legacy Radeon IDs.
The explicit PCI table and newer IP-discovery pathway are separate: matching
AMD vendor ID `0x1002` and a graphics class is a candidate identification, not
proof that a GPU can be initialized. ASIC/revision quirks and IP discovery
matter; compute-only devices may have no display engine. AMD audio functions,
chipset devices, or USB functions are not display devices.

- [AMDGPU driver docs](https://docs.kernel.org/gpu/amdgpu/index.html)
- [Pinned AMDGPU PCI probe, ID table and ioctl definitions](https://github.com/torvalds/linux/blob/f69035c81d74357401522b7e4275fa6d7f482a85/drivers/gpu/drm/amd/amdgpu/amdgpu_drv.c)
- [Pinned Kconfig dependencies](https://github.com/torvalds/linux/blob/f69035c81d74357401522b7e4275fa6d7f482a85/drivers/gpu/drm/amd/amdgpu/Kconfig)
- [Pinned build composition](https://github.com/torvalds/linux/blob/f69035c81d74357401522b7e4275fa6d7f482a85/drivers/gpu/drm/amd/amdgpu/Makefile)

The AMDGPU directory is not a self-contained HAL. It references other AMD
IP/display/power-management directories and Linux PCI, DRM, KMS, GEM/TTM,
DRM_SCHED, firmware, I2C, ACPI, IRQ, power and memory services. A Linux `.ko`
would require the actual kernel ABI, not just Linux-compatible application
syscalls. Do not copy the entire directory into the freestanding build.

## BasicOS baseline

- `src/hardware.c`: `gpu_init()` initializes only Bochs/QEMU BGA
  `1234:1111`; otherwise preserves the bootloader framebuffer. `gpu_name()`
  reports that active display path, not an AMD rendering device.
- `hardware_driver_ids()` already reads PCI vendor/device/class/subsystem
  headers. Reuse that inventory; no second AMD-only PCI scan is required.
- `src/kernel.c`: PCI config access is legacy CF8/CFC and `src/hardware.c`
  has a small identity MMIO mapping implementation. Memory mappings are not a
  GPU-specific BAR ownership service, GPUVM, DMA-BUF or coherent-memory API.
- `src/storage.h` can enable DMA and map storage-device BARs but that helper
  is not appropriate for a physical GPU. GPU memory and interrupt lifetimes
  need their own safe abstractions.
- `src/exec.c` does not provide a real `/dev/dri` KMS/render node or the DRM
  ioctl ABI. Packages `libdrm-amdgpu1` and Mesa in the Debian catalog are
  userspace libraries; installation alone creates no hardware driver.

## Implementation order (fail closed and keep a working display)

| Stage | Required real functionality | Acceptance gate |
| --- | --- | --- |
| 0. Inventory | Existing PCI read-only census reports BDF, vendor/device/revision, class and subsystem. Record candidate separately from an active framebuffer or acceleration. | Host unit test rejects non-graphics AMD functions; VM with ordinary BGA stays BGA, no fake AMD node. |
| 1. Common kernel services | Bounded PCI BAR resource ownership/cache policy and lifetime; validated MMIO range mapping; coherent DMA mapping/unmapping with isolation and device addressing constraints; IOMMU support where required; interrupt service including appropriate MSI/MSI-X, reference-safe teardown; allocator, mutexes, timers, deferred work. | Unit tests, virtual-device integration, resource unwind and failure tests; no exposed register MMIO to untrusted processes. |
| 2. Virtual DRM/KMS | Implement a genuine device model with display resources, connectors/modes, buffers, handle lifetimes, bounded mapping, page flips, vblank and permissions. First a known virtual/software backend, not fake AMD success. | DRM libdrm device enumeration/real KMS buffer flip; wrong ioctl/permission and map bounds rejected; Wayland visual output and software fallback remain functional. |
| 3. Supported AMD hardware profile | Select one actual test PCI device/revision, verify upstream IP generation and required firmware. Adapt only relevant IP and display components; validated firmware fetch/staging and exact device checks. Preserve firmware framebuffer if unsupported or initialization fails. | Dedicated test hardware with recoverable console and rollback boot; register/resource and firmware acceptance checks; no physical output claimed until display works. |
| 4. Render memory | GEM/TTM-like buffer object ownership, VRAM/GTT accounting, GPU address spaces, GPU page-table synchronization, fences/sync and cleanup on process exit; safe device reset/error handling. | Allocation/mapping/teardown tests across two clients; invalid mappings and stale handles rejected. Do not advertise hardware render nodes or command submission before isolation is verified. |
| 5. Userspace acceleration | Implement the supported AMD DRM UAPI against the real backend. Mesa RadeonSI/OpenGL and RADV/Vulkan need their working AMDGPU winsys and libdrm; hardware video decode separately needs the appropriate UVD/VCN generation, firmware, userspace codec path and tests. | Native Mesa enumeration identifies real hardware, actual rendering/pixel checks and stable recovery, then Chromium `chrome://gpu` and real WebGL/video playback. Verify a GPU-backed path rather than software fallback. |

Source references: [Linux DRM internals](https://docs.kernel.org/gpu/drm-internals.html),
[DRM UAPI](https://docs.kernel.org/gpu/drm-uapi.html),
[pinned device lifecycle](https://github.com/torvalds/linux/blob/f69035c81d74357401522b7e4275fa6d7f482a85/drivers/gpu/drm/amd/amdgpu/amdgpu_device.c),
[pinned GPUVM](https://github.com/torvalds/linux/blob/f69035c81d74357401522b7e4275fa6d7f482a85/drivers/gpu/drm/amd/amdgpu/amdgpu_vm.c),
[pinned GPU TTM](https://github.com/torvalds/linux/blob/f69035c81d74357401522b7e4275fa6d7f482a85/drivers/gpu/drm/amd/amdgpu/amdgpu_ttm.c),
[pinned IRQ lifecycle](https://github.com/torvalds/linux/blob/f69035c81d74357401522b7e4275fa6d7f482a85/drivers/gpu/drm/amd/amdgpu/amdgpu_irq.c),
[pinned firmware validation](https://github.com/torvalds/linux/blob/f69035c81d74357401522b7e4275fa6d7f482a85/drivers/gpu/drm/amd/amdgpu/amdgpu_ucode.c),
[pinned IP discovery](https://github.com/torvalds/linux/blob/f69035c81d74357401522b7e4275fa6d7f482a85/drivers/gpu/drm/amd/amdgpu/amdgpu_discovery.c),
[Mesa RADV](https://docs.mesa3d.org/drivers/radv.html).

## Source and firmware licensing

BasicOS's repository has GPL-2.0 terms. Inspected upstream `Kconfig` has an
MIT SPDX identifier; driver/device sources have MIT-style copyright and
permission notices. Other Linux dependencies have their own per-file
licenses. Preserve their notices, mark adaptations, track source origin,
and check compatibility for every imported file. The Linux module's
`MODULE_LICENSE("GPL and additional rights")` is not a substitute for those
per-file licenses.

The upstream Linux firmware `WHENCE` AMDGPU section names
`LICENSE.amdgpu`; the current [license](https://gitlab.com/kernel-firmware/linux-firmware/-/blob/main/LICENSES/LICENSE.amdgpu)
permits binary redistribution subject to notices and restricts reverse
engineering, decompilation and disassembly. Firmware is not GPL source;
package only the validated device-specific binary files, retaining their
separate license, exact upstream version/hash and WHENCE entry. Never load
an unknown or mismatched image. [WHENCE](https://gitlab.com/kernel-firmware/linux-firmware/-/blob/main/WHENCE)
contains the corresponding firmware list. Do not claim the legacy Radeon
license applies to AMDGPU; check the correct entry for each binary.

QEMU/VirtualBox BGA and standard virtual graphics devices do not emulate
physical AMDGPU IP blocks. The above analysis did not write GPU registers,
program DMA or test an AMD GPU. Preserve the existing framebuffer fallback;
GPU acceleration and Chrome hardware video playback remain unverified.
