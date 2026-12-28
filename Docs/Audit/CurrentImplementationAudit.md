# AetherEngine 当前实现源码审计报告

| 项 | 内容 |
|---|---|
| 任务编号 | AUDIT-001 |
| 审计日期 | 2026-12-28 |
| 审计基线 | `a9e1bd4 fix: make game packager always repack before verification`（`git status --short` 干净，共 39 次提交、3763 个受版本控制文件） |
| 审计目标 | 依据**当前 Git 仓库实际源码**，评估 AetherEngine 距离「电影级写实开放世界引擎」还缺少哪些工作 |
| 规范基线 | `C:/Users/ASUS/Desktop/项目文档.txt`（1628 行，项目总体设计与 AI Agent 自主开发执行规范） |
| 审计方式 | `git ls-files` / `CMakeLists.txt` 目标与源文件清单 / 头文件接口提取 / 实现调用链 grep / GTest 用例清单 / 已有 CTest 日志与基准图产物 |
| 约束 | 只审计与规划，**未修改任何现有引擎核心代码**；本次仅新增本文件与 `Docs/Audit/NextDevelopmentRoadmap.md` |

## 状态定义

| 状态 | 判定口径 |
|---|---|
| **Implemented** | 源码中可找到完整实现，且存在可指向该实现的自动化测试（GTest/CTest/基准图回归）证明其工作 |
| **Partial** | 有真实实现与测试，但关键能力缺失、仅覆盖部分链路，或仅在测试链路启用而未贯通产品链路 |
| **Planned** | 只有设计、文档、配置或第三方选型，无对应实现 |
| **Missing** | 源码、接口、调用链、测试中均未发现对应实现 |
| **Unverified** | 本环境为静态源码审计，无法验证运行期/主观/跨机器/长时行为 |

> 判定原则：**不以 README.md 或 `Docs/Architecture/OverallArchitecture.md` 的"已实现"声明作为证据**。所有结论均给出文件路径、类名、接口名与测试依据。`README.md` 与架构文档仅作为「文档一致性」核查对象（见第四章）。

---

# 一、执行摘要

## 1.1 总体结论

AetherEngine 已经是一套**高质量、可编译、可测试、可打包的 DX12 单场景渲染引擎**：Stage 0–11 规范中的渲染主线（PBR / IBL / CSM / PCSS / Deferred / Render Graph / 大气与体积雾 / 电影级后处理 / DXR / GI / GPU Culling / GPU Driven / 基准图回归）均由源码与 173 项测试实证。Debug/Release `/W4` 零警告，两套构建各 `173/173` CTest 通过、0 失败。

但它**尚不是开放世界引擎**。审计确认：规范 Stage 0–11 定义的是「渲染 + 基础引擎 + 单场景编辑器」，而开放世界所需的核心系统（地形、植被、水体、道路、世界分区、角色控制、寻路、NPC）在规范正文里**根本没有任务条目**——它们只出现在第十五部分「最终验收目标」的一句话中（第 1617 行：「开放世界探索、角色控制、战斗、任务、物品、NPC 和电影级 3D 场景」）以及技术选型表（第 139 行 Recast/Detour、第 137 行 EnTT）。因此对这 14 项重点核查，全仓源码关键词命中几乎全部为 0：

```
Terrain 0 / TerrainChunk 0 / Heightmap 0 / Vegetation 0 / Spline 0 /
WorldPartition 0 / NavMesh 0 / Navigation 0 / Recast 0 / Detour 0 /
CharacterController 0 / BehaviorTree 0
```

（`grep -rni` 全仓，排除 ThirdParty/Build；`Water` 仅 2 处且均为命名字符串，`NPC` 仅 1 处且在文档中，`Chunk` 仅 5 处且为 PNG 分块与 Lua chunk，`LOD` 92 处全部属于 `LargeScaleOptimizer` 的 Mesh LOD 链而非地形 LOD。）

**一句话结论**：渲染层已接近「电影级画面」，但世界层、环境层与玩法层基本为空白；下一阶段是「从渲染引擎到开放世界引擎」的架构跨越，而不是继续叠加渲染特性。

## 1.2 16 模块状态总表

| # | 模块 | 状态 | 一句话依据 |
|---|---|---|---|
| 1 | Engine/Core | **Partial** | 日志/数学/图像差异/性能统计/生命周期齐备，但规范要求的 Events、Threading、Time、FileSystem、Config、Memory、Serialization 基础设施全缺（见 2.1） |
| 2 | Engine/Platform | **Partial** | Win32 窗口 + 键鼠 + DPI 完整且有测试，缺 FileDialog、手柄/动作映射在 Runtime 层而非平台层 |
| 3 | Engine/RHI | **Implemented** | 后端中立接口 + D3D12 完整后端 + Compute/Indirect/RayTracing/Timestamp 扩展，测试覆盖充分 |
| 4 | Engine/Renderer | **Implemented**（含 Partial 子项） | 渲染主线实证完整；Mesh Shader / Virtual Geometry / Virtual Texture / VRS 为 Missing，DXR BLAS 缓存为 Partial |
| 5 | Engine/Scene | **Implemented**（单 World 语义） | 自研 Generational Slot Map ECS、8 类组件、Transform 层级、序列化均有单测；**无 World Partition** |
| 6 | Engine/Resource | **Partial** | AssetId/AssetManager/导入器/序列化实打实；`LoadAsync` 仅 CPU 阶段、GPU 上传同步，`ResourceStreamer` 在 Runtime 中零注册空转 |
| 7 | Engine/Animation | **Partial** | 骨骼/片段/交叉淡化/CPU 蒙皮完整；缺 State Machine、Blend Tree、GPU Skinning、IK、根运动 |
| 8 | Engine/Physics | **Partial** | Jolt 刚体/形状/事件/RayCast 完整；缺 Character Controller、NavMesh、约束/关节、载具 |
| 9 | Engine/Audio | **Implemented** | miniaudio 3D 空间化、cone、衰减、World 同步，有单测与集成测试；高级混音/遮挡/混响为 Missing |
| 10 | Engine/Scripting | **Implemented** | Lua 5.4.7 运行时、生命周期钩子、`engine` 绑定、热重载，有 3 项单测 |
| 11 | Engine/World | **Missing**（作为独立模块）/ **Partial**（作为能力） | 目录不存在；`World` 实际实现在 `Engine/Scene/World.{h,cpp}`，仅为实体容器，无世界分区/分块/流式 |
| 12 | Editor | **Partial** | 9 类面板与拾取/Gizmo 有源码与 6 项单测；地形/植被/道路/水体编辑工具、Undo/Redo、缩略图、选中高亮、网格全缺 |
| 13 | Runtime | **Implemented** | 数据驱动 GameProject、Game Loop、Stage 8 系统逐帧、Lua、独立打包运行；相机为自由飞行而非角色 |
| 14 | Tests | **Implemented** | 173 GTest 用例、9 张基准图、9 机位、容差回归；但无任何开放世界系统测试（因系统不存在） |
| 15 | Content | **Partial** | 单一 45 实体庄园场景 + 37 资产，可作渲染/系统集成分支；非开放世界内容 |
| 16 | Tools | **Partial** | 4 个 C++ 工具 + 3 个 Python 生成器；缺文档要求的 AssetCompiler/ShaderCompiler 独立工具、缺资源烘焙/地形/植被烘焙工具 |

## 1.3 重点核查 14 项速查

| 核查项 | 结论 | 关键证据位置 |
|---|---|---|
| 真正的 Terrain System | **Missing** | 全仓 `Terrain`/`Heightmap` 0 命中 |
| Terrain Chunk 和 LOD | **Missing** | 无 chunk/四叉树/geomorph；`LOD` 命中全在 `Engine/Renderer/Optimization/LargeScaleOptimizer.{h,cpp}` |
| 完整 Vegetation System | **Missing** | `Vegetation` 0 命中 |
| GPU Instancing 植被批处理 | **Missing** | 有通用实例框架 `Engine/Renderer/Culling/GpuCulling.{h,cpp}`，但无植被专用批处理/风动画/密度图 |
| Water System | **Missing** | `Water` 仅 `Tools/ManorSceneBuilder/main.cpp:207` 的音源名 |
| Spline 道路系统 | **Missing** | `Spline`/`Road` 0 命中 |
| 完整 World Partition | **Missing** | `WorldPartition` 0 命中；`World` 为单容器 |
| 真正的资源异步加载与安全卸载 | **Partial** | `AssetManager::LoadAsync` + `ResourceStreamer`，但 GPU 上传同步、Runtime 零注册、全局 `WaitForGPU` |
| 完整角色控制器 | **Missing** | `CharacterController`/Jolt `CharacterVirtual` 0 命中 |
| Navigation Mesh 和寻路 | **Missing**（Planned） | 规范第 139 行选型 Recast/Detour，`ThirdParty/` 无该库，0 命中 |
| NPC 行为系统 | **Missing** | `NPC`/`BehaviorTree` 0 命中；Lua 脚本仅 demo 级 |
| 编辑器地形/植被/道路/水体工具 | **Missing** | `Editor/UI/EditorUI.h` 私有绘制方法清单可证 |
| 庄园场景能否作为环境系统集成测试基础 | **Partial（可用作渲染集成基座，不可用作环境系统基座）** | `Content/Scenes/ManorEstate.scene.json`（45 实体/37 资产）+ 7 项庄园集成测试 + 9 张基准图 |
| 距离电影级写实开放世界引擎的差距 | 见第六章与路线图 | — |

---

# 二、模块级审计（逐项证据）

## 2.1 Engine/Core — Partial

**实际文件**（`Engine/Core/`，CMake target `AetherCore`：`CMakeLists.txt:39-43`）
- `Logging/Log.{h,cpp}`：`class Aether::Log`，`SetLevel/GetLevel/Write/AddSink/ClearSinks`，`enum class LogLevel`。
- `Math/`：`Vector2/Vector3/Vector4/Matrix4x4/MathUtils.h`，`Matrix4x4::PerspectiveLH/LookAtLH/Invert/NormalMatrix/Transpose`，行主序行向量约定 `v' = v * M`。
- `Imaging/ImageDiff.{h,cpp}`：`ComputeImageDiff`、`IsWithinTolerance`、`ImageDiffMetrics`、`ImageDiffTolerance`。
- `Profiling/PerformanceStats.{h,cpp}`：`BeginFrame/EndFrame/RecordFrame/SetGpuMemoryBytes/RecordResourceLoad/RecordShaderCompilation/GetSnapshot`，`GlobalPerformanceStats()`。
- `Application/Application.{h,cpp}`（target `AetherApplication`，`CMakeLists.txt:131-144`）：`Run/OnInit/OnUpdate/OnRender/OnShutdown`、`GetWindow/GetInput/GetRHI/GetDevice`。
- `Types/` 为空目录（Git 不追踪）。

**测试依据**：`Tests/UnitTests/CoreTests.cpp`（`LogTests.LevelCanBeSetAndRead`）、`MathTests.cpp`（6 项：PerspectiveLHAndLookAtLH、RowVectorTransformAndComposition、RotationLeftHanded、InvertAndNormalMatrixUnderNonUniformScale、OrthographicLHMapsBoundsToUnitDepth、VectorOperations）、`Stage11PerformanceTests.cpp`（5 项）、`Stage11RenderRegressionTests.cpp`（差异指标/容差/PNG 往返）。

**缺口（规范 3.2 / 第四部分目录结构要求）**：`Core/Events/`、`Core/Threading/`、`Core/Time/`、`Core/FileSystem/`、`Core/Serialization/`、`Core/Memory/` 均不存在；`grep -rniE "class (EventBus|EventDispatcher|ThreadPool|TaskScheduler|Timer|Clock|FileSystem|Config|MemoryAllocator|Allocator|ModuleRegistry)" Engine --include=*.h` 返回 0。当前多线程能力靠散落的 `std::async`（`AssetManager::LoadAsync`、`ResourceStreamer::Entry::Pending`）与 `std::mutex`（`AssetManager::m_mutex`、`Log::Mutex()`），无统一任务系统/Job Graph，也**没有 GPU 延迟释放队列**（Deferred Destruction）。这是开放世界异步流式加载的基础设施缺口。

## 2.2 Engine/Platform — Partial

**文件**：`Engine/Platform/Windows/Win32Window.{h,cpp}`、`Input/WindowsInput.{h,cpp}`（target `AetherPlatform`，`CMakeLists.txt:52-65`）。
**接口**：`Win32Window::Initialize/Shutdown/Show/ProcessMessages/SetTitle/SetWndProcHook/ShouldClose/IsMinimized/GetHandle`；`Input::WindowsInput::OnKeyDown/OnKeyUp/OnMouseMove/OnMouseButtonDown/OnMouseWheel/BeginFrame/IsKeyDown/WasKeyPressed/GetMouseDeltaX` 等。
**调用链**：`Application::Run` → `Win32Window::ProcessMessages` → `WindowProc` → `WindowsInput`（`Application.cpp`），`WndProcHook` 被 `Editor/UI/ImGuiRenderer.cpp` 用于 ImGui Win32 后端。
**测试依据**：`Tests/UnitTests/CoreTests.cpp`（`Win32WindowTests.WindowIsNonCopyable`、`WindowsInputTests.*` 4 项）、`Tests/IntegrationTests/WindowIntegrationTest.cpp`（`Win32WindowIntegration.CreateResizeMinimizeInputAndDestroy`）。
**已有**：`Win32Window.cpp:56` `SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2)`。
**缺口**：规范目录结构 `Platform/Windows/FileDialog/` 不存在，`grep -rniE "IFileDialog|GetOpenFileName|XInput|gamepad" Engine Editor Runtime` 无命中；动作映射 `Game::InputActionMap`（`Runtime/Game/GameConfig.h:120`）放在 Runtime 层而非 Platform 层；无窗口多视口/无手柄与触控输入；无文件系统监听（资源热重载所需）。

## 2.3 Engine/RHI — Implemented

**抽象层**（`Engine/RHI/*.h`，target `AetherRHIInterface` INTERFACE + `AetherRHI`，`CMakeLists.txt:70-73,111-126`）：`RHIDevice`、`RHICommandQueue`、`RHICommandList`、`RHIBuffer`、`RHITexture`、`RHISwapChain`、`RHIFence`、`RHIDescriptorHeap`、`RHIRootSignature`、`RHIPipelineState`、`RHITimestampQuery`、`RHIRayTracing`、`RHIContext`；`RHITypes.h` 定义 `RHIResourceState`（含 `IndirectArgument`）、`RHIBufferUsage`（含 `Indirect`/`UnorderedAccess`）、`RHIComputePipelineDesc`、`RHIIndirectDrawIndexedArgs`。
**关键接口**：`RHIDevice::CreateGraphicsPipeline/CreateComputePipeline/CreateRayTracing/IsRayTracingSupported/GetRayTracingTier/CreateTimestampQuery`；`RHICommandList::TransitionBarrier/UavBarrier/DispatchCompute/ExecuteIndirectDrawIndexed/DrawIndexed/CopyBufferToTexture/CopyTextureToBuffer`；`RHIContext` 双帧资源（`kFramesInFlight`）、`FramePrePass`/`FrameOverlay`。
**D3D12 后端**（`Engine/RHI/D3D12/`，12 个 .cpp，target `AetherRHID3D12`）：`D3D12Backend`、`D3D12Device`（含 `GpuMemoryTracker.h`）、`D3D12CommandQueue/CommandList/Buffer/Texture/Fence/DescriptorHeap/Pipeline/SwapChain/TimestampQuery/RayTracing`。
**扩展实证**：`D3D12CommandList.cpp:331` `ExecuteIndirectDrawIndexed` 使用 `D3D12_COMMAND_SIGNATURE_DESC` + `D3D12_INDIRECT_ARGUMENT_TYPE_DRAW_INDEXED`；`D3D12RayTracing.cpp` 实现每行 BLAS、双缓冲 TLAS、RayGen State Object 与 Shader Table。
**测试依据**：`Tests/IntegrationTests/RHIIntegrationTest.cpp`（`RHIIntegration.BackendIndependentCreateAndDestroy`、`RHIIntegration.FrameLoopResizeAndFullPipeline`）、`Stage11PerformanceIntegration.GpuTimestampDrawCountersAndGpuMemory`（`Tests/IntegrationTests/Stage11PerformanceTests.cpp`）、`Stage11RenderRegression.*` 16 项 GPU 集成测试。
**限制（不影响 Implemented 判定，但影响后续）**：`RHICommandQueueType` 有 `Direct/Compute/Copy` 三值（`RHITypes.h:58-63`），但 `RHIContext.cpp:23,51` 与全部上传路径（`Mesh.cpp:67,156`、`Texture2D.cpp:64`、`EnvironmentMap.cpp:178`、`IBLMap.cpp:211`、`BRDFLUT.cpp:104`）**只创建 Direct 队列**；无异步 Compute/Copy 队列，因此不存在真正的异步 GPU 上传/计算重叠。

## 2.4 Engine/Renderer — Implemented（含 Partial / Missing 子项）

**规模**：`Engine/Renderer/` 下 28 组 .h/.cpp + 22 个 HLSL；CMake target `AetherRenderer` 列出 27 个编译单元（`CMakeLists.txt:236-264`）、17 个着色器复制目标（`:185-234`）与 17 个 `AETHER_*_SHADER_PATH` 宏（`:282-304`）。

**已实证能力（源码 + 测试）**
| 子系统 | 文件 / 类名 / 接口 | 测试依据 |
|---|---|---|
| Shader / Mesh / Material | `Shader/ShaderCompiler::{CompileSource,CompileFile}`；`Geometry/Mesh::{Initialize,UpdateVertices,GetVertexBuffer}`，`MeshFactory::{CreateTriangle,CreateCube,CreateSphere,CreatePlane}`；`Material/{BasicMaterial,PBRMaterial,SkyboxMaterial}` | `RendererIntegration.*` 3 项、`PBRMaterialIntegration.*` 3 项、`ManorGeometryTests.*` 3 项 |
| 光照 / IBL / 阴影 | `Lighting/Light.h`（`MakeDirectional/MakePoint/MakeSpot`）；`Texture/{EnvironmentMap,IBLMap,BRDFLUT,Texture2D}`；`Shadow/{ShadowMap,CascadeShadowMap,PointLightShadowMap,ContactShadow}` | `LightingAndNormalMapping.*` 5 项、`EnvironmentMap.*` 5 项、`IBL.*` 4 项、`BRDFLUT.*` 3 项、`ShadowMapping.*` 3 项、`CascadeShadowMap.*` 6 项、`PointLightShadow.*` 7 项、`ContactShadow.*` 4 项 |
| Render Graph / 现代管线 | `Graph/RenderGraph::{AddResource,AddPass,Compile,Execute,GetTransitions}`；`PostProcess/ModernPipeline::{Initialize,EnsureSize,SetConfig,Render,GetRenderGraph}`，`Stage7Config` 40+ 开关 | `RenderGraphTests.*` 4 项、`Stage7ModernPipeline.*` 7 项、`Stage11Atmosphere.*` 5 项、`Stage11Cinematic.*` 6 项 |
| 相机 / 场景桥接 | `Scene/Camera::ApplyInput/GetViewProjectionMatrix`；`Scene/SceneRenderer::{SyncWorld,BuildFrame,ImportGltfScene,ResolveMesh,ResolveTexture}`；`Scene/ManorScene::BuildFrame` | `Stage6SceneIntegration.*` 2 项、`ManorSceneTest.*` 2 项、`GLTFManorSceneTest.*` 3 项 |
| DXR / GI | `PostProcess/ModernPipeline::InitializeRayTracing/UpdateRayTracingScene/WriteRayTracingConstants`；`Shaders/RayTracing.hlsl`（`lib_6_6` inline `RayQuery`，R2 序列 + cosine hemisphere 一次弹跳 GI） | `Stage11RenderRegression.RayTracingSceneMatchesGoldenImage`、`DetectsRayTracingRegressions`、`GlobalIlluminationSceneMatchesGoldenImage`、`DetectsGlobalIlluminationRegressions` |
| GPU Culling / Driven | `Culling/GpuCulling::{Initialize,BeginFrame,Dispatch,DrawIndirectGBuffer,ReadVisibleIndices}`；`Shaders/GpuCulling.hlsl`、`GpuDriven.hlsl` | `DetectsGpuCullingRegressions`、`DetectsGpuDrivenRegressions`、`GpuCullingSceneMatchesGoldenImage`、`GpuDrivenSceneMatchesGoldenImage` |
| 大规模优化 | `Optimization/LargeScaleOptimizer::{RegisterLodChain,Optimize,SelectLod}`；`GpuResourcePool::UploadBufferPool::{Acquire,Return}`；`MemoryBudgetManager::{Register,Evaluate,GetDegradeLevel}` | `LargeScaleLodSelectionByDistance`、`LargeScaleDistanceAndScreenSizeCulling`、`LargeScaleBatchSortingAndStats`、`MemoryBudgetDegradeLevels` 及对应基准图/扰动检出 |
| 动画渲染桥接 | `Scene/AnimationSystem::{RegisterImportedScene,SyncWorld,Tick,GetControllerCount}` | `Stage8AnimationRenderTest.SkinnedGltfBannerAnimatesAndBlendsClipsOnGPU` |

**Partial 子项 1 — DXR 加速结构生命周期**：`ModernPipeline.cpp:812-921` `UpdateRayTracingScene` 每帧构造 `RHIRayTracingSceneDesc`（遍历 `items` 收集 Geometries/Instances），用 `m_rtSceneSignature`（mesh 指针 + `item.Model.Data()` + 材质）去重后才跳过 `m_rayTracing->CreateScene(...)`（`:889`）。由于签名包含每帧变换矩阵，**任何动态物体移动都会重建整组 BLAS + TLAS**，而非缓存静态 BLAS、仅增量更新 TLAS instance transform。由 `ModernPipeline.cpp:1397` 每帧调用。静态庄园场景无感，开放世界动态实体会放大为严重瓶颈。

**Partial 子项 2 — 蒙皮在 CPU**：`AnimationSystem.cpp:464-475` 每帧 `Controller::Update` 得到 `skinning` 矩阵 → `Animation::DeformVertices(...)`（`Engine/Animation/Skinning.h:87`）→ `Mesh::UpdateVertices` 重新上传顶点缓冲。无 compute skinning / GPU skinning，角色数量增长时 CPU 与上传带宽成为瓶颈。

**Missing 子项**（规范 5.7 第七阶段明列，但 `grep -rniE "MeshShader|VirtualGeometry|Nanite|VirtualTexture|SamplerFeedback|VariableRateShading|VRS" Engine` 仅命中无关字符串）：Mesh Shader、Virtual Geometry、Virtual Texture、Sampler Feedback、VRS 全部无实现；RHI 也无对应 pipeline 接口。规范 5.7 允许「前面的系统稳定后再研究」，但游戏级别的大世界几何规模仍依赖它们。

## 2.5 Engine/Scene — Implemented（单 World 语义）

**文件**：`Engine/Scene/World.{h,cpp}`、`Entity.h`、`EntityId.h`、`ComponentPool.h`、`Component/*.h`（8 个组件）、`Serialization/{Json,SceneSerializer}.{h,cpp}`（target `AetherScene`，`CMakeLists.txt:430-444`）。
**接口**：`World::{CreateEntity,DestroyEntity,IsAlive,GetEntity,FindEntityByName,ForEachEntity,AddComponent<T>,GetComponent<T>,RemoveComponent<T>,GetComponentPool<T>,SetParent,GetParent,UpdateTransforms,Clear}`；`ComponentPool<T>::{Add,Get,Remove,ForEach,OnEntityDestroyed}`；`SceneSerializer::{SaveToString,LoadFromString,SaveToFile,LoadFromFile}`。
**实现要点**：Generational Slot Map（非规范第 137 行选型的 EnTT，`ThirdParty/` 无 EnTT），稠密 `ComponentPool<T>` + `std::type_index` 类型擦除，`UpdateTransformRecursive` + `WouldCreateCycle` 防环。
**测试依据**：`SceneTests.cpp`（`EntityIdTests.*` 2 项、`EntityTests.DefaultAndUnownedHandlesAreSafe`、`ComponentTests.DensePoolAddGetRemoveAndGenerationSafety`、`WorldTests.*` 7 项含 `HighVolumeCreateDestroyStress`、`StaleHandlesNeverResolveToNewEntities`、`MultipleWorldsAreIsolated`）、`Stage6SceneTests.cpp`（`TransformHierarchyTests.*` 2 项、`SceneSerializerTests.*` 2 项）、`Stage6SceneIntegration.*` 2 项。
**边界**：`WorldTests.MultipleWorldsAreIsolated` 只证明可并存多个独立容器，**不构成 World Partition**；没有空间索引、Cell/Grid、流式激活、跨 World 实体迁移、场景复制（规范 6.1「场景复制」缺失）。

## 2.6 Engine/Resource — Partial

**文件**：`Asset/{AssetId,AssetTypes,AssetManager}.{h,cpp}`、`Import/{GLTFImporter,TextureImporter,ImageCodec,DefaultImporters}.{h,cpp}`、`Material/MaterialResource.{h,cpp}`、`Streaming/ResourceStreamer.{h,cpp}`（target `AetherResource`，`CMakeLists.txt:399-425`；链接 `assimp 5.4.3` glTF importer、`DirectXTex`、`windowscodecs`）。
**接口**：`AssetId::FromPath(type, relativePath)` + `CanonicalizeAssetPath`（稳定 64 位哈希身份，不依赖绝对路径）；`AssetManager::{SetRootDirectory,ResolveFilePath,RegisterImporter,Register,RegisterSource,Find,FindByPath,Load,LoadAsync,AddRef,Release,UnloadUnused,Clear}`；`AssetRecord`（`AssetOrigin::{Source,Imported,Runtime,GPU}`、`RefCount`、`shared_ptr<void> Data`）；`GLTFImporter`/`TextureImporter` 产出 `ImportedSceneData`（含 `ImportedSkeletonData`、`ImportedMeshSkin`、`ImportedAnimationClip`）。
**测试依据**：`Tests/UnitTests/SceneTests.cpp`（`AssetIdTests.CanonicalPathProducesStableTypeScopedIdentity`、`AssetManagerTests.RegisterImportCacheAndReferenceCounting`、`AssetManagerTests.RejectsInconsistentIdentityAndHashCollision`）、`GLTFManorImportTests.*` 2 项、`GLTFImporterTests.ImportsMinimalGltfGeometryMaterialAndHierarchy`、`TextureImporterTests.DecodesPngToRGBA8`、`Stage11RenderRegressionTests.cpp`（`StreamingPriorityBudgetAndEviction`、`StreamingLoadDistanceAndFrameThrottle`）。

**异步加载与卸载的逐层证据（重点核查项 8）**：

1. `AssetManager::LoadAsync<T>`（`AssetManager.h:78-87`）用 `std::async(std::launch::async, ...)` 调用同步 `Load<T>`；`LoadUntyped` 走 importer 产出 **CPU 数据**。头文件注释明确：`"GPU resource creation remains the caller's (render-thread) responsibility"`。`m_mutex` 保护 `m_records`。
2. GPU 上传全部在渲染线程同步完成：`Mesh::Initialize`（`Mesh.cpp:67`）、`Texture2D::Initialize`（`Texture2D.cpp:64`）创建 `Direct` 队列 command list、提交并 `fence.Wait(...)`；`Engine/Renderer/Scene/SceneRenderer.cpp` 的 `UploadImportedMesh/UploadImportedSubmesh` 亦然。RHI 虽定义 `Copy` 队列枚举，但无使用（见 2.3）。
3. `ResourceStreamer`（`Resource/Streaming/ResourceStreamer.h`）是 Stage 11 新增的距离/优先级/预算流式框架：`Register(StreamingResourceDesc{Prepare,Commit,Release})`、`Update(cameraPos, StreamingConfig)`、`ReleaseAll()`、`Clear()`；`Entry` 持 `std::future<PrepareResult> Pending`，CPU `Prepare` 在 worker、GPU `Commit/Release` 在渲染线程（头文件第 15-18 行注释明确）。`StreamingStats` 提供 `TotalPrepareMilliseconds` 等。
4. **产品链路未打通**：`grep -rn "ResourceStreamer\|m_streamer" Engine Editor Runtime Tests Tools` 显示 `Runtime/Main/main.cpp` 只有 `26`（include）、`491`（`m_streamer.Update(m_camera.Position, m_streamingConfig)`）、`517`（`m_streamer.Clear()`）、`729/730`（成员声明）——**没有任何 `m_streamer.Register(...)`**。即 Runtime 中流式器为空转。唯一真实注册在 `Tests/IntegrationTests/AtmosphereGoldenScene.h:471-523`：8 张 64×64 程序化棋盘纹理，`Prepare` 生成像素、`Commit` 先 `m_renderer.WaitForGPU()` 再 `Texture2D::Initialize` + `SetBaseColorTexture`、`Release` 先 `m_renderer.WaitForGPU()` 再切回 fallback 与 `Shutdown()`。
5. **安全卸载判定**：`WaitForGPU()` 全局等待保证不会释放 GPU 在用资源，因此「不会崩」，但属于**全管线停顿**而非 fence 粒度的延迟释放；无 deferred destruction queue、无 frame-lag 释放、无 GPU 资源与 `AssetRecord::RefCount` 的关联（`AssetRecord::Data` 只是 `shared_ptr<void>`，无 fence 值）；`UnloadUnused()` 只按 `RefCount==0` 清 CPU 缓存。规范 6.2「异步加载不能绕过 GPU 资源生命周期管理」目前靠同步上传 + 全局等待规避，而非架构性解决。

**其他缺口**：无资源依赖关系图、无资源元数据、无 Asset Database 持久化、无资源热重载（`HotReload` 5 命中全属 `ScriptRuntime::ReloadChangedScripts`）、无 FBX/OBJ 导入（规范 6.3 后续项）、无导入缓存/AssetCompiler 产物格式（规范 6.3 的 `Engine Asset Format` 与 `Asset Database` 环节缺失，直接从 Source 到 Runtime）。

## 2.7 Engine/Animation — Partial

**文件**：`Engine/Animation/{Bone,Skeleton,AnimationClip,AnimationController}.{h,cpp}`、`Skinning.h`（target `AetherAnimation`，`CMakeLists.txt:149-162`）。
**接口**：`Skeleton::{Initialize,ComputeSkinningMatrices,ComputeGlobalMatrices,GetRestPose}`；`AnimationClip::{Sample,SampleVector,SampleQuaternion}`；`AnimationController::{SetClips,Play,Pause,Resume,Stop,SetPlaybackSpeed,SetLoop,Update}`，`IsBlending/GetBlendAlpha`；`Skinning.h` 的 `DeformVertices`；渲染桥接 `Engine/Renderer/Scene/AnimationSystem.{h,cpp}`。
**测试依据**：`Stage8AnimationTests.cpp` 5 项（`BoneTransformMatrixRoundTrip`、`ClipSamplingInterpolatesAndLoops`、`ControllerCrossFadeBlendsClips`、`LinearBlendSkinningDeformsPositionAndNormal`、`SkeletonRestPoseProducesIdentitySkinning`）、`Stage8AnimationImportTests.cpp` 2 项、`Stage8AnimationRenderTest.cpp` 1 项。
**缺口（规范 3.2 明确要求）**：`Animation State Machine`、`Blend Tree` 全无（`grep -rniE "BlendTree|StateMachine|IK|RootMotion" Engine` 0 命中）；`AnimationController` 只有「当前片段 + 前一片段 cross-fade」二元混合，无参数化混合空间、无过渡条件、无层/蒙太奇/IK；蒙皮为 CPU（见 2.4）；无动画压缩、无异步动画评估。角色/NPC 玩法所需动画能力不足。

## 2.8 Engine/Physics — Partial

**文件**：`Engine/Physics/{PhysicsTypes.h,PhysicsWorld.{h,cpp}}`（target `AetherPhysics`，`CMakeLists.txt:476-490`，链接 `Jolt 5.3.0`）。
**接口**：`PhysicsWorld::{Initialize,Shutdown,SetGravity,RegisterStaticMesh,SyncWorld,Step,PollEvents,RayCast,ApplyImpulse,GetBodyCount}`；`PhysicsEventType`/`PhysicsEvent`。
**实现**：`PhysicsWorld.cpp:292-333` `CreateShape` 支持 `Sphere/Capsule/Mesh/Box`；`:495-498` 映射 `Dynamic/Kinematic/Static`；`:362` `kMaxBodies`、`:57` `kMaxContactConstraints = 16384`；接触/激活事件通过 `OnContactAdded/OnContactRemoved` 等回调；`:538` 只把 `Dynamic` body 的变换同步回 `World`。
**测试依据**：`Stage8PhysicsTests.cpp` 3 项（`DynamicSphereFallsOntoStaticGroundAndStops`、`PhysicsComponentRoundTripsThroughSceneSerializer`、`RayCastApplyImpulseAndPhysicsEvents`）、`Stage8ManorFullSceneTest.ManorRendersWithAnimationPhysicsAndSpatialAudio`。
**缺口**：`grep -rniE "Character|CharacterVirtual|CharacterBase" Engine/Physics/PhysicsWorld.cpp` 中 `Character` 0 命中（其余命中均为 `Shape`/`BodyInterface` 等）；Jolt 的 `CharacterVirtual` 未集成，**无角色控制器**；无 NavMesh/寻路；无约束/关节、无布娃娃、无载具、无物理 LOD/休眠分区。开放世界的大规模物理体管理（按 Cell 休眠/唤醒）不存在。

## 2.9 Engine/Audio — Implemented

**文件**：`Engine/Audio/{AudioDevice,AudioSource,AudioSystem}.{h,cpp}`（target `AetherAudio`，`CMakeLists.txt:449-471`，`miniaudio-master` 单头文件）。
**接口**：`AudioDevice::{Initialize,Shutdown,SetMasterVolume,SetListener,GetEngine}`；`AudioSource::{Play,Pause,Stop,SetVolume,SetLooping,SetSpatializationEnabled,SetPosition,SetDirection,SetCone,SetMinDistance,SetMaxDistance,SetRolloff,SetAttenuationModel,ComputeDistanceAttenuation}`；`AudioSystem::{AddSource,RemoveSource,SyncWorld,ResolveAudioPath}`；`AttenuationModel` 枚举。
**测试依据**：`Stage8AudioTests.cpp` 3 项（`DeviceInitializesWithListenerAndVolume`、`SpatializedSourceAttenuatesWithDistance`、`AudioSystemSyncsWorldListenerAndEmitterTransforms`）、`Stage8ManorFullSceneTest.ManorRendersWithAnimationPhysicsAndSpatialAudio`。
**Missing（不影响 Implemented 判定）**：音频总线/混音组、混响/遮挡/衍射、音频流式解码（现为整文件 `ma_sound`）、按 Cell 的音源剔除与并发上限。

## 2.10 Engine/Scripting — Implemented

**文件**：`Engine/Scripting/ScriptRuntime.{h,cpp}`（target `AetherScripting`，`CMakeLists.txt:495-506`，链接 `AetherLua` = Lua 5.4.7）。
**接口**：`ScriptRuntime::{Initialize(ScriptBindings),Shutdown,LoadScript,ReloadChangedScripts,GetReloadCount,CallOnStart,CallOnStop,DispatchEvent,Tick,SetElapsedTime,GetScriptCount,GetLastError}`；`ScriptBindings` 提供日志、配置、时间、实体查询/变换、物理冲量、动作输入、事件回传（见 `Docs/Architecture/OverallArchitecture.md:166`）。
**调用链**：`Runtime/Main/main.cpp` 的 `m_scripts.Initialize` → `LoadScript` → `CallOnStart` → 每帧 `Tick` / `DispatchEvent` → `CallOnStop`；`Content/Scripts/ManorEstateDemo.lua` 为示例。
**测试依据**：`Stage10ScriptingTests.cpp` 3 项（`EntityBindingsAndHotReload`、`InvalidScriptReportsErrorWithoutBreakingRuntime`、`LifecycleHooksConfigAndEvents`）。
**边界**：脚本系统本身完整，但 `Content/Scripts/ManorEstateDemo.lua` 只是引擎验证脚本（打印配置、按 `Interact` 发一次事件），不含任何游戏逻辑；无脚本组件化、无脚本对象生命周期与 Entity 绑定持久化、无协程/任务、无脚本调试器。因此**不能视为 NPC 行为系统**。

## 2.11 Engine/World — Missing（目录）/ Partial（能力）

**结论**：`find Engine -type d` 明确显示**不存在 `Engine/World/` 目录**；`CMakeLists.txt` 无 `AetherWorld` target。规范第四部分目录结构把 `Scene/World/` 列为子目录、3.1 架构图把 `Scene` 与 `Renderer`/`Resource` 并列，并未定义独立 `World` 模块；本任务列出的「Engine/World」应理解为「世界/大场景管理能力」。

实际承载者是 `Engine/Scene/World.{h,cpp}` 的 `Aether::Scene::World`（target `AetherScene`，`CMakeLists.txt:428` 注释即 `"Stage 6 world / entity / component infrastructure"`），完成度见 2.5：实体/组件/层级/序列化为 Implemented，但相对「开放世界 World」仅 Partial：
- 无空间分区（Cell / Grid / QuadTree / World Partition）；
- 无分块场景加载与卸载、无 World Origin Shifting / 大坐标浮点精度方案；
- 无跨块实体迁移、无流式 Actor 激活、无 HLOD；
- 无 `SceneSerializer` 的分块/增量序列化（现为整文件 `SaveToFile/LoadFromFile`）；
- `LargeScaleOptimizer` 的 LOD/剔除与 `ResourceStreamer` 的距离预算是**渲染与资源层的近似**，未与 `World` 的空间语义打通。

## 2.12 Editor — Partial

**文件**：`Editor/Main/main.cpp`、`Editor/UI/{EditorState,EditorUI,ImGuiRenderer}.{h,cpp}`（target `AetherEditorUI` + `AetherEditor`，`CMakeLists.txt:531-566`）。
**接口**：`EditorUI::{Draw(float deltaTime,float fps),HandleViewportInput,IsMouseOverViewport}`，私有面板 `DrawToolbar/DrawHierarchy/DrawInspector/DrawMaterialSection/DrawAssetBrowser/DrawConsole/DrawPerformance/DrawViewportGizmo`；`Callbacks{LoadScene,SaveScene,RebuildSystems,GetBounds}`；`EditorState`（CPU-only，无 ImGui/D3D12 依赖）提供 `EnumerateAssets/CreateEntity/DeleteEntity/ProjectToScreen/ScreenRay/PickEntity/GetGizmoHandleScreenPos/HitTestGizmo/BeginGizmoDrag/ApplyGizmoDrag`，`GizmoMode{Translate,Rotate,Scale}`、`AssetEntry{RelativePath,Extension,IsScene}`、Console 环形缓冲（`kMaxConsoleEntries=512`）。
**测试依据**：`Stage9EditorStateTests.cpp` 6 项（`ConsoleRingBufferAndLogSink`、`CreateAndDeleteEntity`、`EnumerateAssetsFindsScenesAndTextures`、`GizmoHitTestAndTranslateRotateScale`、`PickEntitySelectsNearestVisibleMesh`、`ScreenRayAndProjectionRoundTrip`）、`Stage11PerformanceTests.EditorPerformancePanelIsOptIn`。
**缺口（逐词核查 `Editor/`）**：`Terrain 0 / Vegetation 0 / Water 0 / Spline 0 / Road 0 / Brush 0 / Sculpt 0 / Paint 0 / Heightmap 0 / Thumbnail 0 / Rename 0 / Grid 0 / Outline 0 / FileDialog 0 / Undo 0 / Redo 0 / Prefab 0`。即：
- 规范 7.2 要求的「选中对象轮廓或高亮」「网格辅助显示」「坐标轴」无实现（`Highlight`/`Selection` 各 1 处均为状态注释）；
- 规范 7.4 要求的缩略图/删除/重命名/拖放无实现（`Drag` 53 命中全是 `GizmoDragState` 拖拽，不是资源拖放）；
- 无 Undo/Redo、无 Prefab、无 Shader 调试（`Shader` 5 命中为材质段文本）、无文件对话框（`m_saveAsPath` 文本框代替）；
- **重点核查项 12：地形、植被、道路、水体编辑工具 100% 缺失**。

## 2.13 Runtime — Implemented

**文件**：`Runtime/Main/main.cpp`、`Runtime/Game/{GameConfig,GameProject}.{h,cpp}`（target `AetherGameFramework` + `AetherRuntime`，`CMakeLists.txt:511-526,568-581`）。
**接口**：`RuntimeApplication : Aether::Application`（`main.cpp:175`），`LaunchOptions`；`GameProject::{ResolveContentPath,ResolveSceneFile,ResolveScriptFile,ResolveShaderDirectory,LoadFromFile,SaveToFile,FindProjectFile}`；`GameConfig::{Load,ToJson,ApplyCommandLineOverrides}`，内含 `WindowConfig`、`RenderConfig`（40+ 渲染开关，与 `Stage7Config` 同步）、`PhysicsConfig`、`InputActionMap::{Defaults,Set,Has,Get,KeyCode,Load,ToJson}`。
**调用链实证**（`Runtime/Main/main.cpp:483-513`）：`OnUpdate` → `TickGame`；`OnRender` → `m_camera.ApplyInput(GetInput(), dt)` → `m_streamer.Update(...)` → `UpdateStage8Systems(dt)` → `m_sceneRenderer.BuildFrame(m_world, frame)` → `m_renderer.RenderFrame(...)`；`OnShutdown` 逆序释放脚本/音频/动画/物理/流式/渲染/场景/资产。
**测试依据**：`Stage10GameProjectTests.cpp` 5 项（`ConfigDefaultsAndCommandLineOverrides`、`FindProjectFileSearchesParents`、`InputActionMapNamesAndDefaults`、`RejectsMalformedProjectJson`、`SaveLoadAndPathResolution`）、`Stage10Scripting.*` 3 项；`Tools/GamePackager` 打包后 `VERIFIED`（`Build/Packages/ManorEstateDemo` 50 文件）与 18/18 冒烟。
**边界**：`GameProject.json` 的 `input` 段 `MoveForward/MoveBackward/MoveLeft/MoveRight/MoveUp/MoveDown` 驱动的是 `Camera::ApplyInput`（六自由度自由飞行），**不是角色控制器**；`GameConfig` 无 gameplay/world 配置段；Runtime 无世界分区 tick、无 Cell 激活、`m_streamer` 空转（见 2.6）。

## 2.14 Tests — Implemented

**构成**：`Tests/UnitTests/`（18 个 .cpp）+ `Tests/IntegrationTests/`（22 个 .cpp + `AtmosphereGoldenScene.h` + `RenderProbe.h` + `Shaders/RHIStage3Test.hlsl`）+ `Tests/Baselines/` 9 张 PNG。CMake `AetherUnitTests`/`AetherIntegrationTests` + `gtest_discover_tests`（`CMakeLists.txt:656-775`）。
**用例总数**：`grep -rhE "^TEST(_F|_P)?\(" Tests --include=*.cpp` 精确得到 **173** 条，与 `Build/vs2026-debug/Testing/Temporary/LastTest.log`（173 `Test Passed`、0 `Test Failed`）及 Release 日志（173/0）一致。
**回归体系**：`ImageDiff`（MAE/P95/P99/离群比例，默认 `MAE<=1 / P95<=6 / OutlierRatio<=0.5% / OutlierThreshold=20`）、`AtmosphereGoldenScene.h` 9 机位（`kWidth=320`、`kHeight=240`、`kWarmupFrames=4`）、`Tools/RenderBaseline/main.cpp` 的 `--capture/--compare/--preset` 9 个 preset、9 张 `*Golden.png`、`Stage11RenderRegression.*` 12 单测 + 16 GPU 集成测试（8 项基准图匹配 + 8 组故意扰动检出）。
**缺口**：无任何 Terrain/Vegetation/Water/Spline/WorldPartition/CharacterController/NavMesh/NPC 测试（因为对应系统不存在）；无性能预算回归（只有 `PerformanceStats` 采集与读数，无阈值断言）；基准图分辨率 320×240 对大世界细节回归偏小；无长时稳定性/内存泄漏/显存碎片压测；无跨机器/跨 GPU 基准兼容性测试（**Unverified**）。

## 2.15 Content — Partial

**清单**：`Content/Models/`（4：真实 glTF/GLB 庄园、AnimatedBanner.gltf、Stage6Pyramid.gltf）、`Content/Textures/`（14 张 PNG）、`Content/Scenes/`（2 个 json）、`Content/Audio/`（4 个 wav）、`Content/Scripts/`（1 个 lua）。`Assets/` 目录下 4 个子目录均为空（Git 不追踪）。
**庄园场景**：`Content/Scenes/ManorEstate.scene.json` 43,366 字节，`python json` 解析得 `assets: 37`、`entities: 45`；由 `Tools/ManorSceneBuilder/main.cpp` 离线生成，`Tools/ManorAssetGenerator/main.cpp` 生成 glTF/GLB，`Tools/GenerateManorTextures.py` / `GenerateManorAudio.py` / `GenerateAnimatedBanner.py` 生成贴图/音频/动画资产。
**集成测试基础评估（重点核查项 13）**：**可作为渲染与 Stage 8 系统集成基座**——已有 7 项专门集成测试（`ManorSceneTest.*` 2、`GLTFManorSceneTest.*` 3、`Stage8ManorFullSceneTest.*` 2）、`Stage6SceneIntegration.ImportedGltfModelAndMaterialsRenderFromSceneFile`、`Stage8AnimationRenderTest`，以及 `AtmosphereGoldenScene.h` 的 9 机位基准回归 harness（固定相机/光源/几何/材质/分辨率 + 容差比较 + 故意扰动检出），这套 harness 的方法论可以直接复用到环境系统。**不可直接作为「环境系统」集成测试基础**：场景内无地形高度场、无地形 chunk、无植被实例、无水体、无道路样条、无分区边界，也没有这些对象对应的组件/序列化字段（组件仅 8 类，见 2.5）；相机为自由飞行，无角色与寻路。要作为环境系统集成测试，需先扩展组件/序列化并新建一个「开放世界测试场景」（见路线图 OW-024）。

## 2.16 Tools — Partial

**C++ 工具**（4 个 target，`CMakeLists.txt:584-640`）：`Tools/GamePackager/main.cpp`（397 行，FNV-1a manifest、`--verify-only`、打包后自动 `VerifyPackage`）、`Tools/ManorAssetGenerator/main.cpp`（518 行）、`Tools/ManorSceneBuilder/main.cpp`（223 行）、`Tools/RenderBaseline/main.cpp`（260 行）。
**Python 工具**：`GenerateManorTextures.py`、`GenerateManorAudio.py`、`GenerateAnimatedBanner.py`。
**缺口**：规范第四部分要求的 `Tools/AssetCompiler/`、`Tools/ShaderCompiler/` 独立工具不存在（Shader 编译在 `Engine/Renderer/Shader/ShaderCompiler.cpp` 运行时用 DXC）；无资源烘焙/导入缓存工具，无地形/植被/道路/水体烘焙与编辑器同源代码生成工具，无 NavMesh 烘焙工具，无性能/显存分析独立工具（只在 Editor 有 `DrawPerformance` 面板），无自动化冒烟脚本入库（18/18 冒烟为手工命令）。

---

# 三、重点核查逐项结论（14 项）

### 1) 是否有真正的 Terrain System — **Missing**
全仓 `grep -rni "Terrain"`（排除 ThirdParty/Build）= 0；`Heightmap` = 0；`Engine/Renderer/Geometry/MeshFactory` 只提供 `CreateTriangle/Cube/Sphere/Plane`，无高度场网格生成；`Engine/Scene/Component/` 8 个组件无 Terrain 组件；`SceneSerializer` 无地形字段；`CMakeLists.txt` 无地形 target；`Docs/Architecture/OverallArchitecture.md` 无地形约定章节。无高度场数据、无地形材质分层/混合、无地形碰撞（`PhysicsWorld::RegisterStaticMesh` 只接三角网格）、无地形法线/切空间生成。

### 2) 是否有 Terrain Chunk 和 LOD — **Missing**
`TerrainChunk` 0；`Chunk` 5 命中全部为 `Tools/GenerateManorTextures.py:189-207` 的 PNG chunk 编码与架构文档中的「Lua 顶层 chunk」。无四叉树、无 chunk 边界缝合、无 geomorph / skirts、无 chunk 级 streaming、无 HLOD。现有 `LOD` 92 命中全部来自 `Engine/Renderer/Optimization/LargeScaleOptimizer.{h,cpp}`（`RegisterLodChain(lod0,lod1,lod2)`、`SelectLod(mesh, distance)`）与对应测试 `LargeScaleLodSelectionByDistance`——这是**通用 Mesh 三档 LOD 选择**，不含任何地形语义或空间分块。

### 3) 是否有完整 Vegetation System — **Missing**
`Vegetation` 0。无散布规则/密度图/生物群系、无植被资产类型（仅 `Content/Textures/ManorFoliage_BaseColor.png` 与 glTF 中名为 `Foliage` 的静态 mesh 槽，`Engine/Renderer/Geometry/ManorGeometry.h:17-32` 材质槽之一）、无风动画、无植被 LOD/交叉淡入、无碰撞/交互（割草、碰撞体）、无植被与地形/分区的绑定。

### 4) 是否有 GPU Instancing 植被批处理 — **Missing**
`GPU Instancing` 0。存在**通用**实例化基础设施，可作为未来植被批处理的底座：`GpuCulling.h:34` `struct GpuCullingInstanceData`（176 字节，`static_assert` 布局）、`GpuCulling::BeginFrame/Dispatch/DrawIndirectGBuffer`、`GpuCulling.hlsl`（视锥 6 平面 + 最大距离 + 屏幕尺寸剔除 + 原子紧凑可见索引 + 按 `(Mesh*, PBRMaterial*)` 分组的 indirect args）、`GpuDriven.hlsl`（`SV_InstanceID` 驱动 instanced GBuffer）、`D3D12CommandList::ExecuteIndirectDrawIndexed`（`D3D12CommandList.cpp:331`）。但没有任何 `VegetationInstance` 数据、无 per-type 实例批、无风场/LOD 交叉淡入、无植被专用着色器（`Engine/Renderer/Shaders/` 22 个 HLSL 中无 vegetation 相关）。

### 5) 是否有 Water System — **Missing**
`Water` 2 命中：`Tools/ManorSceneBuilder/main.cpp:207` 的 `addAudio("FountainWater", ...)` 音源名与 `Content/Models/ManorEstate.gltf` 内的节点命名（非代码）。无水面网格/FFT 或 Gerstner 波、无反射/折射（RT 反射只针对 GBuffer 命中点，非水面专属）、无浅水深色/岸线泡沫、无水下渲染/焦散、无浮力交互、无水体体积与分区。

### 6) 是否有 Spline 道路系统 — **Missing**
`Spline`/`Road`/`Brush`/`Paint` 在 `Engine`、`Editor` 中均 0 命中。无样条曲线类型、无道路几何生成、无地形贴合/挖填、无路面材质混合、无路网与分区/寻路关联。

### 7) 是否有完整 World Partition — **Missing**
`WorldPartition`/`World Partition` 0。见 2.11：`Engine/Scene/World` 是单容器；`SceneSerializer` 整文件存读；`Runtime` 一次加载一个场景；`ResourceStreamer` 按单个 `cameraPosition` 与注册项的 `WorldPosition` 计算距离，但 Runtime 零注册；`RHIContext` 无分块资源所有权。无 Cell/Grid/Data Layer、无流式 Actor 激活、无 World Origin Shifting、无 HLOD、无分区边界的实体迁移与跨块引用。

### 8) 是否有真正的资源异步加载和安全卸载 — **Partial**
证据链见 2.6 第 1–5 点，摘要：
- ✅ CPU 异步导入：`AssetManager::LoadAsync`（`std::async` + `m_mutex`）、`ResourceStreamer::Prepare`（`std::future` 轮询）；
- ✅ GPU 提交/释放在渲染线程：`Commit`/`Release` 回调，符合「不绕过 GPU 生命周期」的线程约束；
- ✅ 预算/距离/优先级/淘汰/节流/冷却：`StreamingConfig`、`StreamingStats`、`ReleaseAll/Clear/Unregister`，有 3 项单测与 1 项基准图 + 扰动检出；
- ❌ GPU 上传同帧同步：只有 Direct 队列 + `fence.Wait()`，无 Copy 队列异步上传/计算重叠；
- ❌ 安全卸载靠 `WaitForGPU()` 全局停顿，无 fence 粒度 deferred destruction、无 frame-lag 释放队列、无 GPU 资源与 `RefCount`/fence 的绑定；
- ❌ 产品链路未启用：Runtime `m_streamer.Register` 0 次，唯一注册在测试 harness 的 8 张程序化棋盘纹理；
- ❌ 无资源依赖图、元数据、Asset Database、导入缓存、热重载。

### 9) 是否有完整角色控制器 — **Missing**
`CharacterController` 0；`PhysicsWorld.cpp` 未使用 Jolt `CharacterVirtual`/`CharacterBase`（`grep` 命中仅有 `Shape`/`BodyInterface`/`MotionType`）；`Runtime/Main/main.cpp` 使用 `Camera::ApplyInput`（自由飞行六自由度），`GameProject.json` 的 `MoveForward` 等为相机输入动作；`Engine/Scene/Component/` 无 Character 组件；无胶囊体角色、无地面检测/坡度/台阶、无第三人称相机与相机碰撞、无移动状态机、无根运动。

### 10) 是否有 Navigation Mesh 和寻路 — **Missing（规范中为 Planned）**
`NavMesh`/`Navigation`/`Recast`/`Detour` 在源码中 0 命中；规范技术选型表第 139 行列出「导航寻路 | Recast Navigation / Detour」，但 `ThirdParty/` 仅含 DirectXTex、JoltPhysics、assimp、googletest、imgui、lua、miniaudio（11 项），**无 Recast/Detour**；`CMakeLists.txt` 无对应 `add_subdirectory`；`PhysicsWorld` 仅 `RayCast`；无 navmesh 生成/烘焙、无路径查询/A*、无 off-mesh link、无动态障碍与分区 navmesh 流式。

### 11) 是否有 NPC 行为系统 — **Missing**
`NPC` 1 命中且位于规范文档第 1617 行（最终目标描述）；`BehaviorTree`/`StateMachine` 0 命中于 `Engine`。`Engine/Scripting/ScriptRuntime` 提供 Lua 生命周期与 `engine` 绑定（Implemented），但 `Content/Scripts/ManorEstateDemo.lua` 只做日志/一次事件演示；无 AI 感知、无行为树/GOAP/状态机、无调度与群体、无寻路集成、无 NPC 组件与序列化、无任务/物品/战斗系统（规范第 1617 行同列）。

### 12) 编辑器是否具备地形、植被、道路、水体编辑工具 — **Missing**
`Editor/UI/EditorUI.h` 私有方法清单（见 2.12）与 `Editor/` 全量关键词扫描（Terrain/Vegetation/Water/Spline/Road/Brush/Sculpt/Paint/Heightmap 全 0）共同证明：**四类工具均不存在**。此外支撑编辑能力的基础设施（Undo/Redo、缩略图、资源拖放/重命名/删除、选中高亮、视口网格、文件对话框、Prefab）亦全部缺失。

### 13) 现有庄园场景能否作为环境系统的集成测试基础 — **Partial**
- **可复用**：45 实体/37 资产的真实 glTF 场景 + `SceneSerializer` 往返 + 7 项庄园集成测试 + `AtmosphereGoldenScene.h` 9 机位基准 harness（固定相机/光源/材质/分辨率 + 容差比较 + 故意扰动检出）+ `Tools/RenderBaseline` 工具链。这套「固定场景 → 基准图 → 容差比较 → 故意扰动检出」方法论是环境系统回归测试的直接模板。
- **不可直接复用**：无地形/植被/水体/道路对象类型、无对应组件与序列化字段、无分区边界、无角色与寻路；基准分辨率 320×240 且场景规模仅 5 基础几何 + 24 实例阵列，无法覆盖大世界细节与流式边界。
- **结论**：作为**渲染与 Stage 8 系统集成基座 = Implemented**；作为**环境系统集成测试基础 = Partial，需扩展**（路线图 OW-024）。

### 14) 距离电影级写实开放世界引擎还缺什么 — 见第六章「技术债与差距矩阵」及 `NextDevelopmentRoadmap.md`

---

# 四、文档与规范一致性偏差（审计附带发现）

| # | 偏差 | 证据 |
|---|---|---|
| 1 | 规范技术选型 `ECS: EnTT`（第 137 行）与实际不符 | 实际为自研 Generational Slot Map（`Engine/Scene/World.h`、`ComponentPool.h`），`ThirdParty/` 无 EnTT，架构文档 `模块状态` 已记为「Generational Slot Map」——属**有记录的合理偏离**，但规范正文未同步 |
| 2 | 规范技术选型 `导航寻路: Recast/Detour`（第 139 行）从未接入 | `ThirdParty/` 无该库，源码 0 命中，见第三章第 10 项 |
| 3 | 规范第十四部分要求「至少维护 12 份文档」、且「尚未实现的功能必须明确标注为 Planned」 | 实际 `Docs/` 只有 3 份（`OverallArchitecture.md`、`BuildGuide.md`、`DevelopmentLog.md`），缺 9 份；`grep -rni "Planned" Docs` 仅命中 2 条**历史日志**中「当时仍为 Planned」的 Stage 5 任务，`Docs/Architecture/OverallArchitecture.md` 无 Planned 清单 |
| 4 | `README.md:108` 称「未实现功能一律标注为 Planned，详见 `Docs/Architecture/OverallArchitecture.md`」 | 该文档「模块状态」表 21 行**全部**标为「已实现」，无 Planned 章节；README 自身也没有 Planned 清单，形成自相矛盾的指向 |
| 5 | `Docs/Architecture/OverallArchitecture.md` 模块状态表滞后 | `AetherRenderer` 说明停在「Stage 4–11 第四批」，未涵盖第五~八批（性能统计、基准回归、DXR、GI、GPU Culling/Driven、大规模优化、Streaming、内存优化）；而文档末尾已有「Stage 11 第八批」约定章节 |
| 6 | `README.md:5` 仍写「Stage 11 进行中」 | 同句又写「12 项高级渲染与优化功能已全部实现」，与 `173/173` 测试、9 张基准图、18/18 冒烟的事实不一致 |
| 7 | `README.md:98` / `:104` 写「打包清单 47 文件 VERIFIED」 | 实际 `Build/Packages/ManorEstateDemo` 为 50 文件（摘要与打包工具修正后重打包结果一致） |
| 8 | 规范 3.2 要求 AetherCore 负责事件/任务/时间/文件系统/配置/内存/序列化/模块注册 | 见 2.1，均缺失 |
| 9 | 规范 6.1 要求「场景复制」 | `World`/`SceneSerializer` 无 clone/duplicate 接口，编辑器亦无 Duplicate（`Editor/` 无命中） |

> 这些是**文档与规范**问题，不是渲染功能问题；但规范 12.1 要求「开发前阅读架构文档」、第十四部分要求「文档必须与实际实现保持一致」，若不修正会误导下一阶段 Agent 分工。

---

# 五、已实证能力清单（避免只列缺口）

- **构建/质量**：C++20 / MSVC `/W4` `/permissive-` `/utf-8`、CMake Presets、39 提交、Debug/Release 双构建各 `173/173` CTest 通过、0 Debug Layer 错误（见 `Build/vs2026-*/Testing/Temporary/LastTest.log`）、9 张 `*Golden.png` 基准图、18/18 冒烟、Debug/Release 打包 VERIFIED。
- **RHI**：后端中立接口 + D3D12 完整后端（Device/Queue/List/Buffer/Texture/Descriptor/Pipeline/Fence/SwapChain/Timestamp/RayTracing）、Compute/Indirect/UAV、双帧资源、Debug Layer 与 GPU-Based Validation、显存追踪。
- **渲染**：DXC 运行时编译、前向 + Deferred/GBuffer、PBR（Metallic-Roughness/Normal/AO/Emissive）、IBL/Environment Map/BRDF LUT、方向光/点光/聚光、Shadow Map / 4 级 CSM 混合 / 点光 Cube Shadow / Contact Shadow / PCSS、HDR/Bloom/ACES/Color Grading/TAA/SSAO、RenderGraph 依赖与 Barrier 编译、大气散射/体积雾/光柱/运动模糊/景深/split toning、DXR inline RayQuery 反射/阴影 + 一次弹跳 GI、GPU Culling / GPU Driven / LOD / 批处理 / 上传池 / 两级显存降级。
- **引擎层**：Generational Slot Map ECS + 8 类组件 + Transform 层级 + JSON 序列化；稳定 AssetId + AssetManager 缓存/引用计数/异步 CPU 导入 + glTF 2.0（含骨骼/蒙皮/动画）与 PNG 导入；骨骼动画与交叉淡化 + CPU 线性混合蒙皮；Jolt 刚体/碰撞/事件/RayCast；miniaudio 3D 空间音频；Lua 5.4.7 脚本与热重载；ImGui 编辑器（层级/检查器/材质/资产浏览器/控制台/性能/拾取/Gizmo/Play-Stop）；数据驱动 GameProject + 独立 Runtime + 打包工具。
- **工程规范遵守**：阶段式提交（feat/fix/docs 语义）、每阶段验收记录（`DevelopmentLog.md` 30+ 条目）、固定场景回归与容差比较、默认 opt-in 高级功能与设备能力降级。

---

# 六、技术债与差距矩阵

| 级别 | 项 | 源码证据 | 对开放世界的影响 |
|---|---|---|---|
| 高 | 无 Core 任务系统 / GPU 延迟释放队列 | 2.1、2.6 | 无法安全做大规模异步流式；全局 `WaitForGPU()` 停顿 |
| 高 | 仅 Direct 队列，无异步 Copy/Compute | `RHIContext.cpp:23,51`；2.3 | GPU 上传与渲染无法重叠，地形/植被块加载会卡帧 |
| 高 | `ResourceStreamer` 产品链路空转 | `Runtime/Main/main.cpp:491` 无 Register | 「资源 Streaming」实际只有测试链路验证 |
| 高 | 无 World Partition / 无空间索引 / 整场景序列化 | 2.11 | 无法做到大世界按块激活/卸载，是下一阶段的架构前置 |
| 高 | 无 Terrain / Vegetation / Water / Spline | 第三章 1–6 | 环境系统为 0，无法构成开放世界场景 |
| 高 | 无 CharacterController / NavMesh / NPC | 第三章 9–11 | 无法构成「开放世界探索」 |
| 中 | DXR 每帧变换变化即重建 BLAS+TLAS | `ModernPipeline.cpp:812-921,1397` | 动态实体多时 RT 开销不可接受 |
| 中 | CPU 蒙皮 + 每帧顶点回传 | `AnimationSystem.cpp:464-475` | 大量角色/NPC 时 CPU 与上传带宽瓶颈 |
| 中 | 无 Animation State Machine / Blend Tree / IK | 2.7 | 角色动画表现无法达到电影级 |
| 中 | 无 Mesh Shader / Virtual Geometry / Virtual Texture / VRS | 2.4 | 大世界几何与纹理规模受限 |
| 中 | 编辑器无 Undo/Redo、缩略图、拖放、选中高亮、视口网格、FileDialog | 2.12 | 环境编辑工具无法落地（缺少交互基座） |
| 中 | 基准图 320×240、无性能预算断言、无长时压测 | 2.14 | 环境系统回归保护不足 |
| 中 | 文档 Planned 清单缺失、模块状态表滞后、README 3 处不一致 | 第四章 | 规范 12.1 / 第十四部分不满足，误导后续 Agent |
| 低 | Audio 无总线/遮挡/流式、无 FBX/OBJ 导入、无资源依赖/元数据/热重载 | 2.6、2.9 | 影响完善度而非架构可行性 |

**Unverified 项**（本环境静态审计无法判定，需在后续阶段实测）：
- 跨 GPU / 跨驱动下 9 张基准图的容差稳定性（现仅本机 Debug/Release 验证）；
- 打包产物在**非开发机器**上的独立运行（现仅本机 18/18 冒烟）；
- 长时运行（>1h）的显存碎片、资源泄漏与帧时间稳定性；
- 电影级画质的主观评价与参考作品（上古卷轴 5 / 现代 3A）对照；
- 音频空间化主观质量与混音表现；
- 大规模实例下 `GpuCulling` / `LargeScaleOptimizer` 在真实大世界数据上的实际吞吐（现仅 29 实例阵列 + 三档球体 LOD 的基准场景）。

---

# 七、审计结论

1. **Stage 0–11 已按规范完成**，且实现质量（源码 + 测试 + 基准回归三重证据）显著高于「文档声称」的最低要求；README 的渲染功能描述与源码基本一致。
2. **「电影级写实开放世界引擎」的下一阶段不是继续叠加渲染特性**，而是补齐三个阶段的能力层：**世界层（World Partition + 异步流式基础设施）→ 环境层（Terrain / Vegetation / Water / Spline）→ 玩法层（CharacterController / NavMesh / NPC）**，并同步补齐编辑器工具与测试。
3. 现有通用能力可作为新系统的底座：RHI Compute/Indirect 与 `GpuCulling` → 植被/地形实例化；`LargeScaleOptimizer` → HLOD/剔除策略；`ResourceStreamer` → 分块流式（需先接入产品链路）；`AtmosphereGoldenScene` 基准 harness → 环境系统回归；`Scene` Slot Map + `SceneSerializer` → 分区 Actor 与序列化；`ScriptRuntime` → NPC 行为脚本。
4. 优先修复三个「高风险但小改动」前置项：Core 任务系统 + GPU 延迟释放队列、Copy 队列异步上传、`ResourceStreamer` 产品链路接入，否则后续所有流式系统都会建立在全局 `WaitForGPU()` 之上。
5. 具体任务拆分、依赖关系、并行/串行约束、专业 Agent 分工与验收标准见 `Docs/Audit/NextDevelopmentRoadmap.md`。
