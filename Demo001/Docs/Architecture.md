# AetherEngine Demo 001 — Countryside Manor 架构文档（M0）

> 依据 `C:/Users/ASUS/Desktop/demo开发任务书.txt` V1.0 与 AetherEngine Stage 12 实际源码审查（2026-12-29）。
> 本文件由 Agent 00 维护，是 Demo001 的唯一架构基线；接口冻结见 `GameplayContracts.md`，任务与所有权见 `AgentAssignments.md`，资产合规见 `AssetLicenses.md`。

## 1. 定位与边界

Demo001 是 **AetherEngine 引擎能力验证项目**，不是独立重写一套游戏程序。所有功能优先复用引擎现有模块；仅当引擎确实缺失任务书要求的能力时，才以**纯数据 ECS 组件 + 独立系统**的方式做最小扩展，并严格保持既有 420 项 CTest、18 张基准图与 Debug/Release 打包不回归。

- 场景规模：150m × 150m（第一版），第三人称庄园探索。
- 运行形态：独立可执行目标 `AetherDemo001`（Demo 自己的 Runtime），同时场景文件可被 `AetherEditor` 打开编辑。
- 引擎基线：Stage 0–12 已交付，`OW-001`–`OW-026` 26/26，Git `6996be8` / `cbbc617`。

## 2. 引擎复用映射（禁止重复开发）

| 任务书能力 | 复用引擎模块（精确路径） | 缺口 / 最小扩展 |
|---|---|---|
| 第三人称移动/跳跃/重力/地面检测/碰撞 | `Engine/Gameplay/Character/CharacterController.{h,cpp}`、`CharacterInputMapper.h`、`Engine/Physics/PhysicsWorld.h`（`JPH::CharacterVirtual` PIMPL） | ① 滚轮调镜头距离：`WindowsInput::GetMouseWheelDelta()` 已采集但无消费者，需给 `CharacterController` 增 `SetCameraDistance(float)`；② 地形跟随：Demo 应用须构造 `World::TerrainHeightfield` 并调用 `SetTerrainQuery()`（现有 `Runtime` 传 `nullptr`）；③ 出生点由 `Demo001Config` / 场景实体显式配置 |
| 基础角色动画 | `Engine/Animation/`（`AnimationController`、`AnimationStateMachine`、`BlendTree`）、`Engine/Renderer/Scene/AnimationSystem.h`、`Engine/Scene/Component/AnimationComponent.h`、opt-in GPU Skinning | `MovementState → 动画状态/参数` 桥接 + 人物骨骼 glTF 与 Idle/Walk/Run/Jump clip（资产由 Agent 02 程序化生成以保证许可证清晰） |
| 庄园房屋/草地/土路/小溪/树木/餐桌椅 | `Engine/Scene/World.h`、`SceneSerializer.h`、`Engine/World/Terrain/`、`Vegetation/`、`Water/`、`Spline/`、`Engine/Renderer/Water/WaterRenderer.h`、`Road/RoadRenderer.h`、`Scene/SceneRenderer.h` | 150m 场景数据与 Demo 侧渲染接线（`Runtime/Main/main.cpp` 尚未接入 Water/Road/Vegetation/WorldPartition）；新增树/灌木/花草/餐桌椅程序化 glTF 资产 |
| 天空/太阳/阴影/环境光/昼夜 | `Renderer::RenderFrame`、`Stage7Config`、`AtmosphereConstants`、`EnvironmentMap::CreateProceduralSky`、`SceneFrameData`、`LightComponent` | 昼夜控制器统一驱动太阳方向/颜色、天空亮度、曝光与雾；解决 `GameConfig.sunDirection` 与 `LightComponent` 当前两条独立数据路径的问题 |
| 背包 / 角色状态 | `Engine/Scene/World.h` 的 `AddComponent<T>`/`GetComponent<T>`、`SceneSerializer` JSON 往返 | **引擎缺失**，新增 `InventoryComponent` / `CharacterStatsComponent`（纯数据 ECS）+ `InventorySystem` / `CharacterStatsSystem`；UI 只读组件，禁止 UI 独立变量 |
| E 键交互 / Camera Raycast / 拾取 / 房门 / 餐桌 | `PhysicsWorld::RayCast(const Vector3&, const Vector3&, float, RayCastHit&)`、`Camera::GetForwardVector()`、`InputActionMap` | **引擎缺失交互系统**，新增 `InteractionComponent` + `InteractionSystem`（距离检测 + 射线 + 可交互目标分派） |
| 游戏时间 / 存档 | `Engine/Core/Time/TimeSystem.h`（仅帧时钟）、`Engine/Core/FileSystem/FileSystem.h` | **均缺失**，新增 `GameTimeComponent`、`GameTimeSystem`（首次 `GetLocalTime`）、`SaveGameSystem`（JSON 持久化时间与 Gameplay 状态） |
| UI（HUD/背包/状态/提示/暂停菜单） | `AetherImGui`、`ImGuiRenderer`（`Editor/UI/ImGuiRenderer.cpp` 可直接复用的 DX12+Win32 后端）、`RHIContext::SetFrameOverlay` | Runtime 未链接 ImGui；Demo 新建 `Demo001/Source/UI/` 与 CJK 字体，所有面板只读 ECS 组件 |
| 输入与窗口 | `Win32Window`（`WM_MOUSEWHEEL`、`SetWndProcHook`）、`WindowsInput`、`InputActionMap` | E 键与默认 `MoveUp=E` 冲突，Demo 配置改为 `Interact=E`；`Pause=Escape` 由关闭窗口改为切换暂停菜单 |
| 打包 / 测试 / 截图 / 性能 | `Tools/GamePackager/main.cpp`、`AetherRenderBaseline`、`RenderProbe.h`、`Imaging/ImageDiff.h`、`GlobalPerformanceStats()`、`PerformanceBudget`、`gtest_discover_tests` | 新增 Demo001 专用 CTest 用例、基准图、冒烟脚本与报告 |

## 3. 分层与依赖方向

```
┌──────────────────────────────────────────────────────────────┐
│ AetherDemo001 (Demo001/Source/*)                             │
│  Application / Demo001Config / DayNightController            │
│  DemoUI (ImGuiRenderer + HUD + Inventory + PauseMenu)        │
└───────┬──────────────────┬──────────────────┬────────────────┘
        │ 只读 ECS 组件     │ 只读渲染状态      │ 输入/帧事件
        ▼                  ▼                  ▼
┌──────────────────────────────────────────────────────────────┐
│ Engine/Gameplay/*  (新增最小系统)                             │
│  InventorySystem / CharacterStatsSystem / InteractionSystem   │
│  GameTimeSystem / SaveGameSystem + 既有 CharacterController   │
└───────┬──────────────────────────────────────────────────────┘
        │ 数据唯一真源：ECS 组件（随 SceneSerializer 往返）
        ▼
┌──────────────────────────────────────────────────────────────┐
│ Engine/Scene/* + Engine/World/* + Engine/Renderer/*           │
│ SceneSerializer / World / TerrainComponent / Vegetation /     │
│ Water / Road / Renderer / ModernPipeline / AnimationSystem    │
└───────┬──────────────────────────────────────────────────────┘
        ▼
┌──────────────────────────────────────────────────────────────┐
│ Engine/Core/* + Engine/Platform/* + Engine/RHI/*              │
└──────────────────────────────────────────────────────────────┘
```

硬约束：
- `AetherResource` 不反向依赖 `AetherWorld` / `AetherGameplay` / Demo 层。
- `Engine/Scene/Component/*` 保持纯数据结构，不持有引擎系统指针。
- Demo UI 只读 ECS 组件与系统只读快照，不得维护生命/体力/背包/时间的独立副本。
- 所有新增渲染/玩法能力默认 opt-in，不改变既有 `ManorEstate.scene.json`、`OpenWorldTest.scene.json` 与 18 张基准图。

## 4. Demo001 主运行链路

1. `Application::Run`：每帧 `m_input.BeginFrame() → ProcessMessages() → OnUpdate(dt) → OnRender(dt)`（`Engine/Core/Application/Application.cpp:95-126`）。
2. `OnInit`：
   - 创建 `Renderer`、加载 `GameConfig` / `GameProject`、设置 `Stage7Config` 与程序化天空；
   - `SceneSerializer::LoadFromFile` 加载 `Content/Demo001/Scenes/Demo001Manor.scene.json`；
   - `SceneRenderer::SyncWorld` + `BuildFrame` 装配 `RenderItem`；
   - `PhysicsWorld::Initialize` → `SyncWorld`；`TerrainHeightfield` 桥接 `Scene::TerrainComponent`；
   - `CharacterController::Initialize(config, spawnFeet, &terrainBridge)`；`SetControlMode(Character)`；
   - `AnimationSystem::Initialize` + `RegisterImportedScene` + `CharacterAnimationBridge`；
   - `InventorySystem` / `CharacterStatsSystem` / `InteractionSystem` / `GameTimeSystem` / `SaveGameSystem` 初始化；
   - **存档判定**：若存在有效存档 → 读档恢复游戏时间及 Gameplay 数据，**不采系统时间**；否则新建游戏以 Win32 `GetLocalTime` 初始化游戏时间；
   - `DemoUI::Initialize`（ImGui DX12 + Win32 后端 + CJK 字体）；`RHIContext::SetFrameOverlay` 注册 UI 合成。
3. `OnUpdate(dt)`：
   - 若暂停：仅推进 UI，冻结游戏时间、物理与角色；
   - `GameTimeSystem::Update(dt)` → `DayNightController::Apply(gameTime)` 统一驱动太阳/天空/雾/曝光；
   - `CharacterStatsSystem::Update(dt)`（体力恢复/消耗、饥饿口渴衰减、负重）；
   - `InteractionSystem::Update(camera, physics, input)`（E 键 + Camera Raycast + 距离检测 + 交互提示）；
   - `DemoUI::Update()`（只读组件刷新面板）。
4. `OnRender(dt)`：
   - 滚轮调 `CameraDistance`；`BuildCharacterInput → CharacterController::Update`；`CharacterAnimationBridge::Update(snapshot)`；
   - `WaterSystem` / `RoadSystem` / `VegetationSystem` 更新并提交 `WaterSurfaceMesh` / `RoadSurfaceMesh` / `InstanceSource`；
   - `UpdateStage8Systems`：`Physics::Step → Animations::Tick → Audio::SyncWorld`；
   - `SceneRenderer::BuildFrame → Renderer::RenderFrame`；`FrameOverlay` 合成 ImGui HUD。
5. `OnShutdown`：保存存档（时间/背包/状态/角色位置）→ `DemoUI::Shutdown → CharacterController::Shutdown → PhysicsWorld::Shutdown → Renderer`。

## 5. 关键架构决策（M0 冻结）

| 编号 | 决策 | 理由 |
|---|---|---|
| AD-01 | 独立 `AetherDemo001` 可执行目标，不改 `Runtime/Main/main.cpp` 与 `Editor/Main/main.cpp` | Demo 逻辑与引擎主线彻底隔离，保护 420/420 CTest 与 18 基准图；Demo001 自己就是可独立运行的 Runtime |
| AD-02 | ECS 组件新增到 `Engine/Scene/Component/`，`SceneSerializer.cpp` 由 Agent 00 独占扩展 | 满足「角色状态不得是 UI 独立变量」且随场景/存档往返；唯一 Owner 避免并行冲突 |
| AD-03 | Gameplay 最小系统放 `Engine/Gameplay/{Inventory,Character,Interaction,Time,Save}/` 并并入 `AetherGameplay` | 复用现有引擎目标与链接链，不新增重复框架；各系统独立单测 |
| AD-04 | 场景与资产放 `Content/Demo001/`（不改 `GameProject.json` 默认 `ContentDirectory="Content"`） | Editor 资产浏览器与 `GameProject::ResolveContentPath` 天然可见，既不污染既有场景，也不需要 Editor 改路径逻辑 |
| AD-05 | Demo 输入映射：`Interact=E`、`MoveUp=Q`（或移除）、`Jump=Space`、`Sprint=LeftShift`、`Pause=Escape`、`ToggleCharacterMode=V`，滚轮由 Demo 应用消费 | 解决 `InputActionMap::Defaults()` 中 `E=MoveUp` 与任务书 `E=交互` 的冲突 |
| AD-06 | 太阳方向以 `10:00 AM = {0.5000,0.6634,-0.5567}`（指向太阳）为基准，统一驱动 `LightComponent`、`Stage7Config`、`EnvironmentMap` | 消除配置与光照两条独立数据路径，保证昼夜一致且兼容既有 10:00 氛围基准 |
| AD-07 | 第一版资产全部本地程序化生成（复用现有 `Tools/ManorAssetGenerator` / `GenerateManorTextures.py` 范式），记录完整来源与许可证 | 任务书禁止许可证不明资源；现有 `Content/` 已全部自研程序化，延续该策略零合规风险 |
| AD-08 | Git 分支 `feature/demo001`，按里程碑打 tag `demo001-m0`…`demo001-m5`，M5 验收后合并回 `develop` | 引擎主线 `develop` 保持稳定；每个里程碑可独立回溯与验收 |

## 6. 风险与缓解

| 风险 | 影响 | 缓解 |
|---|---|---|
| `SceneSerializer.cpp` 并行修改冲突 | 场景加载损坏 | Agent 00 唯一 Owner；其他 Agent 只提供组件头文件与序列化字段需求 |
| `CMakeLists.txt` 并行修改冲突 | 编译失败 | Agent 00 唯一 Owner；每次里程碑统一合并源列表 |
| 角色 `CameraDistance` 初始快照不可变 | 滚轮无效 | M1 由 Agent 00 在 `CharacterController` 增 `SetCameraDistance()` |
| 昼夜驱动天空盒重建开销 | 帧时间抖动 | 仅当太阳高度/方位变化超过阈值（例如 0.25°）时重建 128 面程序化天空 |
| 渲染项上限 128 | 150m 场景若实体过多被截断 | `Renderer::kMaxRenderItems=128`；M2 控制单帧 RenderItem ≤96，植被走 GPU Instancing |
| 中文 UI 字体缺失 | HUD 乱码 | Demo UI 加载 CJK 字体（如系统 `msyh.ttc`）并记录许可证；不修改 `Editor/UI` |
| Debug Layer 错误 / 基准回归 | 验收失败 | 每个里程碑跑 Debug/Release CTest + 18 基准图 `--compare` + `GetDebugErrorCount()==0` |

## 7. 里程碑依赖（M0 → M5）

详见 `AgentAssignments.md` 第 4 节。按任务书 §13，每个里程碑结束后 Agent 00 提交阶段报告并**暂停等待项目负责人批准**。
