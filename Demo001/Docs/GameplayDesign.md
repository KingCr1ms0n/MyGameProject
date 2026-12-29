# AetherEngine Demo 001 — Gameplay 系统设计文档

> 依据：`C:/Users/ASUS/Desktop/demo开发任务书.txt` §3–§7、`Demo001/Docs/GameplayContracts.md`（M0 冻结契约）、`Demo001/Docs/Architecture.md`、M1–M4 阶段报告与 M5 `AetherDemo001` 入口源码。
> 本文描述**已实现的数据流与不变量**；M5 端到端实测结果统一标记「待 M5 实测填写」，不预先编造结论。

## 1. 设计总纲与唯一真源不变量

Demo001 是 AetherEngine 引擎能力验证项目：所有 Gameplay 能力以「**纯数据 ECS 组件 + 独立系统**」方式实现，复用 `Scene::World`、`SceneSerializer`、`PhysicsWorld`、`CharacterController`、`InputActionMap`、`AetherImGui`，不重写引擎框架。

**唯一真源不变量（UI 只读）**：

| 数据 | 唯一真源 | 写入者 | 读取者 |
|---|---|---|---|
| 背包 20 槽与负重上限 | `Scene::InventoryComponent`（挂在 `PlayerCharacter`） | `InventorySystem`、`SaveGameSystem::ApplyToWorld`、`SceneSerializer` | `InventoryPanel`、`HudPanel`、`UiDataBinding`、`SaveGameSystem::CaptureFromWorld` |
| 生命 / 体力 / 饥饿 / 口渴 / 移动速度 / 负重镜像 | `Scene::CharacterStatsComponent` | `CharacterStatsSystem`、`InventorySystem::SyncCarryWeight`、`SaveGameSystem::ApplyToWorld` | `HudPanel`、`InventoryPanel`、`UiDataBinding` |
| 交互候选与提示 | `InteractionSystem::GetCurrentCandidate()`（只读快照）+ 场景实体上的 `InteractionComponent` | `InteractionSystem::Update/Execute` | `HudPanel`（交互提示）、`UiDataBinding` |
| 游戏时间（日历、倍率、暂停） | `Scene::GameTimeComponent` | `GameTimeSystem`、`DemoUI::TogglePause`、`SaveGameSystem::ApplyToWorld` | `HudPanel`、`InventoryPanel`、`DayNightController`、`GameTimeSystem::Update` |

- `DemoUI` / `UiDataBinding` **不得**维护生命、体力、背包、时间的独立副本；暂停菜单只翻转 `GameTimeComponent::Paused`，丢弃物品委托 `InventorySystem::DropItem`（`GameplayContracts.md` §4、`Demo001/Source/UI/*`）。
- `Engine/Scene/Component/*` 保持纯数据，不持有系统指针；`SceneSerializer.cpp` 支持可选 `"inventory"`、`"stats"`、`"interaction"`、`"gameTime"` JSON 节点，缺省时既有 420 项测试与 18 张基准图零行为变化。

## 2. 20 槽背包系统

**组件**（`Engine/Scene/Component/InventoryComponent.h`）：

```text
InventoryComponent { std::array<InventoryItem, 20> Slots; float MaxCarryWeight = 60.0f; bool Enabled = true; }
InventoryItem      { Id, Name, Description, Category, IconPath, uint32_t Count, float Weight }
```

**物品定义**（`InventorySystem::RegisterDefaultItems`，7 种自研示例物品，图标相对 `Content/`）：

| Id | 名称 | Category | 单件重量 kg | StackLimit | IconPath |
|---|---|---|---|---|---|
| `apple` | 苹果 | Food | 0.15 | 20 | `Demo001/Textures/Icon_Apple.png` |
| `bread` | 面包 | Food | 0.25 | 10 | `Demo001/Textures/Icon_Bread.png` |
| `key_manor` | 庄园钥匙 | Key | 0.05 | 1 | `Demo001/Textures/Icon_Key.png` |
| `herb` | 药草 | Material | 0.08 | 30 | `Demo001/Textures/Icon_Herb.png` |
| `berry` | 浆果 | Food | 0.05 | 30 | `Demo001/Textures/Icon_Berry.png` |
| `stone` | 石块 | Material | 1.20 | 10 | `Demo001/Textures/Icon_Stone.png` |
| `wood` | 木材 | Material | 1.50 | 10 | `Demo001/Textures/Icon_Wood.png` |

**规则与数据流**：
1. `AddItem(world, owner, itemId, count)`：按 `Id` 匹配同物品槽，先堆叠至 `StackLimit`，超出后开新空槽；无空槽或新增后总重 `> MaxCarryWeight` 时**原子拒绝**（不产生半写入）。
2. `RemoveItem`：按 `Count` 扣减，减至 0 时清空槽位。
3. `DropItem(world, owner, slotIndex, worldPosition)`：在指定世界坐标生成带 `PickupItem` 交互节点的地面实体并扣减背包槽；成功返回 `true`。
4. `ComputeCarryWeight` / `SyncCarryWeight`：`CarryWeight = Σ(Count × Weight)`，同步写入 `CharacterStatsComponent::CarryWeight` 只读镜像。
5. UI 逐槽渲染 20 个槽（`#01`–`#20`），显示数量、名称、类别；点击后展示描述与 `IconPath`；当前图标以分类色块 + 类别字形表现（规避 OW-026 ImGui 用户纹理断言`，`IconPath` 数据完整保留）。

## 3. 角色状态系统

**组件**（`Engine/Scene/Component/CharacterStatsComponent.h`，字段默认初值即当前角色初始值；当前 `Demo001Manor.scene.json` 的角色实体尚无 `"stats"` 节点，由 `Demo001Application::EnsureGameplayComponents` 补挂）：

| 字段 | 默认初值 | 说明 |
|---|---|---|
| `Health` / `MaxHealth` | 100 / 100 | 生命值，Clamp `[0, MaxHealth]` |
| `Stamina` / `MaxStamina` | 100 / 100 | 体力，Clamp `[0, MaxStamina]` |
| `Hunger` / `MaxHunger` | 100 / 100 | 饥饿度，100 = 饱食 |
| `Thirst` / `MaxThirst` | 100 / 100 | 口渴度，100 = 不渴 |
| `MovementSpeed` | 3.5 m/s | 由 `CharacterComponent::WalkSpeed` / `RunSpeed` 同步（场景：Walk 3.5、Run 7.0） |
| `CarryWeight` | 0.0 kg | 由背包重量同步的只读镜像 |
| `Enabled` | true | 系统更新开关 |

**更新规则**（`CharacterStatsSystem::Update`，仅未暂停时调用）：
- 体力：奔跑（`Sprinting && Moving`）按 `18.0 /s` 消耗，否则按 `12.0 /s` 恢复；
- 饥饿：`0.6 /s × ExternalDrainScale` 衰减；口渴：`0.9 /s × ExternalDrainScale` 衰减；
- 全字段 Clamp 至 `[0, Max]`；`MovementSpeed` 取 `CharacterComponent` 的 Walk/Run 速度，`CarryWeight` 由 20 槽重量求和镜像；
- 背包打开时 `statsContext.Moving` 强制为 `false`，避免打开面板期间消耗奔跑体力。

## 4. E 键交互系统

**组件**（`Engine/Scene/Component/InteractionComponent.h`）：
`Kind ∈ {None, PickupItem, ToggleDoor, InspectDiningTable, Custom}`、`MaxDistance = 3.0f`、`Prompt`、`Payload`（拾取物品 ID / 门实体名）、`Enabled`、`Consumed`、`DoorOpen`。

**判定链路**（`InteractionSystem::Update` → `GetCurrentCandidate()` → `OnUpdate` 检测 `Interact` 键 → `Execute`）：
1. 先 `PhysicsWorld::RayCast(origin = camera.Position, dir = camera.GetForwardVector(), maxRayDistance = 5.0f, hit)`；若命中实体带启用且未 `Consumed` 的 `InteractionComponent`，且距离 ≤ `MaxDistance`，设为候选（射线优先）；
2. 否则在 `MaxDistance` 内回退「距离检测」，取最近可交互实体；
3. `Prompt` 由 `HudPanel` 在底部居中展示；UI 不改写候选；
4. `Execute(world, player, inventory, physics)` 分派：
   - `PickupItem`：`InventorySystem::AddItem` 成功后置 `Consumed = true` 并销毁地面实体；背包满 / 超重则不消耗；
   - `ToggleDoor`：翻转 `DoorOpen` 并同步 `TransformComponent::Rotation` 绕门轴 ±90°；
   - `InspectDiningTable`：仅提示，不消耗。

**Demo 入口播种**（`Demo001Application::EnsureGameplayComponents`）：若场景实体未携带 `InteractionComponent`，为 `DiningTable`（「E: 查看餐桌」，4.0 m）、`OutdoorDiningSet`（「E: 查看庭院餐桌」，4.0 m）、`Flower_0`（`PickupItem` `herb`，2.5 m）、`Shrub_0`（`PickupItem` `berry`，3.0 m）补挂最小交互节点。

## 5. 游戏时间与昼夜循环

**组件**（`Engine/Scene/Component/GameTimeComponent.h`）：
`Year/Month/Day/Hour/Minute/Second`、`GameSeconds`（自 0000-01-01 起的连续秒，用于连续插值和日历回算）、`TimeScale = 1.0f`（默认 1，0 = 暂停）、`Paused`、`InitializedFromSave`。

**初始化不变量（任务书 §6 关键约束）**：
- `InitializeNewGame` **仅在没有有效存档时调用**，通过 `GameTimeSystem::ReadWindowsLocalTime()` 读 Win32 `GetLocalTime` 写入年月日时分秒；
- `RestoreFromSave` 依据存档 `Time` 写入并置 `InitializedFromSave = true`，`SaveGameSystem::ApplyToWorld` 同样强制该标志；Demo 进程生命周期内绝不因载入存档再调用 `InitializeNewGame` 或 `ReadWindowsLocalTime()`；
- `Update(dt)` 按 `dt * TimeScale` 推进 `GameSeconds`，经 `SetCalendarFromGameSeconds`（1e-4 s 亚毫秒容差）回算日历，支持闰年、月末与跨午夜；`Paused=true` 或 `TimeScale<=0` 时不推进。

**昼夜驱动**（`GameTimeSystem` + `DayNightController::Apply`）：
- `SunDirectionFromHour(h,m,s)`：指向太阳，10:00 精确输出 `{0.5000, 0.6634, -0.5567, 0}`，与 `AtmosphereGoldenScene` 基准一致；
- `SunColorFromHour`：24 小时 HDR 关键帧插值（夜蓝、晨昏橙红、正午暖白），`SkyBrightnessFromHour` 由太阳高度 SmoothStep 得出；
- `DayNightController` 统一同步 `SunLight` 的 `Color`/`Intensity`/`Rotation`（使 `GetDirection(WorldMatrix) == -sun`）、`Stage7Config` 七项参数（Exposure/SkyIntensity/FogDensity/HighlightWarmth/ShadowCoolness 等）与 `EnvironmentMap::CreateProceduralSky(128, ...)`；太阳方向变化 ≥0.25° 时重建天空纹理。

## 6. 存档系统数据流

**接口与数据**（`Engine/Gameplay/Save/SaveGameSystem.h/.cpp`）：
`SaveGameData { float Version = 1.0f; GameTimeComponent Time; CharacterStatsComponent Stats; InventoryComponent Inventory; Vector3 PlayerFeetPosition; bool HasPlayer; }`
`Save/Load/Exists/CaptureFromWorld/ApplyToWorld`；JSON 顶层键：`version`、`time`、`stats`、`inventory`（含 20 个 `slots`）、`playerFeetPosition`、`hasPlayer`。

**路径**：`m_contentRoot.parent_path() / "Demo001" / "Saves"`；仓库内运行时为 `Demo001/Saves/<slot>.json`；打包独立目录运行时为 `<PackageDir>/Demo001/Saves/<slot>.json`。槽位名仅保留 `[A-Za-z0-9_-]`，其余替换为 `_`，附加 `.json`。

**写入时机**：`OnUpdate` 中未暂停且 `m_saveEnabled` 时每 `5.0 s` 调用 `SaveCurrentProgress()`；`OnShutdown` 再保存一次。`CaptureFromWorld` 从 `TransformComponent::Position` 与 4 类组件采集快照，`Save` 用 `FileSystem::WriteAllBytes` 落盘并输出 `[INFO] [SaveGameSystem] Saved slot ... (Y-M-D H:M:S)`。

**读取时机（启动链路）**：

```text
OnInit → EnsureGameplayComponents() → InitializeTimeAndSave(startFeet)
  ├─ m_saveEnabled = !Config.NoSave && !Config.SaveSlot.empty()
  ├─ 若 Exists(slot) 且 Load(slot, data) 成功：
  │    GameTimeSystem::RestoreFromSave(...)   // 存档时间，InitializedFromSave=true
  │    SaveGameSystem::ApplyToWorld(...)      // 恢复 Time/Stats/Inventory
  │    CharacterController::SetFeetPosition(data.PlayerFeetPosition)
  │    日志："Continuing game from save slot '<slot>'"
  └─ 否则（仅新建游戏）：
       GameTimeSystem::InitializeNewGame(..., ReadWindowsLocalTime())
       InventorySystem::SyncCarryWeight(...)
       日志："Starting new game (save slot '<slot>')"
```

**不变量**：`Load` 成功即使用存档 `Time`，绝不调用 `ReadWindowsLocalTime()`；`--no-save` 时跳过读档、跳过自动保存与退出保存；损坏或版本不兼容（`<1.0` 或 `>=2.0`）的存档只输出 `[WARN]` 并回退到新建游戏。

## 7. 帧级主循环数据流

| 阶段 | 顺序 |
|---|---|
| `OnInit` | Renderer / Project / Scene 加载 → `SceneRenderer`/`AnimationSystem`/`PhysicsWorld` 初始化 → `EnsureGameplayComponents` → 地形桥接与 `CharacterController::Initialize` → `InitializeTimeAndSave` → `DemoUI::Initialize` + `BindData` → `DayNightController::BindRHI` + 首次 `Apply` |
| `OnUpdate(dt)` | `Esc`/`Tab`/`I`/`V` 输入 → 未暂停时：`Interact` 键执行 → `GameTimeSystem::Update` → `CharacterStatsSystem::Update` → `InteractionSystem::Update` → 5 s 自动保存；始终 `DayNightController::Apply` |
| `OnRender(dt)` | `DemoUI::NewFrame` → 未暂停时：滚轮调 `CameraDistance` → `BuildCharacterInput` → `CharacterController::Update` → `UpdateStage8Systems`（Physics/Animation/Audio）→ `SyncPlayerTransform` → `CharacterAnimationBridge` → `SceneRenderer::BuildFrame` + `Renderer::RenderFrame`（叠加 ImGui HUD） |
| `OnShutdown` | 若启用存档则保存 → 注销 FrameOverlay、等待 GPU → 依次关闭 UI/Character/Audio/Animation/Physics/Renderer/SceneRenderer/EnvironmentMap/World/Assets |

## 8. 契约差异与 M5 待验证项

1. `GameplayContracts.md` §1.2 注释提到初始值由 `Demo001Manor.scene.json` 的角色实体节点配置；当前场景文件尚无 `"stats"`/`"inventory"`/`"gameTime"` 节点，实际由默认组件值与 `EnsureGameplayComponents()` 提供，序列化往返能力已在 M3 单测覆盖。
2. `InventoryPanel` 当前以分类色块 + 类别字形表示图标，未加载 `Icon_*.png` 为 ImGui 纹理（见 `InventoryPanel.cpp` 注释），图标字段完整保留。
3. 房门 `ToggleDoor` 与更多场景交互节点依赖序列化场景补充；入口目前播种 4 个最小交互实体。
4. M5 端到端验收（新游戏系统时间、继续游戏时间不重置、E 键拾取/门/餐桌、背包 20 槽 UI、昼夜变化与暂停冻结）：**待 M5 实测填写**。
