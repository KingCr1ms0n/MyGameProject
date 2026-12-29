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

- 角色模型与 Idle/Walk/Run/Jump 动画：`Content/Demo001/Models/Character*.gltf`
- 树木、灌木、花草：`Content/Demo001/Models/Tree_*.gltf`、`Shrub_*.gltf`、`Flower_*.gltf`
- 户外餐桌与椅子：`Content/Demo001/Models/DiningSet.gltf`
- 小溪水面、土路材质与图标贴图：`Content/Demo001/Textures/**`
- UI 图标：`Content/Demo001/Textures/Icons/**`
- CJK 字体（如使用系统 `msyh.ttc`，须注明「仅运行时读取系统字体，不随包分发」的系统字体许可限制；若需随包分发，应改用 SIL OFL 字体并登记）

> 合规红线：任何新增资产若无法填齐 8 项信息，M2 不得合并；占位几何体须在清单中明确标注「Placeholder」且不得标为最终高质量资源。
