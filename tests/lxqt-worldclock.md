# BasicOS panel date and time

The real LXQt 2.1.4 World Clock plugin was already enabled and statically
linked into the panel, but the reduced guest filesystem has no timezone
files (`/etc/localtime`, `/etc/timezone`, `/usr/share/zoneinfo`). The
profile now selects Qt's built-in fixed UTC+03:00 timezone and uses the
single-line format `dd.MM.yyyy HH:mm` at the far right. This matches the
requested Turkish local time without depending on tzdata. The plugin's
normal configuration remains available to select a different timezone.
The compact single-panel configuration has the same defaults. The native
fallback menu bar also includes the date with the existing system clock
and moves the network button left to avoid overlap.

Both x86 kernels built and `make verify-native` passed. In a real local
VirtualBox guest with 4 GiB RAM, the actual LXQt panel displayed
`26.12.2026 13:01` at 13:01 Türkiye time and later updated to
`26.12.2026 13:03` at host 13:03:34 +03:00, while the single top panel and
original bottom dock remained visible. The local test used the former
runtime disk cloned and patched only at the two LXQt panel default
configuration files, following the same defaults used by the image
staging tool. This verifies the real plugin, not a painted mockup. The
native fallback date layout was compiled but not separately visually
verified in this test.
