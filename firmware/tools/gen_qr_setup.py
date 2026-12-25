#!/usr/bin/env python3
"""Generate the 240x240 1bpp setup QR bitmap for Pomodoro.

Output file: firmware/assets/qr_setup.bin
  - 240 rows x 30 bytes (MSB first); bit 1 = white, bit 0 = black.
  - The QR modules are WHITE on a BLACK background (inverted QR).
  - The red POMODORO title and captions are drawn by the firmware with
    display_draw_text(); they are not part of this bitmap.
  - 5 px QR modules (version 3, ECC L), quiet zone 4 modules.
Also writes firmware/assets/qr_setup_preview.png for humans.
"""

from __future__ import annotations

import struct
import zlib
from pathlib import Path

import qrcode
from qrcode.constants import ERROR_CORRECT_L

FW = Path(__file__).resolve().parents[1]
ASSETS = FW / "assets"
W = H = 240
STRIDE = W // 8

PAYLOAD = "WIFI:T:WPA;S:Pomodoro-Setup;P:pomodoro;;"


def set_px(buf: bytearray, x: int, y: int, bit: int) -> None:
    if not (0 <= x < W and 0 <= y < H):
        return
    i = y * STRIDE + (x >> 3)
    mask = 0x80 >> (x & 7)
    if bit:
        buf[i] |= mask
    else:
        buf[i] &= (~mask) & 0xFF


def fill_rect(buf: bytearray, x0: int, y0: int, w: int, h: int, bit: int) -> None:
    for y in range(y0, y0 + h):
        for x in range(x0, x0 + w):
            set_px(buf, x, y, bit)


def make_preview(buf: bytearray) -> bytes:
    """Write a minimal 8-bit grayscale PNG."""
    raw = bytearray()
    for y in range(H):
        raw.append(0)  # filter: None
        for x in range(W):
            bit = (buf[y * STRIDE + (x >> 3)] >> (7 - (x & 7))) & 1
            raw.append(255 if bit else 0)

    def chunk(kind: bytes, data: bytes) -> bytes:
        return (struct.pack(">I", len(data)) + kind + data +
                struct.pack(">I", zlib.crc32(kind + data) & 0xFFFFFFFF))

    png = b"\x89PNG\r\n\x1a\n"
    png += chunk(b"IHDR", struct.pack(">IIBBBBB", W, H, 8, 0, 0, 0, 0))
    png += chunk(b"IDAT", zlib.compress(bytes(raw), 9))
    png += chunk(b"IEND", b"")
    return png


def main() -> None:
    # Black background, white QR modules (inverted QR; phones handle this).
    buf = bytearray([0x00]) * (STRIDE * H)

    qr = qrcode.QRCode(error_correction=ERROR_CORRECT_L, border=0)
    qr.add_data(PAYLOAD)
    qr.make(fit=True)
    matrix = qr.get_matrix()
    modules = len(matrix)
    border = 4
    scale = 5
    total_px = (modules + border * 2) * scale
    if total_px > W:
        raise SystemExit("QR does not fit")
    qx = (W - total_px) // 2
    qy = 22

    for r in range(modules):
        for c in range(modules):
            if matrix[r][c]:  # module -> white on the black background
                fill_rect(buf, qx + (border + c) * scale, qy + (border + r) * scale,
                          scale, scale, 1)

    ASSETS.mkdir(parents=True, exist_ok=True)
    (ASSETS / "qr_setup.bin").write_bytes(buf)
    (ASSETS / "qr_setup_preview.png").write_bytes(make_preview(buf))
    print(f"QR version {qr.version}, modules {modules}, scale {scale}, "
          f"QR area {total_px}px at ({qx},{qy}), payload {PAYLOAD!r}")
    print(f"wrote {ASSETS / 'qr_setup.bin'} ({len(buf)} bytes) and preview")


if __name__ == "__main__":
    main()
