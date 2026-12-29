# Overall architecture

## 分层与依赖方向

当前已实现的基础层依赖方向（单向，无循环）：

```text
AetherEditor / AetherRuntime
        |                  AetherRuntime --> AetherGameFramework --> AetherScene, AetherCore
        |                  AetherRuntime --> AetherScripting ------> AetherCore
        |                                      --(PRIVATE)--> AetherLua (Lua 5.4.7)
   +----+----+------------------------+-------------------+
   |         |                        |                   |
   |         |                  AetherScene --------> AetherResource --------> AetherCore
   |         |                     |                        |
   |         |                     |                        +--> ThirdParty/assimp-5.4.3 (glTF only)
   |         |                     |                        +--> ThirdParty/DirectXTex-sept2023
   |         |                     +----> AetherCore
   |         |                     +----> AetherPhysics --(PRIVATE)--> ThirdParty/JoltPhysics-5.3.0
   |         |                     +----> AetherAudio ----(PRIVATE)--> ThirdParty/miniaudio-master
   |         |
AetherRenderer  AetherApplication (Application lifecycle)
   |    |   |         |
   |    |   +----+----+
   |    |        |
   |    |     AetherRHI  AetherPlatform (Win32Window, WindowsInput)
   |    |        |         |
   |    |        |      AetherCore (Logging, Math)
   |    |        |
   |    |        +--(PRIVATE link)--> AetherRHID3D12 --> AetherRHIInterface
   |    +--------> AetherRHI (backend-neutral interfaces only)
   |    +--------> AetherAnimation
   +-------------> AetherResource / AetherScene
```

- `AetherRHIInterface` 是仅含头文件的接口层，不包含任何 D3D12/Windows 图形 API 类型；所有公共 RHI 契约位于 `Engine/RHI/*.h`。
- `AetherRHID3D12` 是独立的 D3D12 后端库，实现全部 RHI 接口，并通过 `RHICreateD3D12Device()` 支持独立创建/销毁。
- `AetherRHI` 提供 `RHICreateDevice(RHIBackend)` 工厂与后端中立的 `RHIContext` 帧编排，以 PRIVATE 方式链接 `AetherRHID3D12`，使上层目标仅暴露 RHI 抽象接口。
- `AetherPlatform` 与 `AetherCore` 互不依赖，均处于基础层，避免循环依赖。
- `AetherApplication` 只按后端枚举选择设备，不引用任何具体 DX12 实现类。
- `AetherResource` 仅依赖 `AetherCore` 与明确版本的静态第三方导入库（Assimp 5.4.3 仅 GLTF importer、DirectXTex sept2023），不依赖 RHI/Renderer；GPU 资源（上传/PSO/常量缓冲）由 `AetherRenderer::SceneRenderer` 负责创建。
- `AetherScene` 依赖 `AetherCore` 与 `AetherResource`（组件持有 `AssetId`，序列化引用资产路径），不依赖 RHI/Renderer。
- `AetherAnimation` 仅依赖 `AetherCore`；`AetherRenderer` 链接它以提供 `AnimationSystem`（CPU 蒙皮 + GPU 顶点缓冲上传）。
- `AetherPhysics` 依赖 `AetherCore` / `AetherScene` 并以 PRIVATE 方式链接 `Jolt` 静态库，PIMPL 隔离全部 Jolt 头文件；`AetherAudio` 依赖 `AetherCore` / `AetherScene` 并以 PRIVATE 方式包含 miniaudio 单头文件实现。两者均不反向依赖 Renderer。

## 模块状态

| 模块 | 状态 | 说明 |
|---|---|---|
| AetherPlatform | 已实现（Stage 1, OW-002） | Win32 窗口、输入、DPI 感知、Win32 `IFileDialog` 封装（`Win32FileDialog`） |
| AetherCore | 已实现（Stage 0, 4, OW-001/OW-004/OW-023） | 日志基础设施 + 自研数学库 `Core/Math` + `TaskGraph`/`FrameSyncPoint`/`EventBus`/`TimeSystem`/`FileSystem`（含目录监听）/`Config`/`MemoryAccountant`/`FencedReleaseQueue` + `PerformanceStats`/`PerformanceBudget`（帧时间 P95、卡顿、显存泄漏/碎片、分块加载与日志阈值断言） |
| AetherRHIInterface | 已实现（Stage 3–4, OW-007） | 纯抽象 RHI 接口与通用描述符类型，零后端头文件；`RHIRayTracingScene::UpdateInstances`/`GetStats` |
| AetherRHID3D12 | 已实现（Stage 2–4, OW-005/OW-007） | D3D12 Device/Queue/List/Buffer/Texture/SwapChain/Fence/Descriptor/Pipeline/Timestamp/RayTracing，含 READBACK 堆、纹理回读、静态 BLAS 缓存与 Copy 队列 |
| AetherRHI | 已实现（Stage 3–4, OW-004/OW-005） | 后端工厂 + `RHIContext` 帧编排（双帧资源、同步、Resize、离屏目标、Copy 队列 `AsyncUpload`、`DeferRelease` 延迟释放） |
| AetherApplication | 已实现（Stage 0–4） | 引擎生命周期、主循环、Resize 协调、`OnRender` 钩子 |
| AetherEditor | 已实现（Stage 5–9；Stage 12, OW-019/OW-025） | 默认加载 `Content/Scenes/ManorEstate.scene.json` 真实 glTF 庄园并启用 Stage 7 现代管线 + Stage 8 动画/物理/音频 + Stage 9 Dear ImGui 编辑器 UI（层级/检查器/材质编辑器/资产浏览器/控制台/视口拾取与 Gizmo/Play/Stop/场景保存加载）；OW-019/OW-025 接入四类环境编辑工具、分块 `.env.json` 与场景同步保存/加载、Play/Stop 快照与预览 RenderItem 注入 |
| AetherEditorUI | 已实现（Stage 9, OW-002；Stage 12, OW-019/OW-025） | CPU-only `EditorState`、`EditorCommandStack`（Undo/Redo）、`AssetThumbnailCache`、`AssetOperations`（重命名/删除/拖放/Prefab）、`ImGuiRenderer`（Win32/DX12 后端与 SRV 堆）、`EditorUI`（面板、视口网格/坐标轴、选中轮廓、资产缩略图与拖放）；`Editor/Tools/` 环境编辑文档/笔刷/四类工具控制器/撤销命令与 `EnvironmentPreview` 预览渲染，按 `Cell` 分块 `.env.json` 序列化并写回 `Scene::World`，契约见 `Docs/Architecture/EnvironmentEditorDataContract.md`；链接 `AetherImGui`、`AetherWorld` |
| AetherImGui | 已实现（Stage 9） | 固定版本 Dear ImGui 1.92.2b 核心与 Win32/DX12 后端静态库，编译警告屏蔽 `/W0` |
| AetherRuntime | 已实现（Stage 5–10） | 数据驱动加载 `GameProject.json`（场景/配置/输入/脚本）并逐帧模拟 Stage 8 三套系统与 Lua 脚本，可从打包目录独立运行 |
| AetherRenderer | 已实现（Stage 4–11 第八批, OW-007/OW-012/OW-014/OW-015） | DXC 编译、Basic/PBR 材质、Mesh（Triangle/Cube/Sphere/Plane）、Transform、Camera、Depth Buffer、前向渲染、环境贴图/IBL/BRDF LUT、方向光阴影贴图与 Cascade Shadow Maps（PCF + 边界过渡）、点光源 Cube Shadow Maps、屏幕空间接触阴影、`SceneRenderer` 数据驱动桥接；Stage 7 Render Graph、MRT/GBuffer、延迟光照、HDR、Bloom、Tone Mapping、Color Grading、TAA、SSAO/GTAO；按级联世界纹素与光入射角自适应法线/深度偏置的 CSM 与可配置阴影强度；Stage 8 `AnimationSystem` 骨骼蒙皮与片段混合；Stage 11 Rayleigh/Mie 大气散射天空、空气透视、指数高度体积雾、电影级 split toning、相机运动模糊、Circle-of-Confusion 景深、屏幕空间阳光光柱、PCSS 可变半影高质量阴影与 CSM 遮挡体积光柱；DXR inline RayQuery 反射/阴影 + 一次弹跳 GI、GPU Culling/Driven、LargeScaleOptimizer、ResourceStreaming、UploadBufferPool/MemoryBudgetManager、静态 BLAS 缓存与 TLAS 增量更新；`Engine/Renderer/Instancing/` 通用实例框架（`InstanceBatchBuilder` 按 mesh/material/type 分组、176 字节 `InstanceBuffer` 与 `GpuCullingInstanceData` 布局兼容、每类型距离/屏幕尺寸/阴影剔除、`IndirectInstanceDrawer` 通用 `ExecuteIndirect` 路径与 `MemoryBudgetManager` 显存记账）；`Engine/Renderer/Water/WaterRenderer` 与 `Water.hlsl`（RenderGraph opt-in Water Pass、动态顶点/索引缓冲上传、屏幕空间反射/折射、浅水深色与岸线泡沫）；`Engine/Renderer/Road/RoadRenderer` 与 `Road.hlsl`（opt-in 道路带管线、沥青/碎石/土路材质混合、路肩/过渡、车辙、中心虚线、深度写入防穿插）；OW-021 `Skinning.hlsl` Compute GPU 蒙皮与 64B/骨骼 StructuredBuffer；OW-022 `Engine/Renderer/Texture/VirtualTexture*`（页表/物理页池/软件与硬件反馈解析/反馈清零/VRS Tier 1/2 门控，静默回退普通采样） |
| AetherScene | 已实现（Stage 6, 8, OW-010） | Generational Slot Map 的 `World`、`EntityId`/`Entity`、稠密 `ComponentPool<T>`、Transform Hierarchy、Camera/MeshRenderer/Light/Animation/Physics/AudioListener/AudioSource/`TerrainComponent`（量化高度场 + 4 层 splatmap、自适应 raw/RLE 无损编解码）Component、轻量 JSON 与 `SceneSerializer`（含地形 blob Base64 往返） |
| AetherWorld | 已实现（Stage 12, OW-008/OW-009/OW-010/OW-011/OW-013/OW-014/OW-015） | `WorldSpace`（Cell/Grid 双向映射、World Origin Shifting）、`Cell`/`CellLayer` Data Layer、`CellLifecycle` 事件通道、`IHLODSelector`/`DistanceHLODSelector`、`WorldPartition`（滞回激活/卸载、实体归属与跨块迁移、Scene 层级集成）、`WorldPartitionSerializer` 分块序列化、`WorldStreamingController`（Cell 生命周期→`ResourceStreamer` 注册/注销、预算降级、帧节流）、`ITerrainQuery` 契约与 `TerrainHeightfield`（双线性高度/法线/材质层查询与 Jolt 静态三角网格碰撞适配）、`TerrainChunk`/`TerrainChunkBuilder`（geomorph、按边裙边、碰撞索引）、`TerrainQuadtree`（滞回分裂/合并与邻块 LOD 差 ≤1）、`TerrainChunkStreamer` 与 HLOD 合并；`Engine/World/Vegetation/` 生物群系密度图、确定性散布、坡度/高度排斥、LOD 交叉淡入、风动画、按 Cell 流式实例批与碰撞/交互开关；`Engine/World/Water/` `WaterWaves`（4 组 Gerstner 波）、`WaterShoreline`（岸线/水深/泡沫）、`WaterBuoyancy`（阿基米德浮力与阻尼，可施加到 `PhysicsWorld`）、`WaterSystem`（按 Cell 流式水面网格、距离剔除、岸线裁剪与 geomorph 顶点属性）；`Engine/World/Spline/` `RoadSpline`（Catmull-Rom 弧长参数化与稳定银行帧）、`RoadTerrainConform`（纵向平滑/坡度限幅、横断面路拱/路肩/过渡、有符号挖填与最小净空）、`RoadSurfaceBuilder`（按 Cell 分区道路带网格）、`RoadNetwork`（端点合并/T 型与 X 型交叉/连通分量）与 `RoadSystem` |
| AetherResource | 已实现（Stage 6, 8, OW-006） | 稳定 `AssetId`、`AssetManager`（导入器/缓存/引用计数/任务图异步加载）、glTF 2.0（含骨骼/蒙皮/动画曲线）与纹理导入器、`MaterialResource`、`AssetDependencyGraph`、`.meta` 元数据、`AssetImportCache`、文件变更热重载 `AssetHotReloader`、`ResourceStreamer` |
| AetherAnimation | 已实现（Stage 8, OW-021） | Bone/Skeleton/AnimationClip/AnimationController、TRS 采样与 Slerp 交叉淡化、四权重线性混合蒙皮；OW-021 `AnimationStateMachine`（ExitTime/优先级/CrossFade 中断冻结）、`BlendTree`（1D/2D 权重与增量 slerp）、`AnimationLayer`（Override/Additive 层叠加与骨骼掩码）、`InverseKinematics`（两骨解析解 + FABRIK 精修）、`RootMotion`（位移/旋转积分）、GPU 蒙皮 pose 与骨骼矩阵计算 |
| AetherBaking | 已实现（Stage 12, OW-020） | `Engine/Resource/Baking/` 烘焙产物格式（magic/version/FNV-1a 校验和）、`BakedManifest`（加载/保存/文件哈希与打包清单合并/校验）、`BakedWorldLoader`（`BakedWorldSnapshot` 重建与 `HydrateRoads`/`HydrateNavigation`）；独立目标避免 `AetherResource` 反向链接 `AetherWorld`/`AetherGameplay` |
| AetherBakingTools | 已实现（Stage 12, OW-020） | `Tools/AssetCompiler/AssetCompiler` 与 `Tools/WorldBaker/WorldBaker`/`EnvironmentSourceAdapter` 核心，按 `CellCoord` 确定性/增量烘焙地形、植被密度、道路与 navmesh |
| AetherPhysics | 已实现（Stage 8, OW-016） | Jolt Physics 5.3.0 集成、碰撞形状、刚体运动类型、传感器、接触/激活事件、RayCast、冲量与 `JPH::CharacterVirtual` 角色胶囊封装（地面/坡度/台阶/贴地） |
| AetherAudio | 已实现（Stage 8） | miniaudio 集成、Listener、3D 空间化、距离衰减与 cone、World 组件同步 |
| AetherScripting | 已实现（Stage 10） | Lua 5.4.7 运行时、生命周期钩子、`engine` 游戏对象绑定与脚本热重载；PIMPL 隔离 `lua.h`，PRIVATE 链接 `AetherLua` |
| AetherLua | 已实现（Stage 10） | 固定版本 Lua 5.4.7 库源码（仅库，不含独立解释器），`/W0` 屏蔽第三方警告 |
| AetherRecast | 已实现（Stage 12, OW-017） | 固定版本 RecastNavigation / Detour 1.6.0（Zlib）Recast+Detour 18 个库源文件，`DT_POLYREF64`，`/W0` 屏蔽第三方警告 |
| AetherGameFramework | 已实现（Stage 10） | `GameProject` / `GameConfig` / `InputActionMap` 数据驱动项目描述与命令行覆盖 |
| AetherGameplay | 已实现（Stage 12, OW-016/OW-017/OW-018） | `CharacterController`（走/跑/跳/落/游状态机、`ITerrainQuery` 地形跟随/坡度限幅、第三人称相机碰撞、自由飞行↔角色模式切换）、`BuildCharacterInput` 动作映射与 `CharacterGolden.png` 回归；`NavigationSystem`/`NavMeshVoxelizer` 与 `INavigationQuery`（Recast/Detour 1.6.0 按 Cell 体素化、A* + 漏斗平滑、off-mesh link、动态障碍与 tile 序列化流式）；`BehaviorTree`/`Blackboard`/`NpcSystem`（视锥听觉感知、路径跟随、群体/Cell 调度、任务/物品/战斗闭环与 Lua 热重载） |
| AetherGamePackager | 已实现（Stage 10, OW-020） | 游戏打包与清单校验工具，产出可脱离 Editor/源码树独立运行的目录；OW-020 将烘焙产物纳入打包清单与 FNV-1a 校验并输出 `VERIFIED ... (baked)` |
| AetherAssetCompiler | 已实现（Stage 12, OW-020） | 烘焙产物编译、增量更新与校验命令行工具 |
| AetherWorldBaker | 已实现（Stage 12, OW-020） | 按 `CellCoord` 分块烘焙地形/植被/道路/navmesh 命令行工具 |
| AetherPerformanceStress | 已实现（Stage 12, OW-023） | 独立 1 小时长时压测工具：D3D12 帧循环 + GPU Timestamp + 动态分块注册/注销 + `ResourceStreamer`/`MemoryBudgetManager` + `PerformanceBudget` 报告与日志检查 |
| AetherOpenWorldSceneBuilder | 已实现（Stage 12, OW-024） | 确定性生成并 `--verify` 校验 `Content/Scenes/OpenWorldTest.scene.json`（57 实体：4 地形块、植被、水体、道路、分区边界、角色与 NPC） |

## Planned（尚未实现，不得视为已完成）

以下能力当前为 **Planned**，详见 `Docs/PlannedFeatures.md` 与 `Docs/Audit/NextDevelopmentRoadmap.md`：

- `E-10` Mesh Shader / Virtual Geometry（VT + VRS 已由 `OW-022` 实现，Mesh Shader 仍 Planned）。
- 场景复制（Duplicate）、高级音频混音/遮挡/混响、物理约束/关节/载具；电影级 3D 场景内容、战斗、任务与物品系统属于引擎完成后的独立游戏内容阶段。

## 坐标与数学约定（Stage 4 已定稿）

- 左手坐标系，行主序矩阵（内存布局与 DirectXMath / HLSL `row_major` 一致），行向量约定 `v' = v * M`，组合顺序 `A * B` 表示先应用 A 再应用 B，Y 轴向上，Z 轴向前。
- 全引擎统一使用 `Engine/Core/Math` 自研数学库，不混用 DirectXMath，避免矩阵主序与乘法约定冲突。
- 法线变换使用 `Matrix4x4::NormalMatrix()`（世界矩阵左上 3×3 的逆转置），着色器再做归一化，以正确处理非均匀缩放。
- D3D12 默认 `FrontCounterClockwise = FALSE`，正面为 NDC 中的顺时针绕序；`MeshFactory` 以此生成三角形、立方体与 UV Sphere 索引。

## RHI 生命周期与资源约定

- `RHIDevice` 必须长于由它创建的所有 RHI 对象；销毁顺序为先子对象、后设备。
- Frame In Flight = 2，每帧独立的 `RHICommandList`（内部持有独立 CommandAllocator）与 Fence Value；复用前必须等待对应 GPU 工作完成。
- SwapChain 使用 `DXGI_SWAP_EFFECT_FLIP_DISCARD`、`DXGI_FORMAT_R8G8B8A8_UNORM`，Resize 前必须 `WaitForGPU()`。
- `RHICommandList::TransitionBarrier(RHIResource&, before, after)` 提供显式资源状态转换；`RenderGraph` 在此基础上按 Pass 声明的 Reads/Writes 自动推导依赖并生成有序屏障，帧末恢复所有资源初始状态。D3D12 禁止 before/after 相同的状态转换屏障，因此同状态排序步骤只保留在图描述中，由同一 Direct 命令队列的顺序执行天然保证。
- `RHICommandList::CopyTextureToBuffer` 配合 `RHIBufferUsage::Readback`（D3D12 `READBACK` 堆）提供 GPU 像素回读；渲染集成测试通过离屏 RTV/DSV + 像素回读验证三角形、立方体、深度测试、相机与模型变换。
- `Renderer::Shutdown()` 与 `EnsureDepthBuffer()` 在释放 GPU 资源前调用 `RHIContext::WaitForGPU()`，避免销毁在途命令列表仍在引用的资源。
- Debug 构建启用 D3D12 Debug Layer、GPU-Based Validation 与 InfoQueue 严重错误累计统计；Release 构建不启用。

## 着色器与材质约定（Stage 4–5）

- `Basic.hlsl` 与 `PBR.hlsl` 共享 `FrameConstants`（b0，现为 2144 字节）与 `ObjectConstants`（b1，144 字节）；Basic 只读前 96/144 字节，因此两套材质可在同一帧混合绘制。`PBRMaterial` 额外绑定 b2 的 `PBRMaterialConstants`（64 字节）。
- PBR 参数使用线性空间的 metallic-roughness 工作流：GGX 法线分布 + Smith 几何遮蔽 + Schlick Fresnel，F0 = lerp(0.04, albedo, metallic)。当前输出直接写入 UNORM 目标，HDR 与 Tone Mapping 属于 Stage 7。
- `g_AmbientLight` 目前只驱动漫反射环境项（金属无漫反射，故仅环境光下纯金属为黑），这是明确标注的占位；Environment Map / IBL / BRDF LUT 实现后由 IBL 接管环境照明，不应误当作完整 IBL。
- `PBRMaterial::SetParameters()` 直接写入材质常量缓冲，调用方需保证 GPU 已空闲（初始化或 `WaitForGPU()` 之后）；运行时逐帧动画参数应改用 per-frame 上传缓冲。
- `FrameConstants` 现为 2144 字节（`Basic.hlsl` 仍只读前 96 字节），末尾依次含 `g_ShadowViewProjection`、`g_ShadowParams`、`g_CascadeViewProjections[4]`、`g_CascadeSplits`、`g_CascadeParams`、`g_CameraForward`、`g_CascadeBlend`、点光阴影参数与 12 个面矩阵，以及接触阴影的 `g_ContactInvProjection`/`g_ContactProjection`/`g_ContactView`/`g_ContactShadowParams`/`g_ContactShadowViewport`；`PBRMaterial` 根签名为 b0–b2 root CBV、t0–t7 描述符表、s0–s3 静态采样器（s3 为 LESS_EQUAL 比较采样器）。
- 方向光阴影通过 `RHIContext::BeginFrame` 的 `FramePrePass` 回调在同一命令列表中先于主 Pass 录制：`ShadowMap::BeginPass` 将深度贴图置于 `DepthWrite`、清空并绘制深度-only PSO（无像素着色器、无 RTV），`EndPass` 转为 `ShaderResource` 供 `PBR.hlsl` 做 3×3 硬件 PCF。阴影默认关闭，由 `Renderer::SetShadowsEnabled(true)` 开启，避免改变既有渲染测试结果。
- 阴影正交相机由所有 `RenderItem` 的网格局部 AABB 经 `Model` 变换后拟合，并进行光空间纹素对齐；`ShadowMapConfig` 可配置分辨率、光栅化深度偏移、斜率偏移、法线偏移、归一化深度偏置与 PCF 半径（改变配置需 GPU 空闲）。
- Cascade Shadow Maps 由 `Renderer::SetCascadeShadowsEnabled(true)` 开启（与单级方向光阴影互斥）：`CascadeShadowMap` 持有 `D32_FLOAT` `Texture2DArray`（默认 3 级 1024²，最多 4 级），每级一个 DSV slice 与独立 b0 常量缓冲；`SplitLambda` 控制对数/线性混合 split，每级按相机子视锥 8 角点包围球拟合光空间正交相机并做纹素对齐。RHI 为此支持 `CreateDepthStencilView(..., arrayIndex)`、2D 数组 SRV 与 `CopyTextureToBuffer(..., subresourceIndex)`。`PBR.hlsl` 按相机线性深度选择级联后从 `g_CascadeShadowMaps`（t5）采样 3×3 硬件 PCF，超出末级 split 的像素不投影。改变 `CascadeShadowMapConfig` 需 GPU 空闲（`Renderer::SetCascadeShadowConfig` 内部先 `WaitForGPU()`）。
- 级联边界过渡：`CascadeBlendFraction`（默认 0.15，clamp 到 `[0, 0.25]`）决定每个内部 split 两侧的过渡半宽 `W[b] = fraction * (Split[b] - Split[b-1])`；`BuildCascades` 将相邻两级的子视锥深度各扩展 `W[b]`，保证过渡带内两级联均有有效光空间覆盖；`PBR.hlsl` 在 `[Split[b] - W[b], Split[b] + W[b]]` 内同时采样级联 `b` 与 `b+1` 并以 `smoothstep` 权重交叉淡化，过渡带外保持单级采样。`Renderer::SetCascadeBlendingEnabled(false)` 可在不改变光相机的情况下单独关闭着色器过渡以做 A/B 对比。
- 点光源阴影：`PointLightShadowMap` 为最多 2 盏投影点光源各创建 6 面 90° 透视深度（D32_FLOAT `TextureCubeArray`，默认每面 512²，远裁剪面取光源 Range），面基向量与硬件 `TextureCubeArray` 采样坐标严格对齐；`PBR.hlsl` 从 t6 按未偏移方向选面、重构面内 UV 做 3×3 硬件 PCF，仅对参与投影的点光源乘可见性。`Renderer::SetPointLightShadowsEnabled(true)` 开启，与 CSM／方向光阴影可共存（先二选一执行方向光深度 pass，再执行点光立方体 pass，切换 t6 资源状态）。
- 屏幕空间接触阴影（基础方案）：`ContactShadow` 在 `FramePrePass` 中以相机 VP 渲染视口尺寸 D32_FLOAT 深度-only 预通道（与主 Pass 一致的正面剔除），`EndPass` 转 `ShaderResource`；`PBR.hlsl` 用 `Texture2D::Load`（t7）读取深度、反投影视图空间坐标，沿主方向光做 4–16 步短距离射线步进，按屏幕空间深度差与厚度窗口计算接触遮蔽并只衰减方向光直接光照。`ContactShadowConfig` 控制 `MaxRayDistance`、`DepthBias`、`Strength`、`SampleCount`，纹理随渲染分辨率重建；`Renderer::SetContactShadowsEnabled(true)` 开启，可与 CSM、点光阴影同时工作。

## 场景与实体约定（Stage 6）

- `AetherScene` 仅依赖 `AetherCore`，不依赖 RHI/Renderer；后续 Component 若需引用网格、材质或光照类型，再按需引入 `AetherRenderer` 的类型或接口，保持依赖单向。
- `EntityId` 是 64 位值类型（低 32 位 slot index、高 32 位 generation，generation 0 保留给 `Invalid()`），支持 `std::hash`，可直接作为序列化与资源映射的键。
- `World` 采用 Generational Slot Map：`m_slots` 顺序存放槽位，`m_freeList` 回收被销毁的索引；销毁时递增该槽 generation 并放回空闲表（generation 溢出则永久退役该槽），因此旧 `EntityId`/`Entity` 永不复活指向新实体。`Clear()` 对所有活实体递增 generation 并保留槽位池，使清空场景后所有旧句柄立即失效且后续创建可从 slot 0 复用。
- `Entity` 是 16 字节轻量句柄（`World*` + `EntityId`），本身不存储组件数据；其 `SetName`/`Destroy` 为 const 方法（修改所属 World 而非句柄自身）。`World` 禁止拷贝与移动，以保证所有已发出句柄中的 `World*` 始终有效。
- 遍历接口 `GetEntities()`、`GetEntityIds()`、`ForEachEntity()`、`ForEachEntityId()` 均按 slot index 升序返回稳定顺序，便于场景序列化与确定性更新；`ForEachEntity` 不跨回调持有槽位引用，允许在回调中销毁当前实体。
- Component 系统以 `EntityId::GetIndex()` 作为稳定索引：`ComponentPool<T>` 由稠密 `m_dense`（实际组件）与 `m_sparse`（dense index + 1）组成，`Get`/`Has`/`Remove` 均校验 `EntityId` generation，防止槽位复用后读到旧组件；`Remove` 采用 swap-remove 并更新被移动实体的 sparse 索引。`World::DestroyEntity` 清理所有已注册组件池中的该实体组件并断开存活子实体的父级引用；`World::Clear()` 清空所有组件池并递增活槽 generation。
- `TransformComponent` 保存局部 TRS（或导入节点使用的 `UseCustomLocalMatrix` + `CustomLocalMatrix`）、`Parent` 与缓存的 `LocalMatrix`/`WorldMatrix`；旋转顺序为 `Z -> Y -> X` 以匹配行向量左手系。`World::SetParent` 复用已有 `TransformComponent`（避免覆盖局部参数）并拒绝循环父级；`World::UpdateTransforms()` 自顶向下递归计算世界矩阵，用 `unordered_set` 防御循环。
- `CameraComponent`（Perspective/Orthographic）、`MeshRendererComponent`（Mesh/Material/Visible/CastShadow/ReceiveShadow/SubmeshIndex）、`LightComponent`（Directional/Point/Spot）均为纯数据 + 少量计算辅助，不感知 RHI。
- 场景序列化使用自研轻量 `JsonValue`/`Parser`/`Dumper`（`std::map` 保证确定性 key 顺序），`SceneSerializer` 保存 version、name、assets 表、entities 表与组件参数；父子层级由 entity 数组索引记录，资产引用保存为 canonical relative path，加载时用 `AssetId::FromPath` 重建。

## 资源与导入约定（Stage 6）

- `AssetId` 是 64 位值类型，由 `AssetType` 与 canonical relative path 的 FNV-1a 哈希生成，并同时保存 `Type` 与 `SourcePath`；不依赖绝对路径，同一路径在不同机器上产生相同 ID。`CanonicalizeAssetPath` 统一 `\` 为 `/`、ASCII 小写、折叠 `.`/`..`，但保留 `scheme://` 前缀（例如 `builtin://cube` 不会被折叠为 `builtin:/cube`）。
- `AssetManager` 维护 `AssetId -> AssetRecord` 注册表与导入缓存，记录 `AssetOrigin`（`Source`/`Imported`/`Runtime`/`GPU`）、`DataType`（`std::type_index`）与引用计数；`RegisterImporter(type, fn)` 按类型分发导入器，`Load<T>` 命中缓存时校验 `DataType` 一致性；`LoadAsync<T>` 使用 `std::async` 导入 CPU 数据，GPU 资源创建仍由渲染线程执行。`ResolveFilePath` 将相对路径解析到 `RootDirectory`（Editor/Runtime 设为 `Content`）。
- `RegisterDefaultImporters` 注册 Assimp 5.4.3 glTF 2.0 导入器（`aiProcess_ConvertToLeftHanded`、法线/切线/UV、材质 PBR 参数、节点层级）与 DirectXTex sept2023 纹理导入器（PNG/JPEG/BMP/TIFF/DDS/TGA → RGBA8）。Assimp 仅启用 GLTF importer 且以静态库链接（`BUILD_SHARED_LIBS OFF`），避免测试发现阶段 DLL 依赖。
- WIC 解码要求调用线程已初始化 COM；`TextureImporter` 使用 `thread_local` 的 `ComInitializer` 在线程生命周期内只初始化一次 COM，避免反复 `CoInitializeEx`/`CoUninitialize` 破坏 WIC 缓存的 COM 状态（曾导致同一线程二次导入 PNG 时访问违例）。
- `MaterialResource` 保存 PBR 参数与纹理 `AssetId` 引用；`SceneRenderer::SyncWorld` 预加载并上传可见 `MeshRendererComponent` 引用的 mesh/material/texture，`BuildFrame` 输出 `SceneFrameData`（`RenderItem`、主方向光、局部光源、活动相机）交给既有 `Renderer::RenderFrame`/`RenderFrameToTarget`。内置 `builtin://` mesh 直接映射到内置网格并缓存失败导入的 ID，避免误送 Assimp。
- Editor/Runtime 的销毁顺序固定为 `Renderer::Shutdown()`（等待 GPU）→ `SceneRenderer::Shutdown()`（释放材质常量缓冲）→ 其余资源，避免 Resize 后在途 GPU 命令引用已释放的场景材质缓冲。

## 现代渲染管线约定（Stage 7）

- RHI 扩展：`RHIGraphicsPipelineDesc::ColorTargetFormats` 非空时按 `SV_Target[i]` 支持 MRT；`RHICommandList::SetRenderTargets(rtvs, dsv)` 绑定多 RTV；`RHITextureDesc::Typeless` 使 `D32_FLOAT` 以 `R32_TYPELESS` 创建而仍使用逻辑 `D32_FLOAT` 清屏值/DSV/SRV 格式，深度可同时作为 DSV 与 `Texture2D::Load` 的 depth SRV；`RHITextureDesc::ClearColor` 可选，未指定时不向 D3D12 提供优化清屏值，使动态清屏颜色不触发 Debug Layer 警告。
- `ShaderCompiler::CompileFile` 递归展开本地 `#include "..."`，供 HLSL 共享 `PBR.hlsl` 与 `PostCommon.hlsl`；`visited` 集合防止循环包含。
- `RenderGraph` 为声明式图：资源记录 `Name / RHIResource* / InitialState / ReadState`，Pass 记录 `Reads / Writes / WriteState / Execute`。`Compile()` 校验重复名、未知资源、同 Pass 读写冲突与重复引用；按 Pass 顺序为 reads（ReadState）与 writes（WriteState）生成屏障，末尾恢复 InitialState。跨 Pass 依赖与屏障数量可由测试查询。
- `ModernPipeline` 持有 HDR、三张 GBuffer、SSAO、Bloom、TAA 双历史与 RTV/DSV 堆；`Stage7Config` 全项 opt-in，全部关闭时 `Renderer` 保持 Stage 4–6 精确兼容路径。延迟路径下 `DrawDeferredGeometry` 直接写 GBuffer（初始状态 `RenderTarget`），`DeferredLighting` 写 HDR；前向路径下 `DrawForwardGeometry` 使用每种材质的 HDR 格式 PSO override（含天空盒）直接写 HDR（初始状态 `RenderTarget`）。
- 后处理 SRV 描述符堆与帧常量缓冲一样按 `kFramesInFlight` 独立分配（`GetPassSRVHeap(frameIndex, pass)`）。Frame In Flight = 2 时 CPU 可能在上一帧仍在 GPU 执行时录制下一帧，共享 shader-visible 堆会覆写上一帧仍被引用的描述符，导致 GPU-Based Validation 报 TAA 历史纹理 barrier layout 不匹配；按帧独立堆可彻底消除该竞态。
- `PostCommon.hlsl` 要求调用方先声明 `cbuffer PostConstants`（400 字节，与 `ModernPipeline.h` 的 `PostConstants` 完全一致：4 个 row-major 矩阵 + `CameraPosition` + `Params0..7`）再 include；`DeferredLighting.hlsl` 在 `b3` 绑定同一布局，但为避免与 `PBR.hlsl` 的 `b0` 符号重名，重复字段以 `g_Post*` 命名作布局占位。
- `g_PostParams2.x` 为 Tone Mapping 模式：0=直通、1=Reinhard、2=ACES；`ToneMappingEnabled=false` 时强制为 0，避免未启用 Tone Mapping 仍被 ACES 压缩。
- `Camera::Jitter` 写入投影矩阵 `At(3,0)/At(3,1)` 提供 TAA 子像素抖动；重投影使用 `g_PrevViewProjection`，并用当前帧 3×3 邻域 AABB clamp 抑制 ghosting。

## 真实 glTF 资产导入约定（庄园渲染里程碑第 2 步）

- `GLTFImporter` 把 Assimp 内嵌纹理（`aiTexture`，GLB 或 data URI）提取到 `ImportedSceneData::Textures`：`mHeight==0` 保存 PNG/JPEG 编码字节与自动探测的 `Extension`，`mHeight!=0` 保存 BGRA→RGBA8 解码像素；材质贴图路径以 `*N` 返回时规范为 `embedded://<scene>/<N>`，与外置路径区分。
- `PBR.hlsl` 新增 `g_BaseColorMap : register(t8)` 与 `g_BaseColorSampler : register(s4)`（linear wrap），由 `g_NormalParams.w` 控制是否采样并与 `BaseColorFactor * g_BaseColor * input.Color` 相乘；`GBuffer.hlsl` 通过共享函数 `SampleBaseColorMap` 保持与 forward 路径一致。`DeferredLighting.hlsl` 定义 `AETHER_DEFERRED_LIGHTING_PS` 后 include `PBR.hlsl`，跳过 t8/s4 声明以避免与 GBuffer/SSAO 的 t8..t12 冲突。
- `PBRMaterial` root signature 扩展为 9 个 SRV descriptor table（t0..t8）+ 5 个静态采样器，新增 `kBaseColorTextureParameter = 11`、`PBRMaterialDesc::BaseColorTexture` 与 `GetBaseColorTexture()`；`ModernPipeline` 的 GBuffer root signature 同步扩展。per-frame `m_pbrTextureHeaps` 容量为 `9 + 2 * kMaxRenderItems`，前 9 槽放共享 SRV，每个渲染项再分配独立的 normal/baseColor 描述符槽并重绑定 root table，避免同一命令列表内 CPU 覆写导致所有绘制读到最后一项纹理。
- `SceneRenderer::PopulateGltfScene(path, world, assets, error)` 为纯 CPU 静态函数：通过 `AssetManager::Load<ImportedSceneData>` 导入 glTF，按 glTF 所在目录把外置贴图 URI 归一到 Content 根路径（如 `models/../textures/a.png` → `textures/a.png`），为每个材质生成 `MaterialResource` 并注册 `Runtime` 资产，按 `ImportedNode` 层级创建 Entity/Transform，为每个 `(mesh, submesh)` 注册稳定路径 `path#meshIndex.submeshIndex` 并挂 MeshRendererComponent。结果可直接由 `SceneSerializer` 保存/重载。`ImportGltfScene` 在其基础上执行 `SyncWorld`。
- `SceneRenderer::ResolveMesh` 按需解析 `#mesh.submesh` 路径，通过 `UploadImportedSubmesh` 裁切索引范围为该 submesh 上传 GPU `Mesh`；`ResolveTexture` 统一加载 BaseColor/Normal 贴图，遇到 `embedded://` 路径时由 `ResolveEmbeddedTexture` 从已导入 `ImportedSceneData` 中延迟解码 PNG 字节并注册到 `AssetManager`，因此 GLB 场景重载也能自动恢复内嵌贴图。
- 可复现资产工具：`Tools/GenerateManorTextures.py` 生成 12 张 256×256 PBR 调制 PNG（均值约 0.95，使 `BaseColorFactor` 主导色调）；`Tools/ManorAssetGenerator` 从 `ManorGeometry::Build()` 导出 `Content/Models/ManorEstate.gltf`（外置 PNG + base64 buffer）与 `ManorEstate.glb`（GLB 2.0 + 内嵌 PNG），导出时对 Z 取反并反转三角形绕序，使 Assimp `aiProcess_ConvertToLeftHanded` 导入后与引擎左手系几何完全一致；`Tools/ManorSceneBuilder` 生成 `Content/Scenes/ManorEstate.scene.json`。
- Editor/Runtime 默认使用 `Content/Scenes/ManorEstate.scene.json` 走 `AssetManager → SceneSerializer → SceneRenderer` 渲染真实 glTF 庄园，`--scene=procedural` 与 `--scene=stage6` 保留回退路径。

## 动画、物理与音频约定（Stage 8）

- **骨骼动画**：`Bone` 保存局部 Rest TRS 与 `InverseBindPose`；`Skeleton::ComputeSkinningMatrices` 按父优先顺序累乘全局矩阵并输出 `InverseBindPose * Global`。`AnimationClip::Sample` 对 Translation/Scale 做线性插值、Rotation 做四元数 Slerp；`AnimationController::Update` 支持 `Play(clip, fadeDuration)` 交叉淡化（源姿态与目标姿态逐骨骼 Lerp/Slerp）。
- **glTF 蒙皮导入**：`GLTFImporter::ConvertSkinsAndAnimations` 从 `aiMesh::mBones`/`aiVertexWeight` 提取骨骼层级、逆绑定矩阵与最多 4 项归一化权重，按节点深度排序保证 parent-first；`aiAnimation::mChannels` 按 `ticksPerSecond` 转秒。资源路径选择器为 `<canonical gltf path>#skeleton.N` 与 `#clip.N`；`AnimationSystem::SyncWorld` 按 `AnimationComponent` 解析骨骼/片段并绑定蒙皮网格的 RestVertices 与权重，`Tick` 调用 `DeformVertexBuffer` 后经 `Mesh::UpdateVertices` 使用单调 fence 上传 GPU。
- **坐标系桥接**：引擎左手系 Y-up 与 Jolt 右手系 Y-up 通过 Z 轴镜像 `S = diag(1,1,-1,1)` 转换，位置 `J = (x, y, -z)`、矩阵 `J = S * M_engine^T * S`，保证旋转与平移在两侧一致；`PhysicsWorld::Step` 将 Jolt 位置与旋转写回 `TransformComponent::Position` 与 `UseCustomLocalMatrix/CustomLocalMatrix`。
- **物理层与事件**：`ObjectLayerPairFilterTable` 定义 Static/Dynamic/Sensor 三层，Static↔Dynamic、Dynamic↔Dynamic、Dynamic↔Sensor 可碰撞；`TempAllocatorImpl` 为 64 MiB（避免 Debug 构建下 Jolt broadphase 临时分配越界）；`JPH::Trace` 与 `JPH::AssertFailed` 重定向到 `AETHER_LOG_WARNING`/`AETHER_LOG_ERROR`，替代默认 `__debugbreak`。`ContactListener`/`BodyActivationListener` 在互斥锁保护下把 Jolt 回调写入 `PhysicsEvent` 队列，由 `PollEvents` 取出。Jolt 以 PRIVATE 方式链接并关闭 `/GR`、`/EHsc`、静态 CRT 与 FP 异常，保持引擎 `/MD` + `/W4` 标准。
- **音频**：`AudioDevice` 优先初始化真实输出设备，失败时回退 `config.noDevice = MA_TRUE` 的 null backend，保证无头环境仍可验证 WAV 解码与空间化；`AudioSystem::SetContentRoot(Content)` 将组件中的相对 `AudioPath` 解析到内容根目录，并对加载失败的路径按实体缓存，避免逐帧重复报错。`AudioListenerComponent` 与 `AudioSourceComponent` 的世界变换由 `AudioSystem::SyncWorld` 从 `TransformComponent::WorldMatrix` 提取并同步到 `ma_engine` 与 `ma_sound`。
- **逐帧顺序**：Editor/Runtime 在 `OnRender` 中按 `AudioListener 跟随相机 → PhysicsWorld::Step → AnimationSystem::Tick → AudioSystem::SyncWorld → SceneRenderer::BuildFrame → Renderer::RenderFrame` 执行；关闭顺序为 `AudioSystem → AnimationSystem → PhysicsWorld → Renderer → SceneRenderer → EnvironmentMap → World/AssetManager`。

## 编辑器 UI 约定（Stage 9）

- **依赖边界**：`AetherEditorUI` 位于 `Editor/UI/`，仅由 `AetherEditor` 链接；`Editor/UI/EditorState.cpp` 是纯 CPU 逻辑（只依赖 Core/Math/Scene/Renderer::Camera 接口），单独编译进 `AetherUnitTests` 以覆盖投影/射线/AABB 拾取/Gizmo 拖拽/Console/资产枚举。
- **ImGui 与 RHI 生命周期**：`ImGuiRenderer::Initialize` 通过 `RHIDevice` 创建 32 槽 shader-visible SRV 描述符堆，填充 `ImGui_ImplDX12_InitInfo`（含 `NumFramesInFlight`、RTV/DSV 格式、分配/释放回调），以 `ImGui_ImplWin32_InitForOpenGL` 之外的 Win32 后端绑定窗口句柄。`Win32Window::SetWndProcHook` 在 `WindowsInput` 之前调用 `ImGui_ImplWin32_WndProcHandler`，返回 true 时阻止事件继续进入引擎输入；`RHIContext::SetFrameOverlay` 在 `EndFrame()` 关闭命令列表前调用 `ImGuiRenderer::Render`，因此 `EditorUI::Draw` 必须在 `Renderer::RenderFrame` 之前构建全部 draw lists，否则会触发 `WithinFrameScope` 断言。
- **日志桥接**：`Log::AddSink` 在日志互斥锁内向 Console 推送 `LogLevel/Category/Message` 环形缓冲，sink 内禁止递归调用 `Log::Write`；`OnShutdown` 释放 UI 后先清空 `FrameOverlay`、调用 `RHIContext::WaitForGPU()` 再 `ImGuiRenderer::Shutdown()` 与 `Log::ClearSinks()`，确保 ImGui 的 SRV 堆与字体纹理不被在途帧引用（Release 构建下可避免 `DXGI_ERROR_DEVICE_HUNG`）。
- **坐标系**：`EditorUI::GetViewportRect()` 返回客户端坐标下的视口矩形（左/上/右/下为层级、工具栏、检查器、控制台面板边界）；`IsMouseOverViewport()` 比较 `WindowsInput` 的客户端坐标，而 `HitTestGizmo`/`PickEntity`/`BeginGizmoDrag`/`ApplyGizmoDrag` 以及 `DrawViewportGizmo` 使用**视口局部坐标**，因此 `HandleViewportInput()` 必须先做 `vx = mx - vp.MinX`、`vy = my - vp.MinY` 转换再调用，保证拾取与 Gizmo 命中与绘制像素一致。
- **编辑/运行模式**：`EditorState::Playing` 默认 false，编辑模式冻结 Stage 8 动画/物理/音频模拟；点击 Play/Stop 切换。场景加载/保存通过 `SceneSerializer` 并在加载后调用 `RebuildSystems()` 同步 `SceneRenderer`、`AnimationSystem`、`PhysicsWorld`、`AudioSystem`。材质编辑调用 `Renderer::WaitForGPU()` 后更新 `PBRMaterial` 参数并同步 `MaterialResource`，使序列化保留编辑结果。
- **高分辨率适配**：`Win32Window` 使用 `DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2`；`ImGuiRenderer::NewFrame` 设置 `io.FontGlobalScale = clamp(DisplaySize.y / 900, 1.0, 1.6)`，`EditorUI::UiScale()` 同步缩放面板尺寸、工具栏/底部高度与 Gizmo 命中半径。

## 游戏项目、脚本与打包约定（Stage 10）

- **依赖方向**：`AetherScripting` 仅依赖 `AetherCore` 并 PRIVATE 链接 `AetherLua`，通过 `ScriptBindings` 回调集合接收宿主能力，不反向依赖 Scene/Physics/Runtime；`AetherGameFramework` 依赖 `AetherCore` / `AetherScene`（复用轻量 `JsonValue`），位于 `Runtime/Game/`，被 Runtime 与 GamePackager 共享；Editor 不链接脚本与游戏框架。
- **项目描述**：`GameProject.json` 记录 `name`/`version`/`description`、`contentDirectory`、`scene`（相对 Content）、`shaderDirectory`（仅打包项目）、`scripts`（相对项目根）与 `window`/`render`/`physics`/`input`/`properties` 配置段；路径全部相对 `RootDirectory`，不依赖绝对路径。`GameConfig::ApplyCommandLineOverrides` 处理 `--width`/`--height`/`--title`/`--exposure`。
- **脚本生命周期**：`ScriptRuntime` 用 PIMPL 隔离 `lua.h`。加载脚本时执行顶层 chunk，随后按 `OnStart` → 每帧 `OnUpdate(dt)` 与 `OnEvent(name, payload)` → `OnStop` 调用钩子；`OnScriptReloaded(path)` 在热重载后触发。`engine` 全局表提供日志、配置、时间、实体查询/变换、物理冲量、动作输入与事件回传，全部经 `ScriptBindings` 转发，缺失绑定返回安全默认值。脚本编译失败时不覆盖已有全局状态，Runtime 保持可用。`EntityId` 以 64 位整数传入 Lua（低 32 位 index、高 32 位 generation），宿主侧按 `(index, generation)` 重建并校验存活。
- **独立运行与打包**：Runtime 按 `--project` → 可执行文件目录 → 工作目录及祖先搜索 `GameProject.json` 或 `*.project.json`；`--scene=procedural`/`stage6` 保留历史回退路径。`ShaderCompiler::SetShaderRoot` 在 `ShaderCompiler` 对象上持久保存（跨 `Shutdown()`/`Initialize()` 有效），按文件名把编译期绝对路径重定向到包内 `Shaders` 目录并清空字节码缓存；DXC 优先按完整路径加载可执行文件旁的 `dxcompiler.dll`（同目录 `dxil.dll` 由系统加载器解析），否则回退 Windows SDK 路径。`AetherGamePackager` 复制 Runtime/DXC/着色器/Content/项目描述，写入 `manifest.json`（FNV-1a 哈希与字节数），`--verify` 逐文件校验并验证场景与脚本存在。

## 大气散射、体积雾与电影调色约定（Stage 11 第一批）

- **渲染图通道**：`ModernPipeline::PassIndex::AtmosphereFog` 位于 `DeferredLighting` 之后、`BloomBright` 之前，读取 `HDR` 与 `Depth` 并写入独立的 `Stage11Atmosphere` 全分辨率 HDR 纹理（避免 RenderGraph 的读写 hazard），后续 Bloom、TAA、PostFinal 按 `colorSource` 切换读该纹理；前向与延迟路径均兼容。
- **大气散射**：`AtmosphereFog.hlsl` 用 Rayleigh（尺度高度 8 km，β=(0.0058,0.0135,0.0331)/km）与 Mie（尺度高度 1.2 km，β=0.021/km）单散射 + Chapman 空气质量近似计算天空辐射、太阳透射率与太阳盘；`sunDir` 由主方向光 `lightDirection` 取反得到，保证天空太阳与场景光源方向一致。无几何像素（depth≈1）直接输出大气天空，其余像素按视线距离叠加空气透视。
- **体积雾**：指数高度密度 `FogDensity * exp(-(y - FogBaseHeight) * FogHeightFalloff)`，沿视线 4–48 步（默认 16，每像素哈希抖动由 TAA 时域平滑），按 Henyey-Greenstein 相函数积分太阳散射与环境散射；能量守恒积分使用 `T * L * (1 - exp(-sigma_t * ds))`。太阳方向强前向散射在逆光时产生金色光晕。
- **电影调色**：`PostConstants::Params6.yzw` 传 `HighlightWarmth` / `ShadowCoolness` / `FilmicContrast`；`PostCommon.hlsl::ApplyColorGrading` 在 ACES 之后按亮度掩码做暖高光/冷阴影 split toning 与胶片 S 曲线。
- **可配置与回退**：`Stage7Config` 与 `GameConfig::Render` 同步 Stage 11 参数并由 `GameProject.json` 的 `render` 段驱动；`AtmosphereEnabled` 与 `VolumetricFogEnabled` 均为默认关闭的 opt-in 开关，关闭时 `ModernPipeline` 不插入 `AtmosphereFog` 通道，完全保持 Stage 10 渲染结果。

## 镜头效果约定（Stage 11 第二批）

- **通道顺序**：`MotionBlur` 与 `DepthOfField` 位于 `TAAResolve` 之后、`PostFinal` 之前。TAA 在清晰帧上积累时域历史，避免把模糊结果写入历史引发拖影；两个镜头通道各自读取上一通道输出与 `Depth`，写入独立的 `Stage11MotionBlur` / `Stage11DepthOfField` 全分辨率 HDR 纹理，由 `RenderGraph` 自动推导依赖与资源屏障，并在 `PostFinal` 中按链路末端纹理进行曝光、ACES 与调色。
- **运动模糊**：`MotionBlur.hlsl` 由 `g_InvViewProjection` 与深度重建世界坐标，乘以 `g_PrevViewProjection` 得到上一帧 UV，速度 `input.UV - prevUV` 经 `MotionBlurStrength` 缩放与 `MotionBlurMaxVelocity` 钳制后做 9 抽样三角权重累积；天空使用 `min(depth, 0.99999)` 远平面重建，保留相机旋转速度，避免无穷远数值爆炸。当前仅模拟相机运动（无逐物体速度缓冲）。
- **景深**：`DepthOfField.hlsl` 用 `|dist - DOFFocusDistance|` 与 `DOFFocusRange` 计算 Circle of Confusion，按 1080p 基准分辨率缩放 `DOFMaxBlurRadius`；16 抽样黄金角螺旋以 `sampleCoC >= tapRadius` 或 `centerCoC >= tapRadius` 做 scatter-as-gather 权重，并用深度相似度抑制锐利前景向虚化背景渗色。
- **常量与 opt-in**：`PostConstants` 扩至 432 B，新增 `Params8`（`motionBlurEnabled`、`strength`、`maxVelocity`、`dofStrength`）与 `Params9`（`dofEnabled`、`focusDistance`、`focusRange`、`maxBlurRadius`），追加在尾部不改变既有着色器偏移。`Stage7Config` 与 `GameConfig::Render` 全部默认关闭，Editor/Runtime 与 `GameProject.json` 启用保守参数（焦点 18 m、焦段 10 m、最大 5 px、模糊强度 0.55，运动模糊 0.45）；关闭任一开关即跳过对应通道。

## 阳光光柱约定（Stage 11 第三批）

- **通道位置**：`ModernPipeline::PassIndex::LightShafts` 读取 `Atmosphere`（或 `HDR`）与 `Depth`，写入独立的 `Stage11LightShafts` HDR 纹理，位于 `AtmosphereFog` 之后、`BloomBright` 之前；因此光柱会参与 Bloom、TAA 与 `PostFinal` 曝光/调色。输入源与输出名严格区分，避免 RenderGraph 自读写 hazard。
- **太阳投影与可见度**：`WriteAtmosphereConstants` 记录归一化 `m_lastSunDirection`，`WritePostConstants` 用 `ViewProjection` 把太阳方向投影到屏幕 UV，并按 `dot(cameraForward, sunDir)` 与离屏距离计算 `sunVisibility`；太阳位于相机背后或过远离屏时通道直接旁路，不产生径向伪影。
- **遮挡步进**：`LightShafts.hlsl` 从当前像素沿 `sunUV - uv` 做 24 步径向采样，`smoothstep(0.9990, 0.99995, depth)` 作为天空可见掩码，按指数衰减 `SunShaftsDecay` 与密度 `SunShaftsDensity` 累积天空散射，并以归一化太阳色染色，乘 `SunShaftsStrength` 叠加到输入 HDR。
- **常量与 opt-in**：`PostConstants` 扩至 464 B，新增 `Params10`（`sunShaftsEnabled`、`strength`、`density`、`decay`）与 `Params11`（`sunUV.xy`、`sunVisibility`）；`Stage7Config` 与 `GameConfig::Render` 默认关闭，Editor/Runtime 与 `GameProject.json` 启用保守参数（强度 0.35、密度 0.9、衰减 0.94）。

## 高质量阴影与 CSM 遮挡体积光柱约定（Stage 11 第四批）

- **PCSS 可变半影**：`PBR.hlsl::SampleCascadeShadow` 在 `g_CascadeBiasParams.w > 0` 时走 PCSS 路径：先以 8 tap 泊松盘（point-clamp 静态采样器 s5 读取 `D32_FLOAT` 深度）搜索遮挡物并求平均 blocker 深度，再以 `(compareDepth - avgBlocker) * depthRange / worldPerTexel` 换算半影宽度（钳制到 `[0.8, PCSSMaxPenumbraTexels]` texels），最后 12 tap 可变半径比较采样。无 blocker 时直接返回 1.0；`g_CascadeBiasParams.w == 0` 时保持原 3x3 固定硬件 PCF 路径与全部既有自适应偏置。
- **CSM 遮挡体积光柱**：`AtmosphereFog` pass 的 SRV 表扩至 3（t2 = `g_CascadeShadowMaps`，CSM 关闭时绑定 `CSMFallbackArray`），比较采样器 s1；`AtmosphereConstants` 扩至 432 B，携带当前帧 4 组 `g_CascadeViewProjections`、`g_CascadeSplits`、`g_CascadeTexelInfo`（`worldPerTexel`、`depthRange`、`1/resolution`）与 `g_ShaftParams`（enabled、shadowStrength、boost、cascadeCount）。`ModernPipeline::Render` 将 `WriteAtmosphereConstants` / `WritePostConstants` 移至 `DrawGeometry` 之后，确保 `m_cascadeFrame` 是本帧而非上一帧的光锥。
- **步进积分**：`AtmosphereFogPS` 从视图矩阵第三列取世界相机前向，逐样本计算 `viewDepth = t * dot(rayDir, cameraForward)` 并查询对应级联的太阳可见度（5 tap 比较采样 + 世界尺度偏置），以 `lerp(0.12, 1.0, sunVisibility) * shaftBoost` 调制直射雾散射；`shaftBoost` 仅在开关启用时生效，关闭时完全保持原体积雾结果。与屏幕空间 `LightShafts` 互补：前者提供真实 3D 遮挡层次，后者提供逆光天空径向光晕。
- **配置与回退**：`CascadeShadowMapConfig::PCSSMaxPenumbraTexels`、`Stage7Config` 与 `GameConfig::Render` 全部默认关闭 opt-in；Editor 与示例 `GameProject.json` 启用 4 级 2048 CSM / 96 m / PCSS 3.5 / 24 步体积雾，体积光柱遮挡强度 0.9、增益 1.6。

## 性能统计与 GPU 计时约定（Stage 11 第五批）

- **CPU 侧统计服务**：`Engine/Core/Profiling/PerformanceStats.{h,cpp}` 为平台无关的滚动窗口统计器（120 帧环形缓冲），记录 CPU/GPU Frame Time（当前值、滑动平均、P95）、FPS、Draw Calls、Triangle Count、GPU Memory（本设备 committed 资源字节与适配器专用显存）、Resource Loading Time（次数/累计/最近一次）与 Shader Compilation Time（次数/累计/最近一次）。`GlobalPerformanceStats()` 供 Application、AssetManager、ShaderCompiler 与 EditorUI 共享；`Reset()` 清空历史与累计值。OW-023 在其旁新增 `PerformanceBudget.{h,cpp}`：全量样本的 P50/P95/P99/Max、卡顿比例、Draw Call/三角形峰值、显存高水位与 1 小时斜率（首尾 10% 窗口均值抗周期流抖动）、高水位回落碎片代理、分块加载与流式准备延迟、`Log::AddSink` 日志 `[ERROR]`/`[WARN]` 计数及统一违规报告；`AetherPerformanceStress.exe` 默认 `--duration=3600` 长时压测并输出报告。
- **GPU Timestamp Query**：后端中立 `RHITimestampQuery` 由 `RHIDevice::CreateTimestampQuery(frameSlots, timestampFrequency)` 创建，频率来自 `RHICommandQueue::GetGpuTimestampFrequency()`（`ID3D12CommandQueue::GetTimestampFrequency`）。D3D12 实现 `D3D12TimestampQuery` 每帧在命令列表起止各调用一次 `EndQuery(heap, D3D12_QUERY_TYPE_TIMESTAMP, slot*2 / slot*2+1)`（D3D12 timestamp 是单值 query，禁止 BeginQuery），再 `ResolveQueryData` 到按帧独立的 READBACK buffer；`RHIContext::BeginFrameInternal` 在同一帧槽的 fence 完成后非阻塞 `TryRead`，因此 CPU 从不 stall，且 GPU 计时包含阴影 pre-pass、主渲染、后处理与 Editor overlay。
- **帧计数器与显存追踪**：`RHICommandList` 在 `Draw`/`DrawIndexed` 中按当前拓扑累计 Draw Calls 与三角形数，`RHIContext::BeginFrameInternal` 每帧清零、`EndFrame` 快照；`D3D12Device` 通过 `std::shared_ptr<GpuMemoryTracker>` 在 `D3D12Buffer`/`D3D12Texture` 创建与析构时增减 `GetResourceAllocationInfo` 得到的实际分配字节，保证资源生命周期可超过 device 也不会悬空。
- **统计界面与 opt-in**：`Application::Run()` 每帧用 `steady_clock` 测量 `OnUpdate` 的 CPU 耗时并喂入统计器；`EditorState::ShowPerformance` 默认关闭，View 菜单可开启（或 `--stats` 命令行启动即展开），`EditorUI::DrawPerformance` 显示 11.4 全部指标与 CPU/GPU 帧时间曲线，工具栏同时显示简要摘要。GPU 计时不可用时显示 `N/A`，所有功能保持无副作用降级。

## 固定场景基准图回归约定（Stage 11.3）

- **固定测试场景**：`Tests/IntegrationTests/AtmosphereGoldenScene.h` 为工具与集成测试共用的唯一固定场景源，固定 320×240 分辨率、10:00 AM 太阳方向 `(0.5000,0.6634,-0.5567)` 与光源色、5 个固定 RenderItem（受影板、球、方块、悬空 caster、高遮挡柱）、4 个固定 PBR 材质、3 级 512 CSM 与完整 Stage 11 氛围配置，并固定 4 帧预热以收敛 TAA / 体积雾抖动。
- **双机位互补**：`CameraPreset::Atmosphere`（逆光朝太阳，覆盖 Rayleigh/Mie 天空、太阳盘、屏幕空间光柱、体积雾与电影调色）与 `CameraPreset::Shadow`（俯视受影板，覆盖 CSM 阴影、PCSS 半影与 CSM 遮挡体积光柱）；基准 PNG 存于 `Tests/Baselines/AtmosphereGolden.png` 与 `ShadowGolden.png`，随源码纳入版本管理。
- **图像编解码与容差**：`AetherResource::ImageCodec` 通过 DirectXTex WIC 实现 RGBA8 PNG 保存/加载；平台无关 `Aether::Imaging::ImageDiff` 独立区分行步长与像素步长，按 RGB 三通道统计 MAE、RMSE、P95/P99、最大通道差与离群像素比例（256 桶直方图）。默认容差 MAE≤1.0/255、P95≤6、离群（>20）≤0.5%，允许 GPU/驱动/浮点计算造成的细微差异，同时拒绝大气、光柱、体积雾、阴影或曝光回归。
- **工具与自动化**：`AetherRenderBaseline.exe` 支持 `--capture [--preset=...]` 重新生成基准图、`--compare [--preset=...]` 输出差异指标并在超容差或 Debug Layer 错误时返回非 0；`Stage11RenderRegressionTests` 在 ctest 中自动校验双机位基准图并施加 8 类故意扰动验证回归检出有效性。细微 PCSS 半影的严格 A/B 验证仍由 `Stage11CinematicTests` 负责。后续阶段扩展至 18 机位（见「开放世界约定」章节）。

## DXR 光线追踪与回归约定（Stage 11 第七批）

- **能力检测与后端中立接口**：`D3D12Device` 通过 `D3D12_FEATURE_DATA_D3D12_OPTIONS5::RaytracingTier` 判定 DXR 1.0+ 并获取 `ID3D12Device5`；`RHIDevice` 暴露 `IsRayTracingSupported()`、`GetRayTracingTier()` 与 `CreateRayTracing()`，`RHIRayTracing` 统一封装 `RHIRayTracingScene`、`RHIRayTracingPipeline`、`RHIRayTracingBindings` 与 `Dispatch()`。`RHIBufferUsage` 新增 `RayTracing`（AS 目标，初始状态 `RAYTRACING_ACCELERATION_STRUCTURE`，flags 含 `ALLOW_UNORDERED_ACCESS`）与 `RayTracingScratch`（默认 COMMON，在 build 命令内显式 barrier 到 UAV 再恢复 COMMON）。
- **加速结构与变换约定**：`D3D12RayTracingScene` 为每个几何体单独建 BLAS，并按帧槽双缓冲 TLAS / Scratch / InstanceUpload；BLAS 与 TLAS 构建之间插入 UAV barrier。`Matrix4x4::Data()` 为行向量行主序（平移在 `[12..14]`），而 DXR `Transform[3][4]` 是常规仿射矩阵的转置（平移在第 4 列），因此填充时用 `native.Transform[row][col] = instance.Transform[col * 4 + row]`。BLAS build 命令列表类型与传入 queue 一致；scratch buffer 保留到命令执行完成后再释放。
- **RayGen 着色器与绑定**：`RayTracing.hlsl` 以 `lib_6_6` 编译 DXIL library（inline `RayQuery` 不支持 `lib_6_3`），`ShaderCompiler::CompileSource` 在入口点为空时省略 `-E`。`RayTracingConstants`（224 B）的两个矩阵必须以 `row_major float4x4` 声明，与 C++ 行主序上传一致；绑定为 b0 root CBV、t0 GBuffer0、t1 GBuffer1、t2 Depth、t3 HDR、t4 TLAS SRV、t5 RTMaterial structured buffer、u0 HDR UAV。inline RayQuery 实现单次反射（支持天空回退、粗糙度能量补偿的 Fresnel 混合）与太阳阴影；`while (Proceed()) {}` 完整遍历候选命中。
- **管线集成与 opt-in**：RT pass 位于 `DeferredLighting` 后、`AtmosphereFog` 前，`AtmosphereFog` 按 `rayTracing ? "RayTracing" : "HDR"` 选择输入。`Stage7Config` 与 `GameConfig::Render` 同步增加 `rayTracing`、`rayTracedReflection`、`rayTracedReflectionStrength`、`rayTracedShadows`、`rayTracedShadowStrength`，默认关闭；设备或场景不满足条件时不插入该 pass，完全回退光栅路径。
- **基准图回归扩展**：`AtmosphereGoldenScene` 新增 `CameraPreset::RayTracing`（兼顾受影板阴影与球体反射）与 `Tests/Baselines/RayTracingGolden.png`；RT 场景使用较低 CSM 阴影强度让 RT 阴影主导，并在 RT 开关扰动中保持该 CSM 配置不变以隔离差异。`Stage11RenderRegressionTests` 新增 `RayTracingSceneMatchesGoldenImage` 与 `DetectsRayTracingRegressions`（关闭 RT、关闭反射、关闭阴影、降低反射强度），全部使用默认容差 MAE≤1 / P95≤6 / 离群≤0.5%。

## 高级渲染与优化约定（Stage 11 第八批）

- **DXR Global Illumination**：在 `RayTracing.hlsl` 的 inline RayQuery 通道内扩展一次弹跳间接漫反射，使用 R2 低差异序列 + cosine hemisphere 采样（每像素 1–4 射线，8 帧序列轮换），命中点优先从 `GBuffer1` 读取屏幕法线、否则用 `-dir`，未命中回退天空漫反射。`RayTracingConstants` 扩至 256 B，尾部追加 `GIParams`（enabled、strength、rayCount、maxDistance）与 `FrameParams`（frameIndex）。`Stage7Config`/`GameConfig::Render` 同步 `globalIllumination`/`giStrength`/`giRayCount`/`giMaxDistance`，与 RT 反射/阴影独立 opt-in。
- **RHI Compute / Indirect**：`RHIDevice::CreateComputePipeline` 为纯虚接口，`RHIBufferUsage` 新增 `Indirect`/`UnorderedAccess`，`RHIResourceState` 新增 `IndirectArgument`；`RHICommandList` 提供 `SetComputePipelineState`、`SetComputeRootSignature`、`SetComputeRootConstantBuffer`、`SetComputeRootDescriptorTable`、`DispatchCompute`、`ExecuteIndirectDrawIndexed` 与 `UavBarrier`，D3D12 侧用 `D3D12_COMMAND_SIGNATURE_DESC` + `D3D12_INDIRECT_ARGUMENT_TYPE_DRAW_INDEXED` 实现。结构化/raw UAV 描述符由 `RHIDescriptorHeap` 统一创建。
- **GPU Culling 与 GPU Driven**：`GpuCulling.hlsl` 按 VP 列构造视锥 6 平面（行向量 `clip = v * VP` 下为 `c3 ± c0/c1/c2`），结合最大距离与屏幕尺寸阈值剔除实例，原子生成紧凑可见索引、按 `(Mesh*, PBRMaterial*)` 分组的 `D3D12_DRAW_INDEXED_ARGUMENTS` 与可见计数；每帧通过 `CopyBuffer` 清零计数原子。CPU-driven 模式回读可见索引并按原始 `items` 索引绘制以保持 object constant / per-item SRV 与阴影 pre-pass 对齐；GPU-driven 模式用 `ExecuteIndirect` 执行 GPU 生成的绘制命令，并执行 `WriteFrameConstants` 保证与 CPU GBuffer 路径像素一致。
- **大规模场景优化**：`LargeScaleOptimizer` 管理 `lod0/lod1/lod2` 链，按距离与屏幕尺寸（NDC 半高比例 = `radius * cot(fovY/2) / clip.W`）剔除、按距离选 LOD、按 `(Mesh, PBR, Material)` 稳定排序批处理；`Renderer::RenderFrame` 与 `RenderFrameToTarget` 将优化后的 `sceneItems` 同时用于阴影 pre-pass 与主渲染。排序以指针为键，测试不假设不同构建配置下的指针相对顺序。
- **资源 Streaming**：`ResourceStreamer` 以距离倒数 + `PriorityBias` 计算优先级，`std::async` 执行 CPU Prepare，渲染线程轮询 future 并 Commit，显存预算超限时按「超出 UnloadDistance 优先、低优先级次之」淘汰（含 `CooldownFrames` 与 `MaxEvictionsPerFrame`/`MaxLoadsPerFrame` 节流）；`ReleaseAll()` 清空常驻但保留注册，`Clear()` 解除全部注册。`PBRMaterial::SetBaseColorTexture` 在 `WaitForGPU()` 后切换 albedo 贴图，实现高细节贴图与低细节 fallback 的流式替换。
- **内存优化**：`UploadBufferPool` 为 `Texture2D::Initialize` / `Mesh::Initialize` / `Mesh::UpdateVertices` 提供按 2 的幂容量分桶复用的 CPU-visible CopySource 上传缓冲；`MemoryBudgetManager` 对渲染器持久资源记账并叠加外部内存压力，按预算占用比输出两级降级（level 1 关闭 DXR/GI/CSM 体积光柱/DOF 并缩小 Bloom；level 2 再关闭 SunShafts/MB/Bloom/SSAO/TAA 并降低雾步数）。`Renderer::ApplyMemoryOptimization` 仅在实际生效配置变化时调用 `ModernPipeline::SetConfig`，避免逐帧 `WaitForGPU`。
- **固定场景回归扩展**：`AtmosphereGoldenScene` 统一提供 9 个机位（atmosphere/shadow/raytracing/globalillumination/gpuculling/gpudriven/largescale/streaming/memoryoptimization）及对应 `Tests/Baselines/*Golden.png`，`AetherRenderBaseline.exe` 与 `Stage11RenderRegressionTests` 共用同一场景源；所有新增功能默认关闭 opt-in，回归测试用默认容差 MAE≤1 / P95≤6 / 离群≤0.5% 校验基准图并施加故意扰动验证检出能力。全部高级配置已贯通 `Stage7Config`、`GameConfig::Render`、`GameProject.json` 与 `Runtime/Main`。`OW-022` 追加第 10 个 `virtualtexture` 机位，`OW-024` 追加 8 个开放世界机位（共 18 机位）。

## 开放世界约定（Stage 12，OW-001–OW-026）

- **分层与依赖方向**：`AetherWorld` 依赖 `AetherCore` + `AetherScene` + `AetherResource`，**不链接 `AetherRenderer`**；世界层向渲染层提交纯数据结构契约（如 `Renderer::Instancing::InstanceTypes.h`、`WaterSurfaceMesh` 48 字节顶点、`RoadSurfaceMesh` 48 字节顶点），由 `WaterRenderer`/`RoadRenderer`/`ModernPipeline` 按需消费。`AetherGameplay`（Character/Navigation/AI）仅通过 `ITerrainQuery`、`Cell`、`INavigationQuery` 与 `PhysicsWorld` 公开契约交互，Recast/Detour 头文件只出现在 `Engine/Gameplay/Navigation/*.cpp`，经 `AetherRecast` PRIVATE 链接。`AetherResource` 不反向依赖 `AetherWorld`/`AetherGameplay`；烘焙核心独立为 `AetherBaking`/`AetherBakingTools`。`Editor/Tools/**` 编辑逻辑为 CPU-only，不进入 Runtime。详细依赖表见 `Docs/Architecture/DependencyRules.md` 与 `Docs/Architecture/ModuleArchitecture.md`。
- **World Partition 与 Cell 契约**：`WorldSpace` 提供 Cell/Grid 双向映射与 World Origin Shifting；`Cell`/`CellLayer` 表达 Data Layer，`CellLifecycle` 发布激活/卸载事件，`WorldPartition` 滞回激活/卸载并维护实体归属与跨块迁移，`WorldPartitionSerializer` 按 `Cell` 分块序列化。`WorldStreamingController` 将 Cell 生命周期映射到 `ResourceStreamer` 的注册/注销，配合预算降级与帧节流。场景编辑文档按 `World::CellCoord` 写 `.env.json` sidecar，烘焙产物同样按 `CellCoord` 分块并附 magic/version/FNV-1a 校验和。
- **地形与材质分层**：`Scene::TerrainComponent` 保存量化 uint16 高度场与 4 层 uint8 splat 权重（自适应 raw uint16 / RLE 无损编解码），经 `SceneSerializer` 以 Base64 blob 往返；`AetherWorld` 的 `ITerrainQuery`/`TerrainHeightfield` 提供双线性高度、法线与层权重查询，并适配 Jolt 静态三角网格碰撞；`TerrainChunk`/`TerrainQuadtree` 实现 geomorph、按边裙边、邻块 LOD 差 ≤1 的滞回分裂/合并与 HLOD 合并。相邻分块必须由共享全局高度场采样以保证接缝连续；开放世界集成场景 2×2 块偏移为 `(qx-1)*64`、全局 `Origin=(-64,0,-64)`，接缝精确落在 x=0 / z=0。
- **环境系统契约索引**：植被（密度图/确定性散布/坡度高度排斥/LOD 交叉淡入/风动画/按 Cell 实例批）见 `OW-013`；水体（4 组 Gerstner 波、岸线/水深/泡沫、浮力、按 Cell 流式、`Water.hlsl` opt-in Pass）见 `OW-014`；Spline 道路（Catmull-Rom 弧长参数化、地形贴合与挖填、路网拓扑、`Road.hlsl` opt-in Pass，契约见 `Docs/Architecture/RoadDataContract.md`）见 `OW-015`；角色控制器（`JPH::CharacterVirtual`、地形跟随、第三人称相机碰撞，契约见 `Docs/Architecture/CharacterDataContract.md`）见 `OW-016`；Navigation（Recast/Detour 1.6.0 Zlib、`INavigationQuery`，契约见 `Docs/Architecture/NavigationDataContract.md`）见 `OW-017`；NPC 行为系统（行为树/黑板/感知/路径跟随/Cell 调度/Lua 热重载，契约见 `Docs/Architecture/NpcBehaviorDataContract.md`）见 `OW-018`；编辑器四类环境工具与 `.env.json` 契约见 `Docs/Architecture/EnvironmentEditorDataContract.md`。
- **渲染与动画扩展**：`Renderer::kMaxRenderItems` 为 128（开放世界单帧需容纳 76 项以上地形/植被/水体/道路/边界/角色/NPC）；ModernPipeline GBuffer 使用 `Back` 面剔除，自定义水平/地形网格须保证 +Y 法向的顺时针正面绕序（D3D12 `FrontCounterClockwise=FALSE`）。`OW-021` GPU Compute 蒙皮（`Skinning.hlsl` + 64B/骨骼 StructuredBuffer、64B 顶点打包、`asuint()` 还原关节索引）与状态机/BlendTree/Layer/IK/RootMotion 默认 opt-in，保留 CPU 蒙皮回退。`OW-022` Virtual Texture（页表/物理池/反馈）与 VRS Tier 1/2 门控在设备不支持时静默降级；确定性基准机位使用固定 residency 页集并关闭 GPU 反馈写入，反馈驱动路径由 GPU 集成测试覆盖。
- **性能预算与 opt-in 纪律**：`PerformanceBudget` 位于 `AetherCore`，通过 `Log::AddSink` 捕获 `[ERROR]`/`[WARN]`，以首尾 10% 窗口均值差估算显存 1 小时斜率（抗流式周期抖动）、以高水位回落代理碎片；`AetherPerformanceStress.exe` 默认 `--duration=3600` 长时压测。所有高级渲染/玩法/流式能力默认关闭 opt-in，设备不支持时静默降级，不改变既有庄园场景与固定氛围基准图语义。
- **开放世界集成场景与基准图**：`Content/Scenes/OpenWorldTest.scene.json` 由 `AetherOpenWorldSceneBuilder.exe` 经真实 `SceneSerializer` 生成（57 实体，含 4 地形块、24 植被锚点、湖面、8 道路控制点、14 分区边界、1 角色、3 NPC、太阳光与活动相机），支持 `--verify` 校验；与 `ManorEstate.scene.json` 共同构成双集成测试基础。`Tests/IntegrationTests/OpenWorldGoldenScene.h` 从该 JSON 重建 splat 顶点色地形、植被、水体、道路、分区接缝与角色/NPC，提供 8 个确定性机位（6×320×240 + 2×1280×720）与每机位 4 组扰动（太阳方向、曝光/雾、相机位姿、内容组）。`AetherRenderBaseline.exe` 统一支持 18 个 `--preset` 及 `--perturb`，回归容差 `MAE<=1 / P95<=6 / OutlierRatio<=0.5%`；确定性重复采集受 TAA 历史 LSB 抖动影响，采用收紧容差 `MAE<=0.25 / P95<=2 / OutlierRatio<=0.3%` 而非逐字节相等。
- **第三方版本契约**：Assimp 5.4.3（仅 glTF importer）、DirectXTex sept2023、Jolt Physics 5.3.0、miniaudio、Lua 5.4.7、Dear ImGui 1.92.2b、GoogleTest 1.17.0、RecastNavigation/Detour 1.6.0（Zlib，`DT_POLYREF64`）；第三方目标统一 `/W0` 且头文件不泄漏到引擎公共接口。
- **阶段提交与验收纪律**：按「编译 → 运行测试 → 检查日志 → 审查代码 → 更新文档 → Git Commit」执行，每个独立功能一个 `feat:` 提交；Debug/Release `/W4` 零警告零错误、全量 CTest 通过、18 机位基准图 `--compare` 全 PASS、0 D3D12 Debug Layer 错误、Debug/Release 打包 VERIFIED。
