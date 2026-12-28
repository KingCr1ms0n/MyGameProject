#pragma once

#include <cstdint>
#include <memory>
#include <vector>

#include "RHI/RHITypes.h"

namespace Aether::RHI
{

class RHIBuffer;
class RHICommandList;
class RHICommandQueue;
class RHIDescriptorHeap;
class RHIFence;
class RHITexture;
class RHIRayTracingScene;
class RHIRayTracingPipeline;

// One triangle mesh in a ray tracing BLAS. Vertex layout matches Mesh::kVertexStrideInBytes
// (POSITION at offset 0, 3 x float). Indices are 32-bit unsigned.
struct RHIRayTracingGeometryDesc
{
    RHIBuffer* VertexBuffer = nullptr;
    RHIBuffer* IndexBuffer = nullptr;
    uint32_t VertexCount = 0;
    uint32_t IndexCount = 0;
    uint32_t VertexStrideInBytes = 32;
    RHIFormat VertexFormat = RHIFormat::R32G32B32_FLOAT;
    RHIFormat IndexFormat = RHIFormat::R32_UINT;
    // Index into the per-instance material buffer uploaded by the renderer.
    uint32_t MaterialIndex = 0;
};

// A single instance in the top-level acceleration structure. The transform is
// row-major with row-vector convention (v' = v * M), matching Matrix4x4.
struct RHIRayTracingInstanceDesc
{
    float Transform[16]{};
    uint32_t GeometryIndex = 0;
    uint32_t InstanceId = 0;
};

struct RHIRayTracingSceneDesc
{
    std::vector<RHIRayTracingGeometryDesc> Geometries;
    std::vector<RHIRayTracingInstanceDesc> Instances;
};

struct RHIRayTracingSceneStats
{
    uint32_t BlasBuildCount = 0;
    uint32_t BlasReuseCount = 0;
    uint32_t TlasUpdateCount = 0;
};

class RHIRayTracingScene
{
public:
    virtual ~RHIRayTracingScene() = default;
    RHIRayTracingScene() = default;
    RHIRayTracingScene(const RHIRayTracingScene&) = delete;
    RHIRayTracingScene& operator=(const RHIRayTracingScene&) = delete;

    virtual uint32_t GetGeometryCount() const = 0;
    virtual uint32_t GetInstanceCount() const = 0;

    // Updates instance transforms in place without rebuilding any BLAS.
    // Returns false when the instance count or geometry mapping changed, in
    // which case the caller must create a new scene (BLASes are still reused
    // through the device-level cache).
    virtual bool UpdateInstances(const std::vector<RHIRayTracingInstanceDesc>& instances) = 0;
    virtual RHIRayTracingSceneStats GetStats() const = 0;
};

// DXIL library compiled with a ray tracing target (lib_6_3 or newer). The
// ray generation shader uses inline RayQuery traces, so no separate hit/miss
// exports or hit-group table entries are required.
struct RHIRayTracingPipelineDesc
{
    std::vector<uint8_t> LibraryBytecode;
    const char* RayGenEntry = "RayGen";
    uint32_t MaxRecursionDepth = 1;
};

class RHIRayTracingPipeline
{
public:
    virtual ~RHIRayTracingPipeline() = default;
    RHIRayTracingPipeline() = default;
    RHIRayTracingPipeline(const RHIRayTracingPipeline&) = delete;
    RHIRayTracingPipeline& operator=(const RHIRayTracingPipeline&) = delete;

    virtual bool IsValid() const = 0;
};

// Name-based binding contract shared with RayTracing.hlsl:
//   b0 : RayTracingConstants (root CBV)
//   t0 : GBuffer0 (albedo.rgb, metallic)
//   t1 : GBuffer1 (world normal.xyz, roughness)
//   t2 : Depth (D32_FLOAT)
//   t3 : HDR (deferred lighting result)
//   t4 : TLAS (raytracing acceleration structure SRV)
//   t5 : RTMaterial structured buffer
//   u0 : Output (R16G16B16A16_FLOAT UAV)
struct RHIRayTracingBindings
{
    RHITexture* GBuffer0 = nullptr;
    RHITexture* GBuffer1 = nullptr;
    RHITexture* Depth = nullptr;
    RHITexture* HDR = nullptr;
    RHITexture* Output = nullptr;
    RHIRayTracingScene* Scene = nullptr;
    RHIBuffer* MaterialBuffer = nullptr;
};

struct RHIRayTracingDispatchDesc
{
    RHIRayTracingPipeline* Pipeline = nullptr;
    RHIDescriptorHeap* DescriptorHeap = nullptr;
    uint32_t DescriptorOffset = 0;
    RHIBuffer* Constants = nullptr;
    RHIRayTracingBindings Bindings;
    uint32_t Width = 0;
    uint32_t Height = 0;
    uint32_t FrameIndex = 0;
    bool RebuildTLAS = false;
};

// Backend-neutral ray tracing service owned by RHIDevice. When DXR is
// unavailable CreateRayTracing() returns nullptr and the renderer falls back
// to its raster pipeline without side effects.
class RHIRayTracing
{
public:
    virtual ~RHIRayTracing() = default;
    RHIRayTracing() = default;
    RHIRayTracing(const RHIRayTracing&) = delete;
    RHIRayTracing& operator=(const RHIRayTracing&) = delete;

    virtual bool IsSupported() const = 0;
    virtual uint32_t GetTier() const = 0;
    virtual std::unique_ptr<RHIRayTracingScene> CreateScene(
        const RHIRayTracingSceneDesc& desc,
        RHICommandQueue& queue) = 0;
    virtual std::unique_ptr<RHIRayTracingPipeline> CreatePipeline(
        const RHIRayTracingPipelineDesc& desc) = 0;
    virtual bool Dispatch(
        RHICommandList& commandList,
        const RHIRayTracingDispatchDesc& desc) = 0;
};

} // namespace Aether::RHI
