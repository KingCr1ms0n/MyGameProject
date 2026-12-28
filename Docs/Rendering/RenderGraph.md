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

`Tests/UnitTests/Stage7RenderGraphTests.cpp` 覆盖依赖排序与屏障生成；`Tests/IntegrationTests/Stage7ModernPipelineTest.cpp` 与 `Stage11RenderRegressionTests.cpp` 验证通道组合与 9 张基准图不回归。

## Planned

虚拟纹理（Virtual Texture）与 VRS 通道、`OW-010`–`OW-015` 的地形/植被/水体/道路专用 Pass，见 `Docs/PlannedFeatures.md`。
