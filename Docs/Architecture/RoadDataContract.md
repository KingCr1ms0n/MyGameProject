# OW-015 道路数据结构约定（A-Terrain → A-Docs）

适用范围：`Engine/World/Spline/**`、`Engine/Renderer/Road/**`、`Content/Splines/**`，
并为 `OW-017`（Navigation Mesh）、`OW-019`/`OW-025`（编辑器道路工具）与 `OW-020`（内容烘焙）提供冻结契约。

## 1. 坐标与参数约定

- 坐标：左手系、Y 向上、Z 向前，单位米；XZ 为水平面。
- 矩阵：行主序、行向量 `v' = v * M`，HLSL `row_major float4x4`（与全引擎一致）。
- 样条参数：`u ∈ [0, N-1]` 为 Catmull-Rom 段参数（开放样条 N 个控制点、N-1 段；闭合样条 N 段首尾相接）；弧长 `s ∈ [0, TotalLength]` 由每段 24（可配）子采样的累积距离表 + 二分查找确定，保证等距采样误差 < 0.05 m。
- 帧（Frame）：`Tangent` 为沿弧长单位切向；`Right = normalize(Up × Tangent)`（+Z 前进时指向 +X），`Normal = normalize(Tangent × Right)`（朝上）；BankAngle 绕 Tangent 旋转 Right/Normal。`Curvature` 为 XZ 平面有符号曲率（1/m）。
- UV：`U = lateralMeters / TextureTileMeters`，`V = arcLength / TextureTileMeters`，跨 Cell/跨道路按世界尺度平铺，无逐块接缝。

## 2. 核心结构（`Engine/World/Spline/RoadTypes.h`）

| 结构 | 字段 / 职责 |
|---|---|
| `RoadControlPoint` | `Position`（Y 仅提示，实际高度来自 `ITerrainQuery`）、`Width`（路面宽）、`ShoulderWidth`（单侧路肩）、`BankAngle`（弧度）、`SurfaceType`（0 沥青 / 1 碎石 / 2 土路）；属性在段间线性插值 |
| `RoadConfig` | `CellSize`、`StationSpacing`、`BlendWidth`、`ConformOffset`（最小净空）、`CrownHeight`、`MaxGrade`、`SmoothingRadius`、`TextureTileMeters`、`MaxCullDistance`、`NodeSnapRadius`、`IntersectionRadius`、`ArcSamplesPerSegment`、`MaxActiveCells`、`ApplyEarthworksToSurface` |
| `RoadFrame` | `Position/Tangent/Right/Normal`、`Width/ShoulderWidth/BankAngle/SurfaceType`、`ArcLength`、`Curvature` |
| `RoadCrossSectionSample` | `Lateral`（米）、`SurfaceHeight`（渲染高度）、`TerrainHeight`（原始地形）、`EarthworkDelta`（有符号挖填，负=挖方）、`SurfaceWeight`、`ShoulderWeight` |
| `RoadConformStation` | `RoadId`、`ArcLength`、`Frame`、`TerrainCenterHeight`、`ProfileHeight`（平滑 + 坡度限幅后的中心高度）、`SignedCutFill`、`MaxClearanceError`、`Samples[11]` |
| `RoadVertex` | 48 字节 GPU 布局：`Position(12) + EdgeMask(4) + Normal(12) + ShoulderMask(4) + UV(8) + SurfaceType(4) + CutFill(4)`，匹配 `Road.hlsl` 与 `Renderer::RoadSurfaceVertex` |
| `RoadCell` | `CellId/CellX/CellZ/Origin/Size/VertexCount/TriangleCount`，由 `World Partition` Cell 驱动可见性 |
| `RoadStats` | `RoadCount/ActiveCellCount/RoadCellCount/VertexCount/TriangleCount/ConformStationCount/TotalRoadLength/MaxClearanceError/CutVolume/FillVolume` |

### 横断面归一化坐标（`RoadStations`）

`Lateral = {-1.60, -1.25, -1.00, -0.75, -0.40, 0.0, 0.40, 0.75, 1.00, 1.25, 1.60}`：

- `|L| ≤ 1.0`：路面（铺装），带 `CrownHeight * (1 - L²)` 路拱；
- `1.0 < |L| ≤ 1.25`：路肩（宽 `ShoulderWidth`，外缘下降 0.08 m）；
- `1.25 < |L| ≤ 1.60`：过渡带（宽 `BlendWidth`），smoothstep 混合回自然地形；
- 材质权重 `SurfaceWeight / ShoulderWeight / TerrainWeight` 在同一位置之和为 1。

## 3. 地形贴合与挖填（`RoadTerrainConform`）

1. 按 `StationSpacing` 沿弧长采样 `ITerrainQuery::HeightAt` 中心高度；
2. 以 `SmoothingRadius` 为半径做纵向移动平均，再正/反向双向限幅至 `|dY/dS| ≤ MaxGrade`；
3. 逐横断面计算 `desiredY`（路拱 + 路肩 + 过渡）与 `EarthworkDelta = desiredY - terrainY`；
4. 渲染高度 `SurfaceHeight = max(desiredY, terrainY + ConformOffset * edgeWeight)`，确保道路在未施加挖填的原始地形上也不穿插；`edgeWeight` 在过渡带平滑降至 0.5，边缘净空 0.02 m；
5. `RoadTerrainConform::EarthworkHeightAt(x, z)` 返回有符号高度增量，供 `OW-010` 地形改写与 `OW-020` 烘焙使用（不受 `ApplyEarthworksToSurface` 影响）。

## 4. 路网拓扑契约（`RoadNetwork`，供 OW-017）

- `RoadNode{Id, Position, Neighbors, EdgeIds}`、`RoadEdge{Id, From, To, RoadId, Length}`、`RoadIntersection{Id, NodeId, Position, EdgeIds, Radius}`（`NodeId` 指向对应 `RoadNode::Id`）。
- 端点距离 ≤ `NodeSnapRadius` 合并为共享节点；端点落在另一条道路内部生成 T 型交叉；两条中心线距离 ≤ `IntersectionRadius/2` 生成 X 型交叉并分裂对应边。
- 查询 API：`GetNodes/GetEdges/GetIntersections/FindNode/GetConnectedComponents/AreConnected/FindNearestRoad/GetTotalEdgeLength`。`FindNearestRoad` 返回边段最近的 `RoadId` 与水平距离。

## 5. 流式与渲染边界

- `RoadSystem::Initialize(const ITerrainQuery*, RoadConfig)` → `AddRoad` → `ActivateCell/DeactivateCell` → `Update(cameraPosition)` → `GetMesh()` / `GetNetwork()` / `GetConform()` / `GetStats()`。
- `AetherWorld` 不链接 `AetherRenderer`；`RoadVertex` 与 `Renderer::RoadSurfaceVertex` 通过 `static_assert` 布局一致性转换，公共头不引入 `Aether::World` 命名空间以避免既有测试 `World` 歧义。
- `RoadRenderer` 为独立 opt-in 管线（不在 `ModernPipeline` 默认 9 张基准图中生效），开启深度测试与深度写入，`Road.hlsl` 提供沥青/碎石/土路材质混合、路肩、过渡、车辙、中心虚线与挖填色彩提示。

## 6. 验收证据

- 单测：`Tests/UnitTests/Stage12RoadTests.cpp`（10 项，覆盖控制点经过、弧长单调与均匀、切/法线连续、贴合净空与边缘连续、挖填体积、材质权重与 UV、拓扑连通、Cell 卸载、确定性与距离剔除、闭合样条与最大坡度）。
- GPU 集成：`Tests/IntegrationTests/Stage12RoadRenderTests.cpp` + `Tests/Baselines/RoadGolden.png`；绘制同一 `ITerrainQuery` 解析地形网格做深度对照，逐像素断言道路中心线 100% 通过深度测试（无穿插），并检出关闭材质混合/关闭路肩/下沉贴合偏置/道路宽度减半四类扰动；D3D12 Debug Layer 错误数 0。
- 数据样例：`Content/Splines/RoadNetworkExample.json`。
