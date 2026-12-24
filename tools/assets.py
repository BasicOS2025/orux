#!/usr/bin/env python3
import array
import struct
import sys
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont, ImageOps

output = Path(sys.argv[1])
characters = set(map(chr, range(32, 127)))
for source in list(Path("src").glob("*.c")) + list(Path("src").glob("*.inc")) + [output / "keychars.txt"]:
    characters.update(ch for ch in source.read_text(encoding="utf-8") if 127 < ord(ch) < 65536)
ordered = sorted(characters)
(output / "glyphs.map").write_bytes(b"".join(struct.pack("<H", ord(ch)) for ch in ordered))
for name, path, size, width, height, baseline in (
    ("small", "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf", 13, 16, 17, 13),
    ("bold", "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf", 13, 16, 17, 13),
    ("mono", "/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf", 14, 9, 19, 14),
    ("title", "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf", 29, 34, 38, 31),
):
    font = ImageFont.truetype(path, size)
    with (output / (name + ".glyph")).open("wb") as f:
        for char in ordered:
            glyph = Image.new("L", (width, height))
            advance = width if name == "mono" else max(1, round(font.getlength(char)))
            ImageDraw.Draw(glyph).text((0, baseline), char, font=font, fill=255, anchor="ls")
            f.write(bytes([advance]))
            f.write(glyph.tobytes())

# Native 1:1 antialiased wordmark with whole-string kerning, independent of LXQt fonts.
wordmark_font = next(p for p in (
    Path("/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf"),
    Path("/usr/share/fonts/truetype/liberation2/LiberationSans-Regular.ttf"),
    Path("/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf"),
) if p.is_file())
wordmark = Image.new("L", (300, 64))
wordmark_draw = ImageDraw.Draw(wordmark)
wordmark_face = ImageFont.truetype(str(wordmark_font), 42)
l, t, r, b = wordmark_draw.textbbox((0, 0), "BasicOS", font=wordmark_face)
wordmark_draw.text(((300-r+l)//2-l, (64-b+t)//2-t), "BasicOS", font=wordmark_face, fill=255)
(output / "wordmark.alpha").write_bytes(wordmark.tobytes())

source = Path("assets/coast.jpg")
if source.exists():
    image = ImageOps.fit(Image.open(source).convert("RGB"), (1024, 768), Image.Resampling.LANCZOS)
    pixels = array.array("H", ((r >> 3) << 11 | (g >> 2) << 5 | b >> 3 for r, g, b in (image.get_flattened_data() if hasattr(image, "get_flattened_data") else image.getdata())))
    if sys.byteorder != "little":
        pixels.byteswap()
    (output / "coast.rgb").write_bytes(pixels.tobytes())
else:
    (output / "coast.rgb").write_bytes(struct.pack("<H", 0))
