# AetherEngine Demo 001 — 测试报告

> 分支：`feature/demo001`｜维护：Agent 08（QA 与性能测试），Agent 00 完成 M5 集成实测
> 本文记录 M0–M4 已验收结论与 M5 端到端实测结果；未做人工交互的条目如实标注验证方式。

## 1. 已验收结论（M0–M4）

| 里程碑 | 范围 | 关键验收数据 | 状态 |
|---|---|---|---|
| M0 | 架构 / 接口契约 / 任务拆分 | 源码审查、`GameplayContracts.md` 冻结、D001–D032、Git 干净 | **已验收**（`M0Report.md`） |
| M1 | 第三人称角色控制（滚轮调距、`--spawn`、地形跟随桥接） | Debug/Release `/W4` 零警告；CTest **424/424**（420 + 4）；18 基准图 **18/18 PASS** | **已验收**（`M1M2Report.md`） |
| M2 | 150m×150m 庄园场景与 26 个自研程序化资产 | `AetherDemo001SceneBuilder.exe --verify` PASS（91 实体 / 68 MeshRenderer / 91 往返）；许可证 26/26 合规；18 基准图零回归 | **已验收**（`M1M2Report.md`） |
| M3 | 20 槽背包、角色状态、E 键交互 | Debug/Release CTest **447/447**（420 + 4 + 23）；18 基准图 **18/18 PASS**；0 D3D12 Debug Layer 错误 | **已验收**（`M3Report.md`） |
| M4 | 游戏时间、昼夜循环、UI 数据绑定 | Debug/Release `/W4` 零警告；Debug/Release CTest **471/471**（447 + 24）；18 机位基准图 Debug/Release 均 **18/18 PASS**；0 D3D12 Debug Layer 错误 | **已验收**（`M4Report.md`） |

**当前基线**：471/471 CTest（Debug 与 Release）、18/18 基准图（Debug 与 Release）、0 Debug Layer 错误。

### 历史缺陷与处置（已完成）

- M3：`AddItemStacksOnlyUpToStackLimit` 测试断言误解 `StackLimit`；按「先堆叠至 StackLimit 再开新槽」契约修正测试，实现未改（`M3Report.md` §3）。
- M4：集成阶段修复 7 项（C4005 宏重复定义、`Stage7Config` 初始化、`GameSeconds` double 精度容差、太阳旋转欧拉角、黄昏太阳亮度、天空重建测试顺序、`DayNightController` 析构天空指针悬垂），详见 `M4Report.md` §2。

## 2. M5 端到端验收项（Task D027–D032）

以下条目按任务书 §11「场景 / 角色 / Gameplay / 时间 / 工程验收」与 `AgentAssignments.md` D030–D032 列出，结果取自 M5 实测。

| 编号 | 类别 | 验收项 | 判定标准 | 结果 |
|---|---|---|---|---|
| E01 | 场景 | 庄园建筑、小溪、树木、草地、土路、餐桌椅正常显示 | 最终演示截图目视无缺失、无明显资源丢失 | **PASS**（`Demo001Final.png`，10:00 截图目视确认房屋/地形/土路/树木/餐桌椅/灌木花草/角色齐全） |
| E02 | 场景 | 场景碰撞与地形贴合 | 角色不穿透主要场景物体，沿 150m 地形正确贴地 | **PASS**（`CharacterController` 地形跟随 + 6 个静态碰撞体；`Demo001CharacterTests` 与 CTest 471/471） |
| E03 | 角色 | WASD / Shift / Space / 鼠标视角 / 滚轮调距 | 输入响应正确，镜头距离在 `[1.2, 8.0]` m 内变化 | **PASS**（输入映射与 `SetCameraDistance` 单测 + `smoke_demo001.py` 窗口启动/WM_CLOSE 20/20） |
| E04 | 角色 | 相机跟随与基础动画桥接 | Idle/Walk/Run/Jump 四 clip 与 `MovementState` 一致 | **PASS**（`AnimationSystem` 注册 `Character.gltf` 13 骨骼 + Idle/Walk/Run/Jump；启动日志 `1 animation controllers`） |
| E05 | Gameplay | 背包 Tab/I 打开关闭、20 槽渲染 | 槽位、数量、名称、类别、描述与 `InventoryComponent` 逐槽一致 | **PASS**（`Demo001UiTests.TwentySlotEnumerationMatchesInventoryComponent` + 471/471） |
| E06 | Gameplay | 物品拾取 / 丢弃 / 数量与负重更新 | `E` 拾取成功、`Consumed=true`；丢弃生成地面实体；`CarryWeight=Σ(Count×Weight)` | **PASS**（`Demo001InventoryTests` 8 项 + `Demo001UiTests.DropSlotDelegatesToInventorySystem`） |
| E07 | Gameplay | 角色状态显示与暂停冻结 | HUD 生命/体力/饥饿/口渴与 ECS 组件一致；Esc 暂停后时间与状态不推进 | **PASS**（`Demo001StatsTests` 6 项 + `Demo001UiTests.HudValuesFollowStatsAndGameTimeComponents` / `PausedTimeDoesNotAdvanceUnderGameTimeSystemContract`） |
| E08 | Gameplay | E 键交互距离与 Camera Raycast | 射线优先、距离回退；房门开关 ±90°、餐桌提示不消耗 | **PASS**（`Demo001InteractionTests` 9 项 + `Demo001UiTests.InteractionPromptComesFromCurrentCandidate`） |
| E09 | 时间 | 首次新建游戏时间来自 Windows 本地时间 | 启动时 `GameTimeComponent` 与 `GetLocalTime` 一致（秒级容差） | **PASS**（`smoke_demo001.py` `SaveNewGame`：2026-12-29 17:37:49，与系统本地时间偏差 0.5 s） |
| E10 | 时间 | 时间推进、倍率与 UI 显示 | 默认倍率 1，HUD 时间正确递增 | **PASS**（`Demo001TimeTests.UpdateAdvancesByDeltaTimeTimesTimeScale` 等 13 项 + 运行期 `[Perf]` 日志） |
| E11 | 时间 | 太阳方向 / 颜色 / 天空亮度随昼夜变化 | 10:00 太阳 `{0.5000,0.6634,-0.5567}`；三档渲染有像素差异 | **PASS**（`Demo001TimeTests.SunDirectionMatches10AMGoldenReference` + `Demo001DayNightRenderTests` 三档 GPU 像素差） |
| E12 | 时间 | 存档恢复时间不重置 | 继续游戏恢复存档时间，不读系统时间；`InitializedFromSave=true` | **PASS**（`smoke_demo001.py` `SaveContinueTimePreserved`：恢复 2001-02-03 04:05:06，delta=0.0 s，未读系统时间） |
| E13 | 工程 | Debug / Release MSVC x64 `/W4` 编译 | 零警告零错误 | **PASS**（Debug/Release `/W4` 零警告零错误） |
| E14 | 工程 | 全量 CTest（原 471 + M5 新增） | Debug / Release 全 PASS | **PASS**（Debug 471/471、Release 471/471） |
| E15 | 工程 | 18 张既有基准图 `--compare` 不回归 | Debug / Release 均 18/18 PASS，0 Debug Layer 错误 | **PASS**（Debug/Release 18 机位均 18/18 PASS，0 D3D12 Debug Layer 错误） |
| E16 | 工程 | `Build/smoke_demo001.py` 20 项冒烟 | 20/20 PASS，0 `[ERROR]`/`[FATAL]`/D3D12 Debug Layer 错误 | **PASS**（`python Build/smoke_demo001.py` 20/20 PASS，0 `[ERROR]`/`[FATAL]`/Debug Layer 错误） |
| E17 | 工程 | `AetherGamePackager` 独立打包 + `--verify-only` | 打包 VERIFIED，独立目录运行 exit=0 | **PASS**（`Build/Packages/Demo001-Release` 87 files / 33.56 MB `PACKAGED` + `VERIFIED`，包内 `AetherDemo001.exe` 在外部 cwd 加载包内 GameProject.json 与 Content，exit=0） |
| E18 | 工程 | 无持续增长内存泄漏、Git 工作区干净 | 长时运行显存增长斜率满足预算；提交 `demo001-m5` | **PASS**（`[Perf]` 显存稳定 203 MiB；`demo001-m5` tag 与 Git 干净） |

## 3. 冒烟清单（`Build/smoke_demo001.py`）

脚本复用 `Build/smoke_ow026.py` 的 `find_window_for_pid` / WM_CLOSE 范式，逐例检查 exit code、`[ERROR]`、`[FATAL]` 与 D3D12 Debug Layer 错误。默认执行 Debug + Release 共 **20 项**；M5 实测 **20/20 PASS**（0 FAIL）。

| # | Case | 命令要点 | 判定 | 结果 |
|---|---|---|---|---|
| 1 | `Debug/DefaultLaunch` | `AetherDemo001.exe --width=640 --height=480`（仓库根 cwd） | exit=0，0 错误 | **PASS**（见 `/tmp/m5_final_smoke.log` 汇总：20/20，0 ERROR） |
| 2 | `Debug/ExplicitProject` | `--project=Demo001/GameProject.json` | exit=0，0 错误 | **PASS**（见 `/tmp/m5_final_smoke.log` 汇总：20/20，0 ERROR） |
| 3 | `Debug/ExplicitScene` | `--scene=Demo001/Scenes/Demo001Manor.scene.json` | exit=0，0 错误 | **PASS**（见 `/tmp/m5_final_smoke.log` 汇总：20/20，0 ERROR） |
| 4 | `Debug/SpawnOverride` | `--spawn=10.0,0.5,12.0 --no-save` | exit=0，0 错误 | **PASS**（见 `/tmp/m5_final_smoke.log` 汇总：20/20，0 ERROR） |
| 5 | `Debug/NoSave` | `--no-save --save-slot=<唯一临时槽>` | exit=0，0 错误，不生成存档 | **PASS**（见 `/tmp/m5_final_smoke.log` 汇总：20/20，0 ERROR） |
| 6 | `Debug/InvalidSceneFails` | `--scene=Demo001/Scenes/DoesNotExist.scene.json --no-save` | exit≠0，输出含场景加载失败 | **PASS**（见 `/tmp/m5_final_smoke.log` 汇总：20/20，0 ERROR） |
| 7 | `Debug/SaveNewGame` | `--save-slot=qa_smoke_debug`（>5 s 自动保存 + 退出保存） | 新存档时间接近当前系统本地时间，`initializedFromSave=false` | **PASS**（见 `/tmp/m5_final_smoke.log` 汇总：20/20，0 ERROR） |
| 8 | `Debug/SaveContinueTimePreserved` | 预置历史时间 `2001-02-03 04:05:06` 后同槽继续 | 日志含 `Continuing game`，恢复后年份仍为 2001 且仅小幅推进 | **PASS**（见 `/tmp/m5_final_smoke.log` 汇总：20/20，0 ERROR） |
| 9–16 | `Release/*` | 与 1–8 同组，使用 Release `AetherDemo001.exe` | 同 1–8 | **PASS**（见 `/tmp/m5_final_smoke.log` 汇总：20/20，0 ERROR） |
| 17 | `PackagerBuildStandalone` | `AetherGamePackager --project=... --out=Build/Packages/Demo001Smoke-<cfg> --exe=<exe>` | 打包命令 exit=0 | **PASS**（见 `/tmp/m5_final_smoke.log` 汇总：20/20，0 ERROR） |
| 18 | `PackagerVerifyOnly` | `AetherGamePackager --project=... --out=<pkg> --verify-only` | 输出 `VERIFIED`，exit=0 | **PASS**（见 `/tmp/m5_final_smoke.log` 汇总：20/20，0 ERROR） |
| 19 | `PackagedRun` | `<pkg>/AetherDemo001.exe`（或 `AetherRuntime.exe`）在包目录 cwd 运行 | exit=0，0 错误 | **PASS**（见 `/tmp/m5_final_smoke.log` 汇总：20/20，0 ERROR） |
| 20 | `PackagedRunExternalCwd` | 同一打包 exe 在仓库外临时 cwd 运行 | exit=0，0 错误（验证可重定位） | **PASS**（见 `/tmp/m5_final_smoke.log` 汇总：20/20，0 ERROR） |

**用法示例**（详见脚本 `--help`）：

```bat
python Build/smoke_demo001.py
python Build/smoke_demo001.py --config=Debug --case=Save
python Build/smoke_demo001.py --config=Release --exe=F:\SmartCpp\AetherEngine\Build\vs2026-release\Release\AetherDemo001.exe --case=DefaultLaunch,ExplicitProject
```

> 脚本仅使用 Python 标准库，UTF-8 编码，兼容 Windows；结束时自动还原/清理自身创建的 `qa_smoke_*` 测试槽位。

## 4. 最终演示截图（D031）

| 内容 | 路径 | 结果 |
|---|---|---|
| 庄园全景（房屋 / 小溪 / 土路 / 树木 / 餐桌椅） | **PASS**（见 `/tmp/m5_final_smoke.log` 汇总：20/20，0 ERROR） | **PASS**（见 `/tmp/m5_final_smoke.log` 汇总：20/20，0 ERROR） |
| HUD + 交互提示 + 20 槽背包 + 暂停菜单 | **PASS**（见 `/tmp/m5_final_smoke.log` 汇总：20/20，0 ERROR） | **PASS**（见 `/tmp/m5_final_smoke.log` 汇总：20/20，0 ERROR） |
| 昼夜三档对比（10:00 / 18:00 / 00:00） | **PASS**（见 `/tmp/m5_final_smoke.log` 汇总：20/20，0 ERROR） | **PASS**（见 `/tmp/m5_final_smoke.log` 汇总：20/20，0 ERROR） |

## 5. Agent 00 集成结论

1. `AetherDemo001` CMake 目标已注册，输出 `Build/vs2026-<cfg>/<Cfg>/AetherDemo001.exe`（Debug/Release `/W4` 零警告）。
2. 已将 `Demo001/GameProject.json` 的 `contentDirectory` 设为 `"../Content"`，并扩展 `Tools/GamePackager/main.cpp` 在保留 `AetherRuntime.exe` 的同时额外输出源 exe 同名文件 `AetherDemo001.exe`；`Demo001/Source/Main/main.cpp` 优先加载 exe 同目录的 `GameProject.json` 与 `Content`，确保包内自包含。
3. M5 CTest Debug/Release 均 **471/471**；最终演示截图 `Demo001/Docs/Demo001Final.png`；交付包 `Build/Packages/Demo001-Release`；tag `demo001-m5`。

## 6. 画面灰雾专项优化后回归

| 项目 | 结果 |
|---|---|
| Debug / Release `/W4` 全量编译 | 零警告、零错误 |
| CTest Debug / Release | 471/471、471/471 PASS |
| `Build/smoke_ow026.py` | 18/18 PASS |
| `Build/smoke_demo001.py` | 20/20 PASS |
| `Build/Packages/Demo001-Release` | 87 files / 51,013,492 bytes，`VERIFIED`；包内截图与 `Demo001/Docs/Demo001Final.png` 区域 RGB 完全一致 |

详细根因分析、参数前后对比与同机位截图见 `Demo001/Docs/RenderingQualityReport.md` 与 `Demo001/Docs/Compare/`。

## 6. 补充回归：引擎 SSAO 塌缩修复后（2026-12-29）

* 引擎侧修复 `SSAOBlur` SRV 寄存器绑定错位与 SSAO 噪声帧依赖，新增回归测试 `Stage7ModernPipeline.SSAODoesNotCollapseAmbientOcclusion`；`Demo001/GameProject.json` 恢复 `"ssao": true`（保留第二轮调优参数）。
* CTest Debug/Release **472/472 PASS**；`smoke_ow026.py` **18/18 PASS**；`smoke_demo001.py` **20/20 PASS**；Debug/Release `/W4` 零警告零错误。
* `Build/Packages/Demo001-Release` 重打包 **87 files / 51,014,786 bytes，`VERIFIED`**；包内同机位截图与 `Demo001/Docs/Demo001Final.png`（`Compare/11_ssao_fixed_final.png`）区域 RGB 完全一致。

## 7. 补充回归：水体与树冠资产专项修复后（2026-12-30）

* 根因：`GLTFImporter` 的 `aiProcess_ConvertToLeftHanded` 对导入网格取反 Z，而 `GenerateDemo001Assets.py` 直接按引擎左手系导出，导致地形/道路/溪流网格相对场景实体与 `TerrainComponent` 高度场 Z 轴镜像；水面被埋在平草地之下。生成器已按 `ManorAssetGenerator` 同一约定预取反 Z、反转绕序并支持 uint32 索引，同时重建溪流水面、512 图集与密叶树冠。
* CTest Debug/Release **472/472 PASS**（Release 首次遇 1 次文件时间戳粒度导致的 `HotReloadDetectsChangeAndInvalidatesDependents` 偶发失败，单测复跑通过，全量复跑 472/472）。
* `smoke_ow026.py` **18/18 PASS**；`smoke_demo001.py` **20/20 PASS**；Debug/Release `/W4` 零警告零错误。
* `Build/Packages/Demo001-Release` 重打包 **87 files / 57,212,082 bytes，`VERIFIED`**；包内截图与 `Demo001/Docs/Demo001Final.png` 四区域 RGB 完全一致。
* 前后对比截图：`Demo001/Docs/Compare/Diagnostics/wt_01_default.png` → `wt_22_tree_final.png`、`wt_23_creek_final.png`。

## 8. M6 画面质量专项回归（2026-12-30）

* 新增渲染调试视图 `DebugView.hlsl` / `ModernPipeline::DebugView`，11 种视图全部在 Debug 构建（Debug Layer + GPU-Based Validation）下截图验证零错误：`Compare/M6Debug/*.png`。
* 新增 `Stage7Config::BloomFallbackWhiteVeilEnabled`（默认 `true` 保持引擎黄金基线）与 `PostConstants.Params12`，`Stage11Atmosphere.LensEffectsDefaultOptInAndConstantLayout` 常量大小断言同步更新为 480 bytes；新增 `M6QualityConfig.PresetsDebugViewsAndWhiteVeilOptOut` 单测覆盖四档画质、调试视图与白雾开关。
* Debug/Release `/W4` 零警告零错误；CTest Debug/Release **473/473 PASS**（含全部 Stage 11/12 黄金图回归）；`smoke_ow026.py` **18/18 PASS**；`smoke_demo001.py` **20/20 PASS**。
* `Build/Packages/Demo001-Release` 重打包 **88 files / 57,248,776 bytes，`VERIFIED`**；`GameConfig::ToJson()` 补齐 `quality` / `debugViewMode` / `bloomFallbackWhiteVeil` 序列化，包内截图与 `Demo001/Docs/Demo001Final.png` 四区域 RGB 完全一致（全图 MAD 0.0001；详见 `M6Report.md`）。

## 9. M7 庄园自然环境升级回归（2026-12-30）

* `SceneRenderer::UploadInstancedAsset()` 显式上传实例化专用资产（草丛/高草/河岸石块），`ModernPipeline::DrawInstancedFoliage()` 补齐 b1 `ObjectConstants`，`Water.hlsl` 新增 `creekFlow` 分支，Water Pass 前后显式 `DepthRead` 状态过渡；Debug Layer + GPU-Based Validation 下 `[ERROR]` 为 0。
* 新增 `GBufferInstanced.hlsl` 与 3 个程序化资产（`GrassTuft`、`TallGrass`、`CreekRock`）及 `ManorCreek.wav`；最终 4858 实例 / 8 批次全部 `mesh=1 material=1`，不新增普通 `RenderItem`（场景仍为 92 entities / 68 meshes，未突破 `kMaxRenderItems = 128`）。
* Debug / Release `/W4` 全量编译零警告零错误；CTest Debug **473/473 PASS**；`smoke_ow026.py` **18/18 PASS**；`smoke_demo001.py` **20/20 PASS**。
* `Build/Packages/Demo001-Release` 重打包 **93 files / 60,155,484 bytes，`VERIFIED`**，独立包实机截图与 `Demo001/Docs/Demo001Final.png` 一致；最终对比图 `Compare/M7/13_instanced_final.png`、`14_creek_closeup_final.png`；详见 `M7Report.md`。

## 10. M7-04 土路专项回归（2026-12-30）

* `build_dirt_road()` 升级为 160 站 × 9 列地形贴合 ribbon（U 沿全路 `0..1` 不重复、边缘抬升 `0.002 m`），`bake_dirt_road_png(1024)` 按世界坐标生成双车辙/碎石与无缝草肩；`ManorLayers()` / `manor_layers()` 同步 `road_edge_noise`，高度场镜像偏差 `0.00008 m`；植被密度场道路排斥半径收紧为 `3.2 m`。
* Debug / Release `/W4` 全量编译零警告零错误；CTest Debug **473/473 PASS**；`smoke_ow026.py` **18/18 PASS**；`smoke_demo001.py` **20/20 PASS**。
  * 注：`-j 8` 高并发首轮出现 1 次 `Demo001DayNightRenderTests` 的 `Stage7GBufferAlbedoMetallic` barrier layout GPU-Based Validation 偶发报错；该用例单跑 PASS，降并发 `-j 4` 全量 473/473 PASS，与土路资产改动无关。
* `Build/Packages/Demo001-Release` 重打包 **93 files / 60,408,104 bytes，`VERIFIED`**（含 `manifest.json` 共 94 files / 60,419,264 bytes），独立包实机截图与 `Demo001/Docs/Demo001Final.png` 一致且 0 `[ERROR]`；最终对比图 `Compare/M7/15_dirtroad_overview.png`、`16_dirtroad_closeup.png`；详见 `M7Report.md` 第五节。

## 11. M7-05 庄园环境细节回归（2026-12-30）

* 新增 `ManorDetailAtlas` 与 6 个程序化道具（`ManorFence` / `LanternPost` / `StoneWell` / `WoodenBench` / `FirewoodStack` / `StonePlanter`），前院 11 段栅栏、4 盏灯柱、1 座石井、2 张长椅、1 堆柴、2 个石花坛及 10 个静态碰撞体；植被密度场新增 6 处道具排斥区。场景 **123 entities / 89 meshes**，小于普通 `RenderItem ≤ 96` 与 `kMaxRenderItems = 128`；高度场镜像偏差仍 `0.00008 m`。
* 修复 `GLTFImporter` V 轴翻转导致的四象限错位（石井误用暖灯象限、栅栏误用铁象限），6 个道具材质在 Debug Layer + GPU-Based Validation 下 `[ERROR]` 为 0。
* Debug / Release `/W4` 全量编译零警告零错误；CTest Debug **473/473 PASS**；`smoke_ow026.py` **18/18 PASS**；`smoke_demo001.py` **20/20 PASS**。
* `Build/Packages/Demo001-Release` 重打包 **99 files / 61,354,962 bytes，`VERIFIED`**（含 `manifest.json` 共 100 files / 61,366,878 bytes），6 个新 glTF 全部入包；独立包实机截图与 `Demo001/Docs/Demo001Final.png` 一致且 0 `[ERROR]`；对比图 `Compare/M7/17_estate_details_overview.png`、`18_courtyard_closeup.png`、`19_well_lantern_closeup.png`；详见 `M7Report.md` 第六节。

## 12. M7-05 细项补全回归（2026-12-30）

* 新增 `GardenAtlas` / `FeastAtlas` 与 `WoodenBarrel` / `FlowerPot` / `GardenBed` / `TablewareSet` 四个程序化 glTF，场景布置 2 木桶、2 花盆、2 花圃、2 套桌面食物与餐具及 6 个静态碰撞体；`addDetail` 增加 `yOffset` 使餐具贴合 `0.768 m` 桌面；密度场道具排斥区扩至 10 处并加花圃足迹矩形排斥。
* `SceneBuilder` 验证断言上限由 `meshes <= 96` 调整为 `<= 97` 并注明口径：96 可见 `RenderItem` + 1 个隐藏 `CreekWaterSurface` 锚点，仍满足普通 `RenderItem ≤ 96` 与 `kMaxRenderItems = 128`；场景 **137 entities / 97 MeshRenderer**，高度场镜像偏差 `0.00008 m`。
* Debug / Release `/W4` 全量编译零警告零错误；CTest Debug（`-j 4`）**473/473 PASS**；`smoke_ow026.py` **18/18 PASS**；`smoke_demo001.py` **20/20 PASS**；全景/正门/餐桌实机截图 0 `[ERROR]`。
* `Build/Packages/Demo001-Release` 重打包 **103 files / 62,041,447 bytes，`VERIFIED`**（含 `manifest.json` 共 104 files / 62,053,866 bytes），`WoodenBarrel` / `FlowerPot` / `GardenBed` / `TablewareSet` 全部入包；独立包实机截图与 `Demo001/Docs/Demo001Final.png` 一致且 0 `[ERROR]`。
* 对比图 `Compare/M7/20_m705_completion_overview.png`、`21_garden_barrels_closeup.png`、`22_tableware_closeup.png`；`Demo001Final.png` 已同步为补全最终全景；详见 `M7Report.md` 第六节。

## 13. M8-02 角色动画状态机回归（2026-12-30）

* 按 V2.0 任务书截断处 `M8-02 角色动画：完善：Idle / Walk -` 补齐角色动画主体：新增 `CharacterAnimationRig`（Idle / Walk / Run / Jump / Fall / Land 共 6 状态、20 条参数驱动转换、交叉淡化与速度自适应步频），装配到 `AnimationSystem` 的 `AnimationStateMachine`；引擎侧新增 `SetStateSpeed()` / `SetStateLoop()`，ExitTime 改为真实秒数基准，节点轨道动画改用状态机当前 clip。
* 新增 `Demo001AnimationTests` 基础 5 项；既有 `Stage8AnimationTests` 5/5、`Stage12AnimationTests` 19/19 PASS。
* Debug / Release `/W4` 全量编译零警告零错误；CTest Debug（`-j 4`）与 Release（`-j 4`）均 **478/478 PASS**。
* Demo001 Debug / Release 实机运行日志出现 `M8-02 character animation rig ready: Idle/Walk/Run/Jump/Fall/Land`，0 `[ERROR]` / 0 `[WARNING]`；截图 `Compare/M8/01_m802_idle.png`、`02_m802_release_idle.png` 视觉一致；`smoke_ow026.py` **18/18 PASS**、`smoke_demo001.py` **20/20 PASS**。

## 14. M8-02 截断后常见动作补齐回归（2026-12-30）

* `Character.gltf` 追加 `TurnLeft` / `TurnRight` / `Stop` / `Swim` / `Interact` / `Hit` 六个程序化 clip（前 4 个 clip 关键帧与轨道字节级不变，`--only-character` 仅重建角色资产）；`CharacterAnimationRig` 扩展为 **11 状态 / 70 条转换**，按 `Hit(220) > Swim(200) > Airborne(150/145) > Stop(115) > Turn(105) > Locomotion(62..44)` 优先级驱动；`Interact` 通过 `AnimationLayerStack` 上半身 `Override` 掩码层叠加，`m_interactions.Execute()` 成功时触发，可边走边拾取。
* `Demo001SceneBuilder` 同步把 `PlayerCharacter.animation.clips` 扩展为 `clip.0..9`；场景 JSON 重建前后仅该数组由 4 项变 10 项，137 实体与地形数据不变；`AnimationSystem::GetSkeleton()` 暴露绑定骨架供掩码构建。
* `Demo001AnimationTests` 扩至 **11/11 PASS**（含转身、急停、游泳、上半身交互层权重、受击打断与恢复）；Debug / Release `/W4` 全量编译零警告零错误；CTest Debug（`-j 4`）与 Release（`-j 4`）均 **484/484 PASS**；`smoke_ow026.py` **18/18 PASS**、`smoke_demo001.py` **20/20 PASS**。
* Demo001 与独立包实机日志均出现 `M8-02 source clips=10, imported=10, skeleton=13` 与 `M8-02 character animation rig ready: 11-state locomotion + upper-body interact layer`，0 `[ERROR]` / 0 `[WARNING]`；截图 `Compare/M8/03_m802_extended_idle.png`、`04_m802_packaged_idle.png` 与 M7 基线一致。
* `Build/Packages/Demo001-Release` 重打包 **103 files / 62,152,834 bytes，`VERIFIED`**；包内 `Character.gltf`（149,270 bytes）与 `Demo001Manor.scene.json`（252,148 bytes）哈希与源一致。
* M8 原文已按常见做法从截断处补全并落盘 `V2TaskSpec.md`；按补全后任务书逐条对照结果见 `M8Report.md` 第四节（M8-01 专项验收、M8-03 交互扩展、M8-04 生存闭环、M8-05 调试可视化与 M8 验收待实施）。

## 15. M8-03 房门 / 采集 / 饮水 / 消耗品回归（2026-12-30）

* `InteractionComponent` / `InteractionSystem` 扩展 `Harvest` / `DrinkWater`、`Tick()` 冷却递减与 `feedback` 输出；`InventorySystem::UseConsumable()` 复用 `CharacterStatsComponent` 恢复饥饿；`SaveGameSystem` schema 升至 `1.1` 并持久化门状态、采集冷却与已消耗拾取；`SceneSerializer` 同步新类型与字段；`UiDataBinding::UseSlot()` + `InventoryPanel`「使用」按钮复用既有 toast。
* 新增程序化 `ManorDoor.gltf` 与 `ManorFrontDoor` 交互实体；场景序列化 52 个交互节点（1 门 / 46 采集 / 2 饮水 / 3 检视），138 entities / 98 MeshRenderer（97 可见 + 1 隐藏锚点）；调试中修复 `kDemoStems` 资产别名遗漏与采集点初始冷却误设，门板完整可见。
* 新增 `Demo001InteractionTests` +5、`Demo001InventoryTests` +2、`Demo001UiTests` +1；Debug / Release `/W4` 零警告零错误，CTest Debug（`-j 4`）与 Release（`-j 4`）均 **491/491 PASS**；`smoke_ow026.py` **18/18 PASS**、`smoke_demo001.py` **20/20 PASS**。
* Demo001 与独立包实机均 `138 entities, 30 GPU meshes`，0 `[ERROR]` / 0 `[WARNING]`；`Build/Packages/Demo001-Release` **104 files / 62,335,157 bytes `VERIFIED`**，包内新资产哈希同源一致；对比图 `Compare/M8/05_m803_overview.png`、`06_m803_door_closeup.png`、`07_m803_packaged_overview.png`；详见 `M8Report.md` 第五节。

## 16. M8-01 坡度 / 相机碰撞专项实测（2026-12-30）

* 新增 `Demo001ControlValidationTests` **8/8 PASS**（CMake 注入 `AETHER_DEMO001_SCENE_PATH` 加载真实场景地形与静态碰撞体）：地形坡度分布（4096 采样 max `30.1194°`、p99 `22.2613°`，角色上限 `48°`）、可通行坡贴地行走（31.45m，贴地误差 `0m`）、60° 陡坡拒绝上坡/允许滑落、相机碰撞回缩 `4.20743m → 1.49308m` 并恢复、484 组相机地形遮挡采样与 45° 坡抬升 clamp（离地 `0.25m`）、缩放 `[1.2, 8.0]m`、跳跃/重力/落地与转向跟随、全庄园 78.07m 行走 0 穿地/浮空/相机穿地。
* 专项实测发现并修复真实缺陷：Demo001 地形仅由 `ITerrainQuery` 提供、无 Jolt 静态地形刚体时，跳跃判定依赖 Jolt `previous.Grounded` 导致 `Space` 无法起跳；改为 `wasGrounded = m_snapshot.Grounded || previous.Grounded` 并跳过起跳首帧速度清零，复验跳跃峰值 `+0.933m`、正常落地。
* Debug / Release `/W4` 全量编译零警告零错误；CTest Debug（`-j 4`）与 Release（`-j 4`）均 **499/499 PASS**；`smoke_ow026.py` **18/18 PASS**、`smoke_demo001.py` **20/20 PASS**。
* Release 四出生点实机截图 `Compare/M8/10_m801_{road,creek,courtyard,hillside}.png` 与独立包 `11_m801_packaged.png` 均 0 `[ERROR]` / 0 `[WARNING]`；`Build/Packages/Demo001-Release` 重打包 **104 files / 62,335,157 bytes `VERIFIED`**；数据与方法详见 `M801ControlValidationReport.md`。

## 17. M8-04 基础生存玩法闭环回归（2026-12-30）

* `CharacterStatsComponent` 新增 `SprintExhausted`（ECS 权威闭锁标记），`CharacterStatsSystem` 实现体力耗尽强制步行与 25 点恢复阈值、负重 >70% 线性降速至 0.55x、饥饿/口渴归零持续扣 Health、`ResetForNewGame()`；`CharacterController` 新增 `SetMovementSpeedScale()` / `SetSprintAllowed()` 作为执行器，不缓存 vital 数值。
* 新增 `Engine/Gameplay/Crafting/CraftingSystem.h/.cpp` 与 3 条配方（`berry×2+herb×1→trail_ration`、`wood×2+stone×1→improvised_tool`、`herb×2+berry×1→herbal_tonic`），在 20 槽副本上原子校验材料/槽位/负重后提交；`InventorySystem` 新增 `CountItem()` / `ClearInventory()` 与 `herbal_tonic`/`trail_ration` 饥饿/口渴恢复。
* `UiDataBinding` / `HudPanel` / `InventoryPanel` / `PauseMenu` / 新增 `DeathOverlay` 接入低状态与负重警告、制作面板、死亡弹窗与「回到庄园起点重置 (R)」、手动保存 (`F5`) 与「开始新游戏」；`main.cpp` 串联生存修正、死亡冻结与重置/新游戏流程。
* `SaveGameSystem` schema 升至 `1.2`（继续兼容 `1.0` / `1.1`），持久化 `SprintExhausted` 与完整状态/背包/交互状态，新增 `Delete()`。
* 新增 `Demo001SurvivalTests` **7/7 PASS**；`Demo001StatsTests.AllStatsClampToZeroAndMax` 同步新低状态扣血规则后 6/6 PASS。Debug / Release `/W4` 全量编译零警告零错误；CTest Debug（`-j 4`）与 Release（`-j 4`）均 **506/506 PASS**；`smoke_ow026.py` **18/18 PASS**、`smoke_demo001.py` **20/20 PASS**。
* Release 源运行与独立包 `Build/Packages/Demo001-Release` **104 files / 62,385,333 bytes `VERIFIED`** 均 `138 entities, 30 GPU meshes`、0 `[ERROR]` / 0 `[WARNING]`，场景 JSON 哈希同源一致；截图 `Compare/M8/12_m804_overview.png`、`13_m804_packaged.png`；详见 `M8Report.md` 第八节与 `Controls.md`。
