CC := gcc
CXX := g++
LD := ld
RUSTC ?= rustc
RUSTUP_HOME ?= $(HOME)/.rustup
CARGO_HOME ?= $(HOME)/.cargo
PYTHON ?= python3
GRUB_MKRESCUE ?= grub-mkrescue
GRUB_FILE ?= grub-file
XKB_LICENSE ?= /usr/share/doc/xkb-data/copyright
DISK_RUNNER ?=
QEMU ?= qemu-system-x86_64
# 2 MiB default; 4 MiB is an independently verified optional AHCI mode.
AHCI_BULK_SECTORS ?= 4096
ifneq ($(AHCI_BULK_SECTORS),4096)
ifneq ($(AHCI_BULK_SECTORS),8192)
$(error AHCI_BULK_SECTORS must be 4096 or 8192)
endif
endif
CFLAGS := -std=gnu11 -ffreestanding -fno-pie -fno-pic -fno-stack-protector -fno-asynchronous-unwind-tables -mno-sse -mno-mmx -msoft-float -O2 -Wall -Wextra -Werror -Isrc -Isrc/compat -Ibuild/res
ARCH32 := -m32 -march=i386
ARCH64 := -m64 -mno-red-zone
SRC := kernel native_user native_fixture ramzip wayland media/view png/puff png/frame disk drives exfat ntfs ahci nvme open locale ui hardware virtio-gpu svga2d usb vbox-mouse e1000 pcnet security package exec compat/wine_string compat/win_security compat/win_token compat/win_service compat/win_sync compat/win_version compat/win_nls compat/win_codepage compat/win_calendar compat/win_pipe compat/win_file compat/win_map compat/win_iocp compat/win_job compat/win_attr rng virtio-rng-linux net xz/xz_crc32 xz/xz_crc64 xz/xz_dec_lzma2 xz/xz_dec_stream
OBJ32 := $(addprefix build/32/,$(addsuffix .o,$(SRC))) build/32/boot.o
OBJ64 := $(addprefix build/64/,$(addsuffix .o,$(SRC))) build/64/lxqt_panel.o build/64/native_user_asm.o build/64/boot.o
RESOURCES := small.glyph bold.glyph mono.glyph title.glyph glyphs.map coast.rgb wordmark.alpha wine-sort.nls.xz
BOOT := orux32.elf orux64.elf native-abi.elf wayland-demo.elf hello32.deb hello64.deb hello32.exe hello64.exe mines.exe setup.exe cpp32.elf cpp64.elf start.html orxan.html start-en.html orxan-en.html

.PHONY: all kernels verify iso run run32 run-installed clean
all: iso
kernels: build/boot/orux32.elf build/boot/orux64.elf
iso: build/BasicOS.iso

build/32 build/64 build/boot build/res:
	mkdir -p $@

build/res/keymaps.h build/res/wayland-keymap-data.h &: tools/keymaps.py | build/res
	$(PYTHON) tools/keymaps.py build/res

build/32/locale.o build/64/locale.o: build/res/keymaps.h
build/32/exec.o build/64/exec.o: build/res/wayland-keymap-data.h src/wayland_keymap.h
# The shared 256 KiB bootstrap stack must retain room for nested interpreter calls.
build/32/exec.o build/64/exec.o: CFLAGS += -Wframe-larger-than=32768

.PHONY: force-ahci-bulk
force-ahci-bulk:
build/res/ahci-bulk.h: force-ahci-bulk | build/res
	printf '#define ORUX_AHCI_BULK_SECTORS %s\n' '$(AHCI_BULK_SECTORS)' > $@.tmp
	if ! cmp -s $@.tmp $@; then mv $@.tmp $@; else rm -f $@.tmp; fi
build/32/ahci.o build/64/ahci.o: build/res/ahci-bulk.h

build/res/stamp: tools/assets.py $(wildcard assets/coast.jpg src/*.c src/*.inc) build/res/keymaps.h | build/res
	$(PYTHON) tools/assets.py build/res
	touch $@

build/res/wine-sort.nls.xz: assets/wine-sort.nls.xz | build/res
	cp $< $@

build/32/assets.o: build/res/stamp build/res/wine-sort.nls.xz | build/32
	cd build/res && $(LD) -r -m elf_i386 -b binary $(RESOURCES) -o ../32/assets.o

build/64/assets.o: build/res/stamp build/res/wine-sort.nls.xz | build/64
	cd build/res && $(LD) -r -m elf_x86_64 -b binary $(RESOURCES) -o ../64/assets.o

build/32/%.o: src/%.c | build/32
	mkdir -p $(@D)
	$(CC) $(CFLAGS) $(ARCH32) -MMD -MP -c $< -o $@

build/64/%.o: src/%.c | build/64
	mkdir -p $(@D)
	$(CC) $(CFLAGS) $(ARCH64) -MMD -MP -c $< -o $@

build/64/lxqt_panel.o: src/lxqt_panel.rs assets/lxqt-panel.conf | build/64
	RUSTUP_HOME=$(RUSTUP_HOME) CARGO_HOME=$(CARGO_HOME) $(RUSTC) --crate-name basicos_lxqt --crate-type lib --emit=obj --edition=2021 \
		--target x86_64-unknown-none -C opt-level=z -C panic=abort $< -o $@

build/32/boot.o: src/boot.S | build/32
	$(CC) $(ARCH32) -c $< -o $@

build/64/boot.o: src/boot.S | build/64
	$(CC) $(ARCH64) -c $< -o $@

build/64/native_user_asm.o: src/native_user_asm.S | build/64
	$(CC) $(ARCH64) -c $< -o $@

build/boot/orux32.elf: $(OBJ32) build/32/assets.o src/kernel.ld | build/boot
	$(LD) -z noexecstack -m elf_i386 -T src/kernel.ld $(filter %.o,$^) -o $@

build/boot/orux64.elf: $(OBJ64) build/64/assets.o src/kernel.ld | build/boot
	$(LD) -z noexecstack -m elf_x86_64 -T src/kernel.ld $(filter %.o,$^) -o $@

build/32/hello: tools/hello.S | build/32
	$(CC) $(ARCH32) -c $< -o build/32/hello.o
	$(LD) -m elf_i386 build/32/hello.o -o $@

build/64/hello: tools/hello.S | build/64
	$(CC) $(ARCH64) -c $< -o build/64/hello.o
	$(LD) -m elf_x86_64 build/64/hello.o -o $@

build/boot/hello%.deb: build/%/hello Makefile | build/boot
	mkdir -p build/$*/package/DEBIAN build/$*/package/usr/bin
	chmod 755 build/$*/package/DEBIAN
	cp $< build/$*/package/usr/bin/hello
	arch=$(if $(filter 32,$*),i386,amd64); \
	printf 'Package: hello\nVersion: 1.0\nArchitecture: %s\nMaintainer: Orux contributors\nDescription: BasicOS ELF compatibility demonstration\n' "$$arch" > build/$*/package/DEBIAN/control
	dpkg-deb -Zxz --root-owner-group --build build/$*/package $@

build/boot/hello%.exe: tools/sample_pe.py | build/boot
	$(PYTHON) $< $* $@

build/boot/setup.exe: tools/sample_pe.py build/boot/hello32.exe | build/boot
	$(PYTHON) $< 32 $@ setup build/boot/hello32.exe

build/boot/cpp32.elf: tools/console.cc | build/boot build/32
	$(CXX) $(ARCH32) -O2 -ffreestanding -fno-pie -fno-pic -fno-stack-protector -fno-exceptions -c $< -o build/32/cpp-demo.o
	$(LD) -m elf_i386 build/32/cpp-demo.o -o $@

build/boot/cpp64.elf: tools/console.cc | build/boot build/64
	$(CXX) $(ARCH64) -O2 -ffreestanding -fno-pie -fno-pic -fno-stack-protector -fno-exceptions -c $< -o build/64/cpp-demo.o
	$(LD) -m elf_x86_64 build/64/cpp-demo.o -o $@

build/boot/%.html: assets/%.html | build/boot
	cp $< $@

verify: kernels
	$(GRUB_FILE) --is-x86-multiboot2 build/boot/orux32.elf
	$(GRUB_FILE) --is-x86-multiboot2 build/boot/orux64.elf

build/disk-tools/stamp: $(addprefix build/boot/,$(BOOT)) assets/grub-disk.cfg assets/fonts.conf tools/disk-tools.sh
	$(DISK_RUNNER) sh tools/disk-tools.sh build/disk-tools
	touch $@

build/boot/install.img: build/disk-tools/stamp tools/disk-image.py tools/exfat-upcase.h | build/boot
	$(PYTHON) tools/disk-image.py build/disk-tools $@

build/BasicOS.iso: build/boot/orux32.elf build/boot/orux64.elf build/boot/install.img assets/grub.cfg $(XKB_LICENSE)
	mkdir -p build/installer-iso/boot/grub
	cp $(filter %.elf %.img,$^) build/installer-iso/boot/
	cp assets/grub.cfg build/installer-iso/boot/grub/
	cp $(XKB_LICENSE) build/installer-iso/XKB-LICENSE.txt
	$(GRUB_MKRESCUE) -o $@ build/installer-iso

build/basicos-drive.img: | build/boot
	truncate -s 1G $@

run: iso build/basicos-drive.img
	$(QEMU) -m 64 -boot order=c,once=d -drive file=build/basicos-drive.img,format=raw,if=ide -cdrom build/BasicOS.iso -serial stdio -nic user,model=rtl8139 -device virtio-rng-pci,disable-modern=on

run32: iso build/basicos-drive.img
	qemu-system-i386 -cpu pentium3 -m 64 -boot order=c,once=d -drive file=build/basicos-drive.img,format=raw,if=ide -cdrom build/BasicOS.iso -serial stdio -nic user,model=rtl8139 -device virtio-rng-pci,disable-modern=on

run-installed: build/basicos-drive.img
	$(QEMU) -m 64 -drive file=build/basicos-drive.img,format=raw,if=ide -serial stdio -nic user,model=rtl8139 -device virtio-rng-pci,disable-modern=on

clean:
	rm -rf build

-include $(OBJ32:.o=.d) $(OBJ64:.o=.d)


build/boot/mines.exe: tools/mines.c tools/mines.ld tools/sample_pe.py | build/boot
	$(CC) $(CFLAGS) $(ARCH32) -Os -fno-builtin -c tools/mines.c -o build/mines.o
	$(LD) -m elf_i386 -T tools/mines.ld --oformat binary build/mines.o -o build/mines.bin
	$(PYTHON) tools/sample_pe.py 32 $@ mines build/mines.bin


build/boot/native-abi.elf: tools/native-abi.S | build/boot build/64
	$(CC) $(ARCH64) -c $< -o build/64/native-abi.o
	$(LD) -m elf_x86_64 build/64/native-abi.o -o $@

.PHONY: verify-native
verify-native: build/res/wayland-keymap-data.h build/res/wine-sort.nls.xz
	mkdir -p build/check
	$(CC) -std=c11 -Wall -Wextra -Werror src/ramzip.c tests/ramzip.c -o build/check/ramzip-test
	build/check/ramzip-test
	cd build/res && $(LD) -r -b binary wine-sort.nls.xz -o ../check/win-nls-assets.o
	$(CC) -O2 -ffunction-sections -fdata-sections -Isrc -Isrc/compat -Ibuild/res tests/win-nls-lazy.c src/compat/win_nls.c src/package.c src/xz/xz_crc32.c src/xz/xz_crc64.c src/xz/xz_dec_lzma2.c src/xz/xz_dec_stream.c build/check/win-nls-assets.o -Wl,--gc-sections,--wrap=unxz,-z,noexecstack -o build/check/win-nls-lazy
	build/check/win-nls-lazy
	$(CC) -O2 -std=c11 -Wall -Wextra -Werror tests/native-bytes.c -o build/check/native-bytes-test
	build/check/native-bytes-test
	$(CC) -std=c11 -Wall -Wextra -Werror tests/chrome-shell-args.c -o build/check/chrome-shell-args-test
	build/check/chrome-shell-args-test
	$(CC) -O2 -std=c11 -Wall -Wextra -Werror tests/exec-reuse.c -o build/check/exec-reuse-test
	build/check/exec-reuse-test
	$(PYTHON) tests/wayland-keymaps.py
	$(CC) -std=c11 -Wall -Wextra -Werror src/wayland.c tests/wayland.c -o build/check/wayland-test
	build/check/wayland-test
	$(CC) -std=c11 -Wall -Wextra -Werror tests/wayland-viewport.c -o build/check/wayland-viewport-test
	build/check/wayland-viewport-test
	$(CC) -std=c11 -Wall -Wextra -Werror src/wayland.c tests/wayland-viewport-wire.c -o build/check/wayland-viewport-wire-test
	build/check/wayland-viewport-wire-test
	$(CC) -std=c11 -Wall -Wextra -Werror src/wayland.c tests/wayland-shm-grow.c -o build/check/wayland-shm-grow-test
	build/check/wayland-shm-grow-test
	$(CC) -std=c11 -Wall -Wextra -Werror src/wayland.c tests/wayland-foreign.c -o build/check/wayland-foreign-test
	build/check/wayland-foreign-test
	$(CC) -std=c11 -Wall -Wextra -Werror tests/hid-absolute.c -o build/check/hid-absolute-test
	build/check/hid-absolute-test
	$(CC) -std=c11 -Wall -Wextra -Werror -no-pie tests/vbox-mouse-host.c -o build/check/vbox-mouse-test
	build/check/vbox-mouse-test
	$(CC) -std=c11 -Wall -Wextra -Werror -Isrc tests/input-poll-gate.c -o build/check/input-poll-gate-test
	build/check/input-poll-gate-test
	$(CC) -std=c11 -Wall -Wextra -Werror tests/ui-scale.c -o build/check/ui-scale-test
	build/check/ui-scale-test
	$(CC) -std=c11 -Wall -Wextra -Werror tests/ui-window.c -o build/check/ui-window-test
	build/check/ui-window-test
	$(CC) -std=c11 -Wall -Wextra -Werror tests/boot-aux-gate.c -o build/check/boot-aux-gate-test
	build/check/boot-aux-gate-test
	$(CC) -std=c11 -Wall -Wextra -Werror tests/ui-launch-policy.c -o build/check/ui-launch-policy-test
	build/check/ui-launch-policy-test
	$(CC) -O2 -std=c11 -Wall -Wextra -Werror tests/sector-codec.c -o build/check/sector-codec-test
	build/check/sector-codec-test
	$(CC) -std=c11 -Wall -Wextra -Werror tests/disk-read-span.c -o build/check/disk-read-span-test
	build/check/disk-read-span-test
	$(CC) -std=c11 -Wall -Wextra -Werror tests/disk-raw-cache.c -o build/check/disk-raw-cache-test
	build/check/disk-raw-cache-test
	$(CC) -std=c11 -Wall -Wextra -Werror tests/ide-bm-prd.c -o build/check/ide-bm-prd-test
	build/check/ide-bm-prd-test
	$(CC) -O2 -std=c11 -Wall -Wextra -Werror tests/ahci-queue.c -o build/check/ahci-queue-test
	build/check/ahci-queue-test
	$(CC) -O2 -std=c11 -Wall -Wextra -Werror tests/gpu-pci.c -o build/check/gpu-pci-test
	build/check/gpu-pci-test
	$(CC) -O2 -std=c11 -Wall -Wextra -Werror tests/virtio-gpu-policy.c -o build/check/virtio-gpu-policy-test
	build/check/virtio-gpu-policy-test
	$(CC) -O2 -std=c11 -Wall -Wextra -Werror tests/svga2d-policy.c -o build/check/svga2d-policy-test
	build/check/svga2d-policy-test
	$(CC) -O2 -std=c11 -Wall -Wextra -Werror tests/gpu-intel-identify.c -o build/check/gpu-intel-identify-test
	build/check/gpu-intel-identify-test
	$(CC) -std=c11 -Wall -Wextra -Werror tests/nvme-queue.c -o build/check/nvme-queue-test
	build/check/nvme-queue-test
	$(PYTHON) tests/ntfs-cache-fixture.py build/check/ntfs-cache-fixture.raw
	$(CC) -O2 -Wall -Wextra -Werror -Isrc tests/ntfs-cache.c src/ntfs.c -o build/check/ntfs-cache-test
	build/check/ntfs-cache-test build/check/ntfs-cache-fixture.raw
	$(PYTHON) tests/png-workspace.py
	$(CC) -std=c11 -Wall -Wextra -Werror tests/tcp-tx.c -o build/check/tcp-tx-test
	build/check/tcp-tx-test
	$(CC) -O2 -std=c11 -Wall -Wextra -Werror tests/e1000-ring-host.c -o build/check/e1000-ring-host-test
	build/check/e1000-ring-host-test
	$(CC) -O2 -std=c11 -Wall -Wextra -Werror -no-pie tests/pcnet-ring-host.c -o build/check/pcnet-ring-host-test
	build/check/pcnet-ring-host-test
	$(CC) -std=c11 -Wall -Wextra -Werror tests/cow-budget.c -o build/check/cow-budget-test
	build/check/cow-budget-test
	$(CC) -std=c11 -Wall -Wextra -Werror tests/tmp-pool-budget.c -o build/check/tmp-pool-budget-test
	build/check/tmp-pool-budget-test
	$(CC) -std=c11 -Wall -Wextra -Werror tests/apt-plan.c -o build/check/apt-plan-test
	build/check/apt-plan-test
	$(CC) -O2 -std=c11 -Wall -Wextra -Werror -ffunction-sections -fdata-sections src/security.c tests/package-sha256.c -Wl,--gc-sections -o build/check/package-sha256-test
	build/check/package-sha256-test
	$(CC) -O2 -std=gnu11 -Wall -Wextra -Werror -ffunction-sections -fdata-sections -Isrc -Isrc/compat tests/rng-cpu.c -Wl,--gc-sections -o build/check/rng-cpu-test
	build/check/rng-cpu-test
	$(CC) -nostdlib -static -no-pie tests/rep-ret.S -o build/check/rep-ret-test
	build/check/rep-ret-test
	$(CC) -nostdlib -static -no-pie tests/stdio-fd.S -o build/check/stdio-fd-test
	build/check/stdio-fd-test
	$(CC) -nostdlib -static -no-pie tests/fs-test-immediate.S -o build/check/fs-test-immediate-test
	build/check/fs-test-immediate-test
	$(CC) -O2 -Wall -Wextra -Werror -no-pie tests/stdio-metadata.c -o build/check/stdio-metadata-test
	build/check/stdio-metadata-test > /dev/null
	@echo HOST_STDIO_METADATA_OK
	$(PYTHON) tests/disk-image-layout.py
	$(PYTHON) tests/chrome-visible-harness.py
	$(CC) -std=c11 -Wall -Wextra -Werror tests/va-range.c -o build/check/va-range-test
	build/check/va-range-test
	$(CC) -std=c11 -Wall -Wextra -Werror tests/x87-env.c -o build/check/x87-env-test
	build/check/x87-env-test
	$(CC) -std=c11 -Wall -Wextra -Werror tests/x87-float.c -o build/check/x87-float-test
	build/check/x87-float-test
	$(CC) -std=c11 -Wall -Wextra -Werror tests/x87-arith.c -o build/check/x87-arith-test
	build/check/x87-arith-test
	$(CC) -std=c11 -Wall -Wextra -Werror tests/futex-op.c -o build/check/futex-op-test
	build/check/futex-op-test
	$(CC) -std=c11 -Wall -Wextra -Werror tests/seccomp-bpf.c -o build/check/seccomp-bpf-test
	build/check/seccomp-bpf-test
	$(CC) -std=c11 -Wall -Wextra -Werror tests/userns.c -o build/check/userns-test
	build/check/userns-test


build/boot/wayland-demo.elf: tools/wayland-demo.S | build/boot build/64
	$(CC) $(ARCH64) -c $< -o build/64/wayland-demo.o
	$(LD) -m elf_x86_64 build/64/wayland-demo.o -o $@

