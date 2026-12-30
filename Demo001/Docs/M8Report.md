# Demo001 M8 角色与交互系统完善 — 阶段报告

> 日期：2026-12-30
> 分支：`feature/demo001`
> 范围：按 V2.0 任务书 **M8-02 截断处** 补齐角色动画主体（Idle / Walk / Run / Jump / Fall / Land）。M8 后续细项待项目负责人提供完整原文后再实施。

## 一、任务书截断说明

V2.0 任务书原文在 `M8-02 角色动画：完善：Idle / Walk -` 处截断，M8-02 余下条目与 M8-03 之后的交互/基础生存玩法细项均未送达。已明确的信息：

- `M8-01 角色控制完善（WASD/Shift/Space/鼠标相机/滚轮缩放/斜坡/相机碰撞）` —— 引擎与 Demo001 已有实现，但尚无 M8 专项验收记录。
- `M8-02 角色动画：完善：Idle / Walk / Run / Jump 等` —— 本轮按此范围补齐。

## 二、M8-02 角色动画实现

### 2.1 参数驱动状态机

新增 `Demo001/Source/Game/CharacterAnimationRig.h/.cpp`，消费 `Character.gltf` 的 4 个 clip（Idle 2.0s / Walk 1.0s / Run 0.64s / Jump 0.9s），构建 **6 状态 / 20 条转换** 的 `Animation::AnimationStateMachine`：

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
- `main.cpp`：初始化后装配 `CharacterAnimationRig` 并调用 `m_animations.SetStateMachine(m_player, ...)`；每帧 `UpdateCharacterAnimationBridge(deltaTime)` 更新动画参数，原 `AnimationController::Play` 分支降级为无有效 rig 时的兜底。

## 三、验收结果

| 项 | 结果 |
|---|---|
| 新增单测 `Demo001AnimationTests` | **5/5 PASS**（状态构建、Idle/Walk/Run 交叉淡化与步频、Jump→Fall→Land 序列、快速打断不卡死、非法 clip 拒绝） |
| 既有动画回归 | `Stage8AnimationTests` 5/5、`Stage12AnimationTests` 19/19 PASS |
| CTest | Debug **478/478 PASS**、Release **478/478 PASS**（`-j 4`） |
| 编译 | Debug / Release `/W4` 零警告零错误 |
| Demo001 实机 | 日志 `M8-02 character animation rig ready: Idle/Walk/Run/Jump/Fall/Land`，0 `[ERROR]` / 0 `[WARNING]` |
| 截图 | `Compare/M8/01_m802_idle.png`（Debug）、`02_m802_release_idle.png`（Release） |

## 四、未完成 / 待细项

1. **M8-02 截断后的角色动画条目**：转身、急停、受击、游泳、交互动作、动画调试可视化等需待完整任务书确认。
2. **M8-01 专项验收**：代码已具备斜坡限制（`MaxSlopeDegrees = 48°`）、相机碰撞、滚轮缩放，但未做起伏地形坡度行走与全庄园无穿模行走的实测记录。
3. **M8-03+ 交互与基础生存玩法**：等待用户提供 M8 细项原文后逐条实施。

## 五、改动文件清单

- `Engine/Animation/AnimationStateMachine.h/.cpp`
- `Engine/Renderer/Scene/AnimationSystem.cpp`
- `Demo001/Source/Game/CharacterAnimationRig.h/.cpp`（新增）
- `Demo001/Source/Main/main.cpp`
- `Demo001/Tests/Demo001AnimationTests.cpp`（新增）
- `CMakeLists.txt`
- `Demo001/Docs/M8Report.md`（新增）、`Demo001/Docs/TestReport.md` 第 13 节
