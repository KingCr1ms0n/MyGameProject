# 渲染管线

## 路径概览

```
Scene::World ──SceneRenderer::SyncWorld──▶ RenderItem 列表
        │
        ├─ LargeScaleOptimizer（距离/屏幕尺寸剔除、LOD、批处理排序）
        ├─ GpuCulling（视锥/距离/屏幕尺寸剔除 + compact visible indices）
        ├─ Shadow pre-pass（Directional 3 级 CSM + Point Cube Shadow）
        ├─ GBuffer（MRT: Albedo / Normal / MetalRoughAO / Emissive + Depth）
        ├─ DeferredLighting（PBR + IBL + BRDF LUT + PCSS + 接触阴影）
        ├─ RayTracing（可选 DXR inline RayQuery：RTR/RTS + 一次弹跳 GI）
        ├─ AtmosphereFog（Rayleigh/Mie 天空 + 空气透视 + 指数高度体积雾）
        ├─ HDR + Bloom + Tone Mapping(ACES) + Color Grading(split toning)
        ├─ DOF(CoC) + MotionBlur + SunShafts / CSM 遮挡体积光柱
        ├─ TAA + SSAO/GTAO（可配置）
        └─ Present（或回读用于基准图比较）
```

## 关键实现

- `Engine/Renderer/PostProcess/ModernPipeline.{h,cpp}`：管线编排、RenderGraph 注册、Stage 7/11 通道、`Stage7Config` 驱动；高级特性默认 opt-in。
- `Engine/Renderer/Scene/SceneRenderer.{h,cpp}`：把 `Scene::World` 的 `MeshRendererComponent`/`LightComponent`/`TransformComponent` 同步为 `RenderItem`，管理 `PBRMaterial` 与内置网格；支持 `ImportGltfScene`。
- `Engine/Renderer/Graph/RenderGraph.h`：声明式 Pass 依赖与自动 Resource Barrier 编译。
- `Engine/Renderer/Optimization/LargeScaleOptimizer`：Mesh LOD 链、距离/屏幕剔除与批处理排序，输出 `InputCount`/`VisibleCount`/`TrianglesBefore/After`/`DrawCallsBefore/After`。
- `Engine/Renderer/Culling/GpuCulling`：Compute 剔除 + `ExecuteIndirectDrawIndexed` GPU-driven 路径，与 CPU 路径像素一致（MAE=0）。
- `Engine/Renderer/PostProcess/ModernPipeline::UpdateRayTracingScene`：静态 BLAS 缓存 + TLAS 增量更新（OW-007），结构签名排除变换矩阵，仅移动实例时只更新 TLAS。

## 固定场景基准图回归

`Tests/IntegrationTests/AtmosphereGoldenScene.h` 定义分辨率 320×240、10:00 AM 太阳、固定几何/材质/4 帧预热的 10 个机位；`Tests/IntegrationTests/OpenWorldGoldenScene.h` 从 `Content/Scenes/OpenWorldTest.scene.json` 重建开放世界场景并提供 6 个 320×240 + 2 个 1280×720 机位；`Tools/RenderBaseline/main.cpp` 提供 `--capture`/`--compare --preset=<18 项>` 与开放世界 `--perturb=<name>`；`Core/Imaging/ImageDiff` 用 MAE/P95/离群比例判定。

## 已实现（Stage 12 扩展）

Virtual Texture / VRS（`OW-022`）、地形/植被/水体/道路专用通道（`OW-010`–`OW-015`）、植被风动画通道（`OW-013`）、GPU Compute 蒙皮（`OW-021`）与开放世界 8 机位基准图（`OW-024`）均已接入。

## Planned

Mesh Shader / Virtual Geometry，见 `Docs/PlannedFeatures.md`。
