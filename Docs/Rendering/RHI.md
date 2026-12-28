# 后端中立 RHI

## 设计目标

`AetherRHIInterface` 为纯抽象接口层，不引入任何 D3D12 头文件；`AetherRHID3D12` 提供 Win32/DX12 实现；`AetherRHI` 提供后端工厂与 `RHIContext` 帧编排。

## 核心接口（`Engine/RHI/`）

| 接口 | 职责 |
|---|---|
| `RHIDevice` | 设备创建、能力查询（含 `RaytracingTier`）、Buffer/Texture/DescriptorHeap/Pipeline/Query 创建 |
| `RHICommandQueue` / `RHICommandList` | Direct/Compute/Copy 队列、录制、提交与屏障 |
| `RHIResource` / `RHIBuffer` / `RHITexture` | 资源生命周期与状态转换（`ResourceState Barrier`） |
| `RHIFence` | CPU/GPU 同步点，`GetCompletedValue` / `Signal` / `Wait` |
| `RHISwapChain` | 交换链、Resize、当前 backbuffer |
| `RHIDescriptorHeap` | SRV/RTV/DSV/UAV 描述符分配 |
| `RHIRayTracingScene` | BLAS/TLAS 构建与 `UpdateInstances` 增量更新（OW-007） |
| `RHIComputation` | `CreateComputePipeline`、`DispatchCompute`、`ExecuteIndirectDrawIndexed`、`UavBarrier` |

## `RHIContext` 帧编排

- `kFramesInFlight` 双帧资源、SwapChain Resize、Fence 回收。
- `AsyncUpload(AsyncUploadRequest)`（OW-005）：Copy 队列双槽 CommandList + GPU-side fence wait + `KeepAlive` 持有上传缓冲；Direct 队列在 fence 后执行 `Common -> ShaderResource` 过渡，CPU 不阻塞。
- `DeferRelease` / `FlushDeferredReleases` / `GetCompletedFenceValue`（OW-004）：基于 `FencedReleaseQueue` 按 fence + frame-lag 延迟释放 RHI 资源，避免卸载路径全局 `WaitForGPU()`。
- GPU Timestamp 查询与 `PerformanceStats` 集成。

## 约束

- 所有 GPU 资源在渲染线程创建/销毁；CPU 侧 `AetherResource` 只产生导入数据。
- 资源状态转换必须显式记录，禁止隐式跨队列使用未同步的资源。
- Backend 能力不足时（如 DXR Tier 不支持）特性静默回退到光栅路径。
