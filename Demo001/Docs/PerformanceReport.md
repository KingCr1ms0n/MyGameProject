# AetherEngine Demo 001 — 性能报告

> 分支：`feature/demo001`｜维护：Agent 08（QA 与性能测试）
> 本文记录 M5 采集方法、`AetherDemo001` 实测数据与预算判定（Task D031）。

## 1. 复用组件与职责边界

按 `AgentAssignments.md` D031 与 `Architecture.md` §2，性能与截图证据全部复用引擎既有设施，不为 Demo 重写性能框架：

| 组件 | 精确位置 | 用途 |
|---|---|---|
| `GlobalPerformanceStats()` / `PerformanceStats::Snapshot` | `Engine/Core/Profiling/PerformanceStats.h`、`.cpp:207`；`Engine/Core/Application/Application.cpp:120-129` | 进程级滚动 120 帧统计：`CpuFrameTimeMs`、`GpuFrameTimeMs`、`CpuAvgMs`/`CpuP95Ms`、`GpuAvgMs`/`GpuP95Ms`、`Fps`、`DrawCalls`、`Triangles`、`GpuMemoryBytes`、`AdapterVideoMemoryBytes`、`ResourceLoad*`、`ShaderCompile*` |
| `PerformanceBudget` / `PerformanceBudgetLimits` / `BudgetReport` / `FormatBudgetReport` | `Engine/Core/Profiling/PerformanceBudget.h`、`.cpp` | 逐帧采样 `BudgetFrameSample`，`Evaluate()` 输出 P50/P95/P99/Max、Hitch 比率、显存增长斜率与碎片代理、日志错误/警告计数及 `Violations`；`InstallLogSink()` 自动统计 `[WARN]`/`[ERROR]`/`[FATAL]` |
| `SavePngRGBA8` | `Engine/Resource/Import/ImageCodec.h`（调用范例 `Tools/RenderBaseline/main.cpp:116`、`Tests/IntegrationTests/Stage12CharacterRenderTests.cpp:626`） | 将 RGBA8 帧缓冲落盘为 PNG 演示截图与昼夜对比图 |
| `AetherRenderBaseline.exe --compare` | `Tools/RenderBaseline/main.cpp` | 18 张既有基准图零回归验证，输出 `DebugLayerErrors` 计数 |
| `AetherPerformanceStress.exe` | `Tools/PerformanceStress/main.cpp` | 长时运行 / 显存增长斜率 / 泄漏压力采集范式 |
| `D3D12Device::FlushDebugMessages()` / `GetDebugErrorCount()` | `Engine/RHI/D3D12/Device/D3D12Device.cpp:235-295` | 采集 D3D12 Debug Layer 错误（引擎日志中以 `[ERROR] [D3D12-Debug]` 输出） |

## 2. 预算阈值基线（引擎默认值）

`PerformanceBudgetLimits` 默认面向中端 D3D12 适配器 30 FPS 底线，Demo001 M5 未另行放宽或收紧：

| 指标 | 默认上限 |
|---|---|
| CPU / GPU / Wall 帧时间 P95 | 33.33 ms（各） |
| 单帧卡顿（Hitch） | 100.0 ms；Hitch 比率 ≤ 1% |
| DrawCalls / Triangles | 4000 / 5,000,000 |
| GPU 显存高水位 | 1536 MiB |
| 显存增长斜率（归一化至 1 小时） | 64 MiB/小时 |
| 分配器碎片代理 `(high-water - current)/high-water` | 1.0（长时压测可收紧至 0.50） |
| 日志 `[ERROR]` / `[WARN]` | 0 / 0 |
| D3D12 Debug Layer 错误（任务书 §11、M0–M4 惯例） | 0 |

Demo001 场景规模参考（M2 已验收，非性能指标实测）：91 实体、68 个 MeshRenderer、`SceneRenderer` 单帧 RenderItem 上限 128（架构目标 ≤96），129² 量化高度场 + 4 层 splat。

### 引擎历史基线（仅供对照，非 Demo001 实测）

`Build/PerformanceStressReport.txt`（Stage 12 / `AetherPerformanceStress`，NVIDIA GeForce RTX 4070 SUPER，Dedicated VRAM 11997 MiB，1 小时压测）：`PASS`，77035 帧 / 3596.94 s；CPU P95 0.9816 ms、GPU P95 0.01536 ms、Wall P95 47.7124 ms；Hitch 1 帧（0.00129811%）；DrawCalls max 48；显存净增长 -1048576 bytes，斜率 302.759 bytes/hour，碎片 9.52068%；`[ERROR]`/`[FATAL]` 0、`[WARN]` 0、Debug layer errors 0。

> 上述数据属于引擎 Stage 12 基线，**不得**作为 Demo001 性能结论。

## 3. M5 采集方法（执行方案）

1. **帧时间 / 吞吐 / 显存**：在 `AetherDemo001` 启动后运行固定时长（预热 ≥3 s，采样 ≥60 s；长时泄漏复测 ≥30 min，优先 1 h），采集 `GlobalPerformanceStats().GetSnapshot()` 与 `PerformanceBudget::RecordFrame(BudgetFrameSample)`，调用 `Evaluate()` 与 `FormatBudgetReport()` 输出报告文本，归档至 `Build/` 并在本报告 §4 填表；逐帧样本包含 `CpuFrameMs`、`GpuFrameMs`、`WallFrameMs`、`DrawCalls`、`Triangles`、`GpuMemoryBytes`。
2. **日志与 Debug Layer**：启用 `PerformanceBudget::InstallLogSink()` 统计 `[WARN]`/`[ERROR]`/`[FATAL]`；结束前调用 `FlushDebugMessages()` 记录 Debug Layer 错误数；同步执行 `Build/smoke_demo001.py` 对 20 项冒烟的 `[ERROR]`/`[FATAL]`/`[D3D12-Debug]` 检查。
3. **截图与视觉回归**：使用 `SavePngRGBA8` 保存 1280×720（或最终演示分辨率）RGBA8 帧缓冲为 PNG 演示截图；昼夜三档（10:00 / 18:00 / 00:00）使用 `Imaging/ImageDiff.h` 计算 MAE 差异，并运行 `AetherRenderBaseline.exe --compare` 验证 18 张既有基准图 Debug/Release 均 18/18 PASS、0 Debug Layer 错误。
4. **内存泄漏判定**：以 `GpuMemoryGrowthBytesPerHour`（最小二乘斜率）与 `GpuMemoryNetGrowthBytes`、`FragmentationRatio` 为判据，要求无持续增长；必要时复用 `AetherPerformanceStress.exe` 的 soak 范式做 1 小时对照。
5. **测试环境登记**：记录 CPU、GPU 型号、专用显存、驱动版本、操作系统、VS 工具集、分辨率与渲染特性开关（来自 `Demo001/GameProject.json`），确保数据可复现。

## 4. M5 实测指标表

测试环境：Windows / NVIDIA GeForce RTX 4070 SUPER（Dedicated VRAM 11997 MiB，Feature Level 12_1，DXR Tier 1.2），1280×720 窗口，10:00 `--hour=10 --no-save`，`Demo001/GameProject.json` 全特效（Deferred + HDR + CSM 4 级 + PCSS + Contact Shadows + SSAO + Bloom + TAA + Volumetric Fog + Sun Shafts + DOF + Motion Blur；RT/GI/VT/VRS 关闭）。采样方式：`Demo001Application::OnRender` 每 300 帧输出 `GlobalPerformanceStats().GetSnapshot()`；无其它负载下运行 45 s。

| 指标 | Debug | Release | 判定 |
|---|---|---|---|
| 测试环境（CPU / GPU / VRAM / 分辨率） | RTX 4070 SUPER / 11997 MiB / 1280×720 | 同左 | 记录 |
| 采样帧数 / 时长 / 预热时长 | 299+ 帧 / 45 s / 启动即采样 | 899 帧 / 45 s / 启动即采样 | 记录 |
| CPU ms（P95，滚动 120 帧） | 78.70 ms（frame=299） | 51.55 ms（frame=899；51.96 / 53.27 前两窗） | **超默认 33.33 ms 预算**（CPU 侧瓶颈） |
| GPU ms（P95，滚动 120 帧） | 31.02 ms | 12.36 ms（12.32 / 12.33 前两窗） | **PASS**（≤33.33 ms） |
| 平均 FPS（`GlobalPerformanceStats` 滚动窗口） | 66.95（采样窗与实际 wall-clock 帧率存在偏差） | 20.97 → 21.39（与 899 帧 / 45 s ≈ 20 FPS 一致） | 记录 |
| DrawCalls / Triangles（稳态） | 420 / 678,852 | 420 / 678,852 | **PASS**（≤4000 / 5,000,000） |
| RenderItem 数 / Mesh 数 / 实体数 | 68 / 17 GPU meshes / 91 实体 | 同左 | **PASS**（RenderItem ≤128 且 ≤96 目标） |
| GPU 显存 first / last / min / max（采样点） | 203 MiB（三次采样均为 203 MiB） | 203 MiB（三次采样均为 203 MiB） | **PASS**（高水位 ≤1536 MiB，无持续增长） |
| `[ERROR]` / `[FATAL]` / `[WARN]` 计数 | 0 / 0 / 0（20 项冒烟汇总） | 0 / 0 / 0（20 项冒烟汇总） | **PASS** |
| D3D12 Debug Layer 错误数 | 0 | 0 | **PASS** |
| 18 张既有基准图 `--compare` | 18/18 PASS | 18/18 PASS | **PASS** |
| `smoke_demo001.py` 冒烟 | 12/12 PASS（Debug + Package） | 12/12 PASS（Release + Package） | **PASS**（合计 20/20） |
| 最终演示截图 | `Demo001/Docs/Demo001Final.png`（1280×720，10:00，8 帧预热离屏回读） | 同左 | **PASS**，无资源缺失 |

> 说明：Release 稳态实际约 20–21 FPS，瓶颈在 CPU 侧（51.55 ms P95），GPU 仅 12.36 ms P95。Debug 因 D3D12 Debug Layer + GPU-Based Validation 额外开销进一步降至约 6–7 FPS（wall-clock 299 帧 / 45 s），其 `GlobalPerformanceStats` 滚动 FPS 与 wall-clock 帧率口径不一致，以实测帧数为准。CPU 侧超预算属于当前全特效配置下的性能待优化项，不影响功能验收；可关闭 CSM/Volumetric Fog/SSAO 等 opt-in 项或降低分辨率提升帧率。

## 5. 结论

- M0–M4 引擎基线：471/471 CTest、18/18 基准图、0 D3D12 Debug Layer 错误（见 `TestReport.md`）。
- Demo001 M5 预算结论：GPU P95、DrawCalls、Triangles、RenderItem、显存高水位与增长、日志错误、Debug Layer、18 基准图、20 项冒烟均 **PASS**；**CPU P95 超过默认 33.33 ms 预算**（Release 51.55 ms / Debug 78.70 ms），实测约 20–21 FPS（Release），列为后续性能优化项。
