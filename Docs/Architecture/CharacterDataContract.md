# OW-016 角色控制器数据契约

本文件固定 `OW-016` Character Controller 的数据结构与接口约定，供 `OW-017` NavMesh 路径跟随与 `OW-018` NPC 行为系统消费，遵循规范 12.2「先冻结接口契约再实现」。

## 1. 坐标与单位

- 引擎左手坐标系、Y 轴向上，行主序行向量矩阵 `v' = v * M`；世界单位为米、秒、千克。
- 角色位置统一使用**脚底位置**（feet position），`Y` 为地面接触点高度；胶囊体底部与脚底对齐，胶囊中心为 `feet.Y + HalfHeight + Radius`。
- 与 Jolt 右手系转换由 `PhysicsWorld.cpp` 内部 `ToJoltVec`/`FromJoltVec`（Z 镜像）完成，公开接口不暴露任何 Jolt 类型（PIMPL 隔离）。

## 2. 物理层契约 `Engine/Physics/PhysicsWorld.h`

```cpp
struct CharacterDesc {
    Math::Vector3 Position{ 0, 0, 0 }; // 脚底位置
    float Radius = 0.35f;
    float HalfHeight = 0.85f;          // 胶囊圆柱半高，总高 = 2*(HalfHeight+Radius)
    float Mass = 70.0f;
    float MaxSlopeDegrees = 48.0f;
    float MaxStepHeight = 0.45f;
    float StickToFloorDistance = 0.45f;
};
struct CharacterState {
    Math::Vector3 Position, Velocity, GroundNormal{ 0, 1, 0 };
    bool Grounded = false, OnSteepGround = false;
    float SlopeDegrees = 90.0f;
};
using CharacterHandle = uint32_t; // 0 = invalid
```

后端为 `JPH::CharacterVirtual`（配合 `RotatedTranslatedShapeSettings` + `CapsuleShape`），默认对象层 `kLayerDynamic`，与 `SyncWorld` 创建的静态/动态刚体碰撞；`ExtendedUpdate` 组合 `StickToFloor` 与 `WalkStairs`。API：`CreateCharacter`、`DestroyCharacter`、`IsCharacterValid`、`SetCharacterPosition`、`SetCharacterVelocity`、`UpdateCharacter`、`GetCharacterState`、`GetCharacterCount`。

## 3. ECS 组件与序列化 `Engine/Scene/Component/CharacterComponent.h`

`CharacterComponent` 为纯数据组件，不依赖 Physics/Gameplay/Renderer，随 `SceneSerializer` 的 `"character"` 节点往返：

| 字段 | 默认值 | 说明 |
|---|---|---|
| `Radius` / `HalfHeight` | `0.35` / `0.85` | 胶囊半径与半高（米） |
| `MaxSlopeDegrees` / `MaxStepHeight` | `48` / `0.45` | 可走坡度上限与台阶高度上限 |
| `WalkSpeed` / `RunSpeed` / `JumpSpeed` / `SwimSpeed` | `3.5` / `7.0` / `5.5` / `2.2` | 移动速度（m/s） |
| `Gravity` | `-18.0` | 垂直重力加速度（m/s²） |
| `EyeHeight` / `CameraHeight` / `CameraDistance` | `1.55` / `1.80` / `4.2` | 第三人称相机枢轴、高度与后退距离 |
| `CameraCollisionPadding` | `0.25` | 相机射线命中后的最小安全距离 |
| `WaterLevel` | `-10000` | 静态水面高度（低于可达地形代表无水面） |
| `Mode` | `FreeFly` | `ControlMode::FreeFly` / `ControlMode::Character` |
| `State` | `Idle` | `Idle`/`Walk`/`Run`/`Jump`/`Fall`/`Swim` |
| `Enabled` | `true` | 组件开关 |

## 4. 控制器契约 `Engine/Gameplay/Character/`

- `CharacterInput`：世界空间水平 `MoveDirection`、`LookDeltaYaw`/`LookDeltaPitch`（弧度）、`Sprint`、`JumpPressed`。
- `CharacterSnapshot`：脚底位置、速度、地面法线、相机位置、yaw/pitch、坡度、`Grounded`/`Swimming`、`Mode`、`State`。供 `OW-017` 路径跟随与 `OW-018` NPC 读取。
- `WaterLevelProvider = std::function<float(float, float)>`：可选水面高度查询，未设置时回退至 `CharacterComponent::WaterLevel`。
- `CharacterController` 依赖 `PhysicsWorld`（`CharacterVirtual`）、`ITerrainQuery`（地形贴合与坡度判定，仅契约头）、`Renderer::Camera`（第三人称相机与碰撞射线）；不直接依赖 `WorldPartition` 或具体植被/水体实现。
- 地形贴合：Jolt 地面检测优先，附加 `ITerrainQuery::HeightAt`/`NormalAt` 钳制，当坡度大于 `MaxSlopeDegrees` 时拒绝上坡并允许下滑，保证未注册为 Jolt Mesh 的高度场也能行走。
- 相机碰撞：从肩部枢轴 `feet + (0, EyeHeight, 0)` 向期望相机位置做 `PhysicsWorld::RayCast`，命中时拉近至 `max(0.3, hit.Distance - CameraCollisionPadding)`；再用 `ITerrainQuery::HeightAt` 保证相机不穿地。

## 5. 输入与脚本绑定

`InputActionMap` 新增默认动作（可由项目 JSON 覆盖）：

| 动作 | 默认键 | 用途 |
|---|---|---|
| `Jump` | `Space` | 跳跃 |
| `Sprint` | `LeftShift` | 跑步 |
| `ToggleCharacterMode` | `V` | 自由飞行 ↔ 角色模式切换 |

`BuildCharacterInput(input, actions, yaw, lookSpeed)` 把 WASD 按当前相机 yaw 转为世界空间方向，并在鼠标左右键按下时累积视角增量。`ScriptBindings` 新增 `GetCharacterMode`/`SetCharacterMode`/`GetCharacterPosition`，Lua 侧对应 `engine.get_character_mode()`、`engine.set_character_mode("Character"|"FreeFly")`、`engine.get_character_position()`；既有 `engine.input_pressed(action)` 继续提供动作输入查询。

## 6. 运行模式与默认 opt-in

- Runtime 默认 `FreeFly`，`m_camera.ApplyInput` 行为与既有 Demo 完全一致；传 `--character` 启动即角色模式，运行中按 `V` 切换，Lua 亦可切换。
- 切换至角色模式时同步相机 yaw/pitch 并更新第三人称位置；切回自由飞行时相机回到眼高。

## 7. 回归证据

- `Tests/UnitTests/Stage12CharacterTests.cpp`：13 项单测（地面检测、步速、台阶、坡度阻塞、跳跃落地、地形跟随、相机碰撞、相机环绕、游泳、模式切换、输入映射、序列化往返、脚本绑定）。
- `Tests/IntegrationTests/Stage12CharacterRenderTests.cpp` + `Tests/Baselines/CharacterGolden.png`：GPU 第三人称画面回归与四类扰动检出；既有 `Stage8PhysicsTests.*` 3 项与 9 张 Stage 11 基准图不回归。
