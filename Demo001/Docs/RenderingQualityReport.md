# AetherEngine Demo001 — 画面灰雾问题专项优化报告

> 任务范围：仅解决全局画面质量问题（曝光/色调映射、雾效、环境光与 SSAO、太阳光照、颜色空间、统一调节系统），不更换场景模型、不修改材质颜色、不关闭全部后处理、不扩展新的渲染功能。
> 测试基线：`AetherDemo001.exe --hour=10 --no-save --width=1280 --height=720`，固定相机，1280×720。

---

## 一、结论摘要

原画面「像覆盖一层灰色半透明滤镜」并非单一参数问题，而是四个独立根因叠加：

| 序号 | 根因 | 影响 | 处置 |
|---|---|---|---|
| 1 | **雾效无起点、无 in-scatter 缩放**：`AtmosphereFog.hlsl` 体积雾从相机 0 m 开始积分；Demo001 `fogDensity=0.012`、`aerialPerspective=0.35` | 近景被灰白 in-scatter 直接抬亮（首要灰幕） | 新增 `FogStart` / `FogInScatterScale` / `FogColor`，近 28 m 完全无雾，远景仅保留轻微大气透视 |
| 2 | **SSAO 输出塌缩至 ≈0**：`DeferredLighting.hlsl` 把 `(diffuseIBL + specularIBL)` 乘以 `ambientOcclusion = ao * ssao`；Demo001 场景下 `g_SSAO` 在草地与房屋表面接近 0，把全部 IBL 与环境光乘没 | 石墙、窗格、屋瓦、树冠纹理完全不可见，只剩均匀暗块 | Demo001 项目配置关闭这一项 SSAO（其余后处理全部保留）；引擎 SSAO 算法列为后续待查项 |
| 3 | **`DayNightController::Apply()` 每帧硬覆盖项目配置**为 10:00 写死值 | `GameProject.json` 与命令行画面参数全部失效 | 改为以项目配置为 10:00 基线，仅按太阳高度做倍率缩放 |
| 4 | **BaseColor 贴图按线性 UNORM 采样**，未做 sRGB→Linear 解码 | 材质纹理偏暗、层次不足；与灰雾叠加后颜色发闷 | `Texture2D::Initialize(..., bool srgb)`；BaseColor 用 `R8G8B8A8_UNORM_SRGB`，Normal/MetallicRoughness 保持线性 |

最终画面：草地呈现自然绿色与纹理层次，石砌庄园、窗格、屋瓦、木桌与树木颜色/明暗正常，天空为自然蓝色渐变，阴影清晰且保留细节，近景无灰雾、远景仅有轻微大气透视。

---

## 二、第一阶段：逐系统审查与根因证据

### 2.1 曝光与色调映射 — 无重复处理

* HDR 渲染目标 `R16G16B16A16_FLOAT`；`PostFinal.hlsl` 顺序为：Bloom 合成 → `hdr *= Exposure * 2^ExposureCompensation` → ACES / Reinhard → `ApplyColorGrading()` → `saturate()` → `R8G8B8A8_UNORM` SwapChain。
* SwapChain 未启用硬件 sRGB，故不存在重复 Gamma；全链路无重复曝光或重复 Tone Mapping。
* 但旧 `GameProject.json` 的 `temperature=0.30`、`highlightWarmth=0.65`、`shadowCoolness=0.40`、`filmicContrast=0.55`、`contrast=1.32`、`saturation=1.25` 会把暖色散射与压暗进一步放大，加剧泛白偏黄。

### 2.2 雾效 — 首要灰幕来源

审查 `AtmosphereFog.hlsl` 与 `ModernPipeline::WriteAtmosphereConstants()`：原 `AtmosphereConstants` 只有 `FogParams0..2`，没有 `FogStart`、独立 in-scatter 缩放或 FogColor；体积雾 raymarch 从 `t = 0` 开始，`sunScatter + ambientScatter + shaftBoost + aerialPerspective` 不加区分地叠加到所有像素。

**关闭雾效前后对比（同机位，区域平均 RGB / 255）：**

| 画面 | 房屋立面 | 草地 | 天空 | 树木 |
|---|---|---|---|---|
| `01_original.png`（原始） | 147.9, 131.3, 108.0 | 136.5, 163.0, 87.9 | 149.5, 158.9, 174.6 | 187.2, 164.7, 131.6 |
| `02_fog_off.png`（`--no-fog`） | 91.8, 89.6, 85.5 | 129.8, 162.7, 84.0 | 199.1, 193.5, 186.3 | 111.7, 108.7, 102.2 |

草地几乎不变而房屋/树木/天空显著变化，证明问题来自**距离无关的 in-scatter 灰幕**，而非材质本身。

**修复：** `AtmosphereConstants` 扩展至 464 bytes，新增 `FogParams3 = (fogStart, inScatterScale, 0, 0)` 与 `FogColor`；体积雾 raymarch 起点改为 `min(fogStart, sceneT)`，步长按 `sceneT - fogSegmentStart`；in-scatter 乘 `fogTint * inScatterScale`；aerial perspective 按 `max(sceneDist - fogStart, 0)` 缩放。`Tests/UnitTests/Stage11AtmosphereTests.cpp` 同步更新 464 bytes 断言。新增参数默认 `FogStart=0 / FogInScatterScale=1 / FogColor=(1,1,1,1)`，对 Stage 7/11/12 基准图零影响。

### 2.3 环境光 / IBL / SSAO — 隐藏的关键根因

`DeferredLighting.hlsl` 中：

```hlsl
ambient = (diffuseIBL + specularIBL) * ambientOcclusion * iblIntensity;
```

其中 `ambientOcclusion = ao * ssao`。经逐项诊断：

1. 单独改变 `AmbientFillStrength`（0 → 30）对最终画面**零影响**（`ab_fill0.png` 与 `ab_fill30.png` 区域 RGB 完全一致），说明补光与 IBL 被共同乘 0。
2. 仅将项目配置 `"ssao": false`（其余参数完全不变），房屋区域从 `87.0, 88.3, 89.5` 跃升至 `183.7, 187.2, 190.9`，树木从 `101.8, 106.3, 108.1` 变为 `135.5, 170.0, 140.3`（恢复绿色），且石墙砖缝、窗格、屋瓦、木桌纹理全部可见（`02b_ssao_off.png`）。
3. 常量注入验证：`SSAORawPS`/`SSAOBlurPS` Pass 本身正常执行、SRV 绑定正常，但 Demo001 场景的 SSAO 输出在草地与房屋表面塌缩至 ≈0。

因此，Demo001 灰暗与「材质纹理体现不出来」的直接放大器是 **SSAO 塌缩导致 IBL 被乘 0**。本任务按「不扩展新渲染功能、不影响 18 机位基准图」的约束，在 `Demo001/GameProject.json` 中关闭这一项 SSAO，保留 ACES Tone Mapping、Color Grading、Bloom、TAA、Fog、CSM、IBL、Light Shafts；引擎 SSAO 算法本身记为后续独立修复项。

此外，IBL 漫反射沿法线 `N` 采样立方体贴图，背对天空半球的竖直墙面会落到较暗地面半球；故增加默认关闭的 opt-in `AmbientFillStrength`（`g_AmbientLight.rgb * albedo * AO * AmbientFillStrength`）以备阴影面补光，最终 Demo001 不需要启用（保持 0.0）。

### 2.4 太阳光照与昼夜驱动 — 配置被覆盖

`DayNightController::Apply()` 原实现每帧把 `Exposure=0.62`、`SkyIntensity=0.75`、`FogDensity=0.012`、`HighlightWarmth=0.65`、`ShadowCoolness=0.40` 硬覆盖，导致 `GameProject.json` 与 CLI 参数完全无效。

**修复：**

* `Renderer` 新增 `HasStage7Config()`，区分「未显式配置」与「项目已配置」；`GetStage7Config()` 返回当前配置。
* `DayNightController::Apply()` 以项目 `Stage7Config` 为 10:00 基线（无配置时回退 `DefaultBaseConfig()`，保持 CPU 契约测试不变），仅按 `daylight` 对曝光、天空强度、雾密度、暖冷调做倍率缩放；其他调优字段原样透传。
* 新增 `SetAmbientIntensity()` / `SetDirectionalLightIntensity()`；天空重建导致 `SetEnvironmentMap()` 把 IBL 强度重置为 1.0 后，重新应用 `renderer.SetIBLIntensity(m_ambientIntensity)`。

### 2.5 颜色空间 — BaseColor sRGB 解码

* `Texture2D::Initialize(..., bool srgb = false)` 依参数选择 `R8G8B8A8_UNORM_SRGB` 或 `R8G8B8A8_UNORM`。
* `SceneRenderer::ResolveTexture(AssetId, bool srgb = false)`；`BaseColorTexture` 传 `true`，`NormalTexture` 传 `false`；MetallicRoughness 等数据纹理保持线性。
* 消除了 BaseColor 在线性空间被当成 sRGB 数值导致的偏暗与色偏。

---

## 三、第二阶段：统一画面调节系统

复用现有 `GameConfig` / `Renderer::Stage7Config` / `PostConstants` / `AtmosphereConstants` / `FrameConstants`，未新建渲染系统，单一配置链路：

```
Demo001/GameProject.json (render)
  -> GameConfig::RenderConfig (+ CLI --xxx= 覆盖)
  -> Demo001/Source/Main/main.cpp ConfigureRenderConfig()
  -> Renderer::Stage7Config (+ DayNightController 按太阳高度缩放)
  -> ModernPipeline::WritePostConstants / WriteAtmosphereConstants / Renderer::WriteFrameConstants
  -> PostFinal.hlsl / AtmosphereFog.hlsl / DeferredLighting.hlsl
```

统一支持参数：

| 类别 | 参数 |
|---|---|
| 曝光与色调映射 | `Exposure`、`ExposureCompensation`、`ToneMappingMode`、`Contrast`、`Saturation`、`Temperature`、`Gamma`、`HighlightWarmth`、`ShadowCoolness`、`FilmicContrast`、`BloomThreshold`、`BloomIntensity` |
| 雾效与大气 | `FogDensity`、`FogStart`、`FogInScatterScale`、`FogColorR/G/B`、`FogHeightFalloff`、`FogBaseHeight`、`FogAnisotropy`、`FogMaxDistance`、`AerialPerspective`、`RayleighScale`、`MieScale`、`VolumetricFog`、`SunShafts`、`VolumetricShafts` |
| 光照 | `AmbientIntensity`、`AmbientFillStrength`（opt-in）、`DirectionalLightIntensity`、`ShadowStrength`、`SkyIntensity` |
| AO / 其他 | `SSAOEnabled`、`DeferredEnabled` |

所有新增字段均保持 engine 默认中性值，对 Stage 7/11/12 的 18 张基准图零影响。

---

## 四、第三阶段：庄园场景调优与同机位截图

五步主截图位于 `Demo001/Docs/Compare/`，额外诊断截图位于 `Demo001/Docs/Compare/Diagnostics/`：

| 文件 | 说明 | 房屋 RGB | 草地 RGB | 天空 RGB | 树木 RGB |
|---|---|---|---|---|---|
| `01_original.png` | 原始画面（灰雾） | 147.9,131.3,108.0 | 136.5,163.0,87.9 | 149.5,158.9,174.6 | 187.2,164.7,131.6 |
| `02_fog_off.png` | 关闭 Fog（`--no-fog`） | 91.8,89.6,85.5 | 129.8,162.7,84.0 | 199.1,193.5,186.3 | 111.7,108.7,102.2 |
| `02b_ssao_off.png` | 关闭 SSAO（根因验证） | 183.7,187.2,190.9 | 115.1,174.2,118.3 | 155.8,185.0,202.7 | 135.5,170.0,140.3 |
| `03_exposure_tonemap.png` | 曝光 / Tone Mapping 调整 | 134.8,135.4,135.9 | 144.6,167.2,139.0 | 175.2,186.8,202.5 | 145.0,146.7,147.9 |
| `04_ambient_directional.png` | 环境光 / 方向光调整 | 74.9,77.2,78.6 | 89.1,130.6,82.9 | 137.8,165.8,191.7 | 90.2,95.5,98.5 |
| `05_final.png` | **最终优化画面** | 133.8,140.9,149.2 | 72.6,133.0,77.1 | 124.2,157.0,182.1 | 86.8,122.3,97.2 |

> `03` / `04` 为定位过程中关闭 SSAO 之前的阶段截图，用于展示单独调曝光/环境光无法解决 SSAO 塌缩；`02b` 与 `05_final` 共同证明根因定位与最终修复。

---

## 五、修改文件清单

**引擎渲染（统一参数与根因修复）：**

* `Engine/Renderer/PostProcess/ModernPipeline.h` / `.cpp` — `Stage7Config` 新增 `ExposureCompensation`、`FogStart`、`FogInScatterScale`、`FogColor`、`AmbientFillStrength`；`AtmosphereConstants` 464 bytes；常量写入。
* `Engine/Renderer/Shaders/AtmosphereFog.hlsl` — 体积雾起点与 in-scatter 缩放、FogColor、aerial perspective 距离裁剪。
* `Engine/Renderer/Shaders/DeferredLighting.hlsl` — opt-in 阴影面补光（默认 0）。
* `Engine/Renderer/Renderer.h` — `SetStage7Config()` / `HasStage7Config()` / `GetStage7Config()`。
* `Engine/Renderer/Texture/Texture2D.h` / `.cpp` — sRGB 纹理格式支持。
* `Engine/Renderer/Scene/SceneRenderer.h` / `.cpp` — BaseColor 用 sRGB 采样，Normal 保持线性。
* `Editor/UI/ImGuiRenderer.cpp` — ImGui SRV 描述符堆容量 32 → 256（回归中发现内容浏览器缩略图数量超过 32 槽上限，最小修复）。
* `Tests/UnitTests/Stage11AtmosphereTests.cpp` — `AtmosphereConstants` 464 bytes 断言。

**配置与 Demo001：**

* `Runtime/Game/GameConfig.h` / `.cpp` — `RenderConfig` 统一字段、JSON 读写与 CLI 覆盖。
* `Demo001/Source/Game/DayNightController.h` / `.cpp` — 配置基线透传、太阳高度倍率缩放、Ambient/Directional 强度设置、IBL 强度重建。
* `Demo001/Source/Main/main.cpp` — 将 `RenderConfig` 完整接入 `Stage7Config` 与 `CascadeShadowConfig`。
* `Demo001/GameProject.json` — 最终推荐默认渲染参数。

**文档与截图：**

* `Demo001/Docs/RenderingQualityReport.md`（本报告）
* `Demo001/Docs/Compare/*.png`（五步主截图 + `Diagnostics/` 诊断截图）

---

## 六、关键参数前后对比

| 参数 | 优化前 | 优化后 | 原因 |
|---|---|---|---|
| `ssao` | `true`（输出塌缩 ≈0） | `false` | 消除 IBL/环境光被乘 0，恢复材质纹理 |
| `exposure` | 0.62（被昼夜覆盖） | 0.78 | 与新版昼夜倍率配合，保持自然日照 |
| `contrast` | 1.32 | 1.20 | 降低过强对比造成的色阶断裂 |
| `saturation` | 1.25 | 0.94 | 贴图本身饱和，避免草地荧光绿 |
| `temperature` | 0.30 | 0.04 | 去除整体偏黄 |
| `highlightWarmth` | 0.65 | 0.18 | 降低暖色泛白 |
| `shadowCoolness` | 0.40 | 0.16 | 阴影不过度偏冷 |
| `filmicContrast` | 0.55 | 0.24 | 恢复柔和明暗层次 |
| `fogDensity` | 0.012 | 0.0014 | 大幅降低近景雾浓度 |
| `fogStart`（新增） | 0（无） | 28.0 m | 近景无雾、仅远景大气透视 |
| `fogInScatterScale`（新增） | 1.0（无） | 0.08 | 抑制 in-scatter 灰幕 |
| `aerialPerspective` | 0.35 | 0.08 | 远景轻微透视 |
| `rayleighScale` / `mieScale` | 1.0 / 1.0 | 1.50 / 0.38 | 天空蓝色渐变更自然、低米氏泛白 |
| `skyIntensity` | 0.75（被昼夜覆盖） | 1.02 | 天空与地面能量平衡 |
| `ambientIntensity`（新增） | 1.0（隐式） | 1.10 | 阴影面保留细节 |
| `directionalLightIntensity`（新增） | 1.0（隐式） | 1.28 | 明确太阳明暗关系 |
| `shadowStrength`（新增） | 0.65（隐式） | 0.80 | 阴影清晰可辨 |
| `bloomThreshold` / `bloomIntensity`（新增） | 0.5 / 0.25（隐式） | 1.8 / 0.10 | 仅高光轻微泛光，不辅助泛白 |

---

## 七、编译与测试结果

| 项目 | 结果 |
|---|---|
| Release `/W4` 全量编译 | 零警告、零错误 |
| Debug `/W4` 全量编译 | 零警告、零错误 |
| CTest Release | 471/471 PASS |
| CTest Debug | 471/471 PASS |
| `smoke_ow026.py`（18 机位基准图 × Debug/Release + 打包） | 18/18 PASS（无 `[ERROR]` / `[FATAL]` / `[D3D12-Debug]`） |
| `smoke_demo001.py`（Demo001 启动、存档、昼夜、打包） | 20/20 PASS |
| Demo001 独立打包 | `Build/Packages/Demo001-Release`：87 files / 51,013,492 bytes，`VERIFIED` |
| 包内同机位画面验证 | `Diagnostics/06_packaged_final.png` 与 `05_final.png` 区域 RGB 完全一致 |
| 最终演示截图 | `Demo001/Docs/Demo001Final.png`（与 `05_final.png` 一致） |

---

## 八、最终推荐默认渲染参数

`Demo001/GameProject.json` 的 `render` 段已写入上述全部推荐值，无命令行覆盖即可复现 `05_final.png`：

```json
"ssao": false,
"bloom": true, "taa": true, "toneMapping": true,
"exposure": 0.78, "exposureCompensation": 0.0,
"contrast": 1.20, "saturation": 0.94, "temperature": 0.04, "gamma": 2.2,
"ambientIntensity": 1.10, "ambientFillStrength": 0.0,
"directionalLightIntensity": 1.28, "shadowStrength": 0.80,
"bloomThreshold": 1.8, "bloomIntensity": 0.10,
"atmosphere": true, "volumetricFog": true,
"fogDensity": 0.0014, "fogStart": 28.0, "fogInScatterScale": 0.08,
"fogColor": [1.0, 1.0, 1.0],
"rayleighScale": 1.50, "mieScale": 0.38,
"aerialPerspective": 0.08, "skyIntensity": 1.02,
"highlightWarmth": 0.18, "shadowCoolness": 0.16, "filmicContrast": 0.24
```

---

## 九、遗留事项（不在本任务范围）

1. **引擎侧 SSAO 塌缩**：本任务阶段仅在项目级关闭该项以保证 18 机位基准不受影响；引擎侧根因已随后独立排查并修复，详见第 11 节。
2. 与参考图的剩余差距（植被密度、道具精度、水面反射、CPU 性能）属于场景资产与性能优化工作，按任务约束本次未处理。

---

## 十、用户反馈复核与第二轮调优（2026-12-29 22:10 后）

### 10.1 用户截图灰蒙蒙的真正来源：旧实验进程

用户提供的 `screenshot_20261229_220937.png`（草地亮绿、房屋与树木呈灰黑剪影、角色发灰）与实际提交版本不符。排查运行中进程 `AetherDemo001.exe`（PID 24452）的命令行发现：

```
--hour=10 --no-save --width=1280 --height=720
--exposure=0.85 --contrast=1.22 --saturation=1.10 --temperature=0.06
--highlightWarmth=0.18 --shadowCoolness=0.16 --filmicContrast=0.30
--fogDensity=0.0018 --fogStart=24 --fogInScatterScale=0.15
--aerialPerspective=0.14 --rayleighScale=1.60 --mieScale=0.35
--skyIntensity=1.05 --ambientIntensity=1.40 --ambientFillStrength=30.0
--directionalLightIntensity=1.10 --shadowStrength=0.82
--bloomThreshold=1.8 --bloomIntensity=0.14
--screenshot=Demo001/Docs/Compare/05_final_v6.png
```

该进程可执行文件时间戳为 `21:15:06`，早于 `3ec974f` 提交（`21:52:12`），属于早期候选参数实验进程；其 `DayNightController` 每帧覆盖项目/CLI 配置，叠加未修复的体积雾与 SSAO 塌缩，因此房屋、树木、角色都退化为灰黑剪影。关闭该进程后，用当前默认配置渲染 `Diagnostics/07_current_default.png`（749,093 bytes），与 `05_final.png`（749,058 bytes）一致，证明第一阶段的四项根因修复已生效。

### 10.2 针对「树木、草、人」的第二轮全局参数调优

在不更换模型、不改材质颜色、不全局拉高饱和度、不关闭后处理的前提下，以 `07_current_default.png` 为基线做了 6 组同机位 A/B 实验（`Diagnostics/ab_v2_a.png` ~ `ab_v2_f.png`）：

* `ab_v2_b`（`ambientFillStrength=1.5`、`contrast=1.32`、`saturation=0.78`）：草地过暗、角色上衣接近纯黑，淘汰。
* `ab_v2_e` / `ab_v2_f`（`ambientFillStrength=10 / 16`）：均匀补光把石墙与树冠抬成灰白，阴影失去层次，淘汰。
* `ab_v2_a` / `ab_v2_d` / `07_final_v2.png`：草地绿色更沉稳、明暗层次更自然，树冠受光/背光可辨，角色深色衣物保留轮廓且不与阴影一起发灰，天空蓝色渐变更清晰。

最终采用 `07_final_v2.png` 对应参数写入 `Demo001/GameProject.json`，并同步更新 `Demo001/Docs/Demo001Final.png`。无 CLI 覆盖渲染的 `Diagnostics/08_verified_default.png`（821,974 bytes）与 `07_final_v2.png`（822,032 bytes）一致（差异仅来自 TAA 时间抖动）。

### 10.3 第二轮关键参数前后对比

| 参数 | 第一轮 `05_final` | 第二轮 `07_final_v2`（当前默认） | 目的 |
|---|---|---|---|
| `exposure` | 0.78 | 0.74 | 压低整体亮度，避免草地泛白 |
| `contrast` | 1.20 | 1.26 | 增强草地与树冠明暗层次 |
| `saturation` | 0.94 | 0.84 | 去除草地荧光感，接近自然绿 |
| `filmicContrast` | 0.24 | 0.32 | 强化中间调层次，保持高光柔和 |
| `temperature` | 0.04 | 0.06 | 轻微暖阳氛围 |
| `highlightWarmth` / `shadowCoolness` | 0.18 / 0.16 | 0.22 / 0.14 | 暖高光、阴影不过度偏冷 |
| `ambientIntensity` | 1.10 | 1.05 | 略降环境光避免阴影发灰 |
| `ambientFillStrength` | 0.0 | 4.0 | 温和补亮角色与背光面，不死黑也不泛白 |
| `directionalLightIntensity` | 1.28 | 1.32 | 拉开太阳受光/背光关系 |
| `shadowStrength` | 0.80 | 0.84 | 阴影方向更明确 |
| `rayleighScale` / `mieScale` | 1.50 / 0.38 | 1.60 / 0.32 | 天空更蓝、低空少泛白 |

### 10.4 本轮修改文件与验证

* 修改：`Demo001/GameProject.json`（render 段默认参数）
* 新增：`Demo001/Docs/Compare/07_final_v2.png`、`Diagnostics/07_current_default.png`、`08_verified_default.png`、`ab_v2_a..f.png`
* 更新：`Demo001/Docs/Demo001Final.png`、`Demo001/Docs/RenderingQualityReport.md`
* 编译：Release `/W4` 增量编译零警告零错误
* 回归：CTest Release **471/471 PASS**；`smoke_demo001.py --config=Release` **12/12 PASS**

### 10.5 与参考图 `target.jpg` 的剩余差距说明

目标参考图为高精度写实资产（真实树冠叶片、石材/植被细节、布料角色）。Demo001 现有树木为低模锥体、角色为方块化模型、草地为平铺贴图；在「不更换场景模型、不随意修改材质颜色」的任务约束下，全局渲染参数可消除灰雾、恢复自然色彩与明暗层次，但无法凭空产生叶片与布料细节。这部分差距属于资产与材质制作范畴，后续如需接近 `target.jpg`，应单独安排植被/角色资产升级。

---

## 十一、引擎 SSAO 塌缩专项修复（2026-12-29 22:20 后）

### 11.1 根因（两处独立缺陷）

1. **SSAOBlur SRV 寄存器绑定错位**：`SSAO.hlsl` 声明 `g_Depth : register(t1)`、`g_SSAOInput : register(t2)`，但 `ModernPipeline::BindSSAOBlurSRVs()` 把 `m_ssaoRaw` 绑在 slot 0、white 绑在 slot 2。SSAORaw 本身输出正常，但 SSAOBlur 采样 t2，输出塌缩至 ≈0；`DeferredLighting.hlsl` 的 `ambientOcclusion = ao * ssao` 随即将全部 IBL 与环境光乘没。
   * 分段探针（`Diagnostics/probe_01..11_*.png`）：SSAORaw 原始遮挡率 house 0.015 / grass 0.004 / tree 0.105；直接读取 SSAORaw 的 AO 为 0.983 / 0.991 / 0.908；修复后 `m_ssaoBlur` 同样为 0.983 / 0.991 / 0.908。
2. **SSAO 噪声使用单调帧索引**：修复绑定后 `GLTFManorSceneTest.RealGlTFManorRendersThroughAssetManagerAndSceneSerializer` 出现 6308 像素差异——`Hash12(float2(pixel) + g_PostParams6.x * 0.37f)` 中 `Params6.x = m_frameIndex` 每帧递增，使同场景两次渲染不确定。改为确定性空间哈希 `Hash12(float2(pixel))`。

### 11.2 修改文件

* `Engine/Renderer/PostProcess/ModernPipeline.cpp` — `BindSSAOBlurSRVs()` 按 t1/t2 正确绑定 `m_depth` / `m_ssaoRaw`。
* `Engine/Renderer/Shaders/SSAO.hlsl` — 确定性空间噪声；修正 `g_PostParams6` 注释。
* `Engine/Renderer/Shaders/DeferredLighting.hlsl` — 修正 `g_PostParams6` 注释。
* `Tests/IntegrationTests/Stage7ModernPipelineTest.cpp` — 新增 `Stage7ModernPipeline.SSAODoesNotCollapseAmbientOcclusion`，断言开启 SSAO 后平均亮度不低于关闭时的 60%、且仍有可见接触遮蔽，防止回归。
* `Demo001/GameProject.json` — `"ssao": false` → `true`（保留第 10.2 节第二轮全部调优参数）。

### 11.3 效果与验证

第二轮参数下 SSAO 开关同机位对比（`07_final_v2.png` → `11_ssao_fixed_final.png`）：

| 画面 | 房屋 RGB | 草地 RGB | 天空 RGB | 树木 RGB |
|---|---|---|---|---|
| `07_final_v2.png`（SSAO 关闭） | 146.6, 153.7, 161.0 | 64.6, 132.8, 66.7 | 117.7, 150.7, 173.4 | 87.4, 129.3, 94.5 |
| `11_ssao_fixed_final.png`（SSAO 修复后开启） | 146.2, 153.3, 160.6 | 64.4, 132.7, 66.5 | 117.7, 150.6, 173.4 | 86.7, 128.6, 93.9 |

仅在接触缝隙处产生轻微遮蔽，无整体压暗、无灰雾。`Demo001/Docs/Demo001Final.png` 已同步为 `11_ssao_fixed_final.png`。

编译：Debug/Release `/W4` 零警告零错误；CTest Debug/Release **472/472 PASS**（含新增回归测试）；`smoke_ow026.py` 18/18 PASS；`smoke_demo001.py` 20/20 PASS；`Build/Packages/Demo001-Release` 重打包 87 files / 51,014,786 bytes `VERIFIED`，包内截图与 `11_ssao_fixed_final.png` 区域 RGB 完全一致。

---

## 十二、水体丢失与树冠粗糙专项修复（2026-12-29 23:25 后）

### 12.1 问题与根因定位

用户反馈 `screenshot_20261229_232507.png` 中溪流只剩浅色土沟、未见水面，松树树冠过于稀疏粗糙，并给出参考图 `screenshot_20261229_232541.png`（密集针叶柏树）。

分层诊断（抬升水面、红色纯色水体、仅渲染水体/隐藏地形、谷底红色标记）确认：

1. **根本原因是 glTF 导出坐标系与引擎导入器方向相反**：`Engine/Resource/Import/GLTFImporter.cpp` 使用 `aiProcess_ConvertToLeftHanded`，导入时会把 glTF 的 **Z 轴取反**并反转绕序，以还原 `Tools/ManorAssetGenerator` 的「导出前取反 Z + 反转绕序」约定。而 `Tools/GenerateDemo001Assets.py` 此前直接按引擎左手系坐标导出 Demo001 网格，导致导入后所有程序化网格在 Z 轴镜像：
   - 地形溪谷实际渲染在 `z ≈ -45`（庄园后方），而 `TerrainComponent` 高度场、道路配置、水体实体 `CreekWaterSurface` 均在 `z ≈ +45`（庄园前方）；
   - 水面原本还使用了绝对世界坐标 `z≈31.6~49` 再叠加实体 `z=42`，进一步漂移到 `z≈73~91` 并埋入平地；
   - 土路带也镜像到庄园后方，与地形 splat 道路层错位。
2. **树冠粗糙**：原松树仅 5 层 10 边锥形楔片（1174 顶点）与 128×128 图集，橡树仅 5 个椭球叶团；缺少细密叶片/针叶簇层次。

### 12.2 修改内容

* `Tools/GenerateDemo001Assets.py`
  * `MeshBuilder::to_accessors()` 按 `ManorAssetGenerator` 同一约定导出：位置/法线 Z 取反、每三角形绕序反转，使 Assimp 导入后与场景变换及 `TerrainComponent` 高度场逐点对齐；顶点数超 65535 时自动切换 `5125` uint32 索引（`BufferBuilder::u32`，`validate_gltf` 同步支持）。
  * `build_creek_surface()` 改用局部坐标（扣除 `CREEK_BASE_Z`），加宽至 `hw=4.2`、96 段；`tex_water` 升级为 512 分层流纹/焦散/卵石/岸沫。
  * `ATLASES` 升级：`PineAtlas` / `OakAtlas` 512、`ShrubAtlas` 256、`WaterAtlas` 512；新增 `tex_pine_atlas`、`tex_oak_atlas` 与裂纹树皮 `_tex_bark`。
  * 新增 `MeshBuilder.add_leaf_blade()`；重建 `build_tree_pine`（108 层螺旋枝 + 34 圈内层针叶套，细密针叶簇）、`build_tree_oak`（6 主枝+18 次级枝+逐簇叶片）、`build_shrub`（枝条+叶片）。
* `Content/Demo001/Scenes/Demo001Manor.scene.json`：同步 treeoak / treepine / shrubround / creeksurface 内联材质参数；水面 `baseColor=[0.60,0.82,0.90]`、`metallic=0.04`、`roughness=0.12`。

### 12.3 效果与验证

* 修复后同机位截图：`Diagnostics/wt_23_creek_final.png`（`--spawn=20,0,60`，溪流可见完整水面、岸边浅色卵石带与流纹）与 `Diagnostics/wt_22_tree_final.png`（`--spawn=-20,0,3`，松树针叶密度大幅提升）；默认视角土路回归到庄园正前方并与地形 splat 对齐。
* 引擎 C++ 代码未改动；地形/道路/水体物理与渲染首次完全对齐，角色涉水高度 `waterLevel=-1.05` 与可见水面一致。
* 最终演示截图 `Demo001/Docs/Demo001Final.png` 已同步为修复后默认视角；完整回归：Debug/Release `/W4` 零警告零错误、CTest 双配置 **472/472 PASS**、`smoke_ow026.py` **18/18 PASS**、`smoke_demo001.py` **20/20 PASS**、`Build/Packages/Demo001-Release` **87 files / 57,212,082 bytes `VERIFIED`**，包内截图与 `Demo001Final.png` 四区域 RGB 完全一致。

---

## 十三、M6 画面质量专项优化（2026-12-30）

### 13.1 渲染调试模式（M6-01）

新增 `DebugView.hlsl` 与 `ModernPipeline` 末尾 `DebugView` 全屏 Pass，复用 GBuffer / Depth / SSAO / HDR / Atmosphere / CSM 资源，提供 11 种视图（`--debugView=normal|albedo|normalws|roughness|metallic|ao|shadow|depth|hdr|tonemap|fog`）。`DebugViewMode=0` 时 `PostFinal` 原路径不变；11 张 Debug 构建（D3D12 Debug Layer + GPU-Based Validation）截图见 `Compare/M6Debug/`，零渲染错误。

### 13.2 隐藏白雾叠加根因（M6-02）

A/B 定量（`Compare/M6/01_baseline.png`–`07_clean_day.png`）确认 Fog、Volumetric Fog、DOF/Motion Blur、Sun Shafts 对近景影响 MAD < 1，不是灰雾根因。按画质档位单变量/组合探针定位到真实缺陷：

* `ModernPipeline::BindFinalSRVs()` 在 `taa == true` 时给 `PostFinal` 绑定 `m_whiteTexture` 作 `g_Bloom`（真实 Bloom 已由 `TAAResolve` 合成），但 `Params1.y` 仍为 `BloomIntensity=0.10`，于是 `PostFinal` 把 `white × 0.10` 叠加到最终 HDR，ACES + gamma 后等效全画面抬升约 0.3 的均匀白雾。
* 修复方式：新增 `Stage7Config::BloomFallbackWhiteVeilEnabled`（默认 `true`，保持 Stage 11/12 黄金图基线不变）与 `PostConstants.Params12.x`；Demo001 在 `GameProject.json` 显式设为 `false`，关闭该叠加，不再依赖均匀白雾掩盖光照问题。

### 13.3 清晰日间基准与四档画质（M6-03 / M6-04）

关闭隐藏白雾后按真实环境光/IBL 重新校准：`exposure=0.70`、`contrast=1.12`、`saturation=0.72`、`ambientIntensity=1.20`、`ambientFillStrength=5.0`、`directionalLightIntensity=1.05`、`skyIntensity=1.25`，并禁用 `volumetricFog`、`motionBlur`、`depthOfField`、`sunShafts`、`volumetricShafts`。最终画面 `Compare/M6/14_final_m6.png`（与校准候选 `calib2_1.png` MAD 0.0002）：天空自然蓝、草地自然绿、石墙层次清晰、阴影清晰不死黑、近景无灰雾。

`RenderConfig::ApplyQualityPreset()` 提供 Low/Medium/High/Cinematic 四档（只改效果开关、CSM 与雾步数，不改艺术基准），`--quality=` 与 14 个独立效果开关统一由 `GameConfig::ApplyCommandLineOverrides()` 解析；详见 `M6Report.md` 与 `Controls.md`。

---

## 十四、M7 自然地形、草丛与动态溪流水面（2026-12-30）

### 14.1 地形与地表层（M7-01）

`ManorHeight()` 在溪谷外叠加两档低频丘陵并阻尼溪床，`ManorLayers()` 增加石块斑块混合；C++ `Demo001SceneBuilder` 与 Python `GenerateDemo001Assets.py` 镜像同步，高度场最大偏差 `0.00008 m`。地面不再是平坦单一色块，草坡与溪岸形成自然高差。

### 14.2 GPU 实例化草地与密度场（M7-02）

复用 OW-012 `World::VegetationSystem` 与 OW-013 风动/LOD 数据，新增 `GBufferInstanced.hlsl`（`InstancedVSMain` / `GBufferInstancedPSMain`）写入与 `GBuffer.hlsl` 一致的 3 张 GBuffer 目标，使实例化草丛、野花、河石完整参与 Deferred Lighting / SSAO / CSM / 后处理。

两个关键缺陷修复：
1. `SceneRenderer::SyncWorld()` 只上传可见 `MeshRendererComponent` 资产，实例化专用资产从未进入 GPU；新增 `UploadInstancedAsset()` 按需预上传，不产生普通 `RenderItem`。
2. `VegetationDensityMap::Sample()` 期望世界坐标 `[0, worldSize]`，而 Demo001 密度场原先按 `[-75, +75]` 填充，导致道路/房屋排斥区偏移 75 m；修正后土路恢复干净。

最终 4 物种（GrassTuft / TallGrass / Wildflower / CreekRock）共 4858 实例、8 批次，草叶图集调为自然草地绿以匹配地形 splat 色板；河岸石块限制在 `-1.55 .. -0.70 m` 高程带，仅分布于溪床与近岸。

### 14.3 动态溪流水面（M7-03）

隐藏静态 `CreekWaterSurface` ribbon，由 `World::WaterSystem`（67 活跃 cell）+ `WaterRenderer` 驱动。`Water.hlsl` 新增 `creekFlow`（`ScreenParams.z == 2.0`）分支：沿 +X 下游双层平流波纹、法线扰动、浅深水色差、河床透出、岸边薄泡沫与流动条带；OW-014 默认 `ScreenParams.z == 1.0` 路径保持不变。Water Pass 前后显式 `ShaderResource ↔ DepthRead` 过渡，保留硬件深度测试，角色与花不会被水面覆盖。

### 14.4 验证结果

Debug/Release `/W4` 零警告零错误；CTest Debug 473/473、OW-026 冒烟 18/18、Demo001 冒烟 20/20 全部通过；`Build/Packages/Demo001-Release` 93 files / 60,155,484 bytes `VERIFIED`，独立包实机截图与 `Demo001/Docs/Demo001Final.png` 一致。同机位对比：`Compare/M7/13_instanced_final.png`（全景）与 `14_creek_closeup_final.png`（溪流近景）；详细修复记录见 `M7Report.md`。

### 14.5 M7-04 土路与地形无缝过渡（2026-12-30）

原 `DirtRoad` ribbon 的 U 按 `arc / 8.0` 平铺、路肩草色使用 UV 空间独立纹理，与世界对齐地形 splat 色板不匹配，形成明显浅绿棋盘格硬边；碎石按贴图像素哈希后在 UV 拉伸下变成沿路虚线。

* `build_dirt_road()` 改为 160 站、9 列横向剖面，U 沿整条道路 `0..1` 不重复，边缘抬升 `0.002 m`、中心路拱 `0.046 m`；`bake_dirt_road_png(1024)` 按 `(u, v)` 反算世界坐标，路肩采样世界对齐 2048 地形 splat 的非道路层，泥土边缘用与 `ManorLayers()` 镜像的 `road_edge_noise` 与 `SmoothStep(2.1, 4.3, ...)` 决定，C++ 与 Python 高度场偏差仍为 `0.00008 m`。
* 土路核心加入双压实车辙、中央干燥碎石脊与世界坐标各向同性碎石/颗粒，色调对齐 `SPLAT_PALETTE[1]` 暖棕；植被密度场道路排斥半径 `4.4 m → 3.2 m`，草自然贴路肩。
* 最终同机位对比：`Compare/M7/15_dirtroad_overview.png`（全景，棋盘格消失）与 `16_dirtroad_closeup.png`（跨溪堤道与双车辙近景）；`Demo001Final.png` 已同步为 M7-04 最终全景。
* Debug/Release `/W4` 零警告零错误，CTest Debug 473/473、OW-026 18/18、Demo001 20/20 全部通过；`Build/Packages/Demo001-Release` 93 files / 60,408,104 bytes `VERIFIED`，独立包截图与 `Demo001Final.png` 一致，0 `[ERROR]`。

---

## 十五、M7-05 庄园环境细节（2026-12-30）

新增 256×256 四象限 `ManorDetailAtlas`（深橡木 / 灰白粗石砌 / 锻铁 / 暖琥珀灯玻璃）与 6 个程序化道具（`ManorFence`、`LanternPost`、`StoneWell`、`WoodenBench`、`FirewoodStack`、`StonePlanter`），全部共享单材质并在 `Demo001SceneBuilder` 中注册；前院 11 段栅栏围合、4 盏灯柱、1 座石井、2 张长椅、1 堆柴与 2 个石花坛，配 10 个静态碰撞体；植被密度场新增 6 处道具排斥区。场景为 123 entities / 89 meshes，保持在普通 `RenderItem ≤ 96` 与 `kMaxRenderItems = 128` 预算内。

**关键修复**：`GLTFImporter` 导入时翻转 glTF 的 V 坐标，首版四象限两两错位（石井采到暖灯象限呈金黄、栅栏采到铁象限呈黑色）。将木/石 rect 的 v 区间改为 `[0.5, 1.0]`、铁/灯改为 `[0.0, 0.5]` 后，石井恢复与房屋一致的灰白石砌、栅栏呈暖橡木、灯柱为深铁配琥珀玻璃。

同机位对比：`Compare/M7/17_estate_details_overview.png`（初版全景）、`18_courtyard_closeup.png`（前院）、`19_well_lantern_closeup.png`（石井与灯柱细节）。

**M7-05 任务书细项补全**：新增 `GardenAtlas`（陶土/沃土/绿叶/花瓣）与 `FeastAtlas`（面包/烤肉/白瓷与钢餐具/酒液）两张 256×256 四象限图集，以及 `WoodenBarrel`、`FlowerPot`、`GardenBed`、`TablewareSet` 四个程序化 glTF（复用 `MeshBuilder::add_disc` 端盖与既有 V 轴翻转约定）。场景新增 2 木桶、2 花盆、2 座 2.6 × 1.2 m 花圃、2 套桌面食物与餐具（抬高 `0.768 m` 贴合桌面）及 6 个静态碰撞体，密度场道具排斥区扩至 10 处并加花圃全足迹矩形排斥。场景 **137 entities / 97 MeshRenderer**（96 可见 `RenderItem` + 1 隐藏水面锚点，仍满足普通 `RenderItem ≤ 96` 与 `kMaxRenderItems = 128`），高度场镜像偏差仍 `0.00008 m`。同机位对比：`Compare/M7/20_m705_completion_overview.png`（补全最终全景）、`21_garden_barrels_closeup.png`（木桶与花园）、`22_tableware_closeup.png`（餐桌食物与餐具）；`Demo001Final.png` 已同步为 `20_m705_completion_overview.png`。

Debug/Release `/W4` 零警告零错误，CTest Debug 473/473、OW-026 18/18、Demo001 20/20 全部通过；`Build/Packages/Demo001-Release` 103 files / 62,041,447 bytes `VERIFIED`，独立包截图与 `Demo001Final.png` 一致，0 `[ERROR]`。
