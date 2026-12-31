# Demo001 草坪质量改进报告

## 1. 目标与参考方向

用户反馈当前 Demo001 草地质量差，需向写实欧式庄园参考图靠拢：短而密、细颗粒、低饱和橄榄绿草坪，无尖刺状高草与大面积色块，且保持 14:00 正常启动与原有性能。

统一测试条件：`1920×1080`、游戏时间 `14:00`、`--no-save`、固定相机/出生点、固定画质配置；修改前后截图位于 `Demo001/Docs/Compare/GrassQuality/`。

## 2. 根因分析

| # | 根因 | 证据 | 影响 |
|---|---|---|---|
| 1 | `Tools/GenerateDemo001Assets.py` 的 `tex_meadow_grass` 使用 `sin(x*0.9 + hash)` 周期项与 `hash(x//20,y//20)` 大片斑块；`SPLAT_PALETTE[0]=(0.16,0.39,0.13)` 高饱和绿 | `before_courtyard.png` 地面呈 0.5m 波浪条纹与荧光绿 | 地面像涂色塑料，非细密草坪 |
| 2 | `build_grass_tuft` 草叶高 0.22–0.48m、宽 0.055–0.10m，实例缩放 1.10–1.85；`TallGrass` 0.45–0.85m；`AttemptsPerCell=40` 仅约 0.18 实例/m² | 原日志 5096 实例覆盖 196 个 12m 单元 | 稀疏尖刺草簇、草坪露底 |
| 3 | `VegetationDensityMap::Sample` 将世界 `[0,150]` 映射到密度图，而地形实际覆盖 `[-75,75]^2`；`main.cpp` 又按 `[0,150]` 写入房屋/道路/道具清除区 | 房屋、道路与道具避让坐标整体错位 75m | 草地侵入建筑/道路，或局部异常清空 |
| 4 | `GBufferInstanced.hlsl` 用 `SV_InstanceID` 直接索引 `g_Instances`/`g_WindData`，但 D3D12 `DrawIndexedInstanced` 的 `StartInstanceLocation` 未反映在该索引上，所有批次都从 0 开始读取 | 禁用 CreekRock 批次后庭院中的灰绿色石斑全部消失；启用时溪石几何被画在草簇位置 | 草坪上出现大量错误灰绿色石块 |

## 3. 修改内容

### 3.1 纹理与网格（可重现生成，无手工替换素材）
- `Tools/GenerateDemo001Assets.py`
  - `tex_meadow_grass`：改为各向同性细草粒 + 0.4m 草丛 + 5.9m 低对比修剪色差，移除正弦波条纹，加入少量干草/亮点。
  - `tex_grass_atlas`：改为 4 条不同绿色调的草叶带（深橄榄→暖日晒绿），根部压暗、叶尖提亮，供单簇内自然色差。
  - `build_grass_tuft`：`GrassTuft` 36 叶、高 0.06–0.15m、宽 0.016–0.030m、半径 0.42m、强弯曲；`TallGrass` 28 叶、高 0.22–0.42m；每叶随机取 4 条色带 UV。
  - `SPLAT_PALETTE[0]`：`(0.16,0.39,0.13)` → `(0.21,0.29,0.14)`（低饱和橄榄绿）。
  - `bake_terrain_splat_png(blob, 2048)` → `4096`（3.66 cm/texel，原 7.32 cm/texel）。
  - 重新生成 `Terrain_150m.gltf`、`GrassTuft.gltf`、`TallGrass.gltf`、`DirtRoad.gltf` 及对应贴图。

### 3.2 密度图与散布
- `Engine/World/Vegetation/VegetationDensityMap.h/.cpp`：新增 `SetOrigin(x,z)`，默认 `(0,0)` 保持原有测试语义；`Sample` 改为 `(x - originX)/worldSize`。
- `Demo001/Source/Main/main.cpp`
  - `SetOrigin(-75,-75)`，密度图填充同步改为世界坐标 `-75 + ix*(150/128)`，建筑/土路/道具避让恢复准确。
  - `GrassTuft`：密度 0.85→0.96，缩放 1.10–1.85→0.90–1.40，风力 0.22→0.14。
  - `TallGrass`：密度 0.34→0.03，缩放 0.95–1.55→0.70–1.05；`Wildflower`：0.012→0.0005（避免草坪粉色花枝泛滥，花坛由 M7-05 静态道具承担）。
  - `CreekRock`：高度上限 -0.70→-1.10（仅水下溪床，避免围栏西侧低洼干草地长石）。
  - `AttemptsPerCell` 40→100；实例总数 5096→17377；LOD 26/72m。

### 3.3 实例化批次偏移修复（渲染 Bug）
- `Engine/Renderer/Shaders/GBufferInstanced.hlsl`：新增 `cbuffer FoliageBatchConstants : register(b3)`，以 `instanceId + g_InstanceOffset` 索引 `g_Instances` / `g_WindData`。
- `Engine/Renderer/PostProcess/ModernPipeline.h/.cpp`：根签名增加 b3，为 16 个批次各分配 16B 常量缓冲并在 `SubmitInstancedFoliage` 写入 `batch.InstanceOffset`；同步修正后续根描述符表索引（像素表 root 4..12、顶点表 root 13..15），新增 `UpdateFoliageTime()`。

### 3.4 性能增量缓存
- `Engine/World/Vegetation/VegetationSystem.h/.cpp`：新增 `GetBatchRevision()` 与 `SetLodRebuildDistance()`（Demo001 设 2.0m），相机位移小于阈值时不重建 LOD/批次，避免每帧对数万实例排序。
- `Demo001/Source/Main/main.cpp`：`UpdateVegetation` 按 `GetBatchRevision()` 缓存实例源与 GPU 上传，仅更新风动时间；密度提高 3.4 倍后帧率仍恢复至约 144 fps。

## 4. 关键参数对比

| 参数 | 修改前 | 修改后 |
|---|---|---|
| 草地调色板 (sRGB) | (0.16, 0.39, 0.13) | (0.21, 0.29, 0.14) |
| 地形 splat 分辨率 | 2048 (7.32 cm/texel) | 4096 (3.66 cm/texel) |
| GrassTuft 叶高 / 叶宽 | 0.22–0.48m / 0.055–0.10m | 0.06–0.15m / 0.016–0.030m |
| GrassTuft 缩放 | 1.10–1.85 | 0.90–1.40 |
| AttemptsPerCell | 40 | 100 |
| 植被实例总数 | 5096 | 17377 |
| CreekRock 高度上限 | -0.70m | -1.10m |

## 5. 效果对比（同机位 1920×1080 / 14:00）

统计区域为画面下半部绿色像素：

| 截图 | 平均 RGB | 平均饱和度 |
|---|---|---|
| `before_courtyard.png` | (0.331, 0.602, 0.347) | 0.452 |
| `after_courtyard.png` | (0.359, 0.504, 0.350) | 0.314 |
| `before_overview.png` | (0.351, 0.612, 0.358) | 0.437 |
| `after_overview.png` | (0.357, 0.496, 0.345) | 0.308 |

绿色通道下降约 0.10、饱和度下降约 0.13，R/B 基本保持，颜色由高饱和荧光绿转为参考图方向的低饱和橄榄绿；波浪条纹、尖刺高草与错误石斑全部消除。

截图清单：
- `Demo001/Docs/Compare/GrassQuality/before_courtyard.png` / `after_courtyard.png`（固定机位 `-9,2.2,13.5,π,-0.12`）
- `Demo001/Docs/Compare/GrassQuality/after_eyelevel.png`（1.6m 人眼高度，接近用户反馈视角）
- `Demo001/Docs/Compare/GrassQuality/before_overview.png` / `after_overview.png`（默认出生点总览）

## 6. 验证结果

- Debug / Release 编译：0 error / 0 warning。
- CTest：Release 507/507 PASS、Debug 507/507 PASS。
- Demo001 冒烟：20/20 PASS。
- 实机性能（RTX 4070 SUPER，1920×1080，14:00）：稳态 ~144 fps，CPU P95 ≈ 15 ms，GPU P95 ≈ 4.5 ms，draws 601，tris 4.19M，显存 507 MiB；0 error / 0 warning。

## 7. 范围说明

本轮聚焦草坪（地面草皮纹理、草叶网格、散布密度、颜色空间与实例化正确性），未改动建筑、石路、花坛、人物或阴影算法；参考图中庄园立面、石板路、丰富花境与柔和全局光照属于后续整体美术升级范围。
