#pragma once

#include <cstdint>
#include <memory>
#include <vector>

#include "Core/Math/Matrix4x4.h"
#include "Core/Math/Vector2.h"
#include "Core/Math/Vector4.h"
#include "Renderer/Shader/ShaderCompiler.h"
#include "RHI/RHICommandList.h"
#include "RHI/RHIDescriptor.h"
#include "RHI/RHIDevice.h"
#include "RHI/RHIPipeline.h"
#include "RHI/RHITypes.h"

namespace Aether::Renderer
{

// Matches Water.hlsl WaterConstants (144 bytes).
struct WaterConstants
{
    Math::Matrix4x4 ViewProjection;
    Math::Vector4 CameraParams; // xyz = camera position, w = time
    Math::Vector4 WaterParams;  // x=reflection, y=refraction, z=foamEnabled, w=shallowDepth
    Math::Vector4 ColorParams;  // xyz = shallow tint, w = deep blend
    Math::Vector4 SunParams;    // xyz = sun direction, w = intensity
    Math::Vector4 ScreenParams; // x=width, y=height, z=waveAnim, w=underwaterTint
};
static_assert(sizeof(WaterConstants) == 144, "WaterConstants layout mismatch");

// Renderer-side water surface contract (48-byte vertex layout matching
// Water.hlsl and World::WaterVertex). Kept inside Aether::Renderer so
// including this header never introduces the Aether::World namespace into
// legacy translation units that use "using namespace Aether::Scene".
struct WaterSurfaceVertex
{
    Math::Vector3 Position{ 0.0f, 0.0f, 0.0f };
    float Depth = 0.0f;
    Math::Vector3 Normal{ 0.0f, 1.0f, 0.0f };
    float Foam = 0.0f;
    Math::Vector2 UV{ 0.0f, 0.0f };
    float WaveHeight = 0.0f;
    float Pad = 0.0f;
};
static_assert(sizeof(WaterSurfaceVertex) == 48, "WaterSurfaceVertex layout mismatch");

struct WaterSurfaceMesh
{
    std::vector<WaterSurfaceVertex> Vertices;
    std::vector<uint32_t> Indices;
    float WaterLevel = 0.0f;
    float TimeSeconds = 0.0f;

    bool IsEmpty() const noexcept { return Indices.empty(); }
};

// OW-014 GPU-side water surface renderer. Uploads Cell-streamed water tiles
// into dynamic vertex/index buffers and draws through the Water.hlsl pipeline
// with scene-color/depth SRVs for screen-space reflection and refraction.
class WaterRenderer
{
public:
    bool Initialize(RHI::RHIDevice& device,
        ShaderCompiler& compiler,
        const char* shaderPath,
        RHI::RHIFormat colorFormat,
        RHI::RHIFormat depthFormat,
        bool depthTestEnabled = true);
    void Shutdown() noexcept;
    bool IsInitialized() const noexcept { return m_pipeline != nullptr; }

    bool Upload(const WaterSurfaceMesh& mesh);
    bool HasGeometry() const noexcept { return m_indexCount > 0u; }
    uint32_t GetTriangleCount() const noexcept { return m_indexCount / 3u; }

    void SetConstants(uint32_t frameIndex, const WaterConstants& constants);
    void Draw(RHI::RHICommandList& commandList, uint32_t frameIndex,
        RHI::RHIDescriptorHeap& srvHeap, uint32_t srvBaseOffset = 0);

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
