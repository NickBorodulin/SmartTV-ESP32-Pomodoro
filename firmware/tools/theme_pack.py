#!/usr/bin/env python3
"""Build a Pomodoro device-theme ZIP.

Input is a theme.json file that points at source images.  The builder opens
those images with Pillow, converts them to 24-bit uncompressed BMP files and
creates a ZIP with this layout:

    theme.json
    boot.bmp
    icons/clock.bmp
    icons/focus.bmp
    icons/mini.bmp
    icons/weather.bmp
    icons/settings.bmp

Only the "images" map in theme.json is rewritten; all other theme fields
(colors, font, id, name, ...) are copied unchanged.

Requires Pillow:  python -m pip install pillow
"""

from __future__ import annotations

import argparse
import copy
import json
import os
import re
import struct
import sys
import tempfile
import zipfile
from pathlib import Path

try:
    from PIL import Image, ImageOps
except ImportError as exc:  # pragma: no cover - depends on the user's PC
    raise SystemExit(
        "Pillow is required: python -m pip install pillow"
    ) from exc


BOOT_SIZE = (240, 240)
ICON_SIZE = (32, 32)
# 24-bit BMP has no alpha channel.  This colour is the transparency key in
# the icon slots; an opaque source pixel of this exact colour is rejected.
ICON_KEY = (255, 0, 255)
ICON_KEY_HEX = "#FF00FF"
ICON_ALPHA_CUTOFF = 128

# slot name -> (output path inside the ZIP, width, height, is_icon)
SLOTS = {
    "boot": ("boot.bmp", *BOOT_SIZE, False),
    "carousel.clock": ("icons/clock.bmp", *ICON_SIZE, True),
    "carousel.focus": ("icons/focus.bmp", *ICON_SIZE, True),
    "carousel.mini": ("icons/mini.bmp", *ICON_SIZE, True),
    "carousel.weather": ("icons/weather.bmp", *ICON_SIZE, True),
    "carousel.settings": ("icons/settings.bmp", *ICON_SIZE, True),
}

ID_RE = re.compile(r"[a-z0-9][a-z0-9_-]{0,23}\Z")


class BuildError(Exception):
    pass


def _resample(name: str):
    """Pillow 9 compatibility wrapper."""
    try:
        return getattr(Image.Resampling, name)
    except AttributeError:  # pragma: no cover
        return getattr(Image, name)


def validate_manifest(data: object) -> dict:
    if not isinstance(data, dict):
        raise BuildError("theme JSON must be a top-level object")

    fmt = data.get("format")
    if fmt != 1 or isinstance(fmt, bool):
        raise BuildError("theme.json: 'format' must be the number 1")

    theme_id = data.get("id")
    if not isinstance(theme_id, str) or not ID_RE.fullmatch(theme_id):
        raise BuildError(
            "theme.json: 'id' must be 1..24 lowercase Latin letters, digits, "
            "hyphen or underscore, and must not start with underscore"
        )

    name = data.get("name")
    if not isinstance(name, str) or not name.strip():
        raise BuildError("theme.json: 'name' must be a non-empty string")
    if len(name) > 39:
        raise BuildError("theme.json: 'name' must be at most 39 characters")

    images = data.get("images")
    if not isinstance(images, dict):
        raise BuildError("theme.json: 'images' must be an object")

    missing = [slot for slot in SLOTS if slot not in images]
    unknown = [slot for slot in images if slot not in SLOTS]
    if missing:
        raise BuildError("theme.json: missing image slots: " + ", ".join(missing))
    if unknown:
        raise BuildError("theme.json: unknown image slots: " + ", ".join(unknown))

    for slot, value in images.items():
        if not isinstance(value, str) or not value.strip():
            raise BuildError(f"theme.json: image path for {slot!r} is empty")

    return data


def _open_source(path: Path):
    if path.suffix.lower() == ".gif":
        raise BuildError(
            f"{path}: GIF is not supported; use a static PNG/JPEG/WebP/BMP image"
        )
    try:
        im = Image.open(path)
        im.load()
    except Exception as exc:
        raise BuildError(f"{path}: cannot read image: {exc}") from exc

    if (im.format or "").upper() == "GIF":
        im.close()
        raise BuildError(
            f"{path}: GIF is not supported; use a static PNG/JPEG/WebP/BMP image"
        )
    if getattr(im, "is_animated", False):
        im.close()
        raise BuildError(
            f"{path}: animated images are not supported; use a static image"
        )

    try:
        im = ImageOps.exif_transpose(im)
    except Exception:
        pass
    return im


def convert_boot(im, resize: bool) -> Image.Image:
    width, height = im.size
    if (width, height) != BOOT_SIZE and not resize:
        raise BuildError(
            f"boot image is {width}x{height}, expected 240x240 "
            "(run with --resize to scale it)"
        )

    # Full-screen image: no transparency.  If the source has an alpha
    # channel, composite it over black, then convert to 24-bit RGB.
    rgba = im.convert("RGBA")
    background = Image.new("RGBA", rgba.size, (0, 0, 0, 255))
    rgb = Image.alpha_composite(background, rgba).convert("RGB")
    if rgb.size != BOOT_SIZE:
        rgb = rgb.resize(BOOT_SIZE, _resample("LANCZOS"))
    return rgb


def convert_icon(im, path: Path, resize: bool) -> Image.Image:
    width, height = im.size
    if (width, height) != ICON_SIZE and not resize:
        raise BuildError(
            f"{path}: icon is {width}x{height}, expected 32x32 "
            "(run with --resize to scale it)"
        )

    has_alpha = im.mode in ("RGBA", "LA") or "transparency" in im.info
    rgba = im.convert("RGBA")
    if rgba.size != ICON_SIZE:
        rgba = rgba.resize(ICON_SIZE, _resample("NEAREST"))
        # Transparent pixels may carry arbitrary RGB after resizing.
        pixels = rgba.load()
        for y in range(ICON_SIZE[1]):
            for x in range(ICON_SIZE[0]):
                r, g, b, a = pixels[x, y]
                pixels[x, y] = (r, g, b, 255 if a >= ICON_ALPHA_CUTOFF else 0)

    rgb = Image.new("RGB", ICON_SIZE, ICON_KEY)
    src = rgba.load()
    dst = rgb.load()
    had_transparent = False
    for y in range(ICON_SIZE[1]):
        for x in range(ICON_SIZE[0]):
            r, g, b, a = src[x, y]
            if has_alpha and a < ICON_ALPHA_CUTOFF:
                had_transparent = True
                dst[x, y] = ICON_KEY
            else:
                if (r, g, b) == ICON_KEY:
                    raise BuildError(
                        f"{path}: opaque pixel uses transparency key "
                        f"{ICON_KEY_HEX}; change the icon or its colour"
                    )
                dst[x, y] = (r, g, b)

    if not had_transparent:
        print(
            f"warning: {path}: no transparent pixels; the icon will be opaque",
            file=sys.stderr,
        )
    return rgb


def _check_bmp(path: Path, width: int, height: int) -> None:
    data = path.read_bytes()[:54]
    if len(data) < 54 or data[:2] != b"BM":
        raise BuildError(f"internal error: {path} is not a BMP")
    dib_size = struct.unpack_from("<I", data, 14)[0]
    file_width, file_height = struct.unpack_from("<ii", data, 18)
    bits = struct.unpack_from("<H", data, 28)[0]
    compression = struct.unpack_from("<I", data, 30)[0]
    if (
        dib_size < 40
        or file_width != width
        or abs(file_height) != height
        or bits != 24
        or compression != 0
    ):
        raise BuildError(
            f"internal error: {path} is not a 24-bit uncompressed BMP"
        )


def _zip_info(name: str) -> zipfile.ZipInfo:
    # A fixed timestamp makes the archive reproducible.
    info = zipfile.ZipInfo(name, date_time=(1980, 1, 1, 0, 0, 0))
    # The ESP32 theme installer reads STORE entries directly; it has no
    # inflate library.  BMPs are already uncompressed, so this costs little.
    info.compress_type = zipfile.ZIP_STORED
    info.external_attr = 0o644 << 16
    return info


def build(manifest_path: Path, output_path: Path, resize: bool) -> Path:
    manifest_path = manifest_path.resolve()
    try:
        raw = json.loads(manifest_path.read_text(encoding="utf-8-sig"))
    except OSError as exc:
        raise BuildError(f"cannot read {manifest_path}: {exc}") from exc
    except json.JSONDecodeError as exc:
        raise BuildError(
            f"{manifest_path}: invalid JSON at line {exc.lineno}, "
            f"column {exc.colno}: {exc.msg}"
        ) from exc

    manifest = validate_manifest(raw)
    source_dir = manifest_path.parent
    out_images: dict[str, str] = {}
    converted: list[tuple[str, bytes]] = []

    with tempfile.TemporaryDirectory(prefix="pomodoro-theme-") as temp_dir:
        temp = Path(temp_dir)
        for slot, (archive_path, width, height, is_icon) in SLOTS.items():
            src_path = Path(manifest["images"][slot])
            if not src_path.is_absolute():
                src_path = source_dir / src_path
            src_path = src_path.resolve()
            if not src_path.is_file():
                raise BuildError(
                    f"theme.json: image for {slot!r} not found: {src_path}"
                )

            im = _open_source(src_path)
            try:
                rgb = (
                    convert_icon(im, src_path, resize)
                    if is_icon
                    else convert_boot(im, resize)
                )
            finally:
                im.close()

            tmp_bmp = temp / archive_path.replace("/", "_")
            rgb.save(tmp_bmp, format="BMP")
            _check_bmp(tmp_bmp, width, height)
            converted.append((archive_path, tmp_bmp.read_bytes()))
            out_images[slot] = archive_path

    result = copy.deepcopy(manifest)
    result["images"] = out_images
    manifest_bytes = (
        json.dumps(result, ensure_ascii=False, indent=2) + "\n"
    ).encode("utf-8")

    output_path = output_path.resolve()
    if output_path == manifest_path:
        raise BuildError("output ZIP must not overwrite the source JSON")
    output_path.parent.mkdir(parents=True, exist_ok=True)
    tmp_zip = output_path.with_name(output_path.name + ".tmp")
    try:
        with zipfile.ZipFile(tmp_zip, "w") as zf:
            zf.writestr(_zip_info("theme.json"), manifest_bytes)
            for archive_path, data in converted:
                zf.writestr(_zip_info(archive_path), data)
        os.replace(tmp_zip, output_path)
    finally:
        if tmp_zip.exists():
            tmp_zip.unlink()
    return output_path


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(
        description="Build a Pomodoro theme ZIP from theme.json and source images"
    )
    parser.add_argument("theme_json", type=Path, help="path to source theme.json")
    parser.add_argument(
        "-o",
        "--output",
        type=Path,
        help="output ZIP path (default: <id>.theme.zip next to theme.json)",
    )
    parser.add_argument(
        "--resize",
        action="store_true",
        help="scale wrongly-sized pictures: boot via Lanczos, icons via nearest neighbour",
    )
    args = parser.parse_args(argv)

    try:
        manifest_path = args.theme_json.resolve()
        try:
            data = json.loads(manifest_path.read_text(encoding="utf-8-sig"))
        except json.JSONDecodeError as exc:
            raise BuildError(
                f"{manifest_path}: invalid JSON at line {exc.lineno}, "
                f"column {exc.colno}: {exc.msg}"
            ) from exc
        theme_id = validate_manifest(data)["id"]
        output = args.output or (manifest_path.parent / f"{theme_id}.theme.zip")
        result = build(manifest_path, output, args.resize)
    except BuildError as exc:
        print(f"error: {exc}", file=sys.stderr)
        return 2
    except OSError as exc:
        print(f"error: {exc}", file=sys.stderr)
        return 2

    size = result.stat().st_size
    print(f"built {result} ({size} bytes)")
    print(f"  theme.json, boot.bmp, 5 carousel icons (BMP 24-bit, ZIP STORE)")
    print(f"  transparent icon key: {ICON_KEY_HEX}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
