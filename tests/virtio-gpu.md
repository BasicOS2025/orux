# Native modern VirtIO GPU 2D mirror (first stage)

`drivers virtio2d` is opt-in and deliberately restricted to an unambiguous QEMU
TCG/KVM non-VGA modern VirtIO display PCI device (`1af4:1050`, class `0380`).
The existing BGA/firmware framebuffer stays primary and is not reprogrammed.
If the device is absent, ambiguous, already initialized, has an unsupported
BAR/range/feature, times out or returns a malformed/failed response, the
mirror is unavailable; the primary framebuffer remains. `drivers virtio2d-off`
resets the dedicated device and restores the original PCI command bits. A
failed reset leaves bus mastering disabled and refuses reuse of the DMA ring.

Protocol reference: [OASIS VIRTIO 1.3](https://docs.oasis-open.org/virtio/virtio/v1.3/virtio-v1.3.html),
sections 2.7 (split virtqueues), 3.1 (initialization), 4.1 (PCI transport) and
5.7 (GPU). This independently implemented native code only negotiates
`VIRTIO_F_VERSION_1`, uses control queue 0 with eight split-ring descriptors,
checks bounded PCI capability chains and measured BAR sizes (low PCI aperture
only), disables decoding/bus mastering while probing only BARs on the selected
emulated GPU, and checks 32-bit DMA addressing and all fenced response lengths,
types and sequence numbers. Waits have a bounded spin count and time budget;
no interrupt, MSI or renderer/guest DMA interface is exposed. The existing
1024x768 kernel UI canvas provides the guest backing (no second full framebuffer
allocation), using B8G8R8X8. A host resource and scanout are established with
`GET_DISPLAY_INFO`, `RESOURCE_CREATE_2D`, `RESOURCE_ATTACH_BACKING`,
`SET_SCANOUT`, `TRANSFER_TO_HOST_2D` and `RESOURCE_FLUSH`. Dirty UI frames are
transferred synchronously; only the small animated boot region is updated on
the separate boot-tick path if a mirror is active.

The driver exposes actual 2D scanout/presentation on a virtual second monitor,
not GPU-accelerated rendering: the BasicOS compositor still uses the CPU.
VirGL, Vulkan/OpenGL, video hardware decode, `/dev/dri`, physical GPUs, native
GPU passthrough, different resolutions and 32-bit VirtIO GPU operation are not
implemented. It does not solve Chrome performance or boot speed by itself.

## Verification

Both native kernels build with `-Werror`; `make verify-native` includes host
bounds tests for capability ranges, BAR admission, rectangles and DMA.
The optional real QEMU fixture requires an ISO and a disposable native system
disk that boots to `orxan$ `; it uses a disk snapshot, no NIC, ordinary QEMU
standard VGA as primary and a virtual non-VGA GPU as second display. It opens a
QMP endpoint **only** on localhost and requires Pillow to compare lossless
screenshots. Example:

```sh
python3 tests/virtio-gpu-qemu.py BasicOS.iso --disk fixture/system.img \
  --output results --label present --mode present
python3 tests/virtio-gpu-qemu.py BasicOS.iso --disk fixture/system.img \
  --output results --label absent --mode absent
python3 tests/virtio-gpu-qemu.py BasicOS.iso --disk fixture/system.img \
  --output results --label duplicate --mode duplicate
```

The real test on QEMU 10.0.13 TCG, 1536 MiB RAM, q35, 2 vCPUs returned
`GET_DISPLAY_INFO` scanout 0, 1280x800. The selected 1024x768 scanout showed
exact pixels matching the original BGA display before and after opening the
built-in Basic Web window (offline, no network requested), then again after
reset/reenable. The primary/secondary PPMs matched byte for byte in all three
pairs and the primary and secondary frames changed between desktop and app.
PCI enumeration before/after reset was also identical. Cases with no secondary
GPU and with two matching secondary GPUs correctly returned unavailable and
kept BGA primary. Whole-VM runtime was 4.872 seconds for the positive test;
it is not a rendering speed benchmark. The x86-64 driver object has 752 bytes
BSS and no extra full-size frame buffer. All source changes belong to this
explicit mirror, not the existing always-on BGA/firmware code.

The final integration onto V201 also passed all three real QEMU scenarios (present pixel-exact desktop, changed offline built-in browser and reset/restart; absent and duplicate safe fallback), six memory tests, 24 loopback TCP connection lifecycles, verified TLS 1.3 PING/PONG and wrong-host rejection. Both native kernels and verify-native passed. The available cloud has no physical GPU render node; 3D/physical hardware acceleration is not verified.
