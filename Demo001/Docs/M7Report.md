# AetherEngine Demo001 — M7 庄园自然环境升级报告

版本：V1.0
日期：2026-12-30
分支：`feature/demo001`
对应任务书：`AetherEngine Demo001 — 第二阶段质量提升与游戏体验完善任务书 V2.0`，阶段 M7（M7-01 / M7-02 / M7-03 / M7-04 / M7-05）

---

## 一、任务编号与完成情况

| 任务编号 | 内容 | 状态 | 交付物 |
|---|---|---|---|
| M7-01 | 地形自然起伏与地表材质层混合 | 已完成 | `ManorHeight()` / `ManorLayers()` 同步 C++ 与 Python，石块斑块混合 |
| M7-02 | 草丛、高草、野花、灌木 GPU 实例化 | 已完成 | `GrassTuft.gltf`、`TallGrass.gltf`、`GBufferInstanced.hlsl`、`SceneRenderer::UploadInstancedAsset` |
| M7-03 | 小溪升级为动态水面 + 河床/河岸石块 + 溪流环境音 | 已完成 | `WaterSystem` + `WaterRenderer` + `Water.hlsl` creekFlow、`CreekRock.gltf`、`ManorCreek.wav` |
| M7-04 | 土路边缘自然化、车辙/碎石与地形 splat 对齐 | 已完成 | 世界对齐 `DirtRoadRibbon_BaseColor`、`road_edge_noise` 双侧镜像、路缘草过渡 |
| M7-05 | 庄园环境细节：栅栏、灯柱、石井、长椅、柴堆、石花坛、木桶、花盆花园、餐桌食物与餐具 | 已完成 | `ManorDetailAtlas` / `GardenAtlas` / `FeastAtlas` + 10 个程序化 glTF，137 entities / 97 meshes（96 可见 RenderItem） |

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

## 五、M7-04 土路

原静态 `DirtRoad` ribbon 的 U 坐标按 `arc / 8.0` 重复平铺，路肩草色使用 UV 空间的独立 `tex_meadow_grass`，与世界对齐的地形 splat 色板不一致，因此路面两侧出现明显的浅绿色棋盘格硬边；碎石亮点在 UV 拉伸下变成沿路方向的虚线。

### 世界对齐道路贴图与几何

- `build_dirt_road()` 改为 `ROAD_STATIONS = 160`、9 列横向剖面（`ROAD_LATERAL` / `ROAD_VCOORD` / `ROAD_LIFT`），U 沿整条进庄道路 `0..1` 不重复，边缘抬升由 `0.012 m` 降至 `0.002 m`、中心路拱 `0.046 m`，贴合地形高度场无悬空。
- `bake_dirt_road_png(1024)` 按 `(u, v)` 反算每个 texel 的世界坐标 `(wx, wz)` 与到路中心线的横向距离 `d`：
  - 用与 `ManorLayers()` 完全一致的 `road_edge_noise(x, z)` 与 `SmoothStep(2.1, 4.3, d + noise)` 决定泥土覆盖范围；
  - 路肩按世界对齐的 2048 地形 splat 采样非道路层色，与地形像素级一致，棋盘格消失；
  - 土路核心为双压实车辙（`d ≈ 1.15 m`）、中央干燥碎石脊、世界坐标各向同性碎石与细颗粒，色调对齐 `SPLAT_PALETTE[1]` 暖棕土色。
- `ManorLayers()`（C++ `Tools/Demo001SceneBuilder`）与 `manor_layers()`（Python）同步镜像 `road_edge_noise`，地形 splat 道路层与 ribbon 边界一致；高度场保持不变，镜像偏差仍为 `0.00008 m`。
- 植被密度场道路排斥半径由 `4.4 m` 收紧为 `3.2 m`，草丛自然贴近不规则路肩而不进入车行道。

---

## 六、M7-05 庄园环境细节

在 `Tools/GenerateDemo001Assets.py` 新增 256×256 四象限图集 `ManorDetailAtlas`（深橡木、灰白粗石砌、锻铁、暖琥珀灯玻璃）与 6 个程序化 glTF 道具：`ManorFence`（4 m 橡木栅栏）、`LanternPost`（3.2 m 铁艺暖灯柱）、`StoneWell`（石砌水井 + 木架屋顶 + 吊桶）、`WoodenBench`（橡木长椅）、`FirewoodStack`（石基座柴堆）、`StonePlanter`（石砌花坛）。

`Tools/Demo001SceneBuilder/main.cpp` 布置 11 段栅栏围合前院（土路入口 `x ∈ [-4, 8]` 留空）、4 盏灯柱（入口 2 盏 + 正门 2 盏）、1 座石井、2 张长椅（庭院与溪边）、1 堆柴、2 个石花坛，并为石井/长椅/柴堆/花坛/灯柱配置 10 个静态碰撞体；新资产在 `kDemoStems` 与 `AppendMaterialAsset()` 中注册。

`Demo001/Source/Main/main.cpp` 密度场增加 6 处道具排斥区，避免实例化草丛长进石井、长椅和灯柱。最终场景为 **123 entities / 89 meshes**（低于普通 `RenderItem ≤ 96`、总 `kMaxRenderItems = 128` 约束），高度场镜像偏差仍为 `0.00008 m`。

### 关键修复：图集 UV 的 V 轴翻转

`GLTFImporter` 导入时翻转 glTF 的 V 坐标，导致首版四个象限两两对调：石井采到暖灯象限呈金黄色、栅栏采到铁象限呈黑色。将 `DETAIL_WOOD` / `DETAIL_STONE` 的 rect v 区间改为 `[0.5, 1.0]`，`DETAIL_IRON` / `DETAIL_LAMP` 改为 `[0.0, 0.5]` 后，石井恢复与房屋一致的灰白石砌、栅栏呈暖橡木、灯柱呈深铁 + 琥珀玻璃。

### 任务书细项补全：木桶、花盆花园、餐桌食物与餐具

按 V2.0 任务书 M7-05 逐项核对后补全四类资产与两张新图集（复用同一套四象限 UV 约定与 `MeshBuilder`，不新增渲染管线）：

| 资产 | 图集 | 内容 |
|---|---|---|
| `WoodenBarrel` | `ManorDetailAtlas` | 0.96 m 鼓腹橡木桶 + 3 道锻铁箍 + 桶塞 |
| `FlowerPot` | `GardenAtlas`（陶土 / 沃土 / 绿叶 / 花瓣） | 赤陶花盆 + 沃土 + 8 组叶簇 + 6 朵花 |
| `GardenBed` | `GardenAtlas` | 2.6 × 1.2 m 陶土砖围边花圃 + 36 组叶簇 + 18 朵花 |
| `TablewareSet` | `FeastAtlas`（面包 / 烤肉 / 白瓷与钢餐具 / 酒液） | 2 套餐盘与食物、中央果盘与苹果、2 只高脚杯、1 只酒瓶、2 套餐刀叉 |

场景布置：2 个木桶（石井旁、正门廊侧）、2 个花盆（正门两侧）、2 座对称花圃（正门左右）、2 套餐桌食物与餐具（庭院独立餐桌与户外餐组，抬高 `0.768 m` 贴合桌面），并配 6 个静态碰撞体；`Demo001/Source/Main/main.cpp` 密度场将道具排斥区扩至 10 处，并增加花圃全足迹矩形排斥。场景为 **137 entities / 97 MeshRenderer**（96 可见 `RenderItem` + 1 个隐藏 `CreekWaterSurface` 锚点，仍满足普通 `RenderItem ≤ 96` 与 `kMaxRenderItems = 128` 约束），高度场镜像偏差仍为 `0.00008 m`。

---

## 七、验证与截图

对比图位于 `Demo001/Docs/Compare/M7/`：

| 文件 | 内容 |
|---|---|
| `01_dynamic_creek.png` / `02_dynamic_creek_tuned.png` | 动态水面初版与调色 |
| `05_creek_depth_fixed.png` / `06_creek_z60.png` | 深度测试修复与角色/水面遮挡核对 |
| `08_instanced_foliage.png` / `09_instanced_tuned.png` | 实例化管线与野花密度调优 |
| `13_instanced_final.png` | M7-01~03 全景：地形起伏、草丛、野花、河岸石块、动态溪流 |
| `14_creek_closeup_final.png` | M7-03 近景：水面波纹、浅深水色差、岸边泡沫、草丛与石块 |
| `15_dirtroad_overview.png` | M7-04 全景：无缝土路路肩、车辙与碎石、草丛与溪流 |
| `16_dirtroad_closeup.png` | M7-04 土路近景：跨溪堤道、双车辙、碎石颗粒与路缘草过渡 |
| `17_estate_details_overview.png` | M7-05 初版全景：庄园栅栏、灯柱、溪边长椅、土路与动态溪流 |
| `18_courtyard_closeup.png` | M7-05 前院近景：橡木围栏、铁艺暖灯柱、石花坛与正门 |
| `19_well_lantern_closeup.png` | M7-05 细节近景：灰白石井、木架屋顶、灯柱、餐桌椅与柴堆 |
| `20_m705_completion_overview.png` | **M7-05 补全最终全景**：木桶、花盆花园、餐桌食物与餐具齐备 |
| `21_garden_barrels_closeup.png` | **M7-05 补全正门近景**：橡木桶、陶土花盆、对称花圃与灯柱 |
| `22_tableware_closeup.png` | **M7-05 补全餐桌近景**：白瓷盘、烤肉/面包、果盘苹果、酒瓶与高脚杯 |

复现命令（固定白天、禁用存档以避免游戏时间推进到夜晚）：

```bash
AetherDemo001.exe --no-save --hour=14 --spawn=12,0,60 \
  --screenshot=Demo001/Docs/Compare/M7/20_m705_completion_overview.png
AetherDemo001.exe --no-save --hour=14 --spawn=0,0,4 \
  --screenshot=Demo001/Docs/Compare/M7/21_garden_barrels_closeup.png
AetherDemo001.exe --no-save --hour=14 --spawn=11,0,12.5 \
  --screenshot=Demo001/Docs/Compare/M7/22_tableware_closeup.png
```

M7-04 / M7-05 验收结果：Debug / Release `/W4` 零警告零错误；CTest Debug 473/473、OW-026 冒烟 18/18、Demo001 冒烟 20/20 全部通过；`Build/Packages/Demo001-Release` **103 files / 62,041,447 bytes `VERIFIED`**（含 `manifest.json` 共 104 files / 62,053,866 bytes），4 个新 glTF 全部入包，独立包截图与 `Demo001Final.png` 一致，0 `[ERROR]`。

---

## 八、改动文件清单

- `CMakeLists.txt`：加入 `GBufferInstanced` 着色器复制与 `AETHER_GBUFFER_INSTANCED_SHADER_PATH`。
- `Engine/Renderer/Shaders/GBufferInstanced.hlsl`：新增实例化 GBuffer 着色器。
- `Engine/Renderer/Shaders/Water.hlsl`：新增 `creekFlow` 流动/浅深水/泡沫分支。
- `Engine/Renderer/PostProcess/ModernPipeline.h/.cpp`：`Stage7Config::WaterFlowEnabled`、`SetWaterTimeSeconds()`、`SubmitInstancedFoliage()`、`DrawInstancedFoliage()`、Water Pass 深度状态过渡。
- `Engine/Renderer/Scene/SceneRenderer.h/.cpp`：新增 `UploadInstancedAsset()`。
- `Engine/Renderer/Water/WaterRenderer.h/.cpp`：`Initialize()` 可选 `depthTestEnabled` 参数（默认 `true`）。
- `Demo001/Source/Main/main.cpp`：接入 WaterSystem、VegetationSystem、密度场坐标修正、物种参数、动态水面配置、M7-04 路缘植被排斥半径、M7-05 庄园道具排斥区（10 处 + 花圃足迹）。
- `Tools/Demo001SceneBuilder/main.cpp`：地形起伏/层混合、隐藏静态 ribbon、溪流音频、M7-04 道路边缘噪声、M7-05 庄园细节布置与资产材质注册（含 `addDetail` 的 `yOffset` 桌面贴合参数与可见 RenderItem 上限断言口径）。
- `Tools/GenerateDemo001Assets.py`：同步地形算法、草叶/河石图集、草丛/高草/河石模型、溪流环境音、M7-04 世界对齐土路贴图与 160 站 9 列 ribbon、M7-05 `ManorDetailAtlas` 与 10 个程序化道具（含 `MeshBuilder::add_disc`）。
- 新增资产：`Content/Demo001/Models/{GrassTuft,TallGrass,CreekRock,ManorFence,LanternPost,StoneWell,WoodenBench,FirewoodStack,StonePlanter,WoodenBarrel,FlowerPot,GardenBed,TablewareSet}.gltf`、`Content/Audio/ManorCreek.wav`。
