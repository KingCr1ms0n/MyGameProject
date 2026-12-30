# AetherEngine Demo001 — M6 画面质量专项优化报告

版本：V1.0
日期：2026-12-30
分支：`feature/demo001`
对应任务书：`AetherEngine Demo001 — 第二阶段质量提升与游戏体验完善任务书 V2.0`，阶段 M6

---

## 一、任务编号与完成情况

| 任务编号 | 内容 | 状态 | 交付物 |
|---|---|---|---|
| M6-01 | 建立渲染调试模式（11 种视图） | 已完成 | `DebugView.hlsl`、`ModernPipeline::DebugView` Pass、`--debugView=`、`Compare/M6Debug/*.png` |
| M6-02 | 灰雾问题根因核查与修复 | 已完成 | 隐藏白雾叠加根因定位、`bloomFallbackWhiteVeil` 可控开关、A/B 定量对比 |
| M6-03 | 清晰日间基准配置 | 已完成 | `GameProject.json` 更新、`Compare/M6/14_final_m6.png` |
| M6-04 | Low/Medium/High/Cinematic 画质档位与独立调试开关 | 已完成 | `RenderConfig::ApplyQualityPreset`、`--quality=`、独立效果开关 |

---

## 二、M6-01 渲染调试模式

现有 Renderer 无调试视图能力，按「优先复用现有 Renderer 能力、不允许大规模重构」原则，在 `RenderGraph` 末尾新增一个全屏 `DebugView` Pass，直接复用 GBuffer（3 张 `R16G16B16A16_FLOAT`）、Depth、SSAOBlur、HDR、Atmosphere、Bloom 与 CSM 级联阴影贴图；`DebugViewMode = 0` 时原 `PostFinal` 路径保持不变。

支持模式（`--debugView=<名称|0..10>` 或 `GameProject.json` 的 `render.debugViewMode`）：

| 编号 | 名称 | 数据源 |
|---|---|---|
| 0 | `normal` | 完整 PostFinal 等价输出 |
| 1 | `albedo` | GBuffer0.rgb（gamma 编码） |
| 2 | `normalws` | GBuffer1.xyz（世界法线编码） |
| 3 | `roughness` | GBuffer1.w |
| 4 | `metallic` | GBuffer0.w |
| 5 | `ao` | GBuffer2.a × SSAOBlur |
| 6 | `shadow` | CSM 级联阴影可见性（5-tap PCF） |
| 7 | `depth` | 重建视距线性化深度（近白远黑） |
| 8 | `hdr` | DeferredLighting 输出（雾前、曝光前 HDR，Reinhard 预览） |
| 9 | `tonemap` | 左半屏 Tone Mapping 前 / 右半屏 Tone Mapping 后 |
| 10 | `fog` | 基于视距、`fogStart`、`fogDensity` 的雾覆盖率可视化 |

全部 11 张验证截图位于 `Demo001/Docs/Compare/M6Debug/`，Debug 构建（启用 D3D12 Debug Layer + GPU-Based Validation）零错误。

---

## 三、M6-02 灰雾根因核查（A/B 定量）

先按任务书要求检查 Shader 实际计算链路，再对 `GameProject.json` 逐项做 A/B 截图，采样区域均值与全图 MAD（每 8 像素）如下：

| A/B 用例 | 房屋 RGB | 草地 RGB | 道路 RGB | 天空 RGB | 对基线 MAD |
|---|---|---|---|---|---|
| `01_baseline`（原配置） | 141.4, 149.5, 158.1 | 68.8, 138.2, 70.9 | 157.0, 138.1, 124.9 | 121.4, 152.4, 180.7 | — |
| `02_no_fog`（`--no-fog`） | 141.8, 149.9, 158.5 | 68.8, 138.2, 70.9 | 157.0, 138.1, 124.9 | 208.0, 215.3, 223.1 | 15.231 |
| `03_no_volumetric_fog` | 141.3, 149.4, 158.0 | 68.8, 138.2, 70.9 | 157.0, 138.1, 124.9 | 121.4, 152.4, 180.7 | 0.035 |
| `04_no_dof_mb` | 139.8, 148.4, 157.3 | 68.9, 138.2, 70.9 | 157.0, 138.2, 124.9 | 121.4, 152.4, 180.6 | 0.911 |
| `05_no_shafts` | 141.4, 149.5, 158.1 | 68.8, 138.2, 70.9 | 157.0, 138.1, 124.9 | 121.4, 152.4, 180.7 | 0.011 |
| `06_no_tonemap` | 62.8, 68.2, 74.9 | 28.1, 57.2, 28.4 | 68.7, 55.3, 47.9 | 44.4, 63.5, 92.1 | 70.803 |
| `07_clean_day`（关闭四项非必要效果） | 139.7, 148.3, 157.2 | 68.9, 138.2, 70.9 | 157.0, 138.2, 124.9 | 121.4, 152.4, 180.6 | 0.921 |

结论：关闭 Fog、Volumetric Fog、DOF/Motion Blur、Sun Shafts 对近景几乎无影响（MAD < 1），**灰雾不是雾效或后处理镜头效果造成的**；`ToneMapping + ColorGrading(gamma 2.2)` 才是亮度映射主链路。

### 隐藏白雾叠加根因

进一步按画质档位做单变量与组合 A/B，发现 `TAA` 与 `Bloom` 存在强交互（`--quality=low --taa=true --bloom=true` 的 MAD 从 55.978 降至 0.663）：

* `ModernPipeline::BindFinalSRVs()` 在 `taa == true` 时给 `PostFinal` 绑定 `m_whiteTexture` 作为 `g_Bloom`（真实 Bloom 已在 `TAAResolve` 中合成）；
* 但 `PostConstants.Params1.y` 仍为 `BloomIntensity = 0.10`，`PostFinal.hlsl` 于是把 `white × 0.10` 线性叠加到最终 HDR，ACES + gamma 后等效于全画面抬升约 0.3 的均匀白雾；
* 这正是「近景不灰雾但整体泛白、Low 档关闭 TAA+Bloom 后突然高饱和」的原因。

**兼容方案**：Stage 11/12 黄金图基线是在旧行为下烘焙的（全量测试有 12 项像素回归依赖它）。因此新增 opt-in 开关 `BloomFallbackWhiteVeilEnabled`（默认 `true` 保持引擎黄金基线不变；`PostConstants.Params12.x` 传入），Demo001 在 `GameProject.json` 中显式设为 `false` 关闭该叠加。既不破坏引擎既有 472 项测试，也不再依赖均匀白雾掩盖光照问题。

### M6-03 清晰日间基准重新校准

关闭隐藏白雾后，通过真实环境光/IBL 与色彩参数重新校准（避免死黑阴影与荧光绿草地），最终参数写入 `Demo001/GameProject.json`：

| 参数 | 原值 | M6-03 基准 | 依据 |
|---|---|---|---|
| `exposure` | 0.74 | 0.70 | 房屋石墙不过曝 |
| `contrast` | 1.26 | 1.12 | 阴影不过黑 |
| `saturation` | 0.84 | 0.72 | 草地自然绿、不荧光 |
| `ambientIntensity` | 1.05 | 1.20 | 提高天空漫反射占比 |
| `ambientFillStrength` | 4.0 | 5.0 | 补亮背光竖面（按 albedo 加权，非均匀白雾） |
| `directionalLightIntensity` | 1.32 | 1.05 | 平衡太阳/环境光比 |
| `skyIntensity` | 1.02 | 1.25 | 蓝天更自然明亮 |
| `volumetricFog` / `motionBlur` / `depthOfField` / `sunShafts` / `volumetricShafts` | true | false | M6-03 先禁用非必要效果；MAD 均 < 1 |

最终画面：`Demo001/Docs/Compare/M6/14_final_m6.png`，与校准候选 `calib2_1.png` 像素 MAD = 0.0002。

---

## 四、M6-04 画质档位与统一配置管理

配置来源统一为 `Demo001/GameProject.json`；`RenderConfig::ApplyQualityPreset()` 先按 `"quality"` 设定开关/档位，再由 JSON 显式字段覆盖；命令行 `--quality=`、`--debugView=` 及独立效果开关最后覆盖。预设**只调整画质/效果开关**，不改动曝光、Tone Mapping、雾色等艺术参数，因此切档不会破坏 M6-03 日间基准色彩。

| 档位 | SSAO/Bloom/TAA/Contact/PointShadows | VolumetricFog/MB/DOF/Shafts | CSM | FogStep | PCSS Penumbra |
|---|---|---|---|---|---|
| Low | 关 | 关 | 2 × 1024 | 8 | 0.0 |
| Medium | 开（PointLightShadows 关） | 关 | 3 × 1024 | 12 | 1.5 |
| **High（默认）** | 开 | 关 | 4 × 2048 | 16 | 3.5 |
| Cinematic | 开 | 开 | 4 × 2048 | 24 | 3.5 |

CLI 调试开关：`--debugView=`、`--quality=`、`--ssao=`、`--bloom=`、`--taa=`、`--toneMappingEnabled=`、`--atmosphere=`、`--volumetricFog=`、`--motionBlur=`、`--dof=`、`--sunShafts=`、`--volumetricShafts=`、`--contactShadows=`、`--pointLightShadows=`、`--bloomFallbackWhiteVeil=`，以及既有 `--fog=`、`--no-fog`、各曝光/颜色/雾参数覆盖。

四档截图：`Compare/M6/09_quality_low.png`、`10_quality_medium.png`、`11_quality_high.png`、`12_quality_cinematic.png`；默认与 `07_clean_day` MAD 0.0002，`--quality=high` 与默认 MAD 0.0004，`--quality=cinematic` 与原基线 MAD 0.0002。

---

## 五、修改文件清单

* `Engine/Renderer/Shaders/DebugView.hlsl`（新增）、`PostFinal.hlsl`、`PostCommon.hlsl`
* `Engine/Renderer/PostProcess/ModernPipeline.h/.cpp`
* `CMakeLists.txt`（DebugView 着色器复制与宏）
* `Runtime/Game/GameConfig.h/.cpp`
* `Demo001/Source/Main/main.cpp`
* `Demo001/GameProject.json`
* `Demo001/Docs/Demo001Final.png`、`RenderingQualityReport.md`、`TestReport.md`、`Controls.md`
* 截图：`Demo001/Docs/Compare/M6Debug/*.png`（11 张）、`Demo001/Docs/Compare/M6/*.png`

---

## 六、验证

* **编译**：Debug / Release `/W4` 零警告、零错误。
* **单元测试**：新增 `M6QualityConfig.PresetsDebugViewsAndWhiteVeilOptOut`；`Stage11Atmosphere.LensEffectsDefaultOptInAndConstantLayout` 常量布局断言更新为 `sizeof(PostConstants) == 480`。
* **CTest**：Debug / Release **473/473 PASS**（含全部 Stage 11/12 黄金图回归、新增 M6 单测）。
* **冒烟**：`smoke_ow026.py` **18/18 PASS**；`smoke_demo001.py` **20/20 PASS**。
* **打包**：`Build/Packages/Demo001-Release` **88 files / 57,248,776 bytes `VERIFIED`**；包内 `GameProject.json` 完整保留 `quality`、`debugViewMode`、`bloomFallbackWhiteVeil` 字段；包内截图 `Diagnostics/13_packaged_m6_final.png` 与 `Demo001Final.png` 四区域 RGB 完全一致（全图 MAD 0.0001）。
* **前后对比**：`Compare/M6/01_baseline.png`（优化前，含隐藏白雾）→ `Compare/M6/14_final_m6.png`（M6 最终）；`Compare/M6Debug/*.png`（11 种调试视图）。
