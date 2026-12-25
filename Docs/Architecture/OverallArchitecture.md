# Overall architecture

## 分层与依赖方向

当前已实现的基础层依赖方向（单向，无循环）：

```text
AetherEditor / AetherRuntime
        |
   +----+----+----+
   |         |    |
   |         |    +--> AetherScene --------------> AetherCore
   |         |
AetherRenderer  AetherApplication (Application lifecycle)
   |         |         |
   |         +----+----+
   |              |
   |           AetherRHI  AetherPlatform (Win32Window, WindowsInput)
   |              |         |
   |              |      AetherCore (Logging, Math)
   |              |
   |              +--(PRIVATE link)--> AetherRHID3D12 --> AetherRHIInterface
   +-----------------------------> AetherRHI (backend-neutral interfaces only)
```

- `AetherRHIInterface` 是仅含头文件的接口层，不包含任何 D3D12/Windows 图形 API 类型；所有公共 RHI 契约位于 `Engine/RHI/*.h`。
- `AetherRHID3D12` 是独立的 D3D12 后端库，实现全部 RHI 接口，并通过 `RHICreateD3D12Device()` 支持独立创建/销毁。
- `AetherRHI` 提供 `RHICreateDevice(RHIBackend)` 工厂与后端中立的 `RHIContext` 帧编排，以 PRIVATE 方式链接 `AetherRHID3D12`，使上层目标仅暴露 RHI 抽象接口。
- `AetherPlatform` 与 `AetherCore` 互不依赖，均处于基础层，避免循环依赖。
- `AetherApplication` 只按后端枚举选择设备，不引用任何具体 DX12 实现类；后续 Renderer / Scene / Resource 模块遵循同样约束，不提前创建空壳模块。

## 模块状态

| 模块 | 状态 | 说明 |
|---|---|---|
| AetherPlatform | 已实现（Stage 1） | Win32 窗口、输入、DPI 感知 |
| AetherCore | 已实现（Stage 0, 4） | 日志基础设施 + 自研数学库 `Core/Math` |
| AetherRHIInterface | 已实现（Stage 3–4） | 纯抽象 RHI 接口与通用描述符类型，零后端头文件 |
| AetherRHID3D12 | 已实现（Stage 2–4） | D3D12 Device/Queue/List/Buffer/Texture/SwapChain/Fence/Descriptor/Pipeline，含 READBACK 堆与纹理回读 |
| AetherRHI | 已实现（Stage 3–4） | 后端工厂 + `RHIContext` 帧编排（双帧资源、同步、Resize、离屏目标） |
| AetherApplication | 已实现（Stage 0–4） | 引擎生命周期、主循环、Resize 协调、`OnRender` 钩子 |
| AetherEditor | 已实现（Stage 5） | PBR 材质球展示（介质/金属 × 光滑/粗糙），编辑器 UI 为 Planned |
| AetherRuntime | 已实现（Stage 5） | 独立 PBR 场景运行，游戏加载为 Planned |
| AetherRenderer | 已实现（Stage 4–5） | DXC 编译、Basic/PBR 材质、Mesh（Triangle/Cube/Sphere/Plane）、Transform、Camera、Depth Buffer、前向渲染、环境贴图/IBL/BRDF LUT、方向光阴影贴图与 Cascade Shadow Maps（PCF + 边界过渡）、点光源 Cube Shadow Maps、屏幕空间接触阴影 |
| AetherScene | 已实现（Stage 6 任务 1–2） | Generational Slot Map 的 `World`、`EntityId` 与 `Entity` 句柄；Component 与层级为 Planned |
| AetherResource | Planned | Stage 6 |
| AetherAnimation / Physics / Audio / Scripting | Planned | Stage 8, 10 |
| Editor UI | Planned | Stage 9 |

## 坐标与数学约定（Stage 4 已定稿）

- 左手坐标系，行主序矩阵（内存布局与 DirectXMath / HLSL `row_major` 一致），行向量约定 `v' = v * M`，组合顺序 `A * B` 表示先应用 A 再应用 B，Y 轴向上，Z 轴向前。
- 全引擎统一使用 `Engine/Core/Math` 自研数学库，不混用 DirectXMath，避免矩阵主序与乘法约定冲突。
- 法线变换使用 `Matrix4x4::NormalMatrix()`（世界矩阵左上 3×3 的逆转置），着色器再做归一化，以正确处理非均匀缩放。
- D3D12 默认 `FrontCounterClockwise = FALSE`，正面为 NDC 中的顺时针绕序；`MeshFactory` 以此生成三角形、立方体与 UV Sphere 索引。

## RHI 生命周期与资源约定

- `RHIDevice` 必须长于由它创建的所有 RHI 对象；销毁顺序为先子对象、后设备。
- Frame In Flight = 2，每帧独立的 `RHICommandList`（内部持有独立 CommandAllocator）与 Fence Value；复用前必须等待对应 GPU 工作完成。
- SwapChain 使用 `DXGI_SWAP_EFFECT_FLIP_DISCARD`、`DXGI_FORMAT_R8G8B8A8_UNORM`，Resize 前必须 `WaitForGPU()`。
- `RHICommandList::TransitionBarrier(RHIResource&, before, after)` 提供显式资源状态转换；Stage 7 的 Render Graph 将在此基础上统一管理资源依赖与屏障，无需推翻 RHI 接口。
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
- 后续 Component 系统以 `EntityId::GetIndex()` 作为稳定的稠密存储索引，用 generation 校验句柄有效性，从而与 World 的槽位生命周期保持一致。
