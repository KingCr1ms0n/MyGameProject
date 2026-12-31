# RENDER-AUDIT-FIX-001 — Texture Importer 修改报告

## 1. 修改文件

- `Engine/Resource/Import/TextureImporter.cpp`
- `Engine/Renderer/Texture/Texture2D.cpp`
- `Engine/RHI/RHITypes.h`
- `Engine/RHI/D3D12/Pipeline/D3D12Pipeline.cpp`
- `Engine/Renderer/Material/PBRMaterial.cpp`
- `Engine/Renderer/PostProcess/ModernPipeline.cpp`

## 2. sRGB / Linear 语义

| 贴图类型 | 语义 | GPU 格式 | 是否做 sRGB↔Linear 像素转换 |
|---|---|---|---|
| BaseColor | sRGB | `R8G8B8A8_UNORM_SRGB` | 解码/上传阶段不做转换，由 GPU 硬件采样自动解码 |
| Emissive | sRGB | `R8G8B8A8_UNORM_SRGB` | 同上 |
| Normal | Linear | `R8G8B8A8_UNORM` | 禁止任何 sRGB 转换 |
| Metallic-Roughness | Linear | `R8G8B8A8_UNORM` | 禁止任何 sRGB 转换 |
| AO / ORM | Linear | `R8G8B8A8_UNORM` | 禁止任何 sRGB 转换 |

`TextureImporter` 通过 DirectXTex / WIC 解码 PNG / JPEG / BMP / TIFF，并支持 DDS magic 检测与 `LowerExtension` 大小写兼容。统一输出紧打包 RGBA8，不嵌入任何颜色空间转换。

## 3. Mipmap 生成与上传

`Texture2D::Initialize` 重写为完整 mip 链：

1. `BuildMipChain()` 生成 2 的幂次递减 mip（直至 1×1），每行按 256 字节对齐。
2. **sRGB 贴图**：先 `SrgbToLinear` 转线性光，做 2×2 box-filter，再 `LinearToSrgb` 转回 sRGB，避免 mip 降采样变暗。
3. **Linear 数据贴图**：直接线性 box-filter，保持 Normal/MR/AO 数值不变。
4. `textureDesc.MipLevels = mips.size()`，单上传缓冲按 mip 偏移依次调用 `CopyBufferToTexture(..., subresourceIndex=i, sourceOffset=mips[i].OffsetInBytes)`。
5. 同步与异步（copy queue）两条上传路径均上传完整 mip 链。

## 4. 各向异性过滤与 Sampler

- `RHIStaticSamplerDesc` 新增 `MaxAnisotropy = 1`。
- `D3D12Pipeline::ToNativeFilter` 在 `maxAnisotropy > 1` 时返回 `D3D12_FILTER_ANISOTROPIC`，`native.MaxAnisotropy = sampler.Comparison ? 0 : sampler.MaxAnisotropy`。
- `PBRMaterial` 与 `ModernPipeline` 的 GBuffer / Foliage 根签名均新增 `s6` 各向异性 8x 线性 Wrap 采样器，供 `EvaluatePBRMaps` 的 `g_MaterialSampler` 使用。
- 法线贴图继续使用 `s0` 线性 Clamp；BRDF LUT 用 `s2`；阴影比较用 `s3`；深度用 `s5`。

## 5. 缓存键修复（Sprint 001 遗留）

`SceneRenderer` 贴图缓存键为 `(AssetId.GetHash() << 1) | (srgb ? 1 : 0)`，避免同一 AssetId 以 sRGB 与 Linear 两种语义加载时串用。

## 6. 验证

- `PBRTextureChainRender.*` 7 项 GPU 测试证明 5 类贴图（含各自 sRGB/Linear 语义）真实改变像素输出。
- `Stage7ModernPipeline.DeferredGBufferAndLightingRenderScene` 及全部 Golden Baseline 回归通过。
