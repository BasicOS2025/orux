# Absolute pointer support (V154–V156)

This is an input-driver change to the independent BasicOS kernel, not a
Linux guest or host automation workaround.

- USB UHCI: decode a bounded report-mode HID Mouse/Pointer descriptor
  with absolute X/Y and left/right buttons. Unknown layouts fail closed;
  preserve existing boot keyboard/mouse and storage-interface priority.
- VirtualBox: VMMDev PCI 80ee:cafe, documented report-guest-info and
  mouse-status PIO requests; advertise only absolute coordinates, keep
  PS/2 button presses/releases authoritative, and retain relative fallback
  when the host does not request absolute coordinates. The guest identifies
  itself as an unknown OS, not Linux or Windows. No clipboard, shared
  folders, credentials or other VMMDev services are requested.

References: [Linux HID report descriptor introduction](https://www.kernel.org/doc/html/latest/hid/hidintro.html);
[VirtualBox mouse input development notes](https://github.com/VirtualBox/virtualbox-website/blob/main/wiki/MouseInput.md);
[Oracle VMMDev ABI](https://github.com/VirtualBox/virtualbox/blob/main/include/VBox/VMMDev.h).

## Actual checks

- Host HID layout test checks bounds, button and axis decoding, report ID,
  joystick/relative-axis/truncation rejection. ASan/UBSan pass with leak
  checking disabled (parser performs no allocation). Mock VMMDev test
  covers absent device, malformed BAR, rejected negotiation, mode changes,
  out-of-range coordinates, polling cadence, and real button state.
- Both kernel architectures and make verify-native pass.
- Real QEMU UHCI USB tablet native recovery desktop: actual pixel
  changes at (256,192)/(767,575) for 1/4 and 3/4 positions; three actual
  repeated native Terminal open/close rounds produced different central
  framebuffer pixels every time. Final composite-interface priority
  change retested with QEMU USB tablet plus keyboard attached: actual
  absolute motion and Terminal opening reproduced.
- Real VirtualBox 7.2.22 on Windows, 384 MiB, one CPU, PS/2 mouse, diskless,
  network disabled: V155 guest serial printed "VirtualBox absolute mouse
  ready"; host GUI reported mouse integration enabled. Three actual
  consecutive clicks on native Terminal, followed by its close control,
  all visibly opened and closed the window; no mouse capture required.
  V155 probe ISO SHA256
  8fa09cf8b0083a45c3f224384a53b00c72cfcb52d6340891a29879cc79bf6253.
  The V156 USB interface-priority refinement does not change VMMDev.
- These tests are native recovery desktop tests, not proof of repeated
  real LXQt taskbar or Chrome window launches. Main local V152 VM remained
  open and unchanged; the separate diskless mouse probe was powered off.

Independent keyboard regression check: QEMU V152 and V156 each ran the
real native shell help command via USB-only keyboard and PS/2-only
keyboard. The combined USB tablet + keyboard run verified the tablet
movement and click, not simultaneous keyboard handling.
