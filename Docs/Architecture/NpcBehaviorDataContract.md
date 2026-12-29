# OW-018 NPC 行为系统数据契约

本文件固定 `OW-018` NPC 行为树框架及其与 `OW-016 CharacterController`、`OW-017 INavigationQuery`、`OW-008/009 Cell` 生命周期、`ScriptRuntime` Lua 绑定的接口约定。不引入新的第三方依赖；遵循规范 12.2「先冻结接口契约再实现」。

## 1. 坐标、单位与依赖方向

- 引擎左手系、Y 轴向上，米 / 秒；NPC 脚底位置与 `CharacterComponent`、`NavPathPoint`、`ITerrainQuery::HeightAt` 一致。
- 依赖链：`AetherGameplay`（`Engine/Gameplay/AI/**`）→ `AetherScene`（`NpcComponent`、JSON、`Scene::World`）+ `AetherPhysics`（`JPH::CharacterVirtual`）+ `AetherWorld`（`ITerrainQuery`、`CellEvent`）+ `AetherCore`；`AetherScripting` **不反向依赖** `AetherGameplay`，仅通过 `ScriptBindings` 回调接入。
- 玩家位置来自 `OW-016 CharacterController::GetSnapshot().FeetPosition`（角色模式）或 `Camera::Position`（自由飞行），由 Runtime 注入 `NpcSystem::Tick`，作为 NPC 感知与交互目标。

## 2. ECS 数据组件 `Engine/Scene/Component/NpcComponent.h`

纯数据，无 AI/Physics/Renderer/Script 依赖，经 `SceneSerializer` 的 `"npc"` 节点完整往返：

```cpp
struct NpcComponent {
    enum class Role : uint8_t { Villager, Guard, Merchant, Follower };
    enum class Task : uint8_t { Idle, Patrol, Investigate, Combat, Interact, Trade };
    enum class MotionState : uint8_t { Idle, Walk, Run, Blocked };
    std::string BehaviorTree;
    uint32_t GroupId = 0, FollowTargetId = 0;
    Role NpcRole = Role::Villager;
    Task CurrentTask = Task::Idle;
    MotionState Motion = MotionState::Idle;
    float WalkSpeed = 2.2f, RunSpeed = 4.5f;
    float SightRange = 18.0f, SightFovDegrees = 110.0f, HearingRange = 8.0f;
    float AttackRange = 2.0f, AttackDamage = 8.0f;
    float Health = 100.0f, MaxHealth = 100.0f;
    float RepathInterval = 0.75f, ArriveRadius = 0.6f;
    int32_t Gold = 0, InventoryCapacity = 8, GoalItemCount = 0;
    bool Active = true, Sleeping = false;
    Math::Vector3 HomePosition{}, GoalPosition{};
};
```

## 3. 行为树核心 `Engine/Gameplay/AI/BehaviorTree.h/.cpp`

- 状态 `BtStatus { Success, Failure, Running }`；`BtContext { NpcId, DeltaTime, ElapsedTime, Position, NpcComponent&, Blackboard&, INpcBehaviorHost& }`。
- 节点：
  - 复合：`BtSequenceNode`（顺序，遇 Failure 即止，Running 记忆子节点）、`BtSelectorNode`（回落，遇 Success 即止，Running 记忆）、`BtParallelNode`（`requireAll` / `failOnAny`）。
  - 装饰：`BtInverterNode`（Success↔Failure，Running 透传）、`BtCooldownNode`（成功/失败后按 `seconds` 冷却）。
  - 叶子：`BtConditionNode` / `BtActionNode` 通过 `INpcBehaviorHost::EvaluateCondition` / `ExecuteAction` 分派到内建动作集。
- `BehaviorTree::Tick` 在返回 `Success`/`Failure` 时自动 `Reset()`，`Running` 时保留复合节点游标；`BehaviorTreeLibrary` 按名保存 `shared_ptr<BehaviorTree>`，同名 `Define` 递增 `Revision`（热重载），已注册 NPC 通过名称解析到新树，无悬空引用。
- JSON spec 使用 `Scene::Serialization::JsonValue::Parse`，最大嵌套深度 32：

```json
{"type":"selector","children":[
  {"type":"sequence","children":[
    {"type":"condition","name":"target_visible"},
    {"type":"condition","name":"is_target_in_attack_range"},
    {"type":"action","name":"set_task_combat"},
    {"type":"action","name":"attack_target"}
  ]},
  {"type":"sequence","children":[
    {"type":"action","name":"set_task_patrol"},
    {"type":"action","name":"patrol"}
  ]}
]}
```

### 3.1 内建条件

`always`、`never`、`has_target`、`target_visible`、`heard_sound`、`is_at_home`、`is_at_goal`、`is_target_in_attack_range`、`is_healthy`、`is_dead`、`has_goal_items`（黑板 `required_items`，默认 3）、`is_group_leader`、`is_sleeping`。

### 3.2 内建动作

- 任务：`set_task_idle` / `set_task_patrol` / `set_task_investigate` / `set_task_combat` / `set_task_interact` / `set_task_trade`。
- 移动：`move_to_target`、`move_to_last_known`、`move_to_home`、`move_to_goal`、`patrol`（围绕 HomePosition 8 点巡逻）、`investigate_sound`、`follow_leader`；均走 `NpcPathFollower` + `INavigationQuery`。
- 最小闭环：`attack_target`（进入攻击范围后扣减黑板 `target_health` 并累计 `stats.Attacks`）、`interact`、`collect_item`（到达后 `GoalItemCount++`、`stats.ItemsCollected++`）、`trade`（达成 `required_items` 后转 `Gold += GoalItemCount * 5` 并清零）、`heal`、`wait`、`idle`。

### 3.3 黑板 `Engine/Gameplay/AI/BehaviorTreeTypes.h`

`BlackboardValue` 支持 `Bool / Float / Int / Vector3 / String`；标准键在 `NpcKeys`：`target_position`、`last_known_target`、`target_npc_id`、`has_target`、`target_visible`、`goal_position`、`patrol_index`、`wait_remaining`、`item_count`、`group_role`、`sound_position`、`sound_radius`、`behavior_revision`。

## 4. 感知、路径跟随与调度

- `NpcPerception`：视锥（`SightRange`、`SightFovDegrees`、遮挡由 `INavigationQuery::HasLineOfSight` 提供）、听觉（`min(HearingRange, sound.Radius)`）、短期记忆 `TargetMemorySeconds`（默认 5 s）。
- `NpcPathFollower`：消费 `INavigationQuery::FindPath` 的漏斗平滑结果，逐点推进、到达半径判定、重寻路节流；`SetAutoRepath(false)` 时由 `NpcSystem` 统一按帧预算调度。
- `NpcScheduler`：按 `CellSize` 映射 `World::CellCoord`（与 `WorldSpace::CellAt` 一致），round-robin 限制每帧路径查询数，维护群体（GroupId，leader = 最小 NPC id）与活跃集合。
- `NpcSystem`：每个活跃 NPC 持有一个 `Physics::CharacterHandle`（`JPH::CharacterVirtual` 胶囊），通过 `PhysicsWorld::SetCharacterVelocity` + `UpdateCharacter` 做物理碰撞；每帧叠加邻域分离力（`SeparationRadius` / `SeparationStrength`）避免 NPC 相互重叠；无导航时退化为地面高度贴合的运动学移动。
- Cell 卸载：`SetCellActive(cell, false)` 或 `World::CellEventType::Deactivated` 触发 `SleepAgent`，销毁物理句柄、清空路径与黑板、置 `Sleeping=true`、`Active=false`；仅持有 `EntityId` + `Agent` 值对象，无裸指针，重载后按同一配置恢复。

## 5. Lua 绑定与热重载 `ScriptRuntime` / `ScriptBindings`

| Lua 函数 | 说明 |
|---|---|
| `engine.define_behavior(name, json_spec)` | 注册/替换行为树，返回 bool；热重载时同名替换并递增 revision |
| `engine.assign_behavior(npc_name, tree_name)` | 为指定 NPC 分配行为树 |
| `engine.set_npc_goal(npc_name, x, y, z)` | 设置导航目标 |
| `engine.get_npc_position(npc_name)` | 返回 x,y,z 或 nil |
| `engine.get_npc_state(npc_name)` | 返回 `"Task|Motion|Health"` 或 nil |
| `engine.get_npc_count()` | 当前注册 NPC 数量 |
| `engine.emit_sound(x, y, z, radius)` | 发出听觉事件，触发 NPC 调查 |

示例脚本 `Content/Scripts/NpcBehavior.lua` 提供纯 Lua 树表 → JSON 编码器与三套默认行为树（villager / guard / merchant），并在 `OnScriptReloaded` 重新定义/分配。所有回调可选，未绑定时返回安全默认值。

## 6. Runtime opt-in 与回归保护

`Runtime/Main/main.cpp` 扫描场景中 `NpcComponent` 实体；**数量为 0 时完全不初始化导航与 NPC 系统**，保持既有 9 张固定场景基准图与 Demo 行为不变。存在 NPC 时通过 `SceneTerrainBridge` 将 `Scene::TerrainComponent` 适配为 `ITerrainQuery`，烘焙 NPC 周边 3×3 Cell 的导航网格，订阅 `WorldPartition::GetLifecycle()`，并在 `TickGame` 中调用 `NpcSystem::Tick` + `SyncToWorld`。

## 7. 验证证据

- `Tests/UnitTests/Stage12NpcTests.cpp`：12 项单测（节点组合、失败传播、并行/装饰、Running 记忆、黑板、JSON 解析与热重载 revision、视锥/听觉、路径推进、Cell 调度/群体、序列化往返、任务/物品/战斗最小闭环、Cell 卸载与 Lua 热重载）。
- `Tests/IntegrationTests/Stage12NpcIntegrationTest.cpp`：24 NPC 同屏寻路 + 分离避障 + 平均帧时间预算 + Cell 卸载/恢复无悬空句柄。
