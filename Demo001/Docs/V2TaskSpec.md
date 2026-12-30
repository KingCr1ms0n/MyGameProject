# AetherEngine Demo001 — 第二阶段质量提升与游戏体验完善任务书

版本：V2.0

项目：AetherEngine Demo001 — Countryside Manor

目标：将当前可运行的第三人称庄园演示，提升为具有较好视觉表现、完整场景环境和基础生存玩法的 3D 游戏 Demo。

> **文档完整性说明**
> - 第一节至「M8-02 角色动画：完善：Idle / Walk -」为项目负责人于 2026-12-29 送达的 **V2.0 原文**（逐字保留，未改动）。
> - 自「M8-02（补全续写）」起至文末为 **按常见做法补齐的 M8 原文**，依据 V2.0 总目标（「基础生存玩法」）、项目现状中已列出的模块（Inventory / Character Stats / Interaction / Game Time / Save Game）以及总体开发原则（复用已有系统、不重复开发）续写，用于补齐原文截断处并作为后续实现与逐条对照的依据。补全部分与原文以分隔线明确区分。

## 一、项目现状

当前工程已经包含：

- C++20 / DirectX 12 / RHI
- PBR / HDR / IBL
- Deferred Rendering / Render Graph
- Tone Mapping / Color Grading
- TAA / Bloom / GTAO
- CSM / PCSS / 阴影系统
- 大气散射 / 体积雾
- 骨骼动画
- Jolt Physics
- Audio System
- Lua Runtime
- World Partition
- Terrain / Vegetation / Water / Road
- Character Controller
- Inventory / Character Stats / Interaction
- Game Time / Save Game
- Demo001 独立 Runtime 和 UI

注意：

以上是已有源码中找到对应模块或功能接入的情况，不代表所有模块均已完成游戏级质量验收。

本阶段必须优先复用已有引擎模块，不允许为了实现相同功能重新开发第二套系统。

## 二、总体开发原则

1. 不允许大规模重构现有 Renderer。
2. 不允许重复开发已有的 CharacterController、Inventory、Physics、GameTime 等系统。
3. 不允许只修改 UI 或材质颜色来掩盖底层问题。
4. 所有修改必须有明确的任务编号。
5. 每个阶段必须提供可运行版本。
6. 每个阶段必须提供修改前后截图。
7. 所有修改必须通过 Debug 构建和相关自动化测试。
8. 保持 Demo001 独立 Runtime 正常运行。
9. 保持现有引擎测试通过。
10. 新功能必须考虑保存、加载和资源释放。

---

# 阶段 M6：画面质量专项优化

优先级：P0

负责人：Agent 00、Agent 03（Renderer / Shader）、Agent 08（QA）

### M6-01：建立渲染调试模式

要求支持：

- 正常渲染
- Albedo
- World Normal
- Roughness
- Metallic
- Ambient Occlusion
- Shadow
- Depth
- HDR Scene Color
- Tone Mapping 前后对比
- Fog 单独调试

优先复用现有 Renderer Debug View 能力。

### M6-02：修复场景灰雾问题

重点检查：

- HDR 曝光。
- Exposure Compensation。
- Tone Mapping。
- Color Grading。
- sRGB / Gamma。
- Ambient Lighting。
- Ambient Fill。
- Directional Light。
- IBL。
- Atmosphere。
- Volumetric Fog。
- Aerial Perspective。
- Fog Color。
- Fog Density。
- Fog Start / End。

特别检查：

Demo001/GameProject.json 中：

- AmbientFillStrength = 4.0
- FogColor = [1.0, 1.0, 1.0]
- FogStart = 28.0
- FogDensity = 0.0014
- Saturation = 0.84
- MotionBlur = true
- DepthOfField = true
- SunShafts = true
- VolumetricShafts = true

不要直接假定这些参数就是根因，必须结合 Shader 实际计算方式和 A/B 对比确认。

### M6-03：建立清晰日间基准配置

第一版目标：

- 清晰自然的蓝天。
- 草地呈现自然绿色。
- 木屋颜色和材质层次明显。
- 角色与背景有足够区分。
- 近景没有明显灰雾。
- 阴影清晰但不过黑。
- 远景具有轻微自然大气透视。
- 画面不过曝、不泛白。

先关闭或禁用非必要效果：

- Volumetric Fog
- Motion Blur
- Depth of Field
- Sun Shafts
- Volumetric Shafts

逐项重新启用并观察。

### M6-04：配置管理

建立清晰的画质配置：

- Low
- Medium
- High
- Cinematic

同时保留独立的调试开关。

统一 Demo001 的默认渲染配置，避免多个配置来源产生冲突。

### M6 验收

- 同一场景提供优化前后截图。
- 关闭 Fog 前后对比。
- 关闭 DOF / Motion Blur 前后对比。
- Tone Mapping 对比。
- 最终画面不再明显灰蒙蒙。
- 原有渲染回归测试通过。

---

# 阶段 M7：庄园自然环境升级

优先级：P0

负责人：Agent 02（World / Environment）、Agent 03（Renderer）、Agent 08（QA）

当前地图尺寸仍保持约 150m × 150m。

不要扩大地图。

### M7-01：地形

- 检查现有 TerrainComponent 和 TerrainHeightfield。
- 增加自然起伏。
- 增加地形高度变化。
- 增加不同地表材质层。
- 草地、泥土、石块合理混合。
- 避免大面积完全平坦的地面。
- 检查角色在不同坡度下的移动和碰撞。

### M7-02：草地和植被

- 增加草丛。
- 增加不同高度和密度的草。
- 增加野花。
- 增加灌木。
- 增加不同树种。
- 使用现有 VegetationSystem 和 GPU Instancing。
- 远距离使用合理 LOD。
- 避免明显重复排列和规则网格分布。

### M7-03：小溪

当前场景已有 CreekWaterSurface。

需要进一步完善：

- 河床。
- 河岸。
- 河岸石块。
- 水面波动。
- 流动方向。
- 水面反射。
- 水体透明度。
- 浅水和深水颜色差异。
- 岸边水面过渡。
- 溪流环境音。

优先使用已有 WaterSystem 和 WaterRenderer。

如果当前 CreekWaterSurface 仍只是静态网格，应明确将其升级为动态水面。

### M7-04：土路

- 使用 RoadSpline。
- 建立自然弯曲的土路。
- 与地形贴合。
- 增加路面泥土材质。
- 增加车辙和局部石块。
- 道路两侧与草地自然过渡。
- 不允许道路与地面明显穿插。

### M7-05：庄园环境细节

增加：

- 庄园围栏。
- 花园。
- 石块。
- 木桶。
- 花盆。
- 木柴堆。
- 路灯。
- 庭院装饰。
- 餐桌上的食物和餐具。
- 门窗细节。

资产先采用合法的现成资源。

所有资源记录来源、作者、许可证和商用限制。

### M7 验收

- 地形不再是一块单调的平面。
- 溪流从视觉上清晰可见。
- 土路具有自然形态。
- 草地和植被具有明显层次。
- 场景整体构图协调。
- 角色可以在整个庄园正常行走。
- 不出现明显穿模、浮空和地形碰撞问题。

---

# 阶段 M8：角色和交互系统完善

优先级：P1

负责人：Agent 01（Character）、Agent 04（Interaction）、Agent 08（QA）

### M8-01：角色控制

在现有 CharacterController 基础上完善：

- WASD 移动。
- Shift 奔跑。
- Space 跳跃。
- 鼠标控制第三人称相机。
- 滚轮缩放相机距离。
- 重力。
- 地面检测。
- 碰撞。
- 斜坡适应。
- 相机碰撞。
- 角色转向。

### M8-02：角色动画

完善：

- Idle
- Walk

---

## 以下为 M8 补全原文（按常见做法续写，非原始输入）

> 补全范围：自原文截断处 `M8-02 角色动画：完善：Idle / Walk -` 续写，直至 M8 验收。
> 补全依据：V2.0 总目标「具有较好视觉表现、完整场景环境和基础生存玩法的 3D 游戏 Demo」、项目现状已列的 Inventory / Character Stats / Interaction / Game Time / Save Game 模块，以及总体开发原则第 2、10 条（复用已有系统、考虑保存与加载）。

### M8-02：角色动画（补全续写）

完善：

- Idle（站立呼吸）
- Walk（步行）
- Run（奔跑）
- Jump / Fall / Land（起跳、下落、落地缓冲）
- TurnLeft / TurnRight（原地左右转身）
- Stop（高速移动急停）
- Swim（游泳）
- Interact（上半身交互 / 拾取）
- Hit（受击反馈）

要求：

- 复用现有 `AnimationController` / `AnimationStateMachine` / `AnimationLayerStack`，不允许新增第二套动画系统。
- 参数驱动（Speed / Grounded / VerticalVelocity / TurnRate / Swimming / Locomotion），转换带交叉淡化与 ExitTime 防抖，步频与实际移动速度匹配，避免滑步。
- 交互与受击动作通过上半身骨骼掩码层叠加，不打断地面 locomotion；受击可打断任意状态。
- 动画状态与混合权重可由调试视图实时查看。

### M8-03：交互系统完善

在现有 `InteractionSystem` / `InteractionComponent` 基础上完善：

- 拾取物品（PickupItem）：苹果、面包、药草、浆果、石块、木材等场景物品，拾取后同步 20 槽背包与负重，背包满或超重时不消耗。
- 开关门（ToggleDoor）：庄园正门与院门可开启 / 关闭，带门轴旋转或状态切换反馈，并纳入存档。
- 查看场景物件（InspectDiningTable 等）：餐桌、石井、花圃等可检视并给出提示文本。
- 采集点：浆果灌木、药草、柴堆、石块、果园苹果等可重复采集，带冷却或刷新规则，避免无限刷取破坏平衡。
- 饮水：靠近溪流可按交互键饮水，恢复口渴度。
- 消耗品使用：在背包中对食物 / 饮品类物品执行「使用」，扣除数量并恢复对应角色状态。
- 候选判定：射线优先、距离回退；HUD 展示交互提示与距离，超出范围自动隐藏；交互成功触发上半身 `Interact` 动画与音效反馈。
- 交互结果与存档一致：拾取、消耗、门状态、采集冷却在保存 / 加载后正确恢复。

### M8-04：基础生存玩法

复用 `CharacterStatsComponent`（Health / Stamina / Hunger / Thirst / CarryWeight）与 `CharacterStatsSystem`，不新增独立状态副本：

- 体力：奔跑消耗、停止恢复；体力耗尽强制降为步行，恢复至阈值后方可再次奔跑。
- 负重：背包重量接近或超过上限时降低移动速度，并给出 HUD 提示。
- 饥饿与口渴：随游戏时间推进衰减；食用 apple / bread / berry 恢复饥饿，溪边饮水恢复口渴。
- 低状态惩罚：饥饿或口渴归零后持续扣减 Health；Health 归零时提供死亡提示与「回到庄园起点重置」流程，重置后状态与背包规则明确。
- 简单制作：至少提供 2 条使用现有物品的配方（如 berry + herb → 补给品、wood + stone → 简易工具），在背包或制作面板中消耗材料并产出物品，同样受 20 槽与负重约束。
- 存档：新游戏、继续游戏、手动存档必须完整保存并恢复 Health / Stamina / Hunger / Thirst / CarryWeight、背包内容与门 / 采集点状态。

### M8-05：HUD 反馈与调试可视化

复用现有 `DemoUI` / `HudPanel` / `DebugView`，不重写 UI 框架：

- HUD 实时显示生命、体力、饥饿、口渴数值与状态条，以及当前负重 / 上限与移动速度。
- 展示交互提示、拾取 / 使用 / 制作通知、低状态警告与死亡重置提示。
- 提供动画状态名、当前 clip 与混合权重的调试可视化开关，方便验证 M8-02 状态机。

### M8 验收

- 角色控制 11 项在起伏地形与全庄园范围内实测通过：无穿模、无浮空、无相机穿墙、斜坡行走与碰撞正常。
- 动画状态可稳定触发，交叉淡化无跳变，步频与速度匹配，交互 / 受击叠加不破坏步态。
- 交互候选准确，E 键拾取 / 开关门 / 采集 / 饮水 / 使用消耗品可用，背包与角色状态实时同步。
- 生存数值衰减、低状态惩罚、死亡重置、制作配方与存档恢复正确。
- HUD 实时反映状态与提示，动画调试可视化可用。
- Debug / Release 构建通过，新增专项测试与原有引擎测试全部通过，提供各阶段修改前后截图，Demo001 独立 Runtime 与打包正常。
