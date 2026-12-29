# 编码规范

## 语言与构建

- C++20，MSVC `/W4`、`/permissive-`、`/utf-8`；项目自身代码零警告零错误，第三方库目标统一 `/W0`。
- CMake Presets：`vs2026-debug`、`vs2026-release`；测试通过 CTest 运行。
- 约定头路径相对于 `Engine/`，例如 `#include "Core/Math/Vector3.h"`；模块间依赖遵循 `Docs/Architecture/DependencyRules.md`。

## 命名与数学约定

- 类型/函数 `PascalCase`，成员变量 `m_` 前缀，局部变量 `camelCase`，常量 `k` 前缀，枚举值 `PascalCase`。
- 左手系、Y 向上、Z 向前；行主序行向量矩阵 `v' = v * M`，HLSL 使用 `row_major float4x4`；统一使用 `Engine/Core/Math`，不混用 DirectXMath。
- `AssetId` 由 `(AssetType, canonical relative path)` 派生，禁止把绝对路径作为资产身份。

## 并发与资源生命周期

- CPU 并行提交 `Threading::GlobalTaskGraph()`，帧末 `FrameSyncPoint::WaitForFrameTasks()`；`CancelToken` 用于取消。
- 事件通过 `EventBus` 发布，订阅/退订不破坏当前派发快照。
- GPU 资源释放走 `RHIContext::DeferRelease` / `FencedReleaseQueue`；禁止逐对象 `WaitForGPU()`。
- GPU 上传走 `RHIContext::AsyncUpload`（Copy 队列 + GPU-side fence wait + `KeepAlive`），Direct 队列显式完成状态转换。
- 热重载与导入失败保留上一份有效缓存，不覆盖失败状态（与 `ScriptRuntime::ReloadChangedScripts` 一致）。

## 测试与文档

- 新增功能必须配套 GTest 单测或 GPU 集成测试；涉及渲染输出需跑 18 张基准图 `--compare`（10 张氛围机位 + 8 张开放世界机位）。
- 测试临时文件放在 `AETHER_TEST_TEMP_DIR` 下，用例开始前清理，不污染 `Content/`。
- 修改引擎行为同步更新 `Docs/Architecture/OverallArchitecture.md`、`Docs/PlannedFeatures.md`、`Docs/Development/DevelopmentLog.md` 与 `README.md`。
- 日志使用 `AETHER_LOG_*` 宏，携带模块 Category；错误信息需含文件路径与原因。
