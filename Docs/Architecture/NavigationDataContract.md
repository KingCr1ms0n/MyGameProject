# OW-017 导航网格与寻路数据契约

本文件固定 `OW-017` Navigation Mesh 与寻路的数据结构、第三方版本及接口约定，供 `OW-018` NPC 路径跟随、`OW-020` WorldBaker、`OW-024` 开放世界集成测试消费。遵循规范 12.2「先冻结接口契约再实现」与规范 2.1「第三方依赖记录版本与许可证」。

## 1. 第三方依赖记录

| 名称 | 版本 | 许可证 | 使用目的 | 目录 |
|---|---|---|---|---|
| RecastNavigation / Detour | `v1.6.0`（固定 tag，源码包 `ThirdParty/recastnavigation-1.6.0.tar.gz`） | Zlib（`ThirdParty/recastnavigation-1.6.0/License.txt`） | 导航网格体素化、轮廓/多边形生成、A* 与漏斗平滑路径查询 | `ThirdParty/recastnavigation-1.6.0` |

仅编译 `Recast/Source` 与 `Detour/Source` 共 18 个 `.cpp`，以 `AetherRecast` 静态库接入（`/W0` 隔离第三方警告），不启用 RecastDemo / Tests / DetourCrowd。Recast/Detour 头文件仅出现在 `Engine/Gameplay/Navigation/` 的 `.cpp` 内，所有引擎公共头保持纯 C++20 接口。

## 2. 坐标与单位

- 引擎左手系、Y 轴向上，单位为米/秒；与 `ITerrainQuery`、`OW-016 CharacterController` 完全一致，无需坐标镜像。
- `NavCellCoord{ X, Z }` 为 World Partition 有符号二维网格坐标，对应世界 XZ 区间 `[X*CellSize, (X+1)*CellSize) × [Z*CellSize, (Z+1)*CellSize)`；Detour tile 使用 `(tileX = X, tileY = Z)`，原点 `(0,0,0)`。
- 体素 XZ 分辨率 `cs = VoxelSize`（默认 `0.5 m`），垂直分辨率 `ch = VoxelHeight`（默认 `0.15 m`），与 `CharacterComponent::Radius=0.35`、`MaxStepHeight=0.45`、`MaxSlopeDegrees=48` 对齐。

## 3. 契约类型 `Engine/Gameplay/Navigation/NavigationTypes.h`

```cpp
struct NavCellCoord { int32_t X = 0, Z = 0; };
struct NavMeshConfig {
    float CellSize = 64.0f, VoxelSize = 0.5f, VoxelHeight = 0.15f;
    float AgentRadius = 0.35f, AgentHeight = 1.8f, AgentMaxClimb = 0.45f;
    float AgentMaxSlopeDegrees = 48.0f;
    float MaxSimplificationError = 1.3f, MaxEdgeLength = 12.0f;
    float MinRegionArea = 2.0f, MergeRegionArea = 6.0f;
    float DetailSampleDistance = 6.0f, DetailSampleMaxError = 1.0f;
    float VerticalPadding = 2.0f, MaxBakeHeight = 64.0f;
    uint32_t MaxTiles = 1024u, MaxPolysPerTile = 2048u;
    uint32_t MaxPathPolyCount = 512u, MaxStraightPathPoints = 128u;
    uint32_t QueryNodePoolSize = 4096u, PartitionType = 1u; // 0 Watershed / 1 Monotone / 2 Layer
};
struct NavObstacleBox { uint32_t Id; Math::Vector3 Min, Max; };
struct OffMeshLink { uint32_t Id; Math::Vector3 Start, End; float Radius; bool Bidirectional; unsigned char Area; };
struct NavPathPoint { Math::Vector3 Position; unsigned char Area; bool OffMeshConnection; uint32_t UserId; };
struct NavPathResult { bool Success; std::vector<NavPathPoint> Points; float TotalLength; uint32_t CorridorPolyCount; };
struct NavTileBlob { NavCellCoord Coord; int32_t TileX, TileZ; std::vector<uint8_t> Data; };
struct NavMeshStats { /* tile/poly/voxel counts, obstacle/link counts, bake/query timings, memory */ };
```

区域与标志：`NavArea::Ground = 1`、`Road = 2`、`OffMesh = 3`、`Null = 0`；`NavFlags::Walk = 1`、`OffMesh = 2`。`dtQueryFilter` 地面代价 `1.0`、道路代价 `0.65`，使 NPC 优先沿 OW-015 道路行进。

## 4. `INavigationQuery` 冻结接口

```cpp
class INavigationQuery {
public:
    virtual bool IsCellLoaded(NavCellCoord cell) const noexcept = 0;
    virtual bool ProjectPoint(const Math::Vector3& point, Math::Vector3& outProjected,
                              float searchRadius = 4.0f) const noexcept = 0;
    virtual NavPathResult FindPath(const Math::Vector3& start, const Math::Vector3& end,
                                   float maxPathLength = 0.0f) const noexcept = 0;
    virtual bool HasLineOfSight(const Math::Vector3& start,
                                const Math::Vector3& end) const noexcept = 0;
    virtual bool AddDynamicObstacle(uint32_t id, const NavObstacleBox& box) = 0;
    virtual bool RemoveDynamicObstacle(uint32_t id) = 0;
    virtual const NavMeshStats& GetStats() const noexcept = 0;
};
```

`FindPath` 先 `findNearestPoly` 投影端点，再 `findPath`（A*）生成多边形走廊，最后 `findStraightPath(..., DT_STRAIGHTPATH_AREA_CROSSINGS)` 做漏斗平滑。`maxPathLength > 0` 时按平滑后总长度拒绝超长路径。Cell 卸载后 `dtNavMesh::removeTile` 并重建 `dtNavMeshQuery`，后续查询返回 `false` 而不访问已释放 tile。

## 5. 体素化与流式实现 `NavigationSystem` / `NavMeshVoxelizer`

- `NavMeshVoxelizer::BuildTile` 按 `CellSize + 2*borderSize*cs` 生成高度场网格（含邻居边界以保证跨 Cell 连续），采样 `ITerrainQuery::HeightAt`，叠加 `RoadSystem::GetConform().GetStations()` 的道路横断面高度并标记 `NavArea::Road`，再把 `NavObstacleBox` 的六面体以 `RC_NULL_AREA` 光栅化挖空；依次执行 `rcMarkWalkableTriangles` → `rcRasterizeTriangles` → 三类 span 过滤 → `rcBuildCompactHeightfield` → `rcErodeWalkableArea` → 区域划分 → `rcBuildContours` → `rcBuildPolyMesh` → `rcBuildPolyMeshDetail` → `dtCreateNavMeshData`。
- `NavigationSystem` 维护 `dtNavMesh` + 单一 `dtNavMeshQuery` + `unordered_map<NavCellCoord, dtTileRef>`：
  - `ActivateCell`/`BakeCell`/`DeactivateCell`：按 Cell 增删 tile，支持 World Partition 流式激活。
  - `BakeArea(minCell, maxCell)`：批量烘焙，供 `OW-020 WorldBaker` 与 1 km² 性能预算验收。
  - `ExportTiles()`/`LoadTile()`：导出/载入 Detour 二进制 tile（校验 `DT_NAVMESH_MAGIC` 与 `DT_NAVMESH_VERSION = 7`），供烘焙产物与流式缓存。
  - `AddOffMeshLink`/`RemoveOffMeshLink`：按 `Start` 所属 Cell 附着到 tile，并重建相关 Cell。
  - `AddDynamicObstacle`/`RemoveDynamicObstacle`：重烘焙受影响 Cell 挖空/恢复可走区域。
- `PhysicsWorld` 静态碰撞几何通过 `NavObstacleBox` 适配层传入，不把 Jolt 类型引入导航模块。

## 6. 回归证据与性能预算

- `Tests/UnitTests/Stage12NavigationTests.cpp`：12 项单测（体素化、多边形邻接与 A* 连续性、陡坡阻塞、off-mesh link、动态障碍挖空/恢复、Cell 卸载查询安全、跨 Cell 流式、tile 序列化往返、道路可走性、1 km² 烘焙与查询预算、契约与非法输入、空地形处理）。
- `Tests/IntegrationTests/Stage12NavigationIntegrationTest.cpp`：Jolt `CharacterVirtual` 按 Detour 路径绕开障碍从 A 到 B，断言不穿透地面与障碍墙。
- 性能预算：1 km²（16×16 @ 64 m，`VoxelSize=1.0 m`）烘焙 < 45 s，单次路径查询平均 < 50 ms；默认配置下 9 张 Stage 11 基准图与 `Stage8PhysicsTests.*`、`Stage12CharacterTests.*` 不回归。
