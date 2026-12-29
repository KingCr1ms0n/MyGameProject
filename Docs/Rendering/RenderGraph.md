# Render Graph

## 结构

`Engine/Renderer/Graph/RenderGraph.h` 提供声明式渲染通道图：

- `RenderPass` 声明读/写资源（颜色、深度、临时 RT、SRV/UAV）与执行回调。
- 编译器按资源读写依赖拓扑排序，自动生成 `ResourceState Barrier`，在通道边界插入过渡，避免手写屏障遗漏。
- `ModernPipeline::BuildRenderGraph` 按 `Stage7Config` 决定插入哪些通道（DeferredLighting、AtmosphereFog、Bloom、TAA、DOF、MotionBlur、SunShafts、RayTracing 等）。

## 资源与屏障

- 后端中立 `RHICommandList::ResourceBarrier` 与 `D3D12CommandList` 实现对应；`D3D12_RESOURCE_STATE_*` 不出现在 Renderer 层。
- 临时资源在 Graph 生命周期内复用；MRT/GBuffer 使用 `RHIFormat::R16G16B16A16_FLOAT` 等 HDR 格式。

## 测试依据

`Tests/UnitTests/Stage7RenderGraphTests.cpp` 覆盖依赖排序与屏障生成；`Tests/IntegrationTests/Stage7ModernPipelineTest.cpp`、`Stage11RenderRegressionTests.cpp` 与 `Stage12OpenWorldRenderTests.cpp` 验证通道组合与 18 张基准图不回归。

## 已实现（Stage 12 扩展）

- `OW-014` 水面 opt-in Pass（`WaterRenderer` + `Water.hlsl`）、`OW-015` 道路 opt-in Pass（`RoadRenderer` + `Road.hlsl`）、`OW-022` Virtual Texture / VRS Tier 1/2 通道（反馈缓冲与能力门控，不支持时静默降级）均已接入 RenderGraph。
- 地形/植被/角色/NPC 复用既有 GBuffer/延迟光照与阴影 pre-pass；`Renderer::kMaxRenderItems` 提升至 128，支持开放世界单帧 76 项以上渲染（`OW-024`）。

## Planned

Mesh Shader / Virtual Geometry 通道，见 `Docs/PlannedFeatures.md`。
