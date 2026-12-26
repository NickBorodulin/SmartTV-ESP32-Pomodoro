#!/usr/bin/env python3
"""Regenerate the factory themes shipped in the firmware filesystem.

Writes editable source art/manifests under firmware/themes/ and the ready
ZIPs under firmware/assets/themes/.  Those ZIPs are embedded by
gen_bootstrap_assets.py and installed into /storage/themes on first boot.
"""

from __future__ import annotations

import json
import re
from pathlib import Path

from PIL import Image, ImageDraw, ImageFilter

import theme_pack

FW = Path(__file__).resolve().parents[1]
THEMES_SRC = FW / "themes"
THEMES_OUT = FW / "assets" / "themes"


def load_font6x8():
    text = (FW / "main" / "font6x8.h").read_text(encoding="utf-8")
    start = text.index("static const uint8_t FONT6X8[256][5] = {")
    block = text[start:text.index("};", start)]
    rows = []
    for line in block.splitlines():
        vals = [int(x, 16) for x in re.findall(r"0x([0-9A-Fa-f]{2})", line)]
        if len(vals) == 5:
            rows.append(vals)
    assert len(rows) == 256, len(rows)
    return rows


FONT6 = load_font6x8()


def draw_6x8(dst: Image.Image, x: int, y: int, text: str, scale: int, color):
    px = dst.load()
    for ch in text:
        code = ord(ch)
        if code >= 256:
            code = ord("?")
        glyph = FONT6[code]
        for col in range(5):
            bits = glyph[col]
            for row in range(8):
                if not (bits & (1 << row)):
                    continue
                for dy in range(scale):
                    for dx in range(scale):
                        xx, yy = x + col * scale + dx, y + row * scale + dy
                        if 0 <= xx < dst.width and 0 <= yy < dst.height:
                            px[xx, yy] = (*color, 255) if len(px[xx, yy]) == 4 else color
        x += 6 * scale


def centered_6x8(dst, y, text, scale, color):
    width = len(text) * 6 * scale - scale if text else 0
    draw_6x8(dst, (dst.width - width) // 2, y, text, scale, color)


def rgb565(r, g, b):
    return ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3)


def unpack565(c):
    r5, g6, b5 = (c >> 11) & 31, (c >> 5) & 63, c & 31
    return ((r5 << 3) | (r5 >> 2), (g6 << 2) | (g6 >> 4), (b5 << 3) | (b5 >> 2))


def mix565(a, b, n):
    if n <= 0:
        return a
    if n >= 16:
        return b
    ar, ag, ab = (a >> 11) & 31, (a >> 5) & 63, a & 31
    br, bg, bb = (b >> 11) & 31, (b >> 5) & 63, b & 31
    return ((ar + (br - ar) * n // 16) << 11) | ((ag + (bg - ag) * n // 16) << 5) | (ab + (bb - ab) * n // 16)


def win95_boot() -> Image.Image:
    top, bottom = rgb565(4, 20, 76), rgb565(0, 128, 164)
    im = Image.new("RGB", (240, 240))
    px = im.load()
    for y in range(240):
        rgb = unpack565(mix565(top, bottom, y * 16 // 240))
        for x in range(240):
            px[x, y] = rgb
    logo = Image.open(FW / "icons" / "win95" / "windows-logo.png").convert("RGBA")
    logo = logo.resize((120, 120), Image.Resampling.NEAREST)
    im = im.convert("RGBA")
    im.alpha_composite(logo, (60, 28))
    text_color = (236, 231, 220)
    centered_6x8(im, 166, "Windows 95", 2, text_color)
    centered_6x8(im, 204, "Pomodoro", 1, text_color)
    return im.convert("RGB")


def rr_gradient(size, top, bottom, radius):
    w = h = size
    grad = Image.new("RGB", (w, h))
    gp = grad.load()
    for y in range(h):
        f = y / max(1, h - 1)
        c = tuple(int(top[i] + (bottom[i] - top[i]) * f) for i in range(3))
        for x in range(w):
            gp[x, y] = c
    mask = Image.new("L", (w, h), 0)
    ImageDraw.Draw(mask).rounded_rectangle((0, 0, w - 1, h - 1), radius=radius, fill=255)
    im = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    im.paste(grad, (0, 0), mask)
    return im


def icon_base(top, bottom):
    # Supersampled then reduced: crisp enough at 32x32 with soft macOS-like edges.
    return rr_gradient(128, top, bottom, 29)


def draw_clock_icon():
    im = icon_base((10, 132, 255), (90, 200, 250))
    d = ImageDraw.Draw(im)
    d.ellipse((23, 23, 105, 105), outline=(255, 255, 255), width=8)
    d.line((64, 64, 64, 37), fill=(255, 255, 255), width=8)
    d.line((64, 64, 88, 73), fill=(255, 255, 255), width=8)
    d.ellipse((58, 58, 70, 70), fill=(255, 255, 255))
    return im.resize((32, 32), Image.Resampling.LANCZOS)


def draw_focus_icon():
    im = icon_base((255, 69, 58), (255, 149, 0))
    d = ImageDraw.Draw(im)
    d.rounded_rectangle((55, 20, 73, 32), radius=5, fill=(255, 255, 255))
    d.line((64, 28, 64, 40), fill=(255, 255, 255), width=7)
    d.ellipse((25, 37, 103, 115), outline=(255, 255, 255), width=8)
    d.line((64, 76, 64, 50), fill=(255, 255, 255), width=8)
    d.line((64, 76, 82, 86), fill=(255, 255, 255), width=8)
    d.ellipse((58, 70, 70, 82), fill=(255, 255, 255))
    return im.resize((32, 32), Image.Resampling.LANCZOS)


def draw_mini_icon():
    im = icon_base((94, 92, 230), (10, 132, 255))
    d = ImageDraw.Draw(im)
    for x, y, col in [(37, 37, (255, 255, 255)), (70, 37, (255, 214, 10)),
                      (37, 70, (255, 69, 58)), (70, 70, (48, 209, 88))]:
        d.rounded_rectangle((x, y, x + 23, y + 23), radius=6, fill=col)
    return im.resize((32, 32), Image.Resampling.LANCZOS)


def draw_weather_icon():
    im = icon_base((10, 132, 255), (100, 210, 255))
    d = ImageDraw.Draw(im)
    d.ellipse((47, 36, 89, 78), fill=(255, 214, 10))
    for cx, cy, r in [(43, 84, 19), (64, 74, 25), (88, 84, 18)]:
        d.ellipse((cx - r, cy - r, cx + r, cy + r), fill=(245, 245, 247))
    d.rounded_rectangle((37, 77, 99, 100), radius=11, fill=(245, 245, 247))
    return im.resize((32, 32), Image.Resampling.LANCZOS)


def draw_settings_icon():
    im = icon_base((174, 174, 178), (72, 72, 74))
    d = ImageDraw.Draw(im)
    for y, kx in [(40, 50), (64, 82), (88, 60)]:
        d.rounded_rectangle((30, y - 5, 99, y + 5), radius=5, fill=(245, 245, 247))
        d.ellipse((kx - 13, y - 13, kx + 13, y + 13), fill=(245, 245, 247))
    return im.resize((32, 32), Image.Resampling.LANCZOS)


def macos_boot() -> Image.Image:
    # Deep blue -> graphite wallpaper, with a glowing Finder-like face.
    w = h = 240
    im = Image.new("RGB", (w, h))
    px = im.load()
    for y in range(h):
        f = y / (h - 1)
        r = int(8 + (28 - 8) * f)
        g = int(38 + (28 - 38) * f)
        b = int(82 + (30 - 82) * f)
        for x in range(w):
            px[x, y] = (r, g, b)
    glow = Image.new("RGB", (w, h), (0, 0, 0))
    gd = ImageDraw.Draw(glow)
    gd.ellipse((34, -4, 206, 168), fill=(16, 89, 170))
    glow = glow.filter(ImageFilter.GaussianBlur(28))
    im = Image.blend(im, Image.blend(im, glow, 0.42), 0.55)

    # Rounded Finder-like face tile.
    tile = Image.new("RGBA", (128, 128), (0, 0, 0, 0))
    td = ImageDraw.Draw(tile)
    td.rounded_rectangle((6, 6, 121, 121), radius=29,
                         fill=(235, 244, 255, 255))
    # subtle blue lower half
    lower = Image.new("RGBA", (128, 128), (0, 0, 0, 0))
    ld = ImageDraw.Draw(lower)
    ld.rounded_rectangle((6, 6, 121, 121), radius=29, fill=(179, 220, 255, 255))
    mask = Image.new("L", (128, 128), 0)
    ImageDraw.Draw(mask).rectangle((0, 68, 128, 128), fill=255)
    lower.putalpha(Image.composite(lower.getchannel("A"), Image.new("L", (128, 128), 0), mask))
    tile = Image.alpha_composite(tile, lower)
    td = ImageDraw.Draw(tile)
    # Eyes and a friendly smile, styled like a generic personal-computer face.
    td.ellipse((37, 45, 49, 68), fill=(24, 45, 77, 255))
    td.ellipse((79, 45, 91, 68), fill=(24, 45, 77, 255))
    td.arc((35, 48, 93, 101), start=18, end=162, fill=(24, 45, 77, 255), width=8)
    # nose
    td.line((64, 68, 58, 81), fill=(24, 45, 77, 255), width=5)
    im = im.convert("RGBA")
    im.alpha_composite(tile.resize((126, 126), Image.Resampling.LANCZOS), (57, 28))
    text_color = (245, 245, 247)
    centered_6x8(im, 169, "macOS", 2, text_color)
    centered_6x8(im, 208, "Pomodoro", 1, (190, 190, 196))
    return im.convert("RGB")


WIN95_COLORS = {
    "bg": "#0b0f14", "text": "#ece7dc", "muted": "#7d8fa2",
    "accent": "#ff5a47", "card": "#131c27", "line": "#263442",
    "green": "#5ac889", "amber": "#ffb464", "cyan": "#00dcff",
    "magenta": "#ff2d9b", "pomo_bg": "#000000", "pomo_dim": "#1e1e22",
    "pomo_muted": "#7d7d87", "pomo_text": "#f2f2f2",
    "pomo_short": "#3ecf7a", "pomo_long": "#4f8dff",
    "wx_bg": "#06101c", "win95_teal": "#005454",
    "flip_bg": "#000000", "flip_card": "#16161a", "flip_text": "#f2f2f2",
    "flip_muted": "#7d7d87", "flip_short": "#3ecf7a",
    "flip_top": "#2e2e34", "flip_bottom": "#25252a", "flip_fg": "#f4f2ea",
}

MACOS_COLORS = {
    "bg": "#1c1c1e", "text": "#f5f5f7", "muted": "#98989d",
    "accent": "#0a84ff", "card": "#2c2c2e", "line": "#48484a",
    "green": "#30d158", "amber": "#ff9f0a", "cyan": "#64d2ff",
    "magenta": "#bf5af2", "pomo_bg": "#1c1c1e", "pomo_dim": "#3a3a3c",
    "pomo_muted": "#98989d", "pomo_text": "#f5f5f7",
    "pomo_short": "#30d158", "pomo_long": "#0a84ff",
    "wx_bg": "#0b1220", "win95_teal": "#0a84ff",
    "flip_bg": "#1c1c1e", "flip_card": "#2c2c2e", "flip_text": "#f5f5f7",
    "flip_muted": "#98989d", "flip_short": "#30d158",
    "flip_top": "#3a3a3c", "flip_bottom": "#2c2c2e", "flip_fg": "#f5f5f7",
}


def save_src(theme_id, name, colors, boot, icons):
    src = THEMES_SRC / theme_id
    art = src / "art"
    art.mkdir(parents=True, exist_ok=True)
    boot.save(art / "boot.png")
    for slot, im in icons.items():
        im.save(art / (slot + ".png"))
    manifest = {
        "format": 1,
        "id": theme_id,
        "name": name,
        "version": "1.0",
        "boot_ms": 5000,
        "colors": colors,
        "font": {"family": "pixel", "sizes": {
            "clock": 5, "date": 2, "title": 2, "label": 2, "value": 7, "hint": 1}},
        "images": {
            "boot": "art/boot.png",
            "carousel.clock": "art/clock.png",
            "carousel.focus": "art/focus.png",
            "carousel.mini": "art/mini.png",
            "carousel.weather": "art/weather.png",
            "carousel.settings": "art/settings.png",
        },
    }
    (src / "theme.json").write_text(json.dumps(manifest, ensure_ascii=False, indent=2) + "\n",
                                    encoding="utf-8", newline="\n")
    return src / "theme.json"


def build_theme(manifest_path, out_path):
    theme_pack.build(manifest_path, out_path, resize=False)
    print("built", out_path, out_path.stat().st_size)


def main():
    THEMES_OUT.mkdir(parents=True, exist_ok=True)
    # Windows 95 theme: original palette + original Win95 icon PNGs.
    w95 = THEMES_SRC / "win95"
    w95art = w95 / "art"
    w95art.mkdir(parents=True, exist_ok=True)
    for slot, name in [("clock", "time-date"), ("focus", "run"), ("mini", "programs"),
                       ("weather", "entire-network"), ("settings", "settings")]:
        im = Image.open(FW / "icons" / "win95" / (name + ".png")).convert("RGBA")
        # The weather icon has opaque #FF00FF pixels.  Move blue by one LSB
        # (same RGB565 colour) so they do not collide with the BMP key.
        ipx = im.load()
        for y in range(im.height):
            for x in range(im.width):
                r, g, b, a = ipx[x, y]
                if a >= 128 and (r, g, b) == (255, 0, 255):
                    ipx[x, y] = (255, 0, 254, a)
        im.save(w95art / (slot + ".png"))
    src = save_src("win95", "Windows 95", WIN95_COLORS, win95_boot(),
                   {})  # boot/icons PNGs already written above
    build_theme(src, THEMES_OUT / "win95.theme.zip")

    icons = {
        "clock": draw_clock_icon(), "focus": draw_focus_icon(),
        "mini": draw_mini_icon(), "weather": draw_weather_icon(),
        "settings": draw_settings_icon(),
    }
    src = save_src("macos", "macOS", MACOS_COLORS, macos_boot(), icons)
    build_theme(src, THEMES_OUT / "macos.theme.zip")


if __name__ == "__main__":
    main()
