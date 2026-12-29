# AetherEngine Planned 功能清单

> 依据 `Docs/Audit/CurrentImplementationAudit.md`（AUDIT-001）与 `Docs/Audit/NextDevelopmentRoadmap.md`（Stage 12 路线图）。
> 本清单是「未实现功能一律标注为 Planned」的唯一索引；每完成一项独立任务，将其状态改为 Implemented 并附 Git 提交号，同时更新 `Docs/Architecture/OverallArchitecture.md` 与 `README.md`。
>
> **状态定义**：`Planned` 仅有设计/任务条目，不得描述为已实现；`In Progress` 正在开发；`Implemented` 有源码、接口与测试实证。

## 1. 开放世界 14 项核查总表（审计第三章）

| 核查项 | 审计基线状态 | 当前状态 | 对应 Task ID | 目标模块 |
|---|---|---|---|---|
| 真正的 Terrain System | Missing | Implemented（高度场/splatmap/碰撞/序列化/GPU 分层混合已实证） | `OW-010` (N-02) | `Engine/World/Terrain/` |
| Terrain Chunk + LOD | Missing | Implemented（四叉树 LOD、geomorph/边界缝合、chunk 流式、HLOD 合并与 GPU 接缝回归已实证） | `OW-011` (N-03) | `Engine/World/Terrain/Chunk/` |
| 完整 Vegetation System | Missing | Implemented（生物群系/密度图/确定性散布/坡度高度排斥/LOD 交叉淡入/风动画/按 Cell 流式/碰撞交互开关，GPU 基准与三类扰动检出已实证） | `OW-013` (N-04) | `Engine/World/Vegetation/` |
| GPU Instancing 植被批处理 | Missing | Implemented（通用实例框架 + 植被按 Cell 批分组与 `InstanceSource`/`GpuWindData` 输出；100k Draw Call 预算与 GPU 回归已实证） | `OW-012` (N-05)、`OW-013` | `Engine/Renderer/Instancing/`、`Engine/World/Vegetation/` |
| Water System | Missing | Implemented（Gerstner 波、岸线裁剪/泡沫、浅水深色、屏幕空间反射/折射、浮力与 PhysicsWorld 交互、按 Cell 流式水面、opt-in Water Pass 与 `WaterGolden.png` 回归） | `OW-014` (N-06) | `Engine/World/Water/`、`Engine/Renderer/Water/` |
| Spline 道路系统 | Missing | Implemented（Catmull-Rom 弧长样条、地形贴合与挖填、路面/路肩/过渡材质混合、按 Cell 流式道路网格、路网拓扑、`Road.hlsl` 与 `RoadGolden.png` 像素级无穿插回归已实证） | `OW-015` (N-07) | `Engine/World/Spline/`、`Engine/Renderer/Road/` |
| 完整 World Partition | Missing | Implemented（Cell/Grid、Data Layer、HLOD、Origin Shifting 核心 `OW-008` + Runtime 流式链路 `OW-009` + 分块地形/植被/水体/道路/角色/NPC 与开放世界集成场景 `OW-010`–`OW-024` 均已实证） | `OW-008` (N-01)、`OW-009` (E-04)、`OW-010`–`OW-024` | `Engine/World/` |
| 真正的资源异步加载与安全卸载 | Partial | Implemented（异步上传/延迟释放/依赖图/导入缓存/热重载与 Cell 流式产品链路已实证） | `OW-004`/`OW-005`/`OW-006`/`OW-009` | `Engine/Core`、`Engine/RHI`、`Engine/Resource` |
| 完整角色控制器 | Missing | Implemented（`JPH::CharacterVirtual` 封装、地面/坡度/台阶、第三人称相机碰撞、走/跑/跳/落/游状态机、地形跟随、InputActionMap 映射、ScriptBindings 角色绑定、自由飞行↔角色模式切换与 `CharacterGolden.png` 回归） | `OW-016` (N-08) | `Engine/Gameplay/Character/`、`Engine/Physics/` |
| Navigation Mesh 与寻路 | Missing | Implemented（Recast/Detour 1.6.0（Zlib）、按 Cell 分块体素化/烘焙、A* + 漏斗平滑、off-mesh link、动态障碍挖空恢复、tile 序列化流式与 `INavigationQuery` 契约；12 项单测 + 角色沿路径无穿透集成测试 + 1 km² 性能预算） | `OW-017` (N-09) | `Engine/Gameplay/Navigation/`、`ThirdParty/recastnavigation-1.6.0` |
| NPC 行为系统 | Missing | Implemented（行为树/黑板/Tick/条件与动作节点、JSON spec + Lua 定义与热重载 `ScriptBindings`、视锥/听觉感知、`INavigationQuery` 路径跟随、群体/Cell 调度与休眠、任务/物品/战斗最小闭环、24 NPC 同屏寻路避障集成测试） | `OW-018` (N-10) | `Engine/Gameplay/AI/`、`Engine/Scene/Component/NpcComponent.h`、`Content/Scripts/NpcBehavior.lua` |
| 编辑器地形/植被/道路/水体工具 | Missing | Implemented（地形雕刻/材质绘制、植被密度与物种笔刷、样条道路控制点/切线/宽度/表面、水体放置/范围/水位、角色/NPC 放置；按 `Cell` 分块 `.env.json` 序列化、Undo/Redo、Play/Stop 快照恢复、Editor 预览渲染与端到端「创建→绘制→散布→铺路→放水体→放角色/NPC→保存→Play→停止→重载」验证） | `OW-019`/`OW-025` (N-11) | `Editor/Tools/` |
| 现有庄园场景作为环境集成测试基础 | Partial | Implemented（庄园场景与新增开放世界场景 `OpenWorldTest.scene.json` 共同构成双集成测试基础，8 机位基准图与 5 项 GPU 集成测试已实证） | `OW-024` (N-13) | `Content/Scenes/ManorEstate.scene.json`、`Content/Scenes/OpenWorldTest.scene.json` |
| 内容烘焙与开放世界集成测试场景 | Missing | Implemented（内容烘焙工具链 `OW-020` 与开放世界集成测试场景/8 机位基准图 `OW-024` 均已交付） | `OW-020` (N-12)、`OW-024` (N-13) | `Tools/`、`Content/Scenes/OpenWorldTest.scene.json` |

## 2. 现有功能完善（Enhance，E-01–E-12）

| ID | 项目 | 当前状态 | Task ID | 已交付证据 |
|---|---|---|---|---|
| E-01 | Core 任务系统/EventBus/Time/FileSystem/Config/Memory | **Implemented** | `OW-001` | `Engine/Core/{Threading,Events,Time,FileSystem,Config,Memory}/`，`ff21ec1` |
| E-02 | GPU 延迟释放队列 | **Implemented** | `OW-004` | `FencedReleaseQueue`，`d8ce113` |
| E-03 | Copy 队列异步 GPU 上传 | **Implemented** | `OW-005` | `RHIContext::AsyncUpload`，`5b9cf35` |
| E-04 | ResourceStreamer 产品链路接入 | **Implemented** | `OW-009` | `WorldStreamingController`、Runtime Cell 纹理真实解码/GPU 上传/延迟释放、GameConfig 流式参数 |
| E-05 | 资源依赖图 / `.meta` / 导入缓存 / 热重载 | **Implemented** | `OW-006` | `Engine/Resource/Database/`，`06423c1` |
| E-06 | DXR 静态 BLAS 缓存与 TLAS 增量更新 | **Implemented** | `OW-007` | `D3D12BlasCache`、`UpdateInstances`，`2848122` |
| E-07 | GPU Skinning | **Implemented** | `OW-021` | Compute `Skinning.hlsl` + 64B/骨骼 StructuredBuffer，CPU 仅更新 pose；50 角色 CPU Tick 19.02 ms → GPU Tick 1.29 ms（CPU pose 0.30 ms、GPU compute+copy 0.38 ms），CPU/GPU 像素差异 0 |
| E-08 | Animation State Machine / Blend Tree / IK | **Implemented** | `OW-021` | `AnimationStateMachine`、`BlendTree`（1D/2D）、`AnimationLayer`（Override/Additive）、`InverseKinematics`（两骨解析 + FABRIK）、`RootMotion` |
| E-09 | 编辑器交互基座（Undo/Redo/缩略图/拖放/高亮/网格/FileDialog/Prefab） | **Implemented** | `OW-002` | `EditorCommandStack`、`AssetThumbnailCache`、`AssetOperations`、`Win32FileDialog`、视口网格/坐标轴 |
| E-10 | Virtual Texture / VRS / Mesh Shader | **Implemented（VT + VRS；Mesh Shader 仍 Planned）** | `OW-022` | `VirtualTexturePageTable`/`PhysicalPool`/`Feedback`、软件反馈与硬件 Sampler Feedback 门控、VRS Tier 1/2、设备不支持静默降级；`VirtualTextureGolden.png` 与 2 组扰动检出 |
| E-11 | 性能预算断言与长时压测、开放世界基准扩展 | **Implemented** | `OW-023`、`OW-024`、`OW-026` | `PerformanceBudget` 阈值断言 + `AetherPerformanceStress` 1 小时压测；18 张基准图（10 张 320×240 固定氛围机位含 `virtualtexture` + 6 张 320×240 开放世界机位 + 2 张 1280×720 高分辨率开放世界机位），每开放世界机位 4 组故意扰动检出 |
| E-12 | 文档体系补齐 12 份 + Planned 清单 | **Implemented（首轮）** | `OW-003` | 本清单、`Docs/{Architecture,Rendering,Development,API}/` |

## 3. 新开发（New，N-01–N-13）

| ID | 新系统 | 状态 | Task ID | 前置依赖 |
|---|---|---|---|---|
| N-01 | World Partition（Cell/Grid、Data Layer、HLOD、Origin Shifting） | **Implemented（核心）** | `OW-008` | `OW-004`/`OW-005` |
| N-02 | Terrain 高度场与材质分层 | **Implemented** | `OW-010` | `OW-008` 接口冻结 |
| N-03 | Terrain Chunk + LOD | **Implemented** | `OW-011` | `OW-010` |
| N-04 | Vegetation System | **Implemented** | `OW-013` | `OW-010`、`OW-012` |
| N-05 | GPU Instancing 泛化与植被批处理 | **Implemented** | `OW-012`、`OW-013` | `OW-008` |
| N-06 | Water System | **Implemented** | `OW-014` | `OW-010` |
| N-07 | Spline 道路系统 | **Implemented** | `OW-015` | `OW-010` |
| N-08 | Character Controller | **Implemented** | `OW-016` | `OW-010` |
| N-09 | Navigation Mesh 与寻路 | **Implemented** | `OW-017` | `OW-010`、`OW-015` |
| N-10 | NPC 行为系统 | **Implemented** | `OW-018` | `OW-016`、`OW-017` |
| N-11 | 编辑器环境编辑工具 | **Implemented** | `OW-019`、`OW-025` | `OW-010`/`013`/`014`/`015` |
| N-12 | 内容烘焙工具链（AssetCompiler / WorldBaker） | **Implemented** | `OW-020` | `OW-006`、`OW-010` |
| N-13 | 开放世界集成测试场景与新基准图 | **Implemented** | `OW-024` | 全部系统 API 冻结 |

> `OW-011` 的 GPU 接缝回归已由 `Stage12TerrainLodRender.LodSwitchStaysWithinToleranceAndSkirtsHideSeamCracks` 覆盖（含 MAE/P95/Outlier 容差与裂缝像素断言）；路线图中「`terrain` 机位 + `TerrainGolden.png`」等新基准机位随开放世界集成场景统一归入 `OW-024` 追加，避免改动既有 9 张固定场景基准图。`OW-013` 已新增独立 `vegetation` 机位与 `Tests/Baselines/VegetationGolden.png`（`Stage12VegetationRender` 覆盖基线容差与关闭风/降低密度/关闭交叉淡入三类扰动检出）。`OW-014` 新增独立 `water` 机位与 `Tests/Baselines/WaterGolden.png`（`Stage12WaterRender` 覆盖基线容差与关闭反射/关闭折射/关闭泡沫/波浪时间偏移四类扰动检出）；水面 Pass 默认 `WaterEnabled=false`，保持既有 9 张固定场景基准图不回归。`OW-015` 新增独立 `road` 机位与 `Tests/Baselines/RoadGolden.png`（`Stage12RoadRender` 覆盖基线容差、解析地形网格逐像素无穿插断言与关闭材质混合/路肩/下沉贴合偏置/道路宽度减半四类扰动检出）；数据结构与依赖契约见 `Docs/Architecture/RoadDataContract.md`，`RoadRenderer` 为独立 opt-in 管线，不改动既有 9 张固定场景基准图。`OW-016` 新增独立 `character` 第三人称回归与 `Tests/Baselines/CharacterGolden.png`（`Stage12CharacterRender` 覆盖基线容差、地形跟随/相机碰撞断言与相机距离减半/胶囊缩放/俯仰变化/相机碰撞墙四类扰动检出）；数据结构与依赖契约见 `Docs/Architecture/CharacterDataContract.md`，Runtime 默认 `FreeFly` 且角色模式 opt-in（`--character` / `V` / Lua 切换），不改动既有 9 张固定场景基准图。`OW-017` 接入固定版本 Recast/Detour 1.6.0（Zlib，版本/许可证/用途见 `Docs/Architecture/NavigationDataContract.md`），`Stage12NavigationTests` 12 项单测覆盖体素化、邻接与 A* 连续性、陡坡阻塞、off-mesh link、动态障碍、Cell 卸载安全、tile 序列化、道路可走性与 1 km² 烘焙/查询预算（烘焙 < 45 s、查询均值 < 50 ms），`Stage12NavigationIntegrationTest` 验证角色沿路径绕障无穿透，不引入渲染变化。`OW-018` 契约见 `Docs/Architecture/NpcBehaviorDataContract.md`，`Stage12NpcTests` 12 项单测覆盖行为树节点组合/失败传播/并行与装饰/Running 记忆/黑板/JSON spec 与热重载 revision/视锥听觉/路径推进/Cell 调度与群体/序列化往返/任务物品战斗闭环/Cell 卸载与 Lua 热重载，`Stage12NpcIntegrationTest` 验证 24 NPC 同时寻路、分离避障、帧时间预算与 Cell 卸载/恢复无悬空句柄；`Content/Scripts/NpcBehavior.lua` 提供脚本定义行为树与热重载示例，Runtime 中 NPC/导航系统 opt-in（仅当场景含 `NpcComponent` 时启用），不改动既有 9 张固定场景基准图。

> `OW-024` 交付第二个可加载集成测试基础 `Content/Scenes/OpenWorldTest.scene.json`（`AetherOpenWorldSceneBuilder.exe --verify` 校验 57 实体 / 4 地形块 / 1 角色 / 3 NPC）。`Tests/IntegrationTests/OpenWorldGoldenScene.h` 从该 JSON 重建地形 splat 顶点色网格、植被、水体、道路、分区接缝与角色/NPC，提供 8 个确定性机位（`terrain`/`vegetation`/`water`/`road`/`worldpartition`/`gameplay` 为 320×240，`highres_overview`/`highres_gameplay` 为 1280×720）与 8 张对应 `OpenWorld*Golden.png`；每机位 4 组故意扰动（太阳方向、曝光/雾、相机位姿、内容组）由 `Stage12OpenWorldRender` 5 项 GPU 集成测试验证 ≥2 组检出，0 Debug Layer 错误。为支持开放世界单帧 76 个渲染项，`Renderer::kMaxRenderItems` 由 32 提升至 128；既有 10 张固定氛围基准图路径与容差不变。

> `OW-019`/`OW-025` 契约见 `Docs/Architecture/EnvironmentEditorDataContract.md`，编辑逻辑全部位于 `Editor/Tools/**`（不进入 Runtime）：`EnvironmentEditDocument` 按 `World::CellCoord` 分块序列化为 `.env.json`（Base64 POD 数组），与 `SceneSerializer` 的实体/组件配合；`EnvironmentToolset` 的 `EnvironmentEditCommand` 记录精确 before/after delta，Undos/Redos 覆盖四类工具全部操作及 Play/Stop 快照；`EnvironmentPreview::BuildCpuMeshes` 生成地形/植被/道路/水体预览网格并通过 `Renderer::RenderItem` 复用引擎管线，未触碰 Cell 时不注入默认地形（opt-in 保护）。`Stage12EnvironmentEditorTests` 14 项单测覆盖笔刷影响范围/衰减、四种雕刻模式、四层 splat 归一化、植被物种与擦除、道路控制点/切线/宽度/Undo、水体放置/范围/水位/Undo、Actor 放置与 `SceneSerializer` 往返、分块文档序列化往返、四类工具 Undo/Redo、Play/Stop 恢复、Hermite 切线展开、预览 CPU 网格、道路/水体系统消费编辑文档与无效编辑无命令；`Stage12EnvironmentEditorRenderTests` 5 项 GPU 集成测试覆盖四类工具「编辑→保存→重载→渲染一致」与故意扰动检出及端到端全流程，既有 9 张固定场景基准图 `--compare` 全部 PASS。

> `OW-020` 已实现 `Engine/Resource/Baking`（`BakedArtifactFormat`/`BakedChecksum`/`BakedManifest`/`BakedWorldLoader`）与 `Tools/AssetCompiler`、`Tools/WorldBaker` 两个离线工具；独立 CMake 目标 `AetherBaking`/`AetherBakingTools` 避免 `AetherResource` 反向链接 `AetherWorld`/`AetherGameplay`。烘焙产物按 `CellCoord` 分块、含 magic/version/FNV-1a 校验和，支持确定性输出、版本兼容、增量烘焙与 `BakedWorldLoader` 重建；`AetherGamePackager` 打包清单包含烘焙产物并输出 `VERIFIED ... (baked)`。`Stage12BakingTests` 8 项单测 + `Stage12BakingIntegrationTests` 2 项集成测试覆盖产物确定性、版本兼容、校验和、增量烘焙、Runtime 加载渲染一致与打包清单校验。
>
> `OW-021` 已实现 `AnimationStateMachine`（ExitTime/优先级/CrossFade 中断冻结）、`BlendTree`（1D/2D 权重与增量 slerp）、`AnimationLayer`（Override/Additive 层叠加与骨骼掩码）、`InverseKinematics`（两骨解析解 + FABRIK 精修）与 `RootMotion`（位移/旋转积分），以及 `Skinning.hlsl` Compute GPU 蒙皮（每骨骼 64B StructuredBuffer、顶点 64B float4 打包、`asuint()` 还原关节索引）。GPU 路径默认 opt-in，保留 CPU 蒙皮回退；`Stage12AnimationTests` 19 项单测 + `Stage12GpuSkinningRenderTests` 3 项 GPU 集成测试覆盖 50 角色 CPU 蒙皮耗时下降、GPU 计时与 CPU/GPU 像素一致，Stage8 动画/庄园回归全过。
>
> `OW-022` 已实现 `VirtualTexturePageTable`/`VirtualTexturePhysicalPool`/`VirtualTextureFeedback`/`VirtualTextureSystem`/`VirtualTextureRenderer`、`VirtualTexture.hlsl` 与 `VirtualTextureFeedback.hlsl`、`Engine/RHI/D3D12/Vrs`（VRS Tier 1/2、Sampler Feedback 能力门控与硬件反馈 UAV），并贯通 `GameConfig` 的 `virtualTexture`/`vrs` opt-in 开关与命令行覆盖。设备不支持时静默回退普通采样，既有 9 张固定场景基准图路径零改动；新增独立 `virtualtexture` 机位与 `Tests/Baselines/VirtualTextureGolden.png`，`Stage12VirtualTextureTests` 11 项单测 + `Stage12VirtualTextureRenderTests` 5 项 GPU 集成测试覆盖页表映射/淘汰/反馈解析/降级路径、确定性像素、能力门控与 2 组故意扰动检出。
>
> `OW-023` 已实现 `Engine/Core/Profiling/PerformanceBudget.{h,cpp}`（CPU/GPU/Wall 帧时间 P50/P95/P99/Max、卡顿比例、Draw Call/三角形峰值、显存高水位与 1 小时斜率泄漏检测、高水位回落碎片代理、分块加载与流式准备延迟、日志 `[ERROR]`/`[WARN]` 计数及统一违规报告）与独立 `AetherPerformanceStress` 长时压测工具（真实 D3D12 帧循环 + GPU Timestamp + 世界分区式动态分块注册/注销 + `ResourceStreamer` + `MemoryBudgetManager`，支持 `--duration=3600` 与 `--quick`）。`Stage12PerformanceBudgetTests` 9 项单测 + `Stage12PerformanceBudgetIntegration` 2 项 GPU 集成测试共新增 11 项带明确阈值的性能断言；1 小时长时压测（77035 帧 / 21583 次分块加载，CPU P95 0.98 ms、GPU P95 0.015 ms、显存斜率 302.76 字节/小时、0 `[ERROR]`/`[WARN]`）PASS，结果与报告路径见 `Docs/Development/DevelopmentLog.md`。

## 4. 其他明确 Planned 能力

- **场景复制（Duplicate）**：规范 6.1 要求，`World`/`SceneSerializer` 暂无 clone/duplicate 接口，归入 `OW-002` 后续编辑器迭代。
- **Mesh Shader / Virtual Geometry**：需设备 Tier 支持；`E-10` 的 VT + VRS 已由 `OW-022` 交付，Mesh Shader 尚未实现，延后至后续阶段。
- **高级音频混音/遮挡/混响**：`Engine/Audio` 当前完成 miniaudio 3D 空间化，归入后续玩法阶段。
- **物理约束/关节/载具**：`Engine/Physics` 当前完成刚体/形状/传感器/RayCast，归入后续玩法阶段。
- **电影级 3D 场景内容、战斗、任务、物品系统**：属于引擎完成后的独立游戏内容阶段，不在 Stage 12 引擎范围内。
