# 开发计划

## 已完成阶段（Stage 0–11）

| 阶段 | 内容 | 关键交付 |
|---|---|---|
| Stage 0 | 工程基础设施 | C++20/CMake Presets/MSVC `/W4`/GoogleTest/CTest |
| Stage 1–3 | Win32 窗口与输入、DX12 设备/交换链/帧同步、后端中立 RHI | `AetherPlatform`、`AetherRHIInterface`、`AetherRHID3D12`、`AetherRHI` |
| Stage 4 | 基础 Renderer | 自研数学库、Mesh/Texture/Camera/Transform、像素级测试 |
| Stage 5 | PBR/IBL/阴影 | PBR 材质、Normal Mapping、点光/聚光、Environment Map、IBL、BRDF LUT、Shadow Map、4 级 CSM 与过渡带、Point Cube Shadow、Contact Shadow、PCSS、CSM 光柱 |
| Stage 6 | World / Entity / 资源 | 自研 Generational Slot Map、Component、Transform 层级、AssetId/AssetManager、glTF 导入、场景序列化 |
| Stage 7 | 现代渲染管线 | Render Graph、MRT/GBuffer、Deferred、HDR/Bloom/ACES、TAA/SSAO/GTAO |
| Stage 8 | 动画/物理/音频 | 骨骼蒙皮、Jolt 5.3.0、miniaudio、庄园场景完整集成 |
| Stage 9 | 编辑器 | Dear ImGui 1.92.2b 面板、拾取/Gizmo、Play/Stop、场景保存加载 |
| Stage 10 | 运行时与打包 | GameProject/GameConfig、Lua 5.4.7、独立 Runtime、GamePackager |
| Stage 11 | 电影级氛围渲染与优化 | 大气/体积雾/调色/DOF/MB/SunShafts、性能统计与 GPU 计时、9 张固定场景基准图回归、DXR RTR/RTS、GI、GPU Culling/Driven、LargeScale、Streaming、MemoryOptimization |

## 当前阶段：Stage 12（从渲染引擎到开放世界引擎）

依据 `Docs/Audit/CurrentImplementationAudit.md`（AUDIT-001）与 `Docs/Audit/NextDevelopmentRoadmap.md`：

- **Wave A 基础设施**：`OW-001` Core 任务系统（`ff21ec1`）、`OW-002` 编辑器交互基座、`OW-003` 文档体系与 Planned 清单、`OW-004` GPU 延迟释放（`d8ce113`）、`OW-005` Copy 队列异步上传（`5b9cf35`）、`OW-006` 资源依赖/元数据/导入缓存/热重载（`06423c1`）、`OW-007` DXR BLAS 缓存（`2848122`）。
- **Wave B 世界与环境**：`OW-008` World Partition 接口冻结 → `OW-009` Streamer 接入、`OW-010`–`OW-015` 地形/Chunk LOD/植被/实例化/水体/道路、`OW-019`/`OW-025` 编辑器工具底座与四类工具、`OW-020` 内容烘焙工具链（`AetherAssetCompiler`/`AetherWorldBaker` + `AetherBaking`/`AetherBakingTools`，独立目标避免 `AetherResource` 反向依赖）均已实现。
- **Wave C 玩法与完善**：`OW-016` 角色控制器已实现（`JPH::CharacterVirtual`、地形跟随、第三人称相机碰撞、走/跑/跳/落/游与自由飞行切换，契约见 `Docs/Architecture/CharacterDataContract.md`）；`OW-017` NavMesh 与寻路已实现（Recast/Detour 1.6.0 Zlib、按 Cell 体素化/流式、A* + 漏斗平滑、off-mesh link、动态障碍、tile 序列化、1 km² 性能预算，`Docs/Architecture/NavigationDataContract.md`）；`OW-018` NPC 行为系统已完整接入（行为树/黑板、视锥听觉感知、`INavigationQuery` 路径跟随、群体/Cell 调度与休眠、任务/物品/战斗闭环、Lua 定义与热重载，24 NPC 同屏寻路避障集成测试，契约见 `Docs/Architecture/NpcBehaviorDataContract.md`）；`OW-021` GPU Skinning + Animation State Machine/BlendTree/Layer/IK/RootMotion 已实现（Compute `Skinning.hlsl` 与 64B/骨骼 StructuredBuffer，50 角色 CPU 蒙皮 19.02 ms → GPU 路径 1.29 ms，CPU/GPU 像素差异 0）；`OW-022` Virtual Texture + VRS 已实现（页表/物理池/软件与硬件反馈/VRS Tier 1/2 门控、静默降级、`virtualtexture` 机位与基准图，11 项单测 + 5 项 GPU 集成测试）；`OW-023` 性能预算与 1 小时长时压测已实现（`PerformanceBudget` 阈值断言 9 项单测 + 2 项 GPU 集成测试、`AetherPerformanceStress` 独立压测工具与长时报告）。
- **Wave D 集成**：`OW-019`/`OW-025` 编辑器四类环境工具已实现并收口（地形雕刻/材质绘制、植被密度与物种笔刷、样条道路控制点与切线、水体放置与范围编辑，按 `Cell` 分块 `.env.json` 序列化、Undo/Redo、Play/Stop 快照恢复、Editor 预览渲染与 5 项 GPU「编辑→保存→重载→渲染一致」集成测试，契约见 `Docs/Architecture/EnvironmentEditorDataContract.md`）；`OW-024` 开放世界集成测试场景与基准图扩展已实现（`AetherOpenWorldSceneBuilder` 生成 57 实体 `Content/Scenes/OpenWorldTest.scene.json`、`OpenWorldGoldenScene.h` 提供 8 机位含 2 张 1280×720 高分辨率基准图、每机位 4 组故意扰动、`Renderer::kMaxRenderItems` 提升至 128、5 项 GPU 集成测试全通过）；`OW-026` 全量验收收口已实现（Debug/Release `/W4` 零警告零错误、全量 CTest 420/420、18 机位基准图全 PASS、18/18 冒烟、Debug/Release 打包 VERIFIED、21 份文档与 `Planned` 清单同步、`Docs/Architecture/OverallArchitecture.md`「开放世界约定」章节与 `Docs/Development/DevelopmentLog.md` 逐 Task 验收索引）。Stage 0–12 引擎开发全部完成。

## 执行纪律

1. 每阶段按「编译 → 运行测试 → 检查日志 → 审查代码 → 更新文档 → Git Commit」执行，每个独立功能一个 `feat:` 提交。
2. Debug/Release `/W4` 零警告零错误，0 D3D12 Debug Layer 错误。
3. 渲染相关改动必须通过 18 张既有基准图 `--compare` 回归（10 张氛围机位 + 8 张开放世界机位）；基准图生成与比较串行执行。
4. 未实现功能一律在 `Docs/PlannedFeatures.md` 与架构文档中标注为 Planned，不得将设计写成已实现。
