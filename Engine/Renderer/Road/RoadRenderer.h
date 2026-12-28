#pragma once

#include <cstdint>
#include <memory>
#include <vector>

#include "Core/Math/Matrix4x4.h"
#include "Core/Math/Vector2.h"
#include "Core/Math/Vector4.h"
#include "Renderer/Shader/ShaderCompiler.h"
#include "RHI/RHICommandList.h"
#include "RHI/RHIDevice.h"
#include "RHI/RHIPipeline.h"
#include "RHI/RHITypes.h"

namespace Aether::Renderer
{

// Matches Road.hlsl RoadConstants (128 bytes).
struct RoadConstants
{
    Math::Matrix4x4 ViewProjection;
    Math::Vector4 CameraParams; // xyz = camera position, w = time seconds
    Math::Vector4 SunParams;    // xyz = direction toward sun, w = intensity
    Math::Vector4 RoadParams;   // x = materialBlend, y = shoulderEnabled, z = conformBias, w = tileMeters
    Math::Vector4 FogParams;    // xyz = fog color, w = fog density
};
static_assert(sizeof(RoadConstants) == 128, "RoadConstants layout mismatch");

// Renderer-side road vertex contract (48-byte layout matching Road.hlsl and
// World::RoadVertex). Kept in Aether::Renderer to avoid introducing
// Aether::World into legacy translation units.
struct RoadSurfaceVertex
{
    Math::Vector3 Position{ 0.0f, 0.0f, 0.0f };
    float EdgeMask = 0.0f;
    Math::Vector3 Normal{ 0.0f, 1.0f, 0.0f };
    float ShoulderMask = 0.0f;
    Math::Vector2 UV{ 0.0f, 0.0f };
    float SurfaceType = 0.0f;
    float CutFill = 0.0f;
};
static_assert(sizeof(RoadSurfaceVertex) == 48, "RoadSurfaceVertex layout mismatch");

struct RoadSurfaceMesh
{
    std::vector<RoadSurfaceVertex> Vertices;
    std::vector<uint32_t> Indices;

    bool IsEmpty() const noexcept { return Indices.empty(); }
};

// OW-015 GPU-side road ribbon renderer. Uploads cell-streamed conformed road
// geometry into dynamic vertex/index buffers and draws through Road.hlsl with
// depth testing/writing so the road never interpenetrates the terrain.
class RoadRenderer
{
public:
    bool Initialize(RHI::RHIDevice& device,
        ShaderCompiler& compiler,
        const char* shaderPath,
        RHI::RHIFormat colorFormat,
        RHI::RHIFormat depthFormat);
    void Shutdown() noexcept;
    bool IsInitialized() const noexcept { return m_pipeline != nullptr; }

    bool Upload(const RoadSurfaceMesh& mesh);
    bool HasGeometry() const noexcept { return m_indexCount > 0u; }
    uint32_t GetTriangleCount() const noexcept { return m_indexCount / 3u; }

    void SetConstants(uint32_t frameIndex, const RoadConstants& constants);
    void Draw(RHI::RHICommandList& commandList, uint32_t frameIndex);

private:
    RHI::RHIDevice* m_device = nullptr;
    std::unique_ptr<RHI::RHIRootSignature> m_rootSignature;
    std::unique_ptr<RHI::RHIPipelineState> m_pipeline;
    std::unique_ptr<RHI::RHIBuffer> m_vertexBuffer;
    std::unique_ptr<RHI::RHIBuffer> m_indexBuffer;
    std::vector<std::unique_ptr<RHI::RHIBuffer>> m_constants;
    uint32_t m_vertexCapacity = 0;
    uint32_t m_indexCapacity = 0;
    uint32_t m_indexCount = 0;
};

} // namespace Aether::Renderer
