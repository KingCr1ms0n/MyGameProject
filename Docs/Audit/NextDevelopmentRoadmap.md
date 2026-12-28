# AetherEngine 下一阶段开发路线图（基于 AUDIT-001）

| 项 | 内容 |
|---|---|
| 关联审计 | `Docs/Audit/CurrentImplementationAudit.md`（AUDIT-001，基线 `a9e1bd4`） |
| 规划日期 | 2026-12-28 |
| 阶段命名 | **Stage 12：从渲染引擎到开放世界引擎**（下分 Wave A–D 四个里程碑） |
| 规范约束 | 遵循 `项目文档.txt` 第二部分「逐步构建」、12.2 任务执行流程、12.4 禁止行为、13 Git 管理、14 文档管理；每阶段独立编译、有测试、提交 Git、不破坏既有功能 |
| 前置结论 | Stage 0–11 渲染主线已实证完成；开放世界所需 14 项能力中 12 项 Missing、2 项 Partial（见审计报告第三章） |
| 本文件性质 | **仅规划**。不含任何引擎核心代码改动；执行前须经项目负责人验收本路线图 |

---

# 一、现有功能需完善（Enhance，不新开模块）

按「风险/依赖优先级」排序，`E` = Enhance。

| ID | 需完善项 | 现状（审计证据） | 完善目标 | 归属 Agent |
|---|---|---|---|---|
| E-01 | Core 基础设施 | `Engine/Core/` 无 Events/Threading/Time/FileSystem/Config/Memory，仅散落 `std::async` / `std::mutex` | 统一 Job System（任务图 + 依赖 + 线程池）、EventBus、Time、FileSystem（含文件监听）、Config、内存分配记账 | A-Core |
| E-02 | GPU 延迟释放队列 | 无 deferred destruction；卸载靠 `m_renderer.WaitForGPU()` 全局停顿（`AtmosphereGoldenScene.h:503,516`） | fence 值 + frame-lag 的 GPU 资源延迟释放队列，替换所有卸载路径的全局等待 | A-Core + A-RHI |
| E-03 | 异步 GPU 上传 | `RHICommandQueueType` 有 `Compute/Copy`，但 `RHIContext.cpp:23,51` 与全部上传路径只用 `Direct` + `fence.Wait()` | 启用 Copy 队列做贴图/网格异步上传并与渲染重叠；提供 `AsyncUpload` 接口 | A-RHI |
| E-04 | ResourceStreamer 产品链路 | `Runtime/Main/main.cpp:491` 调用 `Update` 但**零 `Register`**，唯一注册在测试 harness | 把真实资产（地形块/植被块/纹理）注册到流式器；与 World Partition 的 Cell 生命周期绑定 | A-World + A-Resource |
| E-05 | 资源依赖/元数据/热重载/Asset Database | `AssetManager` 只有 `RefCount` + `shared_ptr<void>`；无依赖图、元数据、导入缓存 | 依赖图、`.meta` 元数据、导入缓存与增量导入、文件变更热重载（复用 `ScriptRuntime::ReloadChangedScripts` 模式） | A-Resource |
| E-06 | DXR 加速结构生命周期 | `ModernPipeline.cpp:812-921` 每帧用含变换的 `signature` 决定重建 BLAS+TLAS | 静态 BLAS 缓存 + TLAS instance transform 增量更新；动态物体分离到动态 TLAS | A-Render |
| E-07 | GPU Skinning | `AnimationSystem.cpp:464-475` CPU `DeformVertices` + `Mesh::UpdateVertices` 每帧回传 | Compute Shader 蒙皮 + 骨骼矩阵结构化缓冲，CPU 仅更新 pose | A-Render + A-Gameplay |
| E-08 | Animation State Machine / Blend Tree | `AnimationController` 仅二元 cross-fade；无 BlendTree/StateMachine/IK（审计 2.7） | 参数化状态机 + 1D/2D Blend Tree + 层/叠加 + 基础 IK + 根运动 | A-Gameplay |
| E-09 | 编辑器交互基座 | 无 Undo/Redo、缩略图、拖放/重命名/删除、选中高亮、视口网格、FileDialog（审计 2.12） | 命令栈 Undo/Redo、资产缩略图、拖放、选中轮廓、网格/坐标轴、Win32 FileDialog、Prefab | A-Editor |
| E-10 | 渲染高级特性（按设备能力 opt-in） | Mesh Shader / Virtual Geometry / Virtual Texture / VRS / Sampler Feedback 全 Missing（审计 2.4） | 先 Virtual Texture + VRS（与地形/植被纹理规模直接相关），Mesh Shader 视设备 Tier 决定 | A-Render |
| E-11 | 测试与基准扩展 | 173 用例、9 张 320×240 基准图、无性能预算断言、无长时压测（审计 2.14） | 开放世界固定测试场景 + 新基准机位/基准图 + 性能预算阈值断言 + 长时/显存压测 | A-QA |
| E-12 | 文档与规范同步 | Docs 仅 3/12 份；无 Planned 清单；架构模块状态表滞后；README 3 处不一致（审计第四章） | 补齐 12 份文档、建立 `Planned` 清单并随任务流转、更新模块状态表与 README | A-Docs |

---

# 二、需新开发（New，0 → 1）

| ID | 新系统 | 关键交付物 | 归属 Agent |
|---|---|---|---|
| N-01 | **World Partition**（Cell/Grid、Data Layer、流式激活、World Origin Shifting、HLOD） | `Engine/World/` 新模块 + `AetherWorld` target | A-World |
| N-02 | **Terrain System**（高度场、材质分层/混合、地形碰撞、地形法线） | `Engine/World/Terrain/` | A-Terrain |
| N-03 | **Terrain Chunk + LOD**（四叉树、chunk 边界缝合/geomorph、chunk 级流式、HLOD 合并） | `Engine/World/Terrain/Chunk/` | A-Terrain |
| N-04 | **Vegetation System**（生物群系/密度图/散布规则、风动画、LOD 交叉淡入、植被碰撞） | `Engine/World/Vegetation/` | A-Vegetation |
| N-05 | **GPU Instancing 植被批处理**（通用实例框架泛化 + per-type 实例批 + 植被着色器） | `Engine/Renderer/Instancing/`（复用 `GpuCulling`） | A-Vegetation + A-Render |
| N-06 | **Water System**（水面网格/波浪、反射折射、岸线/浅水、水下、浮力） | `Engine/World/Water/` + 对应 HLSL | A-Water |
| N-07 | **Spline 道路系统**（样条、道路几何、地形贴合/挖填、路面材质混合、路网） | `Engine/World/Spline/` | A-Terrain + A-Water |
| N-08 | **Character Controller**（Jolt `CharacterVirtual` 封装、地面/坡度/台阶、第三人称相机与相机碰撞、移动状态机） | `Engine/Gameplay/Character/` | A-Gameplay |
| N-09 | **Navigation Mesh 与寻路**（Recast/Detour 接入或自研体素化 + 寻路、off-mesh link、动态障碍、分区 navmesh 流式） | `Engine/Gameplay/Navigation/` + `ThirdParty/recastnavigation` | A-Gameplay |
| N-10 | **NPC 行为系统**（行为树/状态机、感知、调度、群体、Lua 绑定；含任务/物品/战斗最小闭环） | `Engine/Gameplay/AI/` | A-Gameplay + A-Script |
| N-11 | **编辑器环境编辑工具**（地形雕刻/绘制、植被笔刷、样条道路编辑、水体放置） | `Editor/Tools/`、`Editor/UI/` 新面板 | A-Editor |
| N-12 | **内容烘焙工具链**（地形/植被/道路/navmesh 烘焙、AssetCompiler 产物格式） | `Tools/AssetCompiler/`、`Tools/WorldBaker/` | A-Tools |
| N-13 | **开放世界集成测试场景**（含地形块、植被、水体、道路、分区边界、角色与 NPC） | `Content/Scenes/OpenWorldTest.scene.json` + 新基准图 | A-QA |

---

# 三、模块依赖关系

## 3.1 分层依赖（自下而上，箭头 = 被依赖方）

```mermaid
graph TD
  Core[A-Core: Core 任务系统 / EventBus / FileSystem<br/>E-01] --> RHI[A-RHI: Copy 队列 / GPU 延迟释放<br/>E-02 E-03]
  Core --> Res[A-Resource: AssetManager 扩展<br/>E-05]
  RHI --> Res
  RHI --> Render[A-Render: BLAS 缓存 / GPU Skinning / VT<br/>E-06 E-07 E-10]
  Res --> World[N-01 A-World: World Partition + 流式<br/>E-04]
  Core --> World
  World --> Terrain[N-02/N-03 A-Terrain: 高度场 / Chunk LOD]
  Terrain --> Veg[N-04/N-05 A-Vegetation + A-Render: 植被 / GPU Instancing]
  Terrain --> Water[N-06 A-Water: 水体]
  Terrain --> Spline[N-07 A-Terrain: 样条道路]
  World --> Stream[E-04 ResourceStreamer 产品链路]
  Stream --> Terrain
  Stream --> Veg
  Terrain --> Phys[A-Gameplay: Physics 地形碰撞扩展]
  Phys --> Char[N-08 角色控制器]
  Terrain --> Nav[N-09 NavMesh]
  Spline --> Nav
  Char --> AI[N-10 NPC 行为]
  Nav --> AI
  Render --> AI
  Terrain --> Editor[N-11 A-Editor: 环境编辑工具]
  Veg --> Editor
  Water --> Editor
  Spline --> Editor
  Editor --> QA[N-13 A-QA: 集成测试场景]
  AI --> QA
  Res --> Tools[N-12 A-Tools: 烘焙工具]
  Terrain --> Tools
  Nav --> Tools
```

## 3.2 硬依赖（必须串行满足）

| 依赖 | 原因 |
|---|---|
| E-01（Job System）→ E-02/E-03/E-05 | 延迟释放、异步上传、导入缓存都需统一任务图与帧同步点 |
| E-02（GPU 延迟释放）+ E-03（Copy 队列）→ E-04 / N-01 | 否则分块流式只能靠全局 `WaitForGPU()`，失去意义 |
| N-01（World Partition Cell 接口）→ N-02/N-03/N-04/N-06/N-07 | 所有环境系统必须挂在 Cell 上做激活/卸载；先定 Cell/Space 接口再实现内容 |
| N-02（Terrain 高度场查询接口）→ N-04/N-06/N-07/N-08/N-09 | 植被散布、岸线、道路贴合、角色落地、navmesh 体素化都依赖 `HeightAt(x,z)` / `NormalAt(x,z)` / 材质层查询 |
| E-04（Streamer 产品链路）→ 所有 chunk 级流式 | 分块加载/卸载统一走流式器，避免各系统自建生命周期 |
| N-05（通用 GPU Instancing 框架）→ N-04 植被批处理 | 植被是实例框架的第一个消费者（也可由 N-03 地形块复用） |
| N-08（角色）→ N-10（NPC 行为） | NPC 复用角色移动/寻路接口；`Character` 组件与 `ScriptBindings` 需先稳定 |
| N-09（NavMesh）→ N-10（NPC 行为） | 行为树节点需要路径查询接口 |
| N-02/N-04/N-06/N-07 → N-11（编辑器工具） | 编辑工具直接调用各系统的运行时 API，接口未定则工具无法写 |
| 各系统接口冻结 → N-13（集成测试场景） | 场景文件结构、组件与序列化字段需先定型 |
| 所有 Task → E-12（文档/Planned 清单） | 文档随任务流转更新，最后统一收口 |

## 3.3 共享文件冲突表（决定不可并行的关键）

| 共享文件 | 涉及 Task | 处理方式 |
|---|---|---|
| `CMakeLists.txt` | 全部 | **单一 Owner（A-Integrator）**集中合并，其他 Agent 提交「待加入源文件清单」而非直接改 |
| `Engine/Renderer/PostProcess/ModernPipeline.{h,cpp}`、`Stage7Config` | E-06、E-07、E-10、N-05、N-06 | 由 A-Render 独占；其他 Agent 通过新增 Pass/新文件接入 |
| `Engine/Renderer/Graph/RenderGraph.h`、`Shaders/` | E-10、N-05、N-06 | A-Render 独占新增 Pass 注册 |
| `Engine/Scene/World.{h,cpp}`、`Component/`、`Serialization/` | N-01、N-02、N-04、N-08、N-10 | A-World 独占 `World` 扩展；组件/序列化由 A-World 统一维护并对外提供「组件注册点」 |
| `Runtime/Game/GameConfig.{h,cpp}`、`GameProject.json` | E-04、N-01、N-08、N-09 | A-Integrator 统一合并配置段 |
| `Runtime/Main/main.cpp` | E-04、N-01、N-08、N-10 | A-Integrator 独占 |
| `Tests/IntegrationTests/AtmosphereGoldenScene.h`、`Tests/Baselines/` | E-11、N-13、各基准图扩展 | A-QA 独占；新增机位由其统一追加，避免基准图互相覆盖 |
| `Docs/Architecture/OverallArchitecture.md`、`README.md`、`DevelopmentLog.md` | E-12 + 全部 | A-Docs 独占；其他 Agent 提供「架构约定条目」文本 |

---

# 四、可并行开发的任务

## Wave A（基础设施，可并行度：中）
| 并行组 | 可同时开工 | 隔离依据 |
|---|---|---|
| A-1 | `OW-001`（E-01 Core 任务系统/EventBus/FileSystem）与 `OW-002`（E-09 编辑器交互基座 Undo/缩略图/FileDialog）与 `OW-003`（E-12 文档体系补齐 12 份 + Planned 清单） | 分别落 `Engine/Core/`、`Editor/`、`Docs/`，无共享文件 |
| A-2（待 OW-001 完成） | `OW-004`（E-02 GPU 延迟释放）与 `OW-005`（E-03 Copy 队列异步上传）与 `OW-006`（E-05 资源依赖/元数据/热重载）与 `OW-007`（E-06 BLAS 缓存） | RHI / Resource / Renderer 分属不同目录，接口各自独立；仅 `CMakeLists.txt` 由 A-Integrator 合并 |

## Wave B（世界与环境，可并行度：高）
| 并行组 | 可同时开工 | 隔离依据 |
|---|---|---|
| B-1（`OW-008` World Partition 接口冻结后） | `OW-010` 地形高度场与材质层 / `OW-014` 水体 / `OW-018` NPC 行为树框架（仅框架与 Lua 绑定，暂不接寻路） / `OW-019` 编辑器工具底座（笔刷框架、面板骨架） | 各系统只依赖 `Cell` 与 `HeightAt` 的**接口头文件**（`Engine/World/WorldSpace.h`、`Terrain/ITerrainQuery.h`），可先按契约并行开发；共享文件按 3.3 处理 |
| B-2（`OW-010` 完成后） | `OW-011` Terrain Chunk + LOD / `OW-012` GPU Instancing 泛化 + `OW-013` 植被系统 / `OW-015` Spline 道路 / `OW-020` 烘焙工具链（地形/植被部分） | 五个不同目录；植被依赖实例化框架可组内串行，其余并行 |

## Wave C（玩法与完善，可并行度：高）
| 并行组 | 可同时开工 | 隔离依据 |
|---|---|---|
| C-1 | `OW-016` Character Controller / `OW-017` NavMesh 与寻路 / `OW-021` GPU Skinning + Animation State Machine / `OW-022` Virtual Texture + VRS / `OW-023` 性能预算与长时压测 | Gameplay / Renderer / Tests 分属不同目录；NavMesh 与角色都只依赖已冻结的地形查询接口 |

## Wave D（集成，可并行度：低）
| 并行组 | 可同时开工 | 隔离依据 |
|---|---|---|
| D-1 | `OW-024` 开放世界集成测试场景 + 基准图扩展 与 `OW-025` 编辑器四类工具收口 | 测试场景与编辑器面板分属 `Content/Tests` 与 `Editor/`，但都需各系统 API 冻结 |

---

# 五、不能并行开发的任务（明确串行链）

1. **OW-001 → OW-004/OW-005/OW-006**：Job System 与帧同步点是延迟释放、异步上传、异步导入的共同前置，必须先定义 `FrameSyncPoint` / `TaskGraph` 接口。
2. **OW-004 + OW-005 → OW-008（World Partition）→ OW-009（Streamer 产品链路）**：Cell 生命周期依赖安全的 GPU 释放与异步上传；流式器注册必须拿到 Cell 事件。
3. **OW-008 接口冻结（Cell/Space/HLOD）→ 所有 Wave B 环境任务**：包括 OW-010/011/012/013/014/015。接口未冻结就并行会产生大量返工。
4. **OW-010 接口冻结（`ITerrainQuery`）→ OW-013（植被散布）/ OW-014（岸线）/ OW-015（道路贴合）/ OW-016（角色落地）/ OW-017（navmesh 体素化）**：高度查询是共同前置。
5. **OW-012（GPU Instancing 泛化）→ OW-013（植被批处理）**：实例框架必须先于其第一个消费者。
6. **OW-016 + OW-017 → OW-018（NPC 行为完整接入）**：行为树框架可提前写（B-1），但路径跟随/移动节点必须等角色与寻路接口。
7. **OW-010/013/014/015 → OW-019/OW-025（编辑器地形/植被/道路/水体工具）**：工具调用运行时 API，不能先于 API。
8. **所有系统 API 冻结 → OW-024（集成测试场景与基准图）**：组件、序列化字段与场景结构必须先定型。
9. **任何改动 `CMakeLists.txt` / `GameConfig` / `Runtime/Main/main.cpp` / `ModernPipeline` / `AtmosphereGoldenScene.h` 的合并**：由 A-Integrator **串行**执行，禁止多 Agent 同时写。
10. **基准图生成与 `--compare` 回归**：必须串行（同一 GPU、同一分辨率、同一预设），禁止并发捕获导致基准污染。
11. **每个 Wave 收尾的 Debug/Release `/W4` 编译 + `ctest` + 冒烟 + Git Commit**：串行，遵循规范 12.2「编译项目→运行测试→检查日志→审查代码→更新文档→Git Commit」。

---

# 六、专业 Agent 分工（重新规划）

> 原则：**一个 Agent 独占一组文件**，跨文件需求通过「接口契约 + A-Integrator 合并」解决；避免多个 Agent 同时改 `CMakeLists.txt`、`ModernPipeline`、`World`、`GameConfig`、`AtmosphereGoldenScene.h`。

| Agent | 角色 | 独占文件范围 | 主要 Task | 交付契约 |
|---|---|---|---|---|
| **A-Core** | 基础设施工程师 | `Engine/Core/**`（新增 Events/Threading/Time/FileSystem/Config/Memory） | OW-001、OW-004（与 A-RHI 协作） | `TaskGraph`/`EventBus`/`FrameSyncPoint`/`DeferredReleaseQueue` 接口，先出头文件供他人依赖 |
| **A-RHI** | 图形接口工程师 | `Engine/RHI/**` | OW-005（Copy 队列）、OW-004（fence 延迟释放 RHI 侧） | `AsyncUpload`、`FencedRelease` 接口；不改 `ModernPipeline` |
| **A-Render** | 渲染架构师 | `Engine/Renderer/PostProcess/**`、`Graph/**`、`Shaders/**`、`Optimization/**`、`Culling/**` | OW-007（BLAS 缓存）、OW-012（实例化泛化，与 A-Vegetation）、OW-021（GPU Skinning）、OW-022（VT/VRS）、E-10 | 独占 `ModernPipeline`/`Stage7Config`/`RenderGraph`；新增 Pass 由本 Agent 注册 |
| **A-Resource** | 资源管线工程师 | `Engine/Resource/**` | OW-006（依赖/元数据/热重载/Asset Database） | `AssetDependencyGraph`、`.meta`、导入缓存接口 |
| **A-World** | 世界架构师 | `Engine/World/**`（新）、`Engine/Scene/World.{h,cpp}`、`Component/**`、`Serialization/**` | OW-008（World Partition）、OW-009（Streamer 接入，与 A-Resource）、OW-023 组件注册点 | **先冻结 `WorldSpace`/`Cell`/`CellEvent`/`HLOD` 接口头文件**，供全部环境 Agent 依赖；独占 Scene 序列化 |
| **A-Terrain** | 地形工程师 | `Engine/World/Terrain/**`、`Engine/World/Spline/**` | OW-010、OW-011、OW-015 | **先冻结 `ITerrainQuery`（`HeightAt`/`NormalAt`/`LayerAt`）**；地形碰撞通过 A-Gameplay 的适配层接入 |
| **A-Vegetation** | 植被/实例化工程师 | `Engine/World/Vegetation/**`、`Engine/Renderer/Instancing/**`（与 A-Render 共建） | OW-012、OW-013 | 依赖 `ITerrainQuery` 与 `Cell`；实例缓冲布局与 `GpuCullingInstanceData` 兼容 |
| **A-Water** | 水体/道路渲染工程师 | `Engine/World/Water/**`、水体相关 HLSL（经 A-Render 注册） | OW-014 | 依赖 `ITerrainQuery`（岸线）与 `Cell` |
| **A-Gameplay** | 玩法/AI 工程师 | `Engine/Gameplay/**`（新）、`Engine/Physics/**`、`Engine/Animation/**` | OW-016、OW-017、OW-018、OW-021（动画部分） | `Character` 组件、`INavigationQuery`、行为树与 `ScriptBindings` 扩展；不改 `World`/`GameConfig` |
| **A-Script** | 脚本绑定工程师 | `Engine/Scripting/**`、`Content/Scripts/**` | OW-018（NPC Lua 绑定）、OW-009（配置绑定） | 绑定扩展走 `ScriptBindings`，不直接引用世界/玩法具体实现 |
| **A-Editor** | 编辑器工程师 | `Editor/**` | OW-002、OW-019、OW-025 | 工具调用各系统公开 API；不把编辑逻辑放进 Runtime（规范 3.2） |
| **A-Tools** | 工具链工程师 | `Tools/**` | OW-020、OW-023（烘焙侧） | 烘焙产物格式与 `AssetCompiler` 输出约定，与 A-Resource 对齐 |
| **A-QA** | 测试与回归工程师 | `Tests/**`、`Content/Scenes/**` | OW-003（测试体系扩展）、OW-024、OW-026 | 独占 `AtmosphereGoldenScene.h` 与 `Tests/Baselines/`；每个 Task 的验收测试由本 Agent 追加 |
| **A-Docs** | 文档与规范工程师 | `Docs/**`、`README.md` | OW-003（文档 12 份 + Planned 清单）、E-12、每 Wave 文档收口 | 独占文档；依据各 Agent 提供的「架构约定条目」更新 |
| **A-Integrator** | 集成与发布工程师（唯一合并者） | `CMakeLists.txt`、`CMakePresets.json`、`Runtime/Main/main.cpp`、`Runtime/Game/GameConfig.{h,cpp}`、`GameProject.json` | 各 Wave 的合并、编译、ctest、冒烟、Git Commit | **所有共享文件唯一 Owner**；按规范 12.2/13 执行，每独立功能一个 `feat:` 提交 |

**协作机制**：
- 每个 Wave 开始前由 A-Integrator 主持「接口契约冻结会」，产出接口头文件（可含声明与文档，不含实现），之后各 Agent 并行。
- Agent 之间不直接改对方文件；需要扩展时提交「接口需求单」给对应 Owner。
- 每个 Task 完成必须附：功能说明、修改/新增文件、设计决策、编译命令、测试命令、测试结果、已知问题、下一步、Git 提交信息（规范 12.3）。
- 每完成一个独立功能提交一次，禁止多个无关功能混在一个提交（规范 13）。

---

# 七、Task ID 拆分与验收标准

编号规则：`OW-<三位序号>`，共 `OW-001`–`OW-026`，按**依赖关系与专业分工**编号（Wave 归属以所在章节为准，编号顺序不代表执行顺序）；`OW-018` 因依赖分叉拆为「行为树框架（Wave B 提前开工）」与「完整接入（Wave C）」两次交付，使用同一 Task ID。每 Task 均给出**输入 / 输出 / 文件范围 / 验收标准**。全部 Task 默认遵守：Debug/Release `/W4` 零警告零错误、既有 173 用例与新用例全通过、0 Debug Layer 错误、9 张既有基准图 `--compare` 全 PASS、不修改既有引擎核心代码语义（只扩展）。

## Wave A：基础设施（解除高风险前置）

### OW-001 — Core 任务系统与基础设施补齐（E-01）
- **输入**：审计报告 2.1；规范 3.2；`Engine/Core/Logging/Log.h` 的 `Mutex()` 模式。
- **输出**：`TaskGraph`（任务提交/依赖/等待/帧同步点）、`EventBus`、`Time`、`FileSystem`（含目录监听）、`Config`、内存分配记账；`FrameSyncPoint` 接口头文件先行冻结。
- **文件范围**：`Engine/Core/{Events,Threading,Time,FileSystem,Config,Memory,Types}/**（新增）、`CMakeLists.txt`（由 A-Integrator 合并）。
- **验收标准**：新增 ≥6 项单测覆盖任务依赖/取消/帧同步与事件分发；`AssetManager::LoadAsync` 与 `ResourceStreamer::Prepare` 迁移到 `TaskGraph` 后 173 用例仍全通过；无数据竞争（并发压测 10k 任务）；Debug Layer 0 错误。

### OW-002 — 编辑器交互基座（E-09）
- **输入**：`Editor/UI/EditorState.h`、`EditorUI.h`；规范 7.2/7.4。
- **输出**：命令栈 Undo/Redo、资产缩略图（复用 `ImageCodec`）、资源拖放/重命名/删除、选中轮廓高亮、视口网格与坐标轴、Win32 `IFileDialog` 封装、Prefab 基础。
- **文件范围**：`Editor/UI/**`、`Editor/Main/main.cpp`、`Engine/Platform/Windows/FileDialog/**`（新增）。
- **验收标准**：≥8 项 `Stage9EditorStateTests` 新增用例覆盖 Undo/Redo、缩略图、拖放、高亮、网格；规范 7.2/7.4 中「选中高亮、网格、坐标轴、缩略图、删除、重命名、拖放」逐项可演示；既有 6 项编辑器单测不回归。
- **可并行**：与 OW-001、OW-003 同组。

### OW-003 — 文档体系与 Planned 清单（E-12 首轮）
- **输入**：规范第十四部分 12 份文档清单；审计报告第四章 9 项偏差。
- **输出**：补齐 `Docs/Architecture/{ModuleArchitecture,DependencyRules}.md`、`Docs/Rendering/{RenderingPipeline,RHI,D3D12,PBR,RenderGraph}.md`、`Docs/Development/{DevelopmentPlan,CodingStandards}.md`、`Docs/API/`，建立统一 `Planned` 清单（含本次 14 项缺口与全部 Task ID），更新 `OverallArchitecture.md` 模块状态表至 Stage 11 第八批，修正 `README.md` 第 5/98/104/108 行。
- **文件范围**：`Docs/**`、`README.md`（A-Docs 独占）。
- **验收标准**：`find Docs -name "*.md"` ≥12；`grep -rn "Planned" Docs` 能列出全部未实现功能且与 Task ID 对应；README 不再出现「Stage 11 进行中」「47 文件」与空指向；文档与 `git ls-files` 模块清单一致。
- **可并行**：与 OW-001、OW-002 同组。

### OW-004 — GPU 延迟释放队列（E-02）
- **输入**：OW-001 `FrameSyncPoint`；`RHIContext::kFramesInFlight`；`AtmosphereGoldenScene.h:503,516` 的 `WaitForGPU()` 用法。
- **输出**：`FencedReleaseQueue`（按 fence 值 + frame-lag 延迟释放 RHI 资源），替换 `ResourceStreamer` Commit/Release、`PBRMaterial::SetBaseColorTexture` 与场景卸载路径的全局等待。
- **文件范围**：`Engine/Core/**`（Core 侧）、`Engine/RHI/RHIContext.{h,cpp}`、`Engine/Resource/Streaming/ResourceStreamer.cpp`、`Tests/IntegrationTests/AtmosphereGoldenScene.h`（由 A-QA 合并）。
- **验收标准**：新增 ≥4 项单测（延迟释放时序、跨帧存活、fence 提前完成、异常路径）；基准场景 `streaming` 机位与 `StreamingGolden.png` 比较 PASS；录制帧时间证明卸载不再触发全管线停顿；0 Debug Layer 错误。

### OW-005 — Copy 队列异步 GPU 上传（E-03）
- **输入**：`RHICommandQueueType::Copy`（`RHITypes.h:58-63`）、`D3D12Compat.h:70`、`Mesh.cpp:67,156`、`Texture2D.cpp:64`。
- **输出**：`RHIContext` 创建 Copy 队列 + fence；`AsyncUpload` 接口；`Mesh`/`Texture2D` 上传路径改为 Copy 队列 + fence 交接，资源在 Direct 队列使用前完成状态转换。
- **文件范围**：`Engine/RHI/**`、`Engine/Renderer/Geometry/Mesh.cpp`、`Engine/Renderer/Texture/Texture2D.cpp`（A-Render 协同）。
- **验收标准**：新增 ≥3 项集成测试（异步上传后像素正确、Resize 期间上传安全、Copy→Direct barrier 无验证错误）；GPU timestamp 显示上传与渲染重叠；既有 `RHIIntegration.*`、`RendererIntegration.*` 与 9 张基准图不回归。

### OW-006 — 资源依赖图 / 元数据 / 导入缓存 / 热重载（E-05）
- **输入**：`AssetManager.h`、`AssetRecord`、`ScriptRuntime::ReloadChangedScripts`；OW-001 `FileSystem` 监听。
- **输出**：`AssetDependencyGraph`、`.meta` 元数据、导入缓存（规范 6.3 的 `Engine Asset Format` + `Asset Database` 环节）、文件变更热重载。
- **文件范围**：`Engine/Resource/**`、`Content/**`（`.meta` 由 A-Tools/A-Resource 生成）。
- **验收标准**：≥6 项单测（依赖环检测、级联失效、元数据往返、缓存命中/失效、热重载、并发安全）；`GLTFManorSceneTest.*` 3 项与 `Stage6SceneIntegration.*` 2 项不回归；热重载不覆盖失败状态（与 `ScriptRuntime` 一致）。

### OW-007 — DXR 静态 BLAS 缓存与 TLAS 增量更新（E-06）
- **输入**：`ModernPipeline.cpp:812-921`、`RHIRayTracingScene`、`D3D12RayTracing.cpp`。
- **输出**：静态几何 BLAS 缓存（按 mesh 复用）、动态/静态 TLAS 分离、仅 instance transform 更新；`UpdateRayTracingScene` 不再因变换变化重建 BLAS。
- **文件范围**：`Engine/Renderer/PostProcess/ModernPipeline.{h,cpp}`、`Engine/RHI/D3D12/RayTracing/**`、`Engine/RHI/RHIRayTracing.h`。
- **验收标准**：新增 ≥3 项单元测试（BLAS 复用计数、动态实例 transform 更新、缓存失效）与 1 项 GPU 集成测试（移动物体时 `CreateScene` 调用次数不增长）；`RayTracingGolden.png` / `GlobalIlluminationGolden.png` 与扰动检出全 PASS；GPU 帧时间对比证明动态场景 RT 开销下降。

## Wave B：世界与环境

### OW-008 — World Partition 核心（N-01）
- **输入**：OW-004/005；`Engine/Scene/World.{h,cpp}`、`SceneSerializer`；规范 6.1/15.2。
- **输出**：`Engine/World/` 新模块（`AetherWorld` target）：`WorldSpace`（Cell/Grid 尺寸、坐标↔Cell 映射）、`Cell`、`CellLayer`/Data Layer、`CellEvent`（激活/卸载）、`HLOD` 接口、World Origin Shifting、`World::SetParent` 层级与 Cell 归属集成、分块序列化。
- **文件范围**：`Engine/World/**`（新）、`Engine/Scene/World.{h,cpp}`、`Engine/Scene/Serialization/**`、`Runtime/Main/main.cpp`（A-Integrator 合并）、`CMakeLists.txt`（A-Integrator）。
- **验收标准**：**先冻结 `WorldSpace.h`/`Cell.h`/`CellEvent.h` 契约头文件**；≥10 项单测（Cell 映射、边界、原点漂移精度、激活/卸载事件、HLOD 选择、跨块实体迁移、分块序列化往返）；`WorldTests.*` 7 项与 `SceneSerializerTests.*` 2 项不回归；提供 `CellLifecycle` 回调供 OW-009 注册。

### OW-009 — ResourceStreamer 产品链路接入（E-04）
- **输入**：OW-008 `CellEvent`；`ResourceStreamer.h`；`Runtime/Main/main.cpp:491`。
- **输出**：Runtime 中按 Cell 激活/卸载注册与注销真实资产；`StreamingConfig` 接入 `GameConfig`/`GameProject.json`；`m_streamer.Update` 与相机/Cell 列表联动；移除「零注册空转」。
- **文件范围**：`Runtime/Main/main.cpp`、`Runtime/Game/GameConfig.{h,cpp}`、`GameProject.json`、`Engine/Resource/Streaming/ResourceStreamer.{h,cpp}`（小改）。
- **验收标准**：新增 ≥4 项测试（Cell 激活触发加载、卸载触发淘汰、预算超限降级、帧节流）；Runtime 实机日志可见 `ResidentCount > 0` 与 `TotalPrepareMilliseconds`；`StreamingGolden.png` 与扰动检出 PASS；`18/18` 冒烟与 Debug/Release 打包 VERIFIED。

### OW-010 — Terrain 高度场与材质分层（N-02）
- **输入**：OW-008 `Cell`；`MeshFactory`、`PBRMaterial`、`PhysicsWorld::RegisterStaticMesh`、`SceneSerializer`。
- **输出**：`ITerrainQuery`（`HeightAt/NormalAt/LayerAt`）**契约先行冻结**；高度场数据（可压缩）、多层材质混合（splatmap/权重图）、地形法线/切空间、地形碰撞体、`TerrainComponent` 与序列化字段。
- **文件范围**：`Engine/World/Terrain/**`（新）、`Engine/Renderer/Shaders/Terrain*.hlsl`（经 A-Render 注册）、`Engine/Scene/Component/**`（A-World 合并）。
- **验收标准**：≥8 项单测（高度双线性采样、法线有限差分、材质层权重归一、高度场压缩往返、碰撞形状正确性、序列化往返）；1 项 GPU 集成测试（多层材质像素差异）；固定场景基准图不回归。

### OW-011 — Terrain Chunk + 四叉树 LOD + 边界缝合（N-03）
- **输入**：OW-010 `ITerrainQuery`；OW-009 流式；`LargeScaleOptimizer::SelectLod`（可复用策略）。
- **输出**：chunk 数据结构（顶点/索引/材质/碰撞）、四叉树 LOD 选择、geomorph 或 skirts 消除接缝、chunk 级流式加载/卸载、HLOD 合并网格生成。
- **文件范围**：`Engine/World/Terrain/Chunk/**`、`Engine/Renderer/Optimization/LargeScaleOptimizer.{h,cpp}`（A-Render 协同）。
- **验收标准**：≥8 项单测（四叉树分裂/合并、邻块 LOD 差 ≤1、接缝顶点重合、geomorph 连续性、HLOD 三角形数递减、加载/卸载状态机）；1 项 GPU 集成测试（LOD 切换时基准图容差内且无裂缝像素）；新基准机位 `terrain` + `TerrainGolden.png`（A-QA 追加）。

### OW-012 — 通用 GPU Instancing 框架泛化（N-05）
- **输入**：`GpuCulling.{h,cpp}`（176 字节 `GpuCullingInstanceData`）、`GpuCulling.hlsl`/`GpuDriven.hlsl`、`ExecuteIndirectDrawIndexed`、`RHIIndirectDrawIndexedArgs`。
- **输出**：`Engine/Renderer/Instancing/`：`InstanceBatch`（按 mesh/material/type 分组）、`InstanceBuffer` 布局与更新、每类型剔除配置（距离/屏幕尺寸/阴影）、`ExecuteIndirect` 通用路径；保持与既有 `gpuculling`/`gpudriven` 机位像素一致。
- **文件范围**：`Engine/Renderer/Instancing/**`（新）、`Engine/Renderer/Culling/**`（A-Render 协同）、`Engine/Renderer/Shaders/Instancing*.hlsl`。
- **验收标准**：≥6 项单测（批分组、实例缓冲布局、剔除阈值、indirect args 生成）；`GpuCullingGolden.png`/`GpuDrivenGolden.png` 与 2 组扰动检出全 PASS（证明泛化未破坏原路径）；10 万实例压测 GPU 帧时间与显存记账符合预算。

### OW-013 — Vegetation System（N-04）
- **输入**：OW-010 `ITerrainQuery`、OW-008 `Cell`、OW-012 `InstanceBatch`；`Content/Textures/ManorFoliage_BaseColor.png`（仅参考）。
- **输出**：生物群系/密度图/散布规则、植被资产类型与 LOD、风动画（顶点/实例级）、LOD 交叉淡入、植被碰撞与交互开关、按 Cell 的流式实例批。
- **文件范围**：`Engine/World/Vegetation/**`（新）、`Engine/Renderer/Shaders/Vegetation*.hlsl`（A-Render 注册）、`Content/Vegetation/**`（新资产）。
- **验收标准**：≥8 项单测（分布确定性、密度图采样、坡度/高度排斥、LOD 交叉淡入连续性、Cell 卸载后实例数归零）；1 项 GPU 集成测试 + 新基准机位 `vegetation` + `VegetationGolden.png`；故意扰动（关闭风/降低密度/关闭交叉淡入）均被容差比较检出；10 万实例下 Draw Call 保持在预算阈值内。

### OW-014 — Water System（N-06）
- **输入**：OW-010 `ITerrainQuery`（岸线）、OW-008 `Cell`、`RenderGraph`、`ModernPipeline`（A-Render 注册 Pass）。
- **输出**：水面网格与波浪（Gerstner 或 FFT）、反射/折射（复用/扩展 RT 反射与屏幕空间路径）、浅水深色与岸线泡沫、水下渲染、浮力与 `PhysicsWorld` 交互、按 Cell 的水体块。
- **文件范围**：`Engine/World/Water/**`（新）、`Engine/Renderer/Shaders/Water*.hlsl`、`Engine/Renderer/PostProcess/ModernPipeline.*`（A-Render 独占合并）。
- **验收标准**：≥6 项单测（波形确定性、岸线判定、浮力、Cell 归属）；1 项 GPU 集成测试（反射/折射与关闭效果像素差异）；新基准机位 `water` + `WaterGolden.png`；9 张既有基准图不回归（默认 opt-in 关闭）。

### OW-015 — Spline 道路系统与地形贴合（N-07）
- **输入**：OW-010 `ITerrainQuery`、OW-008 `Cell`；规范未定义，需先出「道路数据结构约定」交 A-Docs。
- **输出**：样条曲线（Catmull-Rom/Bezier）、道路几何生成、地形贴合与挖填、路面材质混合、路网拓扑（供 OW-017 navmesh 使用）。
- **文件范围**：`Engine/World/Spline/**`（新）、`Engine/Renderer/Shaders/Road*.hlsl`、`Content/Splines/**`。
- **验收标准**：≥6 项单测（弧长参数化、切/法线连续、贴合高度误差、材质权重、拓扑连通）；1 项 GPU 集成测试；新基准机位 `road` + `RoadGolden.png`；道路与地形无穿插（像素级断言）。

### OW-018（框架部分，可提前至 B-1）— NPC 行为树框架与 Lua 绑定（N-10 前半）
- **输入**：`ScriptRuntime`/`ScriptBindings`、`Content/Scripts/ManorEstateDemo.lua`；OW-008 `CellEvent`（NPC 随 Cell 激活）。
- **输出**：`Engine/Gameplay/AI/` 行为树/状态机核心（节点、黑板、Tick、条件/动作节点）、Lua 绑定、`NpcComponent`。
- **文件范围**：`Engine/Gameplay/AI/**`（新）、`Engine/Scripting/**`（A-Script 合并）、`Content/Scripts/**`。
- **验收标准**：≥8 项单测（节点组合、黑板、Tick 顺序、失败/成功传播、序列化）；3 项脚本绑定测试；**不含路径跟随/移动节点**（待 OW-016/017）。

### OW-019 — 编辑器工具底座 + 四类编辑工具（N-11 / E-09 后半）
- **输入**：OW-002、OW-010/013/014/015 的公开 API、OW-008 `Cell`。
- **输出**：地形雕刻/高度笔刷与材质绘制、植被笔刷（密度/类型/擦除）、样条道路编辑（控制点增删/切线）、水体放置与范围编辑；工具结果写入分块场景序列化。
- **文件范围**：`Editor/Tools/**`（新）、`Editor/UI/**`。
- **验收标准**：≥8 项单测（笔刷影响范围、撤销栈、序列化往返）；四类工具各有一条「编辑→保存→重载→渲染一致」的集成测试；Undo/Redo 覆盖全部工具操作。

### OW-020 — 内容烘焙工具链（N-12）
- **输入**：OW-010 高度场格式、OW-013 密度图、OW-015 路网、OW-017 navmesh 格式、OW-006 `Engine Asset Format`。
- **输出**：`Tools/AssetCompiler/`（规范第四部分要求）、`Tools/WorldBaker/`（地形/植被/道路/navmesh 烘焙）、烘焙产物版本与校验（复用 `GamePackager` 的 FNV-1a manifest 模式）。
- **文件范围**：`Tools/**` 新增目录、`CMakeLists.txt`（A-Integrator 合并）。
- **验收标准**：≥6 项单测（产物确定性、版本兼容、校验和、增量烘焙）；烘焙产物能被 Runtime 加载且与未烘焙源渲染一致（基准图容差内）；打包清单包含烘焙产物且 VERIFIED。

## Wave C：玩法与完善

### OW-016 — Character Controller（N-08）
- **输入**：`PhysicsWorld.cpp` 的 Jolt 封装、`Camera::ApplyInput`、`InputActionMap`、`ITerrainQuery`。
- **输出**：`JPH::CharacterVirtual` 封装、地面检测/坡度/台阶、第三人称相机与相机碰撞、移动状态机（走/跑/跳/落/游）、`CharacterComponent` 与 `ScriptBindings` 动作输入。
- **文件范围**：`Engine/Gameplay/Character/**`（新）、`Engine/Physics/**`、`Engine/Scene/Component/**`（A-World 合并）、`Runtime/Game/GameConfig.*`（A-Integrator）。
- **验收标准**：≥10 项单测/集成测试（台阶、坡度、跳跃落地、相机碰撞、地形跟随、输入映射、序列化往返）；实机可切换「自由飞行 ↔ 角色模式」；既有 `Stage8PhysicsTests.*` 3 项不回归。

### OW-017 — Navigation Mesh 与寻路（N-09）
- **输入**：`ITerrainQuery`、OW-015 路网、`PhysicsWorld` 碰撞几何；规范第 139 行 Recast/Detour 选型。
- **输出**：`ThirdParty/recastnavigation`（固定版本 + 许可证记录，遵循规范 2.1）、`Engine/Gameplay/Navigation/`：navmesh 体素化/烘焙、路径查询（A*/漏斗平滑）、off-mesh link、动态障碍、按 Cell 的 navmesh 流式、`INavigationQuery` 契约。
- **文件范围**：`ThirdParty/recastnavigation*`（新增）、`Engine/Gameplay/Navigation/**`、`CMakeLists.txt`（A-Integrator）、`Tools/WorldBaker`（A-Tools）。
- **验收标准**：≥10 项单测（体素化、多边形邻接、路径连续性、off-mesh link、动态障碍、Cell 卸载后查询安全）；1 项集成测试（角色沿路径从 A 到 B 无穿透）；性能断言（1 km² navmesh 烘焙时间与查询延迟在预算内）。
- **注意**：若决定自研而非接入 Recast/Detour，须按规范 12.5 向项目负责人说明差异并请求决策。

### OW-018（完整接入）— NPC 行为系统（N-10 后半）
- **输入**：OW-018 框架、OW-016 `Character`、OW-017 `INavigationQuery`、OW-009 流式。
- **输出**：感知（视锥/听觉）、路径跟随/移动节点、调度与群体、任务/物品/战斗最小闭环、NPC 随 Cell 激活/休眠。
- **文件范围**：`Engine/Gameplay/AI/**`、`Engine/Scripting/**`（A-Script）、`Content/Scripts/**`。
- **验收标准**：≥10 项单测 + 1 项集成测试（≥20 NPC 同时寻路/避障且帧时间符合预算）；脚本可定义行为树并热重载；Cell 卸载后无悬空 NPC 引用。

### OW-021 — GPU Skinning + Animation State Machine / Blend Tree（E-07 + E-08）
- **输入**：`AnimationSystem.cpp:464-475`、`Skinning.h`、`AnimationController`、`RHI Compute`。
- **输出**：Compute 蒙皮 + 骨骼矩阵结构化缓冲、参数化状态机、1D/2D Blend Tree、层/叠加、基础 IK、根运动。
- **文件范围**：`Engine/Animation/**`、`Engine/Renderer/Scene/AnimationSystem.{h,cpp}`、`Engine/Renderer/Shaders/Skinning*.hlsl`（A-Render）。
- **验收标准**：≥10 项单测（状态机转移、Blend Tree 权重、层叠加、IK 收敛、根运动位移）；`Stage8AnimationTests.*` 5 项、`Stage8AnimationImportTests.*` 2 项、`Stage8AnimationRenderTest` 与 `Stage8ManorFullSceneTest.*` 2 项不回归；50 角色同屏时 CPU 蒙皮耗时下降且 GPU 计时可测。

### OW-022 — Virtual Texture + VRS（E-10 首轮）
- **输入**：`RHITypes.h`、`D3D12Device` 能力查询、`RHIDevice::GetFeatureLevel`、`GameConfig` opt-in 模式。
- **输出**：虚拟纹理页表/物理页池/反馈缓冲（或 Sampler Feedback 视设备能力）、VRS Tier 1 接入；设备不支持时静默回退（规范 2.3）。
- **文件范围**：`Engine/RHI/**`、`Engine/Renderer/Texture/**`、`Engine/Renderer/Shaders/**`、`Runtime/Game/GameConfig.*`（A-Integrator）。
- **验收标准**：≥6 项单测（页表映射、淘汰、反馈解析、降级路径）；新基准机位 `virtualtexture` + 基准图；不支持设备回退后 9 张既有基准图不回归。

### OW-023 — 性能预算与长时压测（E-11 前半）
- **输入**：`PerformanceStats`、`Stage11PerformanceIntegration`、`LastTest.log`。
- **输出**：帧时间/显存/Draw Call/三角形/流式加载延迟的**阈值断言测试**、1 小时长时运行压测、显存碎片与泄漏检测、分块加载卡顿统计。
- **文件范围**：`Tests/**`（A-QA）、`Engine/Core/Profiling/**`（A-Core 小改）。
- **验收标准**：新增 ≥5 项带明确阈值的性能断言；长时压测无显存单调增长、无 `[ERROR]`/`[WARN]`、帧时间 P95 在预算内；结果写入 `Docs/Development/DevelopmentLog.md`。

## Wave D：集成与收口

### OW-024 — 开放世界集成测试场景与基准图扩展（N-13 + E-11 后半）
- **输入**：全部系统 API 冻结、`AtmosphereGoldenScene.h` 9 机位 harness、`Tools/RenderBaseline`、`ImageDiff` 容差、庄园场景 45 实体。
- **输出**：`Content/Scenes/OpenWorldTest.scene.json`（含地形块、植被、水体、道路、分区边界、角色与 NPC）、新增机位与基准图（terrain/vegetation/water/road/worldpartition/gameplay 等）、故意扰动检出用例、更高分辨率（≥1280×720）基准组。
- **文件范围**：`Content/Scenes/**`、`Tests/IntegrationTests/AtmosphereGoldenScene.h`、`Tests/IntegrationTests/Stage12*Tests.cpp`、`Tests/Baselines/**`、`Tools/RenderBaseline/main.cpp`（A-QA 独占）。
- **验收标准**：每个新机位有基准图 + ≥2 组故意扰动检出；`AetherRenderBaseline.exe --compare --preset=<全部>` 全 PASS；Debug/Release `ctest` 全通过（目标 ≥220 项）；0 Debug Layer 错误；新场景可作为庄园场景之外的第二个集成测试基础。

### OW-025 — 编辑器四类工具收口与端到端验证
- **输入**：OW-019 + 全部环境/玩法 API。
- **输出**：编辑器内完成「创建地形 → 绘制材质 → 撒植被 → 铺道路 → 放水体 → 放角色/NPC → 保存 → Play → 停止 → 重载」全流程；Editor 与 Runtime 共享同一套引擎核心（规范 3.2）。
- **文件范围**：`Editor/**`、端到端测试（A-QA 追加）。
- **验收标准**：规范 Stage 9 验收标准升级版可演示；Play/Stop 后状态一致；场景保存/加载往返像素一致（基准图容差内）。

### OW-026 — Stage 12 收口：编译/测试/冒烟/打包/文档/Git
- **输入**：Wave A–D 全部产物。
- **输出**：Debug/Release `/W4` 零警告零错误、`ctest` 全通过、18/18（或扩充后）冒烟、Debug/Release 打包 VERIFIED、12 份文档与 `Planned` 清单同步、架构文档新增「开放世界约定」章节、`DevelopmentLog.md` 逐 Task 记录、按规范 13 的 `feat:` 提交序列。
- **文件范围**：`Docs/**`、`README.md`、`CMakeLists.txt`、Git 提交（A-Integrator + A-Docs）。
- **验收标准**：`git status --short` 干净；`git log` 中每个 OW Task 至少一个独立提交；`Docs/Architecture/OverallArchitecture.md` 模块状态表覆盖新增模块；`README.md` 当前阶段更新为 Stage 12 且无 Planned 空指向；向项目负责人提交验收报告。

---

# 八、Wave 级里程碑与验收门

| Wave | 目标 | 完成门（全部满足才可进入下一 Wave） |
|---|---|---|
| **A** | 解除高风险前置 | OW-001~007 完成；`TaskGraph`/`FrameSyncPoint`/`AsyncUpload`/`FencedReleaseQueue` 接口冻结；173 + 新增用例全通过；9 张基准图全 PASS |
| **B** | 世界层与环境层成形 | OW-008~015/018 框架/019/020 完成；`WorldSpace`/`Cell`/`ITerrainQuery`/`InstanceBatch` 契约冻结并文档化；Runtime 流式器 `ResidentCount>0`；新基准机位 ≥4 个 |
| **C** | 玩法层与完善项 | OW-016~018/021~023 完成；角色可在地形上行走并沿 navmesh 寻路；≥20 NPC 同屏；性能阈值断言通过 |
| **D** | 集成与验收 | OW-024~026 完成；`ctest` ≥220 项；Debug/Release 打包 VERIFIED；文档 12 份 + Planned 清单同步；Git 干净 |

**回滚与风险约束**（规范 12.4）：不删除既有功能、不改变 C++20/DX12/Lua/Jolt/miniaudio 技术栈、不引入完整游戏引擎、高级功能一律默认关闭 opt-in 且设备不支持时静默降级、每 Task 独立编译与提交、GPU 同步问题未解决前不叠加新系统。新增第三方（Recast/Detour、Virtual Texture 相关）必须记录名称/版本/许可证/用途/接入模块（规范 2.1）。

---

# 九、待项目负责人决策事项

1. **NavMesh 技术路线**：接入规范选型的 Recast/Detour，还是自研体素化 + A*（规范 12.5 要求重大架构决策须请示）。
2. **地形数据方案**：高度场 + splatmap 分层 vs 体素/SDF；影响 OW-010 全部下游接口。
3. **Virtual Geometry / Mesh Shader**：是否纳入 Stage 12（依赖目标 GPU Tier 与工作量），还是延后到 Stage 13。
4. **基准图分辨率与容差**：新增机位是否提升到 ≥1280×720、是否对 Debug/Release 分别维护基准（现共用 9 张，Release `raytracing` MAE≈8.7e-6）。
5. **庄园场景定位**：保留为「渲染/Stage 8 集成基座」，还是逐步改造为开放世界测试场景（建议新建 `OpenWorldTest.scene.json`，不改动庄园）。
6. **Agent 数量与并行度**：本规划按 15 个专业 Agent 设计；若实际并行 Agent 数受限，按 Wave A→D 顺序收敛到 6–8 个。
