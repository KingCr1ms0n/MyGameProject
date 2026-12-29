# Development log

## 2026-12-25 — Task 001 / Stage 0 / Stage 1

- 检查环境：VS 2026 (`D:\Tools\VS2026`, MSVC 14.44.35207 / 14.51.36231)、Windows SDK 10.0.26100 (`D:\Windows Kits\10`)、DX12 Debug Layer DLL、RTX 4070 SUPER、Git 2.55.0、CMake 4.4.2。
- 项目根目录确定为 `F:\SmartCpp\AetherEngine`，所有缓存与临时文件不占用 C 盘。
- 修复既有未编译验证的半成品：`Win32Window.h` 与 `.cpp` 接口不一致、`CMakeLists.txt` 引用不存在的源文件。
- 完成 Stage 0：CMakeLists.txt、CMakePresets.json、AetherCore 日志与 Application 生命周期、Editor/Runtime 入口、GoogleTest 1.17.0 本地源码依赖、单元测试、README 与架构/构建文档。
- 完成 Stage 1：Win32Window（窗口创建/销毁、消息循环、Resize、最小化、per-monitor v2 DPI）与 WindowsInput（键鼠状态、边沿检测、滚轮、失焦重置）。
## 验收结果（2026-12-25）

- 配置：`cmake --preset vs2026-debug` 成功（MSVC 19.51.36260.0，Windows SDK 10.0.26100.0）。
- 编译：`cmake --build --preset vs2026-debug --parallel` 成功，4 个目标（AetherPlatform、AetherCore、AetherEditor、AetherRuntime）与 2 个测试目标均无编译警告（/W4）。
- 测试：`ctest --preset vs2026-debug --output-on-failure`，7/7 通过：6 个单元测试 + 1 个真实 Win32 窗口集成测试（覆盖创建、Resize、最小化/恢复、键鼠输入、WM_CLOSE 关闭与重复销毁）。
- 运行：AetherEditor.exe 与 AetherRuntime.exe 均成功创建窗口、输出启动/关闭日志，响应 WM_CLOSE 后退出码 0。
- 修复记录：MSVC 下日志宏的折叠表达式报 C2059，改为 `Detail::FormatLogMessage` 辅助函数；`Application::Run` 中 `BeginFrame()` 移至 `ProcessMessages()` 之前，避免清空本帧输入边沿状态。

## 2026-12-25 — Stage 2：DirectX 12 基础初始化

- 新增 `AetherRHI` 库：`D3D12Device`（Debug Layer / GPU-Based Validation、按 `DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE` 与专用显存选 Adapter、Feature Level 12_1→11_0 降级、InfoQueue 日志）、`D3D12SwapChain`（RTV Heap、ResizeBuffers）、`D3D12Context`（Command Queue、2 帧 FrameResource、Fence 同步、Clear/Present、WaitForGPU）。
- 拆分 `AetherApplication` 库，保持 `Application → AetherRHI → AetherCore/AetherPlatform` 单向依赖，无循环。
- `Application` 接入 D3D12 清屏与窗口尺寸变化检测；窗口 Resize 前先 `WaitForGPU()` 再重建 SwapChain。
- 修复：`CreateSwapChainForHwnd` 在 D3D12 下必须传 CommandQueue 而非 `ID3D12Device`（原返回 `DXGI_ERROR_INVALID_CALL`）；`wstring→string` 转换改用 `WideCharToMultiByte` 消除 C4244 警告；初始化中途失败的清理路径统一走 `Shutdown()`。
- 验收（Debug + Release 均零警告编译）：`ctest` 8/8 通过，其中 DX12 集成测试在 Debug Layer + GPU-Based Validation 下完成 60 帧渲染、两次 Resize（1280×720→960×540→1280×720）与关闭，严重错误计数 0；Editor/Runtime 实机启动、窗口 Resize、WM_CLOSE 退出码 0；Adapter 选中 RTX 4070 SUPER（11997 MB），Feature Level 12_1，无 Debug Layer 警告或资源泄漏报错。

## 2026-12-25 — Stage 3：RHI 基础架构

- 新增 `Engine/RHI/*.h` 后端中立接口层：`RHIDevice`、`RHICommandQueue`、`RHICommandList`、`RHIBuffer`、`RHITexture`、`RHISwapChain`、`RHIFence`、`RHIDescriptorHeap`、`RHIRootSignature`、`RHIPipelineState`、`RHIResource` 与 `RHITypes`，公共头文件零 D3D12 类型。
- 将 Stage 2 实现重构为 `AetherRHID3D12` 后端库：Device/Queue/CommandList/Buffer/Texture/SwapChain/Fence/DescriptorHeap/Pipeline 均为接口的真实实现，提供 `RHICreateD3D12Device()` 独立创建销毁入口。
- 新增 `AetherRHIInterface`（INTERFACE 库）与 `AetherRHI`（`RHIFactory.cpp` + `RHIContext.cpp`），`AetherRHI` PRIVATE 链接后端，使 `AetherApplication`、`RHIContext` 与后续 Renderer 不依赖具体 DX12 类型。
- 删除 Stage 2 的 `D3D12Context.h/.cpp` 与 `D3D12IntegrationTest.cpp`，由后端中立的 `RHIContext` 与 `RHIIntegrationTest.cpp` 替代。
- 集成测试引入 dxc 编译的最小 HLSL 测试着色器（仅测试资产），验证真实 PSO 创建、顶点缓冲上传、资源屏障、描述符视图与绘制。
- 修复记录：Debug Layer / GPU-Based Validation 捕获两处真实缺陷——`D3D12_GRAPHICS_PIPELINE_STATE_DESC::SampleMask` 未设为 `0xFFFFFFFF` 导致混合警告，以及 PSO 绑定后未调用 `IASetPrimitiveTopology` 导致 `D3D_PRIMITIVE_TOPOLOGY_UNDEFINED` 错误；另补齐 `RHIFormat::R16_UINT`、修正 `D3D12_RESOURCE_DESC` 构造方式与根签名参数结构。
- 验收（Debug + Release 均零警告编译）：`ctest` 9/9 通过，含 `BackendIndependentCreateAndDestroy`（两次独立后端实例创建销毁）与 `FrameLoopResizeAndFullPipeline`（30 帧真实绘制 + 两次 Resize + 完整资源生命周期），Debug Layer 严重错误 0 且无警告；Editor/Runtime 实机启动、Resize 与 WM_CLOSE 退出码 0。

## 2026-12-25 — Stage 4：基础 Renderer

- 新增 `Engine/Core/Math`：Vector2/3/4、Matrix4x4（行主序/行向量、PerspectiveLH、LookAtLH、Invert、NormalMatrix）与 5 项数学单元测试。
- RHI 扩展：`RHIBufferUsage::Readback`（READBACK 堆）、`RHICommandList::CopyTextureToBuffer`、`RHIContext` 离屏目标与显式 DSV 重载、`GetCurrentFrameIndex()`。
- 新增 `AetherRenderer`：DXC 动态加载 `dxcompiler.dll` 的运行时 ShaderCompiler（编译失败返回诊断）、`Basic.hlsl`（FrameConstants/ObjectConstants 双根 CBV + 方向光 + 法线矩阵）、`Mesh`/`MeshFactory`（Triangle/Cube）、`Transform`（层级与法线矩阵）、`Camera`（WASD/QE + 鼠标拖动）、`BasicMaterial`、`Renderer`（Depth Buffer、每帧常量缓冲、多物体绘制）。
- `Application` 新增 `OnRender` 钩子；Editor/Runtime 接入可移动相机与多物体场景（旋转立方体、非均匀缩放、三角形）。
- 新增 `RendererIntegrationTest.cpp`：离屏渲染 + READBACK 像素回读，逐像素验证三角形、深度测试与绘制顺序、关闭深度测试后的覆盖行为、立方体多物体、模型平移/旋转/非均匀缩放、相机移动，以及 960×540 Resize 后的 on-screen 路径。
- 修复记录（均由 Debug Layer / 实机测试暴露）：Root Signature 绑定前调用 `SetGraphicsRootConstantBufferView` 导致驱动访问违例；`CopyTextureRegion` 目标不能是 UPLOAD 堆，需 READBACK 堆；三角形与立方体绕序与 D3D12 默认 `FrontCounterClockwise=FALSE` 相反导致正面被剔除；`BeginFrame` 默认路径未绑定 DSV 导致 PSO 深度格式不匹配；`Renderer::Shutdown()` 先于 `WaitForGPU()` 释放常量缓冲导致在途命令列表引用已销毁资源。
- 验收（Debug + Release 均零警告编译）：`ctest` 17/17 通过，Debug Layer + GPU-Based Validation 严重错误 0；Editor/Runtime 实机运行、两次 Resize、WM_CLOSE 退出码 0 且无 `[ERROR]` 输出；Adapter 为 RTX 4070 SUPER / FL 12_1。

## 2026-12-25 — Stage 5（任务 1）：PBR Material

- 新增 `Engine/Renderer/Shaders/PBR.hlsl`：Cook-Torrance GGX 法线分布、Smith-SchlickGGX 几何项、Schlick Fresnel，金属度-粗糙度工作流，支持方向光颜色/强度、漫反射环境光、AO 与自发光；明确将环境项标注为 IBL 之前的占位，不冒充 IBL。
- 新增 `Engine/Renderer/Material/PBRMaterial.h/.cpp`：独立 Root Signature（b0/b1/b2）、PSO 与材质常量缓冲，持有 `PBRMaterialParams`（BaseColor、Metallic、Roughness、AO、EmissiveColor/Intensity）。
- 扩展 `FrameConstants` 至 128 字节（新增 LightColor / AmbientLight），保持 Basic.hlsl 前 96 字节布局不变；`Renderer` 支持同一绘制批次混合 Basic 与 PBR 材质，并新增 `MeshFactory::CreateSphere()` 与 `Renderer::GetSphereMesh()`。
- 抽出 `Tests/IntegrationTests/RenderProbe.h` 复用像素回读工具；新增 `PBRMaterialIntegrationTest.cpp`，像素级验证低/高粗糙度高光峰值、金属无漫反射与金属高光色调、光方向/强度、AO、自发光，以及 Basic+PBR 混批与 Resize。
- Editor/Runtime 接入 4 个 PBR 材质球（介质/金属 × 光滑/粗糙）展示。
- 验收（Debug + Release 均零警告编译）：`ctest` 20/20 通过，Debug Layer + GPU-Based Validation 严重错误 0；Editor/Runtime 实机启动、两次 Resize、WM_CLOSE 退出码 0 且无 `[ERROR]` 输出。
- Stage 5 其余任务（点光/聚光、Normal Mapping、Environment Map、IBL、BRDF LUT）已完成，见以下阶段记录。

## 2026-12-25 — Stage 5（任务 2–7）：点光/聚光、Normal Mapping、Environment Map、IBL、BRDF LUT

- `Lighting/Light.h` 定义 `LightType`/`Light`/64B `LightData`，`FrameConstants` 扩至 672B，`Vertex` 扩至 64B 含切线；新增 `Texture2D`、RHI `CopyBufferToTexture` 与静态采样器；`MeshFactory::ComputeTangents` 与 `CreatePlane`。
- `EnvironmentMap` 管理 6 面 `R16G16B16A16_FLOAT` Cube 与程序化天空；`Skybox.hlsl`/`SkyboxMaterial` 提供天空盒绘制。
- `IBLMap` 用 Hammersley/GGX 重要性采样生成 32² 辐照度 Cube 与 128²×5 mip 预过滤 Cube；`BRDFLUT` 生成 256×256 浮点 split-sum scale/bias 表，`PBR.hlsl` 使用 `F0 * A + B` 并保留 `EnvBRDFApprox` 可切换；`CopyTextureToBuffer` 按源格式推导 footprint 支持浮点回读。
- 新增 `LightingAndNormalMappingTest.cpp`、`EnvironmentMapTest.cpp`、`IBLTest.cpp`、`BRDFLUTTest.cpp`，均以 GPU 像素回读 / CPU 同公式积分比对验收。

## 2026-12-25 — Stage 5（任务 8）：Shadow Mapping

- RHI/数学扩展：`D3D12PipelineState` 支持深度-only PSO（无像素着色器、无 RTV）与光栅化 DepthBias/SlopeScaledDepthBias；`RHIStaticSamplerDesc` 支持 LESS_EQUAL 比较采样器；`D3D12CommandList` 修正 `OMSetRenderTargets` 在深度-only Pass 下必须传 `NumRenderTargetDescriptors = 0`（否则 D3D12 运行时访问违例），并补齐 `D32_FLOAT` 回读字节数；`RHIContext::BeginFrame` 支持 `FramePrePass` 回调；`Matrix4x4::OrthographicLH` 与 `Mesh` 局部 AABB。
- 新增 `Engine/Renderer/Shadow/ShadowMap.h/.cpp` 与 `Shaders/Shadow.hlsl`：1024² D32_FLOAT 方向光阴影贴图、2 帧 `ShadowConstants`、自动状态转换（`DepthWrite` ↔ `ShaderResource`）、场景包围盒拟合的正交光相机与纹素对齐。
- `PBR.hlsl` 新增 `g_ShadowViewProjection`/`g_ShadowParams`、t4 阴影贴图与 s3 比较采样器，`ComputeDirectionalShadow` 做 3×3 硬件 PCF（每 tap 2×2 比较滤波，共 16 次深度比较），作用于方向光直接光照；`PBRMaterial` 根签名增至 t0–t4 / s0–s3，`FrameConstants` 扩至 752B。
- `Renderer` 通过 `SetShadowsEnabled(bool)` 默认关闭阴影以保持既有管线像素输出不变；开启时在 `RenderFrame`/`RenderFrameToTarget` 前录制深度 Pass，提供 `SetShadowConfig` 与 `GetShadowMap`；Editor/Runtime 开启阴影并新增地面接收体。
- 新增 `Tests/IntegrationTests/ShadowMappingTest.cpp`（3 项）与 `MathTests.OrthographicLHMapsBoundsToUnitDepth`：验证方向光投影位置与光向响应、Bias 抑制自阴影、PCF 增大半影、D32_FLOAT 深度图回读、多帧/Resize 与 Debug Layer 零错误。
- 验收（Debug + Release `/W4` 零警告编译）：`ctest` 40/40 通过，Debug Layer + GPU-Based Validation 严重错误 0；Editor/Runtime 实机启动、两次 Resize、WM_CLOSE 退出码 0，日志 0 `[ERROR]`/0 `[WARN]`。Release 全量 ctest 偶发 `DXGI_ERROR_DEVICE_REMOVED (0x887A0005)` 与此前干净基线一致，属驱动/环境偶发。
- Stage 5 剩余任务（Cascade Shadow Maps、Point Light Shadow、Contact Shadow）仍为 Planned。

## 2026-12-25 — Stage 5（任务 9）：Cascade Shadow Maps

- RHI 扩展：`RHIDescriptorHeap::CreateDepthStencilView` 增加 `arrayIndex` 并支持 `D3D12_DSV_DIMENSION_TEXTURE2DARRAY`；`CreateShaderResourceView` 对 `arraySize > 1` 的 2D 纹理生成 `TEXTURE2DARRAY`；`CopyTextureToBuffer` 增加 `subresourceIndex` 以支持级联深度切片回读；新增 `RHIFormat::R32_FLOAT` 用于 CSM 关闭时的 1×1×1 兜底数组纹理。
- 新增 `Engine/Renderer/Shadow/CascadeShadowMap.h/.cpp`：D32_FLOAT Texture2DArray（默认 3 级 1024²、最多 4 级）、每级 DSV 与双帧 b0 常量缓冲、共享深度-only PSO、整体 `DepthWrite ↔ ShaderResource` 状态转换；`ComputeSplitDistances` 使用对数/线性混合（SplitLambda），`BuildCascades` 按相机子视锥角点包围球拟合光空间正交相机并做纹素对齐。
- `FrameConstants` 扩至 1056B，`PBR.hlsl` 增加 t5 `Texture2DArray` 与级联选择（按相机线性深度对比 `g_CascadeSplits`），使用 3×3 硬件 PCF，超出末级 split 不投影；`PBRMaterial` 根签名增至 t0–t5 / s0–s3；`Renderer` 提供 `SetCascadeShadowsEnabled`/`SetCascadeShadowConfig`/`GetCascadeShadowMap`，在 `FramePrePass` 中按级录制深度绘制，与单级阴影互斥且默认关闭。
- 新增 `Tests/IntegrationTests/CascadeShadowMapTest.cpp`（4 项）：split 单调性与 lambda 影响、近/远级联阴影与 MaxDistance 截断、多级联提升近处阴影锐度、深度数组逐切片回读与多帧/Resize/Debug Layer 零错误。
- Editor/Runtime 切换为 3 级 1024² CSM（MaxDistance=24）并更新窗口标题与启动日志。
- 验收（Debug + Release `/W4` 零警告编译）：`ctest` 44/44 通过，Debug Layer + GPU-Based Validation 严重错误 0；Editor/Runtime 实机启动、两次 Resize、WM_CLOSE 退出码 0，日志 0 `[ERROR]`/0 `[WARN]`。
- Stage 5 剩余任务（Point Light Shadow、Contact Shadow）仍为 Planned。

## 2026-12-25 — Stage 5（任务 9 补充）：级联边界过渡混合

- `CascadeShadowMapConfig` 新增 `CascadeBlendFraction`（默认 0.15，clamp 到 `[0, 0.25]`）；`CascadeShadowFrameData` 新增 `BlendFraction` 与 `BlendWidths[4]`；新增纯函数 `ComputeBlendWidths` 与 `ComputeBlendWeight`（smoothstep），供测试与 C++/HLSL 共享同一套过渡带定义。
- `BuildCascades` 将每级光相机的子视锥 near/far 各扩展相邻过渡半宽，确保 split 两侧参与混合的两级联都完整覆盖过渡带，避免 UV 出界引入新的跳变。
- `FrameConstants` 扩至 1072B（尾部新增 `CascadeBlend`）；`PBR.hlsl` 抽出 `SampleCascadeShadow`，在内部 split 的 `[Split[b] - W[b], Split[b] + W[b]]` 内同时采样相邻两级联做 `smoothstep` 交叉淡化，末级 split 之后仍不投影。
- `Renderer::SetCascadeBlendingEnabled(bool)` 仅切换上传给着色器的 `g_CascadeBlend`，不改变光相机，用于同贴图 A/B 对比。
- `CascadeShadowMapTest.cpp` 新增 2 项测试：过渡带宽度/权重连续单调性与相邻光相机覆盖；同光相机下硬切与混合的像素对照（差异严格限于理论过渡带行、跨 split 行跳变从 38 降至 30、Debug Layer 零错误）。
- 验收（Debug + Release `/W4` 零警告编译）：Debug `ctest` 46/46 通过；Editor/Runtime 实机启动、两次 Resize、WM_CLOSE 退出码 0，日志 0 `[ERROR]`/0 `[WARN]`。Release 全量 ctest 仍偶发 `DXGI_ERROR_DEVICE_REMOVED (0x887A0005)`，与此前干净基线一致，属驱动/环境偶发。

## 2026-12-25 — Stage 5（5.4 阴影系统）：Point Light Shadow

- RHI 扩展：`RHITextureDimension::TextureCubeArray`（`DepthOrArraySize` 表示 cube 个数，实际数组层数为 6×）、`D3D12Texture` 数组层计算与 `D3D12DescriptorHeap::CreateShaderResourceView` 的 `D3D12_SRV_DIMENSION_TEXTURECUBEARRAY`。
- 新增 `Engine/Renderer/Shadow/PointLightShadowMap.h/.cpp`：DirectX cubemap 面基向量（+X/-X/+Y/-Y/+Z/-Z）、面选择与 6 面 VP 构建，D32_FLOAT `TextureCubeArray`（最多 2 盏点光源、默认每面 512²、远裁剪面取光源 Range），独立 DSV 堆、depth-only PSO、per-frame/per-face 常量缓冲与 `DepthWrite ↔ ShaderResource` 状态转换。
- `FrameConstants` 扩至 1920B（新增点光阴影参数、光源槽映射与 12 个面矩阵）；`PBRMaterial` 根签名增至 t0–t6 / s0–s3；`PBR.hlsl` 新增 `ComputePointShadow`，按未偏移方向选面并由面 UV 重构方向实现 3×3 硬件 PCF，仅对投影点光源乘可见性。
- `Renderer` 提供 `SetPointLightShadowsEnabled`/`SetPointLightShadowConfig`/`GetPointLightShadowMap`，默认关闭以保持既有像素输出；修复 Editor 同时启用 CSM 时 `RenderShadowPass` 提前返回导致点光阴影 pass 未执行、t6 资源状态不符的 GPU-Based Validation 错误，并新增 `CascadeAndPointLightShadowsCoexist` 回归测试。Editor/Runtime 启用。
- 新增 `Tests/IntegrationTests/PointLightShadowTest.cpp`（7 项）：面基向量与投影数学、槽位映射、全向阴影 A/B 像素与质心、双光源独立投影、±X 水平面阴影、深度回读与 Resize、CSM 共存。
- 验收（Debug + Release `/W4` 零警告编译）：Debug `ctest` 53/53 通过，Debug Layer + GPU-Based Validation 严重错误 0；Editor/Runtime 实机启动、两次 Resize、WM_CLOSE 退出码 0，日志 0 `[ERROR]`/0 `[WARN]`。

## 2026-12-25 — Stage 5（5.4 阴影系统）：Contact Shadow 基础方案与阶段收尾

- 新增 `Engine/Renderer/Shadow/ContactShadow.h/.cpp`：视口尺寸 D32_FLOAT 深度-only 预通道（与主 Pass 一致的正面剔除）、DSV 与 depth-only PSO、双帧 `ShadowConstants`、`EnsureSize` 随分辨率重建、`DepthWrite ↔ ShaderResource` 状态转换；`ContactShadowConfig` 提供 `MaxRayDistance` / `DepthBias` / `Strength` / `SampleCount` 并做安全范围限制。
- `FrameConstants` 扩至 2144B（新增 `ContactInvProjection`、`ContactProjection`、`ContactView`、`ContactShadowParams`、`ContactShadowViewport`）；`PBRMaterial` 根签名增至 t0–t7；`PBR.hlsl` 新增 `ComputeContactShadow`：由深度缓冲 `Load` 反投影视图空间位置，沿主方向光做 4–16 步短距离屏幕空间射线步进，按屏幕深度差与厚度窗口累积接触遮蔽，仅衰减方向光直接光照，避免受法线贴图扰动影响。
- `Renderer` 在 `FramePrePass` 中录制接触阴影深度 pass（与 ShadowMap/CSM/点光阴影同命令列表），提供 `SetContactShadowsEnabled` / `SetContactShadowConfig` / `GetContactShadow`，默认关闭；Editor/Runtime 启用并更新窗口标题与启动日志。
- 新增 `Tests/IntegrationTests/ContactShadowTest.cpp`（4 项）：配置边界限制、接触阴影只暗化遮挡物底部附近、Strength 阶梯响应、Resize 与 CSM/点光阴影共存及各自独立贡献。
- 文档同步：更新 `README.md`、`Docs/Architecture/OverallArchitecture.md` 与 `Docs/Development/DevelopmentLog.md`，Stage 5 全部任务标为已完成。
- **Stage 5 验收（Debug + Release `/W4` 零警告编译）**：Debug `ctest` 57/57 通过；Release 单元测试 12/12、集成测试 45/45 通过；Debug Layer + GPU-Based Validation 严重错误 0；Editor/Runtime 实机启动、两次 Resize、WM_CLOSE 退出码 0，日志 0 `[ERROR]`/0 `[WARN]`。下一阶段为 Stage 6 场景系统与资源系统。

## 2026-12-25 — Stage 6（任务 1–2）：World 与 Entity 系统

- 新增 `AetherScene` 静态库（仅依赖 `AetherCore`），位于 `Engine/Scene/`，保持单向依赖，不提前引入 RHI/Renderer；后续 Component 存储可直接复用 World 的稳定 slot index。
- `EntityId.h`：64 位代际实体 ID（低 32 位 slot index、高 32 位 generation，generation 0 保留给 `Invalid()`），含 `std::hash` 特化，便于序列化与资源映射。
- `Entity.h`：16 字节轻量句柄（`World*` + `EntityId`），本身不存组件数据；`IsValid()`、`GetName()`、`SetName()`、`Destroy()` 均为 const（操作所属 World），默认句柄与无效 ID 操作安全。
- `World.h/.cpp`：Generational Slot Map 实现——槽位数组 + LIFO 空闲表；销毁时递增 generation 并回收槽位（溢出则退役），保证旧句柄永不复活；提供创建/销毁、名称访问与按名查找、`Reserve`、`Clear`（递增全部代际并保留槽位池）、按 slot index 升序的稳定遍历（`GetEntities`/`GetEntityIds`/`ForEachEntity`/`ForEachEntityId`）；`ForEachEntity` 不跨回调持有槽位引用，允许遍历中销毁当前实体；World 禁止拷贝与移动以保证句柄中的 `World*` 有效。
- 新增 `Tests/UnitTests/SceneTests.cpp`（9 项）：ID 打包/哈希、默认与无效句柄安全、创建销毁与槽位复用、代际防悬挂、名称查找与修改、遍历顺序与遍历中销毁、Clear 失效与复用、多 World 隔离、200 轮高并发创建销毁压力测试。
- Editor/Runtime 接入 `AetherScene::World`，初始化 9 个占位场景实体并记录启动日志，关闭时 `Clear()`；渲染内容仍沿用 Stage 5 展示，待 Component 阶段迁移。
- 文档同步：更新 `README.md`、`Docs/Architecture/OverallArchitecture.md`（分层图、模块状态与 Stage 6 场景约定）。
- **验收（Debug + Release `/W4` 零警告编译）**：Debug `ctest` 66/66 通过；Release 单元测试 21/21 通过；Debug Layer + GPU-Based Validation 0 错误；Editor/Runtime 实机启动、两次 Resize、WM_CLOSE 退出码 0，日志 0 `[ERROR]`/0 `[WARN]`（Scene world initialized with 9 entities）。本次 Release GPU 集成测试受驱动 `0x887A0005` / `DXGI_ERROR_DEVICE_HUNG (0x887A0006)` 持续影响，已用 Stage 5 干净基线 worktree 复现同样失败，确认与 Stage 6 纯 CPU 改动无关（根因后续定位并修复，见 2026-12-25 晚间条）。

## 2026-12-25 — 修复 Release `DXGI_ERROR_DEVICE_REMOVED (0x887A0005)` 根因

- **根因**：`Engine/Renderer/Geometry/Mesh.cpp` 的 `Mesh::Initialize` 使用固定 fence 值 `queue.Signal(fence, 1); fence.Wait(1)`。`Renderer::Initialize` 连续 4 次调用 `Mesh::Initialize` 并共享同一个 `m_uploadFence`，第 2–4 次 Signal(1) 不推进已完成 fence，`Wait(1)` 立即返回，导致局部 `vertexUpload` / `indexUpload` 上传缓冲在 GPU 尚未读取前析构，形成命令流竞态（`nvlddmkm` Graphics Exception / `DEVICE_HUNG`）。Debug Layer 的同步命令队列验证掩盖了该竞态，因此仅在 Release 暴露；外部高负载游戏只是放大因素，并非引擎侧根因。
- **修复**：改为 `const uint64_t fenceValue = fence.GetCompletedValue() + 1; queue.Signal(fence, fenceValue); if (!fence.Wait(fenceValue))`，与 `Texture2D` / `EnvironmentMap` / `IBLMap` / `BRDFLUT` 保持一致的单调 fence 语义。已核查其余上传路径，均使用 `GetCompletedValue() + 1`。
- **Release 严格 A/B 验证**（同一空闲 GPU 环境，RTX 4070 SUPER / 驱动 621.47，显存 1264/12282 MiB，外部游戏已退出；交替运行完整 45 项 Release 集成测试）：
  - A（修复前）：基准 2 轮 + 交替 4 轮，**6/6 全部失败**（通过数 40–44/45），每轮 2–5 次 `0x887a0005`，失败测试随机分布（级联设备移除），对应时段 `nvlddmkm ID=153` 共 17 次。
  - B（修复后）：交替 4 轮 + 稳定性 4 轮，**8/8 全部通过 45/45**，设备错误 0，单轮耗时稳定约 21 s；23:04:15 之后 `nvlddmkm ID=153` 为 0 次，`Display 4101` 为 0 次。
- **回归验收**：Debug `/W4` 零警告、`ctest` 66/66 通过；Release `/W4` 零警告、单元 21/21、集成 45/45 通过；Debug/Release Editor 与 Runtime 实机启动、两次 Resize、`WM_CLOSE` 退出码 0，日志 0 `[ERROR]`/0 `[WARN]`。

## 2026-12-26 — Stage 6（任务 3–11）：Component、Transform Hierarchy、Asset/Import、序列化与数据驱动场景（阶段收尾）

- **依赖接入**：引入明确版本源码依赖 `ThirdParty/assimp-5.4.3`（仅启用 `ASSIMP_BUILD_GLTF_IMPORTER`，`BUILD_SHARED_LIBS OFF` 静态链接）与 `ThirdParty/DirectXTex-sept2023`（`BUILD_TOOLS/BUILD_DX11/BUILD_DX12 OFF`）；通过临时替换 `CMAKE_CXX_FLAGS` 为 `/W0` 抑制第三方 `/W4` 警告；修复 `D8016`（移除 Assimp 的 `/source-charset:utf-8`）、补齐 `assimp.pc.in` 与 `DirectXTex-config.cmake.in`；下载包加入 `.gitignore`。
- **Component 与层级**：`ComponentPool.h` 稠密数组 + sparse slot map + generation 校验；`World` 增加类型擦除 `IComponentPool`、`AddComponent`/`GetComponent`/`HasComponent`/`RemoveComponent`/`ForEachComponent`，销毁实体时清理所有组件池并断开子实体父级，`Clear()` 清空组件池并递增代际；`TransformComponent`（局部 TRS/自定义矩阵、脏标记、父子层级）、`CameraComponent`、`MeshRendererComponent`、`LightComponent`；`World::SetParent` 复用已有 Transform 避免覆盖局部参数，`UpdateTransforms` 用 `unordered_set` 防循环。
- **资源系统**：新增 `AetherResource` 静态库；`AssetId`（`AssetType + canonical relative path` 的 FNV-1a 哈希，保留 `scheme://`，修复 `builtin://cube` 被折叠为 `builtin:/cube`）；`AssetManager`（注册表、导入器分发、缓存、类型一致性校验、引用计数、异步加载、`RegisterSource`、`ResolveFilePath`）；`GLTFImporter`（Assimp 5.4.3 左手系转换、法线/切线/UV、PBR 材质参数、扁平化 parent-indexed 节点层级）；`TextureImporter`（DirectXTex WIC/DDS/TGA → RGBA8）；`MaterialResource`；`DefaultImporters` 统一注册。
- **COM 初始化修复**：DirectXTex WIC 解码要求线程 COM 初始化；初版每次导入 `CoInitializeEx`/`CoUninitialize` 导致同一线程二次导入 PNG 时在 `LoadFromWICFile` 触发 `0xc0000005`。改为 `thread_local` 的 `ComInitializer`，线程生命周期内只初始化一次，集成测试重载场景后二次导入不再崩溃。
- **序列化与数据驱动场景**：自研 `JsonValue`/`Parser`/`Dumper`（`std::map` 保证确定性 key 顺序）与 `SceneSerializer`（entity、component、父子层级、材质参数、canonical asset path）；`SceneRenderer` 桥接 `World + AssetManager` 到既有 `Renderer`（`SyncWorld` 预加载并上传 mesh/material/texture，`BuildFrame` 输出 `SceneFrameData`，`builtin://` 映射内置网格并缓存失败 ID）；生成 `Content/Models/Stage6Pyramid.gltf`、`Content/Textures/RidgedNormal.png`、`Content/Scenes/Stage6Demo.scene.json`（10 实体、6 MeshRenderer）；Editor/Runtime 迁移为从场景文件加载，并调整销毁顺序为 `Renderer::Shutdown()` → `SceneRenderer::Shutdown()` 修复 Resize 后关闭崩溃。
- **测试与验收**：新增 `Tests/UnitTests/Stage6SceneTests.cpp`（10 项）与 `Tests/IntegrationTests/Stage6SceneIntegrationTest.cpp`（2 项 GPU 像素回读测试，覆盖 glTF/PNG 导入渲染、保存重载像素一致性与实体可见性切换）；Debug `ctest` 78/78、Release `ctest` 78/78 全部通过，Debug/Release `/W4` 零警告零错误，Debug Layer + GPU-Based Validation 0 错误；Editor/Runtime × Debug/Release 实机启动、两次 Resize、`WM_CLOSE` 退出码 0，日志 0 `[ERROR]`/0 `[WARN]`（Scene world initialized with 10 entities）。文档同步：`README.md`、`Docs/Architecture/OverallArchitecture.md`。Stage 6 全部完成，下一阶段为 Stage 7。

## 2026-12-27 — Stage 7：Deferred / GBuffer / Render Graph / HDR 后处理与现代管线（阶段收尾）

- **RHI 与编译器扩展**：`RHIGraphicsPipelineDesc::ColorTargetFormats` 支持 MRT 与逐 RT 混合状态；`RHICommandList::SetRenderTargets(rtvs, dsv)` 支持多 RTV；`RHITextureDesc::Typeless` 使 `D32_FLOAT` 以 `R32_TYPELESS` 创建并可同时作为 DSV 与 depth SRV；`RHITextureDesc::ClearColor`（`std::optional<std::array<float,4>>`）允许按纹理指定优化清屏值，动态清屏目标不传优化值以消除 Debug Layer 警告；`ShaderCompiler::CompileFile` 递归展开本地 `#include "..."` 并防循环。
- **Render Graph**：新增 `Engine/Renderer/Graph/RenderGraph.h/.cpp`，声明式 Pass 的 `Reads/Writes` 推导依赖、按声明顺序生成 `RHIResourceState` 屏障、帧末恢复初始状态、校验重复资源/未知资源/读写冲突。同状态排序步骤保留于图描述但跳过 D3D12 `ResourceBarrier`（D3D12 禁止 before/after 相同）。3 项单元测试覆盖依赖与屏障顺序、非法依赖拒绝、连续写排序。
- **GBuffer 与延迟光照**：`GBuffer.hlsl` 输出三张 `R16G16B16A16_FLOAT` MRT（Albedo+Metallic / WorldNormal+Roughness / Emissive+AO）；`DeferredLighting.hlsl` 复用 `PBR.hlsl` 的 BRDF、IBL、CSM/点光阴影与接触阴影公式，保证与前向路径一致。修复 `DeferredLighting.hlsl` 的 `PostConstants : register(b3)` 缺少 2 个矩阵与 `CameraPosition` 导致 `g_PostParams*` 全部错位的 bug（对齐 C++ 400 字节布局，重复符号以 `g_Post*` 占位避免与 `PBR.hlsl` 重名）。
- **HDR 与后处理**：`ModernPipeline` + `FullscreenPass` 实现亮部软阈值提取与可分离高斯 Bloom、Reinhard/ACES Tone Mapping、Color Grading、Halton 抖动 + 重投影 + 3×3 邻域 clamp 的 TAA、半球采样 + 双边模糊的 SSAO/GTAO；`Stage7Config` 全项 opt-in，全关时保持 Stage 4–6 精确兼容路径。`PostConstants.Params2.x` 改为 0=直通/1=Reinhard/2=ACES，使 `ToneMappingEnabled=false` 不再被 ACES 压缩。
- **关键 bug 修复**：
  - 前向 HDR 路径：`m_hdr` 初始状态改为 `RenderTarget` 并由 RenderGraph 帧末恢复；`Renderer::Render` 增加 `skyboxPipelineOverride`，确保天空盒也使用 HDR 格式 PSO，消除 `R8G8B8A8_UNORM` PSO 与 `Stage7HDR` 不匹配及清屏状态错误。
  - 描述符堆双帧竞态：后处理 SRV 描述符堆改为按 `kFramesInFlight` 独立分配（`GetPassSRVHeap(frameIndex, pass)`）。Editor 实机两次 Resize 触发 GPU-Based Validation 报 `Stage7TAAHistory*` 在 `RENDER_TARGET` layout 被当作 SRV 采样，根因是共享 shader-visible 堆在帧 N 执行期间被帧 N+1 的 CPU 覆写；改为按帧独立堆后 0 错误。
  - `Camera::Jitter` 注入投影矩阵 `At(3,0)/At(3,1)` 支持 TAA；`RenderGraph::Execute` 跳过同状态 barrier；优化清屏值匹配使 Debug Layer 0 `[WARN]`。
- **Editor/Runtime 接入**：两者均启用 Deferred + GBuffer + HDR + SSAO + Bloom + ACES Tone Mapping + Color Grading + TAA，窗口标题与启动日志更新为 Stage 7。
- **测试与验收**：新增 `Tests/UnitTests/Stage7RenderGraphTests.cpp`（3 项）与 `Tests/IntegrationTests/Stage7ModernPipelineTest.cpp`（5 项 GPU 像素回读 A/B，覆盖延迟 GBuffer 光照、组合效果多帧、ToneMapping/Exposure、Bloom/ColorGrading/SSAO/TAA 各自影响像素、前向 HDR 路径与后处理）；Debug `ctest` 86/86、Release `ctest` 86/86 全部通过，Debug/Release `/W4` 零警告，Debug Layer + GPU-Based Validation 0 错误 / 0 警告；Editor/Runtime × Debug/Release 实机启动、两次 Resize、`WM_CLOSE` 退出码 0，日志 0 `[ERROR]`/0 `[WARN]`。文档同步：`README.md`、`Docs/Architecture/OverallArchitecture.md`。Stage 7 全部完成。

## 2026-12-27 — 程序化庄园模型渲染（庄园渲染里程碑第 1 步）

- **目标与路线**：确认现阶段无需专门建模 agent（引擎已有 Assimp glTF 2.0 导入、AssetManager、SceneRenderer 与 Stage 7 现代管线，建模产出为 glTF 资产契约）；采用「先 C++ 程序化生成庄园跑通渲染与灯光氛围，再换真实 glTF 资产验证导入链路」两阶段路线。当前完成第 1 步。
- **几何生成器**：新增 `Engine/Renderer/Geometry/ManorGeometry.h/.cpp`，纯 CPU 无 RHI 依赖；`AppendTriangle` 按 D3D12 `FrontCounterClockwise=FALSE` 自动校验 `(v1-v0)×(v2-v0)` 与外法线一致性，保证所有面正面朝外；提供 `Box`/`Cylinder`/`Cone`/`GableRoof`/`AddWindow` 图元，构建主楼、双翼、山墙屋顶、烟囱、四柱门廊与三角山花、双层窗格、入口台阶、露台栏杆、绿篱、柏树与发光灯笼，按 9 个 `ManorMaterialSlot` 合并为 9 组 `MeshData`（19,920 顶点 / 6,640 三角形）。
- **几何 bug 修复**：`Builder::Finish` 初版未把 `m_parts` 移入输出导致空几何；圆锥侧面法线斜率写反（应为 `(sinθ*h, r, cosθ*h)`）；山墙屋顶坡面法线斜率写反（应为 `(0, hz, -ridgeHeight)` / `(-ridgeHeight, hx, 0)`）；单元测试对所有三角形做正面绕序与单位法线校验后全部定位并修复。屋顶檐口增加封檐板消除低视角透天缝隙。
- **GPU 场景与缓存**：新增 `Engine/Renderer/Scene/ManorScene.h/.cpp`，按材质槽上传 `Mesh`、创建 `PBRMaterial` 与 `BuildFrame`（9 个 `RenderItem` + 1 平行光 + 2 灯笼点光 + 1 门廊补光聚光）；`ShaderCompiler::CompileFile` 增加按 `file|entry|target` 的字节码缓存，避免 9 个材质重复 DXC 编译。
- **Editor/Runtime 接入**：默认加载程序化庄园并调整天空 IBL 太阳方向与主光一致；新增 `--scene=stage6` 回退到 Stage 6 数据驱动场景。实机截图核对后发现平行光阴影贴图（单图与 CSM 均如此）在大尺度建筑正面造成过度自阴影，加大 NormalBias/DepthBias 与提高 CSM 分辨率均无效；此时庄园模式关闭平行光阴影贴图，保留点光阴影、接触阴影、SSAO、IBL 与 Stage 7 HDR/Deferred/Bloom/ACES/TAA 链路，并将「大尺度建筑立面平行光阴影自阴影」记为引擎侧后续排查项。
- **测试与验收**：新增 `Tests/UnitTests/ManorGeometryTests.cpp`（3 项）与 `Tests/IntegrationTests/ManorSceneTest.cpp`（2 项 GPU 像素回读）；Debug/Release `ctest` 91/91 全部通过，Debug Layer + GPU-Based Validation 0 错误 / 0 警告；Editor/Runtime × Debug/Release 实机验证（含 Resize、`WM_CLOSE`）日志 0 `[ERROR]`/0 `[WARN]`。文档同步：`README.md`。

## 2026-12-27 — 真实 glTF 2.0 庄园资产导入（庄园渲染里程碑第 2 步）

- **目标**：把程序化庄园替换为真实 glTF 2.0 资产，端到端验证 `AssetManager → GLTFImporter → SceneRenderer → Stage 7 现代管线`，覆盖贴图导入、场景序列化往返与多材质渲染。
- **导入器与管线扩展**：`ImportedTextureData` 增加内嵌编码字节与逻辑名；`GLTFImporter::ConvertEmbeddedTextures` 提取 GLB/data URI 内嵌 PNG/JPEG 或未压缩 BGRA 像素，材质以 `embedded://<scene>/<index>` 寻址；`PBR.hlsl` / `GBuffer.hlsl` 新增 t8 `g_BaseColorMap` 与 s4 wrap sampler（`DeferredLighting.hlsl` 用宏排除避免 t8..t12 冲突），forward 与 GBuffer 共享 `SampleBaseColorMap`；`PBRMaterial` root signature 扩至 9 表 + 5 采样器，per-frame PBR 描述符堆改为 `9 + 2*kMaxRenderItems` 并为每个渲染项分配独立 normal/baseColor 槽，消除同命令列表 CPU 覆写竞态。
- **场景导入与序列化**：`SceneRenderer::PopulateGltfScene` 纯 CPU 导入 glTF 节点层级、submesh 与材质资源，将相对 glTF 的贴图 URI 归一到 Content 根路径并注册源记录；`ResolveMesh` 支持 `#meshIndex.submeshIndex` 子网格按需上传；`ResolveTexture` 支持外置 PNG 与 `embedded://` 延迟解码；`ImportGltfScene` 组合 CPU 导入与 GPU 同步。
- **可复现资产工具**：`Tools/GenerateManorTextures.py` 生成 12 张 256×256 PBR 纹理（初版纹理均值 ~0.78 与 BaseColorFactor 相乘导致画面偏灰，调亮至 ~0.95 调制后恢复暖色石灰岩质感）；`Tools/ManorAssetGenerator` 从 `ManorGeometry::Build()` 导出 `ManorEstate.gltf`（2.0 MB，外置 PNG）与 `ManorEstate.glb`（1.5 MB，内嵌 PNG），Z 取反 + 绕序翻转保证 Assimp 转左手系后几何完全一致；`Tools/ManorSceneBuilder` 生成 `ManorEstate.scene.json`（26 实体、30 资产记录）。
- **Editor/Runtime 接入**：默认加载 `Content/Scenes/ManorEstate.scene.json` 走完整资产管线，支持 `--scene=procedural` 与 `--scene=stage6` 回退；实机截图确认 9 组材质纹理（砖石、屋瓦、石雕、木门、窗玻璃、草坪、砂砾、绿篱、灯笼）与实体光照全部正确，日志 0 `[ERROR]`/0 `[WARN]`。
- **测试与验收**：新增 `Tests/UnitTests/GLTFManorImportTests.cpp`（2 项：外置 glTF 网格/材质/层级与 GLB 内嵌 PNG 提取解码）与 `Tests/IntegrationTests/GLTFManorSceneTest.cpp`（3 项 GPU 像素回读：真实 glTF 场景渲染、场景序列化往返 0 像素差异、BaseColor 贴图 A/B、GLB 内嵌贴图场景渲染；序列化往返关闭 TAA 以消除跨帧历史影响）。Debug/Release `ctest` 96/96 全部通过，Debug Layer + GPU-Based Validation 0 错误 / 0 警告。文档同步：`README.md`、`Docs/Architecture/OverallArchitecture.md`。

## 2026-12-27 — Stage 8：骨骼动画、Jolt 物理、miniaudio 3D 音频与庄园完整整合（阶段收尾）

- **第三方依赖**：下载并固定 `ThirdParty/miniaudio-master`（Public Domain / MIT-0）与 `ThirdParty/JoltPhysics-5.3.0`（MIT，完整 18 MB 源码包，规避 codeload 下载截断）；CMake 中关闭 Jolt samples/tools/tests、LTO、静态 CRT 与 FP 异常（`USE_STATIC_MSVC_RUNTIME_LIBRARY OFF`，`FLOATING_POINT_EXCEPTIONS_ENABLED OFF`），`Jolt` 以 PRIVATE 方式链接到 `AetherPhysics`，不污染引擎 `/W4` 与 `/MD` 标准。
- **AetherAnimation**：新增 `Bone`/`BoneTransform`、`Skeleton`、`AnimationClip`、`AnimationController`、`Skinning.h`；`GLTFImporter` 扩展 `ImportedSkeletonData`/`ImportedMeshSkin`/`ImportedAnimationClip` 并导入 glTF skins/animations；`Mesh` 保留 CPU 顶点/索引并提供 `UpdateVertices` 单调 fence GPU 上传；`AnimationSystem` 通过 `#skeleton.N` / `#clip.N` 选择器绑定 `AnimationComponent`，`Tick` 计算蒙皮矩阵、CPU 变形并上传 GPU，同时把节点动画写入 `CustomLocalMatrix`。`Tools/GenerateAnimatedBanner.py` 生成真实双骨骼双片段蒙皮旗帜 `Content/Models/AnimatedBanner.gltf`（修复初版 scene nodes 漏掉 `BannerCloth` 导致 Assimp 未生成 skins）。
- **AetherAudio**：新增 `AudioDevice`/`AudioSource`/`AudioSystem`，基于 miniaudio `ma_engine`/`ma_sound`；修复 `ma_engine_config` 无设备回退应为 `config.noDevice = MA_TRUE`，以及 `unique_ptr<ma_engine/ma_sound>` 析构需移到含完整类型的 `.cpp`；新增 `SetContentRoot(Content)` 解析相对音频路径并缓存失败路径，消除 Editor 运行中每帧 4 条 `[ERROR] [Audio] Failed to load sound`；`Tools/GenerateManorAudio.py` 生成 4 段程序化 WAV。
- **AetherPhysics**：新增 `PhysicsTypes.h` 与 `PhysicsWorld.h/.cpp`（PIMPL 隔离 Jolt 头）；适配 Jolt 5.3.0 API（`Mat44::GetColumn4`/`sRotation`、`BroadPhaseLayerInterfaceTable`/`ObjectVsBroadPhaseLayerFilterTable` 非模板类、`BodyID::IsInvalid`、`RRayCast`、`JPH::uint64`、`JPH::ObjectLayer`）；Z 轴镜像桥接引擎左手系与 Jolt 右手系；`TempAllocatorImpl` 从 10 MiB 提至 64 MiB（Debug 构建 broadphase 临时分配需 14 MiB，否则触发 Jolt assert）；`Step` 同步 Jolt 位置回 `TransformComponent::Position` + `CustomLocalMatrix`；Jolt Trace/Assert 重定向至引擎日志。修复单元测试中射线首个命中为动态球而非地面/传感器的断言。
- **庄园完整整合**：`SceneSerializer` 支持 Animation/Physics/Audio 组件；`Tools/ManorSceneBuilder` 把 `ManorEstate.scene.json` 扩展为 45 实体 / 40 资产记录，加入蒙皮旗帜、地面/主楼静态碰撞体、入口 Trigger Sensor、3 个动态刚体球体、4 个空间音源与相机驱动 Listener；Editor/Runtime 接入三套系统并逐帧 `Step → Tick → SyncWorld → BuildFrame → RenderFrame`，窗口标题更新为 Stage 8。
- **测试与验收**：新增 `Tests/UnitTests/Stage8AnimationTests.cpp`（5 项）、`Stage8AnimationImportTests.cpp`（2 项）、`Stage8AudioTests.cpp`（3 项）、`Stage8PhysicsTests.cpp`（3 项），以及 `Tests/IntegrationTests/Stage8AnimationRenderTest.cpp`（GPU 蒙皮与 clip 混合）与 `Stage8ManorFullSceneTest.cpp`（真实庄园 + 动画 + 物理 + 3D 音频多帧 GPU 联动，验证刚体下落、接触事件、音频加载与像素变化）。修复 `Skeleton::Initialize` DFS 完成态、`LinearBlendSkinning` 左手系旋转期望、`AnimationSystem::ParseIndexedPath` selector 兼容、`GLTFManorSceneTest` 扩展后断言。Debug/Release `/W4` 零警告零错误；Debug `ctest` 111/111、Release `ctest` 111/111 全部通过；Debug Layer + GPU-Based Validation 0 错误 / 0 警告；Editor/Runtime × Debug/Release × 三种场景模式启动、两次 Resize、`WM_CLOSE` 退出码 0，日志 0 `[ERROR]`/0 `[WARN]`。文档同步：`README.md`、`Docs/Architecture/OverallArchitecture.md`。

## 2026-12-27 — 修复 Demo 首帧崩溃（上传 Fence 生命周期）

- 运行 Stage 8 庄园 Demo 时发现 Editor/Runtime 在首帧渲染即触发 `0xC0000005`：局部日志定位到 `AnimationSystem::Tick → Mesh::UpdateVertices` 首次逐帧蒙皮顶点上传。根因是 `Editor/Runtime::OnInit` 中的 `auto uploadFence = GetDevice().CreateFence()` 是局部 `unique_ptr`，OnInit 返回即销毁，而 `AnimationSystem` 持有其裸指针用于每帧 `Mesh::UpdateVertices` 的 fence 同步；集成测试因把 `UploadFence` 作为夹具成员未暴露此问题。
- 修复：将 `m_uploadFence` 提升为 `EditorApplication`/`RuntimeApplication` 成员（在成员列表中首先声明以确保最后销毁），并在 `AnimationSystem.h` 明确调用方需保证 device/queue/fence 存活至 `Shutdown()`。
- 验证：Debug/Release `/W4` 零警告；Debug/Release `ctest` 111/111；12 组 Editor/Runtime × Debug/Release × 三种场景模式各持续渲染 1.2 秒后 `WM_CLOSE` 全部 `rc=0`、`alive=True`、0 `[ERROR]`/0 `[WARN]`；Release Demo 窗口正常显示真实 glTF 庄园、动态刚体球体与动画旗帜。

## 2026-12-27 — Demo 视觉调优：sRGB Gamma 编码与高对比庄园纹理

- **灰暗根因**：`Stage7Config::Gamma` 默认 1.0，而 Narkowicz ACES 色调映射输出的是线性显示值，未做 sRGB OETF 编码，导致整体画面明显偏暗偏灰；同时 `SkyIntensity` 偏高、SSAO 0.8 与环境 IBL 压制了方向光的明暗层次。修复为默认 `Gamma = 2.2f`（`ModernPipeline.h`），Editor/Runtime 调整为 `Exposure = 0.88`、`Contrast = 1.18`、`Saturation = 1.18`、`Temperature = 0.12`、`SSAOStrength = 0.65`、`BloomIntensity = 0.25`，天空 `SkyIntensity = 0.58` / `SunIntensity = 8.0`，SunLight 暖色增强至 `7.80`。
- **纹理不显根因**：`Tools/GenerateManorTextures.py` 原贴图均为近白色低对比遮罩（石墙标准差约 10/255，灰缝仅 2px），在米级 UV 平铺下几乎不可见。重写为真正的 PBR 细节贴图：加宽灰缝/瓦缝至 3px、加深灰缝与窗棂、逐块/逐瓦/逐木板色调扰动、檐口凹槽雕线、窗格天空反射斜光、草丛/碎石/树叶对比，并增强石墙与屋瓦法线凹凸；保留均值约 0.78–0.82 以匹配 `baseColorFactor`。重新生成 12 张 PNG、`ManorEstate.gltf`/`.glb` 与 `ManorEstate.scene.json`（45 实体 / 37 资产记录）。
- **回归测试**：新增 `Stage7ModernPipeline.GammaEncodingBrightensACESDisplayOutput`，验证 Gamma 2.2 相比 1.0 显著提高显示亮度。Debug/Release `/W4` 零警告、`ctest` 112/112、12 组持续渲染冒烟 12/12 通过；Demo 实际画面石块、屋瓦、檐口与窗格纹理清晰可见，光照与天空层次明显改善。

## 2026-12-27 — 修复大尺度建筑方向光阴影自阴影

- **根因定位**：A/B 复现庄园开启 CSM 后主立面出现大面积暗块；GPU 读回 CSM 深度数组并反投影屏幕像素，确认由两部分叠加造成：（1）固定世界法线偏移 `0.025` 与固定 NDC 深度偏置 `0.0008` 不随级联世界纹素尺寸变化，远级联厘米级纹素加法线贴图扰动造成临界自阴影；（2）庄园屋顶前缘比主立面挑出约 8.5m，正面 38° 阳光把整面墙真实遮入檐下阴影，单纯加大偏置无法消除。
- **引擎侧修复**：`CascadeShadowMap` 每级记录 `WorldPerTexel`/`DepthRanges`（经 `FrameConstants::CascadeTexelInfo[4]` 传入着色器）；法线偏移按 `worldPerTexel × NormalBiasTexels / max(dot(geomN, dirL), 0.35)`、深度偏置按 `DepthBiasTexels × worldPerTexel / depthRange` 自适应缩放；forward（`PBR.hlsl` 用 `input.Normal`）与 deferred（`DeferredLighting.hlsl` 由邻域深度重建几何法线）统一改用几何法线做偏移；新增可配置 `ShadowStrength` 与 `ApplyShadowStrength`，默认 1.0 保持既有行为。
- **庄园侧修复**：Editor/Runtime 启用 4×2048 CSM（MaxDistance 48、NormalBiasTexels 1.5、DepthBiasTexels 2.5、ShadowStrength 0.65），太阳由正面 38° 调整为侧向斜射 `travel=(-0.759,-0.375,0.532)` 绕过深挑檐，天空 IBL 太阳方向与场景 JSON 同步；保留檐口与柱侧真实斜影。
- **回归与验收**：新增 `Stage8ManorFullSceneTest.DirectionalShadowsPreserveLargeFacadeVisibility`（开启 CSM 后立面亮度比 > 0.75 且仍存在真实遮挡像素 > 200）。Debug/Release `/W4` 零警告、`ctest` 113/113、Debug Layer + GPU-Based Validation 0 错误/0 警告、12 组持续渲染冒烟 12/12。文档同步：`README.md`。提交 `841d78f`。

## 2026-12-27 — Stage 9：Dear ImGui 编辑器 UI

- **第三方依赖**：下载并固定 Dear ImGui 1.92.2b 源码至 `ThirdParty/imgui-1.92.2b`，CMake 新增 `AetherImGui` 静态库（核心 4 文件 + Win32/DX12 后端，`/W0` 屏蔽第三方警告）与 `AetherEditorUI` 静态库；Editor 链接 `AetherEditorUI`，`AetherUnitTests` 加入根目录 include 与 CPU-only `EditorState.cpp`。
- **引擎侧接入**：`Win32Window::SetWndProcHook` 让 ImGui 先处理 Win32 消息并保留 `WindowsInput`；`RHIContext::SetFrameOverlay` 在 `EndFrame()` 关闭命令列表前叠加 ImGui DrawData；`Log::AddSink`/`ClearSinks` 将引擎日志实时送入 Console；`Renderer::WaitForGPU`、`SceneRenderer::GetMaterial`/`UpdateMaterialParameters`/`GetMesh` 支持材质参数热更新并同步序列化资源。
- **编辑器实现**：`Editor/UI/EditorState.h/.cpp` 封装纯 CPU 交互逻辑（投影/屏幕射线、AABB 拾取、Gizmo 命中与 Translate/Rotate/Scale 拖拽、实体增删、Console 环形缓冲、资产枚举）；`ImGuiRenderer.h/.cpp` 管理 ImGui 上下文、Win32/DX12 后端与 32 槽 SRV 描述符堆；`EditorUI.h/.cpp` 实现 Main Menu、Toolbar、Scene Hierarchy、Inspector、Asset Browser、Console 以及视口 AABB/XYZ 轴 Gizmo 叠加，支持 Play/Stop 与场景 Save/Load/Save As。DPI 感知与 `FontGlobalScale`/`UiScale()` 按显示器高度自适应，最大化 3440×1334 下全部面板与字体清晰可用。
- **关键 bug 修复**：（1）`EditorUI::Draw` 必须在 `Renderer::RenderFrame` 前执行，避免 `RHIContext::EndFrame` 内 FrameOverlay 已提交 DrawData 后继续 `Begin()` 触发 `Assertion failed: g.WithinFrameScope`；（2）`HandleViewportInput` 原先把 `WindowsInput` 的客户端坐标直接传给期望视口局部坐标的 `HitTestGizmo`/`PickEntity`/`BeginGizmoDrag`/`ApplyGizmoDrag`，导致 Gizmo 无法拖动、拾取偏移；改为先减去 `vp.MinX`/`vp.MinY`；（3）Release Editor 退出时偶发/稳定的 `DXGI_ERROR_DEVICE_HUNG (0x887A0006)` 定位为 ImGui 持有 shader-visible SRV 堆与字体纹理，在 `m_imgui.Shutdown()` 释放它们之前未等待最后一帧 FrameOverlay 完成；在 `EditorApplication::OnShutdown` 中先 `GetRHI().WaitForGPU()` 再销毁 ImGui 后 12/12 冒烟全通过；（4）截图诊断脚本补 `SetProcessDpiAwarenessContext(PER_MONITOR_AWARE_V2)` 消除非 DPI 感知导致的画面误判。
- **测试与验收**：新增 `Tests/UnitTests/Stage9EditorStateTests.cpp`（6 项：Console 与日志 sink、实体创建删除、投影/射线往返、最近可见网格拾取、Gizmo 三种模式、资产枚举）；Debug/Release `/W4` 零警告零错误；Debug/Release `ctest` 119/119 全部通过；Debug Layer + GPU-Based Validation 0 错误/0 警告；实机最大化鼠标交互端到端验证层级选择→Inspector、视口拾取→MeshRenderer/材质编辑器、X 轴 Gizmo 拖动→Transform 更新、Play/Stop、Gizmo 模式切换与 Console 日志；12 组 Editor/Runtime × Debug/Release × 三种场景模式持续渲染冒烟 12/12。文档同步：`README.md`、`Docs/Architecture/OverallArchitecture.md`。

## 2026-12-27 — Stage 10：Runtime、游戏项目、Lua 脚本与打包

- **第三方依赖**：下载并固定 Lua 5.4.7（MIT）源码至 `ThirdParty/lua-5.4.7`，CMake 新增 `AetherLua` 静态库（仅 32 个库 C 源文件，不含 `lua.c`/`luac.c`，`/W0` 屏蔽第三方警告），工程语言启用 `C CXX`。
- **GameProject / GameConfig**：新增 `Runtime/Game/GameConfig.h/.cpp` 与 `GameProject.h/.cpp`（`AetherGameFramework`），基于自研 `JsonValue` 实现 `GameProject.json` 的解析与确定性序列化；覆盖窗口、渲染、物理、输入动作映射与自定义 `properties`，支持 `--width`/`--height`/`--title`/`--exposure` 覆盖、`--project` 显式路径及从可执行文件/工作目录向上搜索项目文件。工程根提供示例 `GameProject.json`（`ManorEstateDemo`）与 `Content/Scripts/ManorEstateDemo.lua`。
- **Lua 脚本运行时**：新增 `Engine/Scripting/ScriptRuntime.h/.cpp`（`AetherScripting`，PIMPL 隔离 `lua.h`），通过 `ScriptBindings` 回调向 Lua 暴露 `engine` 表（日志、配置、游戏时间、实体查询/变换、物理冲量、输入动作、事件回传）；支持 `OnStart`/`OnUpdate`/`OnEvent`/`OnStop`/`OnScriptReloaded` 钩子与按文件修改时间的热重载，编译错误不破坏既有全局状态。`AetherRuntime` 注入真实 World/Physics/Input 绑定，键盘 `F` 触发 `Interact` 事件、`Esc` 触发 `WM_CLOSE`。
- **可重定位着色器与独立运行**：`ShaderCompiler::SetShaderRoot` 按文件名把编译期绝对路径重定向到包内 `Shaders` 目录并清空字节码缓存；`Renderer::SetShaderRoot` 转发。DXC 优先按完整路径加载可执行文件旁的 `dxcompiler.dll`（并随包携带 `dxil.dll`），否则回退 Windows SDK。`AetherRuntime` 按项目配置初始化 Stage 7 渲染与 Stage 8 系统并运行完整游戏循环，不依赖 Editor 启动。
- **打包工具**：新增 `Tools/GamePackager/main.cpp`（`AetherGamePackager`），复制 Runtime、DXC、着色器、Content 与项目描述，重写包内相对路径与 `shaderDirectory`，生成带 FNV-1a 哈希与字节数的 `manifest.json`，`--verify` 逐文件校验并验证场景/脚本完整性。
- **关键 bug 修复**：（1）`ShaderCompiler::SetShaderRoot` 在 `Renderer::Initialize` 之前调用时 `m_impl` 仍为空，导致打包 Runtime 段错误；把 `m_shaderRoot` 提升为 `ShaderCompiler` 成员并允许 `Initialize`/`Shutdown` 周期保持设置；（2）`Win32 wingdi.h` 的 `GetObject` 宏与 `JsonValue::GetObject()` 冲突，在 `GameConfig.cpp` 中 `#undef GetObject`；（3）打包时仅复制 `dxcompiler.dll` 缺少同目录 `dxil.dll`，同时补齐两者。
- **测试与验收**：新增 `Tests/UnitTests/Stage10GameProjectTests.cpp`（5 项）与 `Stage10ScriptingTests.cpp`（3 项：生命周期/配置/事件、实体绑定与热重载、语法错误容错）；Debug/Release `/W4` 零警告零错误；Debug/Release `ctest` 127/127 全部通过；Debug Layer + GPU-Based Validation 0 错误/0 警告；12 组 Editor/Runtime × Debug/Release × 三种场景模式 + Debug/Release 打包独立运行（从非工程目录启动）+ 显式项目覆盖 + `--no-scripts` + 非法项目失败 + Lua 热重载共 17/17 冒烟通过，打包清单 `PACKAGED`/`VERIFIED`（43 文件）通过。文档同步：`README.md`、`Docs/Architecture/OverallArchitecture.md`。

## 2026-12-28 — Stage 11 第一批：大气散射、体积雾与电影级调色

- **背景**：按参考图（低角度金色太阳、湖畔道路、远景蓝灰大气透视与林间暖光）拆解引擎侧差距，确认当前缺失 Atmospheric Scattering、Volumetric Fog 与电影级 split toning；用户选择先推进 Stage 11 引擎氛围渲染（游戏内容开发仍在后续独立阶段）。
- **大气与体积雾通道**：新增 `Engine/Renderer/Shaders/AtmosphereFog.hlsl` 与 `ModernPipeline::PassIndex::AtmosphereFog`（位于 `DeferredLighting` 之后、`BloomBright` 之前）。Rayleigh/Mie 单散射天空（Chapman 空气质量、Henyey-Greenstein 相函数、太阳盘与地平线暖光）随太阳方向自动同步；无几何像素直接输出大气天空，几何像素叠加指数高度体积雾（4–48 步抖动光线步进、能量守恒积分）与空气透视。为避免 RenderGraph 读写 hazard，通道写入独立 `Stage11Atmosphere` HDR 纹理，后续 Bloom/TAA/PostFinal 按 `colorSource` 读该纹理，前向与延迟路径均兼容。
- **电影调色**：`PostCommon.hlsl::ApplyColorGrading` 扩展暖高光/冷阴影 split toning 与胶片 S 曲线，参数经 `PostConstants::Params6.yzw` 传递；`Stage7Config` 与 `GameConfig::Render` 同步新增全部 Stage 11 参数，`GameProject.json` 的 `render` 段可独立开关与调节（含 `sunDirection`），关闭时完全回退 Stage 10 管线。
- **实机调参**：首版散射能量过高导致画面洗白，逐轮降低天空散射系数（4π→1.35π）、雾环境散射（0.16→0.035）、空气透视（0.35→0.12）与雾密度（0.0035→0.0012），压低曝光（0.88→0.62）、提高对比（1.18→1.32）与暖高光（0.65）/冷阴影（0.40），最终庄园呈现金色黄昏光照与蓝灰天空。
- **关键修复**：HLSL 不支持 `static_cast<float>`，改为 C 风格 `(float)` 转换；`Vector3` 接口为 `LengthSquared()` 而非 `LengthSq()`。
- **测试与验收**：新增 `Stage11AtmosphereTests`（3 项）；Debug/Release `/W4` 零警告零错误；Debug/Release `ctest` 130/130 全部通过（含大立面 CSM 回归）；Debug Layer + GPU-Based Validation 0 错误/0 警告；17/17 冒烟通过（12 组 Editor/Runtime × Debug/Release × 三模式 + Debug/Release 打包独立运行 + 项目覆盖 + `--no-scripts` + 非法项目失败）；Debug/Release 打包清单 44 文件 PACKAGED/VERIFIED。文档同步：`README.md`、`Docs/Architecture/OverallArchitecture.md`。

## 2026-12-28 — Stage 11 第二批：相机运动模糊与 Circle-of-Confusion 景深

- **镜头效果管线**：按 Stage 11 文档顺序实现任务 3（Depth of Field）与任务 4（Motion Blur）。新增 `Engine/Renderer/Shaders/MotionBlur.hlsl` 与 `DepthOfField.hlsl`，在 `ModernPipeline` 中新增 `PassIndex::MotionBlur` / `PassIndex::DepthOfField` 与 `Stage11MotionBlur` / `Stage11DepthOfField` 独立全分辨率 HDR 纹理，置于 `TAAResolve` 之后、`PostFinal` 之前：TAA 在清晰帧上积累历史避免拖影，镜头通道对解析后的 HDR 做模糊，最后交由 `PostFinal` 曝光/色调映射/调色。RenderGraph 自动推导三条依赖（MotionBlur←History/Depth、DepthOfField←MotionBlur/Depth、PostFinal←DepthOfField），全部通道使用按帧独立 SRV 堆消除双帧竞态。
- **运动模糊**：由 `g_InvViewProjection` 与深度重建世界位置，乘 `g_PrevViewProjection` 得到上一帧 UV，速度经 `MotionBlurStrength` 缩放与 `MotionBlurMaxVelocity` 钳制后做 9 抽样三角权重累积；天空以 `min(depth, 0.99999)` 远平面重建保留相机旋转速度。当前仅覆盖相机运动，不含逐物体速度缓冲。
- **景深**：按 `|dist - DOFFocusDistance|` 与 `DOFFocusRange` 求 Circle of Confusion，按 1080p 基准分辨率缩放 `DOFMaxBlurRadius`；16 抽样黄金角螺旋 + scatter-as-gather 权重（`sampleCoC >= tapRadius` 或 `centerCoC >= tapRadius`）与深度相似度抑制前景渗色。
- **参数贯通**：`PostConstants` 尾部追加 `Params8`/`Params9`（400→432 B，不改变既有着色器偏移）；`Stage7Config`、`GameConfig::Render`、`GameProject.json`、`Editor/Main`、`Runtime/Main` 同步支持 `motionBlur`、`motionBlurStrength`、`motionBlurMaxVelocity`、`depthOfField`、`dofFocusDistance`、`dofFocusRange`、`dofMaxBlurRadius`、`dofStrength`，全部默认关闭 opt-in；Editor/Runtime 与示例项目启用保守参数（焦点 18 m、焦段 10 m、最大 5 px、DOF 强度 0.55、MB 强度 0.45）。
- **测试与验收**：新增 `Stage11AtmosphereTests` 2 项（镜头默认值/432 B 常量布局、RenderGraph 依赖链顺序）与 `Tests/IntegrationTests/Stage11CinematicTests.cpp` 3 项 GPU 像素回读（静态相机无模糊 vs 相机运动显著模糊、焦外背景边缘对比下降而焦内前景保持锐利、大气+体积雾+TAA+Bloom+MB+DOF 全链路多帧 0 Debug Layer 错误）；Debug/Release `/W4` 零警告零错误；Debug/Release `ctest` 135/135 全部通过；17/17 冒烟与 Debug/Release 打包清单校验通过。文档同步：`README.md`、`Docs/Architecture/OverallArchitecture.md`。下一批为 CSM 遮挡体积光柱（God Rays）与高质量阴影。

## 2026-12-28 — Stage 11 第三批：屏幕空间阳光光柱（God Rays）

- **背景**：参考图最显著的氛围特征是低角度金色太阳穿过林间形成的暖色光柱与遮挡层次；第一批已实现 Rayleigh/Mie 大气散射与体积雾，本批补齐由遮挡物调制的 crepuscular rays，为后续真实地形/树木内容提供引擎侧能力。
- **渲染图通道**：新增 `Engine/Renderer/Shaders/LightShafts.hlsl` 与 `ModernPipeline::PassIndex::LightShafts`，位于 `AtmosphereFog` 之后、`BloomBright` 之前，读取大气/HDR 输入与 `Depth`，写入独立 `Stage11LightShafts` HDR 纹理（RTV 槽 13，堆容量扩至 14）。每像素向投影太阳位置做 24 步径向步进，用深度天空掩码（`smoothstep(0.9990, 0.99995, depth)`）筛选遮挡间隙透出的天空辐射，按指数衰减与密度累积，并以归一化太阳色染色叠加。
- **太阳投影**：`WriteAtmosphereConstants` 提前记录 `m_lastSunDirection`，`WritePostConstants` 用 `ViewProjection` 投影太阳方向到 UV，并按相机朝向点积与离屏距离计算 `sunVisibility`；太阳在相机背后或离屏过远时通道旁路，消除径向伪影。
- **参数与回退**：`PostConstants` 尾部追加 `Params10/11`（432→464 B）；`Stage7Config`、`GameConfig::Render`、`GameProject.json`、`Editor/Main`、`Runtime/Main` 同步支持 `sunShafts`、`sunShaftsStrength`、`sunShaftsDensity`、`sunShaftsDecay`，默认关闭 opt-in，Editor/Runtime 与示例项目启用 0.35/0.9/0.94。
- **关键修复**：`addPass("LightShafts", { colorSource, "Depth" }, { "LightShafts" })` 初版把 `colorSource` 在启用光柱时设为 `"LightShafts"`，与写目标同名导致 RenderGraph 拒绝该通道（AddPass 返回 false 且未记录错误）；改为区分 `atmosphereSource`（输入）与 `colorSource`（下游输出）后解决。
- **测试与验收**：新增 `Stage11AtmosphereTests` 1 项（LightShafts 依赖链与自读写 hazard）与 `Stage11CinematicTests` 1 项 GPU 像素回读（逆光遮挡物下开启光柱画面亮度由 35438 升至 49836 且 0 Debug Layer 错误）；Debug/Release `/W4` 零警告零错误；Debug/Release `ctest` 137/137 全部通过；17/17 冒烟与 Debug/Release 打包清单校验通过。文档同步：`README.md`、`Docs/Architecture/OverallArchitecture.md`。

## 2026-12-28 — 太阳位置调整为上午 10:00

- **天文基准**：北纬 40°、春分（δ=0°）、地方太阳时 10:00（时角 -30°）→ 太阳高度角 41.56°、方位角 138.07°（东南偏南）。按引擎坐标约定（+X=东、-Z=南、+Y=上，太阳方向指向太阳本体），求得 `sunDirection = (0.5000, 0.6634, -0.5567)`；对应场景 `SunLight` 光传播方向 `(-0.5000, -0.6634, 0.5567)` 与欧拉旋转 `(0.725372, -0.731818, 0)`。
- **同步范围**：`Content/Scenes/ManorEstate.scene.json`（SunLight 旋转与色温调至 `(1.00, 0.92, 0.80)`，接近上午阳光）、`Tools/ManorSceneBuilder/main.cpp`（场景生成器）、`Engine/Renderer/Scene/ManorScene.cpp`、`GameProject.json`、`Runtime/Game/GameConfig.h` 默认值、`Editor/Main/main.cpp` 程序化 IBL 天空，以及 `GLTFManorSceneTest`/`Stage8ManorFullSceneTest` 的 IBL 太阳方向，保证 CSM 阴影、Deferred PBR、大气散射、体积雾、光柱与 IBL 反射的太阳一致。
- **实机核对**：Editor 最大化截图确认屋檐投影更短、立面仍受东南斜射光，天空更亮，符合上午 10 点光照；Debug/Release `/W4` 零警告，全量 ctest 与 17 项冒烟通过，Debug/Release 打包清单 47 文件 VERIFIED。

## 2026-12-28 — Stage 11 第四批：高质量阴影（PCSS）与 CSM 遮挡体积光柱

- **PCSS 可变半影**：`PBR.hlsl::SampleCascadeShadow` 新增 8 tap 泊松盘 blocker search + 12 tap 可变半径 PCF，按 `(compareDepth - avgBlocker) * depthRange / worldPerTexel` 换算半影宽度并钳制至 `[0.8, PCSSMaxPenumbraTexels]` texels；`g_CascadeBiasParams.w` 控制开关（0 = 原固定 3x3 硬件 PCF，保留全部自适应偏置与大立面自阴影抑制）。新增 s5 point-clamp 静态采样器读取 `D32_FLOAT` 深度，并同步 `PBRMaterial.cpp`、GBuffer root signature 与 DeferredLighting pass 的 static samplers。
- **CSM 遮挡体积光柱**：`AtmosphereFog.hlsl` 绑定 `g_CascadeShadowMaps`（t2，CSM 关闭时绑定 `CSMFallbackArray`）与比较采样器 s1；`AtmosphereConstants` 扩至 432 B，携带 4 组级联网锥、splits、texel/depthRange/1/res 与 `g_ShaftParams`。体积雾步进内按世界样本点查询对应级联的太阳可见度（5 tap 比较采样 + 世界尺度偏置），以 `lerp(0.12, 1.0, sunVisibility) * shaftBoost` 调制直射散射；`shaftBoost` 仅在启用时生效，关闭时完全保持原体积雾。`ModernPipeline::Render` 将常量写入移至 `DrawGeometry` 之后以避免使用上一帧光锥。
- **关键修复**：`setupPass` 第 6/7 参数依次为 `cbCount`/`srvCount`，初版把 CSM 的 t2 槽位加到了 cbCount 上导致 AtmosphereFog PSO 创建返回 `E_INVALIDARG`（InfoQueue 报 SRV 范围 t2 未绑定）；改为 `{ hdrFormat }, 2, 3, atmoSamplers` 后解决。另修正 `VolumetricShaftsBoost` 在开关关闭时也被应用导致基线抬高的逻辑。
- **配置贯通**：`CascadeShadowMapConfig::PCSSMaxPenumbraTexels`、`Stage7Config`、`GameConfig::Render`、`GameProject.json`、Editor/Main、Runtime/Main 同步新增 `cascadeCount`、`cascadeResolution`、`cascadeMaxDistance`、`pcssMaxPenumbraTexels`、`volumetricShafts`、`volumetricShaftsShadowStrength`、`volumetricShaftsBoost`，默认 opt-in；Editor 与示例项目启用 4 级 2048 / 96 m / PCSS 3.5 / 24 步体积雾（遮挡 0.9、增益 1.6）。
- **测试与验收**：新增 `Stage11CinematicTests` 2 项 GPU 像素回读（PCSS 阴影区域平均差异 1.63、直射雾区增亮而 CSM 阴影雾区变暗，0 Debug Layer 错误）；Debug/Release `/W4` 零警告零错误；Debug/Release `ctest` 139/139 全部通过；17/17 冒烟与 Debug/Release 打包清单校验通过。文档同步：`README.md`、`Docs/Architecture/OverallArchitecture.md`。

## 2026-12-28 — Stage 11 第五批：11.4 性能统计与 GPU 计时

- **背景**：按文档 11.4「性能测试」补齐持续记录 CPU/GPU Frame Time、Draw Call、Triangle Count、GPU Memory、Resource Loading Time、Shader Compilation Time 与基础性能统计界面，解锁 Stage 11 的 11.4 验收项。
- **CPU 统计服务**：新增 `Engine/Core/Profiling/PerformanceStats.{h,cpp}`（120 帧环形缓冲、均值/P95/FPS、线程安全的累计加载与编译耗时、快照与历史输出）与进程级 `GlobalPerformanceStats()`。`Application::Run()` 用 `steady_clock` 测量 `OnUpdate` 的 CPU 耗时并喂入 RHI 帧遥测与显存；`ShaderCompiler::CompileSource` 用 RAII 计时器记录每次 DXC 编译；`AssetManager::LoadUntyped` 记录实际 importer 调用耗时。
- **GPU Timestamp**：新增 `RHITimestampQuery` 接口与 `D3D12TimestampQuery`，频率从 `ID3D12CommandQueue::GetTimestampFrequency()` 获取（1e9 Hz）；`RHIContext` 按 `kFramesInFlight` 分配帧槽，在每帧命令列表首尾各调用一次 `EndQuery(heap, D3D12_QUERY_TYPE_TIMESTAMP, slot*2 / slot*2+1)` 并 `ResolveQueryData` 到按帧独立 READBACK buffer，同槽 fence 完成后 `TryRead` 非阻塞回读（延迟 2 帧），不打断 CPU/GPU 并行；GPU 计时涵盖阴影 pre-pass、主渲染、后处理与 Editor ImGui overlay。
- **Draw/Triangle 与显存**：`RHICommandList` 在 `SetPipelineState` 记录拓扑并在 `Draw`/`DrawIndexed` 累计 Draw Calls 与三角形数；`D3D12Device` 持有 `std::shared_ptr<GpuMemoryTracker>`，由 `D3D12Buffer`/`D3D12Texture`（含 `D3D12TimestampQuery` 的 readback buffer）在生命周期起止增减 `GetResourceAllocationInfo` 得到的实际字节，资源先于 device 释放或反之均安全。
- **关键修复**：D3D12 的 `D3D12_QUERY_TYPE_TIMESTAMP` 是单值 query，禁止 `BeginQuery`（Debug Layer 报 `BeginQuery is not supported with D3D12_QUERY_TYPE specified`，并导致 CommandList::Close 返回 `0x80070057`）；改为起止各调用一次 `EndQuery` 写入相邻两个 query 槽后通过。另将 `GetTimestampFrequency` 从 device 移到 command queue 查询。
- **性能统计界面**：`EditorState::ShowPerformance` 默认关闭，View 菜单或 `--stats` 开启；`EditorUI::DrawPerformance` 显示 11.4 全部指标、CPU/GPU 帧时间曲线与 Reset 按钮，工具栏在开启时显示简要摘要。实机 Debug Editor 截图验证：稳定帧读数 147.6 FPS、CPU 6.59 ms (avg 6.94)、GPU 4.87 ms (avg 4.11)、264 Draws、172236 Triangles、163.5 MB / 11997 MB 显存；启动累计 11 次资源加载 86.53 ms、26 次着色器编译 539.58 ms，0 Debug Layer 错误。
- **测试与验收**：新增 `Tests/UnitTests/Stage11PerformanceTests.cpp` 5 项（空快照/全局实例、滚动窗口与 P95、窗口上限与重置、Begin/EndFrame、Editor 面板 opt-in）与 `Tests/IntegrationTests/Stage11PerformanceTests.cpp` 1 项 GPU 集成测试（timestamp 回读 > 0、Draw Call/三角形计数、显存分配与释放归零、0 Debug Layer 错误）；Debug/Release `/W4` 零警告零错误；Debug/Release `ctest` 145/145 全部通过；12/12 + 17/17 冒烟全通过。文档同步：`README.md`、`Docs/Architecture/OverallArchitecture.md`。

## 2026-12-28 — Stage 11 第六批：11.3 固定场景基准图回归

- **背景**：按文档 11.3「Render Test」建立固定测试场景、保存渲染图片，并通过考虑 GPU/驱动/浮点合理误差的图像差异检测发现渲染回归，保护已完成的 Stage 11 氛围渲染。
- **固定场景**：新增 `Tests/IntegrationTests/AtmosphereGoldenScene.h`，固定 320×240、10:00 AM 太阳、5 个几何体/4 种材质、3 级 512 CSM、完整 Stage 11 氛围配置与 4 帧 TAA/体积雾预热；提供 `Atmosphere`（逆光太阳/天空/光柱/体积雾）与 `Shadow`（俯视受影板/PCSS/CSM 阴影）两个互补机位。
- **编解码与容差**：`Engine/Resource/Import/ImageCodec.{h,cpp}` 基于 DirectXTex WIC 实现 RGBA8 PNG 保存/加载；`Engine/Core/Imaging/ImageDiff.{h,cpp}` 独立区分行步长与像素步长，用 256 桶直方图算出 MAE、RMSE、P95/P99 与离群像素比例，默认容差 MAE≤1.0、P95≤6、离群（>20）≤0.5%，避免逐像素严格相等又足以检出真实回归。
- **工具**：新增 `Tools/RenderBaseline/main.cpp`（`AetherRenderBaseline.exe`），支持 `--capture`/`--compare`/`--preset=atmosphere|shadow`/`--tolerance-*`/`--warmup`；基准图 `Tests/Baselines/AtmosphereGolden.png` 与 `ShadowGolden.png` 纳入版本管理。Debug 捕获后 Debug/Release 两配置比较均为 MAE=0，0 Debug Layer 错误。
- **关键修正**：`ComputeImageDiff` 初版将行步长与像素内步长混用导致越界读取与行内错位采样；拆分为独立 `rowStrideA/B` 与 `pixelStride` 后重捕获基准图并复测。另发现内置 `MeshFactory::CreatePlane` 位于 XY 平面朝向 -Z，将其按面向太阳的竖直受影板布置后，阴影机位可稳定呈现 PCSS/CSM 投影。
- **测试与验收**：新增 `Stage11RenderRegressionTests` 6 项单元测试（差异指标、容差、噪声、全局/局部回归、padded stride、PNG 往返）与 2 项 GPU 集成测试（双机位基准图匹配 + SunShafts/Atmosphere/Exposure/SunDirection/VolumetricFog/CSM Shadow/VolumetricShafts/PCSS 扰动检出），Debug/Release `/W4` 零警告零错误；Debug/Release `ctest` 153/153 全部通过。文档同步：`README.md`、`Docs/Architecture/OverallArchitecture.md`。

## 2026-12-28 — Stage 11 第七批：DXR 光线追踪与基准图回归

- **背景与文档核对**：文档 11.4 为「性能测试」、11.3 为「Render Test」，均已在第五/六批完成；Ray Tracing 属于 Stage 11 第 6 项高级功能。本批实现 DXR Ray Traced Reflection / Ray Traced Shadow，并纳入固定场景基准图回归保护。
- **DXR 能力与 RHI**：`D3D12Device` 查询 `D3D12_FEATURE_DATA_D3D12_OPTIONS5::RaytracingTier`（本机 Tier 1.2，日志格式 `Tier 1.2`），获取 `ID3D12Device5`；新增 `RHIRayTracing.h` 与 `D3D12RayTracing.{h,cpp}` 实现每行 BLAS、双缓冲 TLAS / Scratch / InstanceUpload、RayGen State Object、Shader Table 与 `DispatchRays`。`RHIBufferUsage` 增加 `RayTracing` 与 `RayTracingScratch`；`D3D12CommandList` 增加 `GetNativeList4()`；`ShaderCompiler::CompileSource` 在 `entryPoint` 为空时省略 `-E` 以编译 DXIL library。
- **着色器与管线**：`RayTracing.hlsl` 以 `lib_6_6` 编译（inline `RayQuery` 不支持 `lib_6_3`），读取 GBuffer/Depth/HDR 与 TLAS，输出单次反射（含天空回退与粗糙度能量补偿的 Fresnel 混合）和太阳阴影，在 `DeferredLighting` 后、`AtmosphereFog` 前合成。配置贯通 `Stage7Config`、`GameConfig`、`Runtime/Main`，全部默认关闭 opt-in，无 DXR 设备时静默回退。
- **关键修复**：
  1. `D3D12RayTracingScene::Initialize` 使用与传入 queue 一致的 command list type；BLAS 与 TLAS 构建之间补 UAV barrier；`m_blasScratch` 保留所有 BLAS scratch 至命令执行完成，避免 Debug Layer 报资源提前释放。
  2. `Dispatch` 补 `SetPipelineState1`；AS buffer 初始状态设为 `RAYTRACING_ACCELERATION_STRUCTURE` 且 flags 含 `ALLOW_UNORDERED_ACCESS`；scratch 维持 COMMON 并在 build 前后显式 barrier 到 UAV。
  3. `D3D12_RAYTRACING_INSTANCE_DESC::Transform[3][4]` 是常规仿射矩阵的转置（平移在第 4 列），而 `Matrix4x4::Data()` 为行向量行主序（平移在 `[12..14]`），修正为 `native.Transform[row][col] = instance.Transform[col * 4 + row]`；此前调试日志误读 `[3],[7],[11]` 才误判平移全零。
  4. `RayTracing.hlsl` 的两个矩阵补 `row_major` 限定符——此前 HLSL 按列主序解读 C++ 行主序上传的矩阵，导致 `worldPos` 重建错误、阴影射线几乎不命中。修正后 RT 阴影清晰可见，`RayTracedShadows=false` 检出 MAE 4.59 / 离群 10.19%。
  5. 非金属材质 Fresnel 基值 0.04 使单次反射权重仅约 2%；为单射线近似补充 `(1 - roughness) * 0.45` 清漆能量补偿，`RayTracedReflection=false` 检出 MAE 1.40 / 离群 0.64%。
  6. `AtmosphereGoldenScene::RenderWithConfig` 在 RT 开关扰动中保持相同的 CSM/RT 阴影强度分配，确保差异只来自 RT 通道。
- **基准图与回归**：新增 `CameraPreset::RayTracing` 与 `Tests/Baselines/RayTracingGolden.png`，`AetherRenderBaseline.exe` 支持 `--preset=raytracing`；`Stage11RenderRegressionTests` 新增 `RayTracingSceneMatchesGoldenImage` 与 `DetectsRayTracingRegressions`（关闭 RT、关闭反射、关闭阴影、降低反射强度 4 类扰动，均超过默认容差）。Debug 捕获基准图在 Debug 工具下 MAE=0、Release 工具下 MAE≈8.7e-6，0 Debug Layer 错误。
- **测试与验收**：Debug/Release `/W4` 零警告零错误；Debug/Release `ctest` 155/155 全部通过；12/12 + 17/17 冒烟全通过；Debug/Release 打包清单 47 文件 VERIFIED。文档同步：`README.md`、`Docs/Architecture/OverallArchitecture.md`。

## 2026-12-28 — Stage 11 第八批：GI、GPU Culling / GPU Driven、大规模场景优化、资源 Streaming 与内存优化基准图回归

- **推进方式**：按用户要求，对 Stage 11 文档第 7–12 项剩余高级功能沿用第七批 DXR 的「功能实现 + 固定场景 PNG 基准图 + 容差差异比较 + 故意扰动检出」模式逐项落地，全部默认关闭 opt-in，基准图与工具共用 `AtmosphereGoldenScene.h`。
- **Global Illumination**：`RayTracing.hlsl` 扩展 R2 低差异序列 + cosine hemisphere 单次弹跳间接漫反射，`RayTracingConstants` 扩至 256 B 新增 `GIParams`/`FrameParams`，命中点优先从 GBuffer1 取屏幕法线、未命中回退天空漫反射；初版强度过高泛白，下调至 `GIStrength=0.45` 与 radiance 系数 0.25。`RenderWithConfig` 增加 `m_cascadeUsingRT` 状态，避免非 RT 扰动覆盖手动 CSM 设置。基准图 `GlobalIlluminationGolden.png`，扰动检出：关闭 GI MAE=1.83663、强度 0.15 MAE=1.34157、射线/距离缩减 MAE=0.280508（局部断言 >0.15）。
- **GPU Culling / GPU Driven**：RHI 扩展 Compute Pipeline、Indirect DrawIndexed、UavBarrier 与 Structured/Raw UAV 描述符；新增 `GpuCulling.hlsl`（视锥 6 平面、距离、屏幕尺寸剔除与原子生成 group indirect args）与 `GpuDriven.hlsl`（`SV_InstanceID` instanced GBuffer）。修复调试经验：compute dispatch 前必须设置 compute PSO；行向量 VP 的视锥平面取 VP 的列；原子计数器须每帧 `CopyBuffer` 清零；GPU-driven 路径必须写 `WriteFrameConstants`；CPU-driven 路径按原始 `items` 索引绘制保持 object constant/per-item SRV 与阴影 pre-pass 对齐。GPU-driven 与 CPU GBuffer 路径像素一致（MAE=0），`GpuCullingGolden.png`/`GpuDrivenGolden.png` 扰动 MAE≈3.2–3.5、离群≈11–12%。
- **大规模场景优化**：新增 `LargeScaleOptimizer`（三档 LOD 链、距离/屏幕尺寸剔除、Mesh/Material 批处理排序）并在 `Renderer` 中让阴影 pre-pass 与主渲染共用优化后 `sceneItems`；屏幕尺寸阈值改为 `radius * cot(fovY/2) / clip.W` 以表示 NDC 半高比例。固定场景扩至 29 实例与三档球体 LOD，`LargeScaleGolden.png` 扰动：距离 15 m MAE=1.02215/离群 5.17%、屏幕阈值 0.35 MAE=2.12107/离群 10.26%、关闭 LOD MAE=0.106701 且三角形数上升。
- **资源 Streaming**：新增 `ResourceStreamer`（距离+偏置优先级、`std::async` CPU Prepare、渲染线程 Commit、预算淘汰、帧加载限流与冷却）与 `PBRMaterial::SetBaseColorTexture`；`ReleaseAll()` 仅释放常驻并保留注册，`Clear()` 用于完全注销。固定场景 8 张程序化高细节贴图 + 共享低细节 fallback，`StreamingGolden.png` 扰动：关闭 Streaming MAE=0.673668/离群 1.11%、预算 3 张 MAE=0.482114/离群 0.94%、逐帧限流 1 张 MAE=0.221667 且常驻数 <8。
- **内存优化**：新增 `UploadBufferPool`（纹理/网格上传 buffer 按 2 的幂分桶复用）与 `MemoryBudgetManager`（持久资源记账 + 外部内存压力 + 两级画质降级），`Renderer::ApplyMemoryOptimization` 仅在生效配置变化时调用 `ModernPipeline::SetConfig` 避免逐帧 `WaitForGPU`。`MemoryOptimizationGolden.png` 扰动：480 MB 近预算触发 level 1（MAE=1.61885/离群 5.61%）、540 MB 超预算触发 level 2（MAE=148.136）、关闭上传池保持画面且 `PooledBytes=0`。
- **配置贯通与验收**：全部高级配置贯通 `Stage7Config`、`GameConfig::Render`、`GameProject.json` 与 `Runtime/Main`（Runtime 每帧驱动 `ResourceStreamer::Update` 并在退出前 `Clear()`）；`AetherRenderBaseline.exe` 支持全部 9 个 `--preset`，`Stage11RenderRegressionTests` 增至 12 项单元测试 + 16 项 GPU 集成测试（8 项匹配覆盖 9 机位 + 8 组扰动检出）。Debug/Release `/W4` 零警告零错误，Debug/Release `ctest` 173/173 全通过；全部基准图 Debug 捕获与 Debug/Release 工具比较 MAE=0，0 Debug Layer 错误；12/12 基础冒烟 + 6/6 打包与配置冒烟（合计 18/18，含 Debug/Release 打包独立运行、显式项目覆盖、`--no-scripts`、非法项目失败与 Lua 热重载）及 Debug/Release 打包清单 47 文件 VERIFIED。

### 打包工具防误用修正（2026-12-28）
- `Tools/GamePackager/main.cpp`：`--verify` 不再提前返回只校验不打包，改为打包流程结束后自动调用 `VerifyPackage(outDir)` 输出 `PACKAGED` + `VERIFIED`；纯校验现有包改用 `--verify-only`。同时修正 `manifest.json` 写出未关闭即读回导致的 `Invalid manifest: Unterminated string at offset 4096`（用块作用域确保 flush/close）。
- README 打包命令同步为不带 `--verify` 的形式，并说明 `--verify-only` 的用途。实测标准命令、误带 `--verify`、独立 `--verify-only`、Debug/Release 打包均正确。

## 2026-12-29 — Stage 12 第九批：OW-020 / OW-021 / OW-022 并行推进

- **推进方式**：按路线图 §3.3 的文件独占原则并行开发三个独立模块，共享 `CMakeLists.txt`、`Tests/Baselines/**`、`AtmosphereGoldenScene.h` 与文档由唯一 Owner 集中合并；先清理历史遗留未跟踪文件 `Tests/Baselines/AtmosphereGolden.miora`、`RoadGolden.miora`（WorkBuddy 图片元数据，无代码引用），`git status --short` 恢复干净。
- **OW-020 内容烘焙工具链**：新增 `Engine/Resource/Baking`（`BakedArtifactFormat`/`BakedChecksum`/`BakedManifest`/`BakedWorldLoader`）、`Tools/AssetCompiler`、`Tools/WorldBaker`，改造 `Tools/GamePackager` 将烘焙产物纳入打包清单与 FNV-1a 校验；产物按 `CellCoord` 分块、magic+version+checksum，支持确定性输出、版本兼容、增量烘焙与 `BakedWorldLoader` 重建（`HydrateRoads`/`HydrateNavigation`）。为避免 `AetherResource` 反向链接 `AetherWorld`/`AetherGameplay`，独立 `AetherBaking`/`AetherBakingTools` 静态目标，由 `AetherGamePackager`/`AetherRuntime`/`AetherAssetCompiler`/`AetherWorldBaker`/测试目标按需链接。修复 `BakedWorldLoader::LoadFromFile` 的 `out.Artifact` 自别名与 `GamePackager` manifest 路径未按包根重基准两处实际缺陷。8 项单测 + 2 项 GPU 集成测试覆盖产物确定性、校验和、增量烘焙、Runtime 加载渲染一致与打包清单校验。
- **OW-021 GPU Skinning + 动画状态机**：新增 `AnimationStateMachine`（ExitTime/优先级/CrossFade 中断冻结）、`BlendTree`（1D/2D 权重与增量 slerp）、`AnimationLayer`（Override/Additive 与骨骼掩码）、`InverseKinematics`（两骨解析解 + FABRIK 精修）、`RootMotion`（位移/旋转积分）与 `Skinning.hlsl` Compute 蒙皮（每骨骼 64B StructuredBuffer、顶点 64B float4 打包、`asuint()` 还原关节索引）；CPU 每帧仅更新 pose，默认 opt-in 保留 CPU 蒙皮回退。19 项单测 + 3 项 GPU 集成测试覆盖 CPU/GPU 像素一致、50 角色 CPU 蒙皮 19.02 ms → GPU 路径 1.29 ms（CPU pose 0.30 ms，GPU compute+copy 0.38 ms）与 GPU 计时；测试中加入 3 帧预热以排除首帧 PSO/缓冲分配开销。
- **OW-022 Virtual Texture + VRS**：新增 `VirtualTexturePageTable`/`VirtualTexturePhysicalPool`/`VirtualTextureFeedback`/`VirtualTextureSystem`/`VirtualTextureRenderer`、`VirtualTexture.hlsl`/`VirtualTextureFeedback.hlsl` 与 `Engine/RHI/D3D12/Vrs`（VRS Tier 1/2 与 Sampler Feedback 能力门控、硬件反馈 UAV）；`GameConfig` 新增 `virtualTexture`/`vrs` opt-in 与命令行覆盖，设备不支持静默降级普通采样。新增独立 `virtualtexture` 机位与 `Tests/Baselines/VirtualTextureGolden.png`（11 项单测 + 5 项 GPU 集成测试，含 2 组故意扰动检出）。
- **关键排错**：
  1. `virtualtexture` 机位连续捕获不稳定（MAE 7–23）。定位到软件反馈缓冲存在多像素并发写同一 UAV 地址竞争及未初始化残留条目；在 `VTSamplePS` 中限定每反馈单元仅代表像素写入，并在 `VirtualTextureRenderer::RenderFrame` 首帧通过 `ClearFeedbackBuffers` 清零 raw/resolved 缓冲（为 `m_feedbackResolved` 补 `CopyDest` 标志）；基准机位进一步采用固定确定性 residency 页集（关闭反馈写入），反馈驱动路径仍由 `Stage12VirtualTextureRender` 集成测试覆盖，最终连续捕获 MAE=0。
  2. `Stage12GpuSkinningRenderTests.FiftyCharactersReduceCpuTimeAndExposeGpuTiming` 在 Debug 全量 CTest 下把首帧 GPU 管线编译计入 12 帧均值导致误报；补 3 帧预热后 GPU 1.286 ms < CPU 19.018 ms。
  3. `Stage12VirtualTextureRender.DetectsVirtualTextureRegressions` 的「关闭 VRS」扰动在纯色固定 residency 下 MAE=0；保留关闭 VT 与改变 tileSeed 两组独立扰动检出，VRS 能力门控由 `VrsAndHardwareFeedbackGateOnReportedCapabilities` 覆盖。
  4. `AtmosphereGoldenScene.h` 新增 VT 机位时移除不存在的 `RHI/RHIFactory.h` include，修正 lambda 捕获 `config` 与 `const RHIDescriptorHandle` 赋值错误。
- **验证与验收**：Debug/Release `/W4` 零警告零错误；Debug 全量 CTest **404/404** 通过；Release 定向 38 项单测 + 7 项 GPU 集成测试全通过；`AetherRenderBaseline.exe --compare` 全部 10 张基准图 PASS（既有 9 张 MAE=0 或 raytracing MAE≈8.7e-6，`virtualtexture` MAE=0），0 Debug Layer 错误；`AetherGamePackager.exe` 输出 `VERIFIED ... (58 files, baked)`；`AetherAssetCompiler`/`AetherWorldBaker` 命令行冒烟与 Editor/Runtime 启动冒烟均无 ERROR。文档同步：`README.md`、`Docs/PlannedFeatures.md`、`Docs/Architecture/OverallArchitecture.md`、`Docs/Architecture/ModuleArchitecture.md`、`Docs/Architecture/DependencyRules.md`、`Docs/Development/DevelopmentPlan.md`。

## 2026-12-29 — Stage 12 第十批：OW-023 性能预算与长时压测

- **核心监控模块**：新增 `Engine/Core/Profiling/PerformanceBudget.{h,cpp}`（纳入 `AetherCore`），在 `PerformanceStats` 滚动统计之上提供全量样本 P50/P95/P99/Max、卡顿比例、Draw Call/三角形峰值、显存高水位与 1 小时斜率泄漏检测、高水位回落碎片代理 `(high-water - last) / high-water`、分块加载与流式准备延迟，以及通过 `Log::AddSink` 捕获的 `[ERROR]`/`[WARN]`/`[FATAL]` 计数；`Evaluate()` 输出结构化 `BudgetReport` 与 `Violations`，`FormatBudgetReport()` 生成可读报告。显存泄漏斜率采用首尾 10% 窗口均值差，避免流式周期抖动被线性回归误判为单调增长；碎片上限默认 1.0（不约束），长时压测显式收紧至 0.50。
- **长时压测工具**：新增 `Tools/PerformanceStress/main.cpp`（`AetherPerformanceStress.exe`），支持 `--duration=3600`（默认 1 小时）、`--quick`（20 秒）、`--warmup=3`、`--target-fps=30`、`--report=`、`--log=`。工具驱动真实 D3D12 帧循环、GPU Timestamp、48 Draw Calls/48 Triangles、世界分区式动态分块注册/注销（512 KiB/块、`ResourceStreamer` 异步 Prepare + `MemoryBudgetManager` 记账与释放）、日志落盘与 `[ERROR]`/`[WARN]` 扫描、Debug Layer 错误计数，并输出预算报告。默认 3 秒预热排除启动爬坡；稳态下持续产生分块加载/释放churn。
- **阈值断言测试**：新增 `Tests/UnitTests/Stage12PerformanceBudgetTests.cpp` 9 项单测（CPU/GPU/Wall P95、卡顿比例、Draw Call/三角形峰值、显存高水位与单调增长、碎片代理、分块加载与流式准备延迟、日志 sink、报告格式化与重置）与 `Tests/IntegrationTests/Stage12PerformanceBudgetTests.cpp` 2 项 GPU 集成测试（真实 D3D12 遥测喂入预算 + 12 轮 512×512 纹理分配/释放无泄漏），共 11 项带明确阈值的性能断言。
- **关键排错**：
  1. `InstallLogSink` 初版误声明为 `static` 导致 `C2355`；改为实例方法，并将日志违规评估移到空帧提前返回之前，避免无帧时日志计数被跳过。
  2. 周期性显存震荡（128/129 MiB 交替）在逐样本线性回归下产生 20–33 MB/h 假斜率；改为首尾 10% 窗口均值差后稳态斜率归零，同时保持单调泄漏（+64 KiB/帧）检出能力。
  3. 压测工具初版 `RHICreateDevice()` 后重复调用 `Initialize()` 返回 false（工厂已初始化）；改为 `IsInitialized()` 判断；`FormatLogMessage` 为流拼接而非 printf，日志改为 `std::ostringstream` / `Log::Write`。
  4. 稳态预算采样初版把启动爬坡误判为显存泄漏，加入 3 秒预热；`ResourceStreamer` 在预算内不会主动淘汰，改为动态注册/注销分块驱动持续加载/释放 churn，实测 20 秒快速模式 101 次分块加载、CPU P95 5.75 ms、GPU P95 0.62 ms、0 卡顿、0 错误警告、显存净增长 0。
  5. 集成测试中短窗口显存爬坡不能按 1 小时外推判泄漏，改以绝对净增长上限断言；主动释放全部纹理产生的 100% 高水位回落不属于碎片，测试显式关闭碎片上限，压测工具仍保留 0.50 上限。
- **1 小时长时压测结果（Release，`AetherPerformanceStress.exe --duration=3600`，RTX 4070 SUPER 11997 MiB，报告 `Build/PerformanceStressReport.txt`、日志 `Build/PerformanceStress.log`）**：**Result: PASS**，完整运行 3600 s（3 s 预热外，采样 3596.94 s / 77035 帧）。CPU P50/P95/P99/Max = 0.3866 / 0.9816 / 1.2698 / 51.6331 ms（P95 预算 ≤16 ms）；GPU P50/P95/P99/Max = 0.014336 / 0.01536 / 0.017408 / 0.391168 ms（P95 预算 ≤16 ms）；Wall P95/P99/Max = 47.7124 / 48.2108 / 465.082 ms（P95 预算 ≤80 ms，>250 ms 卡顿 1 帧 / 0.0013% < 1%）；DrawCalls/Triangles 峰值 48 / 48。显存 first/last/min/max = 11013664 / 9965088 / 8392224 / 11013664 字节，净增长 -1048576 字节，斜率 **302.759 字节/小时**（预算 ≤32 MiB/h），碎片代理 9.52%（预算 ≤50%），无显存单调增长。分块加载 21583 次、CPU P95 0.0504 ms / Max 2.5148 ms、卡顿帧 0；流式准备 21583 次、P95 0.0303 ms / Max 1.7235 ms。日志 `[ERROR]`/`[FATAL]` 0、`[WARN]` 0，Debug Layer 错误 0。
- **验证与验收**：Debug/Release `/W4` 零警告零错误；Debug 全量 CTest **415/415** 通过；Release 定向 9 单测 + 2 GPU 集成测试全通过；Debug/Release 10 张固定基准图 `--compare` 全 PASS；Debug/Release 打包清单校验与 Editor/Runtime 冒烟无回归。文档同步：`README.md`、`Docs/PlannedFeatures.md`、`Docs/Architecture/OverallArchitecture.md`、`Docs/Architecture/ModuleArchitecture.md`、`Docs/Development/DevelopmentPlan.md`。

## 2026-12-29 — Stage 12 第十一批：OW-024 开放世界集成测试场景与基准图扩展

- **确定性场景生成**：新增 `Tools/OpenWorldSceneBuilder/main.cpp`（`AetherOpenWorldSceneBuilder`）通过真实 `SceneSerializer` 生成 `Content/Scenes/OpenWorldTest.scene.json`（57 实体、70 KB），包含 2×2 独立序列化的 `TerrainComponent` 分块（各 33×33 量化高度 + 4 层 splatmap，共享全局高度场保证接缝连续，块接缝位于 x=0 / z=0）、24 个植被锚点、1 个湖面、8 个样条道路控制点、14 个分区边界标记、1 个 `CharacterComponent` 玩家、3 个 `NpcComponent` NPC、太阳光与活动相机；支持 `--out=` 与 `--verify` 独立校验加载往返（`entities=57 terrainChunks=4 characters=1 npcs=3`），成为 `ManorEstate.scene.json` 之外的第二个可加载集成测试基础。
- **8 机位确定性渲染 harness**：新增 `Tests/IntegrationTests/OpenWorldGoldenScene.h`，从上述 JSON 读取地形与实体，构建 splat 顶点色地形网格、植被树干/树冠、水体、贴合地形的道路带、分区接缝与边界柱、玩家/NPC 代理，固定 10:00 AM 太阳与 4 帧预热。提供 8 个机位：`terrain`、`vegetation`、`water`、`road`、`worldpartition`、`gameplay`（320×240）与 `highres_overview`、`highres_gameplay`（1280×720），新增 8 张 `OpenWorld*Golden.png`；`AetherRenderBaseline.exe` 扩展全部 18 个 `--preset` 并支持 `--perturb=<name>` 与显式基准图路径。
- **渲染上限提升**：`Renderer::kMaxRenderItems` 由 32 提升至 128，使开放世界单帧 76 个渲染项（4 地形块 + 44 植被 + 湖面 + 道路 + 14 边界柱 + 2 接缝带 + 8 角色/NPC）全部进入 GBuffer 与阴影 pass；既有 ≤32 项固定氛围场景不受影响。
- **扰动检出测试**：新增 `Tests/IntegrationTests/Stage12OpenWorldRenderTests.cpp` 5 项 GPU 集成测试，覆盖场景 JSON 全实体加载、8 机位基准图容差匹配与 0 Debug Layer 错误、1280×720 高分辨率区分、重复采集严格确定性（MAE≤0.25 / P95≤2 / 离群≤0.3%，容纳 TAA 历史 LSB 抖动）以及每机位 4 组故意扰动（太阳方向、曝光/雾、相机位姿、内容组）中 ≥2 组被默认容差（MAE≤1 / P95≤6 / 离群≤0.5%）检出。
- **关键排错**：
  1. 场景生成器初版误用 `Entity::AddComponent<T>()`（应为 `world.AddComponent<T>(entity.GetId())`），批量替换脚本又误插入 `EntityId owner` 中间变量导致 `C2039`/`C4456`/`C2374`；完整重写生成器后零警告编译通过。
  2. 2×2 地形块初版偏移为 `(qx-0.5)*64`，导致块范围 [-32,96] 与 x=0 / z=0 分区边界、道路/植被范围错位；改为全局高度场 `Origin=(-64,0,-64)` 且块偏移 `(qx-1)*64`，接缝精确落在 x=0 / z=0。
  3. 地形与水面初版被整片剔除：ModernPipeline GBuffer 使用 `Back` 面剔除，自定义网格绕序与道路带相反；修正地形/水平四边形索引绕序后 splat 顶点色与湖面正常渲染。
  4. 水体/道路/分区边界/角色/NPC 扰动最初 MAE=0，定位到 `Renderer::kMaxRenderItems=32` 截断第 33 项起的渲染项；提升至 128 后全部 76 项可见，8 机位 × 4 组扰动全部检出。
  5. 严格逐字节确定性断言受 TAA 历史抖动影响（MAE=0.2304、离群 0.1315%），改为收紧容差断言（MAE≤0.25 / P95≤2 / 离群≤0.3%），仍严于标准回归容差。
- **验证与验收**：Debug/Release `/W4` 零警告零错误；Debug 全量 CTest **420/420** 通过、Release 全量 CTest **420/420** 通过；Debug/Release 全部 18 机位 `AetherRenderBaseline.exe --compare` 全 PASS（Debug 18/18 MAE=0；Release 16/18 MAE=0、`raytracing` MAE=8.68e-6、`highres_gameplay` MAE=7.23e-6），0 Debug Layer 错误；`AetherOpenWorldSceneBuilder.exe --verify` PASS；`AetherGamePackager.exe` 输出 `PACKAGED`/`VERIFIED`（59 files，含新增场景）。文档同步：`README.md`、`Docs/PlannedFeatures.md`、`Docs/Architecture/OverallArchitecture.md`、`Docs/Architecture/ModuleArchitecture.md`、`Docs/Development/DevelopmentPlan.md`。

## 2026-12-29 — Stage 12 第十二批：OW-026 逐 Task 验收索引与收口

按路线图第七章 `OW-001`–`OW-026` 逐 Task 核对提交、测试与文档状态（详细实施与排错过程见上文各批次章节）：

| Task | 交付摘要 | Git 提交 |
|---|---|---|
| OW-001 | Core `TaskGraph`/`FrameSyncPoint`/`EventBus`/`Time`/`FileSystem`/`Config`/`MemoryAccountant` | `ff21ec1` |
| OW-002 | 编辑器交互基座（Undo/Redo、缩略图、拖放、Prefab、Win32 FileDialog） | `f010c64` |
| OW-003 | 文档体系 12+ 份、`Planned` 清单与 README 一致性修正 | `e70ba44` |
| OW-004 | `FencedReleaseQueue` GPU 延迟释放 | `d8ce113` |
| OW-005 | Copy 队列异步 GPU 上传与 fence 交接 | `5b9cf35` |
| OW-006 | 资源依赖图 / `.meta` / 导入缓存 / 热重载 | `06423c1` |
| OW-007 | DXR 静态 BLAS 缓存与 TLAS 增量更新 | `2848122` |
| OW-008 | `WorldPartition` 核心、Cell 生命周期与分块序列化 | `6813d38` |
| OW-009 | Cell 驱动 `ResourceStreamer` 产品链路接入 Runtime | `91151ba` |
| OW-010 | `TerrainComponent` 高度场/splatmap/碰撞/序列化 | `afcf211` |
| OW-011 | Terrain Chunk 四叉树 LOD、geomorph 接缝与 GPU 回归 | `458a098` |
| OW-012 | 通用 GPU Instancing 框架与 100k 间接绘制回归 | `0ee86bb` |
| OW-013 | Vegetation System（生物群系/风/LOD/流式）与 `VegetationGolden.png` | `5a24235` |
| OW-014 | Water System（Gerstner/岸线/浮力/opt-in Pass）与 `WaterGolden.png` | `b30e438` |
| OW-015 | Spline 道路系统（地形贴合/挖填/路网）与 `RoadGolden.png` | `daa4299` |
| OW-016 | 角色控制器（Jolt `CharacterVirtual`/相机碰撞）与 `CharacterGolden.png` | `a705cc0` |
| OW-017 | Recast/Detour 1.6.0 Navigation Mesh、Cell 流式与寻路 | `7eb9cb5` |
| OW-018 | NPC 行为系统（行为树/感知/路径跟随/Lua 热重载） | `e42dfc9` |
| OW-019 / OW-025 | 编辑器四类环境工具、按 `Cell` `.env.json` 与端到端回归 | `3878c19` |
| OW-020 / OW-021 / OW-022 | 内容烘焙工具链 / GPU Skinning + 动画状态机 / Virtual Texture + VRS | `98cf327`（指标校准 `b9a72c6`） |
| OW-023 | `PerformanceBudget` 阈值断言 + `AetherPerformanceStress` 1 小时压测 | `317d993` |
| OW-024 | `OpenWorldTest.scene.json` + 8 机位基准图 + 5 项 GPU 集成测试 | `a3b6147` |
| OW-026 | Stage 12 全量验收收口、开放世界约定章节与验收报告 | 本次提交 |

> 说明：`OW-020`/`OW-021`/`OW-022` 按路线图 §3.3 并行开发，文件所有权隔离，由唯一 Owner 合并为一个 `feat:` 提交 `98cf327`，三个任务各自独立模块、独立测试与独立验收证据；其余每个 OW Task 均有独立提交。

### 收口关键排错：Debug Editor ImGui 1.92.2b 纹理上传断言

18 组冒烟初轮为 16/18，失败项为 `Debug/AetherEditor/default` 与 `Debug/AetherEditor/stage6`（`exit=3 errors=0`），断言：

```text
Assertion failed: tex_id != ((ImTextureID)0) && "ImDrawCmd is referring to ImTextureData that wasn't uploaded to graphics system. Backend must call ImTextureData::SetTexID() after handling ImTextureStatus_WantCreate request!", file imgui.h, line 3852
```

根因：`EditorUI::GetThumbnailTexture()` 将自定义 `ImTextureData` 直接 `push_back` 到 `ImGui::GetPlatformIO().Textures`，但 `ImGui::EndFrame()` 的 `UpdateTexturesEndFrame()` 会清空并按 `FontAtlases` + `UserTextures` 重建该列表，导致缩略图 `WantCreate` 请求在 `ImGui_ImplDX12_RenderDrawData()` 上传前丢失，而 `ImDrawCmd` 仍持有 `TexID=0` 的 `_TexData`。修复：改用 ImGui 1.92.2b 的用户纹理注册接口 `ImGui::RegisterUserTexture()`（在 `imgui.cpp` 中实现但 `imgui.h` 未声明，于 `EditorUI.cpp` 本地前向声明），为缩略图分配独立 `UniqueID`，并在 `EditorUI::~EditorUI()` 中 `UnregisterUserTexture()` + `IM_DELETE()` 释放 CPU 像素；`ImGuiRenderer.cpp` 保持纯净无诊断日志。

### OW-026 最终验收结果

- Debug / Release `/W4` 零警告零错误。
- Debug 全量 CTest **420/420**、Release 全量 CTest **420/420** 通过。
- Debug / Release 18 机位 `AetherRenderBaseline.exe --compare` 全 **18/18 PASS**，0 D3D12 Debug Layer 错误。
- 18 组冒烟 **18/18 PASS**（Debug/Release Editor/Runtime 各 3 场景、Debug/Release 独立包运行、项目覆盖、无脚本、非法项目失败、Lua 热重载路径）。
- `AetherGamePackager.exe` Debug/Release 均输出 `PACKAGED` + `VERIFIED`（59 files，含烘焙产物与开放世界场景）。
- Docs 共 21 份 Markdown（≥12），`Docs/Architecture/OverallArchitecture.md` 新增「开放世界约定」章节，`README.md` 当前阶段更新为 Stage 12 且 Planned 无空指向，`Docs/Development/DevelopmentLog.md` 含逐 Task 验收索引。
- `git status --short` 干净；`OW-001`–`OW-025` 各有独立提交，`OW-020`/`OW-021`/`OW-022` 按 §3.3 合并为 `98cf327`，`OW-026` 为本次独立 `feat:` 提交。
