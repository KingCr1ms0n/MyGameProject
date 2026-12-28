# AetherEngine

自研 3D 游戏引擎，C++20 / DirectX 12 / Windows x64。

**当前阶段：Stage 0–10 已完成，Stage 11 进行中（大气散射、体积雾、景深、运动模糊、阳光光柱、PCSS 高质量阴影、CSM 遮挡体积光柱、性能统计与 GPU 计时、11.3 固定场景基准图回归已实现）。** Stage 7（Deferred Rendering / GBuffer、Render Graph、HDR、Bloom、Tone Mapping、Color Grading、TAA、SSAO/GTAO）、Stage 8（骨骼蒙皮动画与混合、Jolt 物理碰撞/刚体/事件、miniaudio 3D 空间音频）、Stage 9（Dear ImGui 编辑器 UI、场景层级/检查器/材质编辑器/资产浏览器/控制台、视口拾取与 Transform Gizmo、Play/Stop、场景保存加载）、Stage 10（数据驱动 GameProject/GameConfig、Lua 5.4 脚本运行时与热重载、独立 Runtime 与游戏打包）与 Stage 11 第一批/第二批/第三批/第四批/第五批（Rayleigh/Mie 大气散射天空、空气透视、指数高度体积雾、电影级 split toning、相机运动模糊、Circle-of-Confusion 景深、屏幕空间阳光光柱、PCSS 可变半影高质量阴影、CSM 遮挡体积光柱、11.4 性能统计与 GPU Timestamp 计时）均已接入；真实 glTF 2.0 庄园场景在 `Content/Scenes/ManorEstate.scene.json` 中完整包含动画旗帜、静态碰撞体、传感器、动态刚体与空间音源，Editor/Runtime 默认完整渲染。游戏内容开发在引擎完成后的独立阶段进行，Stage 11 其余高级功能为 Planned。

## 开发环境

- Visual Studio 2026（MSVC x64）
- CMake 3.25+（本机 4.4.2）
- Windows 10/11 x64，Windows SDK 10.0.26100
- Git

工程根目录与所有构建产物、依赖缓存、临时文件均位于本目录内（`F:\SmartCpp\AetherEngine`），不使用 C 盘临时目录。

## 构建与测试

```powershell
cd F:\SmartCpp\AetherEngine
cmake --preset vs2026-debug
cmake --build --preset vs2026-debug
ctest --preset vs2026-debug
```

运行程序：

```powershell
.\Build\vs2026-debug\Debug\AetherEditor.exe
.\Build\vs2026-debug\Debug\AetherRuntime.exe
```

## 第三方依赖

| 名称 | 版本 | 许可证 | 用途 | 接入模块 |
|---|---|---|---|---|
| GoogleTest | 1.17.0 | BSD-3-Clause | 单元测试 | AetherUnitTests |
| Assimp | 5.4.3 | BSD-3-Clause | glTF 2.0 导入（仅启用 GLTF importer，静态库） | AetherResource |
| DirectXTex | sept2023 | MIT | PNG/JPEG/DDS/TGA 图像解码与 RGBA8 转换 | AetherResource |
| DXC (`dxcompiler.dll`) | Windows SDK 10.0.26100 | MIT | 运行时 HLSL 编译 | AetherRenderer |
| miniaudio | master pinned source | Public Domain / MIT-0 | 3D 空间音频引擎与 WAV 解码 | AetherAudio |
| Jolt Physics | 5.3.0 | MIT | 刚体动力学、碰撞检测、射线与传感器事件 | AetherPhysics |
| Dear ImGui | 1.92.2b | MIT | 编辑器 UI 与 Win32/DX12 后端 | AetherEditorUI |
| Lua | 5.4.7 | MIT | 脚本运行时、游戏对象绑定与热重载 | AetherScripting |

GoogleTest / Assimp / DirectXTex / miniaudio / Jolt Physics / Dear ImGui / Lua 均以明确版本的源码形式置于 `ThirdParty/`，构建时不需要联网；DXC 通过 Windows SDK 提供，运行时动态加载，无需注册安装。下载的 `.tar.gz` 压缩包已加入 `.gitignore`。

## 当前状态

- **已实现（Stage 0）**：CMake 工程与预设、AetherCore 日志与生命周期、AetherPlatform、Editor/Runtime 可执行程序、GoogleTest 单元测试。
- **已实现（Stage 1）**：Win32 窗口创建/销毁、消息循环、Resize、最小化、DPI 感知、键鼠输入状态与边沿检测。
- **已实现（Stage 2）**：D3D12 Debug Layer + GPU-Based Validation、高性能硬件 Adapter 选择、Feature Level 自动降级、SwapChain 与 RTV、双帧 FrameResource 与 Fence 同步、清屏与 Present、窗口 Resize 后的 SwapChain 重建。
- **已实现（Stage 3）**：后端中立的 RHI 抽象接口（`RHIDevice`、`RHICommandQueue`、`RHICommandList`、`RHIBuffer`、`RHITexture`、`RHISwapChain`、`RHIFence`、`RHIDescriptorHeap`、`RHIRootSignature`、`RHIPipelineState`）、D3D12 完整实现、独立后端创建/销毁工厂、仅依赖接口的 `RHIContext` 帧编排。`Application` 与后续 Renderer 不直接依赖任何 DX12 具体类型。
- **已实现（Stage 4）**：自研基础数学库（左手系/行主序/行向量）、DXC 运行时 Shader 编译、`Basic.hlsl`（Root Signature + 常量缓冲 + 方向光）、Vertex/Index/Constant Buffer、Mesh 与 MeshFactory（Triangle/Cube）、Transform（含父子层级与法线矩阵）、Camera（WASD/QE + 鼠标视角）、BasicMaterial 与 Depth Buffer、多物体前向渲染；新增 `CopyTextureToBuffer` 与 READBACK 堆用于像素级渲染验收。
- **已实现（Stage 5 · PBR Material）**：`PBR.hlsl` Cook-Torrance GGX / Smith / Schlick 金属度-粗糙度 BRDF、`PBRMaterial`（独立 Root Signature/PSO/材质常量缓冲，参数含 BaseColor/Metallic/Roughness/AO/Emissive）、UV Sphere 网格、方向光颜色与强度及漫反射环境光项；Renderer 支持同一批次混合 Basic 与 PBR 材质，并通过像素回读验证粗糙度、金属度、光强/方向、AO 与自发光。
- **已实现（Stage 5 · 多光源与法线贴图）**：`Lighting/Light.h` 的方向光/点光/聚光描述（最多 8 盏局部灯），`Texture2D` 与切线空间 Normal Mapping（`MeshFactory::ComputeTangents`、`CreatePlane`），RHI 静态采样器与 `CopyBufferToTexture`。
- **已实现（Stage 5 · Environment Map / IBL / BRDF LUT）**：HDR Cube 环境贴图与程序化天空盒、Hammersley/GGX 重要性采样生成辐照度 Cube 与 5 级预过滤 Cube、256×256 GPU 预计算 split-sum BRDF LUT，`PBR.hlsl` 使用 `F0 * A + B` 并保留解析近似开关；浮点纹理回读逐点比对 CPU 积分。
- **已实现（Stage 5 · Shadow Mapping）**：`ShadowMap` 与 `Shadow.hlsl` 深度-only Pass（D32_FLOAT 1024²、光空间正交相机自动包围盒拟合与纹素对齐）、光栅化 Slope-Scaled Bias + 着色器法线/深度偏置、3×3 硬件比较采样 PCF；PBR 方向光阴影可通过 `Renderer::SetShadowsEnabled` 开启（默认关闭以保持既有管线像素输出不变），Editor/Runtime 已启用并加入地面接收体。
- **已实现（Stage 5 · Cascade Shadow Maps）**：`CascadeShadowMap` 管理 D32_FLOAT `Texture2DArray`（默认 3 级 1024²），按对数/线性混合 splits 将相机视锥切分为多级光空间正交相机并做纹素对齐；`PBR.hlsl` 按相机线性深度选择级联并从 t5 阵列做 3×3 硬件 PCF，超出末级 split 不投影；在内部 split 两侧按 `CascadeBlendFraction` 同时采样相邻两级联并做 smoothstep 交叉淡化，同时扩展光相机深度范围覆盖过渡带，消除级联边界跳变；通过 `Renderer::SetCascadeShadowsEnabled` 开启（与单级阴影互斥），`SetCascadeBlendingEnabled` 可单独切换过渡，Editor/Runtime 已启用。
- **已实现（Stage 5 · Point Light Shadow）**：`PointLightShadowMap` 使用 D32_FLOAT `TextureCubeArray` 为每个投影点光源渲染 6 个 90° 透视面，RHI 支持 `TextureCubeArray` 与 `TEXTURECUBEARRAY` SRV；`PBR.hlsl` 按未偏移方向选面、重构面内 UV 做 3×3 硬件 PCF，最多 2 盏点光源同时投影；与 CSM／方向光阴影可共存，由 `Renderer::SetPointLightShadowsEnabled` 开启。
- **已实现（Stage 5 · Contact Shadow 基础方案）**：`ContactShadow` 在 `FramePrePass` 中渲染视口尺寸的 D32_FLOAT 深度-only 预通道，`PBR.hlsl` 由深度反投影视图空间位置，沿主方向光做短距离屏幕空间射线步进，按命中距离与深度差计算接触遮蔽并衰减方向光；支持 `MaxRayDistance`/`DepthBias`/`Strength`/`SampleCount` 配置与 Resize，由 `Renderer::SetContactShadowsEnabled` 开启，与 CSM／点光阴影共存。
- **Stage 5 验收**：Debug/Release `/W4` 零警告零错误；Debug `ctest` 57/57 通过，Release 单元测试 12/12、集成测试 45/45 通过；Debug Layer + GPU-Based Validation 0 错误；Editor/Runtime 实机启动、两次 Resize、`WM_CLOSE` 退出码 0，日志 0 `[ERROR]`/0 `[WARN]`。
- **已实现（Stage 6 · World / Entity / Component / Transform Hierarchy）**：独立 `AetherScene` 模块；64 位代际实体 ID（index + generation）、轻量实体句柄 `Entity`、基于 Generational Slot Map 的 `World`；自研 `ComponentPool<T>`（稠密数组 + sparse slot map + generation 校验 + swap-remove）；`TransformComponent`（局部 TRS/自定义矩阵、父子层级、脏标记、循环父级检测、递归世界矩阵更新）、`CameraComponent`、`MeshRendererComponent`、`LightComponent`。
- **已实现（Stage 6 · Asset / Import / Serialization）**：独立 `AetherResource` 模块；类型作用域的稳定 `AssetId`（canonical relative path 的 FNV-1a 哈希，保留 `scheme://`，不依赖绝对路径）；`AssetManager`（注册表、导入器分发、缓存、引用计数、异步加载、源文件路径解析）；Assimp 5.4.3 glTF 2.0 导入器、DirectXTex sept2023 纹理导入器（PNG/JPEG/BMP/TIFF/DDS/TGA → RGBA8，每线程一次 COM 初始化）、`MaterialResource`；自研轻量 JSON 解析器/dumper 与 `SceneSerializer`（保存实体、组件、父子层级、材质参数与稳定资产引用）；`SceneRenderer` 桥接 `World + AssetManager` 到现有 Renderer；`Content/Scenes/Stage6Demo.scene.json` 数据驱动场景（导入的 glTF 金字塔与 PNG 法线贴图）；Editor/Runtime 已从硬编码场景迁移到数据驱动场景。
- **Stage 6 验收**：Debug `/W4` 零警告零错误、`ctest` 78/78 通过；Release `/W4` 零警告零错误、`ctest` 78/78 通过；Debug Layer + GPU-Based Validation 0 错误；Editor/Runtime × Debug/Release 实机启动、两次 Resize、`WM_CLOSE` 退出码 0，日志 0 `[ERROR]`/0 `[WARN]`。
- **已实现（Stage 7 · RHI MRT / Typeless Depth / Include 展开）**：`RHIGraphicsPipelineDesc::ColorTargetFormats` 多渲染目标、`RHICommandList::SetRenderTargets` 多 RTV、`RHITextureDesc::Typeless`（`D32_FLOAT` → `R32_TYPELESS` 同时作 DSV 与深度 SRV）、`RHITextureDesc::ClearColor` 可选优化清屏值；`ShaderCompiler` 支持本地 `#include "..."` 递归展开与循环包含防护。
- **已实现（Stage 7 · Render Graph / Deferred Rendering）**：声明式 `RenderGraph`（Pass 声明 Reads/Writes、自动依赖推导、按声明顺序生成 `RHIResourceState` 屏障、帧末状态恢复、非法依赖校验）、`FullscreenPass` 全屏三角形通用管线；三张 HDR `R16G16B16A16_FLOAT` GBuffer（Albedo+Metallic / WorldNormal+Roughness / Emissive+AO）+ Typeless 深度；`GBuffer.hlsl` 与 `DeferredLighting.hlsl` 复用 `PBR.hlsl` 的 BRDF、IBL、CSM、点光阴影与接触阴影计算，保证前向/延迟路径光照一致。
- **已实现（Stage 7 · HDR 后处理与现代管线）**：`ModernPipeline` 统一管理 HDR 目标、Bloom 亮部提取+可分离高斯模糊、Reinhard/ACES Tone Mapping、Color Grading（白平衡/对比度/饱和度/暗角/Gamma）、Halton 抖动 + 重投影 + 3×3 邻域 clamp 的 TAA、半球采样 + 双边模糊的 SSAO/GTAO；`Stage7Config` 全项 opt-in，全部关闭时保持 Stage 4–6 前向路径逐像素不变；Editor/Runtime 已默认启用完整现代管线。后处理 SRV 描述符堆按 Frame In Flight 独立分配，避免双帧在飞时 CPU 覆写仍被引用的描述符。
- **Stage 7 验收**：Debug/Release `/W4` 零警告零错误；Debug `ctest` 86/86、Release `ctest` 86/86 全部通过（含 3 项 RenderGraph 单元测试与 5 项 GPU A/B 像素回读集成测试）；Debug Layer + GPU-Based Validation 0 错误 / 0 警告；Editor/Runtime × Debug/Release 实机启动、两次 Resize、`WM_CLOSE` 退出码 0，日志 0 `[ERROR]`/0 `[WARN]`。
- **已实现（程序化庄园模型渲染）**：`ManorGeometry` 纯 CPU 几何生成器提供盒体/圆柱/圆锥/山墙屋顶等图元与自动正面绕序校验，按 9 个材质槽（石灰岩、板岩屋顶、砂岩线脚、深色木、窗玻璃、草地、碎石、绿篱、发光灯笼）合并输出约 19,920 顶点 / 6,640 三角形；`ManorScene` 负责 GPU 上传、PBR 材质实例化与帧装配（主楼、双翼、柱廊、烟囱、窗格、台阶、栏杆、绿篱、柏树、灯笼及 Sun/Point/Spot 灯光）；`ShaderCompiler::CompileFile` 增加按文件+入口+目标的字节码缓存避免多材质重复 DXC 编译；Editor/Runtime 默认展示庄园，支持 `--scene=stage6` 回退到 Stage 6 数据驱动场景；后续已启用 4×2048 自适应偏置 CSM 与侧向斜射阳光，详见下方方向光阴影修复条目。
- **程序化庄园验收**：新增 3 项几何单元测试（全三角形正面绕序/单位法线/切线、材质槽与包围盒）与 2 项 GPU 集成测试（延迟 HDR 多帧、前向与前向 HDR 路径）；Debug/Release `ctest` 91/91 全部通过，Debug Layer + GPU-Based Validation 0 错误 / 0 警告。
- **已实现（真实 glTF 庄园资产导入，庄园渲染里程碑第 2 步）**：`GLTFImporter` 支持 GLB / data URI 内嵌纹理（`aiTexture` → `ImportedSceneData::Textures` 编码字节与 `embedded://` 逻辑路径）；PBR 管线新增 t8 `BaseColorMap` 与 s4 wrap sampler，与 `BaseColorFactor` 相乘，forward 与 GBuffer 两条路径一致，并按渲染项分配独立描述符避免同命令列表覆写竞态；`SceneRenderer::PopulateGltfScene` 纯 CPU 通过 `AssetManager` 导入 glTF 节点层级、submesh 与材质资源（含外置/内嵌贴图路径归一），`ImportGltfScene` 同步 GPU 资源，`ResolveMesh` 按需加载 `path#mesh.submesh` 子网格；`SceneRenderer::ResolveTexture` 延迟解码内嵌纹理并缓存。可复现工具 `Tools/GenerateManorTextures.py`（12 张 PBR PNG）、`Tools/ManorAssetGenerator`（导出 `Content/Models/ManorEstate.gltf` 与 `ManorEstate.glb`，右手系转换 + 绕序翻转）与 `Tools/ManorSceneBuilder`（生成 `Content/Scenes/ManorEstate.scene.json`）。Editor/Runtime 默认走 `AssetManager → SceneSerializer → SceneRenderer` 渲染真实 glTF 庄园，支持 `--scene=procedural`、`--scene=stage6` 回退。
- **真实 glTF 庄园验收**：新增 2 项 glTF 导入单元测试（外置 glTF 网格/材质/层级与 GLB 内嵌 PNG 提取解码）与 3 项 GPU 集成测试（真实 glTF 场景像素、场景序列化往返 0 像素差异、BaseColor 贴图 A/B、GLB 内嵌贴图场景渲染）；Debug/Release `ctest` 96/96 全部通过，Debug Layer + GPU-Based Validation 0 错误 / 0 警告。
- **已实现（Stage 8 · Animation）**：独立 `AetherAnimation` 模块提供 `Bone`、`Skeleton`（逆绑定矩阵/全局姿态/蒙皮矩阵）、`AnimationClip`（TRS 关键帧二分采样与 Slerp）、`AnimationController`（播放控制、cross-fade 交叉淡化与循环）、`Skinning.h` 线性混合蒙皮（JOINTS_0/WEIGHTS_0 四权重，变形位置/法线/切线）；`GLTFImporter` 导入 glTF `aiBone`/`aiVertexWeight`/`aiAnimationChannel` 到 `ImportedSceneData`；`AnimationSystem` 通过 `AnimationComponent` 的 `#skeleton.N` / `#clip.N` 数据驱动路径注册控制器，CPU 蒙皮后经 `Mesh::UpdateVertices` 单调 fence 上传 GPU；`Tools/GenerateAnimatedBanner.py` 生成真实骨骼蒙皮旗帜 `Content/Models/AnimatedBanner.gltf`（2 骨骼、2 片段）。
- **已实现（Stage 8 · Audio）**：独立 `AetherAudio` 模块基于 miniaudio 单头文件实现 `AudioDevice`（`ma_engine`、Listener、主音量、无输出设备时 null backend 回退）、`AudioSource`（WAV 加载、3D 空间化、距离衰减模型、cone、循环）与 `AudioSystem`（从 `Scene::World` 同步 Listener 与各发射器世界变换，按 Content 根解析相对音频路径并缓存失败路径避免逐帧刷屏）；`AudioListenerComponent` / `AudioSourceComponent` 支持序列化；`Tools/GenerateManorAudio.py` 生成 `ManorWind` / `ManorFountain` / `ManorBirds` / `ManorBell` 4 段程序化 WAV。
- **已实现（Stage 8 · Physics）**：独立 `AetherPhysics` 模块基于 Jolt Physics 5.3.0（MIT），PIMPL 隔离 Jolt 头文件；`PhysicsWorld` 支持 Box/Sphere/Capsule/Mesh 形状、Static/Dynamic/Kinematic、Sensor、摩擦力/弹性/质量覆盖、ContactListener/BodyActivationListener 事件队列、`RayCast`、`ApplyImpulse`；引擎左手系与 Jolt 右手系通过 Z 轴镜像转换；`PhysicsComponent` 支持序列化；Jolt Trace/Assert 重定向到引擎日志。
- **已实现（Stage 8 · 庄园整合）**：`Content/Scenes/ManorEstate.scene.json` 扩展为 45 实体 / 40 资产记录，在真实 glTF 庄园基础上挂接骨骼蒙皮旗帜动画、地面/主楼静态碰撞体、入口 Trigger Sensor、3 个庭院动态刚体球体、4 个 3D 空间音源与相机驱动的 AudioListener；Editor/Runtime 在 `OnInit` 初始化三套系统，逐帧 `PhysicsWorld::Step → AnimationSystem::Tick → AudioSystem::SyncWorld → SceneRenderer::BuildFrame → Renderer::RenderFrame`，关闭时按相反顺序释放。
- **Stage 8 验收**：Debug/Release `/W4` 零警告零错误；Debug `ctest` 111/111、Release `ctest` 111/111 全部通过（新增 3 项 Jolt 单元测试、Stage 8 动画 GPU 集成测试与完整庄园三系统联动 GPU 集成测试）；Debug Layer + GPU-Based Validation 0 错误 / 0 警告；Editor/Runtime × Debug/Release × 三种场景模式启动、两次 Resize、`WM_CLOSE` 退出码 0，日志 0 `[ERROR]`/0 `[WARN]`。
- **已实现（大尺度建筑方向光阴影修复）**：`CascadeShadowMap` 记录每级级联的世界纹素尺寸 `WorldPerTexel` 与光空间深度范围 `DepthRanges` 并传入 `FrameConstants::CascadeTexelInfo[4]`；法线偏移按 `worldPerTexel × NormalBiasTexels / max(dot(geomN, dirL), 0.35)` 自适应缩放，深度偏置按 `DepthBiasTexels × worldPerTexel / depthRange` 缩放，forward 与 deferred 均改用几何法线（deferred 由邻域深度重建）避免法线贴图扰动导致自阴影；新增可配置 `ShadowStrength`。庄园启用 4×2048 CSM（MaxDistance 48、NormalBiasTexels 1.5、DepthBiasTexels 2.5、ShadowStrength 0.65）并将太阳改为侧向斜射 `travel=(-0.759,-0.375,0.532)` 以绕过 8.5m 深挑檐，保留真实檐口与柱侧投影。新增 GPU 回归测试 `DirectionalShadowsPreserveLargeFacadeVisibility`。验收：Debug/Release `/W4` 零警告、`ctest` 113/113、12 组持续渲染冒烟 12/12、Debug Layer 0 错误。
- **已实现（Stage 9 · Editor UI）**：新增 `AetherEditorUI`（`Editor/UI/EditorState.cpp`、`ImGuiRenderer.cpp`、`EditorUI.cpp`）与固定版本 Dear ImGui 1.92.2b；`ImGuiRenderer` 通过 `RHIContext` 创建 32 槽 shader-visible SRV 堆并接入 Win32/DX12 后端，`Win32Window::SetWndProcHook` 让 ImGui 截获消息同时保留引擎输入，`RHIContext::SetFrameOverlay` 在命令列表关闭前叠加 ImGui DrawData，`Log::AddSink` 把引擎日志实时送入 Console。`EditorState` 为 CPU-only 交互逻辑（屏幕射线/投影、AABB 拾取、Gizmo 命中与 Translate/Rotate/Scale 拖拽、实体创建删除、Console 环形缓冲、资产枚举），`EditorUI` 提供 Main Menu（File Save/Save As/Load、Edit Play/Stop/Gizmo 模式、View 面板开关）、Toolbar（FPS/帧时间/实体数）、Scene Hierarchy、Inspector（Name/Transform/MeshRenderer/材质编辑器/Light/Camera/Physics/Animation/Audio）、Asset Browser（场景加载与 glTF 导入）、Console 与视口 AABB/XYZ 轴 Gizmo 叠加；`Renderer::WaitForGPU` 与 `SceneRenderer::GetMaterial`/`UpdateMaterialParameters`/`GetMesh` 支持 PBR 参数热更新并同步至序列化材质资源。Editor 默认处于编辑模式（冻结动画/物理/音频模拟），点击 Play 恢复 Stage 8 每帧系统更新；DPI 感知与按 `DisplaySize.y / 900` 缩放的字体/面板尺寸适配高分辨率显示器。
- **Stage 9 验收**：Debug/Release `/W4` 零警告零错误；Debug `ctest` 119/119、Release `ctest` 119/119 全部通过（新增 6 项 `Stage9EditorStateTests`）；Debug Layer + GPU-Based Validation 0 错误 / 0 警告；实机最大化鼠标交互验证层级选择、视口拾取、XYZ Gizmo 拖动、Play/Stop、模式切换与 Console 日志，Editor/Runtime × Debug/Release × 三种场景模式持续渲染冒烟 12/12。
- **已实现（Stage 10 · GameProject / GameConfig）**：`Runtime/Game/GameProject.h/.cpp` 与 `GameConfig.h/.cpp` 提供数据驱动的游戏项目描述（`GameProject.json`：名称/版本、Content 根、默认场景、脚本列表、窗口/渲染/物理/输入映射与自定义 properties），复用自研 `JsonValue` 解析与确定性序列化，支持 `--width`/`--height`/`--title`/`--exposure` 命令行覆盖与 `--project` 显式指定；`InputActionMap` 将语义动作映射到 Win32 键码或鼠标按钮，供 Runtime 与 Lua 共享。
- **已实现（Stage 10 · AetherScripting）**：固定版本 Lua 5.4.7 静态库 + PIMPL 隔离的 `ScriptRuntime`，支持 `OnStart` / `OnUpdate(dt)` / `OnEvent(name, payload)` / `OnStop` / `OnScriptReloaded(path)` 生命周期钩子；`engine` 全局表暴露 `log`、`get_config`、`get_time`、`entity_count`、`find_entity`、`get/set_position`、`get/set_rotation`、`apply_impulse`、`input_pressed`、`emit_event`；按文件修改时间检测并热重载脚本，编译错误不破坏既有状态。工程自带示例 `GameProject.json` 与 `Content/Scripts/ManorEstateDemo.lua` 验证完整链路（属引擎示例，非游戏内容）。
- **已实现（Stage 10 · 独立 Runtime 与打包）**：`AetherRuntime` 按 `--project` → 可执行文件旁 `GameProject.json` → 祖先目录搜索的顺序加载游戏项目，应用渲染/物理/输入配置并驱动完整 Game Loop；`ShaderCompiler::SetShaderRoot` 支持可重定位的 `Shaders` 目录，启动时优先加载可执行文件旁的 `dxcompiler.dll`（含 `dxil.dll`），使打包结果脱离源码树与构建目录。`Tools/GamePackager`（`AetherGamePackager.exe`）复制 Runtime、DXC、着色器、Content 与项目描述，生成带 FNV-1a 文件校验的 `manifest.json`，`--verify` 可校验完整性；打包目录双击 `AetherRuntime.exe` 即可独立运行，无需启动 Editor。
- **Stage 10 验收**：新增 `Stage10GameProjectTests`（5 项）与 `Stage10ScriptingTests`（3 项）；Debug/Release `/W4` 零警告零错误；Debug/Release `ctest` 127/127 全部通过；Debug Layer + GPU-Based Validation 0 错误/0 警告；12 组 Editor/Runtime × Debug/Release × 三种场景模式，加上 Debug/Release 打包独立运行、显式项目覆盖、`--no-scripts`、非法项目失败与 Lua 热重载共 17/17 冒烟通过。
- **已实现（Stage 11 · 大气散射与体积雾）**：`AtmosphereFog.hlsl` + `ModernPipeline::AtmosphereFog` 渲染图通道实现 Rayleigh/Mie 单散射天空（Chapman 空气质量、Henyey-Greenstein 前向散射、太阳盘与地平线暖光）、空气透视与指数高度体积雾（TAA 抖动光线步进，能量守恒积分）；`PostCommon.hlsl` 加入电影级 split toning（暖高光/冷阴影）与胶片 S 曲线。全部参数可通过 `GameProject.json` 的 `render` 段独立开关与调节（`atmosphere`、`volumetricFog`、`fogDensity`、`fogAnisotropy`、`fogStepCount`、`aerialPerspective`、`skyIntensity`、`highlightWarmth`、`shadowCoolness`、`filmicContrast`、`sunDirection`），按设备能力关闭时完全回退到 Stage 10 管线。
- **Stage 11 第一批验收**：新增 `Stage11AtmosphereTests`（3 项：默认 opt-in 与常量布局、GameConfig 往返与步数钳制、RenderGraph 依赖与读写 hazard）；Debug/Release `/W4` 零警告零错误；Debug/Release `ctest` 130/130 全部通过；Debug Layer + GPU-Based Validation 0 错误/0 警告；17/17 冒烟通过（含 Debug/Release 打包目录从非工程目录独立运行）。
- **已实现（Stage 11 · 镜头效果：Motion Blur 与 Depth of Field）**：`MotionBlur.hlsl` 从深度重建当前像素世界坐标并用 `PrevViewProjection` 重投影得到屏幕速度，沿快门方向做 9 抽样三角权重累积（含天空远平面速度与最大速度钳制）；`DepthOfField.hlsl` 按重建视距与焦点/焦外范围计算 Circle of Confusion，使用 16 抽样黄金角螺旋 + 深度感知权重做散景聚集，避免锐利前景污染虚化背景。两通道位于 TAA 之后、`PostFinal` 之前，各自写入独立 HDR 纹理并纳入 `RenderGraph` 依赖与屏障；`PostConstants::Params8/9`（总长 432 B）传参，`Stage7Config` 与 `GameConfig::Render` 同步支持 `motionBlur`、`motionBlurStrength`、`motionBlurMaxVelocity`、`depthOfField`、`dofFocusDistance`、`dofFocusRange`、`dofMaxBlurRadius`、`dofStrength`，全部默认关闭 opt-in，关闭时完全回退此前管线。
- **Stage 11 第二批验收**：新增 `Stage11AtmosphereTests` 2 项（镜头参数默认 opt-in 与常量布局、RenderGraph 依赖链）与 `Stage11CinematicTests` 3 项 GPU 像素回读（静态相机无模糊 vs 相机运动产生模糊、焦外背景边缘对比下降而焦内前景保持锐利、大气+体积雾+TAA+Bloom+MB+DOF 全链路 0 Debug Layer 错误）；Debug/Release `/W4` 零警告零错误；Debug/Release `ctest` 135/135 全部通过。
- **已实现（Stage 11 · 阳光光柱 / God Rays）**：`LightShafts.hlsl` 与 `ModernPipeline::PassIndex::LightShafts` 位于 `AtmosphereFog` 之后、`BloomBright` 之前，从每像素向投影太阳位置做 24 步径向步进，以深度缓冲天空掩码累积遮挡物间隙透出的暖色散射光；太阳屏幕 UV 与朝向可见度由 `ViewProjection` 与主光方向自动计算，太阳位于相机背后或离屏过远时平滑淡出。`PostConstants::Params10/11`（总长 464 B）传参，`Stage7Config` 与 `GameConfig::Render` 同步支持 `sunShafts`、`sunShaftsStrength`、`sunShaftsDensity`、`sunShaftsDecay`，默认关闭 opt-in；关闭时不插入该通道。
- **Stage 11 第三批验收**：新增 `Stage11AtmosphereTests` 1 项（LightShafts RenderGraph 依赖与读写 hazard）与 `Stage11CinematicTests` 1 项 GPU 像素回读（逆光遮挡物下开启光柱显著提升画面亮度且 0 Debug Layer 错误）；Debug/Release `/W4` 零警告零错误；Debug/Release `ctest` 137/137 全部通过；17/17 冒烟与 Debug/Release 打包清单校验通过。
- **已实现（Stage 11 · 高质量阴影与 CSM 遮挡体积光柱）**：`PBR.hlsl` 的 `SampleCascadeShadow` 新增 PCSS 可变半影（8 tap 泊松盘 blocker search + 12 tap 可变半径 PCF，按接收面到遮挡物的距离缩放半影，`g_CascadeBiasParams.w > 0` 启用，0 回退原固定 3x3 硬件 PCF），并新增 s5 point clamp 静态采样器；`AtmosphereFog.hlsl` 绑定 `g_CascadeShadowMaps` 并在体积雾步进的每个样本点按 CSM 查询太阳可见度，使直射散射被建筑/树木真实遮挡形成 3D 体积光柱（5 tap 比较采样 + 世界尺度偏置 + 剩余环境散射），与屏幕空间 `LightShafts` 互补。`AtmosphereConstants` 扩至 432 B，`Stage7Config` 与 `GameConfig::Render` 同步支持 `cascadeCount`、`cascadeResolution`、`cascadeMaxDistance`、`pcssMaxPenumbraTexels`、`volumetricShafts`、`volumetricShaftsShadowStrength`、`volumetricShaftsBoost`，示例项目启用 4 级 2048 CSM / PCSS 3.5 / 24 步体积光柱，全部默认关闭 opt-in。
- **Stage 11 第四批验收**：新增 `Stage11CinematicTests` 2 项 GPU 像素回读（PCSS 开启后抬起遮挡物产生可见半影软化、CSM 遮挡体积光柱使直射雾区增亮而阴影雾区变暗且去除遮挡后进一步增亮），全部 0 Debug Layer 错误；Debug/Release `/W4` 零警告零错误；Debug/Release `ctest` 139/139 全部通过；17/17 冒烟与 Debug/Release 打包清单校验通过。
- **已实现（Stage 11 · 性能统计与 GPU 计时 / 11.4）**：`Core/Profiling/PerformanceStats` 持续记录 CPU/GPU Frame Time（当前值、120 帧均值与 P95）、FPS、Draw Calls、Triangle Count、GPU Memory（本设备 committed 资源与适配器显存）、Resource Loading Time 与 Shader Compilation Time；`RHITimestampQuery` + `D3D12TimestampQuery` 用 D3D12 单值 timestamp query 在每帧起止写入并 `ResolveQueryData` 到按帧独立的 READBACK buffer，由 `RHIContext` 在 fence 完成后非阻塞回读（GPU 计时覆盖阴影 pre-pass、主渲染、后处理与 Editor overlay，不支持时降级为 N/A）；`RHICommandList` 按 Draw/DrawIndexed 累计 Draw Call 与三角形，`D3D12Device` 借助共享 `GpuMemoryTracker` 追踪 buffer/texture 实际分配字节。Editor 新增 View → Performance 面板（含 CPU/GPU 帧时间曲线与重置按钮，支持 `--stats` 启动即展开），工具栏同步显示简要摘要。
- **Stage 11 第五批验收**：新增 `Stage11PerformanceTests` 5 项单元测试与 `Stage11PerformanceIntegration` 1 项 GPU 集成测试（timestamp 回读、Draw Call/三角形计数、显存分配与释放归零、0 Debug Layer 错误）；Debug/Release `/W4` 零警告零错误；Debug/Release `ctest` 145/145 全部通过；12/12 + 17/17 冒烟全通过；Debug Editor 实机性能面板读数正常（约 147 FPS、CPU 6.59 ms、GPU 4.87 ms、264 Draws、172K 三角形、163.5 MB / 11997 MB 显存、11 次资源加载 86.53 ms、26 次着色器编译 539.58 ms）。
- **已实现（Stage 11 · 固定场景基准图回归 / 11.3）**：`Tests/IntegrationTests/AtmosphereGoldenScene.h` 定义固定分辨率（320×240）、固定 10:00 AM 太阳光源、固定几何/材质、固定 4 帧预热的两个机位（逆光大气机位 `AtmosphereGolden.png` 与受影板阴影机位 `ShadowGolden.png`），`AetherRenderBaseline.exe` 提供 `--capture`/`--compare`/`--preset` 与 PNG 保存/读取（`ImageCodec` 基于 DirectXTex WIC）；`Core/Imaging/ImageDiff` 用 MAE、P95/P99、离群像素比例做容差判定（默认 MAE≤1、P95≤6、离群≤0.5%），容纳 GPU/驱动/浮点合理误差而非逐像素严格相等，同时能检出大气、太阳光柱、体积雾、CSM 阴影与曝光回归。
- **Stage 11 第六批验收**：新增 `Stage11RenderRegressionTests` 6 项单元测试（差异指标与容差、PNG 往返）与 2 项 GPU 集成测试（双机位基准图匹配、8 类氛围回归扰动检出）；Debug/Release `/W4` 零警告零错误；Debug/Release `ctest` 153/153 全部通过；Debug 捕获的基准图在 Debug/Release 工具下均为 MAE=0，0 Debug Layer 错误。
- **Planned**：Stage 11 其余功能（Ray Tracing、Global Illumination、GPU Culling、GPU Driven Rendering、大规模场景优化、资源 Streaming 与内存优化）。

Editor 操作：菜单/工具栏与面板交互（Hierarchy 选择、Inspector 编辑、Asset Browser 加载、Play/Stop、Gizmo 模式），视口 LMB 拾取/拖拽 Gizmo，WASD/方向键移动、Q/E 升降、RMB 拖动转视角，关闭窗口退出。Runtime 操作：默认加载 `GameProject.json` 指定游戏项目；WASD/方向键移动，Q/E 升降，按住鼠标左键或右键拖动转视角，F 触发 Lua `Interact` 事件，Esc 或关闭窗口退出。可用参数：`--project=<path>`、`--scene=<path|stage6|procedural>`、`--content=<dir>`、`--shaders=<dir>`、`--script=<path>`、`--no-scripts`、`--width=N`、`--height=N`、`--title=...`、`--exposure=N`、`--stats`（Editor 启动即展开 Performance 面板）。打包：`AetherGamePackager.exe --project=GameProject.json --out=Build/Packages/<GameName> [--verify]`。基准图回归：`AetherRenderBaseline.exe --capture [--preset=atmosphere|shadow]` 更新 `Tests/Baselines/*.png`，`AetherRenderBaseline.exe --compare [--preset=...]` 与基准图做容差对比（超容差返回非 0）。

未实现功能一律标注为 Planned，详见 `Docs/Architecture/OverallArchitecture.md`。

## 规范来源

项目总体设计与 Agent 执行规范见 `C:\Users\ASUS\Desktop\项目文档.txt`（只读参考）。
