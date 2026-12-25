# Real native D-Bus system-mode compatibility probe

This is a test-only unprivileged bus, **not** a production system bus, a
PolicyKit implementation, or a login1 implementation. It accepts EXTERNAL
authentication, allows a limited set of bus discovery methods, and does not
allow clients to own well-known names or activate services.

Build `system-bus-probe.c` with the Linux x86-64 C toolchain. Stage the probe
as `/apps/system-bus-probe.elf`, this directory's `system-bus.conf` as
`/etc/basicos/system-bus.conf`, and actual signed Debian dbus-daemon and
dbus-send ELF binaries plus their dependencies into an isolated test image.
Run the probe in BasicOS, without a Linux kernel or host bus connection.
The guest's `/tmp/orux-runtime` directory must exist.

Require all of the following in the serial log:

* `NATIVE_SYSTEM_DBUS_REAL_LISTNAMES_OK`.
* Real daemon response `org.freedesktop.DBus.Error.AccessDenied` for a
  RequestName attempt for org.freedesktop.login1.
* `NATIVE_SYSTEM_DBUS_PRIVILEGED_NAME_DENIED` and `boolean false` from
  NameHasOwner.
* `NATIVE_SYSTEM_DBUS_STRICT_POLICY_OK` and exit code 0.

The probe terminates only its own guest daemon via SIGKILL (BasicOS does not
yet deliver catchable SIGTERM to arbitrary processes). Use a throwaway VM
snapshot because that test teardown does not remove the socket gracefully.
