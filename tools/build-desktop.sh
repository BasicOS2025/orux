#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# Build on a dedicated Debian 13 machine or disposable privileged build container.
set -eu
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
[ "$(id -u)" -eq 0 ] || { echo "Run in a dedicated Debian trixie build VM/container as root." >&2; exit 1; }
command -v lb >/dev/null || { echo "Install live-build first." >&2; exit 1; }
WORK="$ROOT/build/desktop-live"
[ ! -e "$WORK" ] || { echo "Existing build directory: $WORK. Move it aside or use lb clean inside it." >&2; exit 1; }
mkdir -p "$WORK"
cd "$WORK"
lb config --mode debian --distribution trixie --architectures amd64 \
    --archive-areas "main contrib non-free non-free-firmware" \
    --binary-images iso-hybrid --debian-installer none \
    --bootloaders "syslinux,grub-efi" --linux-flavours amd64 \
    --apt-recommends true --memtest none \
    --iso-application "Orux LXQt Wayland" --iso-volume "ORUX_DESKTOP" \
    --bootappend-live "boot=live components username=orux hostname=orux nox11autologin quiet console=tty0 console=ttyS0,115200n8"
mkdir -p config/package-lists config/includes.chroot config/hooks/live
cp "$ROOT/desktop/packages.list" config/package-lists/orux.list.chroot
cp -a "$ROOT/desktop/rootfs/." config/includes.chroot/
# Official Electron Linux x64 release, pinned to the published SHA256.
# Fetch before the chroot stage; never run npm postinstall scripts with root privileges.
electron_zip=$(awk '{print $2}' "$ROOT/desktop/electron.sha256")
case "$electron_zip" in electron-v*-linux-x64.zip) ;; *) exit 1;; esac
electron_version=${electron_zip#electron-}
electron_version=${electron_version%-linux-x64.zip}
curl --fail --location --retry 3 --output "$electron_zip" \
  "https://github.com/electron/electron/releases/download/$electron_version/$electron_zip"
sha256sum -c "$ROOT/desktop/electron.sha256"
mkdir -p config/includes.chroot/opt/orux/electron
unzip -q "$electron_zip" -d config/includes.chroot/opt/orux/electron
rm "$electron_zip"
test -x config/includes.chroot/opt/orux/electron/electron
# Ensure the live-config generated user is not root. Keep package sandbox enabled.
cat > config/hooks/live/0900-orux.hook.chroot <<'HOOK'
#!/bin/sh
set -eu
test -x /usr/local/bin/orux-wayland
test -x /usr/bin/lxqt-session
test -x /usr/bin/labwc
test -x /usr/bin/chromium
test -x /usr/lib/chromium/chrome-sandbox
test "$(stat -c %a /usr/lib/chromium/chrome-sandbox)" = 4755
test -x /opt/orux/electron/electron
chown -R root:root /opt/orux/electron
chmod 4755 /opt/orux/electron/chrome-sandbox
systemctl enable sddm.service NetworkManager.service orux-smoke-serial.service
HOOK
chmod +x config/hooks/live/0900-orux.hook.chroot
lb build
test -s live-image-amd64.hybrid.iso
cp live-image-amd64.hybrid.iso "$ROOT/build/Orux-Desktop.iso"
(cd "$ROOT/build" && sha256sum Orux-Desktop.iso > Orux-Desktop.iso.sha256)
