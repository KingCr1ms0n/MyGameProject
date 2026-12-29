# Demo001 M3 阶段报告（Agent 00）

> 阶段：M3 背包、角色状态与交互｜状态：**完成，等待项目负责人批准进入 M4**
> 并行执行：Agent 03（背包与角色状态）∥ Agent 04（交互系统）；Agent 00 先行冻结 4 个 ECS 组件与 `SceneSerializer` 4 个可选节点。

## 1. 前置契约扩展（Agent 00，D015，提交 `90e1908`）

- 新增纯数据组件：`Engine/Scene/Component/{InventoryComponent,CharacterStatsComponent,InteractionComponent,GameTimeComponent}.h`。
- `Engine/Scene/Serialization/SceneSerializer.cpp` 追加 `"inventory"` / `"stats"` / `"interaction"` / `"gameTime"` 四个可选 JSON 节点，缺省保持既有 420 CTest 与 18 基准图零回归；同步处理 M2 遗留的 `roads`/`waters`/`environment` 顶层节点由 Demo 应用层负责持久化。
- `GameplayContracts.md` 同步 `DropItem` 返回 `bool` 的契约细节。

## 2. M3 交付

**Agent 03（D016–D018）**
- `Engine/Gameplay/Inventory/InventorySystem.{h,cpp}`：20 槽、堆叠至 `StackLimit` 后开新槽、超槽/超重原子拒绝、堆叠扣减与清槽、`DropItem` 生成地面 `PickupItem` 实体、`ComputeCarryWeight`/`SyncCarryWeight` 同步 `stats.CarryWeight`、默认注册 7 种示例物品（对应 `Icon_*.png`）。
- `Engine/Gameplay/Character/CharacterStatsSystem.{h,cpp}`：Stamina 奔跑消耗/停止恢复、Hunger/Thirst 衰减、全字段 Clamp、`MovementSpeed` 从 `CharacterComponent` 同步、`CarryWeight` 镜像。
- `Demo001/Tests/Demo001InventoryTests.cpp`（8 例）+ `Demo001StatsTests.cpp`（6 例）：覆盖 20 槽上限、StackLimit、负重、超重、DropItem、Serializer 往返、状态衰减与同步。

**Agent 04（D019–D020）**
- `Engine/Gameplay/Interaction/InteractionSystem.{h,cpp}`：`Update` 先 `PhysicsWorld::RayCast` 命中优先、否则距离检测回退，缓存 `InteractionCandidate` 供 UI 只读；`Execute` 支持 `PickupItem`（`AddItem` 成功置 `Consumed=true` 并销毁地面实体）、`ToggleDoor`（切换 `DoorOpen` 并同步旋转 ±90°）、`InspectDiningTable`（仅提示不消耗）。
- `Demo001/Tests/Demo001InteractionTests.cpp`（9 例）：射线优先、距离回退、超距拒选、拾取成功/背包满失败、门状态与旋转、餐桌提示、Consumed 不再候选。

## 3. 验收结果

- Debug / Release `/W4` 零警告零错误。
- Debug 全量 CTest **447/447**、Release 全量 CTest **447/447**（原 420 + M1 4 + M3 23）。
- Debug / Release 18 机位基准图 `--compare` 均 **18/18 PASS**，0 D3D12 Debug Layer 错误。
- 排错：统一编译发现 `AddItemStacksOnlyUpToStackLimit` 测试用例误将 `StackLimit` 理解为「单物品最多占 3 槽」，与「先堆叠至 StackLimit 再开新槽」契约不符；按契约修正测试断言后全部通过，实现未改。

## 4. 等待批准

按任务书 §13，M3 到此暂停。请确认是否批准启动 **M4（Agent 05 游戏时间与昼夜环境 ∥ Agent 06 UI）**。
