# Demo001 资产来源与许可证清单（M0 初始版）

> 依据任务书 §8：每个资产必须记录 8 项信息；禁止使用许可证不明的资源；禁止将占位资源标记为最终高质量资源。
> 本清单由 Agent 00 建立模板并登记可复用的现有程序化资产；M2 阶段由 Agent 02 追加新增资产条目并逐项校验。

## 1. 资产登记字段定义

| 字段 | 含义 |
|---|---|
| 资产名称 | 相对 `Content/` 的路径与显示名 |
| 资源来源 | 本地程序化生成 / 第三方下载（须附确切来源） |
| 作者 | 生成工具或原作者 |
| 许可证 | 明确许可证名称（自研项目资产标注 Project-Original / MIT） |
| 下载地址 | 程序化资产填「不适用（本地生成）」；第三方填原始 URL |
| 使用限制 | 例如「仅限本项目」「须保留署名」 |
| 是否允许商用 | 是 / 否 |
| 是否允许修改 | 是 / 否 |

## 2. 可复用的现有程序化资产（已核实，零外部来源）

现有 `Content/` 下全部模型、贴图、音频均由仓库内工具本地程序化生成，无第三方模型/贴图来源：

| 资产名称 | 资源来源 | 作者 | 许可证 | 下载地址 | 使用限制 | 允许商用 | 允许修改 |
|---|---|---|---|---|---|---|---|
| `Models/ManorEstate.gltf` / `.glb` | 本地程序化生成（`Tools/ManorAssetGenerator/main.cpp` + `Engine/Renderer/Geometry/ManorGeometry.h`） | AetherEngine 项目 | Project-Original（MIT） | 不适用（本地生成） | 无 | 是 | 是 |
| `Models/AnimatedBanner.gltf` | 本地程序化生成（`Tools/GenerateAnimatedBanner.py`） | AetherEngine 项目 | Project-Original（MIT） | 不适用（本地生成） | 无 | 是 | 是 |
| `Models/Stage6Pyramid.gltf` | 本地程序化生成 | AetherEngine 项目 | Project-Original（MIT） | 不适用（本地生成） | 无 | 是 | 是 |
| `Textures/Manor*.png`（13 张） | 本地程序化生成（`Tools/GenerateManorTextures.py`） | AetherEngine 项目 | Project-Original（MIT） | 不适用（本地生成） | 无 | 是 | 是 |
| `Textures/RidgedNormal.png` | 本地程序化生成（`Tools/GenerateManorTextures.py`） | AetherEngine 项目 | Project-Original（MIT） | 不适用（本地生成） | 无 | 是 | 是 |
| `Audio/ManorWind.wav`、`ManorFountain.wav`、`ManorBirds.wav`、`ManorBell.wav` | 本地程序化生成（`Tools/GenerateManorAudio.py`） | AetherEngine 项目 | Project-Original（MIT） | 不适用（本地生成） | 无 | 是 | 是 |

## 3. 第三方引擎库许可证（仅记录，不作为 Demo 美术资产）

| 库 | 版本 | 许可证 | 用途 |
|---|---|---|---|
| Assimp | 5.4.3 | BSD-3-Clause | glTF 导入 |
| DirectXTex | sept2023 | MIT | PNG/WIC 编解码 |
| GoogleTest | 1.17.0 | BSD-3-Clause | 单元测试 |
| miniaudio | — | Public Domain / MIT-0 | 音频播放 |
| Jolt Physics | 5.3.0 | MIT | 物理与角色胶囊 |
| Dear ImGui | 1.92.2b | MIT | Editor / Demo UI |
| Lua | 5.4.7 | MIT | 脚本运行时 |
| RecastNavigation / Detour | 1.6.0 | Zlib | 导航网格 |
| DXC | — | MIT | 运行时着色器编译 |

## 4. M2 待登记资产（Agent 02 填充，未登记不得入场景）

全部新增模型与贴图由 `Tools/GenerateDemo001Assets.py`（纯 Python 标准库、固定种子 `20261229`）本地程序化生成；glTF 内嵌 PNG 图集，贴图与图标为独立 PNG，无第三方下载来源、无占位资源。场景文件 `Content/Demo001/Scenes/Demo001Manor.scene.json` 由 `Tools/Demo001SceneBuilder/main.cpp` 经 `SceneSerializer` 生成，仅含 ECS 数据，不引入外部资产。

| 资产名称 | 资源来源 | 作者 | 许可证 | 下载地址 | 使用限制 | 允许商用 | 允许修改 |
|---|---|---|---|---|---|---|---|
| `Demo001/Models/Character.gltf`（13 骨骼 + Idle/Walk/Run/Jump） | 本地程序化生成 | AetherEngine 项目 / Tools/GenerateDemo001Assets.py | Project-Original (MIT) | 不适用（本地生成） | 无 | 是 | 是 |
| `Demo001/Models/Tree_Oak.gltf` | 本地程序化生成 | AetherEngine 项目 / Tools/GenerateDemo001Assets.py | Project-Original (MIT) | 不适用（本地生成） | 无 | 是 | 是 |
| `Demo001/Models/Tree_Pine.gltf` | 本地程序化生成 | AetherEngine 项目 / Tools/GenerateDemo001Assets.py | Project-Original (MIT) | 不适用（本地生成） | 无 | 是 | 是 |
| `Demo001/Models/Shrub_Round.gltf` | 本地程序化生成 | AetherEngine 项目 / Tools/GenerateDemo001Assets.py | Project-Original (MIT) | 不适用（本地生成） | 无 | 是 | 是 |
| `Demo001/Models/Flower_Cluster.gltf` | 本地程序化生成 | AetherEngine 项目 / Tools/GenerateDemo001Assets.py | Project-Original (MIT) | 不适用（本地生成） | 无 | 是 | 是 |
| `Demo001/Models/DiningTable.gltf` | 本地程序化生成 | AetherEngine 项目 / Tools/GenerateDemo001Assets.py | Project-Original (MIT) | 不适用（本地生成） | 无 | 是 | 是 |
| `Demo001/Models/DiningChair.gltf` | 本地程序化生成 | AetherEngine 项目 / Tools/GenerateDemo001Assets.py | Project-Original (MIT) | 不适用（本地生成） | 无 | 是 | 是 |
| `Demo001/Models/DiningSet.gltf` | 本地程序化生成 | AetherEngine 项目 / Tools/GenerateDemo001Assets.py | Project-Original (MIT) | 不适用（本地生成） | 无 | 是 | 是 |
| `Demo001/Models/CreekSurface.gltf` | 本地程序化生成 | AetherEngine 项目 / Tools/GenerateDemo001Assets.py | Project-Original (MIT) | 不适用（本地生成） | 无 | 是 | 是 |
| `Demo001/Models/Terrain_150m.gltf` | 本地程序化生成 | AetherEngine 项目 / Tools/GenerateDemo001Assets.py | Project-Original (MIT) | 不适用（本地生成） | 无 | 是 | 是 |
| `Demo001/Models/DirtRoad.gltf` | 本地程序化生成 | AetherEngine 项目 / Tools/GenerateDemo001Assets.py | Project-Original (MIT) | 不适用（本地生成） | 无 | 是 | 是 |
| `Demo001/Textures/DirtRoad_BaseColor.png` | 本地程序化生成 | AetherEngine 项目 / Tools/GenerateDemo001Assets.py | Project-Original (MIT) | 不适用（本地生成） | 无 | 是 | 是 |
| `Demo001/Textures/CreekBank_BaseColor.png` | 本地程序化生成 | AetherEngine 项目 / Tools/GenerateDemo001Assets.py | Project-Original (MIT) | 不适用（本地生成） | 无 | 是 | 是 |
| `Demo001/Textures/MeadowGrass_BaseColor.png` | 本地程序化生成 | AetherEngine 项目 / Tools/GenerateDemo001Assets.py | Project-Original (MIT) | 不适用（本地生成） | 无 | 是 | 是 |
| `Demo001/Textures/ForestFloor_BaseColor.png` | 本地程序化生成 | AetherEngine 项目 / Tools/GenerateDemo001Assets.py | Project-Original (MIT) | 不适用（本地生成） | 无 | 是 | 是 |
| `Demo001/Textures/WaterSurface_BaseColor.png` | 本地程序化生成 | AetherEngine 项目 / Tools/GenerateDemo001Assets.py | Project-Original (MIT) | 不适用（本地生成） | 无 | 是 | 是 |
| `Demo001/Textures/Terrain_150m_BaseColor.png` | 本地程序化生成 | AetherEngine 项目 / Tools/GenerateDemo001Assets.py | Project-Original (MIT) | 不适用（本地生成） | 无 | 是 | 是 |
| `Demo001/Textures/DirtRoadRibbon_BaseColor.png` | 本地程序化生成 | AetherEngine 项目 / Tools/GenerateDemo001Assets.py | Project-Original (MIT) | 不适用（本地生成） | 无 | 是 | 是 |
| `Demo001/Textures/Icon_Apple.png` | 本地程序化生成 | AetherEngine 项目 / Tools/GenerateDemo001Assets.py | Project-Original (MIT) | 不适用（本地生成） | 无 | 是 | 是 |
| `Demo001/Textures/Icon_Bread.png` | 本地程序化生成 | AetherEngine 项目 / Tools/GenerateDemo001Assets.py | Project-Original (MIT) | 不适用（本地生成） | 无 | 是 | 是 |
| `Demo001/Textures/Icon_Key.png` | 本地程序化生成 | AetherEngine 项目 / Tools/GenerateDemo001Assets.py | Project-Original (MIT) | 不适用（本地生成） | 无 | 是 | 是 |
| `Demo001/Textures/Icon_Herb.png` | 本地程序化生成 | AetherEngine 项目 / Tools/GenerateDemo001Assets.py | Project-Original (MIT) | 不适用（本地生成） | 无 | 是 | 是 |
| `Demo001/Textures/Icon_Berry.png` | 本地程序化生成 | AetherEngine 项目 / Tools/GenerateDemo001Assets.py | Project-Original (MIT) | 不适用（本地生成） | 无 | 是 | 是 |
| `Demo001/Textures/Icon_Stone.png` | 本地程序化生成 | AetherEngine 项目 / Tools/GenerateDemo001Assets.py | Project-Original (MIT) | 不适用（本地生成） | 无 | 是 | 是 |
| `Demo001/Textures/Icon_Wood.png` | 本地程序化生成 | AetherEngine 项目 / Tools/GenerateDemo001Assets.py | Project-Original (MIT) | 不适用（本地生成） | 无 | 是 | 是 |
| `Demo001/Textures/Icon_Default.png` | 本地程序化生成 | AetherEngine 项目 / Tools/GenerateDemo001Assets.py | Project-Original (MIT) | 不适用（本地生成） | 无 | 是 | 是 |
| `Demo001/Models/{ManorFence,LanternPost,StoneWell,WoodenBench,FirewoodStack,StonePlanter}.gltf` | 本地程序化生成（`Tools/GenerateDemo001Assets.py`，M7-05） | AetherEngine 项目 / Tools/GenerateDemo001Assets.py | Project-Original (MIT) | 不适用（本地生成） | 无 | 是 | 是 |
| `Demo001/Textures/ManorDetailAtlas`（内嵌于上述 6 个 glTF 的 baseColorTexture） | 本地程序化生成（`tex_manor_detail_atlas`，M7-05） | AetherEngine 项目 / Tools/GenerateDemo001Assets.py | Project-Original (MIT) | 不适用（本地生成） | 无 | 是 | 是 |
| `Demo001/Models/WoodenBarrel.gltf` | 本地程序化生成（`build_wooden_barrel`，M7-05 补全） | AetherEngine 项目 / Tools/GenerateDemo001Assets.py | Project-Original (MIT) | 不适用（本地生成） | 无 | 是 | 是 |
| `Demo001/Models/{FlowerPot,GardenBed}.gltf` | 本地程序化生成（`build_flower_pot` / `build_garden_bed`，M7-05 补全） | AetherEngine 项目 / Tools/GenerateDemo001Assets.py | Project-Original (MIT) | 不适用（本地生成） | 无 | 是 | 是 |
| `Demo001/Models/TablewareSet.gltf` | 本地程序化生成（`build_tableware_set`，M7-05 补全） | AetherEngine 项目 / Tools/GenerateDemo001Assets.py | Project-Original (MIT) | 不适用（本地生成） | 无 | 是 | 是 |
| `Demo001/Textures/GardenAtlas`（内嵌于 FlowerPot / GardenBed 的 baseColorTexture） | 本地程序化生成（`tex_garden_atlas`，M7-05 补全） | AetherEngine 项目 / Tools/GenerateDemo001Assets.py | Project-Original (MIT) | 不适用（本地生成） | 无 | 是 | 是 |
| `Demo001/Textures/FeastAtlas`（内嵌于 TablewareSet 的 baseColorTexture） | 本地程序化生成（`tex_feast_atlas`，M7-05 补全） | AetherEngine 项目 / Tools/GenerateDemo001Assets.py | Project-Original (MIT) | 不适用（本地生成） | 无 | 是 | 是 |
| `Demo001/Models/ManorDoor.gltf` | 本地程序化生成（`build_manor_door`，M8-03 可开关正门，铰链位于局部 x=0） | AetherEngine 项目 / Tools/GenerateDemo001Assets.py | Project-Original (MIT) | 不适用（本地生成） | 无 | 是 | 是 |

> CJK 字体由 Agent 06 按其文件所有权单独登记；若仅运行时读取系统字体且不随包分发，须注明系统字体许可限制。

> 合规红线：任何新增资产若无法填齐 8 项信息，M2 不得合并；占位几何体须在清单中明确标注「Placeholder」且不得标为最终高质量资源。
