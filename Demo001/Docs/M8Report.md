# Demo001 M8 角色与交互系统完善 — 阶段报告

> 日期：2026-12-30
> 分支：`feature/demo001`
> 范围：V2.0 任务书 **M8-02 角色动画** 主体 + 截断后常见做法补齐（11 状态 + 上半身交互叠加层）；M8 原文已在 [`V2TaskSpec.md`](V2TaskSpec.md) 中从截断处补全并逐条对照。

## 一、任务书截断与补全说明

V2.0 任务书原文在 `M8-02 角色动画：完善：Idle / Walk -` 处截断。已按常见做法将 M8 原文补全并落盘为 `V2TaskSpec.md`（原文逐字保留，补全部分以分隔线标明）：

- `M8-01 角色控制完善` —— 引擎与 Demo001 已有实现，并完成 8 项专项实测（详见 [`M801ControlValidationReport.md`](M801ControlValidationReport.md)）。
- `M8-02 角色动画` —— 已补齐，并按第三人称开放世界常见做法补足截断后的转身/急停/游泳/交互/受击动作。
- `M8-03 交互系统完善`、`M8-04 基础生存玩法`、`M8-05 HUD 反馈与调试可视化`、`M8 验收` —— 按 V2.0 总目标与既有模块接口补全原文，作为后续实施依据。

## 二、M8-02 角色动画实现

### 2.1 参数驱动状态机（基础运动）

新增 `Demo001/Source/Game/CharacterAnimationRig.h/.cpp`，消费 `Character.gltf` 的 4 个基础 clip（Idle 2.0s / Walk 1.0s / Run 0.64s / Jump 0.9s），构建 **6 状态 / 20 条转换** 的 `Animation::AnimationStateMachine`：

| 状态 | Clip | 循环 | 播放速率 | 说明 |
|---|---|---|---|---|
| Idle | Idle | 是 | 1.0 | 站立呼吸 |
| Walk | Walk | 是 | `clamp(Speed / 2.6, 0.75, 1.50)` | 步频与实际速度匹配 |
| Run | Run | 是 | `clamp(Speed / 5.4, 0.85, 1.50)` | 冲刺步频匹配 |
| Jump | Jump | 否 | 1.0 | 上升段，快速切入（0.10s 淡化） |
| Fall | Jump | 否 | 0.35 | 下落段慢放，避免循环感 |
| Land | Idle | 否 | 1.0 | 落地缓冲，0.18s 后按速度回到移动状态 |

驱动参数：`Speed`（水平速度 m/s）、`Grounded`（0/1）、`VerticalVelocity`（m/s）、`Locomotion`（0=Idle / 1=Walk / 2=Run，滞回阈值 `0.35 m/s`、`4.2 m/s`）。

转换优先级与淡化：空中转换优先（100 / 95 / 90 / 85，0.10–0.18s），地面移动转换次之（62–44，0.18–0.28s），`Jump → Fall`、`Fall/Jump → Land`、`Land → Locomotion` 带 `ExitTime` 防抖；中断交叉淡化时冻结当前混合姿态，避免跳变。

### 2.2 引擎侧通用支撑（同步修复）

- `AnimationStateMachine::SetStateSpeed()` / `SetStateLoop()`：支持运行时步频自适应与非循环状态。
- `AnimationStateMachine::Tick()` 新增 `m_realStateTime`：ExitTime 改为按真实秒数计，不再受 `State::Speed` 缩放影响（与头文件注释的 "seconds" 语义一致；Fall 0.35 倍速下 ExitTime 仍准确）。
- `AnimationSystem::Tick()`：节点轨道动画优先取 `StateMachine` 当前状态的 Clip，避免状态机接管后仍使用 `Controller` 的旧 clip。
- `AnimationSystem::GetSkeleton()`：暴露实体绑定骨架，供上半身动画层掩码构建。
- `main.cpp`：初始化后装配 `CharacterAnimationRig` 并调用 `SetStateMachine()` / `SetLayerStack()`；每帧 `UpdateCharacterAnimationBridge(deltaTime)` 更新动画参数，原 `AnimationController::Play` 分支降级为无有效 rig 时的兜底。

### 2.3 截断后常见做法补齐（11 状态 + 上层叠加）

`Tools/GenerateDemo001Assets.py` 在 `Character.gltf` 中追加 6 个程序化动作 clip（`--only-character` 支持仅重建角色资产），**前 4 个 clip 的关键帧与轨道字节级不变**，保证 Idle 基线截图一致：

| Clip | 时长 | 用途 |
|---|---|---|
| `TurnLeft` / `TurnRight` | 0.45s | 原地左右转身（髋/脊/胸偏航、脚步交替） |
| `Stop` | 0.30s | 高速移动骤停刹步（前倾、前后脚错步） |
| `Swim` | 1.10s | 循环游泳（浮水、交替划臂与打腿） |
| `Interact` | 0.55s | 上半身伸手交互/拾取 |
| `Hit` | 0.35s | 受击后仰与手臂外张 |

`CharacterAnimationRig` 扩展为 **11 状态 / 70 条转换**，优先级：`Hit (220)` > `Swim (200)` > `Airborne (150/145)` > `Stop (115)` > `Turn (105)` > `Locomotion (62..44)`；新增 `TurnRate`（由 Yaw 差分短弧归一化）、`Swimming`、`Stop`、`Hit` 驱动参数：

- **原地转身**：Idle 且 `|TurnRate| > 0.85 rad/s` 进入 `TurnLeft` / `TurnRight`，停转（`< 0.35 rad/s`）或开始移动时退出。
- **急停**：地面 locomotion 骤降至 Idle 触发 0.30s 非循环 `Stop`，移动输入立即取消。
- **游泳**：`CharacterSnapshot::Swimming` 或 `MovementState::Swim` 切入循环 `Swim`，速率按 `clamp(Speed / 1.8, 0.75, 1.40)` 自适应，出水后淡入地面状态。
- **受击**：`TriggerHit()` 以 0.06s 淡入打断任意状态，0.35s 后按速度恢复；同时取消交互层。
- **上半身交互叠加**：`Interact` 不占用状态机状态，而通过 `AnimationLayerStack` 的 `Override` 层 + `BoneMask`（Spine / Chest / Head / 双臂，不含腿骨）叠加，前 0.12s 淡入、后 0.15s 淡出；`m_interactions.Execute()` 成功时 `TriggerInteract()`，因此可边走边拾取而不打断步态。
- `Tools/Demo001SceneBuilder/main.cpp` 同步把 `PlayerCharacter.animation.clips` 扩展为 `clip.0..9`；重建后场景 JSON 仅该数组由 4 项变 10 项，其余 137 实体与地形数据完全一致。

## 三、验收结果

| 项 | 结果 |
|---|---|
| 单测 `Demo001AnimationTests` | **11/11 PASS**（6 状态基础、11 状态扩展、转身、急停、游泳、上半身交互层、受击打断与恢复等） |
| 既有动画回归 | `Stage8AnimationTests` 5/5、`Stage12AnimationTests` 19/19 PASS |
| CTest | Debug **484/484 PASS**、Release **484/484 PASS**（`-j 4`） |
| 编译 | Debug / Release `/W4` 零警告零错误 |
| 冒烟 | `smoke_ow026.py` **18/18 PASS**；`smoke_demo001.py` **20/20 PASS** |
| Demo001 实机 | 日志 `M8-02 source clips=10, imported=10, skeleton=13`、`M8-02 character animation rig ready: 11-state locomotion + upper-body interact layer`，0 `[ERROR]` / 0 `[WARNING]` |
| 独立包 | `Build/Packages/Demo001-Release` **103 files / 62,152,834 bytes `VERIFIED`**；包内 Character.gltf 与场景 JSON 哈希同源一致，包内运行同样启用 11 状态 + 交互层 |
| 截图 | `Compare/M8/01_m802_idle.png`、`02_m802_release_idle.png`、`03_m802_extended_idle.png`、`04_m802_packaged_idle.png`（Idle 画面与 M7 基线一致） |

## 四、与补全后 M8 任务书逐条对照

对照依据：`V2TaskSpec.md`（M8-01 为原文，M8-02 续写与 M8-03~M8-05 为按常见做法补全）。

| 任务号 | 细项 | 状态 | 说明 / 缺口 |
|---|---|---|---|
| M8-01 | 角色控制 11 项 | **已完成** | 8 项专项实测全部通过，覆盖地形坡度分布（max 30.12° < 48° 上限）、可通行坡贴地行走、60° 陡坡拒绝上坡/允许下坡、相机碰撞回缩与恢复、地形遮挡抬升、滚轮缩放边界、跳跃/重力与转向；全庄园 78.07m 行走 0 穿地/浮空/相机穿地。实测中发现并修复「地形仅由 `ITerrainQuery` 提供时跳跃失效」缺陷；详见 `M801ControlValidationReport.md` |
| M8-02 | Idle / Walk / Run / Jump / Fall / Land / Turn / Stop / Swim / Interact / Hit | **已完成** | 11 状态 / 70 条转换、10 个 clip、上半身交互叠加层、步频自适应与中断冻结；受击触发源 `TriggerHit()` 已就绪，待伤害系统调用 |
| M8-03 | 交互系统完善 | **已完成（主体）** | 房门开关、46 个可重复采集点（12–20 秒冷却）、2 处溪边饮水、3 处检视、消耗品使用、交互反馈与存档一致性全部落地（详见第五节）；仅独立的交互音效反馈未单独接入 |
| M8-04 | 基础生存玩法 | **已完成** | 体力耗尽强制步行与 25 点恢复阈值、负重 >70% 线性降速至 0.55x、饥饿/口渴归零持续扣血、死亡弹窗与庄园起点重置（满状态、背包清空、门/采集点与时间保留）、3 条原子制作配方、手动存档（F5/暂停菜单）与新游戏、schema `1.2` 兼容 `1.0/1.1` 存档；7 项专项单测全过（详见第八节） |
| M8-05 | HUD 反馈与调试可视化 | **部分完成** | `HudPanel` 已显示四项状态条与数值、负重/上限、移动速度、交互提示，以及 M8-04 的低状态/体力耗尽/负重警告；M8-03/04 已补齐拾取/采集/饮水/开关门/食用/制作/保存/死亡重置通知；仍缺动画状态名、当前 clip 与混合权重的调试可视化开关 |
| M8 验收 | 控制/动画/交互/生存/HUD/测试/截图/打包 | **部分完成** | Debug / Release CTest **506/506 PASS**、冒烟 18/18 + 20/20、独立包 VERIFIED；M8-01、M8-03、M8-04 专项实测/单测与对比截图齐备；仍缺 M8-05 动画状态调试可视化 |

### 优先补齐顺序

1. M8-05 动画状态调试可视化与 M8 端到端验收。

## 五、M8-03 房门 / 采集 / 饮水 / 消耗品实现与验收

### 5.1 引擎层能力（复用既有系统）

- `InteractionComponent` 新增 `Harvest`、`DrinkWater` 与 `CooldownSeconds` / `CooldownDuration`；`SceneSerializer` 同步读写新类型与冷却字段。
- `InteractionSystem`：新增 `Tick(world, dt)` 递减采集冷却；`Execute(..., std::string* feedback)` 扩展 `Harvest`（写入背包并启动冷却，不销毁实体）、`DrinkWater`（恢复 `Thirst` 最多 +35）、`ToggleDoor` / `PickupItem` / `InspectDiningTable` 反馈文本；冷却中的采集点自动退出候选。
- `InventorySystem::UseConsumable()`：按 `Food` 类别消耗 1 个物品并恢复 `Hunger`（apple +18 / bread +32 / berry +12），同步 `CarryWeight`；满饥饿或非食物拒绝。
- `SaveGameSystem`：存档 schema 升至 `1.1`（兼容旧 `1.0`），新增 `interactions` 数组持久化门状态、采集冷却与已消耗拾取，`ApplyToWorld()` 恢复门旋转 ±90°。
- `UiDataBinding::UseSlot()` 与 `InventoryPanel`「使用」按钮；交互 / 使用反馈走既有 `m_notification` toast，UI 不持有权威玩法状态。

### 5.2 场景与资产

- 新增程序化 `ManorDoor.gltf`（1.55 × 2.52 m 橡木门板 + 锻铁铰链/门环，复用 `ManorDetailAtlas`，铰链位于局部 x=0），`--only-door` 仅重建该资产；`ManorFrontDoor` 置于正门入口，门板完整可见且绕铰链旋转 ±90°。
- 场景内序列化 **52 个交互节点**：`ToggleDoor` ×1（正门）、`Harvest` ×46（`Flower_0..23` 药草 12s、`Shrub_0..11` 浆果 12s、7 棵橡树苹果 20s、`FirewoodStack` 木柴 15s、2 座石花坛石块 18s）、`DrinkWater` ×2（`CreekWater` / `CreekWaterEast`）、`InspectDiningTable` ×3（两餐桌 + 石井）。
- 场景 138 entities / 98 MeshRenderer（97 可见 `RenderItem` + 1 隐藏水面锚点），仍远低于 `kMaxRenderItems = 128`；`EnsureGameplayComponents()` 兜底播种同步改为可重复 `Harvest`。

### 5.3 验收

| 项 | 结果 |
|---|---|
| 新增专项单测 | `Demo001InteractionTests` +5（采集冷却与恢复、满背包拒绝、饮水、存档交互状态）、`Demo001InventoryTests` +2（消耗品、序列化往返）、`Demo001UiTests` +1（UseSlot 委托） |
| CTest | Debug **491/491 PASS**、Release **491/491 PASS**；编译 `/W4` 零警告零错误 |
| 冒烟 | `smoke_ow026.py` **18/18 PASS**；`smoke_demo001.py` **20/20 PASS** |
| 实机与独立包 | Demo001 实机日志 `138 entities, 30 GPU meshes`，0 `[ERROR]` / 0 `[WARNING]`；`Build/Packages/Demo001-Release` **104 files / 62,335,157 bytes `VERIFIED`**，包内 `ManorDoor.gltf` 与场景 JSON 哈希同源一致，独立包截图与源一致 |
| 对比截图 | `Compare/M8/05_m803_overview.png`、`06_m803_door_closeup.png`、`07_m803_packaged_overview.png` |

## 六、改动文件清单

- `Tools/GenerateDemo001Assets.py`（追加 6 个 clip + `--only-character`）、`Content/Demo001/Models/Character.gltf`
- `Tools/Demo001SceneBuilder/main.cpp`、`Content/Demo001/Scenes/Demo001Manor.scene.json`
- `Engine/Animation/AnimationStateMachine.h/.cpp`
- `Engine/Renderer/Scene/AnimationSystem.h/.cpp`
- `Demo001/Source/Game/CharacterAnimationRig.h/.cpp`（新增）
- `Demo001/Source/Main/main.cpp`
- `Demo001/Tests/Demo001AnimationTests.cpp`（新增）
- `CMakeLists.txt`
- `Demo001/Docs/V2TaskSpec.md`（新增：V2.0 原文逐字保留 + M8 补全续写）
- M8-03：`Engine/Scene/Component/InteractionComponent.h`、`Engine/Gameplay/Interaction/InteractionSystem.h/.cpp`、`Engine/Gameplay/Inventory/InventorySystem.h/.cpp`、`Engine/Gameplay/Save/SaveGameSystem.h/.cpp`、`Engine/Scene/Serialization/SceneSerializer.cpp`、`Demo001/Source/UI/UiDataBinding.h/.cpp`、`Demo001/Source/UI/InventoryPanel.cpp`、`Demo001/Source/Main/main.cpp`、`Demo001/Tests/{Demo001InteractionTests,Demo001InventoryTests,Demo001UiTests}.cpp`、`Tools/GenerateDemo001Assets.py`、`Content/Demo001/Models/ManorDoor.gltf`（新增）、`Tools/Demo001SceneBuilder/main.cpp`、`Content/Demo001/Scenes/Demo001Manor.scene.json`
- M8-01：`Engine/Gameplay/Character/CharacterController.cpp`（修复地形查询世界跳跃判定）、`Demo001/Tests/Demo001ControlValidationTests.cpp`（新增 8 项专项实测）、`CMakeLists.txt`（注入 `AETHER_DEMO001_SCENE_PATH`）
- `Demo001/Docs/M8Report.md`、`Demo001/Docs/M801ControlValidationReport.md`（新增）、`Demo001/Docs/TestReport.md` 第 13–17 节、`Controls.md`、`AssetLicenses.md`
- M8-04：`Engine/Scene/Component/CharacterStatsComponent.h`、`Engine/Gameplay/Character/CharacterStatsSystem.h/.cpp`、`Engine/Gameplay/Character/CharacterController.h/.cpp`、`Engine/Gameplay/Crafting/CraftingSystem.h/.cpp`（新增）、`Engine/Gameplay/Inventory/InventorySystem.h/.cpp`、`Engine/Gameplay/Save/SaveGameSystem.h/.cpp`、`Demo001/Source/UI/{UiDataBinding,DemoUI,HudPanel,InventoryPanel,PauseMenu}.h/.cpp`、`Demo001/Source/UI/DeathOverlay.h/.cpp`（新增）、`Demo001/Source/Main/main.cpp`、`Demo001/Tests/Demo001SurvivalTests.cpp`（新增）、`Demo001/Tests/Demo001StatsTests.cpp`、`CMakeLists.txt`

## 七、M8-01 坡度 / 相机碰撞专项实测摘要

完整数据与方法见 [`M801ControlValidationReport.md`](M801ControlValidationReport.md)。

| 实测维度 | 关键数据 |
|---|---|
| 地形坡度分布 | 4096 采样 max `30.1194°`、p99 `22.2613°`，>48° 为 0；角色上限 **48°**（场景配置，`32°` 是植被散布上限） |
| 可通行坡与全庄园行走 | 道路 31.45m + 全庄园 78.07m；最大贴地误差 `0m`、最大坡度 `10.8902°`，穿地/浮空/超坡/相机穿地均 0 |
| 陡坡拒绝 | 60° 合成坡上坡被拒（`x=0`、`grounded=0`），下坡可滑落（`x=-5.57m`） |
| 相机碰撞 | 静态墙遮挡 `4.20743m → 1.49308m`（留白 0.25m、射线无遮挡），移除后恢复；45° 坡地形遮挡抬升至离地 `0.25m` |
| 缩放 / 跳跃 / 转向 | 缩放 clamp `[1.2, 8.0]m`；跳跃峰值 `+0.933m` 并正常落地；`SetLook(+90°)` 相机跟随至角色后方 |
| 缺陷修复 | 修复纯 `ITerrainQuery` 地形（无 Jolt 地面刚体）时 `Space` 跳跃失效：`wasGrounded = m_snapshot.Grounded || previous.Grounded` 且跳过起跳首帧的速度清零 |
| 验证 | `Demo001ControlValidationTests` **8/8 PASS**；Debug / Release CTest **499/499 PASS**，冒烟 18/18 + 20/20，独立包 `VERIFIED`；实机四出生点截图 `Compare/M8/10_m801_*.png` 与独立包 `11_m801_packaged.png` |

## 八、M8-04 基础生存玩法实现与验收

### 8.1 权威状态与核心规则（复用 `CharacterStatsComponent` / `CharacterStatsSystem`）

- `CharacterStatsComponent` 新增 `SprintExhausted`（体力耗尽闭锁标记），与 Health / Stamina / Hunger / Thirst / CarryWeight 同属 ECS 权威组件；UI 与 `CharacterController` 均不持有独立状态副本，只通过 `UiDataBinding::ReadHud()` 和 `SetMovementSpeedScale()` / `SetSprintAllowed()` 消费。
- `CharacterStatsSystem::Update()`：
  - **体力**：奔跑 `18/s`、非奔跑 `12/s`；`Stamina` 归零且仍在冲刺请求时置 `SprintExhausted=true`，立即强制步行；仅当 `Stamina >= 25` 才清除闭锁（`kSprintResumeThreshold`），按住 Shift 不会在阈值附近来回抖动。
  - **负重**：超过 `MaxCarryWeight`（60 kg）的 70%（42 kg）起线性降速，到上限时 `MovementSpeed = 基础速度 × 0.55`；`CharacterStatsSystem::CarrySpeedFactor()` 为唯一速度系数来源，同步写入 `stats->MovementSpeed` 并驱动控制器移动速度。
  - **饥饿 / 口渴**：`0.6/s` / `0.9/s` 随游戏时间衰减（可经 `ExternalDrainScale` 缩放）；任一归零后持续扣 Health（每项 `2.5/s`，两者同时归零 `5/s`），Health 不会自行恢复。
  - `ResetForNewGame()` 统一恢复四项状态满值与清除闭锁；`InventorySystem::ClearInventory()` 清空 20 槽并同步 `CarryWeight=0`。
- `CharacterController` 新增 `SetMovementSpeedScale()` / `SetSprintAllowed()`，仅作用于水平行走/奔跑速度与目标状态判定，不缓存任何 vital 数值。

### 8.2 制作、消耗品与存档

- 新增 `Engine/Gameplay/Crafting/CraftingSystem.h/.cpp`（无状态逻辑系统）：在 20 槽副本上按 `InventorySystem` 同款堆叠/移出规则模拟整笔交易，先原子校验材料、槽位与总负重，再执行扣料与产出，失败不产生部分变更。3 条配方：
  1. `浆果 x2 + 药草 x1 → 行路口粮 x1`（Food，饥饿 +45，0.15 kg）
  2. `木材 x2 + 石块 x1 → 简易工具 x1`（Tool，1.20 kg）
  3. `药草 x2 + 浆果 x1 → 草药饮品 x1`（Food，口渴 +35、饥饿 +10，0.20 kg）
- `InventorySystem` 新增 `CountItem()` / `ClearInventory()`；`UseConsumable()` 扩展为同时支持饥饿与口渴恢复（apple +18、bread +32、berry +12、trail_ration +45、herbal_tonic +10 饥饿/+35 口渴）；新增物品定义复用现有 Content 图标，无需新增贴图资产。
- `SaveGameSystem` schema 升至 `1.2`（兼容 `1.0` / `1.1`），持久化 `SprintExhausted`，并完整覆盖 Health / Stamina / Hunger / Thirst / CarryWeight、20 槽背包以及门状态、采集冷却和已消耗拾取；新增 `Delete()` 供「开始新游戏」清槽。
- 手动存档与新游戏：`F5` 或暂停菜单「保存进度 (F5)」立即写盘；暂停菜单「开始新游戏」删除存档槽并重置状态、背包、交互状态、门旋转与游戏时间，再写回全新存档。

### 8.3 HUD 警告、死亡重置与流程

- `HudSnapshot` 的 `SprintExhausted` / `CarryPenalty` / `Starving` / `Dehydrated` / `Dead` 全部由 ECS 组件实时派生；`HudPanel` 在左上角显示 `[警告]` 文案（体力耗尽、负重过高、饥饿归零、口渴归零）。
- `InventoryPanel` 新增「制作配方」区，点击「制作」经 `UiDataBinding::CraftRecipe()` 委托到 `CraftingSystem` 并显示反馈 toast。
- `Health <= 0` 时由 `DeathOverlay` 显示死亡提示与「回到庄园起点重置 (R)」；死亡期间冻结移动/交互/时间推进与自动保存，避免覆盖原存档。重置后：生命/体力/饥饿/口渴满值、`SprintExhausted` 清零、背包 20 槽清空且负重归零、角色回到庄园起点；门与采集点状态及游戏时间保留，并立即写入存档。

### 8.4 验收

| 项 | 结果 |
|---|---|
| 新增专项单测 | `Demo001SurvivalTests` **7/7 PASS**（体力耗尽强制步行与 25 点恢复、负重降速与 HUD 提示、低状态扣血与死亡重置、3 条配方与原子失败、制作消耗品恢复饥饿/口渴、schema `1.2` 存档往返与 `1.1` 兼容、UI 警告与流程回调） |
| 既有统计单测 | `Demo001StatsTests` 6/6 PASS（`AllStatsClampToZeroAndMax` 按新低状态扣血规则更新期望） |
| CTest | Debug **506/506 PASS**、Release **506/506 PASS**；Debug / Release `/W4` 零警告零错误 |
| 冒烟 | `smoke_ow026.py` **18/18 PASS**、`smoke_demo001.py` **20/20 PASS** |
| 实机与独立包 | Release 源运行与 `Build/Packages/Demo001-Release` **104 files / 62,385,333 bytes `VERIFIED`** 均 `138 entities, 30 GPU meshes`，0 `[ERROR]` / 0 `[WARNING]`；场景 JSON 哈希同源一致 |
| 对比截图 | `Compare/M8/12_m804_overview.png`、`13_m804_packaged.png`（与 M8-01/M8-03 基线一致） |
