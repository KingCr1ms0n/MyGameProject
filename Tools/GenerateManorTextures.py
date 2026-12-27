"""Generate deterministic, high-contrast PBR textures for the real glTF manor asset.

Pure standard library PNG writer (no Pillow dependency). Run from the project
root: python Tools/GenerateManorTextures.py

Textures are multiplicative detail maps over the glTF baseColorFactor, so their
mean stays near 0.80-0.88 while local contrast (mortar, tile seams, wood grain,
window mullions) is strong enough to read clearly at manor scale.
"""

from __future__ import annotations

import math
import os
import struct
import zlib

SIZE = 256


def hash2(x: int, y: int, seed: int) -> float:
    n = (x * 374761393 + y * 668265263 + seed * 2246822519) & 0xFFFFFFFF
    n = ((n ^ (n >> 13)) * 1274126177) & 0xFFFFFFFF
    return ((n ^ (n >> 16)) & 0xFFFFFF) / float(0xFFFFFF)


def clamp(v: float) -> int:
    return max(0, min(255, int(round(v))))


def stone(x: int, y: int) -> tuple[float, float, float, float]:
    brick_h, brick_w = 32, 48
    row = y // brick_h
    offset = (row % 2) * (brick_w // 2)
    bx = (x + offset) % brick_w
    by = y % brick_h
    mortar = bx < 3 or by < 3
    grain = (hash2(x // 2, y // 2, 11) - 0.5) * 0.12
    grain += (hash2(x, y, 17) - 0.5) * 0.06
    cell_x = (x + offset) // brick_w
    tone = 0.74 + hash2(cell_x, row, 23) * 0.36
    warm = (hash2(cell_x, row, 29) - 0.5) * 0.06
    # Chamfered edges give visible block relief even without normal maps.
    bevel = 0.0
    if not mortar:
        edge = min(bx - 3, brick_w - 1 - bx, by - 3, brick_h - 1 - by)
        bevel = -0.14 if edge < 2 else (0.06 if edge < 4 else 0.0)
    if mortar:
        m = 0.34 + (hash2(x, y, 13) - 0.5) * 0.06
        return m * 1.02, m, m * 0.94, 0.95
    v = (0.94 + grain + bevel) * tone
    return v * (1.01 + warm), v * (0.99 + warm * 0.4), v * (0.95 - warm), 0.78


def roof(x: int, y: int) -> tuple[float, float, float, float]:
    tile_w, tile_h = 24, 20
    row = y // tile_h
    tx = (x + (row % 2) * (tile_w // 2)) % tile_w
    ty = y % tile_h
    seam = tx < 3 or ty < 3
    grain = (hash2(x, y, 31) - 0.5) * 0.08
    tile_x = (x + (row % 2) * (tile_w // 2)) // tile_w
    tone = 0.68 + hash2(tile_x, row, 37) * 0.42
    bevel = (ty / tile_h) * 0.18
    if seam:
        s = 0.24 + (hash2(x, y, 41) - 0.5) * 0.04
        return s * 0.96, s, s * 1.08, 0.92
    v = (0.88 + bevel + grain) * tone
    return v * 0.98, v * 1.00, v * 1.05, 0.72


def trim(x: int, y: int) -> tuple[float, float, float, float]:
    # Carved horizontal cornice moldings with pronounced light/shadow bands.
    phase = (y % 32) / 32.0
    molding = math.sin(phase * math.pi * 2.0) * 0.12
    groove = -0.24 if (y % 32) in (0, 1, 15, 16) else 0.0
    grain = (hash2(x // 3, y // 3, 41) - 0.5) * 0.08
    v = 0.94 + molding + groove + grain
    return v, v * 0.98, v * 0.94, 0.68


def wood(x: int, y: int) -> tuple[float, float, float, float]:
    plank_w = 32
    plank = x // plank_w
    seam = x % plank_w < 3
    grain = math.sin(y * 0.18 + hash2(plank, 0, 53) * 10.0) * 0.10
    grain += (hash2(x, y // 4, 59) - 0.5) * 0.10
    tone = 0.74 + hash2(plank, 1, 61) * 0.36
    if seam:
        return 0.28, 0.23, 0.19, 0.85
    v = (0.94 + grain) * tone
    return v * 1.02, v * 0.98, v * 0.93, 0.60


def glass(x: int, y: int) -> tuple[float, float, float, float]:
    pane_x = x % 64
    pane_y = y % 64
    mullion = pane_x < 5 or pane_y < 5
    bevel = 0.10 if (pane_x < 7 or pane_y < 7) else 0.0
    if mullion:
        return 0.26, 0.25, 0.24, 0.45
    # Sky gradient + diagonal specular streak across each windowpane.
    gradient = 0.62 + (1.0 - pane_y / 64.0) * 0.22
    streak = math.exp(-((pane_x - pane_y - 12) ** 2) / 180.0) * 0.28
    grain = (hash2(x // 4, y // 4, 71) - 0.5) * 0.06
    return gradient * 0.92 + streak + grain + bevel, \
           gradient * 0.98 + streak + grain + bevel, \
           gradient * 1.06 + streak + grain + bevel, 0.18


def lawn(x: int, y: int) -> tuple[float, float, float, float]:
    patch = 0.64 + hash2(x // 16, y // 16, 83) * 0.44
    blade = 0.80 + hash2(x, y, 89) * 0.30
    v = patch * blade
    return 0.80 * v, 0.95 * v, 0.72 * v, 0.90


def gravel(x: int, y: int) -> tuple[float, float, float, float]:
    pebble = hash2(x // 4, y // 4, 97)
    grain = hash2(x, y, 101)
    gap = pebble < 0.18
    v = 0.42 + pebble * 0.58 + grain * 0.12
    if gap:
        v *= 0.62
    return v * 1.01, v * 0.98, v * 0.94, 0.92


def foliage(x: int, y: int) -> tuple[float, float, float, float]:
    cluster = hash2(x // 8, y // 8, 107)
    leaf = hash2(x // 2, y // 2, 113)
    v = 0.55 + cluster * 0.42 + leaf * 0.24
    return 0.70 * v, 0.95 * v, 0.64 * v, 0.85


def lantern(x: int, y: int) -> tuple[float, float, float, float]:
    frame = x % 32 < 3 or y % 32 < 3
    glow = 0.86 + hash2(x // 8, y // 8, 127) * 0.14
    if frame:
        return 0.30 * glow, 0.22 * glow, 0.14 * glow, 0.35
    return 1.0 * glow, 0.74 * glow, 0.36 * glow, 0.35


def stone_normal(x: int, y: int) -> tuple[float, float, float, float]:
    bx = (x + ((y // 32) % 2) * 24) % 48
    by = y % 32
    dx = 0.85 if bx < 3 else (-0.85 if bx > 44 else 0.0)
    dy = 0.85 if by < 3 else (-0.85 if by > 28 else 0.0)
    dx += (hash2(x + 1, y, 131) - hash2(x - 1, y, 131)) * 0.18
    dy += (hash2(x, y + 1, 137) - hash2(x, y - 1, 137)) * 0.18
    nx, ny, nz = dx, dy, 1.0
    inv = 1.0 / math.sqrt(nx * nx + ny * ny + nz * nz)
    return (nx * inv * 0.5 + 0.5), (ny * inv * 0.5 + 0.5), (nz * inv * 0.5 + 0.5), 1.0


def roof_normal(x: int, y: int) -> tuple[float, float, float, float]:
    row = y // 20
    tx = (x + (row % 2) * 12) % 24
    ty = y % 20
    dx = 0.75 if tx < 3 else (-0.75 if tx > 20 else 0.0)
    dy = 0.75 if ty < 3 else ((20 - ty) / 20.0 * 0.45)
    nx, ny, nz = dx, dy, 1.0
    inv = 1.0 / math.sqrt(nx * nx + ny * ny + nz * nz)
    return (nx * inv * 0.5 + 0.5), (ny * inv * 0.5 + 0.5), (nz * inv * 0.5 + 0.5), 1.0


def roughness_map(x: int, y: int) -> tuple[float, float, float, float]:
    # glTF metallicRoughness: B = metallic, G = roughness.
    r = 0.58 + hash2(x // 4, y // 4, 149) * 0.28
    return 1.0, clamp(r) / 255.0, 0.0, 1.0


TEXTURES: dict[str, callable] = {
    "ManorStone_BaseColor": stone,
    "ManorRoof_BaseColor": roof,
    "ManorTrim_BaseColor": trim,
    "ManorWood_BaseColor": wood,
    "ManorGlass_BaseColor": glass,
    "ManorLawn_BaseColor": lawn,
    "ManorGravel_BaseColor": gravel,
    "ManorFoliage_BaseColor": foliage,
    "ManorLantern_BaseColor": lantern,
    "ManorStone_Normal": stone_normal,
    "ManorRoof_Normal": roof_normal,
    "ManorStone_MetallicRoughness": roughness_map,
}


def write_png(path: str, pixels: bytearray, width: int, height: int) -> None:
    def chunk(tag: bytes, data: bytes) -> bytes:
        return (
            struct.pack(">I", len(data))
            + tag
            + data
            + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF)
        )

    raw = bytearray()
    stride = width * 4
    for y in range(height):
        raw.append(0)
        raw.extend(pixels[y * stride : (y + 1) * stride])
    ihdr = struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0)
    png = (
        b"\x89PNG\r\n\x1a\n"
        + chunk(b"IHDR", ihdr)
        + chunk(b"IDAT", zlib.compress(bytes(raw), 9))
        + chunk(b"IEND", b"")
    )
    with open(path, "wb") as f:
        f.write(png)


def main() -> None:
    out_dir = os.path.join("Content", "Textures")
    os.makedirs(out_dir, exist_ok=True)
    for name, fn in TEXTURES.items():
        pixels = bytearray(SIZE * SIZE * 4)
        for y in range(SIZE):
            for x in range(SIZE):
                rgba = fn(x, y)
                i = (y * SIZE + x) * 4
                pixels[i + 0] = clamp(rgba[0] * 255.0)
                pixels[i + 1] = clamp(rgba[1] * 255.0)
                pixels[i + 2] = clamp(rgba[2] * 255.0)
                pixels[i + 3] = clamp(rgba[3] * 255.0)
        path = os.path.join(out_dir, name + ".png")
        write_png(path, pixels, SIZE, SIZE)
        print("wrote", path, os.path.getsize(path), "bytes")


if __name__ == "__main__":
    main()
