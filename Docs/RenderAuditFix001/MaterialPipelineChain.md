# RENDER-AUDIT-FIX-001 — 完整 PBR 材质调用链图

版本：V1.0  
日期：2026-12-31  
范围：glTF 导入 → 资源序列化 → 场景解析 → GPU 贴图上传 → 描述符绑定 → Shader 采样 → 前向/延迟光照输出

## 1. 端到端调用链（Mermaid）

```mermaid
flowchart TD
    A["glTF 2.0 文件 / 内存缓冲"] --> B["GLTFImporter::ImportFile / ImportFromMemory"]
    B --> B1["Assimp 读取<br/>Triangulate | GenSmoothNormals |<br/>CalcTangentSpace | JoinIdenticalVertices |<br/>ConvertToLeftHanded"]
    B1 --> C["GLTFImporter::ConvertScene → ConvertMaterial"]
    C --> C1["5 类贴图槽别名探测<br/>BASE_COLOR / DIFFUSE<br/>NORMALS / NORMAL_CAMERA<br/>METALNESS / DIFFUSE_ROUGHNESS<br/>AMBIENT_OCCLUSION / LIGHTMAP<br/>EMISSIVE / EMISSION_COLOR"]
    C --> C2["glTF 专用属性<br/>AI_MATKEY_GLTF_ALPHAMODE<br/>AI_MATKEY_GLTF_ALPHACUTOFF<br/>AI_MATKEY_GLTF_TEXTURE_SCALE<br/>$tex.file.strength / AI_MATKEY_UVTRANSFORM"]
    C1 --> D["ImportedMaterialData<br/>5 路径 + 标量 + UVTransform +<br/>AlphaMode / AlphaCutoff / CombinedORM"]
    C2 --> D

    D --> E["MaterialResource::FromImported"]
    E --> F["SceneSerializer::MaterialToJson / ReadMaterial<br/>RegisterMaterialTextures（5 类贴图键）"]
    F --> G["SceneRenderer::ResolveMaterial<br/>+ ResolveTexture(id, srgb)"]
    G --> G1["sRGB: BaseColor / Emissive"]
    G --> G2["Linear: Normal / MR / AO"]
    G1 --> H["PBRMaterialDesc"]
    G2 --> H

    T1["TextureImporter<br/>DirectXTex / WIC<br/>PNG / JPEG / BMP / TIFF / DDS<br/>不做 sRGB↔Linear 转换"] --> T2["Texture2D::Initialize<br/>sRGB → R8G8B8A8_UNORM_SRGB<br/>Linear → R8G8B8A8_UNORM<br/>线性光 sRGB mip 降采样<br/>完整 mip 链上传 + 各向异性 8x"]
    T2 --> T3["RHIDescriptorHeap SRV"]

    H --> I["PBRMaterial::Initialize"]
    I --> I1["根签名：b0/b1/b2 +<br/>12 个像素 SRV 表 t0..t11 +<br/>7 个静态采样器 s0..s6"]
    I --> I2["PBRMaterialConstants 112B<br/>（256B 对齐 CBV）"]
    I2 --> I3["SetParameters 写入<br/>BaseColorFactor / Params / EmissiveColor /<br/>NormalParams / TextureFlags / UVTransform / AlphaParams"]

    T3 --> J["GPU 描述符绑定（逐物体）"]
    I1 --> J
    J --> J1["Renderer::Render（前向/兼容）"]
    J --> J2["ModernPipeline::DrawForwardGeometry（HDR 前向）"]
    J --> J3["ModernPipeline::DrawGBuffer（延迟 GBuffer）"]
    J --> J4["ModernPipeline::DrawInstancedFoliage（植被实例化）"]

    J1 --> K["共享槽位 t1..t7<br/>t1 Irradiance / t2 Prefiltered / t3 BRDFLUT<br/>t4 Shadow / t5 CSM / t6 PointShadow / t7 ContactShadow"]
    J --> L["逐物体槽位<br/>t0 Normal<br/>t8 BaseColor<br/>t9 MetallicRoughness<br/>t10 Occlusion<br/>t11 Emissive"]

    K --> M["PBR.hlsl"]
    L --> M
    I3 --> M
    M --> M1["ApplyUVTransform<br/>平移 / 旋转 / 缩放"]
    M --> M2["EvaluatePBRMaps<br/>G=Roughness, B=Metallic<br/>R=AO（ORM 或独立 AO）<br/>AlphaMode MASK clip<br/>Emissive 参与 HDR"]
    M --> M3["ApplyTangentSpaceNormal<br/>T/B 正交化 + bitangent sign"]
    M1 --> M2

    M2 --> N1["PBR.hlsl::PSMain（前向）<br/>GGX + Smith + Fresnel + IBL<br/>linear HDR → Stage7 ACES"]
    M3 --> N1
    M2 --> N2["GBuffer.hlsl / GBufferInstanced.hlsl<br/>RT0=(albedo, metallic)<br/>RT1=(normal, roughness)<br/>RT2=(emissive, ao)"]
    M3 --> N2
    N2 --> N3["DeferredLighting.hlsl<br/>ambientOcclusion = materialAO * SSAO<br/>HDR → Stage7 ACES"]
    N1 --> O["最终画面"]
    N3 --> O
```

## 2. 贴图通道与语义约定

| 贴图 | glTF 源 | Assimp 槽位（探测顺序） | 引擎槽位 | GPU 格式 | 采样通道与语义 |
|---|---|---|---|---|---|
| BaseColor | `pbrMetallicRoughness.baseColorTexture` | `BASE_COLOR` → `DIFFUSE` | `t8` | `R8G8B8A8_UNORM_SRGB` | RGB × `BaseColorFactor` × `Object.BaseColor` × VertexColor；A 用于 AlphaMode |
| Normal | `normalTexture` | `NORMALS` → `NORMAL_CAMERA` | `t0` | `R8G8B8A8_UNORM` | 切线空间 `encoded*2-1`，XY × `NormalStrength*NormalScale`，T/B 正交化 |
| Metallic-Roughness | `pbrMetallicRoughness.metallicRoughnessTexture` | `METALNESS` → `DIFFUSE_ROUGHNESS` | `t9` | `R8G8B8A8_UNORM` | **G = Roughness、B = Metallic**；分别乘 `RoughnessFactor` / `MetallicFactor` |
| AO / ORM | `occlusionTexture`（可与 MR 同图） | `AMBIENT_OCCLUSION` → `LIGHTMAP` | `t10`（或复用 `t9`） | `R8G8B8A8_UNORM` | **R = AO**；`CombinedORM` 时从 `t9.r` 读取；再与 `OcclusionStrength` 混合 |
| Emissive | `emissiveTexture` | `EMISSIVE` → `EMISSION_COLOR` | `t11` | `R8G8B8A8_UNORM_SRGB` | RGB × `EmissiveColor` × `EmissiveIntensity`，直接进入 HDR |

## 3. 关键修复要点

1. **逐物体根描述符表索引**：前向、延迟 GBuffer、植被实例化三条路径此前把 5 张贴图绑定到 `t0..t4`，踩掉了 `t1/t2`（IBL Cubemap）与 `t3/t4`（BRDF LUT / ShadowMap），并导致 `t8..t11` 始终为白色占位。现统一为 `t0 = Normal`、`t8..t11 = BaseColor/MR/AO/Emissive`，共享槽位 `t1..t7` 不再被覆盖。
2. **前向 HDR 提前饱和**：`PBR.hlsl::PSMain` 移除 `saturate`，保留线性 HDR 辐射度至 ACES Tone Mapping。
3. **共享材质求值**：`EvaluatePBRMaps` 与 `ApplyTangentSpaceNormal` 由前向 PSMain 与 GBuffer 共用，确保 Forward/Deferred 输入一致；`DeferredLighting.hlsl` 仅做 `ao * ssao` 组合，避免重复遮蔽。
4. **Assimp 内存导入提示**：`ImportFromMemory` 去掉扩展名前导点并自动识别 GLB/GLTF；同时 `GLTFImporter` 对 5 类贴图逐槽探测并记录缺失项，不静默丢失。
5. **阴影调用链**：`SceneRenderer::BuildFrame` 选主方向光 → `RenderItem::CastShadow` → `Renderer::SetDirectionalLightCastsShadow` → `PrepareShadowPass` / `RenderShadowPass`；`ManorEstate.scene.json` 的 `SunLight.castShadow` 已改为 `true`，与 `cascadeShadows=true` 一致。
