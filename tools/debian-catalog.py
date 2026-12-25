#!/usr/bin/env python3
"""Generate BasicOS's pinned Debian amd64 catalog from a signed trixie release."""
import argparse, hashlib, lzma, pathlib, re, subprocess, tempfile, tarfile, io
import apt_pkg
apt_pkg.init()

parser = argparse.ArgumentParser()
parser.add_argument("release", type=pathlib.Path)
parser.add_argument("packages", type=pathlib.Path)
parser.add_argument("--keyring", type=pathlib.Path,
                    default=pathlib.Path("/usr/share/keyrings/debian-archive-keyring.gpg"))
parser.add_argument("--runtime-libc", type=pathlib.Path, required=True,
                    help="Verified Debian libc6 archive used by the native compatibility runtime")
args = parser.parse_args()
release, packages = args.release, args.packages
with tempfile.TemporaryDirectory() as d:
    verified = pathlib.Path(d) / "Release"
    subprocess.run(["gpgv", "--keyring", args.keyring.resolve(),
                    "--output", verified, release], check=True, stdout=subprocess.DEVNULL)
    metadata = verified.read_text()
if "Codename: trixie\n" not in metadata:
    raise SystemExit("Unexpected release")
digest = hashlib.sha256(packages.read_bytes()).hexdigest()
compressed = packages.name.endswith(".xz")
index_name = "Packages.xz" if compressed else "Packages"
sha_section = re.search(r"(?ms)^SHA256:\n(.*?)(?=^[A-Za-z][A-Za-z0-9-]*:|\Z)", metadata)
if not sha_section or not re.search(rf"^ {digest}\s+{packages.stat().st_size} main/binary-amd64/{re.escape(index_name)}$", sha_section.group(1), re.M):
    raise SystemExit("Index signature mismatch")
wanted = set("busybox-static coreutils tree hostname grep sed findutils diffutils gzip xz-utils tar bzip2 file less nano dash bash mawk gawk procps util-linux iputils-ping curl wget unzip zip time bc ed jq patch make git ripgrep sqlite3 dbus dbus-bin dbus-daemon dbus-session-bus-common lxqt-session lxqt-panel lxqt-config lxqt-runner lxqt-notificationd lxqt-globalkeys lxqt-policykit lxqt-qtplugin lxqt-themes pcmanfm-qt qterminal liblxqt2 libqt6core6t64 libqt6gui6 libqt6widgets6 libqt6dbus6 libqt6waylandclient6 qt6-wayland libglib2.0-0t64 libxkbcommon0 libxxhash0 xxhash libpcre2-8-0 liblz4-1 adwaita-icon-theme ca-certificates".split())
# Resolve against the verified, single-architecture snapshot. The generated
# graph records exact chosen package versions, not unverified host packages.
packages_by_name = {}
providers = {}
with (lzma.open(packages, "rt", encoding="utf-8") if compressed else packages.open(encoding="utf-8")) as f:
    fields = {}
    previous = None
    for line in f:
        if line == "\n":
            if fields.get("Package") and fields.get("Architecture") in ("amd64", "all"):
                name = fields["Package"]
                old = packages_by_name.get(name)
                if old is None or apt_pkg.version_compare(fields["Version"], old["Version"]) > 0:
                    packages_by_name[name] = fields
            fields = {}
            previous = None
        elif line.startswith(" ") and previous:
            fields[previous] += " " + line.strip()
        else:
            k, _, v = line.rstrip("\n").partition(": ")
            if k:
                fields[k] = v
                previous = k
for name, fields in packages_by_name.items():
    for group in apt_pkg.parse_depends(fields.get("Provides", "")):
        for virtual, v, op in group:
            providers.setdefault(virtual, []).append((name, v if op == "=" else ""))
def select(group):
    for dep, version, op in group:
        package = packages_by_name.get(dep)
        if package and (not version or apt_pkg.check_dep(package["Version"], op, version)):
            return dep
        for candidate, provided in sorted(providers.get(dep, []), key=lambda x: (x[0] not in wanted,x[0])):
            if not version or (provided and apt_pkg.check_dep(provided, op, version)):
                return candidate
    return None

resolved = {}
queue = sorted(wanted | {"libc6"})
while queue:
    name = queue.pop(0)
    if name in resolved:
        continue
    if name not in packages_by_name:
        raise SystemExit(f"Missing package {name}")
    fields = packages_by_name[name]
    pre, chosen, missing = [], [], []
    for field, target in (("Pre-Depends", pre), ("Depends", chosen)):
        for group in apt_pkg.parse_depends(fields.get(field, "")):
            dep = select(group)
            if dep is None:
                missing.append("|".join(f"{n} {op} {v}".strip() for n,v,op in group))
            elif dep not in target:
                target.append(dep)
                if dep not in resolved:
                    queue.append(dep)
    resolved[name] = (pre, chosen, missing)

libc = packages_by_name["libc6"]
raw = args.runtime_libc.read_bytes()
if len(raw) != int(libc["Size"]) or hashlib.sha256(raw).hexdigest() != libc["SHA256"]:
    raise SystemExit("Runtime libc archive is not the verified catalog version")
payload = subprocess.check_output(["dpkg-deb","--fsys-tarfile",str(args.runtime_libc)])
def quote(value):
    if not re.fullmatch(r"[a-zA-Z0-9_+./~:|<>=,() -]*", value):
        raise SystemExit(f"Unsafe generated field: {value}")
    return '"' + value + '"'
print("/* Generated by tools/debian-catalog.py from signed Debian trixie main amd64. */")
print("#ifdef ORUX_CATALOG_RUNTIME")
print("/* Actual native runtime ABI providers, not Debian installation receipts. */")
with tarfile.open(fileobj=io.BytesIO(payload)) as tar:
    for base, path in (("libc.so.6","/lib/x86_64-linux-gnu/libc.so.6"),
                       ("ld-linux-x86-64.so.2","/lib64/ld-linux-x86-64.so.2"),
                       ("libm.so.6","/lib/x86_64-linux-gnu/libm.so.6")):
        member = tar.extractfile("./usr/lib/x86_64-linux-gnu/"+base)
        if member is None: raise SystemExit(f"Missing runtime file {base}")
        data = member.read()
        print("{"+",".join((quote("libc6"),quote(libc["Version"]),quote(path),
                           str(len(data)),quote(hashlib.sha256(data).hexdigest())))+"},")
print("#else")
for name in sorted(resolved):
    fields = packages_by_name[name]
    filename = fields["Filename"]
    if not re.fullmatch(r"pool/main/[a-zA-Z0-9_+./~-]+\.deb", filename):
        raise SystemExit("Invalid path")
    sha = fields["SHA256"]
    if not re.fullmatch("[a-f0-9]{64}", sha): raise SystemExit("Invalid digest")
    pre, chosen, missing = resolved[name]
    print("{"+",".join((quote(name),quote(filename),str(int(fields["Size"])),quote(sha),
          quote(fields["Version"]),quote(",".join(pre)),quote(",".join(chosen)),quote(",".join(missing))))+"},")
print("#endif")
