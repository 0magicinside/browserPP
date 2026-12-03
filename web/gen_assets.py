#!/usr/bin/env python3
import os
import glob
from PIL import Image

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
IMAGES_DIR = os.path.join(ROOT, "images")
ASSETS_DIR = os.path.join(ROOT, "assets")
GEN_ICONS_DIR = os.path.join(os.path.dirname(__file__), "gen_icons")
GEN_ASSETS_DIR = os.path.join(os.path.dirname(__file__), "gen_assets")

os.makedirs(GEN_ICONS_DIR, exist_ok=True)
os.makedirs(GEN_ASSETS_DIR, exist_ok=True)

def png_to_icon_c(png_path):
    base = os.path.splitext(os.path.basename(png_path))[0]
    sym = "I_" + base
    im = Image.open(png_path).convert("RGBA")
    w, h = im.size
    # Store 1 bit per pixel, row-major, LSB-first within each byte (XBM style),
    # 1 = foreground pixel (black ink), 0 = transparent/background.
    row_bytes = (w + 7) // 8
    data = bytearray()
    for y in range(h):
        for bx in range(row_bytes):
            b = 0
            for bit in range(8):
                x = bx * 8 + bit
                if x < w:
                    r, g, bl, a = im.getpixel((x, y))
                    if a > 128 and ((r + g + bl) / 3.0) < 128.0:
                        b |= (1 << bit)
            data.append(b)
    return sym, w, h, bytes(data)

icons = []
for p in sorted(glob.glob(os.path.join(IMAGES_DIR, "*.png")), key=os.path.basename):
    icons.append(png_to_icon_c(p))

# Write icons_data.c with all bitmaps and descriptors
with open(os.path.join(GEN_ICONS_DIR, "icons_data.c"), "w") as f:
    f.write('#include <gui/canvas.h>\n\n')
    for sym, w, h, data in icons:
        f.write(f'static const uint8_t {sym}_frame_0[] = {{\n')
        for i in range(0, len(data), 16):
            chunk = data[i:i+16]
            f.write('    ' + ', '.join(f'0x{b:02X}' for b in chunk) + ',\n')
        f.write('};\n')
        f.write(f'static const uint8_t* const {sym}_frames[] = {{ {sym}_frame_0 }};\n')
        f.write(f'const Icon {sym} = {{\n')
        f.write(f'    .width = {w},\n')
        f.write(f'    .height = {h},\n')
        f.write(f'    .frame_count = 1,\n')
        f.write(f'    .frame_rate = 0,\n')
        f.write(f'    .frames = {sym}_frames,\n')
        f.write('};\n\n')

# Write matching icon header aliases used by the app & plugins
header_names = [
    "proto_pirate_icons.h",
    "pp_about_icons.h",
    "pp_bf_icons.h",
    "pp_config_icons.h",
    "pp_ra_icons.h",
    "pp_saved_icons.h",
    "pp_sd_icons.h",
]
for hname in header_names:
    with open(os.path.join(GEN_ICONS_DIR, hname), "w") as f:
        f.write('#pragma once\n#include <gui/canvas.h>\n\n')
        for sym, w, h, _ in icons:
            f.write(f'extern const Icon {sym};\n')

# Embed assets/ files into VFS table
asset_files = []
for dirpath, dirnames, filenames in os.walk(ASSETS_DIR):
    dirnames.sort()
    for fn in sorted(filenames):
        full = os.path.join(dirpath, fn)
        rel = os.path.relpath(full, ASSETS_DIR).replace("\\", "/")
        asset_files.append((f"/app/assets/{rel}", full))
asset_files.sort(key=lambda item: item[0])

with open(os.path.join(GEN_ASSETS_DIR, "embedded_assets.c"), "w") as f:
    f.write('#include <stdint.h>\n#include <stddef.h>\n\n')
    f.write('typedef struct {\n    const char* path;\n    const uint8_t* data;\n    size_t size;\n} EmbeddedAsset;\n\n')
    for idx, (vpath, full) in enumerate(asset_files):
        raw = open(full, "rb").read()
        f.write(f'// {vpath} ({len(raw)} bytes)\n')
        f.write(f'static const uint8_t asset_data_{idx}[] = {{\n')
        for i in range(0, len(raw), 16):
            chunk = raw[i:i+16]
            f.write('    ' + ', '.join(f'0x{b:02X}' for b in chunk) + ',\n')
        f.write('};\n\n')
    f.write('const EmbeddedAsset pp_embedded_assets[] = {\n')
    for idx, (vpath, full) in enumerate(asset_files):
        size = os.path.getsize(full)
        f.write(f'    {{ "{vpath}", asset_data_{idx}, {size} }},\n')
    f.write('};\n')
    f.write(f'const size_t pp_embedded_assets_count = {len(asset_files)};\n')

print(f"Generated {len(icons)} icons and {len(asset_files)} embedded assets.")
