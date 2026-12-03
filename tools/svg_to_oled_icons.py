#!/usr/bin/env python3
"""Convert Bootstrap Icons SVG assets into Adafruit_GFX 1-bit bitmaps."""

from pathlib import Path
import re

import cairosvg
from PIL import Image
from io import BytesIO

ROOT = Path(__file__).resolve().parents[1]
ASSET_DIR = ROOT / "assets" / "icons"
OUTPUT = ROOT / "src" / "icons.h"
ICONS = {
    "ICON_CLOUD_SUN": ("cloud-sun-fill.svg", 20, 20),
    "ICON_THERMOMETER": ("thermometer-half.svg", 12, 16),
    "ICON_DROPLET": ("droplet-fill.svg", 12, 16),
    "ICON_PLAY": ("play-fill.svg", 14, 14),
    "ICON_PAUSE": ("pause-fill.svg", 14, 14),
    "ICON_GEAR": ("gear-fill.svg", 16, 16),
    "ICON_EYE": ("eye-fill.svg", 14, 14),
}


def bitmap(svg_path: Path, width: int, height: int) -> list[int]:
    svg = svg_path.read_bytes().replace(b"currentColor", b"#000000")
    png = cairosvg.svg2png(bytestring=svg, output_width=width, output_height=height)
    image = Image.open(BytesIO(png)).convert("RGBA")
    row_bytes = (width + 7) // 8
    data = [0] * (row_bytes * height)
    for y in range(height):
        for x in range(width):
            r, g, b, alpha = image.getpixel((x, y))
            if alpha > 127 and (r + g + b) < 384:
                data[y * row_bytes + x // 8] |= 0x80 >> (x % 8)
    return data


lines = ["#pragma once", "#include <Arduino.h>", ""]
for name, (filename, width, height) in ICONS.items():
    values = bitmap(ASSET_DIR / filename, width, height)
    encoded = ", ".join(f"0x{value:02X}" for value in values)
    lines.append(f"static const uint8_t {name}[] PROGMEM = {{{encoded}}};")
    lines.append(f"constexpr uint8_t {name}_WIDTH = {width};")
    lines.append(f"constexpr uint8_t {name}_HEIGHT = {height};")
    lines.append("")
OUTPUT.write_text("\n".join(lines))
print(f"Generated {OUTPUT.relative_to(ROOT)} ({len(ICONS)} SVG icons)")
