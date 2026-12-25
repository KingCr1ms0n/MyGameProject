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
