#pragma once

#include <cstdint>
#include <memory>
#include <string>

#include "RHI/RHIDescriptor.h"
#include "RHI/RHIDevice.h"
#include "RHI/RHIFence.h"
#include "RHI/RHITexture.h"

namespace Aether::RHI { class RHICommandQueue; class RHIContext; }

namespace Aether::Renderer
{

// GPU-resident R8G8B8A8 2D texture with a shader-visible SRV. Base-color
// textures opt into R8G8B8A8_UNORM_SRGB so hardware decodes sRGB PNG bytes to
// linear albedo; normal / metallic-roughness data textures stay linear UNORM.
class Texture2D
{
public:
    bool Initialize(
        RHI::RHIDevice& device,
        RHI::RHICommandQueue& queue,
        RHI::RHIFence& fence,
        uint32_t width,
        uint32_t height,
        const uint8_t* rgbaPixels,
        uint64_t pixelByteCount,
        const char* debugName = nullptr,
        RHI::RHIContext* context = nullptr,
        bool srgb = false);
    void Shutdown();

    bool IsInitialized() const
    {
        return m_texture != nullptr && m_srvHeap != nullptr && m_srv.Valid;
    }
    uint32_t GetWidth() const { return m_texture ? m_texture->GetWidth() : 0; }
    uint32_t GetHeight() const { return m_texture ? m_texture->GetHeight() : 0; }
    RHI::RHITexture& GetTexture() const { return *m_texture; }
    RHI::RHIDescriptorHeap& GetSRVHeap() const { return *m_srvHeap; }
    const RHI::RHIDescriptorHandle& GetSRV() const { return m_srv; }

private:
    std::unique_ptr<RHI::RHITexture> m_texture;
    std::unique_ptr<RHI::RHIDescriptorHeap> m_srvHeap;
    RHI::RHIDescriptorHandle m_srv;
};

} // namespace Aether::Renderer
