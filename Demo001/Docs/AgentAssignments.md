# Demo001 Agent 任务分配清单与文件所有权（M0 冻结）

> 依据 `demo开发任务书.txt` §9/§10/§13，将 Demo001 拆分为 `D001`–`D032` 独立 Task ID。
> 严格执行「公共接口未确定前不得大规模实现」「每个里程碑结束暂停并等待批准」「每个任务未完成编译、测试和验收不得标记 Completed」。

## 1. 角色与并行策略

| Agent | 职责（任务书 §9） | 本轮 M0 状态 | 后续参与里程碑 |
|---|---|---|---|
| Agent 00 | 项目总控与架构师（本会话主控） | **已完成 M0**：源码审查、架构文档、契约、任务拆分、所有权、Git 策略 | M0–M5 全程，独占 `CMakeLists.txt`、`SceneSerializer.cpp`、`GameplayContracts.md`、里程碑合并与验收 |
| Agent 01 | 第三人称角色控制 | M0 调研完成 | M1（D006–D008） |
| Agent 02 | 庄园环境和资产 | M0 调研完成 | M2（D009–D014），可与 M1 并行 |
| Agent 03 | 背包和角色状态 | M0 调研完成 | M3（D015–D018） |
| Agent 04 | 交互系统 | M0 调研完成 | M3（D019–D020） |
| Agent 05 | 游戏时间和环境 | M0 调研完成 | M4（D021–D023） |
| Agent 06 | UI | M0 调研完成 | M4（D024–D026） |
| Agent 07 | Demo 项目和 Runtime 集成 | M0 调研完成 | M5（D027–D029），M1–M4 提供集成接口 |
| Agent 08 | QA 和性能测试 | M0 调研完成 | 各里程碑回归 + M5（D030–D032） |

**并行规则**：M1（Agent 01）与 M2（Agent 02）文件完全隔离，可同时开发；M3 中 Agent 03 与 Agent 04 文件隔离，可并行；M4 中 Agent 05 与 Agent 06 文件隔离，可并行。所有共享文件由 Agent 00 独占并按里程碑统一合并。

## 2. 文件所有权矩阵（唯一 Owner）

| 文件 / 目录 | 唯一 Owner | 说明 |
|---|---|---|
| `CMakeLists.txt` | **Agent 00** | 新增 `AetherDemo001` 目标、新源文件与测试注册；禁止其他 Agent 修改 |
| `Engine/Scene/Serialization/SceneSerializer.cpp` | **Agent 00** | 追加 4 个可选 JSON 节点；禁止其他 Agent 修改 |
| `Demo001/Docs/**`、`GameplayContracts.md`、`AgentAssignments.md`、`Architecture.md`、`AssetLicenses.md` | **Agent 00**（`AssetLicenses.md` 由 Agent 02 填充条目） | 契约与报告唯一真源 |
| `Engine/Scene/Component/InventoryComponent.h`、`CharacterStatsComponent.h`、`InteractionComponent.h`、`GameTimeComponent.h` | **Agent 00** | 按契约创建头文件，供 Agent 03/04/05 消费 |
| `Engine/Gameplay/Character/CharacterController.{h,cpp}`、`CharacterInputMapper.{h,cpp}`、`CharacterTypes.h` | **Agent 01** | 仅增 `SetCameraDistance`/`GetCameraDistance` 与 `WheelDelta` |
| `Engine/Gameplay/Inventory/InventorySystem.{h,cpp}`、`Tests/UnitTests/Demo001InventoryTests.cpp` | **Agent 03** | 不得改其他 Gameplay 系统 |
| `Engine/Gameplay/Character/CharacterStatsSystem.{h,cpp}`、`Tests/UnitTests/Demo001StatsTests.cpp` | **Agent 03** | 同上 |
| `Engine/Gameplay/Interaction/InteractionSystem.{h,cpp}`、`Tests/UnitTests/Demo001InteractionTests.cpp` | **Agent 04** | 依赖 `InventorySystem` 契约（只读声明） |
| `Engine/Gameplay/Time/GameTimeSystem.{h,cpp}`、`Tests/UnitTests/Demo001TimeTests.cpp` | **Agent 05** | 使用 Win32 `GetLocalTime` |
| `Engine/Renderer/...` 或 `Demo001/Source/Game/DayNightController.{h,cpp}` | **Agent 05** | 仅通过现有公开 setter 驱动渲染，不改渲染后端 |
| `Demo001/Source/UI/**`、`Demo001/Content/Fonts/**` | **Agent 06** | 只读 ECS 组件；基于 `AetherImGui` |
| `Demo001/Source/Main/main.cpp`、`Demo001/Source/Game/Demo001Config.{h,cpp}`、`Engine/Gameplay/Save/SaveGameSystem.{h,cpp}`、`Demo001/GameProject.json` | **Agent 07** | 应用入口与存档；不改 `Runtime/Main/main.cpp` |
| `Tools/Demo001SceneBuilder/main.cpp`、`Content/Demo001/Scenes/Demo001Manor.scene.json`、`Content/Demo001/Models/**`、`Content/Demo001/Textures/**`、`Demo001/Docs/AssetLicenses.md` 资产条目 | **Agent 02** | 场景与程序化资产；不得改既有 `ManorEstate.scene.json` / `OpenWorldTest.scene.json` |
| `Tests/IntegrationTests/Demo001*Tests.cpp`、`Tests/Baselines/Demo001_*.png`、`Build/smoke_demo001.py`、`Demo001/Docs/TestReport.md`、`Demo001/Docs/PerformanceReport.md` | **Agent 08** | QA、性能、截图、报告；不得改业务实现 |

> `Content/Demo001/` 为场景与资产根目录（GameProject `ContentDirectory="Content"` 天然可见）；`Demo001/Source/` 为 C++ 源码；`Demo001/Docs/` 为文档；`Demo001/Saves/` 为运行时存档。

## 3. Git 分支策略

- 基线：`develop`（`6996be8` / `cbbc617`，420/420 CTest、Git 干净）。
- 从 `develop` 切出 `feature/demo001`，所有 Demo001 提交落在该分支，提交格式遵循项目规范 13：`feat(demo001-mX): ...` / `docs(demo001): ...` / `test(demo001): ...`。
- 每个里程碑结束打轻量 tag：`demo001-m0` … `demo001-m5`，并提交阶段报告等待批准；未经批准不得推进下一里程碑。
- M5 验收通过后再合并回 `develop`；期间若 `develop` 有引擎 Hotfix，由 Agent 00  cherry-pick 到 `feature/demo001`。
- 禁止强推、禁止 `--no-verify`、禁止在工作区不干净时提交。

## 4. Task ID 拆分、依赖与验收条件

### M0 — 架构、接口和任务准备（当前阶段，Agent 00）

| Task ID | 内容 | 依赖 | 验收条件 |
|---|---|---|---|
| D001 | 审查 AetherEngine 现有模块与可用接口 | — | 4 路只读源码调研完成，接口清单归档 |
| D002 | 生成 `Demo001/Docs/Architecture.md` | D001 | 复用映射、分层、主链路、AD-01…AD-08 决策齐全 |
| D003 | 生成 `Demo001/Docs/GameplayContracts.md` | D001 | 组件字段、系统 API、不变量、存档与昼夜契约冻结 |
| D004 | 生成 `Demo001/Docs/AgentAssignments.md` | D002, D003 | 9 Agent 分工、文件所有权、Git 策略、D001–D032 拆分齐全 |
| D005 | 生成 `Demo001/Docs/AssetLicenses.md` 模板与 M0 阶段报告，提交 `demo001-m0` | D002–D004 | 资产 8 字段模板、里程碑报告、Git 干净、等待批准 |

### M1 — 第三人称角色控制（Agent 01，可与 M2 并行）

| Task ID | 内容 | 依赖 | 验收条件 |
|---|---|---|---|
| D006 | `CharacterController` 增 `SetCameraDistance/GetCameraDistance` + `CharacterInput::WheelDelta` + `BuildCharacterInput` 滚轮采集 | D003 | Debug/Release 编译零警告；既有角色/庄园测试不回归 |
| D007 | `Demo001/Source/Game/Demo001Config.{h,cpp}` 出生点/相机/命令行 `--spawn` | D003 | 单测覆盖默认与 `--spawn=x,y,z` 解析 |
| D008 | Build/Debug/Release 编译 + 角色移动/跳跃/相机跟随/滚轮/地形贴合验收 | D006, D007 | MSVC x64 通过；WASD/Shift/Space/滚轮/碰撞人工或自动验收；0 Debug Layer 错误；提交 `demo001-m1` |

### M2 — 庄园环境搭建与资产（Agent 02，可与 M1 并行）

| Task ID | 内容 | 依赖 | 验收条件 |
|---|---|---|---|
| D009 | 生成程序化资产：树木、灌木、花草、餐桌椅、人物骨骼 glTF + Idle/Walk/Run/Jump clip | D003 | 每个资产可经 `GLTFImporter` 加载；无第三方不明来源 |
| D010 | 生成 150m×150m 地形高度场 + 4 层 splat（草地/土路/溪岸/林下）+ 土路样条控制点 | D003, D009 | `TerrainComponent`/`RoadSpline` 可加载；土路贴合地形无穿插 |
| D011 | `Tools/Demo001SceneBuilder` 经 `SceneSerializer` 生成 `Content/Demo001/Scenes/Demo001Manor.scene.json` | D009, D010 | 含房屋、小溪、树木、土路、草地、餐桌椅、灌木花草、出生点、太阳与环境光；`--verify` 往返通过 |
| D012 | Editor 中打开 `Demo001Manor.scene.json` 验证可编辑、可保存 | D011 | Editor 启动无 ERROR，场景实体可见 |
| D013 | 填写 `Demo001/Docs/AssetLicenses.md`（8 字段/资产） | D009–D011 | 全部资产有名称/来源/作者/许可证/下载地址/限制/商用/修改字段，无许可证不明项 |
| D014 | 场景视觉验收与 `demo001-m2` 阶段报告 | D011–D013 | 任务书 §11 场景验收 7 项全过；提交 `demo001-m2` |

### M3 — 背包、角色状态与交互（Agent 03 + Agent 04 并行）

| Task ID | 内容 | 依赖 | 验收条件 |
|---|---|---|---|
| D015 | `SceneSerializer.cpp` 追加 `"inventory"/"stats"/"interaction"/"gameTime"` 可选节点（Agent 00） | D003 | 既有 420 CTest 与 18 基准图零回归 |
| D016 | `InventorySystem` + 20 槽拾取/丢弃/堆叠/负重 + `Demo001InventoryTests` | D015 | 单测全过；负重 = Σ(Count×Weight) |
| D017 | `CharacterStatsSystem` + Health/Stamina/Hunger/Thirst/MovementSpeed/CarryWeight + `Demo001StatsTests` | D015, D016 | 单测全过；UI 无独立状态变量 |
| D018 | M3 背包/状态阶段编译与报告 | D016, D017 | Debug/Release `/W4` 零警告；提交阶段性 `feat` |
| D019 | `InteractionSystem`：E 键 + Camera Raycast + 距离检测 + 提示 + 地面拾取/房门开关/餐桌提示 + `Demo001InteractionTests` | D016 | 单测全过；`Interact=E` 不与 `MoveUp` 冲突 |
| D020 | M3 交互联调与 `demo001-m3` 阶段报告 | D018, D019 | 任务书 §11 Gameplay 验收 5 项全过；提交 `demo001-m3` |

### M4 — 时间与 UI（Agent 05 + Agent 06 并行）

| Task ID | 内容 | 依赖 | 验收条件 |
|---|---|---|---|
| D021 | `GameTimeSystem`：首次 `GetLocalTime`、倍率/暂停、日历推进 + `Demo001TimeTests` | D015 | 单测覆盖首次初始化、倍率、暂停、跨午夜、禁止重载重置 |
| D022 | `DayNightController`：太阳方向/颜色/天空亮度/曝光/雾统一驱动，10:00 基准对齐 | D021 | 10:00 太阳 == `{0.5000,0.6634,-0.5567}`；24h 连续无跳变；GPU 截图回归 |
| D023 | `Demo001DayNightRenderTests` + 基准图 | D022 | Debug/Release GPU 用例通过，0 Debug Layer 错误 |
| D024 | `DemoUI`：ImGui DX12+Win32 后端 + CJK 字体 + HUD 数据绑定 | D003, D017, D021 | HUD 数值与 ECS 组件逐字段一致 |
| D025 | `DemoUI`：背包 20 槽 / 角色状态 / 交互提示 / 暂停菜单 | D016, D019, D024 | 打开关闭、数量更新、提示显示、暂停冻结时间全过 |
| D026 | M4 阶段报告与 `demo001-m4` | D021–D025 | 任务书 §11 时间验收 5 项 + UI 绑定全过；提交 `demo001-m4` |

### M5 — Runtime 集成与验收（Agent 07 + Agent 08）

| Task ID | 内容 | 依赖 | 验收条件 |
|---|---|---|---|
| D027 | `SaveGameSystem` + `AetherDemo001` 可执行目标 + `Demo001/GameProject.json` + CMake 合并 | D003, D022, D025 | Debug/Release `/W4` 零警告；`AetherDemo001.exe --project=Demo001/GameProject.json` 可独立运行 |
| D028 | 主链路集成：出生点/地形跟随/动画桥接/Water+Road+Vegetation 接线/存档新建与继续 | D027, D008, D011 | 新游戏读系统时间；继续游戏恢复存档时间不重置；操作说明 `Demo001/Docs/Controls.md` |
| D029 | Gameplay 系统设计文档 `Demo001/Docs/GameplayDesign.md` | D016–D026 | 覆盖背包/状态/交互/时间/存档数据流 |
| D030 | 全量测试：Debug/Release CTest（原 420 + 新增）+ 18 既有基准图不回归 + `Build/smoke_demo001.py` 18+ 冒烟 | D027–D029 | 全 PASS，0 Debug Layer 错误 |
| D031 | 性能报告 `Demo001/Docs/PerformanceReport.md` + 测试报告 `Demo001/Docs/TestReport.md` + 最终演示截图 | D030 | 复用 `GlobalPerformanceStats`/`PerformanceBudget`/`SavePngRGBA8`；无持续增长内存泄漏 |
| D032 | `AetherGamePackager` 独立打包 + `--verify-only` + M5 最终验收报告与 `demo001-m5` | D030, D031 | 任务书 §11 工程验收全过、Git 干净、向项目负责人交付 10 项内容 |

## 5. 里程碑门（任务书 §13）

M0 →（批准）→ M1 ∥ M2 →（批准）→ M3 →（批准）→ M4 →（批准）→ M5 →（批准）→ 合并 `develop`。

每个里程碑结束，Agent 00 必须暂停并输出阶段报告（完成项、验收证据、遗留问题、下一里程碑开工请求），**等待项目负责人明确批准后再启动下一里程碑**。
