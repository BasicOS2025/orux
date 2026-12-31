# Native GPU platform bring-up

BasicOS is an independent kernel. Neither a Linux `.ko` nor a Windows `.sys` driver can currently be loaded. The `drivers gpu` shell command is a read-only PCI display inventory, reporting bus/device/function, class, subsystem and assigned BAR types/addresses. It does **not** measure BAR sizes, write PCI configuration, bind a GPU, load firmware or enable acceleration. The active display backend is separately reported; current scanout remains Bochs/QEMU BGA or the boot framebuffer. The Intel upstream-ID membership is a reference for device selection, not driver readiness. AMD and NVIDIA vendor IDs are candidates only.

## Source and licensing

- NVIDIA: [nvdriver](https://github.com/nvdriver/nvdriver) as inspected at `2f9ba880f0017c8361d208230a5ffabe313722b1` is Linux-specific and source-available under MITNC-1.1, not ordinary MIT. Attribution alone does not remove its restrictions. No code from it is incorporated. Prefer [NVIDIA's official open GPU kernel modules](https://github.com/NVIDIA/open-gpu-kernel-modules) (check per-file license, matching GSP firmware and userspace for supported Turing+ devices), [Nova](https://docs.kernel.org/gpu/nova/index.html) or [Nouveau](https://docs.kernel.org/gpu/nouveau.html), after license and hardware-generation review.
- AMD: [Linux AMDGPU](https://github.com/torvalds/linux/tree/master/drivers/gpu/drm/amd/amdgpu) and [official kernel documentation](https://docs.kernel.org/gpu/amdgpu/index.html); see [AMD port roadmap](amd-native-port.md). Preserve per-file notices and separately verify firmware licenses.
- Intel: [Intel source repositories and PRMs](https://www.intel.com/content/www/us/en/docs/graphics-for-linux/developer-reference/1-0/source-code.html), [i915](https://docs.kernel.org/gpu/i915.html), [xe](https://docs.kernel.org/gpu/xe/index.html); see [Intel ID assessment](../tests/gpu-intel-identify.md). The expanded MIT-licensed PCI ID table preserves its original notice.

## Implementation order and acceptance gates

1. Full PCI resource ownership and validated 32/64-bit BAR mappings with explicit size/cache attributes, range checks and lifetime; no arbitrary physical memory exposure.
2. Device DMA address masks, mapped scatter/gather buffers and isolation (IOMMU where available); interrupts/MSI-X, bounded wait/timeout and workqueue/fence scheduling.
3. Firmware loader and device-specific ABI checks, respecting distribution licenses. Do not substitute unverified firmware or bypass verification.
4. Start with an isolated virtual display backend and test real modesetting, scanout, presentation and hotplug; preserve firmware framebuffer fallback. Implement shared connector/CRTC/plane abstractions before kernel UAPI.
5. Add DRM/KMS/GEM/TTM-compatible functionality incrementally, with per-client memory and command isolation, reject invalid requests, test buffer lifecycle and synchronization. Verify software-rendering fallback separately from real render nodes.
6. Bring up one supported physical model per vendor in a dedicated lab with matched firmware and Mesa/libdrm or vendor userspace; then test actual accelerated frames and video decoding. Virtual PCI IDs or framebuffer output do not establish vendor acceleration.

The current PCI configuration census is an initial non-invasive diagnostic foundation. GPU acceleration is not implemented yet; the native driver and userspace stack remain substantial independent work.

## Tested first-stage inventory

Both native x86 kernels and the full `verify-native` suite passed, including pure BAR decoding and exhaustive Intel ID checks. Real QEMU q35 serial-shell tests identified: (a) the BGA display, (b) BGA plus secondary VirtIO GPU including a 64-bit BAR, and (c) VirtIO VGA with the boot framebuffer as the active backend. The no-VGA non-VGA VirtIO configuration did not reach the shell in the initial run; that is not counted as support. These tests verify discovery and fallback only, not physical GPU or acceleration support.
