# OW-019 / OW-025 编辑器环境工具数据契约

本文件冻结编辑器四类环境工具（地形、植被、道路、水体）与角色/NPC 放置的数据格式、撤销语义、分块序列化与端到端流程。Editor 独占 `Editor/**`，不把编辑逻辑放进 Runtime（项目规范 3.2）；Editor 与 Runtime 共享同一套引擎核心（`AetherScene`、`AetherWorld`、`AetherRenderer`、`AetherPhysics`）。

## 1. 坐标与单位

- 与 `Docs/Architecture/RoadDataContract.md`、`CharacterDataContract.md`、`NavigationDataContract.md` 一致：XZ 水平面、Y 轴向上、米制、左手系。
- 默认编辑区域 `128 m × 128 m`（可调），默认 World Partition Cell 尺寸 `64 m`，`World::CellCoord` 为有符号整数网格坐标。
- 地形高度量化到 `uint16` 并线性映射到 `[MinHeight, MaxHeight]`（默认 `[-12, 12] m`）；4 层 splat 权重为 `uint8`，每格点总和恒为 `255`。

## 2. 工具与状态

`Editor/Tools/EnvironmentToolTypes.h` 定义：

| 工具 | 操作 | 作用对象 |
|---|---|---|
| `TerrainSculpt` | Raise / Lower / Flatten / Smooth | `Scene::TerrainComponent::QuantizedHeights` |
| `TerrainPaint` | 4 层权重归一化混合（Grass/Rock/Snow/Sand） | `Scene::TerrainComponent::SplatWeights` |
| `Vegetation` | Add / Remove / Erase + 物种 ID | `World::VegetationDensityMap` + `SpeciesIds` |
| `Road` | Add / Insert / Move / Delete 控制点、SetTangent / SetWidth / SetSurface | `RoadEditData::ControlPoints` |
| `Water` | Place / Resize / Remove / SetLevel | `WaterEditData` + `Config.WaterLevel` |
| `Actor` | 放置角色或 NPC | `EnvironmentActorEdit` → `Scene::World` 实体 |

笔刷形状 `Circle` / `Square`，衰减 `Constant` / `Linear` / `Smooth`；`EnvironmentBrush::ForEachGridSample` 决定影响格点与权重，影响范围仅覆盖半径内网格，不触碰域外数据。

道路控制点支持显式 Hermite 切线柄（`Tangent`、`TangentLength`）：`EnvironmentEditDocument::ExpandRoadControlPoints` 将带切线柄的控制点展开为 `p - t/3, p, p + t/3` 三个 Catmull-Rom 控制点，因此无需修改 OW-015 `RoadSpline` 契约即可真实影响曲线切线。

水体放置范围由 `WaterEditData::Radius` 控制：`EnvironmentPreview::BuildWaterMesh` 使用 OW-014 `WaterSystem` 生成的岸线裁剪表面，再按圆形编辑区域裁剪三角形，使 Place/Resize/Remove 直接改变水面渲染范围。

## 3. 分块场景序列化

`EnvironmentEditDocument::ToJson()` 输出：

- `config`：分辨率、世界尺寸、Cell 尺寸、水位、高度范围。
- `species`：物种 ID、名称、颜色、密度与高度/坡度约束。
- `cells`：按 `World::CellCoord` 分块的数组，每块含：
  - `terrainX0/Z0/Width/Height` 与 Base64 编码的 `terrainHeights`（uint16）、`terrainSplat`（uint8×4）；
  - `densityX0/Z0/Width/Height` 与 Base64 编码的 `densityValues`（float）、`densitySpecies`（uint8）；
  - `roadIds`、`waterIds`、`actorNames` 归属列表。
- `roads` / `waters` / `actors`：按 ID/名称去重的完整编辑数据。

边界顶点在相邻 Cell 中重复保存，重建时写入相同量化值以保持无损；`TouchedCells` 记录已编辑 Cell，未触碰 Cell 不注入场景，保证默认编辑器画面（如庄园场景）不被空地形覆盖。

Editor 保存场景时：
1. `SceneSerializer::SaveToFile` 保存实体与 `TerrainComponent` / `CharacterComponent` / `NpcComponent`（`__EnvironmentTerrain` 地形实体与角色/NPC 实体）；
2. `EnvironmentEditDocument::SaveToFile` 保存同名 `.env.json` 分块编辑数据；
3. 加载时先读场景再读 `.env.json`，并执行 `SyncFromWorld` 同步实体变换。

## 4. Undo/Redo 与 Play/Stop

`EnvironmentEditCommand` 记录精确的 `before/after` 差异（高度/权重/密度/物种、道路/水体/角色列表、TouchedCells、水位），一次笔刷 Stroke 或一次离散工具操作对应一条命令；`EnvironmentToolset::Undo/Redo` 在命令执行后同步 `Scene::World` 并触发环境预览重建，覆盖全部四类工具操作。

`EnterPlay()` 快照编辑文档与场景实体变换；`ExitPlay()` 恢复文档、实体位置并重建预览，保证 Play/Stop 后状态一致。

## 5. Editor 预览渲染与 Opt-in 保护

`EnvironmentPreview::BuildCpuMeshes` 从编辑文档与 OW-013/014/015 系统生成 `Renderer::MeshData`（64 字节 `Renderer::Vertex`，顶点色携带材质/密度/类型/水深），通过 `Renderer::RenderItem` 追加到 `SceneRenderer::BuildFrame` 的结果，复用引擎现有渲染管线（Stage 7/11 氛围、阴影、后处理）。Editor 与 Runtime 因此共享同一套引擎核心，不引入新的渲染后端或第三方依赖。

## 6. 回归证据

- `Tests/UnitTests/Stage12EnvironmentEditorTests.cpp`：14 项单测（笔刷影响范围与衰减、四种雕刻模式、splat 归一化、植被密度/物种/擦除、道路控制点/切线/撤销、水体放置/缩放/水位/撤销、角色与 NPC 场景序列化往返、分块 JSON 往返、四类工具 Undo/Redo、Play/Stop 快照、Hermite 切线展开、CPU 网格响应、Road/Water 系统消费、非法编辑空命令）。
- `Tests/IntegrationTests/Stage12EnvironmentEditorRenderTests.cpp`：5 项 GPU 集成测试（地形雕刻/材质、植被密度、道路样条、水体范围各一条「编辑→保存→重载→渲染一致」+ 故意扰动检出，以及 OW-025 端到端「创建地形→绘制材质→撒植被→铺道路→放水体→放角色/NPC→保存→Play→停止→重载→渲染一致」）。
- 既有 9 张固定场景基准图全部 PASS；Editor 环境工具默认 opt-in，不改变 Runtime 与既有基准图。
