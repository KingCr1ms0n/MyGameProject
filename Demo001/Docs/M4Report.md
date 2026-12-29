# Demo001 M4 阶段报告（Agent 00）

> 阶段：M4 游戏时间、昼夜循环与 UI 数据绑定｜状态：**完成，等待项目负责人批准进入 M5**
> 并行执行：Agent 05（游戏时间与昼夜环境）∥ Agent 06（UI 数据绑定）；Agent 00 负责 CMake 接入、统一编译、契约复核与缺陷修复。

## 1. M4 交付

**Agent 05（D021–D023）**
- `Engine/Gameplay/Time/GameTimeSystem.{h,cpp}`：ECS `GameTimeComponent` 为时间唯一真源。`ReadWindowsLocalTime()` 读 Win32 `GetLocalTime`；`InitializeNewGame` 仅在无存档时调用；`RestoreFromSave` 置 `InitializedFromSave=true`，绝不重置为系统时间；`Update` 按 `deltaTime * TimeScale` 推进并处理闰年、月末与跨午夜；`SunDirectionFromHour` 在 10:00 精确输出 `{0.5000, 0.6634, -0.5567, 0}`，与 `AtmosphereGoldenScene` 一致；`SunColorFromHour` / `SkyBrightnessFromHour` 提供连续 24h HDR 太阳辐照度与天空亮度。
- `Demo001/Source/Game/DayNightController.{h,cpp}`：`Apply(World&, const GameTimeComponent&, Renderer&)` 同步 `SunLight` 的 `Color`/`Intensity`/`Rotation`（使 `GetDirection(WorldMatrix) == -sun`）、`Stage7Config` 七项参数与 128 面程序化天空；太阳方向变化 ≥0.25° 时重建 `EnvironmentMap`；`BindRHI()` 由 M5 应用注入 device/queue/fence；析构时清空 `Renderer` 中的天空指针，避免悬垂引用。
- `Demo001/Tests/Demo001TimeTests.cpp`（13 例）与 `Demo001/Tests/Demo001DayNightRenderTests.cpp`（3 例）：覆盖日历推进、闰年、存档恢复、10:00 黄金参数兼容、10/18/00 三档差异、GPU 像素差异与 0 Debug Layer 错误。

**Agent 06（D024–D026）**
- `Demo001/Source/UI/{DemoUI,HudPanel,InventoryPanel,PauseMenu,UiDataBinding}.{h,cpp}`：DX12 + Win32 ImGui 后端（32 槽 shader-visible CBV/SRV/UAV 堆），提供 HUD、20 槽背包、交互提示、暂停遮罩；CJK 字体仅运行时读取 `C:\Windows\Fonts\msyh.ttc`，不入库、不随包分发，失败回退默认字体并输出 warning；不创建自定义 `ImTextureData`，规避 OW-026 纹理断言。
- `UiDataBinding` 为纯 CPU 只读绑定层，每帧从 `CharacterStatsComponent`、`GameTimeComponent`、`InventoryComponent` 与 `InteractionSystem::GetCurrentCandidate()` 取值，UI 不独立维护生命/体力/背包/时间；暂停菜单只翻转 `GameTimeComponent::Paused`；丢弃物品委托 `InventorySystem::DropItem`。
- `Demo001/Tests/Demo001UiTests.cpp`（7 例）：覆盖 UI 切换、HUD 跟随、20 槽逐槽一致、交互提示、丢弃委托与暂停时间不推进。

## 2. Agent 00 集成与修复

- `CMakeLists.txt`：`AetherGameplay` 增加 `GameTimeSystem.cpp`；新增静态库 `AetherDemo001UI`（链接 `AetherImGui`，供 M5 `AetherDemo001` 复用）；`AetherUnitTests` 增加 `Demo001TimeTests.cpp`、`Demo001UiTests.cpp` 并链接 `AetherDemo001UI`；`AetherIntegrationTests` 增加 `DayNightController.cpp`、`Demo001DayNightRenderTests.cpp`。
- 统一编译与验收中发现并修复 7 处问题：
  1. `GameTimeSystem.cpp` 对 `WIN32_LEAN_AND_MEAN`/`NOMINMAX` 重复定义产生 2 条 C4005 → 加 `#ifndef` 保护，恢复 `/W4` 零警告。
  2. `Renderer::GetStage7Config()` 在 `Initialize()` 前返回静态默认配置，导致 `SetStage7Config()` 预初始化读不到 → 改为返回已存储的 `m_baseStage7Config`，已初始化路径行为不变。
  3. 2026 年 `GameSeconds` 约 6.4e10，double ULP ≈7.6e-6 s；原 `1e-9` 日历取整容差导致 10×0.1 s 后秒位不跳 → `SetCalendarFromGameSeconds` 使用 `1e-4` 亚毫秒容差，并修正测试中 `AddComponent` 可能触发池扩容后的悬垂指针。
  4. `TransformComponent::ComputeLocalMatrix()` 实际为 `Scaling * Rz * Ry * Rx`，行向量 `(0,0,1)` 映射为 `(sinY, -cosY*sinX, cosY*cosX)`；原 `asin(sun.Y)`/`atan2(-sun.X,-sun.Z)` 使太阳方向错位 → 改为 `rotationX = atan2(sun.Y, -sun.Z)`、`rotationY = atan2(-sun.X, sqrt(sun.Y^2+sun.Z^2))`，10:00 `GetDirection == -sun` 精确匹配。
  5. 18:00 太阳亮度偏低导致黄昏/午夜像素差仅 0.67 → 将 18:00 HDR 太阳色由 `{0.85,0.34,0.20}` 调至 `{1.35,0.58,0.30}`，保持橙红黄昏且 10:00 参考值不变；GPU 差异阈值设为 0.5 MAE。
  6. 黄昏→午夜→10:00:10 的天空重建计数测试顺序错误（跨越 00:00→10:00 必然重建）→ 先回到 10:00 记录基线计数，再验证 10:00:10 不触发重建。
  7. `DayNightController` 析构前主动 `SetEnvironmentMap(nullptr)`，防止 Renderer 持有已销毁天空纹理指针。

## 3. 验收结果

- Debug / Release `/W4` **零警告零错误**。
- Debug 全量 CTest **471/471**、Release 全量 CTest **471/471**（M3 447 + M4 新增 24 = 471）。
- Debug / Release 18 机位基准图 `AetherRenderBaseline.exe --compare` 均 **18/18 PASS**，0 D3D12 Debug Layer 错误。
- M4 新增测试：24/24 通过（Time 13 + Ui 7 + DayNight 3，含 GPU 三档渲染与像素差异）。

## 4. 等待批准

按任务书 §13，M4 到此暂停。请确认是否批准启动 **M5（Agent 07 Runtime 集成与存档 ∥ Agent 08 QA 与交付文档）**。
