# RENDER-AUDIT-FIX-001 — GLTFImporter 修改报告

## 1. 修改文件

- `Engine/Resource/Import/GLTFImporter.cpp`
- `Engine/Resource/Asset/AssetTypes.h`
- `Engine/Resource/Material/MaterialResource.h/.cpp`
- `Engine/Scene/Serialization/SceneSerializer.cpp`
- `Engine/Renderer/Scene/SceneRenderer.h/.cpp`

## 2. 原问题

1. 仅解析 BaseColor、Normal、MetallicRoughness 三类贴图，Occlusion 与 Emissive 未进入 `ImportedMaterialData` / `MaterialResource` / `SceneSerializer` / `SceneRenderer`。
2. 未读取 glTF 的 Texture Transform、Double Sided、Alpha Mode、Alpha Cutoff、Emissive Strength、Occlusion Strength、Normal Scale 等属性。
3. Assimp 贴图槽位映射依赖单一枚举，某些 glTF2 属性落在兼容别名槽时会被静默丢弃。
4. `ImportFromMemory` 把带前导点的 `".gltf"` 直接传给 `ReadFileFromMemory`，Assimp 合成 `"$$$___magic___$$$..gltf"` 导致 reader 选择失败。

## 3. 修复内容

### 3.1 贴图槽别名显式探测

新增 `ResolveTexturePathWithAliases()`，逐槽尝试并记录缺失项（TRACE 日志），不静默丢失：

| 目标贴图 | Assimp 槽位探测顺序 |
|---|---|
| `BaseColorTexturePath` | `aiTextureType_BASE_COLOR` → `aiTextureType_DIFFUSE` |
| `NormalTexturePath` | `aiTextureType_NORMALS` → `aiTextureType_NORMAL_CAMERA` |
| `MetallicRoughnessTexturePath` | `aiTextureType_METALNESS` → `aiTextureType_DIFFUSE_ROUGHNESS` |
| `OcclusionTexturePath` | `aiTextureType_AMBIENT_OCCLUSION` → `aiTextureType_LIGHTMAP` |
| `EmissiveTexturePath` | `aiTextureType_EMISSIVE` → `aiTextureType_EMISSION_COLOR` |

### 3.2 glTF 专用属性兼容

包含 `<assimp/GltfMaterial.h>`，读取：

- `AI_MATKEY_GLTF_ALPHAMODE` → `MaterialAlphaMode::Opaque / Mask / Blend`
- `AI_MATKEY_GLTF_ALPHACUTOFF` → `AlphaCutoff`
- `AI_MATKEY_GLTF_TEXTURE_SCALE(aiTextureType_NORMALS, 0)` → `NormalScale`
- `AI_MATKEY_UVTRANSFORM(BASE_COLOR/DIFFUSE, 0)` → `UVTransform` / `UVRotation` / `HasUVTransform`
- `$tex.file.strength` + `aiTextureType_LIGHTMAP` → `OcclusionStrength`
- `AI_MATKEY_EMISSIVE_INTENSITY` → `EmissiveIntensity`，`EmissiveFactor = color * intensity`
- `AI_MATKEY_TWOSIDED` → `DoubleSided`
- `CombinedORM = !MetallicRoughnessTexturePath.empty() && MetallicRoughnessTexturePath == OcclusionTexturePath`

### 3.3 数据结构与序列化扩展

`ImportedMaterialData` / `MaterialResource` 新增字段：`EmissiveIntensity`、`OcclusionStrength`、`NormalScale`、`AlphaMode`、`AlphaCutoff`、`UVTransform`、`UVRotation`、`HasUVTransform`、`CombinedORM`、`OcclusionTexturePath`、`EmissiveTexturePath` 及对应运行时 `AssetId`。

`SceneSerializer` 序列化/反序列化上述字段；`RegisterMaterialTextures` 注册 5 类贴图键：`baseColorTexture`、`normalTexture`、`metallicRoughnessTexture`、`occlusionTexture`、`emissiveTexture`。

`SceneRenderer::ResolveMaterial` 按 sRGB 语义解析 5 类贴图，`CombinedORM` 时 AO 复用 MR 贴图。

### 3.4 内存导入扩展名规范化

`ImportFromMemory` 去掉前导 `.`，大写化后在 Assimp 合成文件名中使用；空提示时根据 `"glTF"` 二进制 magic 自动选择 `GLB` / `GLTF`。

## 4. 验证

`PBRTextureChainImport.GLTFImporterPreservesAllMapsAndMaterialFlags` 使用固定 glTF 2.0 样本（带最小三角形网格以触发 Assimp LazyDict 材料加载）验证：

- 5 类贴图路径全部非空
- `CombinedORM == true`
- `AlphaMode == Mask`、`AlphaCutoff == 0.42`、`DoubleSided == true`
- `HasUVTransform == true`、`UVTransform.Z == 2.0`
- `EmissiveFactor.X == 1.0`、`NormalScale == 0.8`
- `MaterialResource::FromImported` 后 5 个 `AssetId` 全部有效
