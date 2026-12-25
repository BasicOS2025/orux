#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Stage BasicOS LXQt default profiles to an isolated guest tree, never HOME."""
import argparse
import io
import re
import xml.etree.ElementTree as ET
from pathlib import Path
from PIL import Image, ImageDraw

parser=argparse.ArgumentParser(description=__doc__)
parser.add_argument("guest_tree",type=Path)
parser.add_argument("--single-panel",action="store_true",help="Restore original one-panel config if the compositor cannot position the dock")
parser.add_argument("--allow-png-fallback",action="store_true",help="Explicit diagnostic fallback only; default requires genuine SVG Qt plugins")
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
    elif kind=="browser":
        d.ellipse((24,24,72,72),outline=dark,width=4)
        d.ellipse((37,24,59,72),outline=dark,width=4)
        d.line((26,40,70,40),fill=dark,width=4)
        d.line((26,56,70,56),fill=dark,width=4)
    else:
        im=Image.new("RGBA",(96,96));d=ImageDraw.Draw(im)
        for y in (26,48,70):
            for x in (26,48,70):d.ellipse((x-6,y-6,x+6,y+6),fill=light)
    out=io.BytesIO()
    im.resize((48,48),Image.Resampling.LANCZOS).save(out,format="PNG")
    return out.getvalue()
# Refuse to call PNG fallback a successful vector installation. The existing
# chrome-runtime builder stages every Qt6 plugin from signed extracted packages;
# when absent, obtain qt6-svg-plugins and libqt6svg6 from that same Debian suite.
def elf_present(rel):
    p=path(rel)
    if not p.is_file():return False
    with p.open("rb") as f:return f.read(4)==b"\x7fELF"
svg_plugins=("usr/lib/x86_64-linux-gnu/qt6/plugins/iconengines/libqsvgicon.so",
             "usr/lib/x86_64-linux-gnu/qt6/plugins/imageformats/libqsvg.so")
missing=[p for p in svg_plugins if not elf_present(p)]
if not any(elf_present(p) for p in ("lib/x86_64-linux-gnu/libQt6Svg.so.6","usr/lib/x86_64-linux-gnu/libQt6Svg.so.6")):
    missing.append("libQt6Svg.so.6")
svg_ready=not missing
if missing and not args.allow_png_fallback:
    raise SystemExit("SVG_PLUGIN_MISSING: "+", ".join(missing)+"; stage signed trixie qt6-svg-plugins + libqt6svg6 matching Qt6")
if missing:print("PNG_FALLBACK_EXPLICIT: "+", ".join(missing))
else:print("SVG_PLUGIN_FILES_PRESENT (actual Qt load still requires VM test)")
# Explicit font family; the native image may store DejaVu directly in /usr/share/fonts.
font_pairs=(
    ("Liberation Sans","liberation","LiberationSans-Regular.ttf","LiberationSans-Bold.ttf"),
    ("Liberation Sans","liberation2","LiberationSans-Regular.ttf","LiberationSans-Bold.ttf"),
    ("DejaVu Sans","dejavu","DejaVuSans.ttf","DejaVuSans-Bold.ttf"),
)
def ttf(rel):
    p=path(rel)
    if not p.is_file():return False
    with p.open("rb") as f:return f.read(4) in (b"\x00\x01\x00\x00",b"OTTO")
chosen=None
for family,directory,regular,bold in font_pairs:
    for font_root in ("usr/share/fonts/truetype/"+directory,"usr/share/fonts"):
        pair=(font_root+"/"+regular,font_root+"/"+bold)
        if all(ttf(p) for p in pair):
            chosen=(family,pair)
            break
    if chosen:break
if not chosen:
    raise SystemExit("BASICOS_FONT_MISSING: stage signed fonts-liberation or fonts-dejavu-core")
family,font_files=chosen
# QBasicFontDatabase fallback scans QT_QPA_FONTDIR; expose actual regular and
# bold TTFs at that directory, only if not already there. No host files read.
for rel in font_files:
    dest="usr/share/fonts/"+Path(rel).name
    if dest!=rel and not path(dest).is_file():write(dest,path(rel).read_bytes())
# QTerminal genuinely needs a fixed-pitch font. Qt's basic database scans
# the flat font directory, so a nested monospace font alone cannot guarantee
# discovery. Stage the exact signed-package regular and bold faces.
mono_pairs=(
    ("Liberation Mono","liberation","LiberationMono-Regular.ttf","LiberationMono-Bold.ttf"),
    ("Liberation Mono","liberation2","LiberationMono-Regular.ttf","LiberationMono-Bold.ttf"),
    ("DejaVu Sans Mono","dejavu","DejaVuSansMono.ttf","DejaVuSansMono-Bold.ttf"),
)
mono_chosen=None
for mono_family,directory,regular,bold in mono_pairs:
    for font_root in ("usr/share/fonts/truetype/"+directory,"usr/share/fonts"):
        pair=(font_root+"/"+regular,font_root+"/"+bold)
        if all(ttf(p) for p in pair):
            mono_chosen=(mono_family,pair)
            break
    if mono_chosen:break
if not mono_chosen:
    raise SystemExit("BASICOS_MONO_FONT_MISSING: stage signed fonts-liberation or fonts-dejavu-core")
mono_family,mono_files=mono_chosen
for rel in mono_files:
    dest="usr/share/fonts/"+Path(rel).name
    if dest!=rel and not path(dest).is_file():write(dest,path(rel).read_bytes())
# Use the image's system-wide QSettings default; the actual user's config
# in XDG_CONFIG_HOME still takes precedence and is not touched.
terminal_default="etc/xdg/qterminal.org/qterminal.ini"
if not path(terminal_default).is_file():
    write(terminal_default,"[General]\nfontFamily="+mono_family+"\nfontSize=11\n")
if not path("etc/fonts/fonts.conf").is_file():
    write("etc/fonts/fonts.conf",(assets/"fonts.conf").read_bytes())
else:
    # Older generated images have only the sans alias. Add the exact
    # monospace default without overwriting a pre-existing custom alias.
    config=path("etc/fonts/fonts.conf").read_text(encoding="utf-8")
    root_config=ET.fromstring(config)
    if not any(alias.findtext("family")=="monospace" for alias in root_config.findall("alias")):
        if root_config.tag!="fontconfig" or "</fontconfig>" not in config:
            raise ValueError("Unexpected fontconfig root")
        config=config.replace("</fontconfig>","  <alias><family>monospace</family><prefer><family>Liberation Mono</family><family>DejaVu Sans Mono</family></prefer></alias>\n</fontconfig>",1)
        write("etc/fonts/fonts.conf",config)
print("BASICOS_FONT="+family+" (regular and bold TTF installed)")
print("BASICOS_MONO_FONT="+mono_family+" (regular and bold TTF installed)")
print("FONTCONFIG_FILE=/etc/fonts/fonts.conf; QT_QPA_FONTDIR=/usr/share/fonts")
vector_prefix="usr/share/icons/BasicOS/scalable/apps/"
raster_prefix="usr/share/icons/BasicOS/48x48/apps/"
for kind in ("files","terminal","settings","browser"):
    source=assets/"lxqt-icons"/("basicos-"+kind+".svg")
    data=source.read_bytes()
    tree=ET.fromstring(data)
    if tree.tag!="{http://www.w3.org/2000/svg}svg" or tree.attrib.get("viewBox")!="0 0 48 48":
        raise ValueError("Invalid BasicOS SVG: "+source.name)
    write(vector_prefix+source.name,data)
    if not svg_ready:write(raster_prefix+"basicos-"+kind+".png",icon(kind))
directories="scalable/apps" if svg_ready else "scalable/apps,48x48/apps"
index="[Icon Theme]\nName=BasicOS\nInherits=Adwaita,hicolor\nDirectories="+directories+"\n\n[scalable/apps]\nSize=48\nMinSize=8\nMaxSize=256\nContext=Applications\nType=Scalable\n"
if not svg_ready:index+="\n[48x48/apps]\nSize=48\nContext=Applications\nType=Fixed\n"
write("usr/share/icons/BasicOS/index.theme",index)
# Keep the original official Chrome icon, as provided by the installed package.
chrome_icon="opt/google/chrome/product_logo_48.png"
if not path(chrome_icon).is_file():
    raise SystemExit("Original Chrome icon missing: "+chrome_icon)
for name,kind in [("basicos-files.desktop","files"),("qterminal.desktop","terminal"),("lxqt-config.desktop","settings"),("basicos-chrome.desktop","browser")]:
    rel="usr/share/applications/"+name
    p=path(rel)
    if not p.is_file():
        print("Missing launcher:",rel)
        continue
    content=p.read_text(encoding="utf-8")
    if kind=="browser":
        selected="/"+chrome_icon
    else:
        selected="/"+(vector_prefix if svg_ready else raster_prefix)+"basicos-"+kind+(".svg" if svg_ready else ".png")
    replacement="Icon="+selected
    if re.search(r"(?m)^Icon=.*$",content):
        content=re.sub(r"(?m)^Icon=.*$",replacement,content,count=1)
    else:
        content=content.replace("[Desktop Entry]","[Desktop Entry]\n"+replacement,1)
    write(rel,content)
panel=assets/("lxqt-panel-single.conf" if args.single_panel else "lxqt-panel.conf")
for rel in ("usr/share/lxqt/panel.conf","etc/xdg/lxqt/panel.conf"):
    write(rel,panel.read_bytes())
def set_section(content,section_name,key,value):
    section=re.search(r"(?m)^\["+re.escape(section_name)+r"\][ \t]*$",content)
    if not section:return content.rstrip()+"\n\n["+section_name+"]\n"+key+"="+value+"\n"
    end=re.search(r"(?m)^\[.+\][ \t]*$",content[section.end():])
    stop=section.end()+end.start() if end else len(content)
    block=content[section.end():stop]
    pattern=r"(?m)^"+re.escape(key)+r"=.*$"
    block=re.sub(pattern,key+"="+value,block,count=1) if re.search(pattern,block) else "\n"+key+"="+value+block
    return content[:section.end()]+block+content[stop:]
base=path("usr/share/lxqt/lxqt.conf")
content=base.read_text(encoding="utf-8") if base.is_file() else "[General]\n\n[Qt]\nstyle=Fusion\n"
for key,val in [("theme","BasicOS"),("icon_theme","BasicOS"),("palette_override","false")]:
    content=set_section(content,"General",key,val)
content=set_section(content,"Qt","font",'"'+family+',11,-1,5,50,0,0,0,0,0"')
for rel in ("usr/share/lxqt/lxqt.conf","etc/xdg/lxqt/lxqt.conf"):
    write(rel,content)
if path("usr/share/icons/Adwaita/cursors/left_ptr").is_file():
    write("usr/share/icons/default/index.theme","[Icon Theme]\nName=Default\nInherits=Adwaita\n")
else:
    print("Adwaita cursor files missing: stage signed adwaita-icon-theme package")
for src in sorted((assets/"lxqt-theme").glob("*.qss")):
    css=src.read_text(encoding="utf-8").replace("@BASICOS_FONT@",family)
    if not svg_ready:css=css.replace("url(mainmenu.svg)","url(mainmenu.png)")
    write("usr/share/lxqt/themes/BasicOS/"+src.name,css)
write("usr/share/lxqt/themes/BasicOS/mainmenu.svg",(assets/"lxqt-icons/mainmenu.svg").read_bytes())
if not svg_ready:write("usr/share/lxqt/themes/BasicOS/mainmenu.png",icon("menu"))
print("BasicOS real LXQt "+("SVG" if svg_ready else "PNG diagnostic fallback")+" theme staged")
