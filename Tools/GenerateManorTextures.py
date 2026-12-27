"""Generate deterministic PBR textures for the real glTF manor asset.

Pure standard library PNG writer (no Pillow dependency). Run from the project
root: python Tools/GenerateManorTextures.py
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
    brick_h = 32
    row = y // brick_h
    offset = (row % 2) * 24
    bx = (x + offset) % 48
    by = y % brick_h
    mortar = bx < 2 or by < 2
    grain = hash2(x // 2, y // 2, 11) * 0.12 + hash2(x, y, 17) * 0.06
    tone = 0.90 + hash2((x + offset) // 48, row, 23) * 0.16
    if mortar:
        return 0.56 + grain * 0.3, 0.54 + grain * 0.3, 0.50 + grain * 0.3, 0.95
    base = (0.98 + grain) * tone
    return base * 1.01, base * 0.99, base * 0.96, 0.78


def roof(x: int, y: int) -> tuple[float, float, float, float]:
    tile_w, tile_h = 24, 20
    row = y // tile_h
    tx = (x + (row % 2) * (tile_w // 2)) % tile_w
    ty = y % tile_h
    seam = tx < 2 or ty < 2
    grain = hash2(x, y, 31) * 0.10
    tone = 0.85 + hash2((x + (row % 2) * 12) // tile_w, row, 37) * 0.22
    bevel = (ty / tile_h) * 0.14
    if seam:
        return 0.40, 0.42, 0.45, 0.92
    v = (0.92 + bevel + grain) * tone
    return v * 1.02, v * 0.99, v * 0.97, 0.72


def trim(x: int, y: int) -> tuple[float, float, float, float]:
    stripe = math.sin(y * math.pi / 32.0) * 0.04
    grain = hash2(x // 3, y // 3, 41) * 0.08
    v = 1.00 + stripe + grain
    return v, v * 0.99, v * 0.97, 0.68


def wood(x: int, y: int) -> tuple[float, float, float, float]:
    plank = x // 32
    seam = x % 32 < 2
    grain = math.sin(y * 0.12 + hash2(plank, 0, 53) * 10.0) * 0.06
    grain += hash2(x, y // 4, 59) * 0.07
    tone = 0.9 + hash2(plank, 1, 61) * 0.18
    if seam:
        return 0.42, 0.38, 0.34, 0.85
    v = (0.96 + grain) * tone
    return v * 1.02, v * 0.99, v * 0.96, 0.60


def glass(x: int, y: int) -> tuple[float, float, float, float]:
    pane_x = x % 64
    pane_y = y % 64
    mullion = pane_x < 4 or pane_y < 4
    if mullion:
        return 0.45, 0.44, 0.42, 0.45
    reflection = math.exp(-((pane_x - 20) ** 2 + (pane_y - 18) ** 2) / 220.0) * 0.20
    grain = hash2(x // 4, y // 4, 71) * 0.05
    return 0.82 + reflection + grain, 0.88 + reflection + grain, 0.92 + reflection + grain, 0.18


def lawn(x: int, y: int) -> tuple[float, float, float, float]:
    patch = hash2(x // 16, y // 16, 83) * 0.10
    blade = hash2(x, y, 89) * 0.12
    v = patch + blade
    return 0.84 + v * 0.30, 0.92 + v * 0.25, 0.80 + v * 0.25, 0.90


def gravel(x: int, y: int) -> tuple[float, float, float, float]:
    pebble = hash2(x // 3, y // 3, 97) * 0.20 + hash2(x, y, 101) * 0.10
    v = 0.90 + pebble
    return v * 1.01, v * 0.99, v * 0.96, 0.92


def foliage(x: int, y: int) -> tuple[float, float, float, float]:
    cluster = hash2(x // 8, y // 8, 107) * 0.14
    leaf = hash2(x // 2, y // 2, 113) * 0.12
    v = cluster + leaf
    return 0.78 + v * 0.30, 0.88 + v * 0.25, 0.76 + v * 0.25, 0.85


def lantern(x: int, y: int) -> tuple[float, float, float, float]:
    glow = 0.9 + hash2(x // 8, y // 8, 127) * 0.1
    return 1.0 * glow, 0.78 * glow, 0.42 * glow, 0.35


def stone_normal(x: int, y: int) -> tuple[float, float, float, float]:
    bx = (x + ((y // 32) % 2) * 24) % 48
    by = y % 32
    dx = 0.45 if bx < 2 else (-0.45 if bx > 45 else 0.0)
    dy = 0.45 if by < 2 else (-0.45 if by > 29 else 0.0)
    dx += (hash2(x + 1, y, 131) - hash2(x - 1, y, 131)) * 0.12
    dy += (hash2(x, y + 1, 137) - hash2(x, y - 1, 137)) * 0.12
    nx, ny, nz = dx, dy, 1.0
    inv = 1.0 / math.sqrt(nx * nx + ny * ny + nz * nz)
    return (nx * inv * 0.5 + 0.5), (ny * inv * 0.5 + 0.5), (nz * inv * 0.5 + 0.5), 1.0


def roof_normal(x: int, y: int) -> tuple[float, float, float, float]:
    row = y // 20
    tx = (x + (row % 2) * 12) % 24
    dx = 0.40 if tx < 2 else (-0.40 if tx > 21 else 0.0)
    dy = (20 - (y % 20)) / 20.0 * 0.35
    nx, ny, nz = dx, dy, 1.0
    inv = 1.0 / math.sqrt(nx * nx + ny * ny + nz * nz)
    return (nx * inv * 0.5 + 0.5), (ny * inv * 0.5 + 0.5), (nz * inv * 0.5 + 0.5), 1.0


def roughness_map(x: int, y: int) -> tuple[float, float, float, float]:
    # glTF metallicRoughness: B = metallic, G = roughness.
    r = 0.72 + hash2(x // 4, y // 4, 149) * 0.20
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
