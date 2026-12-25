# Offline signed-cache APT transport integration test

When direct Debian DNS or mirror access is unavailable, this test fixture
serves only exact archives already downloaded from Debian and verified
against the checked-in pinned catalog. It binds to host loopback and is
not an internet forward proxy. It does not fabricate registry contents or
bypass the guest's own digest checks.

On a disposable BasicOS test VM with QEMU user networking, run on the host:

    python3 tests/apt-cache-fixture.py /path/to/verified/debian/archive/cache

Then in the guest:

    sudo apt proxy http://10.0.2.2:39200
    sudo apt install coreutils
    nativeelfprobe

The guest must resolve the pinned dependency graph, request the catalog
URLs through the loopback proxy, verify each package, install to disk,
and report `APT dependency plan complete: coreutils`. With the exact
glibc fixture runtime, the disk native ELF diagnostic must additionally
report `NATIVE_REAL_KERNEL_DYNAMIC_ELF_OK`. Reboot the same isolated
disk and repeat the diagnostic without reinstalling.

The host fixture logs `BASICOS_APT_CACHE_VERIFIED` only for byte-identical
archives from the existing cache. Reject unexpected hosts, paths,
queries, missing files or SHA-256 mismatch. This verifies the guest's
actual HTTP download, dependency planning, integrity and installation
path under controlled conditions, **not** direct internet DNS/mirror
reachability.
