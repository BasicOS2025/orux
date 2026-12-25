# Native LXQt/Wayland staging

Use the signed Debian userland packages only; Orux is still the kernel.

```sh
python3 tools/chrome-runtime.py extracted-deps extracted-chrome/opt/google/chrome build/disk-tools/tree --lxqt
python3 tools/chrome-deps.py build/disk-tools/tree
```

The stage includes actual LXQt ELF executables, Qt6 Wayland plugins, and recursively identified ELF dependencies. GTK4, Qt5/6 shims, and Vulkan loader files were added to the Chrome sysroot; all manifest entries were found. Native layer-shell v1 positioning, output events, and compositor v4 SHM requests pass host tests; the dynamic memfd reproduction probe also passes on the real Orux guest. This is not yet a full desktop session: keyboard/pointer input, clipboard, multi-window composition, actual D-Bus service routing, and security isolation still need verification/implementation.

To build the small memfd reproduction probe from its source, link it against the staged libc without running it on the host:

```sh
gcc -m64 -c tools/memfd-probe.S -o /tmp/memfd-probe.o
ld -pie --dynamic-linker /lib64/ld-linux-x86-64.so.2 --no-as-needed \\
  -L build/disk-tools/tree/lib/x86_64-linux-gnu -l:libc.so.6 -m elf_x86_64 \\
  /tmp/memfd-probe.o -o build/disk-tools/tree/apps/memfd-probe.elf
```

## UTF-8 locale data

Extract the signed Debian `libc-bin` and `locales` packages from the same
glibc version as `libc6` into the dependency staging root. The staging tool
uses the staged guest glibc loader and extracted localedef to compile C.UTF-8,
en_US.UTF-8 and tr_TR.UTF-8; it does not modify host locales or execute
maintainer scripts. Existing complete compiled locale directories are reused.
A missing source package retains the existing C fallback and reports it.

The dynamically linked `tests/glibc-locale-guest.c` probe calls real glibc
setlocale, nl_langinfo and mbrtowc inside BasicOS. All three locale choices
must report UTF-8 and decode the Turkish letter ş as U+015F.
