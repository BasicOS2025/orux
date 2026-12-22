#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
set -eu
out=$1
tree=$out/tree
efi=$out/efi
rm -rf "$tree" "$efi"
mkdir -p "$tree/boot/grub" "$tree/apps" "$efi/EFI/BOOT"
fonts=/usr/share/fonts/truetype/dejavu
license=/usr/share/doc/fonts-dejavu-core/copyright
if [ -f "$fonts/DejaVuSans.ttf" ] && [ -f "$fonts/DejaVuSans-Bold.ttf" ] && [ -f "$license" ]; then
    mkdir -p "$tree/etc/fonts" "$tree/usr/share/fonts"
    cp assets/fonts.conf "$tree/etc/fonts/"
    cp "$fonts/DejaVuSans.ttf" "$fonts/DejaVuSans-Bold.ttf" "$license" "$tree/usr/share/fonts/"
fi
schemas=/usr/share/glib-2.0/schemas/org.gnome.system.proxy.gschema.xml
schema_enums=/usr/share/glib-2.0/schemas/org.gnome.desktop.enums.xml
schema_license=/usr/share/doc/gsettings-desktop-schemas/copyright
if [ -f "$schemas" ] && [ -f "$schema_enums" ] && [ -f "$schema_license" ] && command -v glib-compile-schemas >/dev/null; then
    schema_dir="$tree/usr/share/glib-2.0/schemas"
    mkdir -p "$schema_dir"
    cp "$schemas" "$schema_enums" "$schema_dir/"
    glib-compile-schemas --strict "$schema_dir"
    cp "$schema_license" "$schema_dir/LICENSE"
fi
cp build/boot/mines.exe "$tree/apps/mines.exe"
cp build/boot/orux*.elf build/boot/hello*.deb build/boot/hello*.exe build/boot/setup.exe build/boot/cpp*.elf build/boot/native-abi.elf build/boot/wayland-demo.elf build/boot/*.html "$tree/boot/"
cp assets/grub-disk.cfg "$tree/boot/grub/grub.cfg"
cp /usr/share/grub/unicode.pf2 "$tree/boot/grub/"
printf 'BasicOS\n' > "$tree/boot/orux.id"
printf 'set orxlang=tr\nset orxkeys=us\n' > "$tree/boot/grub/language.cfg"
cat > "$out/early.cfg" <<'CFG'
search --file --set=root /boot/orux.id
set prefix=($root)/boot/grub
configfile $prefix/grub.cfg
CFG
modules='part_msdos fat exfat search search_fs_file normal configfile multiboot2 gfxterm all_video font cpuid serial test echo'
grub-mkimage -O i386-pc -p /boot/grub -c "$out/early.cfg" -o "$out/core.img" biosdisk $modules
cp /usr/lib/grub/i386-pc/boot.img "$out/mbr.img"
grub-mkimage -O x86_64-efi -p /boot/grub -c "$out/early.cfg" -o "$efi/EFI/BOOT/BOOTX64.EFI" $modules
grub-mkimage -O i386-efi -p /boot/grub -c "$out/early.cfg" -o "$efi/EFI/BOOT/BOOTIA32.EFI" $modules
truncate -s 0 "$out/fat.img"
truncate -s 8M "$out/fat.img"
mformat -i "$out/fat.img" -T 16384 -c 1 -H 2048 -v BASICOS ::
mcopy -s -i "$out/fat.img" "$efi"/* ::/
chmod -R a+rX "$tree"
