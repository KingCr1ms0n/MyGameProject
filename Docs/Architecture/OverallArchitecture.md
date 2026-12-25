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
(D3D12)    (Win32Window, WindowsInput)
   |         |
   +----+----+
        |
    AetherCore          (Logging)
```

- `AetherPlatform` 与 `AetherCore` 互不依赖，均处于基础层，避免循环依赖。
- `AetherApplication` 负责生命周期编排，不把编辑器或游戏逻辑放进 Core。
- `AetherRHI` 当前为 Stage 2 的 DirectX 12 直接实现；Stage 3 将抽出 RHI 抽象接口，使 Renderer 不依赖具体 DX12 类型。
- 后续 Renderer / Scene / Resource 等模块按规范第 3 部分逐步接入，不提前创建空壳模块。

## 模块状态

| 模块 | 状态 | 说明 |
|---|---|---|
| AetherPlatform | 已实现（Stage 1） | Win32 窗口、输入、DPI 感知 |
| AetherCore | 已实现（Stage 0） | 日志基础设施 |
| AetherApplication | 已实现（Stage 0–2） | 引擎生命周期、主循环、Resize 协调 |
| AetherEditor | 已实现（Stage 2） | 清屏窗口，编辑器 UI 为 Planned |
| AetherRuntime | 已实现（Stage 2） | 独立清屏运行，游戏加载为 Planned |
| AetherRHI | 已实现 D3D12 后端（Stage 2）；抽象接口 Planned（Stage 3） | DXGI Adapter 高性能选择、Feature Level 降级、SwapChain、RTV、2 帧 FrameResource、Fence、InfoQueue |
| AetherRenderer | Planned | Stage 4–5, 7, 11 |
| AetherScene | Planned | Stage 6 |
| AetherResource | Planned | Stage 6 |
| AetherAnimation / Physics / Audio / Scripting | Planned | Stage 8, 10 |
| Editor UI | Planned | Stage 9 |

## 坐标与数学约定（Planned，需在 Stage 4 前定稿）

- 左手坐标系，行主序矩阵（与 DirectXMath 一致），Y 轴向上，Z 轴向前。
- 数学库优先统一使用 DirectXMath，避免自研数学与 DirectXMath 混用造成约定冲突。

## GPU 资源与同步约定

- Frame In Flight = 2（Stage 2 已实现），每帧独立的 Command Allocator 与 Fence Value；复用前必须等待对应 GPU 工作完成。
- SwapChain 使用 `DXGI_SWAP_EFFECT_FLIP_DISCARD`、`DXGI_FORMAT_R8G8B8A8_UNORM`，Resize 前必须 `WaitForGPU()`。
- 当前 back-buffer 状态由 `D3D12Context` 显式转换；Stage 7 将替换为 Render Graph 统一追踪，RHI 需在 Stage 3 预留状态记录接口。
- Debug 构建启用 D3D12 Debug Layer、GPU-Based Validation 与 InfoQueue 严重错误统计；Release 构建不启用。
