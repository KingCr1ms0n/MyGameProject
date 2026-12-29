# Demo001 M1 + M2 阶段报告（Agent 00）

> 阶段：M1 第三人称角色控制 ∥ M2 庄园环境搭建｜状态：**完成，等待项目负责人批准进入 M3**
> 并行执行：Agent 01（M1）与 Agent 02（M2）文件所有权完全隔离；`CMakeLists.txt` 由 Agent 00 统一合并，全部编译与验收由 Agent 00 收口。

## 1. M1 交付（Agent 01，Task D006–D008）

- `Engine/Gameplay/Character/CharacterController.{h,cpp}`：新增 `SetCameraDistance(float)`（钳制 `[1.2, 8.0]`）与 `GetCameraDistance()`，`Initialize` 同步配置值，`UpdateCamera` 消费新距离；既有签名与行为零改动。
- `Engine/Gameplay/Character/CharacterTypes.h`：`CharacterInput` 增 `WheelDelta = 0.0f`。
- `Engine/Gameplay/Character/CharacterInputMapper.cpp`：`BuildCharacterInput` 采集 `WindowsInput::GetMouseWheelDelta()` 填入 `WheelDelta`。
- `Demo001/Source/Game/Demo001Config.{h,cpp}`：出生点、相机距离范围与滚轮步长、`--spawn=x,y,z` / `--character` / `--scene=` / `--save-slot=` 命令行解析。
- `Demo001/Tests/Demo001CharacterTests.cpp`：4 项 GTest（钳制与下次 `UpdateCamera` 生效、滚轮采集与 look 不回归、配置默认值、命令行解析）。

**M1 验收**：Debug/Release `/W4` 零警告零错误；Debug CTest **424/424**（原 420 + 4 新）、Release CTest **424/424**；既有 `Character|Stage8` 33/33 PASS；18 机位基准图 Debug/Release 均 **18/18 PASS**。

## 2. M2 交付（Agent 02，Task D009–D014）

- `Tools/GenerateDemo001Assets.py`：纯 Python 标准库、固定种子 `20261229`，程序化生成 26 个合法自研资产（3.54 MB），含 11 个 glTF 2.0（`Character.gltf` 13 骨骼 + Idle/Walk/Run/Jump 四 clip、`Tree_Oak`/`Tree_Pine`、`Shrub_Round`、`Flower_Cluster`、`DiningTable`/`DiningChair`/`DiningSet`、`CreekSurface`、`Terrain_150m`、`DirtRoad`）与 15 张 PNG（地表/水面/8 图标），逐项核对 `GLTFImporter` 可导入。
- `Tools/Demo001SceneBuilder/main.cpp` 与 `Content/Demo001/Scenes/Demo001Manor.scene.json`：经真实 `SceneSerializer` 生成 150m×150m 场景，91 实体、68 个 MeshRenderer（低于 128 上限）、1 个 129² 量化高度场 + 4 层 splat 地形、8 土路控制点、小溪水面、16 树 / 12 灌木 / 24 花草、户外餐桌椅、出生点 `(6,0.399,18)` 面向房屋、10:00 太阳与 6 个静态碰撞体；`--verify` 往返 PASS。
- `Demo001/Docs/AssetLicenses.md`：26 个新增资产逐项登记完整 8 字段，全部 Project-Original (MIT)，零第三方来源、零占位资源。
- 首轮画面验收发现现有 Runtime 不渲染 `TerrainComponent`/`RoadSystem`/`WaterSystem`，Agent 02 补齐了 `Terrain_150m`/`DirtRoad`/`CreekSurface`/`OutdoorDiningSet` 等可直接由 `MeshRendererComponent` 渲染的静态网格；再次截图确认房屋、地形、土路、树木、户外餐桌椅、角色均可见，Runtime 冒烟 exit=0、0 ERROR。

**M2 验收**：`AetherDemo001SceneBuilder.exe --verify` PASS（`entities=91 meshes=68 roundTripEntities=91`）；Debug/Release 场景冒烟全 PASS；18 基准图零回归；资产许可证 26/26 合规。

## 3. 已知遗留（移交 M5，不阻塞 M3）

1. 当前 Runtime 使用旧 `GameProject.json` 的雾/曝光配置，画面偏灰白雾化；M5 Agent 07 须在 `Demo001/GameProject.json` 与 `DayNightController` 中配置清晰白天氛围（10:00 太阳基准 `{0.5000,0.6634,-0.5567}`）。
2. `roads`/`waters`/`environment` 为场景顶层纯数据节点，Editor 另存会丢弃；M3 由 Agent 00 扩展 `SceneSerializer` 时一并处理。
3. `GLTFImporter` 忽略 `COLOR_0`，4 层 splat 混合已同时烘焙到内嵌 `baseColorTexture`；若 M5 发现 Z 向镜像再翻转贴图 V。
4. `SceneRenderer` 单帧 68 项渲染，为 M5 接入植被/水体/道路 World 系统留有余量（上限 128）。

## 4. 等待批准

按任务书 §13，M1+M2 到此暂停。请确认是否批准启动 **M3（Agent 03 背包与角色状态 ∥ Agent 04 交互系统）**，以及是否同意 Agent 00 在 M3 起始阶段扩展 `SceneSerializer.cpp` 的 4 个可选 JSON 节点。
