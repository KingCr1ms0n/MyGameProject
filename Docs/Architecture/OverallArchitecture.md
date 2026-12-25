# Overall architecture

## 分层与依赖方向

当前已实现的基础层依赖方向（单向，无循环）：

```text
AetherEditor / AetherRuntime
        |
     AetherCore        (Logging, Application)
        |
   AetherPlatform      (Win32Window, WindowsInput)
        |
      Win32 / WinRT-free user32 + gdi32
```

- `AetherPlatform` 不依赖 `AetherCore`，避免与 Core 形成循环依赖。
- `AetherCore` 提供日志与引擎生命周期，不依赖 Renderer、Editor 或游戏逻辑。
- 后续 RHI / Renderer / Scene / Resource 等模块按规范第 3 部分逐步接入，不提前创建空壳模块。

## 模块状态

| 模块 | 状态 | 说明 |
|---|---|---|
| AetherPlatform | 已实现（Stage 1） | Win32 窗口、输入、DPI 感知 |
| AetherCore | 已实现（Stage 0） | 日志、Application 生命周期 |
| AetherEditor | 已实现（Stage 0） | 启动入口，编辑器 UI 为 Planned |
| AetherRuntime | 已实现（Stage 0） | 独立运行入口，游戏加载为 Planned |
| AetherRHI | Planned | Stage 2–3 |
| AetherRenderer | Planned | Stage 4–5, 7, 11 |
| AetherScene | Planned | Stage 6 |
| AetherResource | Planned | Stage 6 |
| AetherAnimation / Physics / Audio / Scripting | Planned | Stage 8, 10 |
| Editor UI | Planned | Stage 9 |

## 坐标与数学约定（Planned，需在 Stage 4 前定稿）

- 左手坐标系，行主序矩阵（与 DirectXMath 一致），Y 轴向上，Z 轴向前。
- 数学库优先统一使用 DirectXMath，避免自研数学与 DirectXMath 混用造成约定冲突。

## GPU 资源与同步约定（Planned，需在 Stage 2 前定稿）

- Frame In Flight >= 2，每帧独立的 Command Allocator、Fence Value 与临时资源。
- 资源状态转换由 Render Graph 统一追踪（Stage 7），但 RHI 需在 Stage 3 预留状态记录接口。
