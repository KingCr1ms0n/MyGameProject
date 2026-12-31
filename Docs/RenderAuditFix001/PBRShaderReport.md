# RENDER-AUDIT-FIX-001 — PBR Shader 修改报告

## 1. 修改文件

- `Engine/Renderer/Shaders/PBR.hlsl`
- `Engine/Renderer/Shaders/GBuffer.hlsl`
- `Engine/Renderer/Shaders/GBufferInstanced.hlsl`
- `Engine/Renderer/Shaders/DeferredLighting.hlsl`

## 2. `PBRMaterialConstants`（b2）布局

从 64 字节扩展到 112 字节（C++ 侧分配 256 字节对齐 CBV）：

| 偏移 | HLSL 字段 | 说明 |
|---|---|---|
| 0 | `g_BaseColorFactor` | 线性基础色 / 金属 F0 |
| 16 | `g_PBRParams` | x=Metallic, y=Roughness, z=AO, w=EmissiveIntensity |
| 32 | `g_EmissiveColor` | 线性自发光色 |
| 48 | `g_NormalParams` | x=NormalStrength, y=HasNormalMap, z=unused, w=HasBaseColorMap |
| 64 | `g_TextureFlags` | x=HasMR, y=HasOcclusion, z=HasEmissive, w=CombinedORM |
| 80 | `g_UVTransform` | xy=平移, zw=缩放 |
| 96 | `g_AlphaParams` | x=AlphaCutoff, y=AlphaMode, z=UVRotation, w=OcclusionStrength |

## 3. 共享材质求值函数

### 3.1 `EvaluatePBRMaps(rawUV, vertexColor, ...)`

- `ApplyUVTransform`：按 `UVRotation` 围绕 (0.5,0.5) 旋转，再乘缩放、加平移。
- BaseColor：`g_NormalParams.w > 0.5` 时采样 `g_BaseColorMap(t8)`，与 `g_BaseColorFactor * g_BaseColor * vertexColor` 相乘。
- **Metallic-Roughness**：`g_TextureFlags.x > 0.5` 时读取 `g_MetallicRoughnessMap(t9).gb`，`roughness *= mr.x`（**G = Roughness**）、`metallic *= mr.y`（**B = Metallic**），再 clamp 到 `[0.045, 1]` 与 `[0,1]`。
- **AO**：`ao = g_PBRParams.z`，若 `CombinedORM` 则从 `g_MetallicRoughnessMap.r` 读取，否则从 `g_OcclusionMap(t10).r` 读取，用 `OcclusionStrength` 混合；SSAO 只在 `DeferredLighting.hlsl` 再乘，避免双重遮蔽。
- **Emissive**：`g_EmissiveColor.rgb * g_PBRParams.w * g_EmissiveMap(t11).rgb`，直接进入 HDR 辐射度。
- **AlphaMode**：`MASK` 时 `clip(alpha - g_AlphaParams.x)`。

### 3.2 `ApplyTangentSpaceNormal(geometricNormal, tangent, bitangent, uv)`

- 采样 `g_NormalMap(t0)`，`encoded * 2 - 1`，XY 乘 `NormalStrength * NormalScale`。
- 对切线 `T` 相对法线 `N` 正交化；若退化则构造稳定切线。
- 用 `cross(N,T)` 与 `dot(bitangent, crossNT)` 确定副切线符号，输出 `normalize(T*x + B*y + N*z)`。

## 4. 前向 HDR 提前饱和修复

`PBR.hlsl::PSMain` 原来对输出做 `saturate`，导致 Emissive > 1.0 的高亮在 ACES Tone Mapping 前被截断，`EmissiveIntensity=2.0` 与 `6.0` 输出完全相同。现直接返回：

```hlsl
return float4(direct + ambient + emissive, alpha);
```

## 5. 前向 / 延迟一致性

`GBuffer.hlsl` 与 `GBufferInstanced.hlsl` 改为调用同一组 `EvaluatePBRMaps` / `ApplyTangentSpaceNormal`，输出：

- `RT0 AlbedoMetallic = float4(albedo, metallic)`
- `RT1 NormalRoughness = float4(N, roughness)`
- `RT2 EmissiveAO = float4(emissive, ao)`

`GBufferInstanced.hlsl` 的顶点侧实例缓冲移至 `t12..t14`，避免与像素侧 `t0..t11` 冲突。

`DeferredLighting.hlsl` 定义 `AETHER_DEFERRED_LIGHTING_PS` 后 include `PBR.hlsl`，共享 BRDF / IBL / Shadow 数学，`ambientOcclusion = ao * ssao`。`PBR.hlsl` 的 `PSMain` 受 `#ifndef AETHER_DEFERRED_LIGHTING_PS` 保护，避免 include 时重复编译前向入口。

## 6. 根描述符表绑定修复（关键）

`PBRMaterial::kMaterialTextureCount` 从 9 扩展到 12（`t0..t11`），新增 `s6` 各向异性 8x 采样器。

逐物体绑定槽位统一为：

- `t0` = Normal
- `t8` = BaseColor
- `t9` = MetallicRoughness
- `t10` = Occlusion
- `t11` = Emissive

共享槽位 `t1`..`t7`（Irradiance / Prefiltered / BRDFLUT / Shadow / CSM / PointShadow / ContactShadow）不再被逐物体循环覆盖。修复覆盖 `Renderer::Render`、`ModernPipeline::DrawGBuffer`、`ModernPipeline::DrawInstancedFoliage` 三处。

## 7. 无硬编码材质参数

所有材质数值均来自 `PBRMaterialConstants` 与贴图采样；测试与截图工具不修改任何 shader 常量。
