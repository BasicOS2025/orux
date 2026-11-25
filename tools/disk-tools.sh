#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
set -eu
out=$1
tree=$out/tree
mkdir -p "$tree/boot/grub" "$tree/EFI/BOOT" "$tree/apps"
cp build/boot/orux*.elf build/boot/hello*.deb build/boot/hello*.exe build/boot/setup.exe build/boot/cpp*.elf build/boot/*.html "$tree/boot/"
cp assets/grub-disk.cfg "$tree/boot/grub/grub.cfg"
cp /usr/share/grub/unicode.pf2 "$tree/boot/grub/"
printf 'BasicOS\n' > "$tree/boot/orux.id"
printf 'set orxlang=tr\nset orxkeys=us\n' > "$tree/boot/grub/language.cfg"
cat > "$out/early.cfg" <<'CFG'
search --file --set=root /boot/orux.id
set prefix=($root)/boot/grub
configfile $prefix/grub.cfg
CFG
modules='part_msdos fat search search_fs_file normal configfile multiboot2 gfxterm all_video font cpuid serial test echo'
grub-mkimage -O i386-pc -p /boot/grub -c "$out/early.cfg" -o "$out/core.img" biosdisk $modules
cp /usr/lib/grub/i386-pc/boot.img "$out/mbr.img"
grub-mkimage -O x86_64-efi -p /boot/grub -c "$out/early.cfg" -o "$tree/EFI/BOOT/BOOTX64.EFI" $modules
grub-mkimage -O i386-efi -p /boot/grub -c "$out/early.cfg" -o "$tree/EFI/BOOT/BOOTIA32.EFI" $modules
truncate -s 0 "$out/fat.img"
truncate -s 24M "$out/fat.img"
mformat -i "$out/fat.img" -T 49152 -c 4 -H 2048 -v BASICOS ::
mcopy -s -i "$out/fat.img" "$tree"/* ::/
