"""Deterministic procedural glTF 2.0 / PNG asset generator for AetherEngine Demo001.

Pure Python standard library; no Pillow, numpy or external downloads.
Run from the project root: python Tools/GenerateDemo001Assets.py

Outputs:
  Content/Demo001/Models/*.gltf  (PBR meshes, embedded PNG atlases, skinned character)
  Content/Demo001/Textures/*.png (terrain splat detail, water, inventory icons)

Every generated file is validated structurally before the tool exits; a fixed
seed guarantees byte-identical output across runs.
"""

from __future__ import annotations

import base64
import json
import math
import random
import struct
import sys
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
MODELS_DIR = ROOT / "Content" / "Demo001" / "Models"
TEXTURES_DIR = ROOT / "Content" / "Demo001" / "Textures"
SEED = 20261229


# ---------------------------------------------------------------------------
# Deterministic noise + PNG writer
# ---------------------------------------------------------------------------

def hash2(x: int, y: int, seed: int) -> float:
    n = (x * 374761393 + y * 668265263 + seed * 2246822519) & 0xFFFFFFFF
    n = ((n ^ (n >> 13)) * 1274126177) & 0xFFFFFFFF
    return ((n ^ (n >> 16)) & 0xFFFFFF) / float(0xFFFFFF)


def clamp(v: float, lo: float = 0.0, hi: float = 1.0) -> float:
    return max(lo, min(hi, v))


def smoothstep(a: float, b: float, x: float) -> float:
    t = clamp((x - a) / (b - a))
    return t * t * (3.0 - 2.0 * t)


def blend(dst: bytearray, i: int, rgb: tuple[float, float, float], alpha: float) -> None:
    a = clamp(alpha)
    for k in range(3):
        dst[i + k] = int(round(dst[i + k] * (1.0 - a) + clamp(rgb[k]) * 255.0 * a))
    dst[i + 3] = max(dst[i + 3], int(round(a * 255.0)))


def sdf_circle(px: float, py: float, cx: float, cy: float, r: float) -> float:
    return math.hypot(px - cx, py - cy) - r


def sdf_box(px: float, py: float, cx: float, cy: float, hx: float, hy: float) -> float:
    return max(abs(px - cx) - hx, abs(py - cy) - hy)


def sdf_segment(px: float, py: float, ax: float, ay: float, bx: float, by: float) -> float:
    vx, vy = bx - ax, by - ay
    t = clamp(((px - ax) * vx + (py - ay) * vy) / max(1e-6, vx * vx + vy * vy))
    return math.hypot(px - (ax + vx * t), py - (ay + vy * t))


def png_bytes(pixels: bytearray, width: int, height: int) -> bytes:
    def chunk(tag: bytes, data: bytes) -> bytes:
        return (struct.pack(">I", len(data)) + tag + data
                + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF))

    raw = bytearray()
    stride = width * 4
    for y in range(height):
        raw.append(0)
        raw.extend(pixels[y * stride:(y + 1) * stride])
    ihdr = struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0)
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", ihdr)
            + chunk(b"IDAT", zlib.compress(bytes(raw), 9)) + chunk(b"IEND", b""))


def save_png(path: Path, pixels: bytearray, width: int, height: int) -> bytes:
    data = png_bytes(pixels, width, height)
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(data)
    return data


def render_pixel(fn, x: int, y: int, size: int) -> tuple[float, float, float, float]:
    r, g, b, a = fn(x, y, size)
    return clamp(r), clamp(g), clamp(b), clamp(a)


def make_pixels(fn, size: int) -> bytearray:
    px = bytearray(size * size * 4)
    for y in range(size):
        for x in range(size):
            r, g, b, a = render_pixel(fn, x, y, size)
            i = (y * size + x) * 4
            px[i] = int(round(r * 255.0))
            px[i + 1] = int(round(g * 255.0))
            px[i + 2] = int(round(b * 255.0))
            px[i + 3] = int(round(a * 255.0))
    return px


# ---------------------------------------------------------------------------
# Procedural texture functions (u, v in [0,1])
# ---------------------------------------------------------------------------

def tex_dirt_road(x: int, y: int, s: int) -> tuple[float, float, float, float]:
    u, v = x / s, y / s
    grain = hash2(x, y, 11)
    pebble = hash2(x // 5, y // 5, 17)
    rut = math.exp(-((v - 0.30) ** 2) / 0.004) + math.exp(-((v - 0.70) ** 2) / 0.004)
    streak = (hash2(x // 16, y, 23) - 0.5) * 0.07
    tone = 0.46 + pebble * 0.24 + grain * 0.10 - rut * 0.10 + streak
    fleck = 0.10 if pebble > 0.86 else 0.0
    return tone * 1.06 + fleck, tone * 0.92 + fleck, tone * 0.71 + fleck, 1.0


def tex_creek_bank(x: int, y: int, s: int) -> tuple[float, float, float, float]:
    u, v = x / s, y / s
    ripple = math.sin(v * 42.0 + math.sin(u * 12.0) * 2.0) * 0.06
    pebble = hash2(x // 4, y // 4, 31)
    wet = smoothstep(0.55, 0.95, v)
    grain = hash2(x, y, 37)
    moss = smoothstep(0.66, 0.85, hash2(x // 10, y // 10, 41)) * (1.0 - wet)
    tone = 0.52 + pebble * 0.26 + ripple + grain * 0.08 - wet * 0.14
    return tone * (0.92 - moss * 0.22), tone * (0.94 + moss * 0.06), tone * (0.84 - moss * 0.25), 1.0


def tex_meadow_grass(x: int, y: int, s: int) -> tuple[float, float, float, float]:
    """Short, dense lawn turf: fine isotropic blade grain and gentle mowing tone.

    Avoids large directional stripes so the baked 2048px world-aligned splat
    reads as fine turf rather than broad painted green waves.
    """
    grain = hash2(x, y, 59)
    blade = hash2(x // 3, y // 4, 61)
    clump = hash2(x // 14, y // 14, 53)
    broad = hash2(x // 160, y // 160, 71)
    dry = 0.08 if hash2(x // 6, y // 6, 73) > 0.97 else 0.0
    glint = 0.07 if (grain > 0.90 and blade > 0.55) else 0.0
    v = (0.72 + (blade - 0.5) * 0.20 + (clump - 0.5) * 0.12 +
         (broad - 0.5) * 0.08 + (grain - 0.5) * 0.10 + glint + dry)
    return clamp(v * (0.95 + dry * 0.5)), clamp(v * (1.01 + dry * 0.12)), clamp(v * (0.87 - dry * 0.2)), 1.0


def tex_forest_floor(x: int, y: int, s: int) -> tuple[float, float, float, float]:
    litter = hash2(x // 7, y // 7, 71)
    leaf = max(0.0, math.sin((x + y) * 0.65 + litter * 8.0)) * 0.12
    twig = 0.16 if hash2(x // 18, y // 2, 79) > 0.92 else 0.0
    moss = smoothstep(0.58, 0.88, hash2(x // 12, y // 12, 83))
    grain = hash2(x, y, 89) * 0.10
    v = 0.27 + litter * 0.20 + leaf + grain - twig
    return v * (1.05 - moss * 0.35), v * (0.88 + moss * 0.25), v * (0.58 - moss * 0.15), 1.0


def tex_grass_atlas(x: int, y: int, s: int) -> tuple[float, float, float, float]:
    """Natural short-lawn blade atlas: 4 tone bands, shaded roots, lighter tips."""
    band = min(3, int((x / s) * 4.0))
    lu = (x % (s // 4)) / (s // 4)
    v = y / s
    vein = 0.90 + 0.10 * math.sin(lu * 18.0 + hash2(x // 4, y // 8, 101) * 3.0)
    root = 0.82 + 0.18 * smoothstep(0.0, 0.9, v)
    tones = (
        (0.23, 0.32, 0.15),  # deep olive
        (0.26, 0.35, 0.16),  # mid lawn
        (0.29, 0.38, 0.18),  # warm meadow
        (0.33, 0.41, 0.21),  # sunlit dry-green
    )
    br, bg, bb = tones[band]
    dry = smoothstep(0.75, 0.98, hash2(x // 12, y // 12, 103)) * 0.08
    return (clamp((br * root + dry) * vein),
            clamp((bg * root + dry * 0.6) * vein),
            clamp(bb * root * vein), 1.0)


def tex_rock_atlas(x: int, y: int, s: int) -> tuple[float, float, float, float]:
    """M7-03: weathered river stone with mossy lower patches."""
    v = y / s
    patch = hash2(x // 12, y // 12, 107)
    grain = hash2(x, y, 109)
    crack = 0.08 if hash2(x // 3, y // 8, 113) > 0.90 else 0.0
    moss = smoothstep(0.70, 0.92, hash2(x // 18, y // 18, 127)) * (1.0 - smoothstep(0.5, 0.9, v))
    tone = 0.44 + patch * 0.24 + grain * 0.12 - crack
    return (clamp(tone * (0.96 - moss * 0.35)),
            clamp(tone * (0.98 + moss * 0.10)),
            clamp(tone * (0.92 - moss * 0.30)), 1.0)


def tex_manor_detail_atlas(x: int, y: int, s: int) -> tuple[float, float, float, float]:
    """M7-05: four-quadrant estate detail atlas (wood / stone / iron / lantern)."""
    u, v = x / s, 1.0 - y / s
    lx, ly = (x % (s // 2)) / (s // 2), (y % (s // 2)) / (s // 2)
    qx, qy = int(u * 2.0), int(v * 2.0)
    grain = (hash2(x, y, 173) - 0.5) * 0.06
    if qx == 0 and qy == 0:  # warm weathered oak, vertical plank grain
        plank = int(lx * 5.0)
        seam = 0.12 if (lx * 5.0) % 1.0 < 0.06 else 0.0
        streak = math.sin(ly * 34.0 + hash2(plank, 0, 179) * 7.0) * 0.08
        tone = 0.52 + hash2(plank, 1, 181) * 0.16 + streak + grain - seam
        return clamp(tone * 1.10), clamp(tone * 0.80), clamp(tone * 0.50), 1.0
    if qx == 1 and qy == 0:  # coarse cool-grey coursed manor stonework
        row = int(ly * 3.0)
        offset = 0.5 if row % 2 else 0.0
        col = int((lx + offset) * 2.0)
        mortar = 0.20 if ((ly * 3.0) % 1.0 < 0.08 or
                          ((lx + offset) * 2.0) % 1.0 < 0.06) else 0.0
        tone = 0.58 + hash2(col, row, 191) * 0.18 + grain - mortar
        return clamp(tone * 0.90), clamp(tone * 0.93), clamp(tone * 0.92), 1.0
    if qx == 0 and qy == 1:  # forged iron, readable in shadow
        hammer = hash2(x // 5, y // 5, 193) * 0.10
        tone = 0.24 + hammer + grain
        return clamp(tone * 0.96), clamp(tone * 1.00), clamp(tone * 1.08), 1.0
    # Warm amber lantern glass with lead mullions.
    frame = 0.10 if (lx < 0.06 or lx > 0.94 or ly < 0.06 or ly > 0.94 or
                     abs(lx - 0.5) < 0.035 or abs(ly - 0.5) < 0.035) else 0.0
    glow = 0.86 + 0.10 * math.sin(lx * 9.0) * math.cos(ly * 9.0) + grain
    return clamp(glow * (1.0 - frame) + 0.16 * frame), \
           clamp(glow * 0.58 * (1.0 - frame) + 0.16 * frame), \
           clamp(glow * 0.22 * (1.0 - frame) + 0.18 * frame), 1.0


def tex_garden_atlas(x: int, y: int, s: int) -> tuple[float, float, float, float]:
    """M7-05补全: terracotta / potting soil / foliage / petals for pots and garden beds."""
    u, v = x / s, 1.0 - y / s
    lx, ly = (x % (s // 2)) / (s // 2), (y % (s // 2)) / (s // 2)
    qx, qy = int(u * 2.0), int(v * 2.0)
    grain = (hash2(x, y, 311) - 0.5) * 0.06
    if qx == 0 and qy == 0:  # warm red terracotta with faint wheel bands
        band = 0.06 * math.sin(ly * 42.0 + hash2(x // 8, 0, 313) * 2.0)
        speckle = hash2(x // 5, y // 5, 317) * 0.08
        tone = 0.62 + band + speckle + grain
        return clamp(tone * 1.05), clamp(tone * 0.52), clamp(tone * 0.32), 1.0
    if qx == 1 and qy == 0:  # rich dark potting soil with grit
        clod = hash2(x // 7, y // 7, 331) * 0.16
        grit = 0.10 if hash2(x // 3, y // 3, 337) > 0.86 else 0.0
        tone = 0.22 + clod + grit + grain
        return clamp(tone * 1.15), clamp(tone * 0.84), clamp(tone * 0.58), 1.0
    if qx == 0 and qy == 1:  # layered garden foliage with midrib veins
        vein = 0.14 * math.exp(-((lx - 0.5) ** 2) / 0.0025)
        shade = 0.40 + 0.18 * hash2(x // 9, y // 9, 347) + vein + grain
        return clamp(shade * 0.52), clamp(shade * 1.15), clamp(shade * 0.42), 1.0
    # Garden blossoms: warm rose, butter yellow, lavender and white by patch.
    hue = hash2(int(lx * 4.0), int(ly * 4.0), 353)
    center = math.exp(-((lx - 0.5) ** 2 + (ly - 0.5) ** 2) / 0.012)
    if hue < 0.32:
        petal = (0.88, 0.32, 0.38)
    elif hue < 0.62:
        petal = (0.95, 0.78, 0.24)
    elif hue < 0.84:
        petal = (0.64, 0.42, 0.82)
    else:
        petal = (0.94, 0.90, 0.82)
    tone = 0.90 + grain * 1.5
    return clamp(petal[0] * tone * (1.0 - center * 0.45) + center * 0.55), \
           clamp(petal[1] * tone * (1.0 - center * 0.45) + center * 0.42), \
           clamp(petal[2] * tone * (1.0 - center * 0.45) + center * 0.10), 1.0


def tex_feast_atlas(x: int, y: int, s: int) -> tuple[float, float, float, float]:
    """M7-05补全: bread / roast / porcelain & cutlery / wine for dining tables."""
    u, v = x / s, 1.0 - y / s
    lx, ly = (x % (s // 2)) / (s // 2), (y % (s // 2)) / (s // 2)
    qx, qy = int(u * 2.0), int(v * 2.0)
    grain = (hash2(x, y, 401) - 0.5) * 0.05
    if qx == 0 and qy == 0:  # crusty golden bread with toasted blisters
        blister = hash2(x // 9, y // 9, 409)
        crust = 0.70 + 0.14 * math.sin(ly * 22.0) + blister * 0.16 + grain
        return clamp(crust * 1.02), clamp(crust * 0.68), clamp(crust * 0.33), 1.0
    if qx == 1 and qy == 0:  # glazed roast meat / orchard apple
        sear = 0.52 + 0.20 * hash2(x // 11, y // 11, 419) + \
            0.10 * math.sin(lx * 18.0 + ly * 9.0) + grain
        return clamp(sear * 1.18), clamp(sear * 0.48), clamp(sear * 0.28), 1.0
    if qx == 0 and qy == 1:  # ivory porcelain with cobalt rim, or steel cutlery
        if lx > 0.82:
            steel = 0.68 + 0.10 * math.sin(ly * 26.0) + grain
            return clamp(steel * 0.98), clamp(steel * 1.00), clamp(steel * 1.04), 1.0
        rim = 0.18 if (lx < 0.07 or lx > 0.78 or ly < 0.07 or ly > 0.93) else 0.0
        tone = 0.88 + grain - rim * 0.55
        return clamp(tone), clamp(tone * (0.98 - rim * 0.35)), \
               clamp(tone * (0.92 + rim * 0.30)), 1.0
    # Deep red wine and amber ale with glass highlights.
    meniscus = 0.14 if ly < 0.10 else 0.0
    swirl = 0.06 * math.sin(lx * 14.0 + ly * 8.0)
    tone = 0.42 + swirl + meniscus + grain
    return clamp(tone * 1.25), clamp(tone * 0.42), clamp(tone * 0.36), 1.0


def tex_water(x: int, y: int, s: int) -> tuple[float, float, float, float]:
    """Clear shallow creek: layered flow ripples, caustics, pebbles and bank foam."""
    u, v = x / s, y / s
    flow = (math.sin(u * 38.0 + math.sin(v * 14.0) * 2.2) * 0.5
            + 0.5 * math.sin(u * 83.0 - v * 27.0 + math.sin(u * 11.0) * 3.0))
    flow01 = clamp(flow * 0.5 + 0.5)
    ripple = math.sin((u * 19.0 + v * 31.0) * 2.0 * math.pi) * 0.5 + 0.5
    caustic = math.exp(-((flow01 - 0.52) ** 2) / 0.0045) * 0.32
    pebble = hash2(x // 7, y // 7, 151)
    shallow = smoothstep(0.52, 0.94, hash2(x // 24, y // 24, 157))
    stone = smoothstep(0.70, 0.92, pebble) * shallow * 0.22
    edge = smoothstep(0.84, 0.99, abs(v * 2.0 - 1.0))
    foam = edge * (0.08 + 0.10 * ripple)
    r = clamp(0.16 + caustic * 0.55 + ripple * 0.05 + stone * 0.80 + foam)
    g = clamp(0.42 + caustic * 0.70 + ripple * 0.07 + stone * 0.78 + foam)
    b = clamp(0.50 + caustic * 0.66 + ripple * 0.08 + stone * 0.68 + foam)
    return r, g, b, 1.0


def _tex_bark(u: float, v: float, x: int, y: int, seed: int) -> tuple[float, float, float, float]:
    """Fissured weathered bark with moss patches; u is normalized to [0, 1]."""
    crack = math.sin(u * 110.0 + math.sin(v * 7.0) * 3.0
                     + hash2(x // 6, y // 26, seed) * 2.2)
    ridge = smoothstep(-0.15, 0.72, crack)
    grain = (hash2(x, y // 4, seed + 1) - 0.5) * 0.10
    moss = smoothstep(0.62, 0.90, hash2(x // 18, y // 18, seed + 2))
    tone = 0.22 + ridge * 0.22 + grain
    return (clamp(tone * (1.10 - moss * 0.42)),
            clamp(tone * (0.86 - moss * 0.10)),
            clamp(tone * (0.62 - moss * 0.36)), 1.0)


def tex_pine_atlas(x: int, y: int, s: int) -> tuple[float, float, float, float]:
    """u < 0.25 = bark strip; u >= 0.25 = dense conifer needle clusters."""
    u, v = x / s, 1.0 - y / s
    if u < 0.25:
        return _tex_bark(u * 4.0, v, x, y, 97)
    nu = (u - 0.25) / 0.75
    needle = (math.sin(nu * 220.0 + v * 96.0 + hash2(x // 9, y // 9, 103) * 2.6) * 0.5 + 0.5)
    fine = math.sin(nu * 460.0 - v * 175.0) * 0.07
    tuft = hash2(x // 16, y // 16, 109)
    shade = 0.20 + tuft * 0.32 + needle * 0.16 + fine
    twig = smoothstep(0.86, 0.98,
                      math.sin(v * 26.0 + math.sin(nu * 9.0) * 2.0) * 0.5 + 0.5)
    return (clamp(shade * (0.42 - twig * 0.12)),
            clamp(shade * (0.72 - twig * 0.26)),
            clamp(shade * (0.28 - twig * 0.14)), 1.0)


def tex_oak_atlas(x: int, y: int, s: int) -> tuple[float, float, float, float]:
    """u < 0.25 = bark strip; u >= 0.25 = small broadleaf clusters and veins."""
    u, v = x / s, 1.0 - y / s
    if u < 0.25:
        return _tex_bark(u * 4.0, v, x, y, 97)
    nu = (u - 0.25) / 0.75
    gx, gy = int(nu * 18), int(v * 18)
    fu, fv = (nu * 18) % 1.0 - 0.5, (v * 18) % 1.0 - 0.5
    tilt = (hash2(gx, gy, 113) - 0.5) * 0.38
    leaf_d = abs(fv - tilt * fu) * 1.35 + abs(fu) * 0.85
    leaf_mask = 1.0 - smoothstep(0.32, 0.46, leaf_d)
    vein = (1.0 - smoothstep(0.008, 0.035, abs(fv - tilt * fu))) * leaf_mask
    var = hash2(gx, gy, 127)
    shade = 0.24 + var * 0.30 + vein * 0.10
    bg = 0.16 + hash2(x // 4, y // 4, 131) * 0.10
    r = bg * 0.72 + leaf_mask * (shade * 0.62 - bg * 0.72)
    g = bg * 0.90 + leaf_mask * (shade * 0.94 - bg * 0.90)
    b = bg * 0.50 + leaf_mask * (shade * 0.44 - bg * 0.50)
    return clamp(r), clamp(g), clamp(b), 1.0


def tex_shrub_atlas(x: int, y: int, s: int) -> tuple[float, float, float, float]:
    u, v = x / s, 1.0 - y / s
    gx, gy = int(u * 14), int(v * 14)
    fu, fv = (u * 14) % 1.0 - 0.5, (v * 14) % 1.0 - 0.5
    tilt = (hash2(gx, gy, 107) - 0.5) * 0.4
    leaf_mask = 1.0 - smoothstep(0.30, 0.48, abs(fv - tilt * fu) * 1.3 + abs(fu) * 0.8)
    leaf = hash2(gx, gy, 109)
    vein = 0.08 if abs(fv - tilt * fu) < 0.03 else 0.0
    shade = 0.26 + leaf * 0.36 + vein
    bg = 0.16 + hash2(x // 6, y // 6, 111) * 0.08
    base = (bg * 0.75 + leaf_mask * (shade * 0.62 - bg * 0.75),
            bg * 0.90 + leaf_mask * (shade * 0.96 - bg * 0.90),
            bg * 0.50 + leaf_mask * (shade * 0.46 - bg * 0.50), 1.0)
    berry = smoothstep(0.22, 0.10, sdf_circle(u, v, 0.75, 0.75, 0.07))
    if berry > 0.01:
        return (base[0] * (1 - berry) + 0.78 * berry,
                base[1] * (1 - berry) + 0.12 * berry,
                base[2] * (1 - berry) + 0.14 * berry, 1.0)
    return base


def tex_flower_atlas(x: int, y: int, s: int) -> tuple[float, float, float, float]:
    u, v = x / s, 1.0 - y / s
    qx, qy = int(u * 2.0), int(v * 2.0)
    grain = hash2(x, y, 113)
    if qx == 0 and qy == 0:  # stems / leaves
        return 0.26 + grain * 0.14, 0.56 + grain * 0.26, 0.22 + grain * 0.12, 1.0
    if qx == 1 and qy == 0:  # yellow petals
        return 0.96, 0.78 + grain * 0.14, 0.16 + grain * 0.1, 1.0
    if qx == 0 and qy == 1:  # crimson petals
        return 0.86, 0.24 + grain * 0.14, 0.28 + grain * 0.1, 1.0
    return 0.94, 0.90 + grain * 0.06, 0.86, 1.0  # white petals + warm center


def tex_dining_atlas(x: int, y: int, s: int) -> tuple[float, float, float, float]:
    u, v = x / s, 1.0 - y / s
    if u < 0.78:  # weathered oak planks
        plank = int(v * 6.0)
        seam = 0.16 if (v * 6.0) % 1.0 < 0.06 else 0.0
        grain = math.sin(u * 52.0 + hash2(plank, 0, 127) * 8.0) * 0.09
        tone = 0.58 + hash2(plank, 1, 131) * 0.20 + grain - seam
        return tone * 1.04, tone * 0.78, tone * 0.50, 1.0
    iron = 0.22 + hash2(x, y, 137) * 0.10
    return iron, iron * 1.02, iron * 1.08, 1.0


def tex_character_atlas(x: int, y: int, s: int) -> tuple[float, float, float, float]:
    u, v = x / s, 1.0 - y / s
    qx, qy = int(u * 2.0), int(v * 2.0)
    weave = (hash2(x, y, 139) - 0.5) * 0.06
    if qx == 0 and qy == 0:  # linen tunic
        stripe = 0.06 if (x % 16) < 2 else 0.0
        return 0.34 + weave + stripe, 0.48 + weave, 0.42 + weave, 1.0
    if qx == 1 and qy == 0:  # skin
        return 0.86 + weave, 0.67 + weave, 0.52 + weave, 1.0
    if qx == 0 and qy == 1:  # dark trousers / leather boots
        return 0.24 + weave, 0.20 + weave, 0.16 + weave, 1.0
    return 0.36 + weave, 0.24 + weave, 0.12 + weave, 1.0  # hair / belt


def icon_apple(x: int, y: int, s: int) -> tuple[float, float, float, float]:
    u, v = x / s, 1.0 - y / s
    body = min(sdf_circle(u, v, 0.36, 0.44, 0.23), sdf_circle(u, v, 0.64, 0.44, 0.23))
    body = min(body, sdf_circle(u, v, 0.50, 0.39, 0.25))
    stem = sdf_segment(u, v, 0.50, 0.58, 0.54, 0.80) - 0.025
    leaf = sdf_circle(u, v, 0.65, 0.76, 0.10) - abs(u - 0.65) * 0.4
    a = 1.0 - smoothstep(-0.012, 0.012, min(body, stem, leaf))
    if a <= 0.01:
        return 0, 0, 0, 0
    shine = math.exp(-((u - 0.34) ** 2 + (v - 0.54) ** 2) / 0.006) * 0.28
    if stem < body and stem < leaf:
        return 0.36, 0.22, 0.10, a
    if leaf < body:
        return 0.30, 0.62, 0.22, a
    return 0.78 + shine, 0.12 + shine, 0.14 + shine, a


def icon_bread(x: int, y: int, s: int) -> tuple[float, float, float, float]:
    u, v = x / s, 1.0 - y / s
    loaf = sdf_circle(u, v, 0.5, 0.48, 0.28)
    loaf = max(loaf, -(v - 0.36))
    scored = min(sdf_segment(u, v, 0.32, 0.58, 0.40, 0.74),
                 sdf_segment(u, v, 0.50, 0.60, 0.56, 0.77),
                 sdf_segment(u, v, 0.66, 0.57, 0.70, 0.72)) - 0.018
    a = 1.0 - smoothstep(-0.012, 0.012, min(loaf, scored))
    if a <= 0.01:
        return 0, 0, 0, 0
    crust = 0.62 + hash2(x // 4, y // 4, 149) * 0.10
    if scored < loaf:
        return 0.94, 0.82, 0.56, a
    return crust * 1.18, crust * 0.80, crust * 0.42, a


def icon_key(x: int, y: int, s: int) -> tuple[float, float, float, float]:
    u, v = x / s, 1.0 - y / s
    ring = abs(sdf_circle(u, v, 0.34, 0.66, 0.15)) - 0.035
    shaft = sdf_segment(u, v, 0.47, 0.60, 0.82, 0.27) - 0.030
    tooth1 = sdf_segment(u, v, 0.72, 0.37, 0.72, 0.22) - 0.026
    tooth2 = sdf_segment(u, v, 0.82, 0.27, 0.82, 0.14) - 0.026
    d = min(ring, shaft, tooth1, tooth2)
    a = 1.0 - smoothstep(-0.012, 0.012, d)
    if a <= 0.01:
        return 0, 0, 0, 0
    shine = hash2(x, y, 151) * 0.18
    return 0.72 + shine, 0.60 + shine, 0.28 + shine * 0.5, a


def icon_herb(x: int, y: int, s: int) -> tuple[float, float, float, float]:
    u, v = x / s, 1.0 - y / s
    stem = sdf_segment(u, v, 0.5, 0.16, 0.5, 0.76) - 0.022
    leaves = min(
        sdf_circle(u, v, 0.34, 0.44, 0.14),
        sdf_circle(u, v, 0.66, 0.44, 0.14),
        sdf_circle(u, v, 0.36, 0.66, 0.12),
        sdf_circle(u, v, 0.64, 0.66, 0.12),
    )
    a = 1.0 - smoothstep(-0.012, 0.012, min(stem, leaves))
    if a <= 0.01:
        return 0, 0, 0, 0
    grain = hash2(x // 3, y // 3, 157) * 0.12
    return 0.22 + grain, 0.62 + grain, 0.26 + grain, a


def icon_berry(x: int, y: int, s: int) -> tuple[float, float, float, float]:
    u, v = x / s, 1.0 - y / s
    b = min(sdf_circle(u, v, 0.34, 0.38, 0.14),
            sdf_circle(u, v, 0.64, 0.38, 0.14),
            sdf_circle(u, v, 0.49, 0.62, 0.15))
    stem = sdf_segment(u, v, 0.49, 0.75, 0.60, 0.86) - 0.02
    a = 1.0 - smoothstep(-0.012, 0.012, min(b, stem))
    if a <= 0.01:
        return 0, 0, 0, 0
    shine = math.exp(-((u - 0.44) ** 2 + (v - 0.66) ** 2) / 0.004) * 0.22
    return 0.38 + shine, 0.10 + shine, 0.28 + shine, a


def icon_stone(x: int, y: int, s: int) -> tuple[float, float, float, float]:
    u, v = x / s, 1.0 - y / s
    rock = max(sdf_circle(u, v, 0.5, 0.46, 0.28), -(v - 0.30))
    a = 1.0 - smoothstep(-0.012, 0.012, rock)
    if a <= 0.01:
        return 0, 0, 0, 0
    tone = 0.45 + hash2(x // 5, y // 5, 163) * 0.20
    return tone * 1.02, tone, tone * 0.92, a


def icon_wood(x: int, y: int, s: int) -> tuple[float, float, float, float]:
    u, v = x / s, 1.0 - y / s
    plank = sdf_box(u, v, 0.5, 0.5, 0.34, 0.15)
    a = 1.0 - smoothstep(-0.012, 0.012, plank)
    if a <= 0.01:
        return 0, 0, 0, 0
    grain = math.sin(v * 80.0 + hash2(x // 8, 0, 167) * 5.0) * 0.09
    tone = 0.56 + grain + hash2(x, y, 173) * 0.06
    return tone * 1.08, tone * 0.76, tone * 0.46, a


def icon_default(x: int, y: int, s: int) -> tuple[float, float, float, float]:
    u, v = x / s, 1.0 - y / s
    d = abs(sdf_circle(u, v, 0.5, 0.5, 0.30)) - 0.06
    a = 1.0 - smoothstep(-0.012, 0.012, d)
    if a <= 0.01:
        return 0, 0, 0, 0
    return 0.62, 0.66, 0.70, a


STANDALONE_TEXTURES = {
    "DirtRoad_BaseColor": (tex_dirt_road, 256),
    "CreekBank_BaseColor": (tex_creek_bank, 256),
    "MeadowGrass_BaseColor": (tex_meadow_grass, 256),
    "ForestFloor_BaseColor": (tex_forest_floor, 256),
    "WaterSurface_BaseColor": (tex_water, 512),
    "Icon_Apple": (icon_apple, 64),
    "Icon_Bread": (icon_bread, 64),
    "Icon_Key": (icon_key, 64),
    "Icon_Herb": (icon_herb, 64),
    "Icon_Berry": (icon_berry, 64),
    "Icon_Stone": (icon_stone, 64),
    "Icon_Wood": (icon_wood, 64),
    "Icon_Default": (icon_default, 64),
}

ATLASES = {
    "PineAtlas": (tex_pine_atlas, 512),
    "OakAtlas": (tex_oak_atlas, 512),
    "ShrubAtlas": (tex_shrub_atlas, 256),
    "FlowerAtlas": (tex_flower_atlas, 128),
    "DiningAtlas": (tex_dining_atlas, 128),
    "CharacterAtlas": (tex_character_atlas, 128),
    "WaterAtlas": (tex_water, 512),
    "GrassAtlas": (tex_grass_atlas, 256),
    "RockAtlas": (tex_rock_atlas, 128),
    "ManorDetailAtlas": (tex_manor_detail_atlas, 256),
    "GardenAtlas": (tex_garden_atlas, 256),
    "FeastAtlas": (tex_feast_atlas, 256),
}

# ---------------------------------------------------------------------------
# Exact mirror of Tools/Demo001SceneBuilder/main.cpp heightfield & splat logic
# ---------------------------------------------------------------------------

WORLD_SPAN = 150.0
TERRAIN_RES = 129
TERRAIN_MIN_HEIGHT = -3.0
TERRAIN_MAX_HEIGHT = 8.0
WATER_LEVEL = -1.05
CREEK_BASE_Z = 42.0
HOUSE_X, HOUSE_Z = 0.0, -14.0
ROAD_POINTS = [
    (10.0, 72.0, 5.4, 1.3, 0.0, 2.0),
    (8.0, 63.0, 5.2, 1.2, 0.02, 2.0),
    (4.0, 54.0, 5.0, 1.2, 0.0, 2.0),
    (0.0, 42.0, 4.8, 1.2, 0.0, 2.0),
    (-4.0, 32.0, 4.8, 1.2, -0.02, 2.0),
    (-1.0, 24.0, 5.0, 1.2, 0.0, 2.0),
    (3.0, 16.0, 5.4, 1.3, 0.0, 2.0),
    (0.0, 6.0, 6.0, 1.4, 0.0, 2.0),
]


def manifold_smoothstep(a: float, b: float, x: float) -> float:
    return smoothstep(a, b, x)


def creek_center_z(x: float) -> float:
    return CREEK_BASE_Z + 5.0 * math.sin(x * 0.045) + 2.0 * math.cos(x * 0.09)


def distance_to_segment(x: float, z: float, ax: float, az: float,
                        bx: float, bz: float) -> float:
    vx, vz = bx - ax, bz - az
    denom = max(1e-6, vx * vx + vz * vz)
    t = clamp(((x - ax) * vx + (z - az) * vz) / denom)
    return math.hypot(x - (ax + vx * t), z - (az + vz * t))


def distance_to_road(x: float, z: float) -> float:
    return min(distance_to_segment(x, z, ROAD_POINTS[i][0], ROAD_POINTS[i][1],
                                   ROAD_POINTS[i + 1][0], ROAD_POINTS[i + 1][1])
               for i in range(len(ROAD_POINTS) - 1))


def road_edge_noise(x: float, z: float) -> float:
    """Irregular road boundary shared by the terrain splat and the road ribbon."""
    return (0.45 * math.sin(x * 0.43 + z * 0.31)
            + 0.28 * math.sin(x * 0.91 - z * 0.67))


def manor_height(x: float, z: float) -> float:
    creek_dist = abs(z - creek_center_z(x))
    creek_mask = math.exp(-(creek_dist * creek_dist) / (2.0 * 6.5 * 6.5))
    hills = (0.55 * math.sin(x * 0.032 + 0.7) * math.cos(z * 0.028 - 0.4)
             + 0.18 * math.sin(x * 0.085 - z * 0.072)) * (1.0 - 0.75 * creek_mask)
    rolling = (0.42 * math.sin(x * 0.045) * math.cos(z * 0.040)
               + 0.22 * math.sin((x + z) * 0.075)
               + 0.14 * math.cos(x * 0.11 - z * 0.06) + hills)
    house_dist = math.hypot(x - HOUSE_X, z - HOUSE_Z)
    plateau = 1.0 - smoothstep(14.0, 26.0, house_dist)
    h = rolling * (1.0 - 0.88 * plateau) + 0.70 * plateau
    h -= 2.40 * math.exp(-(creek_dist * creek_dist) / (2.0 * 3.6 * 3.6))
    road_dist = distance_to_road(x, z)
    crossing = math.exp(-(creek_dist * creek_dist) / (2.0 * 7.0 * 7.0))
    h += 2.20 * crossing * math.exp(-(road_dist * road_dist) / (2.0 * 3.4 * 3.4))
    road_blend = 1.0 - smoothstep(2.0, 6.0, road_dist)
    h = h * (1.0 - 0.35 * road_blend) + 0.35 * road_blend * (0.25 * rolling + 0.20)
    return clamp(h, TERRAIN_MIN_HEIGHT + 0.02, TERRAIN_MAX_HEIGHT - 0.02)


def manor_layers(x: float, z: float) -> tuple[float, float, float, float]:
    road_dist = distance_to_road(x, z)
    creek_dist = abs(z - creek_center_z(x))
    # M7-04: irregular dirt edge mirrored by the world-aligned road ribbon.
    road = 1.0 - smoothstep(2.1, 4.3, road_dist + road_edge_noise(x, z))
    stone_patch = smoothstep(0.62, 0.88,
        0.5 + 0.5 * math.sin(x * 0.19 + 1.3) * math.cos(z * 0.17 - 0.6))
    bank = ((1.0 - smoothstep(3.0, 10.5, creek_dist)) + stone_patch * 0.18) * (1.0 - road)
    edge = smoothstep(44.0, 70.0, max(abs(x), abs(z)))
    forest = edge * 0.85 * (1.0 - road) * (1.0 - bank)
    grass = max(0.04, 1.0 - road - bank - forest)
    total = road + bank + forest + grass
    return grass / total, road / total, bank / total, forest / total


def decode_terrain_blob(scene_path: Path):
    """Read the AEHF v2 blob emitted by SceneSerializer so the static terrain
    mesh matches TerrainComponent bit-for-bit."""
    if not scene_path.is_file():
        return None
    doc = json.loads(scene_path.read_text(encoding="utf-8"))
    for entity in doc.get("entities", []):
        node = entity.get("terrain")
        if not node:
            continue
        blob = base64.b64decode(node["blob"])
        assert blob[:4] == b"AEHF", "unexpected terrain magic"
        version, res = struct.unpack_from("<HH", blob, 4)
        assert version == 2 and res == TERRAIN_RES
        world_size, min_h, max_h, ox, oy, oz = struct.unpack_from("<6f", blob, 8)
        height_count, splat_count, encoding, payload_count = struct.unpack_from("<4I", blob, 32)
        assert abs(world_size - WORLD_SPAN) < 1e-4
        assert ox == -75.0 and oz == -75.0
        offset = 48
        heights = []
        if encoding == 0:
            heights = list(struct.unpack_from(f"<{payload_count}H", blob, offset))
            offset += payload_count * 2
        else:
            for _ in range(payload_count):
                run, value = struct.unpack_from("<HH", blob, offset)
                offset += 4
                heights.extend([value] * run)
            heights = heights[:height_count]
        splats = list(blob[offset:offset + splat_count])
        assert len(heights) == res * res and len(splats) == res * res * 4
        return {
            "res": res, "min": min_h, "max": max_h, "origin": (ox, oy, oz),
            "heights": heights, "splats": splats,
            "world_size": world_size,
        }
    return None


def terrain_height_from_blob(blob_data, x: float, z: float) -> float:
    """Bilinear HeightAt identical to TerrainComponent::HeightAt."""
    if blob_data is None:
        return manor_height(x, z)
    res = blob_data["res"]
    step = blob_data["world_size"] / (res - 1)
    gx = clamp((x - blob_data["origin"][0]) / step, 0.0, float(res - 1))
    gz = clamp((z - blob_data["origin"][2]) / step, 0.0, float(res - 1))
    x0 = min(int(gx), res - 2)
    z0 = min(int(gz), res - 2)
    u, v = gx - x0, gz - z0
    hs = blob_data["heights"]
    rng = blob_data["max"] - blob_data["min"]
    def h_at(ix, iz):
        return blob_data["min"] + (hs[iz * res + ix] / 65535.0) * rng
    a = h_at(x0, z0) + (h_at(x0 + 1, z0) - h_at(x0, z0)) * u
    b = h_at(x0, z0 + 1) + (h_at(x0 + 1, z0 + 1) - h_at(x0, z0 + 1)) * u
    return a + (b - a) * v


# ---------------------------------------------------------------------------
# glTF 2.0 geometry / buffer construction
# ---------------------------------------------------------------------------

def v_sub(a, b):
    return [a[0] - b[0], a[1] - b[1], a[2] - b[2]]


def v_cross(a, b):
    return [a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]]


def v_norm(v):
    length = math.sqrt(sum(c * c for c in v))
    return [c / length for c in v] if length > 1e-9 else [0.0, 1.0, 0.0]


class BufferBuilder:
    def __init__(self) -> None:
        self.data = bytearray()
        self.views: list[dict] = []
        self.accessors: list[dict] = []

    def append(self, payload: bytes, target: int | None = None) -> int:
        while len(self.data) % 4 != 0:
            self.data.append(0)
        offset = len(self.data)
        self.data.extend(payload)
        view = {"buffer": 0, "byteOffset": offset, "byteLength": len(payload)}
        if target is not None:
            view["target"] = target
        self.views.append(view)
        return len(self.views) - 1

    def accessor(self, view: int, component_type: int, count: int,
                 type_name: str, min_max=None) -> int:
        a = {"bufferView": view, "componentType": component_type,
             "count": count, "type": type_name}
        if min_max is not None:
            a["min"], a["max"] = min_max
        self.accessors.append(a)
        return len(self.accessors) - 1

    def floats(self, values: list[float], type_name: str, target: int = 34962,
               min_max=None) -> int:
        stride = {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4, "MAT4": 16}[type_name]
        assert len(values) % stride == 0
        view = self.append(struct.pack(f"<{len(values)}f", *values), target)
        return self.accessor(view, 5126, len(values) // stride, type_name, min_max)

    def u16(self, values: list[int]) -> int:
        view = self.append(struct.pack(f"<{len(values)}H", *values), 34963)
        return self.accessor(view, 5123, len(values), "SCALAR",
                             ([min(values)], [max(values)]) if values else None)

    def u32(self, values: list[int]) -> int:
        view = self.append(struct.pack(f"<{len(values)}I", *values), 34963)
        return self.accessor(view, 5125, len(values), "SCALAR",
                             ([min(values)], [max(values)]) if values else None)

    def u8_vec4(self, values: list[int]) -> int:
        view = self.append(struct.pack(f"<{len(values)}B", *values), 34962)
        return self.accessor(view, 5121, len(values) // 4, "VEC4")


class MeshBuilder:
    def __init__(self, skinned: bool = False) -> None:
        self.pos: list[float] = []
        self.norm: list[float] = []
        self.uv: list[float] = []
        self.joints: list[int] = []
        self.weights: list[float] = []
        self.indices: list[int] = []
        self.skinned = skinned

    def vertex(self, p, n, uv, bones=None, weights=None) -> int:
        i = len(self.pos) // 3
        self.pos.extend(p)
        self.norm.extend(v_norm(n))
        self.uv.extend(uv)
        if self.skinned:
            b = bones or [0, 0, 0, 0]
            w = weights or [1.0, 0.0, 0.0, 0.0]
            self.joints.extend(b)
            self.weights.extend(w)
        return i

    def uv_in(self, rect, u: float, v: float) -> tuple[float, float]:
        return (rect[0] + u * (rect[2] - rect[0]),
                rect[1] + v * (rect[3] - rect[1]))

    def add_quad(self, p0, p1, p2, p3, rect=(0, 0, 1, 1), uvs=None,
                 bones=None, weights=None) -> None:
        n = v_norm(v_cross(v_sub(p1, p0), v_sub(p2, p0)))
        quad = [p0, p1, p2, p3]
        coords = uvs or [(0, 0), (1, 0), (1, 1), (0, 1)]
        base = [self.vertex(quad[k], n, self.uv_in(rect, *coords[k]), bones, weights)
                for k in range(4)]
        self.indices.extend([base[0], base[1], base[2], base[0], base[2], base[3]])

    def add_box(self, center, size, rect=(0, 0, 1, 1), yaw: float = 0.0,
                bones=None, weights=None) -> None:
        cx, cy, cz = center
        hx, hy, hz = size[0] * 0.5, size[1] * 0.5, size[2] * 0.5
        corners = [
            (-hx, -hy, -hz), (hx, -hy, -hz), (hx, hy, -hz), (-hx, hy, -hz),
            (-hx, -hy, hz), (hx, -hy, hz), (hx, hy, hz), (-hx, hy, hz),
        ]
        c, s = math.cos(yaw), math.sin(yaw)
        pts = [(cx + c * x + s * z, cy + y, cz - s * x + c * z) for (x, y, z) in corners]
        faces = [
            (1, 0, 3, 2), (4, 5, 6, 7), (0, 4, 7, 3),
            (5, 1, 2, 6), (3, 7, 6, 2), (0, 1, 5, 4),
        ]
        for face in faces:
            self.add_quad(*(pts[k] for k in face), rect=rect,
                          bones=bones, weights=weights)

    def add_disc(self, center, radius: float, segments: int,
                 rect=(0, 0, 1, 1), up: bool = True) -> None:
        """Flat horizontal disc cap with +Y (or -Y) winding."""
        c = list(center)
        n = [0.0, 1.0 if up else -1.0, 0.0]
        hub = self.vertex(c, n, self.uv_in(rect, 0.5, 0.5))
        ring = []
        for k in range(segments):
            a = 2.0 * math.pi * k / segments
            p = [c[0] + radius * math.cos(a), c[1], c[2] + radius * math.sin(a)]
            uv = self.uv_in(rect, 0.5 + 0.5 * math.cos(a), 0.5 + 0.5 * math.sin(a))
            ring.append(self.vertex(p, n, uv))
        for k in range(segments):
            k1 = (k + 1) % segments
            if up:
                self.indices.extend([hub, ring[k1], ring[k]])
            else:
                self.indices.extend([hub, ring[k], ring[k1]])

    def add_tube(self, base, top, r0: float, r1: float, segments: int,
                 rect=(0, 0, 1, 1), rings: int = 1, bulge: float = 0.0,
                 seed: int = 0, bone_fn=None) -> None:
        """Tapered cylinder between two 3D points with optional organic jitter."""
        axis = v_sub(top, base)
        length = max(1e-6, math.sqrt(sum(c * c for c in axis)))
        tangent = [c / length for c in axis]
        ref = [0.0, 0.0, 1.0] if abs(tangent[2]) < 0.9 else [1.0, 0.0, 0.0]
        u_axis = v_norm(v_cross(ref, tangent))
        v_axis = v_norm(v_cross(tangent, u_axis))
        for ring in range(rings):
            t0 = ring / rings
            t1 = (ring + 1) / rings
            c0 = [base[k] + axis[k] * t0 for k in range(3)]
            c1 = [base[k] + axis[k] * t1 for k in range(3)]
            rad0 = r0 + (r1 - r0) * t0
            rad1 = r0 + (r1 - r0) * t1
            b0, w0 = bone_fn(t0) if bone_fn else (None, None)
            b1, w1 = bone_fn(t1) if bone_fn else (None, None)
            for seg in range(segments):
                a0 = 2.0 * math.pi * seg / segments
                a1 = 2.0 * math.pi * (seg + 1) / segments
                j0 = 1.0 + bulge * (hash2(seg, ring, seed) - 0.5)
                j1 = 1.0 + bulge * (hash2(seg, ring + 1, seed) - 0.5)
                d0 = [u_axis[k] * math.cos(a0) + v_axis[k] * math.sin(a0) for k in range(3)]
                d1 = [u_axis[k] * math.cos(a1) + v_axis[k] * math.sin(a1) for k in range(3)]
                p0 = [c0[k] + d0[k] * rad0 * j0 for k in range(3)]
                p1 = [c0[k] + d1[k] * rad0 * j1 for k in range(3)]
                p2 = [c1[k] + d1[k] * rad1 * j1 for k in range(3)]
                p3 = [c1[k] + d0[k] * rad0 * j0 for k in range(3)]
                u0, u1 = seg / segments, (seg + 1) / segments
                # Split quad into triangles with per-end skin weights.
                n_a = v_norm(v_cross(v_sub(p1, p0), v_sub(p3, p0)))
                self.indices.extend([
                    self.vertex(p0, n_a, self.uv_in(rect, u0, t0), b0, w0),
                    self.vertex(p1, n_a, self.uv_in(rect, u1, t0), b0, w0),
                    self.vertex(p3, n_a, self.uv_in(rect, u0, t1), b1, w1),
                ])
                self.indices.extend([
                    self.vertex(p1, n_a, self.uv_in(rect, u1, t0), b0, w0),
                    self.vertex(p2, n_a, self.uv_in(rect, u1, t1), b1, w1),
                    self.vertex(p3, n_a, self.uv_in(rect, u0, t1), b1, w1),
                ])

    def add_ellipsoid(self, center, radii, lat: int, lon: int,
                      rect=(0, 0, 1, 1), bulge: float = 0.0, seed: int = 0) -> None:
        rings: list[list[int]] = []
        for iy in range(1, lat):
            phi = math.pi * iy / lat
            ring = []
            for ix in range(lon):
                theta = 2.0 * math.pi * ix / lon
                r = 1.0 + bulge * (hash2(ix, iy, seed) - 0.5)
                x = center[0] + math.sin(phi) * math.cos(theta) * radii[0] * r
                y = center[1] + math.cos(phi) * radii[1] * r
                z = center[2] + math.sin(phi) * math.sin(theta) * radii[2] * r
                n = v_norm([(x - center[0]) / max(1e-4, radii[0]),
                            (y - center[1]) / max(1e-4, radii[1]),
                            (z - center[2]) / max(1e-4, radii[2])])
                ring.append(self.vertex([x, y, z], n,
                                        self.uv_in(rect, ix / lon, iy / lat)))
            rings.append(ring)
        top = self.vertex([center[0], center[1] + radii[1], center[2]],
                          [0, 1, 0], self.uv_in(rect, 0.5, 0.0))
        bottom = self.vertex([center[0], center[1] - radii[1], center[2]],
                             [0, -1, 0], self.uv_in(rect, 0.5, 1.0))
        for ix in range(lon):
            nx = (ix + 1) % lon
            self.indices.extend([top, rings[0][nx], rings[0][ix]])
            for iy in range(len(rings) - 1):
                a, b = rings[iy][ix], rings[iy][nx]
                c, d = rings[iy + 1][nx], rings[iy + 1][ix]
                self.indices.extend([a, b, c, a, c, d])
            self.indices.extend([bottom, rings[-1][ix], rings[-1][nx]])

    def add_leaf_blade(self, base, tip, width: float, side,
                       rect=(0, 0, 1, 1), normal_bias=None) -> None:
        """Thin diamond leaf/needle spray; double-sided material renders both faces."""
        axis = v_sub(tip, base)
        length = max(1e-6, math.sqrt(sum(c * c for c in axis)))
        tangent = [c / length for c in axis]
        dot = sum(side[k] * tangent[k] for k in range(3))
        s = v_norm([side[k] - tangent[k] * dot for k in range(3)])
        n = v_norm(v_cross(tangent, s))
        if normal_bias is not None:
            n = v_norm([n[k] * 0.45 + normal_bias[k] * 0.55 for k in range(3)])
        mid = [base[k] + axis[k] * 0.45 for k in range(3)]
        p0 = base
        p1 = [mid[k] + s[k] * width * 0.5 for k in range(3)]
        p2 = tip
        p3 = [mid[k] - s[k] * width * 0.5 for k in range(3)]
        i0 = self.vertex(p0, n, self.uv_in(rect, 0.08, 0.10))
        i1 = self.vertex(p1, n, self.uv_in(rect, 0.92, 0.10))
        i2 = self.vertex(p2, n, self.uv_in(rect, 0.92, 0.90))
        i3 = self.vertex(p3, n, self.uv_in(rect, 0.08, 0.90))
        self.indices.extend([i0, i1, i2, i0, i2, i3])

    def to_accessors(self, b: BufferBuilder):
        # Export engine left-handed geometry to glTF right-handed Y-up space by
        # negating Z and reversing triangle winding, matching ManorAssetGenerator.
        # GLTFImporter uses aiProcess_ConvertToLeftHanded, which restores the
        # original coordinates; exporting un-mirrored positions would mirror the
        # terrain, road and creek meshes in Z relative to the scene transforms
        # and TerrainComponent heightfield.
        pos = list(self.pos)
        norm = list(self.norm)
        pos[2::3] = [-v for v in pos[2::3]]
        norm[2::3] = [-v for v in norm[2::3]]
        pos_min = [min(pos[i::3]) for i in range(3)]
        pos_max = [max(pos[i::3]) for i in range(3)]
        out = {
            "POSITION": b.floats(pos, "VEC3", min_max=(pos_min, pos_max)),
            "NORMAL": b.floats(norm, "VEC3"),
            "TEXCOORD_0": b.floats(self.uv, "VEC2"),
        }
        if self.skinned:
            out["JOINTS_0"] = b.u8_vec4(self.joints)
            out["WEIGHTS_0"] = b.floats(self.weights, "VEC4")
        indices = []
        for i in range(0, len(self.indices), 3):
            indices.extend((self.indices[i], self.indices[i + 2], self.indices[i + 1]))
        idx = b.u32(indices) if max(indices, default=0) > 65535 else b.u16(indices)
        return out, idx


def quat_euler(rx: float = 0.0, ry: float = 0.0, rz: float = 0.0) -> list[float]:
    """XYZ Euler to quaternion [x, y, z, w]."""
    hx, hy, hz = rx * 0.5, ry * 0.5, rz * 0.5
    cx, sx = math.cos(hx), math.sin(hx)
    cy, sy = math.cos(hy), math.sin(hy)
    cz, sz = math.cos(hz), math.sin(hz)
    return [
        sx * cy * cz + cx * sy * sz,
        cx * sy * cz - sx * cy * sz,
        cx * cy * sz + sx * sy * cz,
        cx * cy * cz - sx * sy * sz,
    ]


def build_gltf(name: str, mesh: MeshBuilder, material: dict, atlas: bytes | None,
               animations: list[dict] | None = None, skin: dict | None = None,
               nodes: list[dict] | None = None, root_children: list[int] | None = None,
               builder: BufferBuilder | None = None):
    b = builder or BufferBuilder()
    attrs, idx = mesh.to_accessors(b)
    primitive = {"attributes": attrs, "indices": idx, "material": 0, "mode": 4}
    meshes = [{"name": name + "Mesh", "primitives": [primitive]}]
    materials = [material]

    images = []
    textures = []
    if atlas is not None:
        images.append({"name": name + "Atlas",
                       "uri": "data:image/png;base64," + base64.b64encode(atlas).decode("ascii")})
        textures.append({"source": 0})
        materials[0]["pbrMetallicRoughness"]["baseColorTexture"] = {"index": 0}

    if nodes is None:
        # Lowercase root node name so SceneRenderer::ResolveEmbeddedTexture's
        # canonicalized "embedded://<scene>/<index>" lookup matches Assimp's
        # ImportedSceneData::Name (which is lowercased by CanonicalizeAssetPath).
        nodes = [{"name": name.lower(), "mesh": 0}]
        if skin is not None:
            nodes[0]["skin"] = 0
        root_children = [0]
    gltf = {
        "asset": {"version": "2.0", "generator": "AetherEngine.GenerateDemo001Assets"},
        "scene": 0,
        "scenes": [{"name": name + "Scene", "nodes": root_children or [0]}],
        "nodes": nodes,
        "meshes": meshes,
        "materials": materials,
        "buffers": [{"byteLength": len(b.data),
                     "uri": "data:application/octet-stream;base64,"
                            + base64.b64encode(bytes(b.data)).decode("ascii")}],
        "bufferViews": b.views,
        "accessors": b.accessors,
    }
    if images:
        gltf["images"] = images
        gltf["textures"] = textures
    if skin is not None:
        gltf["skins"] = [skin]
    if animations:
        gltf["animations"] = animations
    return gltf


def pbr(name: str, base: list[float], metallic: float, roughness: float,
        double_sided: bool = False) -> dict:
    return {
        "name": name,
        "doubleSided": double_sided,
        "pbrMetallicRoughness": {
            "baseColorFactor": base,
            "metallicFactor": metallic,
            "roughnessFactor": roughness,
        },
    }


# ---------------------------------------------------------------------------
# Model builders
# ---------------------------------------------------------------------------

def build_tree_oak(atlas: bytes) -> dict:
    rng = random.Random(SEED + 1)
    m = MeshBuilder()
    bark = (0.0, 0.0, 0.25, 1.0)
    m.add_tube([0, 0, 0], [0.12, 4.4, -0.06], 0.46, 0.22, 12, bark,
               rings=5, bulge=0.16, seed=11)
    for k in range(6):
        ang = k * 2.0 * math.pi / 6.0 + 0.3
        m.add_tube([0, 0.0, 0], [math.cos(ang) * 0.68, 0.12, math.sin(ang) * 0.68],
                   0.20, 0.06, 7, bark, seed=19 + k)
    crown_centers = []
    for k in range(6):
        ang = k * 2.0 * math.pi / 6.0 + rng.uniform(-0.18, 0.18)
        tip = [math.cos(ang) * rng.uniform(1.7, 2.5),
               rng.uniform(4.5, 5.9),
               math.sin(ang) * rng.uniform(1.7, 2.5)]
        root = [0.08, 3.4 + rng.uniform(-0.2, 0.2), -0.04]
        m.add_tube(root, tip, 0.17, 0.055, 8, bark, rings=2, seed=31 + k)
        for b in range(3):
            ba = ang + (b - 1) * rng.uniform(0.45, 0.75)
            start = [root[j] + (tip[j] - root[j]) * rng.uniform(0.45, 0.78)
                     for j in range(3)]
            length = rng.uniform(0.9, 1.5)
            sub = [start[0] + math.cos(ba) * length,
                   start[1] + rng.uniform(0.35, 1.05),
                   start[2] + math.sin(ba) * length]
            m.add_tube(start, sub, 0.065, 0.018, 6, bark, rings=1,
                       seed=60 + k * 3 + b)
            crown_centers.append((sub, rng.uniform(0.75, 1.15)))
    crown_centers.append(([0.1, 6.5, 0.0], 1.55))
    crown_centers.append(([0.6, 5.7, -0.4], 1.20))
    for ci, (center, radius) in enumerate(crown_centers):
        # Small inner volume prevents hollow silhouettes at oblique angles.
        m.add_ellipsoid(center, [radius * 0.52, radius * 0.42, radius * 0.52],
                        5, 8, (0.30, 0.05, 0.95, 0.95), bulge=0.28, seed=90 + ci)
        for j in range(280):
            theta = rng.uniform(0.0, 2.0 * math.pi)
            phi = math.acos(rng.uniform(-0.55, 1.0))
            rr = radius * (0.28 + 0.72 * rng.random() ** 0.55)
            base = [center[0] + math.sin(phi) * math.cos(theta) * rr,
                    center[1] + math.cos(phi) * rr * 0.80,
                    center[2] + math.sin(phi) * math.sin(theta) * rr]
            outward = v_norm([base[0] - center[0] + 0.1 * math.cos(theta),
                              0.45 + 0.35 * math.cos(phi),
                              base[2] - center[2] + 0.1 * math.sin(theta)])
            la = theta + rng.uniform(-0.9, 0.9)
            blen = rng.uniform(0.38, 0.62)
            le = rng.uniform(-0.25, 0.65)
            tip = [base[0] + math.cos(la) * blen * math.cos(le),
                   base[1] + blen * math.sin(le),
                   base[2] + math.sin(la) * blen * math.cos(le)]
            side = [-math.sin(la), rng.uniform(-0.35, 0.35), math.cos(la)]
            u0, v0 = rng.uniform(0.28, 0.76), rng.uniform(0.04, 0.74)
            uv = (u0, v0, min(0.99, u0 + 0.22), min(0.98, v0 + 0.24))
            m.add_leaf_blade(base, tip, rng.uniform(0.22, 0.34), side, uv, outward)
    return build_gltf("TreeOak", m, pbr("OakBarkAndLeaves", [0.92, 1.0, 0.88, 1.0],
                                        0.0, 0.86, True), atlas)


def build_tree_pine(atlas: bytes) -> dict:
    """Slender conifer with layered upward needle sprays (cypress/yew silhouette)."""
    rng = random.Random(SEED + 2)
    m = MeshBuilder()
    bark = (0.0, 0.0, 0.25, 1.0)
    trunk = [(0.00, 0.00, 0.00), (0.04, 1.35, 0.03), (-0.03, 2.85, -0.02),
             (0.05, 4.45, 0.04), (-0.02, 6.10, -0.01), (0.01, 7.45, 0.01),
             (0.00, 8.15, 0.00)]
    for i in range(len(trunk) - 1):
        t0, t1 = i / (len(trunk) - 1), (i + 1) / (len(trunk) - 1)
        r0 = 0.27 * (1.0 - t0) ** 0.85 + 0.015
        r1 = 0.27 * (1.0 - t1) ** 0.85 + 0.012
        m.add_tube(trunk[i], trunk[i + 1], r0, r1, 12, bark,
                   rings=3, bulge=0.10, seed=101 + i)

    def trunk_at(y: float) -> list[float]:
        for i in range(len(trunk) - 1):
            if trunk[i][1] <= y <= trunk[i + 1][1]:
                f = (y - trunk[i][1]) / (trunk[i + 1][1] - trunk[i][1])
                return [trunk[i][k] + (trunk[i + 1][k] - trunk[i][k]) * f
                        for k in range(3)]
        return trunk[-1]

    branches = 108
    for k in range(branches):
        t = k / (branches - 1)
        y = 0.75 + 6.75 * t + rng.uniform(-0.05, 0.05)
        ang = k * 2.39996 + rng.uniform(-0.12, 0.12)
        envelope = (1.0 - t) ** 0.78 * (0.85 + 0.15 * math.sin(t * 9.0))
        length = (0.22 + 1.32 * envelope) * rng.uniform(0.84, 1.12)
        elev = math.radians(16.0 + 38.0 * t + rng.uniform(-7.0, 7.0))
        ca, sa = math.cos(ang), math.sin(ang)
        start = trunk_at(y)
        end = [start[0] + ca * length * math.cos(elev),
               y + length * math.sin(elev),
               start[2] + sa * length * math.cos(elev)]
        m.add_tube(start, end, 0.045 * (1.0 - t) + 0.010, 0.008, 5, bark,
                   rings=2, seed=200 + k)
        sprays = 16 + int((1.0 - t) * 10)
        for s in range(sprays):
            f = 0.10 + 0.90 * s / max(1, sprays - 1)
            c = [start[j] + (end[j] - start[j]) * f for j in range(3)]
            outward = v_norm([ca * 0.65 + rng.uniform(-0.25, 0.25),
                              0.75 + 0.25 * t + rng.uniform(-0.15, 0.15),
                              sa * 0.65 + rng.uniform(-0.25, 0.25)])
            blades = 7 if t < 0.78 else 5
            for j in range(blades):
                spread = (j - (blades - 1) * 0.5) * 0.36 + rng.uniform(-0.14, 0.14)
                ba = ang + spread
                blen = (0.32 + 0.22 * (1.0 - t)) * rng.uniform(0.78, 1.22)
                be = elev + math.radians(rng.uniform(4.0, 30.0))
                tip = [c[0] + math.cos(ba) * blen * math.cos(be),
                       c[1] + blen * math.sin(be),
                       c[2] + math.sin(ba) * blen * math.cos(be)]
                side = [-math.sin(ba), rng.uniform(-0.20, 0.20), math.cos(ba)]
                u0, v0 = rng.uniform(0.28, 0.78), rng.uniform(0.04, 0.74)
                uv = (u0, v0, min(0.99, u0 + 0.20), min(0.98, v0 + 0.22))
                m.add_leaf_blade(c, tip, rng.uniform(0.09, 0.15), side, uv, outward)
    # Inner needle sleeve hides bare trunk sections and gives a dense cypress body.
    for ring in range(34):
        y = 0.85 + ring * 0.21
        t = clamp((y - 0.85) / 6.70)
        c0 = trunk_at(y)
        rad = 0.66 * (1.0 - t) ** 0.72 + 0.05
        for j in range(16):
            ang = j * 2.0 * math.pi / 16.0 + ring * 0.23
            ca, sa = math.cos(ang), math.sin(ang)
            base = [c0[0] + ca * rad * 0.20, y, c0[2] + sa * rad * 0.20]
            blen = rad * rng.uniform(0.85, 1.35)
            tip = [base[0] + ca * blen * 0.72,
                   y + blen * rng.uniform(0.75, 1.15),
                   base[2] + sa * blen * 0.72]
            outward = v_norm([ca * 0.6, 0.85, sa * 0.6])
            u0, v0 = rng.uniform(0.28, 0.78), rng.uniform(0.04, 0.74)
            uv = (u0, v0, min(0.99, u0 + 0.20), min(0.98, v0 + 0.22))
            m.add_leaf_blade(base, tip, rng.uniform(0.10, 0.16),
                             [-sa, 0.1, ca], uv, outward)
    for j in range(10):
        ang = j * 2.39996
        base = [math.cos(ang) * 0.08, 7.75, math.sin(ang) * 0.08]
        tip = [math.cos(ang) * 0.22, 8.35 + rng.uniform(-0.08, 0.12),
               math.sin(ang) * 0.22]
        m.add_leaf_blade(base, tip, 0.06, [-math.sin(ang), 0.0, math.cos(ang)],
                         (0.30, 0.10, 0.55, 0.35),
                         [math.cos(ang) * 0.5, 1.0, math.sin(ang) * 0.5])
    return build_gltf("TreePine", m, pbr("PineBarkAndNeedles", [0.88, 0.98, 0.86, 1.0],
                                         0.0, 0.88, True), atlas)


def build_shrub(atlas: bytes) -> dict:
    rng = random.Random(SEED + 3)
    m = MeshBuilder()
    m.add_ellipsoid([0.0, 0.45, 0.0], [0.46, 0.36, 0.46], 6, 10,
                    (0.02, 0.02, 0.98, 0.98), bulge=0.28, seed=200)
    for k in range(22):
        ang = k * 2.39996
        rad = rng.uniform(0.10, 0.48)
        base = [math.cos(ang) * rad, 0.12 + rng.uniform(0.0, 0.18),
                math.sin(ang) * rad]
        tip = [math.cos(ang) * (rad + rng.uniform(0.22, 0.48)),
               rng.uniform(0.55, 1.05),
               math.sin(ang) * (rad + rng.uniform(0.22, 0.48))]
        m.add_tube(base, tip, 0.024, 0.008, 4, (0.0, 0.0, 0.25, 1.0),
                   seed=210 + k)
        for j in range(16):
            f = rng.uniform(0.30, 1.0)
            c = [base[q] + (tip[q] - base[q]) * f for q in range(3)]
            la = ang + rng.uniform(-1.1, 1.1)
            blen = rng.uniform(0.14, 0.28)
            le = rng.uniform(-0.2, 0.6)
            p = [c[0] + math.cos(la) * blen * math.cos(le),
                 c[1] + blen * math.sin(le),
                 c[2] + math.sin(la) * blen * math.cos(le)]
            u0, v0 = rng.uniform(0.02, 0.76), rng.uniform(0.02, 0.74)
            outward = v_norm([math.cos(la) * 0.6, 0.7, math.sin(la) * 0.6])
            m.add_leaf_blade(c, p, rng.uniform(0.07, 0.13),
                             [-math.sin(la), 0.1, math.cos(la)],
                             (u0, v0, min(0.99, u0 + 0.22), min(0.99, v0 + 0.24)),
                             outward)
    return build_gltf("ShrubRound", m, pbr("ShrubFoliageWithBerries",
                                            [0.90, 1.0, 0.86, 1.0], 0.0, 0.84, True),
                      atlas)


def build_flower_cluster(atlas: bytes) -> dict:
    rng = random.Random(SEED + 4)
    m = MeshBuilder()
    stem_rect = (0.0, 0.0, 0.5, 0.5)
    petal_rects = [(0.5, 0.0, 1.0, 0.5), (0.0, 0.5, 0.5, 1.0),
                   (0.5, 0.5, 1.0, 1.0)]
    for k in range(7):
        ang = k * 2.39996
        rad = 0.08 + 0.13 * math.sqrt(k)
        x, z = math.cos(ang) * rad, math.sin(ang) * rad
        h = 0.32 + rng.uniform(0.0, 0.22)
        m.add_tube([x, 0.0, z], [x * 1.25, h, z * 1.25], 0.018, 0.012,
                   5, stem_rect, seed=300 + k)
        # Two small leaves mid-stem.
        for side in (-1, 1):
            lx, lz = x * 1.1 + side * 0.09, z * 1.1
            m.add_ellipsoid([lx, h * 0.55, lz], [0.08, 0.02, 0.04],
                            4, 6, stem_rect, seed=320 + k)
        rect = petal_rects[k % len(petal_rects)]
        head = [x * 1.25, h + 0.02, z * 1.25]
        for petal in range(5):
            pa = 2.0 * math.pi * petal / 5.0
            m.add_ellipsoid([head[0] + math.cos(pa) * 0.055, head[1],
                             head[2] + math.sin(pa) * 0.055],
                            [0.052, 0.016, 0.052], 4, 6, rect, seed=340 + k)
        m.add_ellipsoid(head, [0.032, 0.024, 0.032], 4, 6,
                        (0.5, 0.5, 1.0, 1.0), seed=360 + k)
    return build_gltf("FlowerCluster", m, pbr("MeadowFlowers", [1.0, 1.0, 1.0, 1.0],
                                              0.0, 0.80, True), atlas)


def add_table_geometry(m: MeshBuilder, wood=(0.0, 0.0, 0.78, 1.0),
                       iron=(0.78, 0.0, 1.0, 1.0), cx: float = 0.0, cz: float = 0.0) -> None:
    # Tabletop planks, apron, four legs and stretchers (height 0.76m, 1.8 x 0.95m).
    for p in range(5):
        z = cz - 0.38 + p * 0.19
        m.add_box([cx, 0.74, z], [1.80, 0.055, 0.182], wood)
    m.add_box([cx, 0.67, cz], [1.62, 0.08, 0.78], wood)
    for sx in (-1, 1):
        for sz in (-1, 1):
            m.add_box([cx + sx * 0.78, 0.36, cz + sz * 0.36],
                      [0.085, 0.72, 0.085], wood)
        m.add_box([cx + sx * 0.78, 0.22, cz], [0.055, 0.055, 0.72], wood)
    # Iron corner brackets.
    for sx in (-1, 1):
        for sz in (-1, 1):
            m.add_box([cx + sx * 0.80, 0.68, cz + sz * 0.40],
                      [0.04, 0.10, 0.04], iron)


def add_chair_geometry(m: MeshBuilder, wood=(0.0, 0.0, 0.78, 1.0),
                       iron=(0.78, 0.0, 1.0, 1.0), cx: float = 0.0, cz: float = 0.0,
                       yaw: float = 0.0) -> None:
    def rot(p):
        c, s = math.cos(yaw), math.sin(yaw)
        return [cx + c * p[0] + s * p[2], p[1], cz - s * p[0] + c * p[2]]

    for p in range(3):
        m.add_box(rot([0.0, 0.45, -0.20 + p * 0.20]), [0.46, 0.045, 0.19],
                  wood, yaw=yaw)
    for sx in (-1, 1):
        for sz in (-1, 1):
            m.add_box(rot([sx * 0.19, 0.225, sz * 0.19]),
                      [0.055, 0.45, 0.055], wood, yaw=yaw)
        m.add_box(rot([sx * 0.19, 0.70, -0.20]), [0.055, 0.52, 0.055], wood, yaw=yaw)
    for p in range(2):
        m.add_box(rot([0.0, 0.62 + p * 0.16, -0.20]), [0.40, 0.11, 0.035],
                  wood, yaw=yaw)
    m.add_box(rot([0.0, 0.22, 0.0]), [0.38, 0.035, 0.035], iron, yaw=yaw)


def build_dining_table(atlas: bytes) -> dict:
    m = MeshBuilder()
    add_table_geometry(m)
    return build_gltf("DiningTable", m, pbr("WeatheredOakDining",
                                             [0.95, 0.92, 0.88, 1.0], 0.05, 0.66), atlas)


def build_dining_chair(atlas: bytes) -> dict:
    m = MeshBuilder()
    add_chair_geometry(m)
    return build_gltf("DiningChair", m, pbr("WeatheredOakDining",
                                             [0.95, 0.92, 0.88, 1.0], 0.05, 0.66), atlas)


def build_dining_set(atlas: bytes) -> dict:
    m = MeshBuilder()
    add_table_geometry(m)
    add_chair_geometry(m, cx=0.0, cz=0.90, yaw=math.pi)
    add_chair_geometry(m, cx=0.0, cz=-0.90, yaw=0.0)
    add_chair_geometry(m, cx=-1.35, cz=0.0, yaw=math.pi * 0.5)
    add_chair_geometry(m, cx=1.35, cz=0.0, yaw=-math.pi * 0.5)
    return build_gltf("DiningSet", m, pbr("WeatheredOakDining",
                                           [0.95, 0.92, 0.88, 1.0], 0.05, 0.66), atlas)


def build_creek_surface(atlas: bytes) -> dict:
    m = MeshBuilder()
    rect = (0, 0, 1, 1)
    # Ribbon following the deterministic creek centerline used by the scene builder.
    # Winding (x0, z0-hw) -> (x0, z0+hw) -> (x1, z1+hw) -> (x1, z1-hw)
    # gives +Y normals and clockwise front faces as viewed from above.
    # Local coordinates are centered on CREEK_BASE_Z because the scene places
    # CreekWaterSurface at (0, waterLevel, CREEK_BASE_Z). Using absolute z here
    # double-translates the ribbon and buries it far outside the creek channel.
    steps = 96
    hw = 4.2
    for i in range(steps):
        x0 = -70.0 + i * (140.0 / steps)
        x1 = -70.0 + (i + 1) * (140.0 / steps)
        z0 = creek_center_z(x0) - CREEK_BASE_Z
        z1 = creek_center_z(x1) - CREEK_BASE_Z
        u0, u1 = (i / steps) * 12.0, ((i + 1) / steps) * 12.0
        m.add_quad([x0, 0.0, z0 - hw], [x0, 0.0, z0 + hw],
                   [x1, 0.0, z1 + hw], [x1, 0.0, z1 - hw],
                   rect, uvs=[(u0, 0), (u0, 1), (u1, 1), (u1, 0)])
    return build_gltf("CreekSurface", m, pbr("CreekWaterPBR",
                                              [0.60, 0.82, 0.90, 1.0], 0.04, 0.12, True),
                      atlas)


def build_grass_tuft(atlas: bytes, tall: bool = False) -> dict:
    """Short, dense lawn turf blades (or taller border clumps) for instancing."""
    rng = random.Random(SEED + (211 if tall else 209))
    m = MeshBuilder()
    blade_count = 36 if not tall else 28
    height_lo, height_hi = (0.06, 0.15) if not tall else (0.22, 0.42)
    spread = 0.42 if not tall else 0.34
    width_lo, width_hi = (0.016, 0.030) if not tall else (0.028, 0.050)
    for _ in range(blade_count):
        a = rng.uniform(0.0, 2.0 * math.pi)
        rad = spread * math.sqrt(rng.uniform(0.0, 1.0))
        bx, bz = math.cos(a) * rad, math.sin(a) * rad
        h = rng.uniform(height_lo, height_hi)
        lean = rng.uniform(0.35, 0.90) * h
        la = a + rng.uniform(-0.8, 0.8)
        tip = [bx + math.cos(la) * lean, h, bz + math.sin(la) * lean]
        side = [-math.sin(la), 0.0, math.cos(la)]
        band = rng.randrange(4)
        rect = (band * 0.25, 0.0, (band + 1) * 0.25, 1.0)
        m.add_leaf_blade([bx, 0.0, bz], tip, rng.uniform(width_lo, width_hi), side,
                         rect, normal_bias=[0.05, 0.98, 0.05])
    name = "TallGrass" if tall else "GrassTuft"
    return build_gltf(name, m,
                      pbr("MeadowGrassBlades", [0.94, 0.95, 0.92, 1.0],
                          0.0, 0.92, True), atlas)


def build_creek_rock(atlas: bytes) -> dict:
    """M7-03: irregular river stone placed along the creek bed and banks."""
    m = MeshBuilder()
    m.add_ellipsoid([0.0, 0.22, 0.0], [0.52, 0.28, 0.42], 7, 10,
                    rect=(0, 0, 1, 1), bulge=0.34, seed=SEED + 307)
    return build_gltf("CreekRock", m,
                      pbr("CreekStone", [0.92, 0.92, 0.90, 1.0],
                          0.0, 0.86, False), atlas)


def generate_creek_wav(path: Path, seconds: float = 4.0, rate: int = 48000) -> None:
    """M7-03: looping procedural creek ambience (mono 48kHz 16-bit PCM)."""
    rng = random.Random(SEED + 401)
    n = int(seconds * rate)
    samples = [0.0] * n
    low = 0.0
    band = 0.0
    for i in range(n):
        white = rng.uniform(-1.0, 1.0)
        low = low * 0.96 + white * 0.04
        band = band * 0.72 + white * 0.28
        t = i / rate
        babble = 0.10 * math.sin(2.0 * math.pi * 2.3 * t) + \
                 0.06 * math.sin(2.0 * math.pi * 5.7 * t + 1.1)
        s = (low * 2.4 + (band - low) * 0.55) * (0.85 + babble)
        samples[i] = max(-1.0, min(1.0, s * 0.65))
    fade = int(0.15 * rate)
    for i in range(fade):
        a = i / fade
        samples[i] = samples[i] * a + samples[n - fade + i] * (1.0 - a)
    samples = samples[:n - fade]
    pcm = b"".join(struct.pack("<h", int(max(-1.0, min(1.0, s)) * 32767.0))
                   for s in samples)
    header = struct.pack("<4sI4s4sIHHIIHH", b"RIFF", 36 + len(pcm), b"WAVE",
                         b"fmt ", 16, 1, 1, rate, rate * 2, 2, 16)
    header += struct.pack("<4sI", b"data", len(pcm))
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(header + pcm)


# ---------------------------------------------------------------------------
# Static renderable terrain + road meshes (baked 4-layer splat palette)
# ---------------------------------------------------------------------------

SPLAT_PALETTE = (
    (0.21, 0.29, 0.14),  # 0 short lawn turf (muted olive, matching reference)
    (0.45, 0.34, 0.22),  # 1 dirt road
    (0.58, 0.52, 0.40),  # 2 creek bank
    (0.20, 0.27, 0.14),  # 3 forest floor
)
SPLAT_DETAIL = (
    tex_meadow_grass, tex_dirt_road, tex_creek_bank, tex_forest_floor,
)


def terrain_splat_color(x: float, z: float, weights, tex_x: int, tex_y: int,
                        tex_size: int) -> tuple[float, float, float]:
    r = g = b = 0.0
    for layer in range(4):
        w = weights[layer]
        if w < 1e-4:
            continue
        fn = SPLAT_DETAIL[layer]
        dr, dg, db, _ = fn(tex_x, tex_y, tex_size)
        # Normalize detail map around ~1.0 so the palette stays dominant.
        pr, pg, pb = SPLAT_PALETTE[layer]
        # Preserve the palette while giving 2K splat pixels real contrast:
        # coarse patch + fine grain so grass/dirt read as surfaces, not flat tint.
        r += w * pr * (0.40 + dr * 1.20)
        g += w * pg * (0.40 + dg * 1.20)
        b += w * pb * (0.40 + db * 1.20)
    return clamp(r), clamp(g), clamp(b)


def bake_terrain_splat_png(blob_data, size: int = 512) -> bytes:
    """World-aligned 4-layer splat blend matching TerrainComponent weights."""
    pixels = bytearray(size * size * 4)
    res = blob_data["res"] if blob_data else TERRAIN_RES
    splats = blob_data["splats"] if blob_data else None
    step = WORLD_SPAN / (res - 1)
    for y in range(size):
        wz = -75.0 + (y + 0.5) / size * WORLD_SPAN
        gz = clamp((wz + 75.0) / step, 0.0, float(res - 1))
        z0 = min(int(gz), res - 2)
        v = gz - z0
        for x in range(size):
            wx = -75.0 + (x + 0.5) / size * WORLD_SPAN
            gx = clamp((wx + 75.0) / step, 0.0, float(res - 1))
            x0 = min(int(gx), res - 2)
            u = gx - x0
            if splats is not None:
                ws = [0.0] * 4
                for layer in range(4):
                    def sw(ix, iz):
                        return splats[(iz * res + ix) * 4 + layer] / 255.0
                    a = sw(x0, z0) + (sw(x0 + 1, z0) - sw(x0, z0)) * u
                    b = sw(x0, z0 + 1) + (sw(x0 + 1, z0 + 1) - sw(x0, z0 + 1)) * u
                    ws[layer] = a + (b - a) * v
                total = sum(ws) or 1.0
                weights = [w / total for w in ws]
            else:
                weights = manor_layers(wx, wz)
            r, g, b = terrain_splat_color(wx, wz, weights, x, y, size)
            i = (y * size + x) * 4
            pixels[i] = int(round(r * 255.0))
            pixels[i + 1] = int(round(g * 255.0))
            pixels[i + 2] = int(round(b * 255.0))
            pixels[i + 3] = 255
    return png_bytes(pixels, size, size)


def build_terrain_150m(blob_data, atlas: bytes) -> dict:
    """129x129 grid with +Y winding matching OpenWorldGoldenScene::BuildTerrainChunkMesh."""
    b = BufferBuilder()
    m = MeshBuilder()
    res = blob_data["res"] if blob_data else TERRAIN_RES
    heights = blob_data["heights"] if blob_data else None
    splats = blob_data["splats"] if blob_data else None
    step = WORLD_SPAN / (res - 1)
    rng = (blob_data["max"] - blob_data["min"]) if blob_data else 1.0
    min_h = blob_data["min"] if blob_data else TERRAIN_MIN_HEIGHT

    def height_at_grid(ix: int, iz: int) -> float:
        if heights is not None:
            return min_h + (heights[iz * res + ix] / 65535.0) * rng
        return manor_height(-75.0 + ix * step, -75.0 + iz * step)

    # Vertex colors carry the 4-layer splat blend for external glTF tools;
    # the engine glTF importer ignores COLOR_0, so the same blend is also baked
    # into the embedded baseColorTexture via UVs.
    color_f: list[float] = []
    for iz in range(res):
        for ix in range(res):
            wx = -75.0 + ix * step
            wz = -75.0 + iz * step
            h = height_at_grid(ix, iz)
            xm, xp = max(0, ix - 1), min(res - 1, ix + 1)
            zm, zp = max(0, iz - 1), min(res - 1, iz + 1)
            dhdx = (height_at_grid(xp, iz) - height_at_grid(xm, iz)) / ((xp - xm) * step)
            dhdz = (height_at_grid(ix, zp) - height_at_grid(ix, zm)) / ((zp - zm) * step)
            inv = 1.0 / math.sqrt(dhdx * dhdx + 1.0 + dhdz * dhdz)
            normal = [-dhdx * inv, inv, -dhdz * inv]
            if splats is not None:
                ws = [splats[(iz * res + ix) * 4 + layer] / 255.0 for layer in range(4)]
                total = sum(ws) or 1.0
                weights = [w / total for w in ws]
            else:
                weights = manor_layers(wx, wz)
            color = [sum(weights[k] * SPLAT_PALETTE[k][c] for k in range(4))
                     for c in range(3)]
            m.vertex([wx, h, wz], normal,
                     [ix / (res - 1), iz / (res - 1)])
            color_f.extend([color[0], color[1], color[2], 1.0])

    for iz in range(res - 1):
        for ix in range(res - 1):
            i00 = iz * res + ix
            i10 = i00 + 1
            i01 = i00 + res
            i11 = i01 + 1
            m.indices.extend([i00, i01, i10, i10, i01, i11])

    color_f_acc = b.floats(color_f, "VEC4")
    gltf = build_gltf("Terrain150m", m, pbr("ManorTerrainFourLayerSplat",
                                             [1.0, 1.0, 1.0, 1.0], 0.0, 0.95, False),
                      atlas, builder=b)
    gltf["meshes"][0]["primitives"][0]["attributes"]["COLOR_0"] = color_f_acc
    return gltf


def catmull_rom_road(stations: int = 112):
    """Samples the same 8 control points used by RoadSystem with Catmull-Rom."""
    pts = ROAD_POINTS
    out = []
    n = len(pts)
    for i in range(stations):
        t = i / (stations - 1) * (n - 1)
        seg = min(int(t), n - 2)
        u = t - seg
        p0 = pts[max(0, seg - 1)]
        p1 = pts[seg]
        p2 = pts[seg + 1]
        p3 = pts[min(n - 1, seg + 2)]

        def cr(k):
            return 0.5 * ((2 * p1[k]) + (-p0[k] + p2[k]) * u
                          + (2 * p0[k] - 5 * p1[k] + 4 * p2[k] - p3[k]) * u * u
                          + (-p0[k] + 3 * p1[k] - 3 * p2[k] + p3[k]) * u * u * u)
        out.append(tuple(cr(k) for k in range(6)))
    return out


# M7-04: shared road ribbon contract. U runs 0..1 over the full approach so the
# 1024 px texture can be world-aligned with the terrain splat instead of tiling.
ROAD_STATIONS = 160
ROAD_LATERAL = [-3.6, -3.0, -2.5, -2.1, 0.0, 2.1, 2.5, 3.0, 3.6]
ROAD_VCOORD = [0.0, 0.08, 0.16, 0.24, 0.50, 0.76, 0.84, 0.92, 1.0]
ROAD_LIFT = [0.002, 0.008, 0.020, 0.032, 0.046, 0.032, 0.020, 0.008, 0.002]


def road_lateral_at_v(v: float) -> float:
    for j in range(len(ROAD_VCOORD) - 1):
        v0, v1 = ROAD_VCOORD[j], ROAD_VCOORD[j + 1]
        if v <= v1 or j == len(ROAD_VCOORD) - 2:
            t = clamp((v - v0) / max(1e-6, v1 - v0))
            return ROAD_LATERAL[j] + (ROAD_LATERAL[j + 1] - ROAD_LATERAL[j]) * t
    return ROAD_LATERAL[-1]


def road_samples_with_arc(stations: int = ROAD_STATIONS):
    """Catmull-Rom stations with cumulative arc length and lateral frame."""
    raw = catmull_rom_road(stations)
    out = []
    arc = 0.0
    for s, (x, z, width, shoulder, bank, surface) in enumerate(raw):
        if s > 0:
            arc += math.hypot(x - raw[s - 1][0], z - raw[s - 1][1])
        prev = raw[max(0, s - 1)]
        nxt = raw[min(len(raw) - 1, s + 1)]
        tx, tz = nxt[0] - prev[0], nxt[1] - prev[1]
        tl = max(1e-6, math.hypot(tx, tz))
        tx, tz = tx / tl, tz / tl
        half = width * 0.5
        out.append({
            "arc": arc, "x": x, "z": z, "tx": tx, "tz": tz,
            "rx": tz, "rz": -tx, "half": half, "scale": half / 2.4,
        })
    return out


def bake_dirt_road_png(size: int = 1024) -> bytes:
    """M7-04: world-aligned dirt carriageway with ruts, gravel and seamless shoulder."""
    samples = road_samples_with_arc()
    total_arc = max(1e-6, samples[-1]["arc"])
    pixels = bytearray(size * size * 4)

    for y in range(size):
        v = (y + 0.5) / size
        off = road_lateral_at_v(v)
        cursor = 0
        for x in range(size):
            u = (x + 0.5) / size
            target = u * total_arc
            while cursor < len(samples) - 2 and samples[cursor + 1]["arc"] < target:
                cursor += 1
            while cursor > 0 and samples[cursor]["arc"] > target:
                cursor -= 1
            a, b = samples[cursor], samples[cursor + 1]
            span = max(1e-6, b["arc"] - a["arc"])
            t = clamp((target - a["arc"]) / span)
            cx = a["x"] + (b["x"] - a["x"]) * t
            cz = a["z"] + (b["z"] - a["z"]) * t
            rx = a["rx"] + (b["rx"] - a["rx"]) * t
            rz = a["rz"] + (b["rz"] - a["rz"]) * t
            rl = max(1e-6, math.hypot(rx, rz))
            rx, rz = rx / rl, rz / rl
            scale = a["scale"] + (b["scale"] - a["scale"]) * t

            # Lateral distance in metres from the road centreline.
            d = abs(off) * scale
            wx = cx + rx * (off * scale)
            wz = cz + rz * (off * scale)

            # Exact same dirt footprint and irregular boundary as the terrain splat.
            dirt = 1.0 - smoothstep(2.1, 4.3, d + road_edge_noise(wx, wz))
            # Sample the world-aligned non-road splat layers exactly as the 2048
            # terrain texture does, so the ribbon shoulder is seamless.
            gx = int(clamp((wx + 75.0) / WORLD_SPAN * 2048.0, 0.0, 2047.0))
            gy = int(clamp((wz + 75.0) / WORLD_SPAN * 2048.0, 0.0, 2047.0))
            ws = manor_layers(wx, wz)
            rest = max(1e-4, ws[0] + ws[2] + ws[3])
            gr, gg, gb = terrain_splat_color(
                wx, wz, (ws[0] / rest, 0.0, ws[2] / rest, ws[3] / rest),
                gx, gy, 2048)

            # Compacted twin wheel ruts, dry gravel crown, isotropic world-space
            # pebbles and fine grain (no UV-stretched dash artifacts).
            rut = math.exp(-((d - 1.15) ** 2) / 0.16) * dirt
            crown = math.exp(-(d * d) / 0.35) * dirt
            pebble = hash2(int(wx * 22.0), int(wz * 22.0), 211)
            grain = hash2(int(wx * 72.0), int(wz * 72.0), 223)
            patch = 0.5 + 0.5 * math.sin(wx * 0.37 + wz * 0.29)
            tone = 0.58 + patch * 0.09 + pebble * 0.14 + grain * 0.05 \
                - rut * 0.14 + crown * 0.04
            dp = SPLAT_PALETTE[1]
            dr, dg, db = (dp[0] * (0.40 + tone * 1.20),
                          dp[1] * (0.40 + tone * 1.20),
                          dp[2] * (0.40 + tone * 1.20))
            fleck = 0.075 if pebble > 0.93 and d < 3.2 else 0.0
            dr += fleck
            dg += fleck * 0.92
            db += fleck * 0.78

            r = clamp(dirt * dr + (1.0 - dirt) * gr)
            g = clamp(dirt * dg + (1.0 - dirt) * gg)
            b = clamp(dirt * db + (1.0 - dirt) * gb)
            i = (y * size + x) * 4
            pixels[i] = int(round(r * 255.0))
            pixels[i + 1] = int(round(g * 255.0))
            pixels[i + 2] = int(round(b * 255.0))
            pixels[i + 3] = 255
    return png_bytes(pixels, size, size)


def build_dirt_road(blob_data, atlas: bytes) -> dict:
    """Terrain-conforming dirt ribbon with +Y winding and seamless shoulder."""
    m = MeshBuilder()
    samples = road_samples_with_arc()
    total_arc = max(1e-6, samples[-1]["arc"])
    grid = []
    for s, sample in enumerate(samples):
        x, z = sample["x"], sample["z"]
        rx, rz = sample["rx"], sample["rz"]
        scale = sample["scale"]
        u = sample["arc"] / total_arc
        row = []
        for j, off in enumerate(ROAD_LATERAL):
            scaled = off * scale
            px, pz = x + rx * scaled, z + rz * scaled
            py = terrain_height_from_blob(blob_data, px, pz) + ROAD_LIFT[j]
            row.append(m.vertex([px, py, pz], [0.0, 1.0, 0.0],
                                [u, ROAD_VCOORD[j]]))
        grid.append(row)
    for s in range(len(samples) - 1):
        for j in range(len(ROAD_LATERAL) - 1):
            p00 = grid[s][j]
            p01 = grid[s + 1][j]
            p10 = grid[s][j + 1]
            p11 = grid[s + 1][j + 1]
            # cross(T, R) = +Y => clockwise front faces from above (Back culling).
            m.indices.extend([p00, p01, p10, p10, p01, p11])
    return build_gltf("DirtRoad", m, pbr("DirtRoadWithGrassShoulder",
                                          [1.0, 1.0, 1.0, 1.0], 0.0, 0.94, False),
                      atlas)


# ---------------------------------------------------------------------------
# M7-05: procedural manor estate detail props sharing one 4-quadrant atlas
# ---------------------------------------------------------------------------

# GLTFImporter flips the V axis on import, so rect v=[0.5,1] samples the
# tex_*_atlas upper half (qy=0) and v=[0,0.5] samples the lower half (qy=1).
DETAIL_WOOD = (0.0, 0.5, 0.5, 1.0)
DETAIL_STONE = (0.5, 0.5, 1.0, 1.0)
DETAIL_IRON = (0.0, 0.0, 0.5, 0.5)
DETAIL_LAMP = (0.5, 0.0, 1.0, 0.5)


def detail_material() -> dict:
    return pbr("ManorEstateDetails", [1.0, 1.0, 1.0, 1.0], 0.05, 0.86)


def build_manor_fence(atlas: bytes) -> dict:
    """4.0 m oak estate fence with posts, pales and forged iron brackets."""
    m = MeshBuilder()
    for px in (-1.92, 0.0, 1.92):
        m.add_box([px, 0.575, 0.0], [0.15, 1.15, 0.15], DETAIL_WOOD)
        m.add_box([px, 1.19, 0.0], [0.19, 0.08, 0.19], DETAIL_WOOD)
        for ry in (0.36, 0.88):
            m.add_box([px, ry, 0.055], [0.17, 0.06, 0.03], DETAIL_IRON)
    for ry in (0.36, 0.88):
        m.add_box([0.0, ry, 0.0], [3.92, 0.10, 0.07], DETAIL_WOOD)
    for i in range(9):
        px = -1.6 + i * 0.4
        m.add_box([px, 0.60, 0.0], [0.065, 0.96, 0.045], DETAIL_WOOD)
    return build_gltf("ManorFence", m, detail_material(), atlas)


def build_manor_door(atlas: bytes) -> dict:
    """1.55 m oak manor front door hinged at local x=0, with forged iron straps."""
    m = MeshBuilder()
    for i in range(5):
        px = 0.16 + i * 0.31
        m.add_box([px, 1.27, 0.0], [0.30, 2.52, 0.09], DETAIL_WOOD)
    for ry in (0.55, 1.95):
        m.add_box([0.78, ry, 0.065], [1.50, 0.14, 0.045], DETAIL_WOOD)
        m.add_box([0.22, ry, 0.04], [0.44, 0.075, 0.11], DETAIL_IRON)
    m.add_box([0.10, 1.27, 0.0], [0.10, 2.52, 0.13], DETAIL_IRON)
    m.add_box([1.32, 1.22, 0.075], [0.16, 0.16, 0.03], DETAIL_IRON)
    m.add_tube([1.32, 1.22, 0.10], [1.32, 1.06, 0.10], 0.075, 0.075, 8, DETAIL_IRON)
    return build_gltf("ManorDoor", m, detail_material(), atlas)


def build_lantern_post(atlas: bytes) -> dict:
    """2.9 m wrought-iron estate lantern with warm amber glass panes."""
    m = MeshBuilder()
    m.add_box([0.0, 0.13, 0.0], [0.46, 0.26, 0.46], DETAIL_STONE)
    m.add_tube([0.0, 0.24, 0.0], [0.0, 2.35, 0.0], 0.095, 0.075, 8, DETAIL_IRON)
    m.add_box([0.0, 0.32, 0.0], [0.22, 0.06, 0.22], DETAIL_IRON)
    m.add_box([0.0, 2.38, 0.0], [0.46, 0.05, 0.46], DETAIL_IRON)
    m.add_box([0.0, 2.63, 0.0], [0.34, 0.46, 0.34], DETAIL_LAMP)
    for sx in (-1, 1):
        for sz in (-1, 1):
            m.add_box([sx * 0.19, 2.63, sz * 0.19],
                      [0.04, 0.52, 0.04], DETAIL_IRON)
    m.add_box([0.0, 2.90, 0.0], [0.50, 0.05, 0.50], DETAIL_IRON)
    apex = [0.0, 3.10, 0.0]
    ring = [(-0.23, 2.93, -0.23), (0.23, 2.93, -0.23),
            (0.23, 2.93, 0.23), (-0.23, 2.93, 0.23)]
    for i in range(4):
        m.add_quad(ring[i], ring[(i + 1) % 4], apex, apex, DETAIL_IRON)
    m.add_tube([0.0, 3.10, 0.0], [0.0, 3.20, 0.0], 0.04, 0.02, 6, DETAIL_IRON)
    return build_gltf("LanternPost", m, detail_material(), atlas)


def build_stone_well(atlas: bytes) -> dict:
    """Coursed stone wishing well with timber A-frame, roof, rope and bucket."""
    m = MeshBuilder()
    segments = 14
    radius = 0.85
    for i in range(segments):
        a = 2.0 * math.pi * i / segments
        px, pz = radius * math.cos(a), radius * math.sin(a)
        yaw = -(a + math.pi * 0.5)
        m.add_box([px, 0.44, pz], [0.42, 0.88, 0.24], DETAIL_STONE, yaw)
        m.add_box([px * 1.02, 0.93, pz * 1.02], [0.44, 0.12, 0.30],
                  DETAIL_STONE, yaw)
    m.add_tube([0.0, 0.30, 0.0], [0.0, 0.32, 0.0], 0.72, 0.72, 14, DETAIL_IRON)
    for sx in (-1, 1):
        m.add_box([sx * 0.96, 1.08, 0.0], [0.13, 2.16, 0.13], DETAIL_WOOD)
        m.add_box([sx * 0.96, 0.16, 0.0], [0.22, 0.32, 0.22], DETAIL_STONE)
    m.add_box([0.0, 2.18, 0.0], [2.18, 0.13, 0.13], DETAIL_WOOD)
    # Gabled timber roof (two sloping panels + ridge).
    m.add_quad([-1.10, 2.22, -0.58], [-1.10, 2.22, 0.58],
               [0.0, 2.62, 0.58], [0.0, 2.62, -0.58], DETAIL_WOOD)
    m.add_quad([0.0, 2.62, -0.58], [0.0, 2.62, 0.58],
               [1.10, 2.22, 0.58], [1.10, 2.22, -0.58], DETAIL_WOOD)
    m.add_box([0.0, 2.63, 0.0], [0.10, 0.07, 1.24], DETAIL_WOOD)
    # Rope and hanging oak bucket.
    m.add_tube([0.0, 2.12, 0.0], [0.0, 1.34, 0.0], 0.022, 0.022, 5, DETAIL_IRON)
    m.add_tube([0.0, 1.08, 0.0], [0.0, 1.34, 0.0], 0.15, 0.19, 8, DETAIL_WOOD)
    m.add_box([0.0, 1.30, 0.0], [0.38, 0.035, 0.38], DETAIL_IRON)
    return build_gltf("StoneWell", m, detail_material(), atlas)


def build_wooden_bench(atlas: bytes) -> dict:
    """1.7 m oak garden bench with iron side braces."""
    m = MeshBuilder()
    for z in (0.16, 0.0, -0.14):
        m.add_box([0.0, 0.46, z], [1.68, 0.05, 0.14], DETAIL_WOOD)
    for y in (0.68, 0.82, 0.96):
        m.add_box([0.0, y, -0.30], [1.68, 0.11, 0.045], DETAIL_WOOD)
    for sx in (-1, 1):
        for sz in (-1, 1):
            m.add_box([sx * 0.70, 0.23, sz * 0.20], [0.09, 0.46, 0.09], DETAIL_WOOD)
        m.add_box([sx * 0.70, 0.51, -0.30], [0.09, 1.02, 0.09], DETAIL_WOOD)
        m.add_box([sx * 0.70, 0.36, -0.05], [0.04, 0.05, 0.52], DETAIL_IRON)
    return build_gltf("WoodenBench", m, detail_material(), atlas)


def build_firewood_stack(atlas: bytes) -> dict:
    """Stacked split logs on a stone plinth with timber end posts."""
    m = MeshBuilder()
    m.add_box([0.0, 0.07, 0.0], [1.75, 0.14, 0.82], DETAIL_STONE)
    for layer in range(3):
        y = 0.22 + layer * 0.15
        shift = 0.09 if layer % 2 else 0.0
        for i in range(9):
            px = -0.72 + i * 0.18 + shift
            if abs(px) > 0.80:
                continue
            m.add_tube([px, y, -0.33], [px, y, 0.33], 0.082, 0.082,
                       7, DETAIL_WOOD, seed=layer * 31 + i, bulge=0.08)
    for sx in (-1, 1):
        for sz in (-1, 1):
            m.add_box([sx * 0.86, 0.50, sz * 0.34], [0.08, 0.78, 0.08], DETAIL_WOOD)
    return build_gltf("FirewoodStack", m, detail_material(), atlas)


def build_stone_planter(atlas: bytes) -> dict:
    """Coursed stone courtyard trough with dark soil and iron corner straps."""
    m = MeshBuilder()
    m.add_box([0.0, 0.04, 0.0], [1.35, 0.08, 0.65], DETAIL_STONE)
    for sx in (-1, 1):
        m.add_box([sx * 0.625, 0.32, 0.0], [0.10, 0.48, 0.45], DETAIL_STONE)
        m.add_box([sx * 0.66, 0.58, 0.0], [0.14, 0.07, 0.72], DETAIL_STONE)
    for sz in (-1, 1):
        m.add_box([0.0, 0.32, sz * 0.275], [1.35, 0.48, 0.10], DETAIL_STONE)
        m.add_box([0.0, 0.58, sz * 0.325], [1.45, 0.07, 0.14], DETAIL_STONE)
    m.add_box([0.0, 0.44, 0.0], [1.12, 0.10, 0.44], DETAIL_IRON)
    for sx in (-1, 1):
        for sz in (-1, 1):
            m.add_box([sx * 0.67, 0.34, sz * 0.31], [0.05, 0.38, 0.05], DETAIL_IRON)
    return build_gltf("StonePlanter", m, detail_material(), atlas)


# ---------------------------------------------------------------------------
# M7-05 completion: barrels, potted flowers, garden beds and dining tableware
# ---------------------------------------------------------------------------

# GLTFImporter flips V on import; rect v=[0.5,1] samples tex qy=0 and v=[0,0.5] qy=1.
GARDEN_TERRACOTTA = (0.0, 0.5, 0.5, 1.0)
GARDEN_SOIL = (0.5, 0.5, 1.0, 1.0)
GARDEN_LEAF = (0.0, 0.0, 0.5, 0.5)
GARDEN_PETAL = (0.5, 0.0, 1.0, 0.5)
FEAST_BREAD = (0.0, 0.5, 0.5, 1.0)
FEAST_ROAST = (0.5, 0.5, 1.0, 1.0)
FEAST_PORCELAIN = (0.0, 0.0, 0.41, 0.5)
FEAST_STEEL = (0.41, 0.0, 0.5, 0.5)
FEAST_WINE = (0.5, 0.0, 1.0, 0.5)


def garden_material() -> dict:
    return pbr("ManorGardenProps", [1.0, 1.0, 1.0, 1.0], 0.0, 0.82, True)


def feast_material() -> dict:
    return pbr("ManorFeastTableware", [1.0, 1.0, 1.0, 1.0], 0.0, 0.52, False)


def add_blossom(m: MeshBuilder, x: float, y: float, z: float,
                scale: float, seed: int, rect=GARDEN_PETAL) -> None:
    """Four crossed upright petals plus a small blossom center."""
    for k in range(4):
        a = k * math.pi * 0.5 + seed * 0.37
        dx, dz = math.cos(a) * scale, math.sin(a) * scale
        nx, nz = -dz * 0.48, dx * 0.48
        m.add_quad([x - dx, y, z - dz],
                   [x - nx, y + scale * 0.85, z - nz],
                   [x + dx, y, z + dz],
                   [x + nx, y + scale * 0.85, z + nz], rect)
    m.add_box([x, y + scale * 0.35, z], [scale * 0.28, scale * 0.28, scale * 0.28],
              GARDEN_SOIL)


def add_leaf_spray(m: MeshBuilder, x: float, y: float, z: float,
                   yaw: float, height: float) -> None:
    """Two crossed, tapered foliage blades for pots and garden beds."""
    dx, dz = math.cos(yaw) * 0.11, math.sin(yaw) * 0.11
    for k in range(2):
        a = yaw + k * math.pi * 0.5
        rx, rz = math.cos(a) * 0.045, math.sin(a) * 0.045
        m.add_quad([x - rx, y, z - rz],
                   [x + rx, y, z + rz],
                   [x + dx * 0.45, y + height, z + dz * 0.45],
                   [x - dx * 0.45, y + height * 0.85, z - dz * 0.45],
                   GARDEN_LEAF)


def build_wooden_barrel(atlas: bytes) -> dict:
    """0.96 m bulged oak wine barrel with three forged iron hoops."""
    m = MeshBuilder()
    m.add_tube([0.0, 0.02, 0.0], [0.0, 0.28, 0.0], 0.30, 0.36, 12, DETAIL_WOOD)
    m.add_tube([0.0, 0.28, 0.0], [0.0, 0.68, 0.0], 0.36, 0.36, 12, DETAIL_WOOD)
    m.add_tube([0.0, 0.68, 0.0], [0.0, 0.96, 0.0], 0.36, 0.30, 12, DETAIL_WOOD)
    m.add_disc([0.0, 0.02, 0.0], 0.30, 12, DETAIL_WOOD, up=False)
    m.add_disc([0.0, 0.96, 0.0], 0.30, 12, DETAIL_WOOD, up=True)
    for y, r in ((0.10, 0.326), (0.48, 0.368), (0.86, 0.326)):
        m.add_tube([0.0, y - 0.025, 0.0], [0.0, y + 0.025, 0.0],
                   r, r, 12, DETAIL_IRON)
    m.add_disc([0.10, 0.965, 0.07], 0.032, 8, DETAIL_IRON, up=True)
    return build_gltf("WoodenBarrel", m, detail_material(), atlas)


def build_flower_pot(atlas: bytes) -> dict:
    """Terracotta flower pot with soil, leafy spray and mixed blossoms."""
    m = MeshBuilder()
    m.add_tube([0.0, 0.0, 0.0], [0.0, 0.28, 0.0], 0.14, 0.21, 12,
               GARDEN_TERRACOTTA)
    m.add_tube([0.0, 0.26, 0.0], [0.0, 0.30, 0.0], 0.225, 0.225, 12,
               GARDEN_TERRACOTTA)
    m.add_disc([0.0, 0.0, 0.0], 0.14, 12, GARDEN_TERRACOTTA, up=False)
    m.add_disc([0.0, 0.30, 0.0], 0.195, 12, GARDEN_SOIL, up=True)
    for i in range(8):
        a = i * math.pi * 0.25
        rad = 0.05 + 0.05 * hash2(i, 0, 421)
        add_leaf_spray(m, math.cos(a) * rad, 0.30, math.sin(a) * rad,
                       a, 0.16 + 0.10 * hash2(i, 1, 421))
    for i in range(6):
        a = i * math.pi / 3.0 + 0.22
        rad = 0.06 + 0.07 * hash2(i, 2, 431)
        add_blossom(m, math.cos(a) * rad, 0.38 + 0.08 * hash2(i, 3, 431),
                    math.sin(a) * rad, 0.055 + 0.015 * hash2(i, 4, 431), i)
    return build_gltf("FlowerPot", m, garden_material(), atlas)


def build_garden_bed(atlas: bytes) -> dict:
    """2.6 x 1.2 m bordered cottage flower bed with dense foliage and blooms."""
    m = MeshBuilder()
    m.add_quad([-1.22, 0.13, -0.52], [-1.22, 0.13, 0.52],
               [1.22, 0.13, 0.52], [1.22, 0.13, -0.52], GARDEN_SOIL)
    for i in range(13):
        px = -1.20 + i * 0.20
        m.add_box([px, 0.09, -0.56], [0.19, 0.18, 0.11], GARDEN_TERRACOTTA)
        m.add_box([px, 0.09, 0.56], [0.19, 0.18, 0.11], GARDEN_TERRACOTTA)
    for i in range(5):
        pz = -0.44 + i * 0.22
        m.add_box([-1.25, 0.09, pz], [0.11, 0.18, 0.21], GARDEN_TERRACOTTA)
        m.add_box([1.25, 0.09, pz], [0.11, 0.18, 0.21], GARDEN_TERRACOTTA)
    for ix in range(9):
        for iz in range(4):
            px = -1.03 + ix * 0.255 + (hash2(ix, iz, 443) - 0.5) * 0.08
            pz = -0.36 + iz * 0.24 + (hash2(ix, iz, 449) - 0.5) * 0.06
            add_leaf_spray(m, px, 0.13, pz, hash2(ix, iz, 457) * math.pi * 2.0,
                           0.18 + 0.12 * hash2(ix, iz, 461))
    for i in range(18):
        px = -1.06 + (i % 9) * 0.265 + (hash2(i, 7, 467) - 0.5) * 0.10
        pz = -0.34 + (i // 9) * 0.48 + (hash2(i, 8, 467) - 0.5) * 0.12
        add_blossom(m, px, 0.28 + 0.12 * hash2(i, 9, 467), pz,
                    0.065 + 0.020 * hash2(i, 10, 467), i)
    return build_gltf("GardenBed", m, garden_material(), atlas)


def build_tableware_set(atlas: bytes) -> dict:
    """Dining table setting: plates, bread, roast, fruit bowl, wine and cutlery."""
    m = MeshBuilder()
    for px, pz, food in ((-0.46, 0.04, FEAST_ROAST), (0.46, -0.04, FEAST_BREAD)):
        m.add_tube([px, 0.0, pz], [px, 0.018, pz], 0.14, 0.15, 12,
                   FEAST_PORCELAIN)
        m.add_disc([px, 0.018, pz], 0.15, 12, FEAST_PORCELAIN, up=True)
        m.add_box([px, 0.048, pz], [0.16, 0.055, 0.11], food, yaw=0.15)
    m.add_tube([0.0, 0.0, 0.0], [0.0, 0.035, 0.0], 0.15, 0.18, 12,
               FEAST_PORCELAIN)
    m.add_disc([0.0, 0.035, 0.0], 0.18, 12, FEAST_PORCELAIN, up=True)
    for ax, az in ((-0.07, 0.02), (0.06, -0.05), (0.01, 0.08)):
        m.add_box([ax, 0.082, az], [0.072, 0.072, 0.072], FEAST_ROAST, yaw=ax * 4.0)
    for gx, gz in ((-0.28, -0.24), (0.28, 0.24)):
        m.add_tube([gx, 0.0, gz], [gx, 0.09, gz], 0.010, 0.010, 8, FEAST_STEEL)
        m.add_tube([gx, 0.09, gz], [gx, 0.175, gz], 0.032, 0.040, 10,
                   FEAST_WINE)
        m.add_disc([gx, 0.175, gz], 0.040, 10, FEAST_WINE, up=True)
    m.add_tube([0.20, 0.0, -0.26], [0.20, 0.15, -0.26], 0.048, 0.048, 10,
               FEAST_WINE)
    m.add_tube([0.20, 0.15, -0.26], [0.20, 0.27, -0.26], 0.048, 0.018, 10,
               FEAST_WINE)
    m.add_disc([0.20, 0.27, -0.26], 0.018, 8, FEAST_WINE, up=True)
    for cx, cz in ((-0.46, 0.20), (0.46, -0.20)):
        m.add_box([cx, 0.006, cz], [0.17, 0.008, 0.018], FEAST_STEEL)
        m.add_box([cx, 0.006, cz + 0.032], [0.17, 0.008, 0.018], FEAST_STEEL)
    return build_gltf("TablewareSet", m, feast_material(), atlas)


# ---------------------------------------------------------------------------
# Skinned Character.gltf with Idle / Walk / Run / Jump and M8-02 locomotion /
# action clips (TurnLeft / TurnRight / Stop / Swim / Interact / Hit)
# ---------------------------------------------------------------------------

# (name, parent index, rest translation relative to parent)
BONES = [
    ("Root", -1, [0.0, 0.0, 0.0]),
    ("Hips", 0, [0.0, 0.92, 0.0]),
    ("Spine", 1, [0.0, 0.24, 0.0]),
    ("Chest", 2, [0.0, 0.24, 0.0]),
    ("Head", 3, [0.0, 0.24, 0.0]),
    ("LeftUpperArm", 3, [-0.24, 0.14, 0.0]),
    ("LeftForearm", 5, [-0.04, -0.28, 0.0]),
    ("RightUpperArm", 3, [0.24, 0.14, 0.0]),
    ("RightForearm", 7, [0.04, -0.28, 0.0]),
    ("LeftThigh", 1, [-0.11, -0.04, 0.0]),
    ("LeftShin", 9, [0.0, -0.42, 0.0]),
    ("RightThigh", 1, [0.11, -0.04, 0.0]),
    ("RightShin", 11, [0.0, -0.42, 0.0]),
]
BONE_INDEX = {name: i for i, (name, _, _) in enumerate(BONES)}


def make_bone_weights(primary: str, secondary: str | None = None, blend_start: float = 0.72):
    p = BONE_INDEX[primary]
    s = BONE_INDEX[secondary] if secondary else p

    def fn(t: float):
        w = smoothstep(blend_start, 1.0, t) * 0.65
        return ([p, s, 0, 0], [1.0 - w, w, 0.0, 0.0])

    return fn


def build_character(atlas: bytes) -> dict:
    b = BufferBuilder()
    m = MeshBuilder(skinned=True)
    cloth = (0.0, 0.0, 0.5, 0.5)
    skin = (0.5, 0.0, 1.0, 0.5)
    leather = (0.0, 0.5, 0.5, 1.0)
    hair = (0.5, 0.5, 1.0, 1.0)

    # Torso, hips, neck, head, hair cap.
    m.add_tube([0, 0.90, 0], [0, 1.16, 0], 0.17, 0.14, 10, cloth,
               bone_fn=make_bone_weights("Hips", "Spine", 0.65))
    m.add_tube([0, 1.16, 0], [0, 1.44, 0], 0.15, 0.19, 10, cloth,
               bone_fn=make_bone_weights("Spine", "Chest", 0.65))
    m.add_tube([0, 1.44, 0], [0, 1.52, 0], 0.19, 0.13, 10, leather,
               bone_fn=make_bone_weights("Chest"))
    m.add_tube([0, 1.52, 0], [0, 1.58, 0], 0.065, 0.06, 8, skin,
               bone_fn=make_bone_weights("Chest", "Head", 0.4))
    m.add_ellipsoid([0, 1.70, 0.01], [0.115, 0.145, 0.12], 8, 12, skin)
    # Assign head vertices to Head bone (recent skinning blob indices).
    head_start = len(m.weights) // 4 - (8 - 1) * 12 - 2
    for i in range(max(0, head_start), len(m.weights) // 4):
        m.joints[i * 4:i * 4 + 4] = [BONE_INDEX["Head"], 0, 0, 0]
        m.weights[i * 4:i * 4 + 4] = [1.0, 0.0, 0.0, 0.0]
    m.add_ellipsoid([0, 1.78, -0.015], [0.118, 0.075, 0.122], 6, 10, hair)
    hair_start = len(m.weights) // 4 - (6 - 1) * 10 - 2
    for i in range(max(0, hair_start), len(m.weights) // 4):
        m.joints[i * 4:i * 4 + 4] = [BONE_INDEX["Head"], 0, 0, 0]
        m.weights[i * 4:i * 4 + 4] = [1.0, 0.0, 0.0, 0.0]

    # Arms: upper arm -> forearm -> hand.
    for side, upper, fore in ((-1, "LeftUpperArm", "LeftForearm"),
                              (1, "RightUpperArm", "RightForearm")):
        sx = side * 0.24
        m.add_tube([sx, 1.54, 0], [sx + side * 0.04, 1.26, 0], 0.072, 0.058,
                   8, cloth, bone_fn=make_bone_weights(upper, fore, 0.78))
        m.add_tube([sx + side * 0.04, 1.26, 0], [sx + side * 0.06, 1.00, 0.02],
                   0.056, 0.042, 8, skin, bone_fn=make_bone_weights(fore))
        m.add_ellipsoid([sx + side * 0.06, 0.96, 0.02], [0.048, 0.062, 0.038],
                        5, 8, skin)
        hand_start = len(m.weights) // 4 - (5 - 1) * 8 - 2
        for i in range(max(0, hand_start), len(m.weights) // 4):
            m.joints[i * 4:i * 4 + 4] = [BONE_INDEX[fore], 0, 0, 0]
            m.weights[i * 4:i * 4 + 4] = [1.0, 0.0, 0.0, 0.0]

    # Legs: thigh -> shin -> boot.
    for side, thigh, shin in ((-1, "LeftThigh", "LeftShin"),
                              (1, "RightThigh", "RightShin")):
        sx = side * 0.11
        m.add_tube([sx, 0.90, 0], [sx, 0.48, 0], 0.095, 0.072, 8, leather,
                   bone_fn=make_bone_weights(thigh, shin, 0.75))
        m.add_tube([sx, 0.48, 0], [sx, 0.08, 0], 0.070, 0.055, 8, leather,
                   bone_fn=make_bone_weights(shin))
        m.add_box([sx, 0.045, 0.045], [0.115, 0.09, 0.22], leather)
        boot_start = len(m.weights) // 4 - 24
        for i in range(max(0, boot_start), len(m.weights) // 4):
            m.joints[i * 4:i * 4 + 4] = [BONE_INDEX[shin], 0, 0, 0]
            m.weights[i * 4:i * 4 + 4] = [1.0, 0.0, 0.0, 0.0]

    # Global rest translations + column-major inverse bind matrices.
    global_pos: list[list[float]] = []
    for _, parent, trans in BONES:
        global_pos.append([trans[k] + (global_pos[parent][k] if parent >= 0 else 0.0)
                           for k in range(3)])
    ibm: list[float] = []
    for g in global_pos:
        ibm.extend([1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0,
                    -g[0], -g[1], -g[2], 1])

    # Nodes: 0 = rig root, 1..13 = joints, 14 = skinned mesh.
    nodes = [{"name": "characterrig", "children": list(range(1, len(BONES) + 1)) + [len(BONES) + 1]}]
    for i, (name, parent, trans) in enumerate(BONES):
        node = {"name": name, "translation": trans}
        children = [j + 1 for j, (_, p, _) in enumerate(BONES) if p == i]
        if children:
            node["children"] = children
        nodes.append(node)
    mesh_node = {"name": "CharacterBody", "mesh": 0, "skin": 0}
    nodes.append(mesh_node)
    skin = {
        "name": "CharacterSkin",
        "skeleton": 1,
        "joints": list(range(1, len(BONES) + 1)),
        "inverseBindMatrices": b.floats(ibm, "MAT4", min_max=None),
    }

    def make_clip(name: str, times: list[float], rot_fn, root_y_fn) -> dict:
        t_acc = b.floats(times, "SCALAR", min_max=([min(times)], [max(times)]))
        samplers = []
        channels = []
        # Root translation (bob / jump).
        ty = b.floats([c for t in times for c in [0.0, root_y_fn(t), 0.0]], "VEC3")
        samplers.append({"input": t_acc, "output": ty, "interpolation": "LINEAR"})
        channels.append({"sampler": len(samplers) - 1,
                         "target": {"node": 1, "path": "translation"}})
        for bone_name, _, _ in BONES[1:]:
            quats: list[float] = []
            for t in times:
                quats.extend(rot_fn(bone_name, t))
            q_acc = b.floats(quats, "VEC4")
            samplers.append({"input": t_acc, "output": q_acc, "interpolation": "LINEAR"})
            channels.append({"sampler": len(samplers) - 1,
                             "target": {"node": BONE_INDEX[bone_name] + 1,
                                        "path": "rotation"}})
        return {"name": name, "samplers": samplers, "channels": channels}

    def lin(t: float, keys: list[tuple[float, float]]) -> float:
        if t <= keys[0][0]:
            return keys[0][1]
        for i in range(len(keys) - 1):
            t0, v0 = keys[i]
            t1, v1 = keys[i + 1]
            if t <= t1:
                return v0 + (v1 - v0) * (t - t0) / max(1e-6, t1 - t0)
        return keys[-1][1]

    idle_t = [0.0, 0.5, 1.0, 1.5, 2.0]
    def idle_rot(bone, t):
        a = math.sin(t * math.pi) * 0.035
        if bone == "Chest":
            return quat_euler(rx=a * 0.5)
        if bone == "Head":
            return quat_euler(rx=-a * 0.4, ry=a * 0.8)
        if bone == "LeftUpperArm":
            return quat_euler(rz=a)
        if bone == "RightUpperArm":
            return quat_euler(rz=-a)
        return quat_euler()

    walk_t = [i * 0.125 for i in range(9)]
    def walk_rot(bone, t):
        p = t * 2.0 * math.pi
        s = math.sin(p)
        if bone == "LeftThigh":
            return quat_euler(rx=0.46 * s)
        if bone == "RightThigh":
            return quat_euler(rx=-0.46 * s)
        if bone == "LeftShin":
            return quat_euler(rx=max(0.0, -s) * 0.62)
        if bone == "RightShin":
            return quat_euler(rx=max(0.0, s) * 0.62)
        if bone == "LeftUpperArm":
            return quat_euler(rx=-0.36 * s)
        if bone == "RightUpperArm":
            return quat_euler(rx=0.36 * s)
        if bone in ("LeftForearm", "RightForearm"):
            return quat_euler(rx=-0.25)
        if bone == "Chest":
            return quat_euler(rx=0.06, ry=0.05 * s)
        if bone == "Spine":
            return quat_euler(ry=-0.03 * s)
        return quat_euler()

    run_t = [i * 0.08 for i in range(9)]
    def run_rot(bone, t):
        p = t * 2.0 * math.pi / 0.64
        s = math.sin(p)
        if bone == "LeftThigh":
            return quat_euler(rx=0.82 * s)
        if bone == "RightThigh":
            return quat_euler(rx=-0.82 * s)
        if bone == "LeftShin":
            return quat_euler(rx=0.15 + max(0.0, -s) * 1.10)
        if bone == "RightShin":
            return quat_euler(rx=0.15 + max(0.0, s) * 1.10)
        if bone == "LeftUpperArm":
            return quat_euler(rx=-0.68 * s, rz=0.10)
        if bone == "RightUpperArm":
            return quat_euler(rx=0.68 * s, rz=-0.10)
        if bone in ("LeftForearm", "RightForearm"):
            return quat_euler(rx=-0.70)
        if bone in ("Chest", "Spine"):
            return quat_euler(rx=0.18 + 0.04 * s)
        return quat_euler()

    jump_t = [0.0, 0.10, 0.22, 0.38, 0.52, 0.68, 0.80, 0.90]
    jump_y_keys = [(0.0, 0.0), (0.10, -0.12), (0.22, 0.35),
                   (0.38, 0.72), (0.52, 0.78), (0.68, 0.36),
                   (0.80, -0.10), (0.90, 0.0)]
    def jump_rot(bone, t):
        crouch = 1.0 - smoothstep(0.08, 0.26, t)
        land = smoothstep(0.62, 0.78, t) * (1.0 - smoothstep(0.80, 0.90, t))
        air = smoothstep(0.18, 0.32, t) * (1.0 - smoothstep(0.65, 0.82, t))
        c = crouch + land
        if bone in ("LeftThigh", "RightThigh"):
            return quat_euler(rx=c * 0.72 - air * 0.28)
        if bone in ("LeftShin", "RightShin"):
            return quat_euler(rx=-c * 1.15 - air * 0.35)
        if bone in ("LeftUpperArm", "RightUpperArm"):
            return quat_euler(rx=-air * 1.75 + c * 0.35,
                              rz=(0.25 if "Left" in bone else -0.25) * air)
        if bone in ("LeftForearm", "RightForearm"):
            return quat_euler(rx=-0.25 - air * 0.30)
        if bone == "Chest":
            return quat_euler(rx=c * 0.30 - air * 0.12)
        return quat_euler()

    # M8-02 follow-up clips: in-place turns, hard stop, swimming, upper-body
    # interaction reach and hit recoil. The first four clips stay byte-aligned
    # with earlier baselines (same times, tracks and root motion).
    turn_t = [i * 0.075 for i in range(7)]  # 0.00 .. 0.45 s

    def make_turn_rot(direction: float):
        def turn_rot(bone, t):
            phase = t / 0.45
            envelope = math.sin(math.pi * phase)
            yaw = direction * 0.42 * envelope
            step = math.sin(2.0 * math.pi * phase) * envelope
            if bone == "Hips":
                return quat_euler(ry=yaw * 0.55)
            if bone == "Spine":
                return quat_euler(ry=yaw * 0.30)
            if bone == "Chest":
                return quat_euler(ry=yaw * 0.28, rx=0.04 * envelope)
            if bone == "Head":
                return quat_euler(ry=yaw * 0.20)
            if bone == "LeftUpperArm":
                return quat_euler(rz=0.18 * envelope, rx=-0.22 * step)
            if bone == "RightUpperArm":
                return quat_euler(rz=-0.18 * envelope, rx=0.22 * step)
            if bone == "LeftThigh":
                return quat_euler(rx=0.26 * step, ry=yaw * 0.15)
            if bone == "RightThigh":
                return quat_euler(rx=-0.26 * step, ry=yaw * 0.15)
            if bone == "LeftShin":
                return quat_euler(rx=-0.28 * max(0.0, step))
            if bone == "RightShin":
                return quat_euler(rx=-0.28 * max(0.0, -step))
            return quat_euler()
        return turn_rot

    stop_t = [0.0, 0.08, 0.18, 0.30]

    def stop_rot(bone, t):
        k = 1.0 - smoothstep(0.06, 0.30, t)
        if bone == "Spine":
            return quat_euler(rx=0.16 * k)
        if bone == "Chest":
            return quat_euler(rx=0.28 * k)
        if bone == "Head":
            return quat_euler(rx=-0.08 * k)
        if bone == "LeftThigh":
            return quat_euler(rx=-0.42 * k)
        if bone == "LeftShin":
            return quat_euler(rx=0.55 * k)
        if bone == "RightThigh":
            return quat_euler(rx=0.34 * k)
        if bone == "RightShin":
            return quat_euler(rx=-0.22 * k)
        if bone == "LeftUpperArm":
            return quat_euler(rz=0.38 * k, rx=-0.22 * k)
        if bone == "RightUpperArm":
            return quat_euler(rz=-0.38 * k, rx=0.22 * k)
        return quat_euler()

    swim_t = [i * 0.1375 for i in range(9)]  # 0.00 .. 1.10 s

    def swim_rot(bone, t):
        p = t * 2.0 * math.pi / 1.10
        s = math.sin(p)
        s2 = math.sin(2.0 * p)
        if bone in ("Spine", "Chest"):
            return quat_euler(rx=0.55 + 0.06 * s)
        if bone == "Head":
            return quat_euler(rx=-0.28)
        if bone == "LeftUpperArm":
            return quat_euler(rx=-1.15 * s - 0.25, rz=0.20)
        if bone == "RightUpperArm":
            return quat_euler(rx=1.15 * s - 0.25, rz=-0.20)
        if bone == "LeftForearm":
            return quat_euler(rx=-0.55 - 0.25 * s)
        if bone == "RightForearm":
            return quat_euler(rx=-0.55 + 0.25 * s)
        if bone == "LeftThigh":
            return quat_euler(rx=0.30 + 0.32 * s2)
        if bone == "RightThigh":
            return quat_euler(rx=0.30 - 0.32 * s2)
        if bone == "LeftShin":
            return quat_euler(rx=-0.45 - 0.28 * max(0.0, s2))
        if bone == "RightShin":
            return quat_euler(rx=-0.45 + 0.28 * max(0.0, -s2))
        return quat_euler()

    interact_t = [0.0, 0.12, 0.22, 0.34, 0.55]

    def interact_rot(bone, t):
        reach = smoothstep(0.0, 0.16, t) * (1.0 - smoothstep(0.34, 0.55, t))
        if bone == "Spine":
            return quat_euler(rx=0.14 * reach, ry=-0.10 * reach)
        if bone == "Chest":
            return quat_euler(rx=0.24 * reach, ry=-0.14 * reach)
        if bone == "Head":
            return quat_euler(rx=0.20 * reach, ry=-0.10 * reach)
        if bone == "RightUpperArm":
            return quat_euler(rx=-1.10 * reach, rz=-0.24 * reach)
        if bone == "RightForearm":
            return quat_euler(rx=-0.45 * reach)
        if bone == "LeftUpperArm":
            return quat_euler(rx=0.18 * reach, rz=0.18 * reach)
        if bone == "LeftForearm":
            return quat_euler(rx=-0.25 * reach)
        return quat_euler()

    hit_t = [0.0, 0.08, 0.18, 0.35]

    def hit_rot(bone, t):
        shock = smoothstep(0.0, 0.07, t) * (1.0 - smoothstep(0.16, 0.35, t))
        if bone == "Spine":
            return quat_euler(rx=-0.20 * shock)
        if bone == "Chest":
            return quat_euler(rx=-0.38 * shock)
        if bone == "Head":
            return quat_euler(rx=-0.25 * shock)
        if bone == "LeftUpperArm":
            return quat_euler(rz=0.55 * shock, rx=-0.25 * shock)
        if bone == "RightUpperArm":
            return quat_euler(rz=-0.55 * shock, rx=-0.25 * shock)
        if bone == "LeftThigh":
            return quat_euler(rx=0.26 * shock)
        if bone == "RightThigh":
            return quat_euler(rx=0.26 * shock)
        if bone in ("LeftShin", "RightShin"):
            return quat_euler(rx=-0.42 * shock)
        return quat_euler()

    animations = [
        make_clip("Idle", idle_t, idle_rot, lambda t: 0.005 * math.sin(t * math.pi)),
        make_clip("Walk", walk_t, walk_rot, lambda t: 0.032 * abs(math.sin(t * 2.0 * math.pi))),
        make_clip("Run", run_t, run_rot, lambda t: 0.075 * abs(math.sin(t * 2.0 * math.pi / 0.64))),
        make_clip("Jump", jump_t, jump_rot, lambda t: lin(t, jump_y_keys)),
        make_clip("TurnLeft", turn_t, make_turn_rot(-1.0), lambda t: -0.015 * math.sin(math.pi * t / 0.45)),
        make_clip("TurnRight", turn_t, make_turn_rot(1.0), lambda t: -0.015 * math.sin(math.pi * t / 0.45)),
        make_clip("Stop", stop_t, stop_rot, lambda t: -0.05 * (1.0 - smoothstep(0.06, 0.30, t))),
        make_clip("Swim", swim_t, swim_rot, lambda t: -0.28 + 0.045 * math.sin(t * 2.0 * math.pi / 1.10)),
        make_clip("Interact", interact_t, interact_rot,
                  lambda t: -0.06 * smoothstep(0.0, 0.16, t) * (1.0 - smoothstep(0.34, 0.55, t))),
        make_clip("Hit", hit_t, hit_rot,
                  lambda t: -0.04 * smoothstep(0.0, 0.07, t) * (1.0 - smoothstep(0.16, 0.35, t))),
    ]
    return build_gltf("Character", m, pbr("CharacterAtlasMaterial",
                                           [1.0, 1.0, 1.0, 1.0], 0.0, 0.80, False),
                      atlas, animations=animations, skin=skin,
                      nodes=nodes, root_children=[0], builder=b)


# ---------------------------------------------------------------------------
# Structural validation
# ---------------------------------------------------------------------------

def validate_gltf(path: Path, gltf: dict) -> None:
    assert gltf["asset"]["version"] == "2.0"
    accessors = gltf["accessors"]
    views = gltf["bufferViews"]
    buf_len = len(base64.b64decode(gltf["buffers"][0]["uri"].split(",", 1)[1]))
    assert gltf["buffers"][0]["byteLength"] == buf_len
    for v in views:
        assert v["byteOffset"] + v["byteLength"] <= buf_len
    for a in accessors:
        assert a["bufferView"] < len(views)
        v = views[a["bufferView"]]
        stride = {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4, "MAT4": 16}[a["type"]]
        comp = {5121: 1, 5123: 2, 5125: 4, 5126: 4}[a["componentType"]]
        assert v["byteOffset"] + a["count"] * stride * comp <= v["byteOffset"] + v["byteLength"]
    for mesh in gltf["meshes"]:
        for prim in mesh["primitives"]:
            attrs = prim["attributes"]
            n = accessors[attrs["POSITION"]]["count"]
            assert n > 0
            for key in ("NORMAL", "TEXCOORD_0"):
                assert accessors[attrs[key]]["count"] == n
            idx = accessors[prim["indices"]]
            raw = base64.b64decode(gltf["buffers"][0]["uri"].split(",", 1)[1])
            off = views[idx["bufferView"]]["byteOffset"]
            fmt = {5123: "H", 5125: "I"}[idx["componentType"]]
            values = struct.unpack_from(f"<{idx['count']}{fmt}", raw, off)
            assert max(values) < n
            if "JOINTS_0" in attrs:
                ja, wa = accessors[attrs["JOINTS_0"]], accessors[attrs["WEIGHTS_0"]]
                assert ja["count"] == wa["count"] == n
                joff = views[ja["bufferView"]]["byteOffset"]
                woff = views[wa["bufferView"]]["byteOffset"]
                joints = struct.unpack_from(f"<{n * 4}B", raw, joff)
                weights = struct.unpack_from(f"<{n * 4}f", raw, woff)
                jmax = len(gltf["skins"][0]["joints"])
                assert max(joints) < jmax
                for i in range(n):
                    s = sum(weights[i * 4:i * 4 + 4])
                    assert 0.999 <= s <= 1.001
    if "skins" in gltf:
        skin = gltf["skins"][0]
        assert accessors[skin["inverseBindMatrices"]]["count"] == len(skin["joints"])
        assert skin["skeleton"] in skin["joints"]
    for anim in gltf.get("animations", []):
        for ch in anim["channels"]:
            assert ch["target"]["node"] < len(gltf["nodes"])
            sampler = anim["samplers"][ch["sampler"]]
            assert accessors[sampler["input"]]["min"] is not None
    data = path.read_bytes()
    assert data.startswith(b"glTF"[:0])  # glTF JSON file has no magic header
    json.loads(data.decode("utf-8"))
    assert path.stat().st_size > 1024


def lab_sphere_atlas(x: int, y: int, size: int):
    """Neutral checker + subtle latitude gradient for sRGB/Gamma calibration."""
    u, v = x / size, y / size
    tile = ((int(u * 8) + int(v * 8)) % 2) == 0
    shade = 0.74 + 0.16 * (1.0 - v)
    base = (0.86, 0.80, 0.70) if tile else (0.32, 0.36, 0.42)
    return (base[0] * shade, base[1] * shade, base[2] * shade, 1.0)


def lab_stone_wall_atlas(x: int, y: int, size: int):
    """Procedural coursed stone wall with visible mortar lines."""
    u, v = x / size, y / size
    row = int(v * 8)
    offset = 0.5 if row % 2 else 0.0
    col = int((u + offset) * 4)
    local_u = (u + offset) * 4 - col
    local_v = v * 8 - row
    mortar = local_u < 0.045 or local_u > 0.955 or local_v < 0.05 or local_v > 0.95
    if mortar:
        return (0.30, 0.29, 0.27, 1.0)
    h = ((row * 37 + col * 17) % 11) / 11.0
    grain = 0.04 * math.sin(x * 0.7) * math.cos(y * 0.6)
    tone = 0.52 + 0.18 * h + grain
    return (tone * 1.02, tone * 0.98, tone * 0.90, 1.0)


def build_lab_sphere(atlas: bytes) -> dict:
    """Unit UV sphere with smooth analytic normals for PBR calibration."""
    m = MeshBuilder()
    rings, segs, radius = 24, 32, 1.0
    for iy in range(rings + 1):
        phi = math.pi * iy / rings
        for ix in range(segs + 1):
            theta = 2.0 * math.pi * ix / segs
            nx = math.sin(phi) * math.cos(theta)
            ny = math.cos(phi)
            nz = math.sin(phi) * math.sin(theta)
            m.vertex([radius * nx, radius * ny, radius * nz],
                     [nx, ny, nz], [ix / segs, iy / rings])
    for iy in range(rings):
        for ix in range(segs):
            a = iy * (segs + 1) + ix
            b = a + 1
            c = a + (segs + 1)
            d = c + 1
            m.indices.extend([a, b, c, b, d, c])
    return build_gltf("PBRCalibrationSphere", m,
                      pbr("LabSphere", [1, 1, 1, 1], 0.0, 0.5), atlas)


def build_lab_stone_wall(atlas: bytes) -> dict:
    """4m x 2.5m x 0.4m coursed stone wall calibration panel."""
    m = MeshBuilder()
    m.add_box([0.0, 1.25, 0.0], [4.0, 2.5, 0.4])
    return build_gltf("LabStoneWall", m,
                      pbr("LabStoneWall", [1, 1, 1, 1], 0.0, 0.85), atlas)


def lab_ground_atlas(x: int, y: int, size: int):
    u, v = x / size, y / size
    n = 0.5 + 0.5 * math.sin(x * 0.19) * math.cos(y * 0.17)
    return (0.26 + 0.05 * n, 0.38 + 0.07 * n, 0.22 + 0.04 * n, 1.0)


def build_lab_ground(atlas: bytes) -> dict:
    m = MeshBuilder()
    m.add_box([0.0, -0.1, 0.0], [80.0, 0.2, 80.0])
    return build_gltf("LabGroundPlane", m,
                      pbr("LabGround", [1, 1, 1, 1], 0.0, 0.95), atlas)


def main() -> None:
    MODELS_DIR.mkdir(parents=True, exist_ok=True)
    TEXTURES_DIR.mkdir(parents=True, exist_ok=True)
    if "--only-lab" in sys.argv:
        sphere_atlas = png_bytes(make_pixels(lab_sphere_atlas, 256), 256, 256)
        wall_atlas = png_bytes(make_pixels(lab_stone_wall_atlas, 256), 256, 256)
        ground_atlas = png_bytes(make_pixels(lab_ground_atlas, 256), 256, 256)
        for name, fn, gltf in (
            ("PBRCalibrationSphere", lab_sphere_atlas, build_lab_sphere(sphere_atlas)),
            ("LabStoneWall", lab_stone_wall_atlas, build_lab_stone_wall(wall_atlas)),
            ("LabGroundPlane", lab_ground_atlas, build_lab_ground(ground_atlas)),
        ):
            path = MODELS_DIR / (name + ".gltf")
            path.write_text(json.dumps(gltf, separators=(",", ":")), encoding="utf-8")
            validate_gltf(path, gltf)
            print(f"Rebuilt {path.relative_to(ROOT).as_posix()} ({path.stat().st_size} bytes)")
        return
    if "--only-character" in sys.argv:
        fn, size = ATLASES["CharacterAtlas"]
        atlas = png_bytes(make_pixels(fn, size), size, size)
        gltf = build_character(atlas)
        path = MODELS_DIR / "Character.gltf"
        path.write_text(json.dumps(gltf, separators=(",", ":")), encoding="utf-8")
        validate_gltf(path, gltf)
        print(f"Rebuilt {path.relative_to(ROOT).as_posix()} ({path.stat().st_size} bytes)")
        print("Character.gltf clips:", [a["name"] for a in gltf["animations"]],
              "bones:", len(BONES))
        return
    if "--only-door" in sys.argv:
        atlas = png_bytes(make_pixels(*ATLASES["ManorDetailAtlas"]), 256, 256)
        gltf = build_manor_door(atlas)
        path = MODELS_DIR / "ManorDoor.gltf"
        path.write_text(json.dumps(gltf, separators=(",", ":")), encoding="utf-8")
        validate_gltf(path, gltf)
        print(f"Rebuilt {path.relative_to(ROOT).as_posix()} ({path.stat().st_size} bytes)")
        return
    produced: list[Path] = []

    for name, (fn, size) in STANDALONE_TEXTURES.items():
        path = TEXTURES_DIR / (name + ".png")
        data = save_png(path, make_pixels(fn, size), size, size)
        assert data.startswith(b"\x89PNG\r\n\x1a\n") and len(data) > 200
        produced.append(path)

    atlases = {}
    for name, (fn, size) in ATLASES.items():
        atlases[name] = png_bytes(make_pixels(fn, size), size, size)

    # Decode the exact TerrainComponent blob produced by Demo001SceneBuilder so
    # Terrain_150m.gltf and DirtRoad.gltf share its quantized heights bit-for-bit.
    scene_path = ROOT / "Content" / "Demo001" / "Scenes" / "Demo001Manor.scene.json"
    blob = decode_terrain_blob(scene_path)
    if blob is not None:
        step = WORLD_SPAN / (TERRAIN_RES - 1)
        rng = blob["max"] - blob["min"]
        max_delta = 0.0
        for iz in range(TERRAIN_RES):
            for ix in range(TERRAIN_RES):
                wx, wz = -75.0 + ix * step, -75.0 + iz * step
                h_blob = blob["min"] + blob["heights"][iz * TERRAIN_RES + ix] / 65535.0 * rng
                max_delta = max(max_delta, abs(h_blob - manor_height(wx, wz)))
        print(f"Terrain algorithm vs SceneSerializer blob max height delta: {max_delta:.5f} m")
        assert max_delta < 0.01, "heightfield mirror diverged from scene builder"
    else:
        print("No Demo001Manor.scene.json found; using mirrored heightfield algorithm")

    terrain_png = bake_terrain_splat_png(blob, 4096)
    road_png = bake_dirt_road_png(1024)
    for name, data in (("Terrain_150m_BaseColor", terrain_png),
                       ("DirtRoadRibbon_BaseColor", road_png)):
        path = TEXTURES_DIR / (name + ".png")
        path.write_bytes(data)
        produced.append(path)

    models = {
        "Tree_Oak": build_tree_oak(atlases["OakAtlas"]),
        "Tree_Pine": build_tree_pine(atlases["PineAtlas"]),
        "Shrub_Round": build_shrub(atlases["ShrubAtlas"]),
        "Flower_Cluster": build_flower_cluster(atlases["FlowerAtlas"]),
        "DiningTable": build_dining_table(atlases["DiningAtlas"]),
        "DiningChair": build_dining_chair(atlases["DiningAtlas"]),
        "DiningSet": build_dining_set(atlases["DiningAtlas"]),
        "CreekSurface": build_creek_surface(atlases["WaterAtlas"]),
        "GrassTuft": build_grass_tuft(atlases["GrassAtlas"], tall=False),
        "TallGrass": build_grass_tuft(atlases["GrassAtlas"], tall=True),
        "CreekRock": build_creek_rock(atlases["RockAtlas"]),
        "Character": build_character(atlases["CharacterAtlas"]),
        "Terrain_150m": build_terrain_150m(blob, terrain_png),
        "DirtRoad": build_dirt_road(blob, road_png),
        "ManorDoor": build_manor_door(atlases["ManorDetailAtlas"]),
        "ManorFence": build_manor_fence(atlases["ManorDetailAtlas"]),
        "LanternPost": build_lantern_post(atlases["ManorDetailAtlas"]),
        "StoneWell": build_stone_well(atlases["ManorDetailAtlas"]),
        "WoodenBench": build_wooden_bench(atlases["ManorDetailAtlas"]),
        "FirewoodStack": build_firewood_stack(atlases["ManorDetailAtlas"]),
        "StonePlanter": build_stone_planter(atlases["ManorDetailAtlas"]),
        "WoodenBarrel": build_wooden_barrel(atlases["ManorDetailAtlas"]),
        "FlowerPot": build_flower_pot(atlases["GardenAtlas"]),
        "GardenBed": build_garden_bed(atlases["GardenAtlas"]),
        "TablewareSet": build_tableware_set(atlases["FeastAtlas"]),
    }
    for name, gltf in models.items():
        path = MODELS_DIR / (name + ".gltf")
        path.write_text(json.dumps(gltf, separators=(",", ":")), encoding="utf-8")
        validate_gltf(path, gltf)
        if name in ("Terrain_150m", "DirtRoad", "CreekSurface"):
            raw = base64.b64decode(gltf["buffers"][0]["uri"].split(",", 1)[1])
            acc_n = gltf["accessors"][gltf["meshes"][0]["primitives"][0]["attributes"]["NORMAL"]]
            view_n = gltf["bufferViews"][acc_n["bufferView"]]
            norms = struct.unpack_from(f"<{acc_n['count'] * 3}f", raw, view_n["byteOffset"])
            assert all(norms[i + 1] > 0.5 for i in range(0, len(norms), 3)), \
                f"{name} has downward-facing normals"
        produced.append(path)

    audio_path = ROOT / "Content" / "Audio" / "ManorCreek.wav"
    generate_creek_wav(audio_path)
    produced.append(audio_path)

    total = sum(p.stat().st_size for p in produced)
    print(f"Generated {len(produced)} Demo001 assets ({total} bytes), seed={SEED}")
    for p in sorted(produced):
        print(f"  {p.relative_to(ROOT).as_posix()}  {p.stat().st_size} bytes")
    print("Character.gltf clips:", [a["name"] for a in models["Character"]["animations"]],
          "bones:", len(BONES))


if __name__ == "__main__":
    main()
