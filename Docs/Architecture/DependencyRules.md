# 模块依赖规则

## 允许的依赖方向（单向，禁止环）

```
AetherCore ← AetherPlatform
AetherCore ← AetherRHIInterface ← AetherRHID3D12 ← AetherRHI
AetherCore ← AetherResource（可链接第三方 Assimp/DirectXTex，不链接 RHI/Renderer）
AetherCore ← AetherScene ← AetherAnimation / AetherPhysics / AetherAudio
AetherCore + AetherRHI + AetherResource + AetherScene + AetherAnimation ← AetherRenderer
AetherCore + AetherScene + AetherPhysics + AetherWorld + AetherRenderer + AetherPlatform + AetherGameFramework + AetherRecast(PRIVATE) ← AetherGameplay
AetherCore + AetherScene + AetherResource + AetherWorld + AetherGameplay + AetherRecast ← AetherBaking ← AetherBakingTools
AetherCore + AetherLua ← AetherScripting
AetherCore ← AetherGameFramework
以上全部 → AetherEditorUI / AetherEditor / AetherRuntime
```

## 强制规则

1. **RHI 后端隔离**：仅 `Engine/RHI/D3D12/**`、`Editor/UI/ImGuiRenderer.cpp` 与集成测试可直接包含 `d3d12.h`；`Engine/RHI/` 公共头与 `Engine/Renderer/`、`Engine/Resource/` 只使用后端中立接口。
2. **资源与 GPU 解耦**：`AetherResource` 只产出 CPU 侧数据（`AssetRecord`、`Rgba8Image`、glTF 场景数据）；`Texture2D`/`Mesh` 的 D3D12 上传由 `AetherRenderer` 发起，经 `RHIContext::AsyncUpload` 在 Copy 队列完成。
3. **CPU 侧编辑器逻辑可测**：`EditorState`、`EditorCommandStack`、`AssetThumbnailCache`、`AssetOperations` 与 `Editor/Tools/` 的 `EnvironmentBrush`/`EnvironmentEditDocument`/`EnvironmentToolset` 不 include `imgui.h`；`EditorUI` 是唯一 ImGui 消费者，环境编辑工具可脱离 UI 直接单测。
4. **任务与帧同步**：CPU 并行任务统一提交到 `Threading::GlobalTaskGraph()`，帧末通过 `FrameSyncPoint::WaitForFrameTasks()` 收敛；禁止在渲染线程使用裸 `std::async` 管理 GPU 资源生命周期。
5. **GPU 释放**：卸载路径使用 `RHIContext::DeferRelease` / `FencedReleaseQueue` 按 `submissionFence + frameLag` 延迟释放，禁止逐对象 `WaitForGPU()` 全局停顿。
6. **共享文件唯一 Owner**：`CMakeLists.txt`、`Runtime/Main/main.cpp`、`Runtime/Game/GameConfig.*`、`ModernPipeline.*`、`AtmosphereGoldenScene.h`、`Docs/**`、`README.md` 按路线图 §3.3/§六 由唯一 Owner 合并，避免并行写冲突。
7. **第三方源码版本锁定**：Assimp 5.4.3（仅 GLTF importer）、DirectXTex sept2023、Jolt 5.3.0、miniaudio、Lua 5.4.7、Dear ImGui 1.92.2b、GoogleTest 1.17.0、RecastNavigation/Detour 1.6.0（Zlib，`DT_POLYREF64`）；第三方目标统一 `/W0` 且头文件不泄漏到引擎公共接口。
8. **基准图保护**：任何改变渲染输出的改动须跑 `AetherRenderBaseline.exe --compare --preset=<全部 18 项（10 氛围机位含 virtualtexture + 8 开放世界机位含 2 张 1280×720）>`，容差 `MAE<=1 / P95<=6 / OutlierRatio<=0.5% / OutlierThreshold=20`，且 0 Debug Layer 错误；开放世界机位另需满足每机位 ≥2 组故意扰动检出。

`OW-019`/`OW-025` 已实现编辑器四类环境工具：`Editor/Tools/**` 保持 CPU-only 编辑逻辑，不进入 Runtime；`EnvironmentEditDocument` 按 `World::CellCoord` 输出 `.env.json` sidecar（与 `SceneSerializer` 实体/组件配合），通过 `ApplyToWorld()` 仅在有编辑数据时注入 `__EnvironmentTerrain`（opt-in 保护，缺省庄园场景与 9 张固定基准图不变）；`EnvironmentToolset` 消费 `AetherWorld` 的 `ITerrainQuery`/`RoadSystem`/`WaterSystem`/`VegetationSystem` 契约并按 `EnvironmentEditCommand` 精确 before/after delta 支撑 Undo/Redo 与 Play/Stop 恢复；`EnvironmentPreview` 通过 `Renderer::MeshData`/`RenderItem` 复用既有渲染管线而不新增渲染后端；数据契约见 `Docs/Architecture/EnvironmentEditorDataContract.md`。

`OW-020` 已实现内容烘焙工具链：`Engine/Resource/Baking/` 与 `Tools/AssetCompiler`、`Tools/WorldBaker` 编译为独立静态目标 `AetherBaking` / `AetherBakingTools`，由 `AetherGamePackager`、`AetherRuntime`、`AetherAssetCompiler`、`AetherWorldBaker` 与测试目标按需链接；`AetherResource` 保持不反向依赖 `AetherWorld`/`AetherGameplay`。`OW-021` 已实现 GPU Compute Skinning 与动画状态机/BlendTree/Layer/IK/RootMotion，全部位于 `AetherAnimation` 与 `AetherRenderer`，默认 opt-in 保留 CPU 蒙皮回退。`OW-022` 已实现 Virtual Texture 与 VRS Tier 1/2：D3D12 原生 VRS/Sampler Feedback 调用限制在 `Engine/RHI/D3D12/Vrs/`，后端中立 `VirtualTextureDeviceCaps` 由宿主查询填入，设备不支持时静默降级普通采样；`GameConfig` 的 `virtualTexture`/`vrs` 默认关闭，`virtualtexture` 基准机位采用固定确定性 residency 页集与关闭反馈写入，反馈驱动路径由 `Stage12VirtualTextureRender` 覆盖。

## 开放世界依赖约定（Stage 12 已建立）

`OW-023` 新增 `PerformanceBudget` 于 `AetherCore`，仅通过 `Log::AddSink` 观察日志，不反向依赖上层模块；独立 `AetherPerformanceStress` 链接 `AetherCore`/`AetherPlatform`/`AetherRHI`/`AetherRenderer`/`AetherResource` 驱动真实 D3D12 帧循环。`OW-024` 新增 `AetherOpenWorldSceneBuilder` 仅链接 `AetherScene`，通过 `SceneSerializer` 生成 `Content/Scenes/OpenWorldTest.scene.json`；`Tests/IntegrationTests/OpenWorldGoldenScene.h` 由 `AetherRenderBaseline` 与 `AetherIntegrationTests` 共用，只依赖 Scene/Renderer/RHI 公共契约，不修改 `AetherWorld` 或 `AetherGameplay` 语义。

`OW-008` 引入 `AetherWorld` 后：`AetherWorld` 依赖 `AetherCore` + `AetherScene`；`OW-010` 已冻结 `ITerrainQuery` 并实现 `TerrainHeightfield` 与 `Scene::TerrainComponent`（`AetherScene` 保存数据，`AetherWorld` 提供查询与碰撞适配，避免 `AetherWorld` 与序列化器循环依赖）；`OW-013` 已实现 `AetherWorld/Vegetation`，仅通过头文件包含 `ITerrainQuery`、`Cell` 契约与 OW-012 `Renderer/Instancing/InstanceTypes.h` 类型定义（不链接 `AetherRenderer`）；`OW-014` 已实现 `AetherWorld/Water`，仅依赖 `ITerrainQuery` 与 `Cell` 契约，浮力通过 impulse 回调对接 `PhysicsWorld::ApplyImpulse`（不链接 `AetherPhysics`）；水面网格通过 `Aether::Renderer::WaterSurfaceMesh` 契约提交给 `WaterRenderer`/`ModernPipeline`（不引入 `Aether::World` 命名空间到渲染公共头）。`OW-015` 已实现 `AetherWorld/Spline`，仅依赖 `ITerrainQuery` 与 `Cell` 契约头文件，通过 `Aether::Renderer::RoadSurfaceMesh` 48 字节顶点契约（与 `Road.hlsl` 对齐）提交给独立 opt-in `RoadRenderer`，不链接 `AetherRenderer`；`RoadNetwork` 输出节点/边/交叉点拓扑供 `OW-017` 消费。`Gameplay/Character`、`Gameplay/Navigation` 仅依赖 `ITerrainQuery` 与 `Cell` 契约头文件，不直接依赖彼此的具体实现。`OW-017` 已实现 `AetherGameplay/Navigation`：`NavigationSystem`/`NavMeshVoxelizer` 通过 `ITerrainQuery` 与 `RoadSystem::GetConform()` 体素化并按 `NavCellCoord` 流式加载/卸载 Detour tile，`NavObstacleBox` 适配 `PhysicsWorld` 静态碰撞几何，`INavigationQuery` 导出 `FindPath`/`ProjectPoint`/`HasLineOfSight` 供 `OW-018` 消费；Recast/Detour 头文件仅存活于 `Engine/Gameplay/Navigation/*.cpp`，经 `AetherRecast` PRIVATE 链接且不引入渲染依赖（契约见 `Docs/Architecture/NavigationDataContract.md`）。`OW-016` 已实现 `AetherGameplay/Character`：`PhysicsWorld` 以 PIMPL 封装 `JPH::CharacterVirtual`，`CharacterController` 通过 `ITerrainQuery` 契约头实现地形贴合与坡度限幅、通过 `PhysicsWorld::RayCast` 实现第三人称相机碰撞、通过 `InputActionMap`/`WindowsInput` 映射动作输入，并经 `ScriptBindings` 暴露角色模式与位置；`CharacterComponent` 位于 `AetherScene` 随 `SceneSerializer` 往返，不反向依赖 Gameplay/Physics/Renderer；Runtime 默认 `FreeFly`，角色模式 opt-in（契约见 `Docs/Architecture/CharacterDataContract.md`）。`OW-018` 已实现 `AetherGameplay/AI`：`NpcComponent` 位于 `AetherScene` 随 `SceneSerializer` 往返；`BehaviorTree`/`Blackboard`/`NpcSystem` 消费 `INavigationQuery`、`ITerrainQuery`、`CellEvent` 与 `PhysicsWorld::CharacterVirtual`，通过 `NpcScheduler` 按 Cell 激活/休眠并限制每帧路径查询预算，Cell 卸载时销毁物理句柄、仅保留 `EntityId` 引用避免悬空；`ScriptRuntime` 保持无 Gameplay 依赖，仅经 `ScriptBindings` 的 `DefineBehavior`/`AssignBehavior`/`SetNpcGoal`/`GetNpcState`/`EmitSound` 回调由 Runtime 接入；NPC 与导航系统在 Runtime 中 opt-in（场景中无 `NpcComponent` 时不启用），契约见 `Docs/Architecture/NpcBehaviorDataContract.md`。
