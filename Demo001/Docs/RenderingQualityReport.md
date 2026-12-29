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

1. **引擎侧 SSAO 塌缩**：`SSAORawPS` 输出在 Demo001 场景下塌缩至 ≈0 的具体数值原因需独立排查与修复；本任务仅在项目级关闭该项，未改动引擎 SSAO 算法，确保 18 机位基准图不受影响。
2. 与参考图的剩余差距（植被密度、道具精度、水面反射、CPU 性能）属于场景资产与性能优化工作，按任务约束本次未处理。
