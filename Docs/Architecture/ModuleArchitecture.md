# 模块架构说明

> 与 `CMakeLists.txt` 中的 CMake target 一一对应；未实现模块见 `Docs/PlannedFeatures.md`。

## 分层

```
Platform / Core                 基础服务（无渲染依赖）
    ↓
RHIInterface → RHID3D12 → RHI   后端中立接口 / D3D12 实现 / 上下文编排
    ↓                     ↓
Renderer ← Resource       GPU 资源创建、场景渲染、资产导入与缓存
    ↓                     ↓
Scene / Animation / Physics / Audio / Scripting
    ↓
EditorUI / Editor / Runtime / GameFramework / Tools
```

## 现有 CMake Target

| Target | 类型 | 主要目录 | 外部依赖 | 职责 |
|---|---|---|---|---|
| `AetherCore` | STATIC | `Engine/Core/**` | 无 | 日志、自研数学、图像差异、性能统计、任务图、事件总线、时间、文件系统/监听、配置、内存记账、延迟释放队列 |
| `AetherPlatform` | STATIC | `Engine/Platform/Windows/**` | `user32`、`gdi32`、`ole32`、`shell32` | Win32 窗口、输入、`Win32FileDialog`（`IFileDialog`） |
| `AetherRHIInterface` | INTERFACE | `Engine/RHI/**` | 无 | 后端中立 RHI 抽象与类型，不引入 D3D12 头文件 |
| `AetherRHID3D12` | STATIC | `Engine/RHI/D3D12/**` | `d3d12`、`dxgi`、`dxcompiler` | Device/Queue/List/Buffer/Texture/SwapChain/Fence/Descriptor/Pipeline/Timestamp/RayTracing、`Vrs/` VRS Tier 1/2 与 Sampler Feedback 能力门控 |
| `AetherRHI` | STATIC | `Engine/RHI/RHIContext.*`、`RHIFactory.*` | `AetherRHID3D12` | 后端工厂、`RHIContext` 帧编排、Copy 队列异步上传、延迟释放 |
| `AetherApplication` | STATIC | `Engine/Application/**` | `AetherCore`、`AetherPlatform`、`AetherRHI` | 引擎生命周期、消息循环、Resize 协调 |
| `AetherRenderer` | STATIC | `Engine/Renderer/**` | `AetherRHI`、`AetherAnimation` | Mesh/Texture/Material/Scene/Shaders/Deferred/PostProcess/RenderGraph/Culling/Instancing/Optimization/Water/Road、`VirtualTexture*`（页表/物理池/软件反馈/VRS）、GPU Compute Skinning 着色器 |
| `AetherResource` | STATIC | `Engine/Resource/**` | `AetherCore`、Assimp 5.4.3、DirectXTex sept2023 | `AssetId`/`AssetManager`、glTF 与 PNG 导入、依赖图、`.meta`、导入缓存、热重载、Streaming |
| `AetherScene` | STATIC | `Engine/Scene/**` | `AetherCore` | Generational Slot Map `World`/`Entity`、9 类 Component（含 `CharacterComponent`）、Transform 层级、JSON 序列化 |
| `AetherWorld` | STATIC | `Engine/World/**` | `AetherCore`、`AetherScene`、`AetherResource` | `WorldSpace`（Cell/Grid 与 Origin Shifting）、`Cell`/`CellLayer`、`CellLifecycle`、`HLOD`、`WorldPartition`、分块序列化、`WorldStreamingController`、`ITerrainQuery`、`TerrainHeightfield`、`TerrainChunk`/`TerrainQuadtree`/`TerrainChunkStreamer`、`VegetationDensityMap`/`VegetationScatter`/`VegetationSystem`、`WaterWaves`/`WaterShoreline`/`WaterBuoyancy`/`WaterSystem`、`Engine/World/Spline` `RoadSpline`/`RoadTerrainConform`/`RoadSurfaceBuilder`/`RoadNetwork`/`RoadSystem` |
| `AetherAnimation` | STATIC | `Engine/Animation/**` | `AetherCore` | Skeleton/Clip/Controller、采样与混合、CPU 蒙皮、`AnimationStateMachine`/`BlendTree`（1D/2D）/`AnimationLayer`（Override+Additive）/`InverseKinematics`/`RootMotion`、GPU 蒙皮 pose 与骨骼矩阵计算 |
| `AetherPhysics` | STATIC | `Engine/Physics/**` | Jolt 5.3.0 | 刚体、碰撞形状、传感器、事件、RayCast、`JPH::CharacterVirtual` 角色胶囊封装 |
| `AetherAudio` | STATIC | `Engine/Audio/**` | miniaudio | Listener、3D 空间音源、衰减与 cone |
| `AetherScripting` | STATIC | `Engine/Scripting/**` | `AetherLua` | Lua 5.4.7 运行时、`engine` 绑定、热重载 |
| `AetherGameFramework` | STATIC | `Runtime/Game/GameProject.*`、`GameConfig.*` | `AetherCore` | 数据驱动项目/渲染/输入配置与命令行覆盖 |
| `AetherRecast` | STATIC | `ThirdParty/recastnavigation-1.6.0/{Recast,Detour}/Source` | 无 | Recast/Detour 1.6.0（Zlib）、`DT_POLYREF64`，`/W0` 屏蔽第三方警告 |
| `AetherGameplay` | STATIC | `Engine/Gameplay/Character/**`、`Engine/Gameplay/Navigation/**`、`Engine/Gameplay/AI/**` | `AetherCore`、`AetherScene`、`AetherPhysics`、`AetherWorld`、`AetherRenderer`、`AetherPlatform`、`AetherGameFramework`、`AetherRecast`（PRIVATE） | `CharacterController`（`JPH::CharacterVirtual` + 地形贴合/坡度台阶/走跑跳落游状态机/第三人称相机碰撞/模式切换）、`BuildCharacterInput` 输入映射、`NavigationSystem`/`NavMeshVoxelizer` 与 `INavigationQuery`、`BehaviorTree`/`Blackboard`/`NpcPerception`/`NpcPathFollower`/`NpcScheduler`/`NpcSystem`（OW-018 NPC 行为系统） |
| `AetherBaking` | STATIC | `Engine/Resource/Baking/**` | `AetherCore`、`AetherScene`、`AetherResource`、`AetherWorld`、`AetherGameplay`、`AetherRecast` | OW-020 烘焙产物格式（magic/version/FNV-1a）、`BakedManifest`、`BakedWorldLoader`（`HydrateRoads`/`HydrateNavigation`）；独立目标避免 `AetherResource` 反向链接 `AetherWorld`/`AetherGameplay` |
| `AetherBakingTools` | STATIC | `Tools/AssetCompiler/AssetCompiler.*`、`Tools/WorldBaker/{WorldBaker,EnvironmentSourceAdapter}.*`、`Editor/Tools/EnvironmentEditDocument.cpp` | `AetherBaking` | 确定性分块烘焙、增量烘焙与 `AssetCompiler` 命令行核心 |
| `AetherImGui` | STATIC | `ThirdParty/imgui-1.92.2b` | 无 | Dear ImGui 1.92.2b（`/W0` 屏蔽第三方警告） |
| `AetherEditorUI` | STATIC | `Editor/UI/**`、`Editor/Tools/**` | `AetherImGui`、`AetherRenderer`、`AetherScene`、`AetherWorld` | `EditorState`、`EditorCommandStack`、`AssetThumbnailCache`、`AssetOperations`、`ImGuiRenderer`、`EditorUI`；`EnvironmentToolTypes`/`EnvironmentBrush`（CPU-only 笔刷数学）、`EnvironmentEditDocument`（按 `Cell` 分块 `.env.json` 序列化）、`EnvironmentToolset`（四类工具与 before/after delta 撤销命令）、`EnvironmentPreview`（预览网格与 `RenderItem` 追加） |
| `AetherEditor` | EXECUTABLE | `Editor/Main/main.cpp` | `AetherEditorUI`、`AetherApplication`、`AetherWorld` | 完整编辑器应用（含四类环境编辑工具与 Play/Stop 状态恢复） |
| `AetherRuntime` | EXECUTABLE | `Runtime/Main/main.cpp` | `AetherGameFramework`、`AetherScripting`、`AetherBaking` 等 | 数据驱动独立运行 |
| `AetherGamePackager` | EXECUTABLE | `Tools/GamePackager/main.cpp` | `AetherCore`、`AetherGameFramework`、`AetherBaking` | 打包与 FNV-1a 清单校验（含烘焙产物段、打包后自动 Verify、纯校验 `--verify-only`） |
| `AetherAssetCompiler` | EXECUTABLE | `Tools/AssetCompiler/main.cpp` | `AetherBakingTools` | 烘焙产物编译/增量更新与校验命令行工具 |
| `AetherWorldBaker` | EXECUTABLE | `Tools/WorldBaker/main.cpp` | `AetherBakingTools` | 按 `CellCoord` 分块烘焙地形/植被/道路/navmesh |
| `AetherRenderBaseline` | EXECUTABLE | `Tools/RenderBaseline/main.cpp` | 固定场景库 | 18 机位（10 氛围机位 + 8 开放世界机位含 2 张 1280×720）基准图 `--capture`/`--compare`，开放世界机位支持 `--perturb` |
| `AetherOpenWorldSceneBuilder` | EXECUTABLE | `Tools/OpenWorldSceneBuilder/main.cpp` | `AetherScene` | OW-024 确定性生成并 `--verify` 校验 `Content/Scenes/OpenWorldTest.scene.json` |
| `AetherPerformanceStress` | EXECUTABLE | `Tools/PerformanceStress/main.cpp` | `AetherCore`、`AetherPlatform`、`AetherRHI`、`AetherRenderer`、`AetherResource` | OW-023 1 小时长时压测、分块加载卡顿与显存泄漏/碎片报告 |

## 模块边界约定

- `AetherCore` 不依赖任何图形或窗口模块；线程与异步统一走 `Threading::GlobalTaskGraph()`。
- `AetherResource` 不依赖 RHI/Renderer；GPU 资源由 `AetherRenderer` 创建。
- `AetherScene` 只依赖 `AetherCore`，不持有 GPU 指针；`MeshAsset`/`MaterialAsset` 为稳定 `AssetId`。
- `EditorState` 及其新增 CPU 交互类（`EditorCommandStack`/`AssetThumbnailCache`/`AssetOperations`）不含 ImGui/D3D12 依赖，单元测试可直接链接其源文件。
- `Editor/Tools/**` 编辑逻辑不进入 Runtime（规范 3.2）：`EnvironmentBrush`、`EnvironmentEditDocument`、`EnvironmentToolset` 为 CPU-only；`Editor/Tools/Rendering/EnvironmentPreview.cpp` 仅依赖 `AetherRenderer`/`AetherWorld` 契约输出 `MeshData` 与 `RenderItem`；`AetherWorld` 不链接 `AetherRenderer`，编辑器环境数据契约见 `Docs/Architecture/EnvironmentEditorDataContract.md`。
- `AetherWorld`（`Engine/World/`）提供 Cell/Grid、Data Layer、HLOD、Origin Shifting、分块序列化、`ITerrainQuery`/`TerrainHeightfield`、`Engine/World/Terrain/Chunk` 四叉树 LOD/边界缝合、`Engine/World/Vegetation` 植被系统、`Engine/World/Water` 水体系统与 `Engine/World/Spline` 道路系统；道路数据结构与渲染契约见 `Docs/Architecture/RoadDataContract.md`；`AetherGameplay`（`Engine/Gameplay/Character/`、`Engine/Gameplay/Navigation/`、`Engine/Gameplay/AI/`）提供角色控制器、导航寻路与 NPC 行为系统，仅通过 `ITerrainQuery` 契约头与地形交互，角色契约见 `Docs/Architecture/CharacterDataContract.md`，导航契约与第三方版本/许可证见 `Docs/Architecture/NavigationDataContract.md`（Recast/Detour 头文件仅存在于 Navigation `.cpp` 内，经 `AetherRecast` PRIVATE 链接），NPC 行为契约见 `Docs/Architecture/NpcBehaviorDataContract.md`（`AetherScripting` 仅通过 `ScriptBindings` 回调接入，不反向依赖 Gameplay）；其余规划见 `Docs/Audit/NextDevelopmentRoadmap.md` 与 `Docs/PlannedFeatures.md`。
