# Demo001 M5 阶段报告（Agent 00）

> 阶段：M5 Runtime 集成、QA 与交付验收｜状态：**完成，等待项目负责人批准合并回 `develop`**
> 并行执行：Agent 07（Demo 项目与 Runtime 集成，D027–D028）∥ Agent 08（QA 文档与冒烟脚本，D029–D031）；Agent 00 负责 CMake 合并、打包链路、统一编译、实机截图与最终验收（D032）。

## 1. M5 交付

**Agent 07（D027–D028）**
- `Engine/Gameplay/Save/SaveGameSystem.{h,cpp}`：严格按 `GameplayContracts.md` §2.5 实现，`Demo001/Saves/<slot>.json`，FileSystem + JsonValue 往返；`Load` 成功即使用存档时间，绝不采系统时间；`ApplyToWorld` 置 `InitializedFromSave=true`，恢复 Time/Stats/Inventory/PlayerFeetPosition。
- `Demo001/Source/Main/main.cpp`：独立 `AetherDemo001` 应用入口，贯通 `Demo001Config`、GameProject/GameConfig、SceneSerializer、SceneRenderer、PhysicsWorld、SceneTerrainBridge、CharacterController、AnimationSystem（注册 `Character.gltf` 13 骨骼 + Idle/Walk/Run/Jump）、Audio、InventorySystem、CharacterStatsSystem、InteractionSystem、GameTimeSystem、DayNightController、DemoUI 与 SaveGameSystem；5 秒自动保存 + 退出保存；按正确顺序 Shutdown。
- `Demo001/GameProject.json`：10:00 黄金氛围渲染配置、`Interact=E` 等输入映射、`contentDirectory="../Content"`；`Demo001Config` 增 `--no-save` 且原 4 项单测不变。

**Agent 08（D029–D031）**
- `Demo001/Docs/{Controls,GameplayDesign,TestReport,PerformanceReport}.md`：操作说明、Gameplay 数据流、全量测试报告与性能报告（M5 实测数据由 Agent 00 补齐）。
- `Build/smoke_demo001.py`：20 项冒烟（Debug/Release 各 8 + 打包 4），检查 exit、`[ERROR]`/`[FATAL]`/`[D3D12-Debug]`，覆盖默认启动、显式项目/场景、出生点覆盖、`--no-save`、非法场景失败、存档新建与继续、打包构建/`--verify-only`/独立目录运行。

**Agent 00 集成与交付（D032）**
- `CMakeLists.txt`：`AetherGameplay` 增加 `SaveGameSystem.cpp`；新增 `AetherDemo001` 可执行目标（链接 `AetherApplication`/`AetherRenderer`/`AetherScene`/`AetherWorld`/`AetherAudio`/`AetherPhysics`/`AetherGameFramework`/`AetherGameplay`/`AetherDemo001UI`）。
- `Tools/GamePackager/main.cpp`：保留 `AetherRuntime.exe` 兼容命名，额外输出源 exe 同名文件（`AetherDemo001.exe`），自动纳入 manifest 与 `--verify-only`。
- `Demo001/Source/Main/main.cpp` 增补：`--hour=0..23`（仅新建游戏时覆盖初始小时，存档恢复无效）、`--screenshot=<path.png>`（离屏 8 帧预热 + `SavePngRGBA8` 回读）、每 300 帧 `[Perf]` 摘要、包内工程/Content 优先（保证可重定位自包含）、显式 `--scene=` 缺失时明确报错不静默回退、临时解除 ImGui overlay 以避免 `RenderFrameToTarget` 触发双重 `ImGui::Render`。
- `.gitignore`：`Build/*` + 冒烟脚本例外，忽略第三方 `build/`/`Build/` 与 `Demo001/Saves/`。
- 最终演示截图：`Demo001/Docs/Demo001Final.png`（1280×720，10:00，房屋/地形/土路/树木/餐桌椅/灌木花草/角色与阴影齐全）。
- 独立交付包：`Build/Packages/Demo001-Release`（87 files，33.56 MB，`PACKAGED` + `VERIFIED`；包内 `AetherDemo001.exe` 在外部 cwd 加载包内 `GameProject.json` 与 `Content`，exit=0，0 ERROR）。

## 2. 集成阶段修复

1. `Demo001/GameProject.json` 位于 `<root>/Demo001/`，`contentDirectory="Content"` 会解析到不存在的 `Demo001/Content` → 改为 `"../Content"`，打包器重写包内工程为 `"Content"`。
2. `ResolveScenePath` 对显式 `--scene=` 缺失时静默回退到项目默认场景 → 仅默认场景允许回退，显式路径缺失时 `Failed to load scene` 并返回 exit=1。
3. `RenderFrameToTarget` 内部调用 `RHIContext::EndFrame()` 会触发 ImGui overlay，引发 `g.WithinFrameScope` 断言 → 截图期间临时 `SetFrameOverlay(nullptr)` 并恢复 `RegisterUiOverlay()`。
4. 离屏截图首帧 TAA/曝光历史未收敛 → 预热 8 帧后回读。
5. 首轮 17:35 截图接近日落导致画面过暗 → 确认为按 Windows 本地时间初始化的正常昼夜行为，新增 `--hour=10` 演示/QA 覆盖参数（默认契约不变）。
6. 包内 exe 在源码树内运行时向上命中源码树工程而非包内工程 → `FindDemoProjectFile`/`FindContentRoot` 优先检查 exe 同目录，验证真正自包含。

## 3. 验收结果

- Debug / Release `/W4` **零警告零错误**。
- Debug 全量 CTest **471/471**、Release 全量 CTest **471/471**。
- Debug / Release 18 机位基准图 `AetherRenderBaseline.exe --compare` 均 **18/18 PASS**，0 D3D12 Debug Layer 错误。
- `python Build/smoke_demo001.py` **20/20 PASS**，0 `[ERROR]`/`[FATAL]`/Debug Layer 错误；`SaveNewGame` 新建时间偏差 0.5 s，`SaveContinueTimePreserved` 恢复 2001-02-03 且 delta=0.0 s（不重置为系统时间）。
- `AetherGamePackager.exe` 对 `Build/Packages/Demo001-Release` 输出 `PACKAGED` / `VERIFIED`（87 files），包内 `AetherDemo001.exe` 在外部 cwd 运行 exit=0。
- 性能实测（RTX 4070 SUPER，1280×720，全特效，45 s）：Release 899 帧、稳态约 20–21 FPS、GPU P95 12.36 ms、CPU P95 51.55 ms、420 DrawCalls / 678,852 Triangles、显存稳定 203 MiB；Debug GPU P95 31.02 ms、CPU P95 78.70 ms、显存稳定 203 MiB。

## 4. 遗留项与等待批准

- **性能待优化**：Release CPU P95 51.55 ms 超过引擎默认 33.33 ms 预算（GPU 在预算内），属全特效配置下的 CPU 侧瓶颈；功能与画面验收不受影响，后续可优化 CSM/Volumetric Fog/SSAO 提交或提供性能档位。
- **可选视觉增强**：当前背包槽位以分类色块 + 类别字形呈现，未接入自定义 ImGui 纹理（规避 OW-026 断言）；`IconPath` 字段已完整保存。
- 按任务书 §13，M5 到此完成。请确认是否批准将 `feature/demo001` 合并回 `develop`，或继续优化 Demo001 性能/UI 图标。
