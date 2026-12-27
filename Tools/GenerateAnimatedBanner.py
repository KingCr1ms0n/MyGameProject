"""Generates Content/Models/AnimatedBanner.gltf: a real glTF 2.0 skinned
banner with two bones and two animation clips (Calm / Breeze).

The asset is used by Stage 8 animation integration tests and by the manor
scene to add a wind-animated banner driven by the engine's skinning pipeline.
"""

from __future__ import annotations

import base64
import json
import math
import struct
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
OUT = ROOT / "Content" / "Models" / "AnimatedBanner.gltf"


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

    def accessor(
        self,
        view_index: int,
        component_type: int,
        count: int,
        type_name: str,
        min_max: tuple[list[float], list[float]] | None = None,
    ) -> int:
        accessor = {
            "bufferView": view_index,
            "componentType": component_type,
            "count": count,
            "type": type_name,
        }
        if min_max is not None:
            accessor["min"], accessor["max"] = min_max
        self.accessors.append(accessor)
        return len(self.accessors) - 1


def quat_y(degrees: float) -> list[float]:
    half = math.radians(degrees) * 0.5
    return [0.0, math.sin(half), 0.0, math.cos(half)]


def main() -> None:
    b = BufferBuilder()

    # --- Skinned banner cloth: 7 columns x 4 rows in glTF right-handed Y-up ---
    cols, rows = 7, 4
    positions: list[float] = []
    normals: list[float] = []
    uvs: list[float] = []
    joints: list[int] = []
    weights: list[float] = []
    for row in range(rows):
        v = row / (rows - 1)
        y = 1.7 + v * 1.25
        for col in range(cols):
            u = col / (cols - 1)
            x = u * 2.0
            positions.extend([x, y, 0.0])
            normals.extend([0.0, 0.0, 1.0])
            uvs.extend([u, v])
            joints.extend([0, 1, 0, 0])
            weights.extend([1.0 - u, u, 0.0, 0.0])
    indices: list[int] = []
    for row in range(rows - 1):
        for col in range(cols - 1):
            a = row * cols + col
            b_idx = a + 1
            c = a + cols
            d = c + 1
            indices.extend([a, b_idx, c, b_idx, d, c])

    pos_min = [min(positions[i::3]) for i in range(3)]
    pos_max = [max(positions[i::3]) for i in range(3)]
    pos_view = b.append(struct.pack(f"<{len(positions)}f", *positions), 34962)
    pos_acc = b.accessor(pos_view, 5126, len(positions) // 3, "VEC3", (pos_min, pos_max))
    norm_view = b.append(struct.pack(f"<{len(normals)}f", *normals), 34962)
    norm_acc = b.accessor(norm_view, 5126, len(normals) // 3, "VEC3")
    uv_view = b.append(struct.pack(f"<{len(uvs)}f", *uvs), 34962)
    uv_acc = b.accessor(uv_view, 5126, len(uvs) // 2, "VEC2")
    joint_view = b.append(struct.pack(f"<{len(joints)}B", *joints), 34962)
    joint_acc = b.accessor(joint_view, 5121, len(joints) // 4, "VEC4")
    weight_view = b.append(struct.pack(f"<{len(weights)}f", *weights), 34962)
    weight_acc = b.accessor(weight_view, 5126, len(weights) // 4, "VEC4")
    index_view = b.append(struct.pack(f"<{len(indices)}H", *indices), 34963)
    index_acc = b.accessor(index_view, 5123, len(indices), "SCALAR")

    # --- Static flag pole (thin box) ---
    pole_pos = [
        -0.04, 0.0, -0.04,  0.04, 0.0, -0.04,  0.04, 3.1, -0.04, -0.04, 3.1, -0.04,
        -0.04, 0.0,  0.04,  0.04, 0.0,  0.04,  0.04, 3.1,  0.04, -0.04, 3.1,  0.04,
    ]
    pole_indices = [
        0, 1, 2, 0, 2, 3, 5, 4, 7, 5, 7, 6,
        4, 0, 3, 4, 3, 7, 1, 5, 6, 1, 6, 2,
        3, 2, 6, 3, 6, 7, 4, 5, 1, 4, 1, 0,
    ]
    pole_pos_view = b.append(struct.pack(f"<{len(pole_pos)}f", *pole_pos), 34962)
    pole_pos_acc = b.accessor(
        pole_pos_view, 5126, len(pole_pos) // 3, "VEC3",
        ([min(pole_pos[i::3]) for i in range(3)], [max(pole_pos[i::3]) for i in range(3)]),
    )
    pole_norm = [0.0, 0.0, -1.0] * 4 + [0.0, 0.0, 1.0] * 4
    pole_norm_view = b.append(struct.pack(f"<{len(pole_norm)}f", *pole_norm), 34962)
    pole_norm_acc = b.accessor(pole_norm_view, 5126, len(pole_norm) // 3, "VEC3")
    pole_idx_view = b.append(struct.pack(f"<{len(pole_indices)}H", *pole_indices), 34963)
    pole_idx_acc = b.accessor(pole_idx_view, 5123, len(pole_indices), "SCALAR")

    # --- Inverse bind matrices (column-major glTF layout) ---
    ibm_root = [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1]
    ibm_tip = [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, -1, 0, 0, 1]
    ibm_view = b.append(struct.pack("<32f", *(ibm_root + ibm_tip)))
    ibm_acc = b.accessor(ibm_view, 5126, 2, "MAT4")

    # --- Animation clips ---
    clips = []
    clip_specs = [
        ("Calm", [0.0, 0.5, 1.0, 1.5], [0.0, 8.0, 0.0, -8.0], 2.0),
        ("Breeze", [0.0, 0.25, 0.5, 0.75, 1.0], [0.0, 32.0, 0.0, -32.0, 0.0], 7.0),
    ]
    for name, times, tip_angles, root_angle in clip_specs:
        time_view = b.append(struct.pack(f"<{len(times)}f", *times))
        time_acc = b.accessor(time_view, 5126, len(times), "SCALAR", ([min(times)], [max(times)]))
        tip_quats = [c for angle in tip_angles for c in quat_y(angle)]
        tip_view = b.append(struct.pack(f"<{len(tip_quats)}f", *tip_quats))
        tip_acc = b.accessor(tip_view, 5126, len(tip_quats) // 4, "VEC4")
        root_quats = [
            c
            for angle in [0.0, root_angle, 0.0, -root_angle, 0.0][: len(times)]
            for c in quat_y(angle)
        ]
        root_view = b.append(struct.pack(f"<{len(root_quats)}f", *root_quats))
        root_acc = b.accessor(root_view, 5126, len(root_quats) // 4, "VEC4")
        clips.append(
            {
                "name": name,
                "samplers": [
                    {"input": time_acc, "output": root_acc, "interpolation": "LINEAR"},
                    {"input": time_acc, "output": tip_acc, "interpolation": "LINEAR"},
                ],
                "channels": [
                    {"sampler": 0, "target": {"node": 1, "path": "rotation"}},
                    {"sampler": 1, "target": {"node": 2, "path": "rotation"}},
                ],
            }
        )

    gltf = {
        "asset": {"version": "2.0", "generator": "AetherEngine.GenerateAnimatedBanner"},
        "scene": 0,
        "scenes": [{"name": "AnimatedBannerScene", "nodes": [0, 3, 4]}],
        "nodes": [
            {"name": "BannerRig", "children": [1], "translation": [0.0, 0.0, 0.0]},
            {"name": "BannerRoot", "children": [2], "translation": [0.0, 0.0, 0.0]},
            {"name": "BannerTip", "translation": [1.0, 0.0, 0.0]},
            {"name": "BannerPole", "mesh": 1},
            {"name": "BannerCloth", "mesh": 0, "skin": 0},
        ],
        "skins": [
            {
                "name": "BannerSkin",
                "skeleton": 1,
                "joints": [1, 2],
                "inverseBindMatrices": ibm_acc,
            }
        ],
        "meshes": [
            {
                "name": "ClothMesh",
                "primitives": [
                    {
                        "attributes": {
                            "POSITION": pos_acc,
                            "NORMAL": norm_acc,
                            "TEXCOORD_0": uv_acc,
                            "JOINTS_0": joint_acc,
                            "WEIGHTS_0": weight_acc,
                        },
                        "indices": index_acc,
                        "material": 0,
                    }
                ],
            },
            {
                "name": "PoleMesh",
                "primitives": [
                    {
                        "attributes": {"POSITION": pole_pos_acc, "NORMAL": pole_norm_acc},
                        "indices": pole_idx_acc,
                        "material": 1,
                    }
                ],
            },
        ],
        "materials": [
            {
                "name": "BannerClothRed",
                "doubleSided": True,
                "pbrMetallicRoughness": {
                    "baseColorFactor": [0.62, 0.10, 0.08, 1.0],
                    "metallicFactor": 0.0,
                    "roughnessFactor": 0.85,
                },
            },
            {
                "name": "BannerPoleWood",
                "pbrMetallicRoughness": {
                    "baseColorFactor": [0.22, 0.14, 0.08, 1.0],
                    "metallicFactor": 0.05,
                    "roughnessFactor": 0.7,
                },
            },
        ],
        "animations": clips,
        "buffers": [
            {
                "byteLength": len(b.data),
                "uri": "data:application/octet-stream;base64,"
                + base64.b64encode(bytes(b.data)).decode("ascii"),
            }
        ],
        "bufferViews": b.views,
        "accessors": b.accessors,
    }
    OUT.parent.mkdir(parents=True, exist_ok=True)
    OUT.write_text(json.dumps(gltf, indent=2), encoding="utf-8")
    print(f"Wrote {OUT} ({OUT.stat().st_size} bytes, {len(clips)} clips, 2 bones)")


if __name__ == "__main__":
    main()
