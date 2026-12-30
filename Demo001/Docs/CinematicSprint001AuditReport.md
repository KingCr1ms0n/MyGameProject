# AetherEngine — Cinematic Rendering Sprint 001：第一阶段源码审查报告

> 阶段：第一阶段「现有系统审查」
> 分支：`feature/demo001`（基线 `04a6aea`）
> 日期：2026-12-31
> 约束：本阶段**只审查、只提交报告，不修改任何渲染源码或资产**。
> 统一测试条件（后续阶段沿用）：1920×1080、游戏时间 14:00、固定相机、固定太阳方向、固定场景资产、固定画质配置。

---

## 1. 审查范围与结论摘要

按任务书逐项审查 10 个系统，全部给出真实文件路径、关键代码与调用链，并按「已实现 / 部分实现 / 未验证 / 缺失」分类。

| 系统 | 状态 | 关键文件 | 一句话结论 |
|---|---|---|---|
| PBR Shader | **已实现（部分通道标量）** | `Engine/Renderer/Shaders/PBR.hlsl` | Cook-Torrance GGX + split-sum IBL，与 `DeferredLighting.hlsl` 共用 BRDF；仅 BaseColor/Normal 有纹理采样 |
| Texture Importer | **已实现（无颜色空间元数据）** | `Engine/Resource/Import/TextureImporter.cpp` | DirectXTex/WIC 统一转成 `R8G8B8A8_UNORM` 原始字节，不记录 sRGB 语义 |
| Material System | **部分实现** | `Engine/Renderer/Material/PBRMaterial.h/.cpp`、`SceneRenderer.cpp` | `BaseColorTexture` 与 `NormalTexture` 可绑定；Metallic/Roughness/AO/Emissive 为常量，无 MetallicRoughness/AO/Emissive/ORM 贴图 |
| HDR Pipeline | **已实现** | `ModernPipeline.cpp`、`RenderGraph.cpp` | `R16G16B16A16_FLOAT` HDR/GBuffer/后处理 RT，`RenderGraph` 自动 barrier |
| Exposure | **部分实现（仅手动）** | `ModernPipeline.cpp:924-929`、`PostFinal.hlsl:44` | 手动 `Exposure × 2^ExposureCompensation`；无自动曝光 / 直方图 / 平均亮度 / 眼适应 |
| Tone Mapping | **已实现** | `PostCommon.hlsl:54-68`、`PostFinal.hlsl:46-55` | ACES（Narkowicz fit）与 Reinhard，配置 `toneMappingMode=2` 走 ACES |
| Gamma Correction | **已实现（手动单次）** | `PostCommon.hlsl:112-115`、`D3D12SwapChain.h:47` | BackBuffer 为 `R8G8B8A8_UNORM`（非 sRGB RTV），`ApplyColorGrading` 以 `pow(c, 1/gamma)` 单次编码 |
| Sky Renderer | **已实现（deferred 路径绕开 Skybox.hlsl）** | `DayNightController.cpp:179-211`、`EnvironmentMap.cpp:69-117`、`DeferredLighting.hlsl:45-56` | 128² 程序化 6 面天空 → IBL 卷积；deferred 背景采样 `g_PrefilteredMap` mip0 而非 `g_EnvironmentMap` |
| Environment Lighting | **已实现（受 SSAO 乘子影响）** | `DeferredLighting.hlsl:162-189`、`DayNightController.cpp:88-99` | `ambient = (diffuseIBL + specularIBL) * ao * ssao * iblIntensity + AmbientFill` |
| IBL | **已实现** | `IBLMap.cpp`、`IBLConvolve.hlsl`、`BRDFLUT.cpp`、`BRDFLUT.hlsl` | 辐照度立方体 + 预过滤高光立方体 + BRDF LUT，RGBA16F |

**状态汇总**：已实现 6 项、部分实现 3 项、缺失 1 项（自动曝光/直方图）、未验证 3 项（BaseColor sRGB 实际解码链路、14:00 天空亮度与色彩、PBR 各通道对最终像素的贡献度）——后三项在第二～五阶段用统一条件截图与调试视图实测确认。

---

## 2. 完整调用链

### 2.1 配置与昼夜链路

```
Demo001/GameProject.json (render.*)
  → main.cpp:960-1021 解析 RenderConfig → Stage7Config → m_renderer.SetStage7Config(stage7)
  → main.cpp:1022-1023 m_dayNight.SetAmbientIntensity / SetDirectionalLightIntensity
  → main.cpp:662 (OnInit) 与 main.cpp:784 (每帧 OnUpdate)
        DayNightController::Apply(world, GameTimeComponent, renderer)
          ├─ GameTimeSystem::SunDirectionFromHour / SunColorFromHour / SkyBrightnessFromHour
          ├─ 同步 SunLight LightComponent + TransformComponent
          ├─ 以项目配置为 10:00 基线，仅按 daylight 缩放 Exposure / SkyIntensity / FogDensity / 色调
          ├─ renderer.SetStage7Config(config)
          ├─ EnvironmentMap::CreateProceduralSky(128, sunDir, sunIntensity, skyIntensity)
          ├─ renderer.SetEnvironmentMap(&m_envMap)   // 触发 IBLMap::Generate()
          └─ renderer.SetIBLIntensity(m_ambientIntensity)
```

`DayNightController.cpp:160-171` 当前实现（10:00 基线、按太阳高度缩放）：

```cpp
const Renderer::Stage7Config base = renderer.HasStage7Config()
    ? renderer.GetStage7Config() : DefaultBaseConfig();
Renderer::Stage7Config config = base;
config.Exposure = base.Exposure * Math::Lerp(0.24f / 0.62f, 1.0f, daylight);
config.SkyIntensity = base.SkyIntensity * Math::Lerp(0.08f / 0.75f, 1.0f, daylight);
config.FogDensity = base.FogDensity * Math::Lerp(0.020f / 0.012f, 1.0f, daylight);
config.HighlightWarmth = base.HighlightWarmth * Math::Lerp(0.15f / 0.65f, 1.0f, daylight);
config.ShadowCoolness = base.ShadowCoolness * Math::Lerp(0.22f / 0.40f, 1.0f, daylight);
renderer.SetStage7Config(config);
```

### 2.2 每帧渲染链路

```
Application::OnRender
  → main.cpp OnRender → Renderer::RenderFrame (Engine/Renderer/Renderer.cpp:788)
      → m_modern->EnsureSize (836)
      → m_modern->Render (854)
          ├─ UpdateJitter / Camera jitter
          ├─ DrawGeometry (1710→1624)
          │    ├─ Deferred: DrawDeferredGeometry → GBufferPSMain (GBuffer.hlsl)
          │    └─ Forward:  DrawForwardGeometry  → PBRMaterial PS (PBR.hlsl) + SkyboxMaterial (Skybox.hlsl)
          ├─ WriteAtmosphereConstants (1035) / WritePostConstants (904) / WriteDebugViewConstants (1009)
          ├─ RenderGraph passes:
          │    SSAORaw → SSAOBlur → DeferredLighting → [RayTracing]
          │    → [AtmosphereFog] → [LightShafts] → [Water]
          │    → [BloomBright → BloomBlurH → BloomBlurV] → [TAAResolve]
          │    → [MotionBlur] → [DepthOfField]
          │    → PostFinal (displayRTV) 或 M6DebugView
          └─ m_graph.Compile() / Execute()
      → SwapChain Present (R8G8B8A8_UNORM)
```

---

## 3. 逐系统审查详情

### 3.1 PBR Shader — 已实现（纹理通道不全）

`Engine/Renderer/Shaders/PBR.hlsl`（790 行）：
- `EvaluateLight()`（216-241）：Cook-Torrance GGX，`DistributionGGX` / `GeometrySmith` / `FresnelSchlick`，`F0 = lerp(0.04, albedo, metallic)`。
- `PSMain()`（671-790）：`SampleBaseColorMap()` 与 `g_NormalMap` 采样；`metallic = saturate(g_PBRParams.x)`、`roughness = clamp(g_PBRParams.y, 0.045, 1.0)`、`ao = saturate(g_PBRParams.z)` 全部来自常量缓冲 `PBRMaterialConstants`（b2），**没有 MetallicRoughness / AO / Emissive / ORM 纹理采样**。
- IBL（766-785）：`g_IrradianceMap(t1)`、`g_PrefilteredMap(t2)`、`g_BRDFLUT(t3)`，`EnvBRDF()` 用 LUT 或 `EnvBRDFApprox()` 回退；`g_IBLParams.x` 控制强度。
- `GBuffer.hlsl:15-42` 复用 `PBR.hlsl` 的 `VSMain` 与材质声明，输出三个 `R16G16B16A16_FLOAT`：`AlbedoMetallic`、`NormalRoughness`、`EmissiveAO`；`DeferredLighting.hlsl` 定义 `AETHER_DEFERRED_LIGHTING_PS` 后 `#include "PBR.hlsl"`，共享同一 BRDF。

### 3.2 Texture Importer — 已实现（无颜色空间语义）

`Engine/Resource/Import/TextureImporter.cpp:70-98`：

```cpp
DirectX::Convert(source.GetImages(), source.GetImageCount(), metadata,
    DXGI_FORMAT_R8G8B8A8_UNORM, DirectX::TEX_FILTER_DEFAULT,
    DirectX::TEX_THRESHOLD_DEFAULT, converted);
result->SourceFormat = "RGBA8_UNORM";
```

- 支持 `.dds` / `.tga` / WIC 格式（`LoadImage` 54-68，`ImportFromMemory` 116-145），每线程一次 `CoInitializeEx`。
- 输出 `ImportedTextureData{ Width, Height, SourceFormat, RGBA }`，**不包含 sRGB / linear / 通道语义字段**；颜色空间由上层 `Texture2D::Initialize(..., bool srgb)` 决定。

### 3.3 Material System — 部分实现

- `Engine/Renderer/Material/PBRMaterial.h/.cpp`：`PBRMaterialDesc` 仅含 `BaseColorTexture`、`NormalTexture`；`PBRMaterialParams` 含 `BaseColor`、`Metallic`、`Roughness`、`AmbientOcclusion`、`EmissiveColor`、`EmissiveIntensity`、`NormalStrength`。
- `PBRMaterial.cpp:44-85` 根签名：`b0..b2` 常量缓冲，`t0` Normal、`t1` Irradiance、`t2` Prefiltered、`t3` BRDFLUT、`t4` 阴影、`t5` CSM、`t6` 点光阴影、`t7` 接触阴影深度、`t8` BaseColor；`s0..s5` 静态采样器。
- `PBRMaterial.cpp:153-158`：`NormalParams = { NormalStrength, HasNormalMap, 0, HasBaseColorMap }`，其中 `.w` 控制是否采样 `t8`。
- `Engine/Renderer/Scene/SceneRenderer.cpp:381-382`：

```cpp
desc.NormalTexture = ResolveTexture(source->NormalTexture, false);
desc.BaseColorTexture = ResolveTexture(source->BaseColorTexture, true);
```

`ResolveTexture()`（326 行）按 `srgb` 调 `Texture2D::Initialize(..., srgb)`，因此 **BaseColor 使用 `R8G8B8A8_UNORM_SRGB` 硬件解码，Normal 使用线性 `R8G8B8A8_UNORM`**。

### 3.4 HDR Pipeline — 已实现

`Engine/Renderer/PostProcess/ModernPipeline.cpp:475-637`（`EnsureSize`）：
- `m_hdr`、`m_atmosphere`、`m_lightShafts`、`m_water`、`m_gbuffer[0..2]`、`m_bloomA/B`、`m_history[0..1]`、`m_motionBlur`、`m_depthOfField`、`m_rayTracingOutput` 全部为 `RHIFormat::R16G16B16A16_FLOAT`。
- `m_ssaoRaw` / `m_ssaoBlur` 为 `R8G8B8A8_UNORM`；深度 `D32_FLOAT`（Typeless）。
- `m_rtvHeap` 15 个 RTV（0..2 GBuffer，3 HDR，4/5 SSAO，6/7 Bloom，8/9 History，10 Atmosphere，11 MotionBlur，12 DOF，13 LightShafts，14 Water）。
- `RenderGraph.cpp` 依据 `Reads/Writes/InitialState/WriteState` 自动插入资源 barrier。

### 3.5 Exposure — 部分实现（仅手动，自动曝光缺失）

- `ModernPipeline.h:51-62`：`Exposure = 1.0`、`ExposureCompensation = 0.0`（EV 档位）、`ToneMappingMode = 1`→shader 侧 `mode + 1 = 2`（ACES）、`Gamma = 2.2`。
- `ModernPipeline.cpp:924-929`：`Params1.x = Exposure * pow(2, ExposureCompensation)`。
- `PostFinal.hlsl:42-44`：先合成 bloom，再 `hdr *= max(g_PostParams1.x, 0.0f)`。
- **缺失**：全仓库 `Engine/Renderer` 与 `Demo001/Source` 无自动曝光、直方图、平均亮度、眼适应实现（仅 UI 的 `ImGuiCol_PlotHistogram` 命中）。固定条件下曝光稳定，但场景亮度变化时不自适应。

### 3.6 Tone Mapping — 已实现

`Engine/Renderer/Shaders/PostCommon.hlsl:54-68`：ACES（Narkowicz 拟合）与 Reinhard，线性 HDR 输入、线性显示输出。`PostFinal.hlsl:46-55` 按 `g_PostParams2.x` 选择；`GameProject.json` 配置 `toneMapping: true` → `ToneMappingMode + 1 = 2`（ACES）。

### 3.7 Gamma Correction — 已实现（单次手动编码）

- 纹理侧：`Texture2D::Initialize(..., bool srgb)`（`Texture2D.cpp:38-40`）为 BaseColor 创建 `R8G8B8A8_UNORM_SRGB`，采样时硬件自动 sRGB→Linear；Normal / 数据纹理用 `R8G8B8A8_UNORM`，保持线性。
- 后缓冲侧：`D3D12SwapChain.h:47` `m_format = RHIFormat::R8G8B8A8_UNORM`（**非 sRGB RTV**），`ScreenshotProbe` 离屏 RT 同为 `R8G8B8A8_UNORM`（`main.cpp:120`）。
- 显示编码：`PostCommon.hlsl:112-115` 在 `ApplyColorGrading()` 末尾 `pow(graded, 1.0f / gamma)`，`GameProject.json` 为 `gamma: 2.2`。因后缓冲无硬件 sRGB，**不存在重复 Gamma Correction**。

### 3.8 Sky Renderer — 已实现（存在 deferred 路径差异，待第五阶段核实）

- 程序化天空：`EnvironmentMap::CreateProceduralSky()`（`EnvironmentMap.cpp:69-117`），128²×6 面 `R16G16B16A16_FLOAT`，`zenith(0.08,0.22,0.60)`、`horizon(0.62,0.74,0.92)`、`ground(0.16,0.13,0.10)`，按 `SkyIntensity` 缩放并叠加太阳盘与光晕。
- 触发与更新：`DayNightController.cpp:179-211` 仅在太阳方向变化 ≥0.25° 时重建，调用 `renderer.SetEnvironmentMap(&m_envMap)` → `IBLMap::Generate()`，随后 `renderer.SetIBLIntensity(m_ambientIntensity)`。
- 两条背景路径：
  - Forward：`SkyboxMaterial` + `Skybox.hlsl:36-42` 采样 `g_EnvironmentMap × g_ExposureTint.rgb × g_ExposureTint.x`，末尾 `saturate()`（HDR 阶段截断）。
  - **Deferred（Demo001 启用）**：`DeferredLighting.hlsl:45-56` 在深度 = 1 时采样 `g_PrefilteredMap` mip0 × `g_IBLParams.x`，**并未走 Skybox.hlsl，也未乘 `config.SkyIntensity` 之外的独立天空曝光**；若 `IBLParams.x`（即 `ambientIntensity`）与 `SkyIntensity` 组合不当，天空亮度将与环境光强耦合。

### 3.9 Environment Lighting — 已实现（SSAO 耦合风险）

`DeferredLighting.hlsl:162-189`：

```hlsl
const float ssao = g_PostParams5.x > 0.5f ? g_SSAO.Load(int3(pixel, 0)).r : 1.0f;
const float ambientOcclusion = ao * ssao;
ambient = (diffuseIBL + specularIBL) * ambientOcclusion * iblIntensity;
ambient += g_AmbientLight.rgb * albedo * ambientOcclusion *
           (1.0f - metallic) * max(g_PostParams11.w, 0.0f);
```

`GameProject.json` 当前 `ssao: true`（M6 灰雾专项曾在 `RenderingQualityReport.md` 记录 SSAO 输出塌缩导致 IBL 被乘 0 的问题，当时仅在 `GameProject.json` 关闭该项目，后续又被恢复为 `true`），`ambientIntensity: 1.20`、`ambientFillStrength: 5.0`、`directionalLightIntensity: 1.05`。该耦合需要在第二～五阶段以 14:00 统一条件复测。

### 3.10 IBL — 已实现

- `Engine/Renderer/Texture/IBLMap.cpp` + `Engine/Renderer/Shaders/IBLConvolve.hlsl`：从 `EnvironmentMap` 生成 `IBLIrradianceCube` 与 `IBLPrefilteredCube`，均为 `R16G16B16A16_FLOAT`。
- `Engine/Renderer/Texture/BRDFLUT.cpp` + `BRDFLUT.hlsl`：预计算 2D 环境 BRDF LUT。
- `Renderer::SetEnvironmentMap()`（`Renderer.cpp:282-307`）等待 GPU 后调用 `m_iblMap.Generate()`，成功后 `m_iblIntensity = 1.0f`；`WriteFrameConstants()`（`Renderer.cpp:469`）写入 `IBLParams = { m_iblIntensity, maxPrefilterMip, useBRDFLUT, 0 }`。

---

## 4. 后续阶段的重点排查假设（尚未验证，本阶段不改代码）

1. **颜色管理**：`TextureImporter` 统一线性 RGBA 字节，BaseColor 由 `SceneRenderer` 以 sRGB RTV 上传，Normal 线性；需核对场景中 glTF 内嵌 BaseColor 与 `ManorDetailAtlas` 等程序化图集是否全部经 `ResolveTexture(..., true)`，避免个别材质仍按线性采样。
2. **HDR / 曝光**：当前 `Exposure=0.70`、`Contrast=1.12`、`Saturation=0.72`、`HighlightWarmth=0.22`、`ShadowCoolness=0.14`、`FilmicContrast=0.32`；需在 1920×1080 / 14:00 下检查天空、墙面、草地亮度分布与亮暗部细节。
3. **PBR 纹理完整性**：按任务书逐项证明 BaseColor / Normal / Roughness / Metallic / AO / Emissive / ORM 是否真正参与最终 PBR 计算；当前源码显示 Roughness/Metallic/AO/Emissive 仅标量常量，ORM 纹理通道缺失。
4. **天空与环境光**：`DeferredLighting` 背景采样 `g_PrefilteredMap`（经卷积的 mip0）而非原始 `g_EnvironmentMap`，且 `g_IBLParams.x` 同时控制天空与环境反射强度；需确认 14:00 的天空颜色、亮度与地面环境亮度是否协调，且不出现纯黑或灰暗。

---

## 5. 本阶段交付与合规声明

- 本报告仅基于源码静态审查，未修改任何 `.cpp` / `.h` / `.hlsl` / `.json` / 资产文件。
- 报告路径：`Demo001/Docs/CinematicSprint001AuditReport.md`。
- 下一步：先提交本报告，再按第二阶段（颜色管理）→ 第三阶段（HDR 与曝光）→ 第四阶段（PBR 纹理完整性）→ 第五阶段（天空与环境光）顺序逐项验证与最小化修复，并同步建立 `RenderQualityLab`。
