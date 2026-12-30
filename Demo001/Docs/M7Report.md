# AetherEngine Demo001 — M7 庄园自然环境升级报告

版本：V1.0
日期：2026-12-30
分支：`feature/demo001`
对应任务书：`AetherEngine Demo001 — 第二阶段质量提升与游戏体验完善任务书 V2.0`，阶段 M7（M7-01 / M7-02 / M7-03）

---

## 一、任务编号与完成情况

| 任务编号 | 内容 | 状态 | 交付物 |
|---|---|---|---|
| M7-01 | 地形自然起伏与地表材质层混合 | 已完成 | `ManorHeight()` / `ManorLayers()` 同步 C++ 与 Python，石块斑块混合 |
| M7-02 | 草丛、高草、野花、灌木 GPU 实例化 | 已完成 | `GrassTuft.gltf`、`TallGrass.gltf`、`GBufferInstanced.hlsl`、`SceneRenderer::UploadInstancedAsset` |
| M7-03 | 小溪升级为动态水面 + 河床/河岸石块 + 溪流环境音 | 已完成 | `WaterSystem` + `WaterRenderer` + `Water.hlsl` creekFlow、`CreekRock.gltf`、`ManorCreek.wav` |
| M7-04 | 土路 | 未开始（V2.0 后续项） | — |
| M7-05 | 庄园环境细节 | 未开始（V2.0 后续项） | — |

---

## 二、M7-01 地形起伏与地表层混合

在 `Tools/Demo001SceneBuilder/main.cpp` 的 `ManorHeight()` 中叠加两档低频丘陵：

```cpp
const float creekMask = std::exp(-(creekDist * creekDist) / (2.0f * 6.5f * 6.5f));
const float hills = (0.55f * std::sin(x * 0.032f + 0.7f) * std::cos(z * 0.028f - 0.4f) +
                     0.18f * std::sin(x * 0.085f - z * 0.072f)) *
                    (1.0f - 0.75f * creekMask);
```

溪谷附近自动阻尼，保持水深一致；`ManorLayers()` 增加石块斑块混合，与河岸过渡带共同作用。
`Tools/GenerateDemo001Assets.py` 的 `manor_height()` / `manor_layers()` 与 C++ 镜像同步，验证高度场最大偏差 `0.00008 m < 0.01 m`。

---

## 三、M7-02 GPU 实例化草地与植被

遵循 `Demo001/Docs/Architecture.md` 约束（普通 `RenderItem ≤ 96`，`kMaxRenderItems = 128`，大量植被必须走 GPU Instancing），复用 OW-012 `World::VegetationSystem` / `InstanceBufferData`（176 B）与 OW-013 风动/LOD 交叉淡化数据，不新增独立网格实体。

新增着色器 `Engine/Renderer/Shaders/GBufferInstanced.hlsl`：

- `InstancedVSMain` 读取 `t9 = g_Instances`、`t10 = g_WindData`、`t11 = g_VegetationParams`，按实例矩阵变换并叠加沿风向摆动与 LOD 缩放。
- `GBufferInstancedPSMain` 复用 `PBR.hlsl`，写入与 `GBuffer.hlsl` 完全一致的 3 张 `R16G16B16A16_FLOAT` 目标，因此 Deferred Lighting、SSAO、CSM、后处理无需修改。
- `ModernPipeline::SubmitInstancedFoliage()` / `DrawInstancedFoliage()` 复用 PBR 根参数 `b0..b2`、`t0..t8`，并追加 `t9..t11` 顶点阶段 SRV 表；每批按实例偏移 `StartInstanceLocation` 绘制。

### 关键修复：实例化专用资产预上传

`SceneRenderer::SyncWorld()` 只上传可见 `MeshRendererComponent` 引用的 Mesh / Material。由于草丛与河岸石块仅由 `VegetationSystem` 实例化使用、场景内没有对应可见实体，导致 `VegetationSpecies.Geometry` / `Material` 为空，日志出现 `mesh=0 material=0`，草丛和石块不显示。

新增 `SceneRenderer::UploadInstancedAsset(meshAsset, materialAsset)`，按需 `ResolveMesh` + `ResolveMaterial`，**不创建 RenderItem、不突破 kMaxRenderItems**，仅把 GPU 资源暴露给 `VegetationSystem`。修复后 8 个批次全部为 `mesh=1 material=1`。

### 密度场坐标修正

`VegetationDensityMap::Sample(x, z)` 将世界坐标 `[0, worldSize]` 映射到 `[0, 1]`；Demo001 原先按 `[-75, +75]` 填充密度场，导致道路/房屋排斥区整体偏移 75 m，草丛长到土路上。修正为 `[0, 150]` 后道路恢复干净。

### 物种参数（最终）

| 物种 | 资源 | 密度 | 高度范围 (m) | 缩放 | 实例数 |
|---|---|---|---|---|---|
| GrassTuft | `grasstuft.gltf` | 0.85 | -0.88 .. 4.0 | 1.10 .. 1.85 | 3397 |
| TallGrass | `tallgrass.gltf` | 0.34 | -0.75 .. 4.0 | 0.95 .. 1.55 | 1312 |
| Wildflower | `flower_cluster.gltf` | 0.012 | -0.55 .. 4.0 | 0.85 .. 1.20 | 55 |
| CreekRock | `creekrock.gltf` | 0.34 | -1.55 .. -0.70 | 0.60 .. 1.15 | 94 |

合计 4858 个实例、8 个批次（每物种 LOD0/LOD1 各一批），`AttemptsPerCell = 40`。草叶图集 `tex_grass_atlas` 调整为自然草地绿以匹配地形 splat 色板。

---

## 四、M7-03 动态溪流水面

静态 `CreekWaterSurface` ribbon 隐藏（仅保留水面高度锚点 `-1.05 m`），由 OW-016 `World::WaterSystem`（67 个活跃 cell）+ `Renderer::WaterRenderer` 生成动态水面。

- `Water.hlsl` 新增 `creekFlow = ScreenParams.z > 1.5f`，保留 OW-014 `ScreenParams.z == 1.0` 默认行为不变；`Stage7Config::WaterFlowEnabled = true` 时设为 `2.0f`。
- 沿 +X 下游双层平流波纹、法线扰动、浅深水色差、河床透出、岸边薄泡沫与流动条带。
- `ConfigureRenderConfig()` 设置 `WaterLevel = -1.05`、`WaterReflectionStrength = 0.72`、`WaterRefractionStrength = 0.85`、`WaterShallowDepth = 1.15`。
- 河岸石块用 `CreekRock` 实例化并限制在 `-1.55 .. -0.70 m` 的溪床/近岸高度带。
- 新增 3D 空间音频 `CreekWater` / `CreekWaterEast`，使用 `audio/manorcreek.wav`（48 kHz mono PCM，程序化流水环境音）。

### 关键修复：Water Pass 深度资源状态

D3D12 Debug Layer 报告 `Stage7Depth` 处于 `ShaderResource` 但硬件深度测试要求 `DepthRead`。最终方案不是关闭深度测试（会导致水面覆盖角色/花），而是在 Water Pass 前后显式过渡：

```cpp
list.TransitionBarrier(*m_depth, ShaderResource, DepthRead);
list.SetRenderTarget(..., m_depthDSVHeap->GetCPUHandle(0));
m_waterRenderer->Draw(list, frameIndex, waterHeap, 0);
list.TransitionBarrier(*m_depth, DepthRead, ShaderResource);
```

Debug Layer + GPU-Based Validation 下 `[ERROR]` 数量为 0。

---

## 五、验证与截图

对比图位于 `Demo001/Docs/Compare/M7/`：

| 文件 | 内容 |
|---|---|
| `01_dynamic_creek.png` / `02_dynamic_creek_tuned.png` | 动态水面初版与调色 |
| `05_creek_depth_fixed.png` / `06_creek_z60.png` | 深度测试修复与角色/水面遮挡核对 |
| `08_instanced_foliage.png` / `09_instanced_tuned.png` | 实例化管线与野花密度调优 |
| `13_instanced_final.png` | **最终全景**：地形起伏、草丛、野花、河岸石块、动态溪流与土路 |
| `14_creek_closeup_final.png` | **最终近景**：水面波纹、浅深水色差、岸边泡沫、草丛与石块 |

复现命令（固定白天、禁用存档以避免游戏时间推进到夜晚）：

```bash
AetherDemo001.exe --no-save --hour=14 --spawn=12,0,60 \
  --screenshot=Demo001/Docs/Compare/M7/13_instanced_final.png
```

---

## 六、改动文件清单

- `CMakeLists.txt`：加入 `GBufferInstanced` 着色器复制与 `AETHER_GBUFFER_INSTANCED_SHADER_PATH`。
- `Engine/Renderer/Shaders/GBufferInstanced.hlsl`：新增实例化 GBuffer 着色器。
- `Engine/Renderer/Shaders/Water.hlsl`：新增 `creekFlow` 流动/浅深水/泡沫分支。
- `Engine/Renderer/PostProcess/ModernPipeline.h/.cpp`：`Stage7Config::WaterFlowEnabled`、`SetWaterTimeSeconds()`、`SubmitInstancedFoliage()`、`DrawInstancedFoliage()`、Water Pass 深度状态过渡。
- `Engine/Renderer/Scene/SceneRenderer.h/.cpp`：新增 `UploadInstancedAsset()`。
- `Engine/Renderer/Water/WaterRenderer.h/.cpp`：`Initialize()` 可选 `depthTestEnabled` 参数（默认 `true`）。
- `Demo001/Source/Main/main.cpp`：接入 WaterSystem、VegetationSystem、密度场坐标修正、物种参数、动态水面配置。
- `Tools/Demo001SceneBuilder/main.cpp`：地形起伏/层混合、隐藏静态 ribbon、溪流音频。
- `Tools/GenerateDemo001Assets.py`：同步地形算法、草叶/河石图集、草丛/高草/河石模型、溪流环境音。
- 新增资产：`Content/Demo001/Models/{GrassTuft,TallGrass,CreekRock}.gltf`、`Content/Audio/ManorCreek.wav`。
