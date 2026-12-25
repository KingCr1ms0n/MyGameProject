# Overall architecture

## 分层与依赖方向

当前已实现的基础层依赖方向（单向，无循环）：

```text
AetherEditor / AetherRuntime
        |
 AetherApplication      (Application lifecycle)
        |
   +----+----+
   |         |
AetherRHI  AetherPlatform
   |         |          (Win32Window, WindowsInput)
   |         |
   |      AetherCore     (Logging)
   |
   +--(PRIVATE link)--> AetherRHID3D12 --> AetherRHIInterface (backend-neutral headers)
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
| AetherCore | 已实现（Stage 0） | 日志基础设施 |
| AetherRHIInterface | 已实现（Stage 3） | 纯抽象 RHI 接口与通用描述符类型，零后端头文件 |
| AetherRHID3D12 | 已实现（Stage 2–3） | D3D12 Device/Queue/List/Buffer/Texture/SwapChain/Fence/Descriptor/Pipeline |
| AetherRHI | 已实现（Stage 3） | 后端工厂 + `RHIContext` 帧编排（双帧资源、同步、Resize） |
| AetherApplication | 已实现（Stage 0–3） | 引擎生命周期、主循环、Resize 协调 |
| AetherEditor | 已实现（Stage 3） | 清屏窗口，编辑器 UI 为 Planned |
| AetherRuntime | 已实现（Stage 3） | 独立清屏运行，游戏加载为 Planned |
| AetherRenderer | Planned | Stage 4–5, 7, 11 |
| AetherScene | Planned | Stage 6 |
| AetherResource | Planned | Stage 6 |
| AetherAnimation / Physics / Audio / Scripting | Planned | Stage 8, 10 |
| Editor UI | Planned | Stage 9 |

## 坐标与数学约定（Planned，需在 Stage 4 前定稿）

- 左手坐标系，行主序矩阵（与 DirectXMath 一致），Y 轴向上，Z 轴向前。
- 数学库优先统一使用 DirectXMath，避免自研数学与 DirectXMath 混用造成约定冲突。

## RHI 生命周期与资源约定

- `RHIDevice` 必须长于由它创建的所有 RHI 对象；销毁顺序为先子对象、后设备。
- Frame In Flight = 2，每帧独立的 `RHICommandList`（内部持有独立 CommandAllocator）与 Fence Value；复用前必须等待对应 GPU 工作完成。
- SwapChain 使用 `DXGI_SWAP_EFFECT_FLIP_DISCARD`、`DXGI_FORMAT_R8G8B8A8_UNORM`，Resize 前必须 `WaitForGPU()`。
- `RHICommandList::TransitionBarrier(RHIResource&, before, after)` 提供显式资源状态转换；Stage 7 的 Render Graph 将在此基础上统一管理资源依赖与屏障，无需推翻 RHI 接口。
- Debug 构建启用 D3D12 Debug Layer、GPU-Based Validation 与 InfoQueue 严重错误累计统计；Release 构建不启用。
