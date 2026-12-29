# Demo001 Gameplay 接口契约（M0 冻结）

> 本文件是 Agent 01–08 的**唯一接口契约**。任何签名、字段、不变量变更必须由 Agent 00 修订本文件并同步通知所有 Agent。
> 目录约定：`E:/` 表示 `F:\SmartCpp\AetherEngine`；所有公开接口使用 ASCII 直引号、C++20、引擎左手 Y-up 行主序行向量坐标，单位米/秒/千克，角度弧度。

## 1. 纯数据 ECS 组件（`Engine/Scene/Component/`，由 Agent 00 定义头文件）

所有组件为 POD 风格纯数据，默认构造可用，不持有指针/句柄资源；由 `World::AddComponent<T>(EntityId)` 挂载，`SceneSerializer` 增对应 JSON 节点往返。

### 1.1 `InventoryComponent.h`

```cpp
namespace Aether::Scene
{
struct InventoryItem
{
    std::string Id;          // 稳定物品定义 ID，例如 "apple","bread","key_manor"
    std::string Name;        // 显示名称
    std::string Description; // 描述
    std::string Category;    // 分类，例如 "Food","Tool","Key","Quest"
    std::string IconPath;    // 相对 Content 的图标路径；空表示使用默认纹理
    uint32_t    Count = 0;   // 堆叠数量，>0
    float       Weight = 0.0f; // 单件重量 kg
};

struct InventoryComponent
{
    static constexpr uint32_t kSlotCount = 20;
    std::array<InventoryItem, kSlotCount> Slots{};
    float MaxCarryWeight = 60.0f;
    bool  Enabled = true;
};
}
```

### 1.2 `CharacterStatsComponent.h`

```cpp
namespace Aether::Scene
{
struct CharacterStatsComponent
{
    float Health = 100.0f;
    float MaxHealth = 100.0f;
    float Stamina = 100.0f;
    float MaxStamina = 100.0f;
    float Hunger = 100.0f;    // 100 = 饱食
    float MaxHunger = 100.0f;
    float Thirst = 100.0f;    // 100 = 不渴
    float MaxThirst = 100.0f;
    float MovementSpeed = 3.5f;  // 由 CharacterComponent.WalkSpeed 同步
    float CarryWeight = 0.0f;    // 由 InventorySystem 计算，只读镜像
    bool  Enabled = true;
};
}
```

> 不变量：UI 只读 `CharacterStatsComponent`；`MovementSpeed`/`CarryWeight` 由系统写入，UI 不得写回。初始值由 `Demo001/Content/Scenes/Demo001Manor.scene.json` 的角色实体节点配置。

### 1.3 `InteractionComponent.h`

```cpp
namespace Aether::Scene
{
enum class InteractionKind : uint32_t
{
    None = 0,
    PickupItem,
    ToggleDoor,
    InspectDiningTable,
    Custom
};

struct InteractionComponent
{
    InteractionKind Kind = InteractionKind::None;
    float           MaxDistance = 3.0f;   // 交互距离
    std::string     Prompt;               // 交互提示文本（E: ...）
    std::string     Payload;              // PickupItem -> 物品 ID；ToggleDoor -> 门实体名
    bool            Enabled = true;
    bool            Consumed = false;     // PickupItem 拾取后为 true
    bool            DoorOpen = false;     // ToggleDoor 状态
};
}
```

### 1.4 `GameTimeComponent.h`

```cpp
namespace Aether::Scene
{
struct GameTimeComponent
{
    int     Year = 2026;
    int     Month = 12;
    int     Day = 29;
    int     Hour = 10;
    int     Minute = 0;
    int     Second = 0;
    double  GameSeconds = 0.0;   // 自 0000-01-01 起的连续秒，便于昼夜连续插值
    float   TimeScale = 1.0f;    // 默认 1，0 = 暂停
    bool    Paused = false;
    bool    InitializedFromSave = false; // true 时禁止用系统本地时间覆盖
};
}
```

### 1.5 `SceneSerializer` JSON 节点（Agent 00 独占 `SceneSerializer.cpp`）

在实体 JSON 中追加（均可选，缺省保持既有场景零行为变化）：
`"inventory"`, `"stats"`, `"interaction"`, `"gameTime"`。字段与组件同名的 lowerCamelCase；`"inventory"` 含 `"slots":[...]` 与 `"maxCarryWeight"`。加载时仅当节点存在才 `AddComponent`。

## 2. Gameplay 系统 API（`Engine/Gameplay/`，并入 `AetherGameplay`）

### 2.1 `Inventory/InventorySystem.h`（Agent 03）

```cpp
namespace Aether::Gameplay
{
struct InventoryItemDef { std::string Id, Name, Description, Category, IconPath; float Weight; uint32_t StackLimit = 99; };
class InventorySystem
{
public:
    void RegisterItemDef(const InventoryItemDef&);
    bool AddItem(Scene::World&, Scene::EntityId owner, std::string_view itemId, uint32_t count = 1);
    bool RemoveItem(Scene::World&, Scene::EntityId owner, std::string_view itemId, uint32_t count = 1);
    bool DropItem(Scene::World&, Scene::EntityId owner, uint32_t slotIndex,
                  const Math::Vector3& worldPosition); // 生成地面拾取实体，成功返回 true
    float ComputeCarryWeight(const Scene::InventoryComponent&) const; // 同步写入 stats.CarryWeight
    const InventoryItemDef* FindDef(std::string_view itemId) const;
};
}
```

### 2.2 `Character/CharacterStatsSystem.h`（Agent 03）

```cpp
namespace Aether::Gameplay
{
struct StatsUpdateContext { float DeltaTime; bool Sprinting; bool Moving; float ExternalDrainScale = 1.0f; };
class CharacterStatsSystem
{
public:
    void Update(Scene::World&, Scene::EntityId owner, const StatsUpdateContext&) const;
    // 体力：奔跑消耗/停止恢复；饥饿、口渴随时间衰减；Clamp 至 [0, Max]
    // 同步 MovementSpeed（walk/run 由 CharacterComponent 决定）与 CarryWeight（由 InventorySystem 传入）
};
}
```

### 2.3 `Interaction/InteractionSystem.h`（Agent 04）

```cpp
namespace Aether::Gameplay
{
struct InteractionCandidate
{
    Scene::EntityId Entity;
    Scene::InteractionKind Kind = Scene::InteractionKind::None;
    std::string Prompt;
    float Distance = 0.0f;
};
class InteractionSystem
{
public:
    void Update(Scene::World&, const Renderer::Camera&, const Physics::PhysicsWorld&,
                float maxRayDistance = 5.0f);
    const InteractionCandidate* GetCurrentCandidate() const noexcept; // UI 只读
    bool Execute(Scene::World&, Scene::EntityId player, InventorySystem&,
                 Physics::PhysicsWorld&); // E 键触发，返回是否成功
};
}
```

约定：先 `PhysicsWorld::RayCast(origin=camera.Position, dir=camera.GetForwardVector(), maxRayDistance, hit)`；若命中实体带 `InteractionComponent` 且距离 ≤ `MaxDistance`，设为候选；否则退回「距离检测」在 `MaxDistance` 内找最近可交互实体。房门开关切换 `DoorOpen` 并同步 `TransformComponent.Rotation`（绕门轴 90°）；餐桌交互仅显示提示，不消耗；地面拾取调用 `InventorySystem::AddItem` 并置 `Consumed=true`。

### 2.4 `Time/GameTimeSystem.h`（Agent 05）

```cpp
namespace Aether::Gameplay
{
struct SystemLocalTime { int Year, Month, Day, Hour, Minute, Second; };
class GameTimeSystem
{
public:
    // 仅首次新建游戏调用；读 Win32 GetLocalTime(&SYSTEMTIME)
    static SystemLocalTime ReadWindowsLocalTime();
    void InitializeNewGame(Scene::World&, Scene::EntityId owner, const SystemLocalTime&);
    void RestoreFromSave(Scene::World&, Scene::EntityId owner, const SystemLocalTime&);
    void Update(Scene::World&, Scene::EntityId owner, float deltaTime) const;
    void SetTimeScale(Scene::World&, Scene::EntityId owner, float scale) const;
    void SetPaused(Scene::World&, Scene::EntityId owner, bool paused) const;
    static Math::Vector4 SunDirectionFromHour(int hour, int minute, int second); // 指向太阳，10:00 == {0.5000,0.6634,-0.5567}
    static Math::Vector4 SunColorFromHour(int hour, int minute, int second);
    static float          SkyBrightnessFromHour(int hour, int minute, int second);
};
}
```

不变量：`InitializeNewGame` 仅在没有存档时调用；`RestoreFromSave` 必须设置 `InitializedFromSave=true`，且在 Demo 进程生命周期内禁止再次调用 `InitializeNewGame`。时间倍率默认 1。

### 2.5 `Save/SaveGameSystem.h`（Agent 07）

```cpp
namespace Aether::Gameplay
{
struct SaveGameData
{
    float Version = 1.0f;
    Scene::GameTimeComponent Time;
    Scene::CharacterStatsComponent Stats;
    Scene::InventoryComponent Inventory;
    Math::Vector3 PlayerFeetPosition;
    bool HasPlayer = false;
};
class SaveGameSystem
{
public:
    SaveGameSystem(std::filesystem::path saveDirectory);
    bool Save(const std::string& slotName, const SaveGameData&);
    bool Load(const std::string& slotName, SaveGameData& out) const;
    bool Exists(const std::string& slotName) const;
    static void ApplyToWorld(Scene::World&, Scene::EntityId player, const SaveGameData&);
    static SaveGameData CaptureFromWorld(const Scene::World&, Scene::EntityId player);
};
}
```

存档路径：`Demo001/Saves/<slotName>.json`（由 `Core/FileSystem/FileSystem.h` 读写）。**时间恢复契约**：`Load` 成功即使用存档 `Time`，绝不调用 `ReadWindowsLocalTime()`。

## 3. 角色控制扩展契约（Agent 01）

仅允许对 `Engine/Gameplay/Character/CharacterController.h/.cpp` 添加以下最小方法，不改既有签名与行为：

```cpp
void SetCameraDistance(float distance) noexcept; // 钳制 [1.2, 8.0]，立即影响下一次 UpdateCamera
float GetCameraDistance() const noexcept;
```

`CharacterController::Initialize` 后须由 Demo 应用调用 `SetTerrainQuery(&terrainBridge)`；`CharacterInput` 增加 `float WheelDelta = 0.0f` 字段（默认 0，不影响既有调用方）；`CharacterInputMapper::BuildCharacterInput` 填入 `WindowsInput::GetMouseWheelDelta()`。

## 4. Demo001 应用层契约（`Demo001/Source/`，Agent 06/07 所有）

```cpp
namespace Aether::Demo001
{
struct Demo001Config
{
    Math::Vector3 SpawnFeetPosition{ 6.0f, 0.0f, 18.0f };
    float SpawnYaw = 3.14159265f;   // 面向庄园房屋
    float MinCameraDistance = 1.2f, MaxCameraDistance = 8.0f, WheelStep = 0.45f;
    float CameraLookSpeed = 0.003f;
    std::string ScenePath = "Content/Demo001/Scenes/Demo001Manor.scene.json";
    std::string SaveSlot = "default";
    bool StartInCharacterMode = true;
    static Demo001Config FromCommandLine(int argc, char** argv); // --spawn=x,y,z, --character
};

class DemoUI
{
public:
    bool Initialize(RHI::RHIDevice&, RHI::RHICommandQueue&, Win32Window&,
                    RHI::RHIFormat rtvFormat, RHI::RHIFormat dsvFormat);
    void NewFrame();
    void Render(RHI::RHICommandList&); // 由 RHIContext::SetFrameOverlay 调用
    void Shutdown();
    // 只读数据源：World 中 player 的 InventoryComponent / CharacterStatsComponent /
    // GameTimeComponent / InteractionCandidate / Paused 状态
};
}
```

UI 数据绑定不变量：
- HUD 数值 = `CharacterStatsComponent` 与 `GameTimeComponent` 的当前值；
- 背包 20 槽 = `InventoryComponent::Slots` 逐槽渲染，数量/名称/描述/分类/图标均来自 `InventoryItem`；
- 交互提示 = `InteractionSystem::GetCurrentCandidate()->Prompt`；
- 暂停菜单切换 `GameTimeComponent::Paused`，不得用 UI 独立 bool 代替。

## 5. 昼夜渲染统一驱动契约（Agent 05）

`DayNightController::Apply(Scene::World&, const Scene::GameTimeComponent&, Renderer::Renderer&)` 每帧（或时间变化超阈值时）执行：
1. `sun = GameTimeSystem::SunDirectionFromHour(h,m,s)`（指向太阳），`lightDir = -sun`；
2. `lightColor = GameTimeSystem::SunColorFromHour(...)`；`ambient = f(sun.y)`，`clearColor = f(sun.y)`；
3. 同步 `LightComponent`（场景中 `SunLight` 的 `Color`/`Intensity`/`Rotation` 使 `GetDirection(worldMatrix) == lightDir`）；
4. 更新 `Stage7Config`：`Exposure`、`SkyIntensity`、`FogDensity`、`HighlightWarmth`、`ShadowCoolness`、`AtmosphereEnabled`、`VolumetricFogEnabled`；
5. 当太阳方向变化 ≥0.25° 时重建 `EnvironmentMap::CreateProceduralSky(128, {sun, sunIntensity, skyIntensity})` 并 `Renderer::SetEnvironmentMap(&envMap)`；
6. 10:00 AM 时 `sun == {0.5000, 0.6634, -0.5567}`，与 `AtmosphereGoldenScene.h` 一致。

## 6. 契约验证方式

- M0：头文件编译 + 契约文档评审（Agent 00）。
- M1–M4：每个里程碑新增 GTest 单测验证不变量；M5 做端到端 CTest + 冒烟 + 截图。
- 任何 Agent 不得自行修改本文件或其他 Agent 所有权的接口；冲突由 Agent 00 裁决。
