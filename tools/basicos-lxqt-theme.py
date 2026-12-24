#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Stage BasicOS LXQt default profiles to an isolated guest tree, never HOME."""
import argparse
import io
import re
from pathlib import Path
from PIL import Image, ImageDraw

parser=argparse.ArgumentParser(description=__doc__)
parser.add_argument("guest_tree",type=Path)
parser.add_argument("--single-panel",action="store_true",help="Restore original one-panel config if the compositor cannot position the dock")
args=parser.parse_args()
root=args.guest_tree.resolve(strict=True)
assets=Path(__file__).resolve().parents[1]/"assets"
if root==Path("/") or not (root/"boot/orux.id").is_file() or not (root/"usr/bin/lxqt-panel").is_file():
    raise SystemExit("Expected isolated BasicOS LXQt image tree")
def path(rel):
    p=root/rel
    if p.is_symlink() or not p.resolve().is_relative_to(root):
        raise ValueError("Unsafe guest path: "+rel)
    return p
def write(rel,data):
    p=path(rel)
    p.parent.mkdir(parents=True,exist_ok=True)
    p.write_bytes(data.encode("utf-8") if isinstance(data,str) else data)
def icon(kind):
    im=Image.new("RGBA",(96,96));d=ImageDraw.Draw(im)
    light="#f5f4f1";dark="#252628"
    d.rounded_rectangle((7,7,89,89),radius=18,fill=light,outline="#d2d3d3",width=2)
    if kind=="files":
        d.rounded_rectangle((21,26,48,45),radius=5,fill=dark)
        d.rounded_rectangle((19,36,77,69),radius=6,fill=dark)
        d.line((28,58,68,58),fill="#a9aaac",width=3)
    elif kind=="terminal":
        d.rounded_rectangle((20,24,76,72),radius=7,fill=dark)
        d.line([(30,39),(39,47),(30,55)],fill=light,width=4,joint="curve")
        d.line((44,56,64,56),fill=light,width=4)
    elif kind=="settings":
        for y,x in [(30,37),(48,61),(66,45)]:
            d.line((23,y,73,y),fill=dark,width=4)
            d.ellipse((x-6,y-6,x+6,y+6),fill=light,outline=dark,width=4)
    else:
        d.rounded_rectangle((26,22,39,74),radius=5,fill=dark)
        d.rounded_rectangle((34,22,67,46),radius=11,fill=dark)
        d.rounded_rectangle((34,43,72,74),radius=14,fill=dark)
        d.rounded_rectangle((39,29,57,39),radius=4,fill=light)
        d.rounded_rectangle((39,51,62,65),radius=5,fill=light)
    out=io.BytesIO()
    im.resize((48,48),Image.Resampling.LANCZOS).save(out,format="PNG")
    return out.getvalue()
prefix="usr/share/icons/BasicOS/48x48/apps/"
for kind in ("files","terminal","settings"):
    write(prefix+"basicos-"+kind+".png",icon(kind))
write("usr/share/icons/BasicOS/index.theme","[Icon Theme]\nName=BasicOS\nInherits=Adwaita,hicolor\nDirectories=48x48/apps\n\n[48x48/apps]\nSize=48\nContext=Applications\nType=Fixed\n")
for name,kind in [("basicos-files.desktop","files"),("qterminal.desktop","terminal"),("lxqt-config.desktop","settings")]:
    rel="usr/share/applications/"+name
    p=path(rel)
    if not p.is_file():
        print("Missing launcher:",rel)
        continue
    content=p.read_text(encoding="utf-8")
    replacement="Icon=/"+prefix+"basicos-"+kind+".png"
    if re.search(r"(?m)^Icon=.*$",content):
        content=re.sub(r"(?m)^Icon=.*$",replacement,content,count=1)
    else:
        content=content.replace("[Desktop Entry]","[Desktop Entry]\n"+replacement,1)
    write(rel,content)
panel=assets/("lxqt-panel-single.conf" if args.single_panel else "lxqt-panel.conf")
for rel in ("usr/share/lxqt/panel.conf","etc/xdg/lxqt/panel.conf"):
    write(rel,panel.read_bytes())
def set_general(content,key,value):
    section=re.search(r"(?m)^\[General\][ \t]*$",content)
    if not section:return "[General]\n"+key+"="+value+"\n\n"+content
    end=re.search(r"(?m)^\[.+\][ \t]*$",content[section.end():])
    stop=section.end()+end.start() if end else len(content)
    block=content[section.end():stop]
    pattern=r"(?m)^"+re.escape(key)+r"=.*$"
    block=re.sub(pattern,key+"="+value,block,count=1) if re.search(pattern,block) else "\n"+key+"="+value+block
    return content[:section.end()]+block+content[stop:]
base=path("usr/share/lxqt/lxqt.conf")
content=base.read_text(encoding="utf-8") if base.is_file() else "[General]\n\n[Qt]\nstyle=Fusion\n"
for key,val in [("theme","BasicOS"),("icon_theme","BasicOS"),("palette_override","false")]:
    content=set_general(content,key,val)
for rel in ("usr/share/lxqt/lxqt.conf","etc/xdg/lxqt/lxqt.conf"):
    write(rel,content)
if path("usr/share/icons/Adwaita/cursors/left_ptr").is_file():
    write("usr/share/icons/default/index.theme","[Icon Theme]\nName=Default\nInherits=Adwaita\n")
else:
    print("Adwaita cursor files missing: stage signed adwaita-icon-theme package")
for src in sorted((assets/"lxqt-theme").glob("*.qss")):
    write("usr/share/lxqt/themes/BasicOS/"+src.name,src.read_bytes())
write("usr/share/lxqt/themes/BasicOS/mainmenu.png",icon("menu"))
print("BasicOS theme, icons and real LXQt default panel profile staged")
