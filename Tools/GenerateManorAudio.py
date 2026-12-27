"""Generates procedural 16-bit PCM WAV ambience for the manor estate.

Output: Content/Audio/ManorWind.wav, ManorFountain.wav, ManorBirds.wav,
        ManorBell.wav. No external audio assets or Python packages required.
"""

from __future__ import annotations

import math
import random
import struct
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
OUT_DIR = ROOT / "Content" / "Audio"
RATE = 48000


def write_wav(path: Path, samples: list[float]) -> None:
    count = len(samples)
    pcm = bytearray(count * 2)
    for i, value in enumerate(samples):
        clamped = max(-1.0, min(1.0, value))
        struct.pack_into("<h", pcm, i * 2, int(clamped * 30000.0))
    header = bytearray()
    header += b"RIFF" + struct.pack("<I", 36 + len(pcm)) + b"WAVE"
    header += b"fmt " + struct.pack("<IHHIIHH", 16, 1, 1, RATE, RATE * 2, 2, 16)
    header += b"data" + struct.pack("<I", len(pcm))
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(bytes(header) + bytes(pcm))
    print(f"Wrote {path} ({path.stat().st_size} bytes, {count / RATE:.2f}s)")


def crossfade_loop(samples: list[float], fade: int = 2048) -> list[float]:
    for i in range(fade):
        t = i / fade
        samples[i] = samples[i] * t + samples[-fade + i] * (1.0 - t)
    return samples[: len(samples) - fade]


def wind(seconds: float = 3.0) -> list[float]:
    rng = random.Random(101)
    count = int(RATE * seconds)
    low = 0.0
    out = []
    for i in range(count):
        t = i / RATE
        noise = rng.uniform(-1.0, 1.0)
        low += 0.02 * (noise - low)
        gust = 0.55 + 0.35 * math.sin(2 * math.pi * 0.33 * t) + 0.1 * math.sin(2 * math.pi * 0.77 * t)
        out.append(low * 1.8 * gust)
    return crossfade_loop(out)


def fountain(seconds: float = 2.0) -> list[float]:
    rng = random.Random(202)
    count = int(RATE * seconds)
    band = 0.0
    prev = 0.0
    out = []
    for i in range(count):
        t = i / RATE
        white = rng.uniform(-1.0, 1.0)
        prev = band
        band += 0.14 * (white - band)
        high = band - prev
        ripple = 0.8 + 0.2 * math.sin(2 * math.pi * 1.7 * t)
        droplet = 0.0
        if i % 9137 < 240:
            dt = (i % 9137) / RATE
            droplet = 0.18 * math.sin(2 * math.pi * 1200 * dt) * math.exp(-14 * dt)
        out.append((0.55 * high + 0.22 * band) * ripple + droplet)
    return crossfade_loop(out)


def birds(seconds: float = 3.0) -> list[float]:
    rng = random.Random(303)
    count = int(RATE * seconds)
    out = [0.0] * count
    chirps = [(0.18, 0.14, 2400.0), (0.72, 0.18, 2900.0), (1.45, 0.12, 2600.0), (2.20, 0.20, 3100.0)]
    for start, duration, base in chirps:
        first = int(start * RATE)
        length = int(duration * RATE)
        for j in range(length):
            if first + j >= count:
                break
            u = j / length
            env = math.sin(math.pi * u) ** 2
            freq = base * (1.0 + 0.28 * math.sin(2 * math.pi * 6.0 * u))
            out[first + j] += 0.32 * env * math.sin(2 * math.pi * freq * (j / RATE))
    for i in range(count):
        out[i] += rng.uniform(-0.001, 0.001)
    return out


def bell(seconds: float = 2.0) -> list[float]:
    count = int(RATE * seconds)
    out = []
    for i in range(count):
        t = i / RATE
        env = math.exp(-1.8 * t)
        value = (
            0.45 * math.sin(2 * math.pi * 392.0 * t)
            + 0.25 * math.sin(2 * math.pi * 784.0 * t)
            + 0.14 * math.sin(2 * math.pi * 1176.0 * t)
            + 0.08 * math.sin(2 * math.pi * 1568.0 * t)
        )
        out.append(value * env)
    return out


def main() -> None:
    write_wav(OUT_DIR / "ManorWind.wav", wind())
    write_wav(OUT_DIR / "ManorFountain.wav", fountain())
    write_wav(OUT_DIR / "ManorBirds.wav", birds())
    write_wav(OUT_DIR / "ManorBell.wav", bell())


if __name__ == "__main__":
    main()
