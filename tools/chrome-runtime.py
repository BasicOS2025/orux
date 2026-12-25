#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Stage real Linux userland ABI files into an Orux exFAT image tree.

Inputs must be extracted, trusted Debian packages. This does not run any
maintainer scripts, install a kernel or change the host's root filesystem.
"""
import argparse
import os
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

def stage_lxqt_shell(source, target, resolve_guest, safe_copy):
    """Stage the real default shell from trusted extracted busybox-static.
    Preserve a real ELF shell already installed in the guest. Do not source
    anything from the host's /bin or use a fake shell stub.
    """
    def x86_64_elf(path):
        if not path.is_file() or path.is_symlink():
            return False
        with path.open("rb") as f:
            h=f.read(20)
        return len(h)==20 and h[:6]==b"\x7fELF\x02\x01" and h[18:20]==b"\x3e\x00" and h[16:18] in (b"\x02\x00",b"\x03\x00")
    shell=target/"bin/sh"
    if shell.exists() or shell.is_symlink():
        if not shell.parent.resolve().is_relative_to(target) or not x86_64_elf(shell):
            raise ValueError("Existing guest /bin/sh is not a safe x86_64 ELF.")
        return
    for relative in ("usr/bin/busybox","bin/busybox"):
        candidate=source/relative
        if candidate.is_file():
            binary=resolve_guest(candidate)
            if not x86_64_elf(binary):
                continue
            headers=subprocess.check_output(["readelf","-l",str(binary)],text=True)
            if any(line.split()[:1]==["INTERP"] for line in headers.splitlines()):
                continue
            safe_copy(binary,Path("usr/bin/busybox"))
            safe_copy(binary,Path("bin/sh"))
            print("BASICOS_SHELL: trusted extracted BusyBox static ELF staged")
            return
    raise SystemExit("LXQt requires trusted Debian busybox-static extracted into deps_root (or an existing real guest /bin/sh).")

def stage_glibc_locales(source, target, resolve_guest, safe_copy):
    """Generate guest locale directories using the matching guest glibc.
    No host locale archive or Debian maintainer script is used.
    """
    locales = (("C", "C.utf8"), ("en_US", "en_US.utf8"), ("tr_TR", "tr_TR.utf8"))
    categories = ("LC_CTYPE","LC_COLLATE","LC_TIME","LC_MESSAGES/SYS_LC_MESSAGES",
                  "LC_MONETARY","LC_NUMERIC","LC_ADDRESS","LC_IDENTIFICATION",
                  "LC_MEASUREMENT","LC_NAME","LC_PAPER","LC_TELEPHONE")
    def complete(path):
        return all((path/c).is_file() for c in categories)
    if all(complete(target/"usr/lib/locale"/name) for _, name in locales):
        return
    binary = source/"usr/bin/localedef"
    data = source/"usr/share/i18n"
    if not binary.is_file() or not (data/"locales/C").is_file():
        print("BASICOS_LOCALE: extracted matching Debian locales and libc-bin required for UTF-8; C fallback retained", file=sys.stderr)
        return
    # Resolve paths within the trusted extracted root. Do not execute a host
    # localedef or load the host's glibc into a guest locale build.
    binary = resolve_guest(binary)
    data = data.resolve(strict=True)
    if not data.is_relative_to(source):
        raise ValueError("locale data escapes extracted root")
    loader = target/"lib64/ld-linux-x86-64.so.2"
    libs = target/"lib/x86_64-linux-gnu"
    if not loader.is_file() or not (libs/"libc.so.6").is_file() or not loader.resolve().is_relative_to(target) or not libs.resolve().is_relative_to(target):
        raise ValueError("matching staged guest glibc is required")
    env = {"PATH": os.defpath, "LANG":"C", "LC_ALL":"C", "I18NPATH":str(data)}
    with tempfile.TemporaryDirectory(prefix="basicos-locales-") as temp:
        root = Path(temp)
        for language, name in locales:
            out = root/name
            subprocess.run([str(loader), "--library-path", str(libs), str(binary),
                            "--no-archive", "-i", language, "-f", "UTF-8", str(out)],
                           env=env, check=True, timeout=60)
            if not complete(out):
                raise ValueError(f"locale data missing: {name}")
        # Generate all first; install only actual compiled categories.
        for _, name in locales:
            out = root/name
            for f in out.rglob("*"):
                if f.is_file() and not f.is_symlink():
                    safe_copy(f, Path("usr/lib/locale")/name/f.relative_to(out))
        print("BASICOS_LOCALE: guest C.UTF-8, en_US.UTF-8, tr_TR.UTF-8 staged")

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("deps_root", type=Path, help="Directory containing extracted Debian dependency packages")
    parser.add_argument("chrome_root", type=Path, help="Extracted official Chrome opt/google/chrome directory")
    parser.add_argument("guest_tree", type=Path, help="Existing isolated Orux image tree")
    parser.add_argument("--locale", action="append", default=["en-US", "tr"])
    parser.add_argument("--lxqt", action=argparse.BooleanOptionalAction, default=True, help="Stage real LXQt as the default desktop; --no-lxqt for isolated compatibility diagnostics")
    a = parser.parse_args()
    source = a.deps_root.resolve(strict=True)
    chrome = a.chrome_root.resolve(strict=True)
    target = a.guest_tree.resolve(strict=True)
    if any(p == Path("/") for p in (source, chrome, target)) or any(p.is_relative_to(target) or target.is_relative_to(p) for p in (source, chrome)):
        raise SystemExit("Use three distinct staging directories, never the host root.")
    if not (chrome/"chrome").is_file() or not (target/"boot/orux.id").is_file():
        raise SystemExit("Chrome binary or native Orux boot tree missing.")
    def resolve_guest(p):
        # Resolve absolute links in the extracted guest root, never the host.
        for _ in range(32):
            if not p.is_symlink():
                p = p.resolve(strict=True)
                if not p.is_relative_to(source):
                    raise ValueError("link escapes extracted dependency root")
                return p
            link = Path(os.readlink(p))
            p = source/str(link).lstrip("/") if link.is_absolute() else p.parent/link
        raise ValueError("symlink cycle")
    def safe_copy(source_file, relative):
        dest = target/relative
        dest.parent.mkdir(parents=True, exist_ok=True)
        if not dest.parent.resolve().is_relative_to(target) or dest.is_symlink():
            raise ValueError(f"unsafe destination: {relative}")
        shutil.copy2(source_file, dest)
    libdirs = [source/x for x in ("usr/lib/x86_64-linux-gnu", "lib/x86_64-linux-gnu", "usr/lib64", "lib64",
                                  "usr/lib/x86_64-linux-gnu/pulseaudio",
                                  "usr/lib/x86_64-linux-gnu/libproxy")]
    def lookup(name):
        for directory in libdirs:
            p = directory/name
            if p.exists() or p.is_symlink():
                try:
                    return resolve_guest(p)
                except (OSError, ValueError):
                    continue
        return None
    def needed(p):
        try:
            text = subprocess.check_output(["readelf", "-d", str(p)], stderr=subprocess.DEVNULL, text=True)
            return re.findall(r"NEEDED.*?\[(.*?)\]", text)
        except subprocess.CalledProcessError:
            return []
    queue = []
    for p in chrome.iterdir():
        if p.is_file() and (p.name in ("chrome", "chrome_crashpad_handler", "chrome-sandbox") or p.name.startswith("lib") and ".so" in p.name):
            queue.extend(needed(p))
    if a.lxqt:
        stage_lxqt_shell(source,target,resolve_guest,safe_copy)
        for name in ("lxqt-session","lxqt-panel","lxqt-config","lxqt-runner","lxqt-notificationd",
                     "lxqt-globalkeysd","lxqt-policykit-agent","lxqt-leave","pcmanfm-qt","qterminal",
                     "dbus-daemon","dbus-send","dbus-update-activation-environment"):
            path=source/"usr/bin"/name
            if path.is_file():
                real=resolve_guest(path)
                with real.open("rb") as f:
                    if f.read(4)!=b"\x7fELF":continue
                safe_copy(real, Path("usr/bin")/name); queue.extend(needed(real))
        # The panel loads separate backend and accessory ELF libraries at runtime.
        panel_plugins=source/"usr/lib/x86_64-linux-gnu/lxqt-panel"
        if panel_plugins.is_dir():
            for path in panel_plugins.rglob("*.so"):
                try: real=resolve_guest(path)
                except (OSError,ValueError):continue
                safe_copy(real,path.relative_to(source));queue.extend(needed(real))
    # Chrome's Qt5 and Qt6 shims both exist. Include the matching platform
    # plugins if available; Qt6 alone cannot be loaded by the Qt5 shim.
    for version in ("qt5","qt6"):
        if version=="qt6" and not a.lxqt:
            continue
        plugins=source/"usr/lib/x86_64-linux-gnu"/version/"plugins"
        if plugins.is_dir():
            for path in plugins.rglob("*.so"):
                try: real=resolve_guest(path)
                except (OSError,ValueError):continue
                safe_copy(real,path.relative_to(source));queue.extend(needed(real))
    if a.lxqt:
        # Installing the link-time interface alone is not enough: Qt needs
        # the separately packaged real Wayland layer-shell integration.
        layer_plugin=target/"usr/lib/x86_64-linux-gnu/qt6/plugins/wayland-shell-integration/liblayer-shell.so"
        if not layer_plugin.is_file() or layer_plugin.is_symlink():
            raise SystemExit("Real LXQt Wayland support requires the signed Debian layer-shell-qt package in deps_root.")
        with layer_plugin.open("rb") as f:
            if f.read(4)!=b"\x7fELF":
                raise SystemExit("Invalid LXQt layer-shell integration ELF.")
    manifest = Path(__file__).resolve().parents[1]/"assets/chrome-dependencies.tsv"
    for line in manifest.read_text().splitlines():
        if not line or line.startswith("#"):
            continue
        _,_,spec = line.split("\t")
        if "/" not in spec:
            for name in spec.split("|"):
                if lookup(name):
                    queue.append(name)
                    break
    queue.extend(["libnss_files.so.2","libnss_dns.so.2","libsoftokn3.so","libfreeblpriv3.so","libnssckbi.so","libnsssysinit.so","libudev.so.1","libvulkan.so.1"])
    seen, missing = set(), set()
    while queue:
        name = queue.pop()
        if name in seen:
            continue
        seen.add(name)
        file = lookup(name)
        if file is None:
            if not (chrome/name).is_file():
                missing.add(name)
            continue
        safe_copy(file, Path("lib/x86_64-linux-gnu")/name)
        queue.extend(needed(file))
    # NSS modules may reside in a private directory and be opened dynamically.
    nss = source/"usr/lib/x86_64-linux-gnu"
    if nss.is_dir():
        for name in ("libnsssysinit.so","libfreeblpriv3.so","libsoftokn3.so","libnssckbi.so"):
            for p in nss.rglob(name):
                try:
                    real = resolve_guest(p)
                except (OSError, ValueError):
                    continue
                safe_copy(real, Path("lib/x86_64-linux-gnu")/name)
                if p.parent.name == "nss":
                    safe_copy(real, Path("usr/lib/x86_64-linux-gnu/nss")/name)
                missing.discard(name)
                break
    loader = lookup("ld-linux-x86-64.so.2")
    if loader is None:
        raise SystemExit("Real glibc ELF interpreter missing.")
    safe_copy(loader, Path("lib64/ld-linux-x86-64.so.2"))
    runtime_assets=("usr/bin/dpkg","usr/bin/wget","usr/bin/xdg-open","usr/share/fonts",
                    "usr/share/glib-2.0/schemas","usr/share/X11/xkb","usr/share/mime","usr/share/ca-certificates",
                    "usr/lib/locale/C.utf8","usr/lib/locale/en_US.utf8","usr/lib/locale/tr_TR.utf8")
    if a.lxqt:
        runtime_assets+=("usr/share/lxqt","etc/xdg/lxqt","usr/share/applications",
                         "usr/share/desktop-directories","usr/share/dbus-1","etc/dbus-1","usr/share/icons","usr/share/themes",
                         "etc/xdg/autostart","etc/xdg/menus","usr/share/pcmanfm-qt")
    for rel in runtime_assets:
        path = source/rel
        paths = [path] if path.is_file() else path.rglob("*")
        for p in paths:
            if not p.is_file() or not p.name.isascii() or len(p.name) > 63:
                continue
            try:
                resolved = resolve_guest(p)
            except (OSError, ValueError):
                continue
            safe_copy(resolved, p.relative_to(source))
    if a.lxqt:
        stage_glibc_locales(source,target,resolve_guest,safe_copy)
        assets=Path(__file__).resolve().parents[1]/"assets"
        profile=assets/"lxqt-panel.conf"
        safe_copy(assets/"coast.jpg",Path("usr/share/backgrounds/basicos/coast.jpg"))
        pcmanfm=target/"usr/share/pcmanfm-qt/lxqt/settings.conf"
        if pcmanfm.is_file():
            if pcmanfm.is_symlink() or not pcmanfm.resolve().is_relative_to(target):
                raise ValueError("unsafe PCManFM configuration destination")
            content=pcmanfm.read_text()
            content=re.sub(r"(?m)^Wallpaper=.*$", "Wallpaper=/usr/share/backgrounds/basicos/coast.jpg", content)
            content=re.sub(r"(?m)^WallpaperMode=.*$", "WallpaperMode=zoom", content)
            pcmanfm.write_text(content)
            safe_copy(pcmanfm,Path("etc/xdg/pcmanfm-qt/lxqt/settings.conf"))
        desktop=target/"etc/xdg/autostart/lxqt-desktop.desktop"
        if desktop.is_file():
            if desktop.is_symlink() or not desktop.resolve().is_relative_to(target):
                raise ValueError("unsafe LXQt desktop entry destination")
            entry=desktop.read_text()
            entry=re.sub(r"(?m)^Exec=pcmanfm-qt --desktop --profile=lxqt$", "Exec=pcmanfm-qt --desktop --profile=lxqt --set-wallpaper=/usr/share/backgrounds/basicos/coast.jpg --wallpaper-mode=zoom",entry)
            desktop.write_text(entry)
        safe_copy(profile,Path("usr/share/lxqt/panel.conf"))
        safe_copy(profile,Path("etc/xdg/lxqt/panel.conf"))
        # Install the genuine session supervisor as the boot desktop. The
        # independent native kernel checks this exact installed profile.
        supervisor=Path(__file__).resolve().parent/"lxqt-session-supervisor.S"
        with tempfile.TemporaryDirectory() as tmp:
            binary=Path(tmp)/"basicos-lxqt-session"
            subprocess.run(["gcc","-nostdlib","-static","-no-pie",str(supervisor),str(supervisor.with_name("lxqt-user-dirs.S")),"-o",str(binary)],check=True)
            safe_copy(binary,Path("usr/bin/basicos-lxqt-session"))
        for required in ("usr/bin/lxqt-session","usr/bin/lxqt-panel","usr/bin/dbus-daemon"):
            if not (target/required).is_file():
                raise ValueError("Incomplete LXQt boot profile: "+required)
        safe_copy(assets/"basicos-default-desktop",Path("etc/basicos/default-desktop"))
        # Launch the real official ELF with the Qt5 paths and the genuine
        # native LXQt session bus, rather than inheriting Qt6 plugins.
        launcher=Path(__file__).resolve().parent/"lxqt-chrome-launch.S"
        with tempfile.TemporaryDirectory() as tmp:
            binary=Path(tmp)/"basicos-chrome-launch"
            subprocess.run(["gcc","-nostdlib","-static","-no-pie",str(launcher),"-o",str(binary)],check=True)
            safe_copy(binary,Path("usr/bin/basicos-chrome-launch"))
        safe_copy(assets/"basicos-chrome.desktop",Path("usr/share/applications/basicos-chrome.desktop"))
        safe_copy(assets/"basicos-files.desktop",Path("usr/share/applications/basicos-files.desktop"))
        default_lxqt=target/"usr/share/lxqt/lxqt.conf"
        if default_lxqt.is_file():
            if default_lxqt.is_symlink() or not default_lxqt.resolve().is_relative_to(target):
                raise ValueError("unsafe LXQt configuration destination")
            content=default_lxqt.read_text()
            content=re.sub(r"(?m)^theme=.*$","theme=dark",content)
            content=re.sub(r"(?m)^icon_theme=.*$","icon_theme=Adwaita",content)
            default_lxqt.write_text(content)
            xdg_lxqt=target/"etc/xdg/lxqt/lxqt.conf"
            xdg_lxqt.parent.mkdir(parents=True,exist_ok=True)
            xdg_lxqt.write_text(content)
    certs = sorted((target/"usr/share/ca-certificates").rglob("*.crt"))
    if certs:
        bundle = target/"etc/ssl/certs/ca-certificates.crt"
        bundle.parent.mkdir(parents=True, exist_ok=True)
        if not bundle.parent.resolve().is_relative_to(target) or bundle.is_symlink():
            raise ValueError("unsafe certificate destination")
        with bundle.open("wb") as out:
            for p in certs:
                out.write(p.read_bytes()+b"\n")
    for p in chrome.rglob("*"):
        if not p.is_file() or not p.name.isascii() or len(p.name) > 63:
            continue
        rel = p.relative_to(chrome)
        if rel.parts[0] == "locales" and p.name not in [loc+".pak" for loc in a.locale]:
            continue
        real = p.resolve()
        if real.is_relative_to(chrome):
            safe_copy(real, Path("opt/google/chrome")/rel)
    # The theme requires the original official Chrome icon. Stage it first.
    if a.lxqt:
        subprocess.run([sys.executable,str(Path(__file__).resolve().parent/'basicos-lxqt-theme.py'),str(target)],check=True)
    print("ELF ABI candidates staged:", len(seen)-len(missing))
    print("Unresolved (including optional Qt shims):", ", ".join(sorted(missing)) or "none")
    print("Run chrome-deps.py on this guest tree, then boot Orux and test Chrome.")

if __name__ == "__main__":
    main()

