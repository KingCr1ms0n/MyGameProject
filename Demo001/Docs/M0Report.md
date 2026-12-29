# Demo001 M0 阶段报告（Agent 00）

> 阶段：M0 架构、接口和任务准备｜状态：**完成，等待项目负责人批准进入 M1/M2**
> 基线：`develop` @ `6996be8` / `cbbc617`（Stage 0–12 全部完成，420/420 CTest、18 基准图、18/18 冒烟、打包 VERIFIED）

## 1. 审查结论

由 4 路只读源码调研并行完成，覆盖角色/物理/动画/输入、场景/世界/资产、Gameplay/脚本/存档/Runtime、时间/环境/UI/测试/打包：

- **可直接复用**：`CharacterController` + `PhysicsWorld::CharacterVirtual`、`AnimationSystem` + 状态机/BlendTree、`Scene::World` + `SceneSerializer`、`TerrainComponent`/`TerrainHeightfield`、`VegetationSystem`、`WaterSystem`、`RoadSystem`、`Renderer`/`ModernPipeline`、`AetherImGui` + `ImGuiRenderer`、`GamePackager`、GoogleTest/CTest/`RenderProbe`/`PerformanceStats`。
- **必须最小新增**（引擎确实缺失）：20 槽背包与角色状态 ECS 组件及系统、交互系统（E 键 + Camera Raycast）、游戏时间（首次 Windows 本地时间 + 昼夜）、存档系统（恢复时间不重置）、Demo UI 与昼夜统一驱动。
- **需最小补齐的引擎缺口**：`CharacterController::SetCameraDistance()`（滚轮调距）、`CharacterInput::WheelDelta`、`SceneSerializer` 4 个可选 JSON 节点、`InputActionMap` 的 `E` 键冲突改键。

## 2. M0 交付物

| 文件 | 内容 |
|---|---|
| `Demo001/Docs/Architecture.md` | 引擎复用映射、分层依赖、主运行链路、AD-01…AD-08 决策、风险与缓解 |
| `Demo001/Docs/GameplayContracts.md` | 4 个 ECS 组件字段、5 个系统 API、角色扩展、UI 数据绑定、昼夜驱动、存档契约 |
| `Demo001/Docs/AgentAssignments.md` | Agent 00–08 分工、文件所有权矩阵、Git 分支策略、`D001`–`D032` 任务拆分与依赖/验收 |
| `Demo001/Docs/AssetLicenses.md` | 8 字段资产登记模板 + 现有程序化资产合规核实 + M2 待登记清单 |
| `Demo001/Docs/M0Report.md` | 本报告 |

## 3. 关键决策摘要

1. **独立目标 `AetherDemo001`**，不改 `Runtime/Main/main.cpp` 与 `Editor/Main/main.cpp`，保护引擎主线 420/420 回归。
2. **Gameplay 数据唯一真源 = ECS 组件**，UI 只读组件，满足「禁止将角色状态设计成 UI 独立变量」。
3. **分支 `feature/demo001`**，里程碑 tag `demo001-m0`…`demo001-m5`，M5 验收后合并回 `develop`。
4. **文件所有权严格隔离**：`CMakeLists.txt` 与 `SceneSerializer.cpp` 由 Agent 00 独占；其余按 Agent 01–08 分目录。
5. **资产策略**：第一版延续本地程序化生成，逐项登记许可证，零外部不明来源。
6. **并行计划**：M1（Agent 01）∥ M2（Agent 02）→ M3（Agent 03 ∥ Agent 04）→ M4（Agent 05 ∥ Agent 06）→ M5（Agent 07 + Agent 08）。

## 4. 等待批准

按任务书 §13，M0 到此暂停。请项目负责人确认：
- 上述架构决策（特别是独立 `AetherDemo001` 目标与 `feature/demo001` 分支策略）；
- 是否批准启动 **M1（第三人称角色控制）+ M2（庄园环境与资产）并行开发**。

批准后，Agent 00 将按 `AgentAssignments.md` 派出 Agent 01 与 Agent 02 并行实现，并在该里程碑结束后再次暂停提交阶段报告。
