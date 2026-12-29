# PBR 材质与光照

## 材质参数

`Engine/Renderer/Material/PBRMaterial.{h,cpp}` 与 `PBRMaterialParams`：

- `BaseColor`（线性 RGBA）、`Metallic`、`Roughness`、`AmbientOcclusion`、`NormalStrength`、`EmissiveIntensity`
- 可选 `BaseColorMap`、`NormalMap`（`Texture2D`），`SetBaseColorTexture` 支持运行时替换贴图并由 `ResourceStreamer` 驱动流式切换。

## BRDF 与 IBL

- Metallic-Roughness Cook-Torrance：GGX 法线分布、Smith 几何项、Schlick Fresnel。
- `EnvironmentMap` + `IBLMap`：DXC GPU 卷积生成辐照度与预过滤环境贴图；`BRDFLUT` 预计算 LUT。
- 法线贴图使用 `Mesh` 切线空间（Tangent/Bitangent），法线变换走 `Matrix4x4::NormalMatrix()` 逆转置。

## 光源与阴影

- `LightComponent` 支持 Directional / Point / Spot。
- 方向光：Shadow Map + 4 级 Cascade Shadow Maps（PCF + 级联边界过渡带混合）、PCSS 可变半影、CSM 遮挡体积光柱。
- 点光：Cube Shadow Map 六面投影；聚光：锥形衰减与阴影。
- Contact Shadow：屏幕空间接触阴影深度预渲染。

## 着色器

`Engine/Renderer/Shaders/` 下 `PBR.hlsl`、`Lighting.hlsl`、`IBL.hlsl`、`BRDFLUT.hlsl`、`Shadow.hlsl`、`CascadeShadow.hlsl`、`PointLightShadow.hlsl`、`ContactShadow.hlsl`，由 DXC 运行时编译。

## 已实现（Stage 12 扩展）

- 地形 4 层 splatmap 顶点色混合由 `Scene::TerrainComponent` 量化高度/权重与 `TerrainHeightfield`/`TerrainChunk` 驱动（`OW-010`/`OW-011`），开放世界集成场景 `OpenWorldGoldenScene.h` 按 splat 权重生成逐顶点色 PBR 地形网格（`OW-024`）。
- 植被风动画/LOD 交叉淡入（`OW-013`）、水体屏幕空间反射/折射与泡沫（`OW-014`）、道路材质混合（`OW-015`）、GPU Compute 蒙皮（`OW-021`）与 Virtual Texture / VRS（`OW-022`）均已接入。

## Planned

植被次表面散射（SSS）、Mesh Shader / Virtual Geometry，见 `Docs/PlannedFeatures.md`。
