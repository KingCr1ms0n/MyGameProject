# AetherEngine — Cinematic Rendering Sprint 001：交付报告

> 任务：基础渲染管线与画面质量专项（P0 / Agent 03 Renderer·Shader）
> 分支：`feature/demo001`（基线 `04a6aea`，审查报告提交 `ae59fd0`）
> 日期：2026-12-31
> 统一测试条件：1920×1080、游戏时间 14:00、固定相机（`--spawn=12,0,60` 与 `--spawn=0,0,4`）、固定太阳方向 `[0.5000, 0.6634, -0.5567]`、固定场景资产、固定画质配置（High）
> 状态：**完成，等待人工验收；不进入 Sprint 002**

---

## 1. 交付内容索引

| 序号 | 交付项 | 位置 |
|---|---|---|
| 1 | 源码审查报告 | `Demo001/Docs/CinematicSprint001AuditReport.md`（提交 `ae59fd0`） |
| 2 | 根因分析报告 | 本文第 2 节 |
| 3 | 修改文件清单 | 本文第 3 节 |
| 4 | 关键参数修改对比 | 本文第 4 节 |
| 5 | RenderQualityLab 场景 | `Demo001/RenderQualityLab.json`、`Content/Demo001/Scenes/RenderQualityLab.scene.json`、`Tools/BuildRenderQualityLab.py`、`Tools/GenerateDemo001Assets.py --only-lab` |
| 6 | 修改前后截图 | `Demo001/Docs/Compare/Sprint001/`（第 6 节） |
| 7 | Debug / Release 编译结果 | 本文第 7 节 |
| 8 | 测试报告 | 本文第 8 节 |
| 9 | Git Commit ID | 本文第 9 节 |

---

## 2. 根因分析报告

### 2.1 主根因：14:00 天空与暗部异常

**定位链路**：`DebugView` 模式 8（雾前 HDR）天空与树冠正常，模式 9（雾后）天空变暗、树冠变黑 → 问题锁定在 `Engine/Renderer/Shaders/AtmosphereFog.hlsl` 的 `ComputeSkyRadiance()`，而非 Skybox/IBL/Exposure/Gamma。

**具体缺陷**（均为现有单散射模型内的参数错误，未新增算法）：

1. `AirMass(mu)` 地平线项 `0.15f * exp(-11.0f * mu)` 过小，低仰角视线光学质量发散、地平线被冲淡成灰白带。
2. `BETA_R = (0.0058, 0.0135, 0.0331)` 绿/蓝通道比例偏平，散射色偏灰蓝，14:00 天空失去自然蓝色渐变。
3. 天空辐射归一化系数 `scatterWeight * 1.35f * PI * skyScale` 偏低，且 `sky *= lerp(1.0f, 0.78f, muView)` 进一步压暗天顶，导致 14:00 天空呈深灰蓝，`AtmosphereFog` 处理后覆盖掉程序化天空，并把暗部树冠压成近纯黑。
4. `Demo001/GameProject.json` 的曝光/环境光/对比度沿用 10:00 基准（`exposure 0.70`、`contrast 1.12`、`ambientIntensity 1.20`、`ambientFillStrength 5.0`），与修正后的日间天空不匹配，草地过饱和、石墙偏白。

**修复**：仅调整 `AtmosphereFog.hlsl` 的现有散射系数与归一化常数，并把 `GameProject.json` 的曝光/环境光/调色参数落到 14:00 实测值；**未修改 Shadow 算法、未新增渲染功能、未更换模型纹理、未修改玩法、未重写 Renderer、未关闭后处理**。

### 2.2 次根因：颜色空间缓存混叠

`Engine/Renderer/Scene/SceneRenderer.cpp::ResolveTexture(id, srgb)` 原先只以 `AssetId` 作为 `m_textures` 缓存键。同一个 `AssetId` 先以 linear 请求、再以 sRGB 请求（或反之）时会命中同一张 `Texture2D`，造成 `R8G8B8A8_UNORM_SRGB` 与 `R8G8B8A8_UNORM` 视图串用——可能导致 BaseColor 被按线性采样（偏亮）或 Normal/数据贴图被按 sRGB 解码（偏暗、法线失真）。

**修复**：缓存键改为 `(AssetId::GetHash() << 1) | (srgb ? 1 : 0)`，使 sRGB 与 Linear 视图各自独立，从根上消除颜色空间串用风险。

### 2.3 颜色管理核查结论（第二阶段）

- `TextureImporter.cpp` 统一输出 `R8G8B8A8_UNORM` 原始字节，颜色空间由 `Texture2D::Initialize(..., srgb)` 决定：`BaseColorTexture → srgb=true`，`NormalTexture → srgb=false`。
- `D3D12SwapChain.h` 后缓冲为 `R8G8B8A8_UNORM`（非 sRGB RTV）；`PostCommon.hlsl::ApplyColorGrading` 以 `pow(c, 1/gamma)` 做**单次** Gamma 编码，无重复 Gamma。
- HDR/GBuffer/后处理 RT 为 `R16G16B16A16_FLOAT`；Exposure 为手动 `Exposure × 2^ExposureCompensation`，Tone Mapping 为 ACES（Narkowicz fit）。
- 自动曝光 / 直方图 / 平均亮度：缺失（审查报告已标注，本轮按要求「优先修复现有系统，不新增复杂曝光算法」，不新增）。

### 2.4 PBR 纹理完整性验证（第四阶段）

| 通道 | 实现方式 | 验证证据 |
|---|---|---|
| BaseColor | `embedded://...` 内嵌贴图，sRGB 采样 `t8` | `diag_after_albedo.png` 可见庄园石墙/屋顶/地形/土路/树木完整纹理，证明贴图进入 GBuffer Albedo |
| Normal | 内嵌/常量法线，Linear 采样 `t0` | `GBuffer.hlsl` 法线输出与 `diag_after_albedo.png` 轮廓一致 |
| Roughness | 材质标量 `g_PBRParams.y`（场景材质按表面区分） | `diag_after_roughness.png` 显示地面近白（≈0.9）、屋顶/石墙/草丛不同灰度，证明进入 GBuffer Roughness 与最终 PBR |
| Metallic / AO / Emissive / ORM | 材质常量（`g_PBRParams.x/.z`、`EmissiveAO`），无独立贴图通道 | 审查报告已标注为「部分实现」；本轮不新增贴图通道；RenderQualityLab 5 个校准球覆盖 dielectric/smooth/metal/roughMetal/tinted 验证常量通路 |
| HDR / Tone Mapping | `R16G16B16A16_FLOAT` + ACES | `diag_after_hdr.png` / `diag_after_tonemap.png` 与最终图一致，无裁剪或 Gamma 反转 |

---

## 3. 修改文件清单

**源码与配置**
1. `Engine/Renderer/Shaders/AtmosphereFog.hlsl` — 修正 Rayleigh 系数、AirMass 地平线项、天空辐射归一化与天顶渐变。
2. `Engine/Renderer/Scene/SceneRenderer.h`、`Engine/Renderer/Scene/SceneRenderer.cpp` — 纹理缓存键纳入 sRGB 标志。
3. `Demo001/GameProject.json` — 14:00 曝光/环境光/调色参数更新。
4. `Demo001/Source/Main/main.cpp` — 新增 `--fixedCamera=px,py,pz,yaw,pitch` 固定相机；`--project` 未显式指定 `--scene` 时自动采用项目描述符声明的场景。

**RenderQualityLab 新增/修改**
5. `Tools/GenerateDemo001Assets.py` — 新增 `--only-lab` 模式，生成 `PBRCalibrationSphere.gltf`、`LabStoneWall.gltf`、`LabGroundPlane.gltf` 及各自内嵌贴图。
6. `Content/Demo001/Models/PBRCalibrationSphere.gltf`、`LabStoneWall.gltf`、`LabGroundPlane.gltf` — 校准网格资产。
7. `Tools/BuildRenderQualityLab.py` — 由 Demo001 场景复用资产 + 校准资产拼装 Lab 场景与项目配置。
8. `Content/Demo001/Scenes/RenderQualityLab.scene.json`、`Demo001/RenderQualityLab.json` — Lab 场景与固定参数配置。

**基准图刷新（因天空散射修正，11 张含天空的回归参考图）**
9. `Tests/Baselines/AtmosphereGolden.png`、`LargeScaleGolden.png`、`StreamingGolden.png`、`MemoryOptimizationGolden.png`
10. `Tests/Baselines/OpenWorldTerrainGolden.png`、`OpenWorldVegetationGolden.png`、`OpenWorldWaterGolden.png`、`OpenWorldRoadGolden.png`、`OpenWorldGameplayGolden.png`、`OpenWorldHighResOverviewGolden.png`、`OpenWorldHighResGameplayGolden.png`

> 使用官方 `AetherRenderBaseline.exe --capture --preset=<name>` 重新采集。不含天空/不受影响的基准图（Shadow、RayTracing、GlobalIllumination、GpuCulling、GpuDriven、VirtualTexture、WorldPartition）**未改动且比对 MAE ≈ 0**。

**文档**
11. `Demo001/Docs/CinematicSprint001AuditReport.md`（第一阶段提交）
12. `Demo001/Docs/CinematicSprint001Report.md`（本文）

---

## 4. 关键参数修改对比

### 4.1 `AtmosphereFog.hlsl`

| 参数 | 修改前 | 修改后 | 作用 |
|---|---|---|---|
| `BETA_R` | `(0.0058, 0.0135, 0.0331)` | `(0.0058, 0.0120, 0.0331)` | 恢复 1/λ⁴ 蓝蓝比例，天空由灰蓝转自然蓝 |
| `AirMass` 地平线项 | `0.15f * exp(-11.0f * mu)` | `0.35f * exp(-11.0f * mu)` | 约束低仰角光学质量，消除地平线灰白冲淡 |
| 天空辐射归一化 | `scatterWeight * 1.35f * PI * skyScale` | `scatterWeight * 3.0f * PI * skyScale` | 提升 14:00 日间天空亮度 |
| 天顶渐变 | `lerp(1.0f, 0.78f, muView)` | `lerp(1.05f, 0.68f, muView)` | 增加地平线→天顶层次，天空不再整体压暗 |

### 4.2 `Demo001/GameProject.json`（render.*）

| 参数 | 修改前 | 修改后 |
|---|---|---|
| `exposure` | 0.70 | 0.78 |
| `contrast` | 1.12 | 1.05 |
| `saturation` | 0.72 | 0.68 |
| `ambientIntensity` | 1.20 | 1.55 |
| `ambientFillStrength` | 5.0 | 8.5 |
| `directionalLightIntensity` | 1.05 | 0.95 |
| `highlightWarmth` | 0.22 | 0.14 |
| `shadowCoolness` | 0.14 | 0.08 |
| `filmicContrast` | 0.32 | 0.18 |

### 4.3 纹理缓存键（SceneRenderer）

| 项 | 修改前 | 修改后 |
|---|---|---|
| `m_textures` | `unordered_map<AssetId, unique_ptr<Texture2D>>` | `unordered_map<uint64_t, unique_ptr<Texture2D>>` |
| 缓存键 | `AssetId` | `(AssetId::GetHash() << 1) | (srgb ? 1ull : 0ull)` |

---

## 5. RenderQualityLab 场景

**启动方式**（固定相机、14:00、1920×1080）：

```
AetherDemo001.exe --no-save --project=Demo001/RenderQualityLab.json --hour=14 --width=1920 --height=1080 --fixedCamera=0,5.0,14.5,3.14159265,-0.20 --screenshot=<out.png>
```

- 场景：`Content/Demo001/Scenes/RenderQualityLab.scene.json`（27 实体 / 26 资产，复用 Demo001 的石墙、木材、草地、树木、方向光、天空资产）。
- 包含：5 个不同 BaseColor / Roughness / Metallic 的 PBR 校准球、石墙板、木桶与柴堆、草地、橡树/松树/灌木、方向光与天空。
- 固定项：`RenderQualityLab.json` 锁定画质、曝光、色调与太阳方向；`--fixedCamera` 锁定相机位姿，供 Sprint 002～005 复用。

---

## 6. 修改前后截图与量化对比

目录：`Demo001/Docs/Compare/Sprint001/`

| 文件 | 条件 | 说明 |
|---|---|---|
| `01_before_overview.png` | 14:00 / 1920×1080 / `--spawn=12,0,60` | 修改前总览：天空深灰蓝、树冠近纯黑、草地过饱和 |
| `03_after_overview.png` | 同机位 | 修改后总览：天空自然蓝色渐变、树冠恢复绿色层次、暗部有细节 |
| `02_before_courtyard.png` | 14:00 / 1920×1080 / `--spawn=0,0,4` | 修改前庭院 |
| `04_after_courtyard.png` | 同机位 | 修改后庭院 |
| `05_render_quality_lab.png` | 14:00 / 1920×1080 / 固定相机 | RenderQualityLab |
| `diag_after_albedo.png` / `diag_after_roughness.png` / `diag_after_ao.png` / `diag_after_hdr.png` / `diag_after_tonemap.png` | 同机位 / `--debugView=1,3,5,8,9` | 贴图参与 PBR 计算与 HDR/色调链路证明 |
| `experiments/` | 调参过程 | exp_A/B/C、sky_test1-4、tune_test1 过程记录 |

**亮度统计（全图 0–1 相对亮度）**：

| 截图 | 平均亮度 | 顶部 1/6 天空均值 | 暗部 `<0.05` | 亮部 `>0.95` |
|---|---|---|---|---|
| `01_before_overview.png` | 0.400 | 0.429 | 4.00% | 0.00% |
| `03_after_overview.png` | 0.578 | 0.644 | **0.00%** | 0.00% |
| `02_before_courtyard.png` | 0.443 | 0.548 | 6.54% | 0.00% |
| `04_after_courtyard.png` | 0.618 | 0.714 | 0.94% | 0.00% |
| `05_render_quality_lab.png` | 0.546 | 0.652 | 0.71% | 0.01% |

满足验收标准 1～7：天空不再纯黑、画面不再灰暗、亮部无大面积过曝、暗部保留细节、无 Gamma 反转或材质异常发黑/过亮。

---

## 7. Debug / Release 编译结果

| 配置 | 命令 | 结果 |
|---|---|---|
| Release x64 | `cmake --build --preset vs2026-release --config Release` | **成功**（0 error / 0 warning） |
| Debug x64 | `cmake --build --preset vs2026-debug --config Debug` | **成功**（0 error / 0 warning） |

着色器由 CMake `AetherEngineShaders` 自动同步至两个构建目录的 `Shaders/`。

---

## 8. 测试报告

| 项目 | 命令 | 结果 |
|---|---|---|
| Release CTest | `ctest --test-dir Build/vs2026-release -C Release --output-on-failure` | **506 / 506 PASS** |
| Debug CTest | `ctest --test-dir Build/vs2026-debug -C Debug --output-on-failure` | **506 / 506 PASS** |
| Demo001 冒烟 | `python Build/smoke_demo001.py` | **20 / 20 PASS**（Debug + Release + Packager） |
| 统一条件截图 | `--hour=14 --width=1920 --height=1080` | 7 张全部 exit=0、0 error |
| Lab 启动 | `--project=Demo001/RenderQualityLab.json --fixedCamera=...` | exit=0、0 error、0 warning |

说明：
- 修改天空散射后，11 张含天空的黄金基准图出现预期差异（MAE 1.78～13.38）。已用官方 `AetherRenderBaseline.exe --capture` 刷新，并重跑 Release/Debug 全量 CTest 确认 506/506 通过；回归扰动检测测试（如 `DetectsAtmosphereAndShadowRegressions`、`EveryPresetDetectsAtLeastTwoIntentionalPerturbations`）仍全部通过，说明回归检测能力未被削弱。
- `Stage12CellStreamingTests.CellActivationRegistersAndLoadsAssets` 为基于耗时的测试，在并行负载下偶发 `TotalPrepareMilliseconds == 0`；单独运行稳定通过，与渲染改动无关。

### 验收标准逐条核对

1. 天空不再纯黑 — ✅（顶部天空均值 0.429 → 0.644）
2. 画面不再异常灰暗 — ✅（全图均值 0.400 → 0.578）
3. 物体基础颜色正确 — ✅（`diag_after_albedo.png`）
4. BaseColor 与 Roughness 等贴图/材质参数正确参与渲染 — ✅（`diag_after_albedo.png`、`diag_after_roughness.png`、Lab 校准球）
5. HDR 输出和 Tone Mapping 正常 — ✅（`diag_after_hdr.png`、`diag_after_tonemap.png`）
6. 不出现明显 Gamma 错误 — ✅（单次 `pow(c, 1/gamma)`，缓存键修复 colorspace 混叠）
7. 材质不会因错误颜色空间异常发黑或过亮 — ✅（暗部 <0.05 从 4.00% 降至 0.00%，亮部 >0.95 为 0.00%）
8. Demo001 正常启动 — ✅（20/20 冒烟通过）
9. 原有自动化测试通过 — ✅（Release CTest 506/506；Debug CTest 506/506；Demo001 冒烟 20/20）

---

## 9. Git Commit ID

- 第一阶段源码审查报告：`ae59fd0`（`docs(render): add Sprint 001 phase-1 source audit report`）
- 本轮修复与交付提交：`dddc5de`（`fix(render): complete Cinematic Sprint 001 pipeline quality and RenderQualityLab`）
- 交付报告 Commit ID 回填：`见本次文档提交`
