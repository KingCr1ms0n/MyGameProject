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

## Planned

PBR 地形多层 splatmap 混合、植被次表面散射与风动画、水体反射折射，见 `Docs/PlannedFeatures.md`。
