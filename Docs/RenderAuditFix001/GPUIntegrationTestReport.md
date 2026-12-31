# RENDER-AUDIT-FIX-001 — GPU 集成测试与编译验证报告

## 1. 测试资产与固定条件

- 固定测试贴图：`Tools/GeneratePBRTestAssets.py` 生成 11 张确定性 64×64 PNG，位于 `Tests/TestAssets/PBR/`：
  `base_color.png`（sRGB 棋盘格）、`normal_flat.png`、`normal_bump.png`、`mr_smooth.png`（G=38,B=0）、`mr_rough.png`（G=242,B=0）、`mr_metal.png`（G=51,B=255）、`orm_full.png`（R=40,G=51,B=255）、`ao_full.png`、`ao_dark.png`（R=40）、`emissive_black.png`、`emissive_bright.png`（sRGB 255,170,40）。
- 固定模型：引擎内置球体 `Renderer::GetSphereMesh()`。
- 固定相机：`Position=(0,0,-3.1)`，`LookAt(0,0,0)`，`FovY=55°`，`Aspect=1.0`。
- 固定光照：`LightDirection=(-0.55,-0.62,0.56)`、`LightColor=(3.2,3.2,3.2)`、`Ambient=(0.22,0.22,0.22)`；关闭全部阴影与后处理，HDR + ACES + Exposure=1.0。
- 测试文件：`Tests/IntegrationTests/PBRTextureChainRenderTests.cpp`（已注册至 `CMakeLists.txt`）。

## 2. GPU 集成测试结果（9/9 PASS）

| # | 测试 | 验证方式 | 结果 |
|---|---|---|---|
| 1 | `SixMaterialCombinationsProduceDistinctPixels` | 6 组材质组合（BaseColor / +Normal / +MR / +Normal+MR / FullORM+Emissive / Emissive）逐对像素差异计数 | PASS |
| 2 | `NormalMapChangesSurfaceLighting` | 平坦法线 vs 扰动法线，像素差异数 >250 且 MeanAbsDiff >3.0 | PASS |
| 3 | `RoughnessMapGChannelChangesSpecularHighlight` | `mr_smooth(G=38)` vs `mr_rough(G=242)` 高光峰值差 >40 | PASS |
| 4 | `MetallicMapBChannelChangesReflection` | `mr_smooth(B=0)` vs `mr_metal(B=255)` 纯环境光下漫反射差；金属直接高光响应 | PASS |
| 5 | `AOMapAffectsAmbientAndCombinesWithSSAO` | `ao_full(R=255)` vs `ao_dark(R=40)` 几何像素均值差 >20；开启 SSAO 后不提亮、不重复遮蔽 | PASS |
| 6 | `EmissiveMapParticipatesInHDRBeforeToneMapping` | `EmissiveIntensity` 2.0 vs 6.0 在 ACES 后仍有显著亮度差，证明无提前 `saturate` | PASS |
| 7 | `ForwardAndDeferredAgreeWithinTolerance` | 6 组材质组合的 Forward/Deferred 整图 MeanAbsDiff <6.0 | PASS |
| 8 | `GLTFImporterPreservesAllMapsAndMaterialFlags` | 固定 glTF 2.0 样本验证 5 类贴图、ORM、UVTransform、AlphaMode/Cutoff、DoubleSided、EmissiveFactor、NormalScale | PASS |
| 9 | `ManorEstateSunLightMatchesCascadeShadowConfig` | `cascadeShadows=true` 与 `SunLight.castShadow=true`、`PrimaryDirectionalCastsShadow`、`item.CastShadow` 一致性 | PASS |

## 3. Forward / Deferred 对比测试

使用 `Tools/PBRMaterialCapture` 在相同固定相机/光照/中性 ACES 条件下捕获 6 组材质的 Forward 与 Deferred 图像，整图 MeanAbsDiff：

| 材质组合 | Forward/Deferred MeanAbsDiff |
|---|---|
| `01_basecolor` | 0.010025 |
| `02_basecolor_normal` | 0.017471 |
| `03_basecolor_mr` | 0.012650 |
| `04_basecolor_normal_mr` | 0.013550 |
| `05_full_orm_emissive` | 0.013036 |
| `06_emissive` | 0.004420 |

所有组合误差均远低于 6.0 阈值，实际接近逐像素一致。

## 4. 修改前后材质对照截图

`Docs/RenderAuditFix001/Compare/Before/` 与 `After/` 分别由同一 `AetherPBRMaterialCapture` 工具在修复前（HEAD）与修复后（当前工作树）编译运行生成，每个组合各有 `_deferred.png` 与 `_forward.png`：

- 修复前：`03..06` 与 `01/02` 几乎完全相同，证明 MR / AO / Emissive 贴图未参与着色。
- 修复后：`03/04` 出现 G 通道控制的锐利高光，`05` 呈现 ORM + Emissive HDR 高亮，`06` 呈现纯 Emissive 发光；棋盘格 BaseColor 与法线扰动同步正确。

详见图文说明：`BeforeAfterComparison.md`。

## 5. Debug / Release 编译与全量回归

| 项目 | 结果 |
|---|---|
| Release 全量编译 | 0 error / 0 编译 warning（仅第三方 Assimp CMake policy 提示） |
| Release CTest | **516/516 PASS** |
| Debug 全量编译 | 0 error / 0 编译 warning |
| Debug CTest | **516/516 PASS** |
| 关键 GPU 子集复测（最终工作树） | PASS |

## 6. 交付文件清单

- `Docs/RenderAuditFix001/MaterialPipelineChain.md`（完整材质调用链图）
- `Docs/RenderAuditFix001/Compare/Before/*.png`、`After/*.png`（修改前后材质对照截图）
- `Docs/RenderAuditFix001/GLTFImporterReport.md`
- `Docs/RenderAuditFix001/PBRShaderReport.md`
- `Docs/RenderAuditFix001/TextureImporterReport.md`
- `Docs/RenderAuditFix001/RenderQualityBaselineAndShadowReport.md`
- `Docs/RenderAuditFix001/GPUIntegrationTestReport.md`
- `Docs/RenderAuditFix001/BeforeAfterComparison.md`
- `RenderQualityBaseline.json`
- `Tests/IntegrationTests/PBRTextureChainRenderTests.cpp`
- `Tools/GeneratePBRTestAssets.py`、`Tests/TestAssets/PBR/*`
- `Tools/PBRMaterialCapture/main.cpp`
