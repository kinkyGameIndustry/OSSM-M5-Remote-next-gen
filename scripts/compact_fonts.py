"""Generate two single-character LVGL fonts from the installed LVGL bitmaps.

Keep the exact raster and metrics. The countdown only shows a digit and tile
labels only show an icon, so neither needs kerning or the full alphabet.
"""
from pathlib import Path
import re
import sys


def subset(lvgl, size, name, wanted):
    source = (lvgl / f"src/font/lv_font_montserrat_{size}.c").read_text()
    if ".bpp = 4," not in source or ".bitmap_format = 0," not in source:
        raise ValueError(f"Unexpected Montserrat {size} encoding")
    data = source.split("glyph_bitmap[] = {", 1)[1].split("};", 1)[0]
    codes = [int(x, 16) for x in re.findall(r"/\* U\+([0-9A-F]+) ", data)]
    bitmap = re.findall(r"0x[0-9a-fA-F]+", data)
    metrics = re.findall(r"\{\.bitmap_index = (\d+), ([^}]+)\}", source)[1:]
    if len(codes) != len(metrics):
        raise ValueError(f"Unexpected Montserrat {size} descriptor count")
    glyphs, pixels, offsets = ["{0}"], [], []
    for code, (start, rest) in zip(codes, metrics):
        if not wanted(code):
            continue
        w, h = map(int, re.search(r"\.box_w = (\d+), \.box_h = (\d+)", rest).groups())
        offsets.append(code)
        glyphs.append(f"{{.bitmap_index = {len(pixels)}, {rest}}}")
        pixels.extend(bitmap[int(start):int(start) + (w * h + 1) // 2])
    if not offsets or offsets != sorted(offsets):
        raise ValueError(f"Invalid {name} cmap")
    base = offsets[0]
    pixels = ",\n".join(",".join(pixels[i:i+16]) for i in range(0, len(pixels), 16))
    public = source.split(f"lv_font_montserrat_{size} = {{")[-1].split("};", 1)[0]
    public = public.split("#endif", 1)[1].replace("&font_dsc", f"&{name}_data")
    return f"""
static const uint8_t {name}_pixels[] = {{ {pixels} }};
static const lv_font_fmt_txt_glyph_dsc_t {name}_glyphs[] = {{ {', '.join(glyphs)} }};
static const uint16_t {name}_codes[] = {{ {', '.join(str(c-base) for c in offsets)} }};
static const lv_font_fmt_txt_cmap_t {name}_map = {{
    .range_start = {base}, .range_length = {offsets[-1]-base+1}, .glyph_id_start = 1,
    .unicode_list = {name}_codes, .list_length = {len(offsets)}, .type = LV_FONT_FMT_TXT_CMAP_SPARSE_TINY
}};
static const lv_font_fmt_txt_dsc_t {name}_data = {{
    .glyph_bitmap = {name}_pixels, .glyph_dsc = {name}_glyphs, .cmaps = &{name}_map,
    .cmap_num = 1, .bpp = 4
}};
const lv_font_t {name} = {{{public}}};
"""


def generate(lvgl, output):
    fonts = subset(lvgl, 48, "countdown_digits", lambda c: 48 <= c <= 57)
    fonts += subset(lvgl, 26, "tile_icons", lambda c: c >= 0xf000)
    output.mkdir(parents=True, exist_ok=True)
    path = output / "compact_fonts.inc"
    if not path.exists() or path.read_text() != fonts:
        path.write_text(fonts)


if __name__ == "__main__":
    generate(Path(sys.argv[1]), Path(sys.argv[2]))
else:
    Import("env", "projenv")
    output = Path(env.subst("$BUILD_DIR")) / "fonts"
    generate(Path(env.subst("$PROJECT_LIBDEPS_DIR/$PIOENV/lvgl")), output)
    projenv.Append(CPPPATH=[str(output)])
