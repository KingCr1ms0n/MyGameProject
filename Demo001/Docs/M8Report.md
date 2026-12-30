# Demo001 M8 角色与交互系统完善 — 阶段报告

> 日期：2026-12-30
> 分支：`feature/demo001`
> 范围：V2.0 任务书 **M8-02 角色动画** 主体 + 截断后常见做法补齐（11 状态 + 上半身交互叠加层）。M8 其余阶段细项待项目负责人提供完整原文后再实施。

## 一、任务书截断说明

V2.0 任务书原文在 `M8-02 角色动画：完善：Idle / Walk -` 处截断，M8-02 余下条目与 M8-03 之后的交互/基础生存玩法细项均未送达。已明确的信息：

- `M8-01 角色控制完善（WASD/Shift/Space/鼠标相机/滚轮缩放/斜坡/相机碰撞）` —— 引擎与 Demo001 已有实现，但尚无 M8 专项验收记录。
- `M8-02 角色动画：完善：Idle / Walk / Run / Jump 等` —— 已补齐，并按第三人称开放世界常见做法补足截断后的转身/急停/游泳/交互/受击动作。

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

## 四、未完成 / 待细项

1. **M8-01 专项验收**：代码已具备斜坡限制（`MaxSlopeDegrees = 48°`）、相机碰撞、滚轮缩放，但未做起伏地形坡度行走与全庄园无穿模行走的实测记录。
2. **M8-03+ 交互与基础生存玩法**：等待用户提供 M8 细项原文后逐条实施（本轮仅补齐角色动画侧的交互动作表现，未改动玩法逻辑）。
3. **受击触发源**：`TriggerHit()` 已就绪，待伤害/战斗系统接入后调用；动画调试可视化（状态名/混合权重 HUD）亦未启用。

## 五、改动文件清单

- `Tools/GenerateDemo001Assets.py`（追加 6 个 clip + `--only-character`）、`Content/Demo001/Models/Character.gltf`
- `Tools/Demo001SceneBuilder/main.cpp`、`Content/Demo001/Scenes/Demo001Manor.scene.json`
- `Engine/Animation/AnimationStateMachine.h/.cpp`
- `Engine/Renderer/Scene/AnimationSystem.h/.cpp`
- `Demo001/Source/Game/CharacterAnimationRig.h/.cpp`（新增）
- `Demo001/Source/Main/main.cpp`
- `Demo001/Tests/Demo001AnimationTests.cpp`（新增）
- `CMakeLists.txt`
- `Demo001/Docs/M8Report.md`、`Demo001/Docs/TestReport.md` 第 13–14 节
