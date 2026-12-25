#pragma once

#include <cstdint>
#include <memory>
#include <vector>

#include "Core/Math/Vector3.h"
#include "RHI/RHIDescriptor.h"
#include "RHI/RHIDevice.h"
#include "RHI/RHIFence.h"
#include "RHI/RHITexture.h"

namespace Aether::RHI { class RHICommandQueue; }

namespace Aether::Renderer
{

// GPU-resident HDR (R16G16B16A16_FLOAT) 6-face cube texture with a
// D3D12_SRV_DIMENSION_TEXTURECUBE shader-visible SRV. Faces are ordered
// +X, -X, +Y, -Y, +Z, -Z, matching the DirectX cube-map convention.
// Upload is synchronous at initialization so staging resources can be freed
// immediately after the fence completes.
class EnvironmentMap
{
public:
    struct SkyParams
    {
        Math::Vector3 SunDirection{ 0.35f, 0.45f, 0.82f };
        float SunIntensity = 6.0f;
        float SkyIntensity = 1.0f;
    };

    // rgba16fFaces holds 6 tightly packed faceSize x faceSize RGBA16F faces
    // (6 * faceSize * faceSize * 4 half floats).
    bool Initialize(
        RHI::RHIDevice& device,
        RHI::RHICommandQueue& queue,
        RHI::RHIFence& fence,
        uint32_t faceSize,
        const uint16_t* rgba16fFaces,
        uint64_t halfFloatCount,
        const char* debugName = nullptr);
    void Shutdown();

    bool IsInitialized() const
    {
        return m_texture != nullptr && m_srvHeap != nullptr && m_srv.Valid;
    }
    uint32_t GetFaceSize() const { return m_faceSize; }
    RHI::RHITexture& GetTexture() const { return *m_texture; }
    RHI::RHIDescriptorHeap& GetSRVHeap() const { return *m_srvHeap; }
    const RHI::RHIDescriptorHandle& GetSRV() const { return m_srv; }

    // Maps cube face index and normalized face coordinates (u, v in [-1, 1],
    // v = +1 at the top of the face) to a world-space direction.
    static Math::Vector3 FaceDirection(uint32_t face, float u, float v);

    // Converts a float to IEEE 754 binary16 bits for procedural HDR uploads.
    static uint16_t FloatToHalf(float value);

    // Generates a seamless, linear HDR sky with a horizon gradient, ground
    // hemisphere and a bright sun disk in the requested direction.
    static std::vector<uint16_t> CreateProceduralSky(
        uint32_t faceSize, const SkyParams& params = {});

private:
    std::unique_ptr<RHI::RHITexture> m_texture;
    std::unique_ptr<RHI::RHIDescriptorHeap> m_srvHeap;
    RHI::RHIDescriptorHandle m_srv;
    uint32_t m_faceSize = 0;
};

} // namespace Aether::Renderer
