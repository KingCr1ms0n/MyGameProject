#!/usr/bin/env python3
"""Generate deterministic 64x64 PNG textures for RENDER-AUDIT-FIX-001 GPU tests.

No third-party packages are required: PNG encoding uses only zlib/struct.
Channel conventions follow glTF 2.0:
  baseColor = sRGB RGBA, emissive = sRGB RGBA
  normal = linear RGBA (tangent space, 0.5/0.5/1.0 = flat)
  metallicRoughness = linear RGBA (G=Roughness, B=Metallic, R=AO when ORM)
  occlusion = linear RGBA (R=AO)
"""
import math
import os
import struct
import zlib

OUT = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))),
                   "Tests", "TestAssets", "PBR")
SIZE = 64


def png_chunk(tag, data):
    return (struct.pack(">I", len(data)) + tag + data +
            struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF))


def write_png(path, pixels):
    raw = bytearray()
    for y in range(SIZE):
        raw.append(0)
        for x in range(SIZE):
            raw.extend(pixels[y * SIZE + x])
    ihdr = struct.pack(">IIBBBBB", SIZE, SIZE, 8, 6, 0, 0, 0)
    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n")
        f.write(png_chunk(b"IHDR", ihdr))
        f.write(png_chunk(b"IDAT", zlib.compress(bytes(raw), 9)))
        f.write(png_chunk(b"IEND", b""))


def solid(r, g, b, a=255):
    return [(r, g, b, a)] * (SIZE * SIZE)


def main():
    os.makedirs(OUT, exist_ok=True)

    # Neutral checkerboard so UV transforms / baseColor sampling are visible.
    base = []
    for y in range(SIZE):
        for x in range(SIZE):
            v = 196 if ((x // 8 + y // 8) % 2 == 0) else 150
            base.append((v, v, v, 255))
    write_png(os.path.join(OUT, "base_color.png"), base)

    write_png(os.path.join(OUT, "normal_flat.png"), solid(128, 128, 255))

    # Strong 45-degree-ish tangent-space normal tilt that alters lighting.
    bump = []
    for y in range(SIZE):
        for x in range(SIZE):
            nx = 0.65 * math.sin(2.0 * math.pi * x / SIZE)
            ny = 0.65 * math.cos(2.0 * math.pi * y / SIZE)
            nz = math.sqrt(max(0.01, 1.0 - nx * nx - ny * ny))
            bump.append((int((nx * 0.5 + 0.5) * 255),
                         int((ny * 0.5 + 0.5) * 255),
                         int((nz * 0.5 + 0.5) * 255), 255))
    write_png(os.path.join(OUT, "normal_bump.png"), bump)

    # glTF metallicRoughness: G=Roughness, B=Metallic (R unused unless ORM).
    write_png(os.path.join(OUT, "mr_smooth.png"), solid(255, 38, 0))
    write_png(os.path.join(OUT, "mr_rough.png"), solid(255, 242, 0))
    write_png(os.path.join(OUT, "mr_metal.png"), solid(255, 51, 255))
    write_png(os.path.join(OUT, "orm_full.png"), solid(40, 51, 255))

    write_png(os.path.join(OUT, "ao_full.png"), solid(255, 255, 255))
    write_png(os.path.join(OUT, "ao_dark.png"), solid(40, 40, 40))

    write_png(os.path.join(OUT, "emissive_black.png"), solid(0, 0, 0))
    write_png(os.path.join(OUT, "emissive_bright.png"), solid(255, 170, 40))

    print("Generated", len(os.listdir(OUT)), "PBR test textures in", OUT)


if __name__ == "__main__":
    main()
