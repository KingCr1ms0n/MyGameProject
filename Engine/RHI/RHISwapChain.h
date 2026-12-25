#pragma once

#include <cstdint>

#include "RHI/RHITypes.h"

namespace Aether::RHI
{

class RHITexture;

class RHISwapChain
{
public:
    virtual ~RHISwapChain() = default;
    RHISwapChain() = default;
    RHISwapChain(const RHISwapChain&) = delete;
    RHISwapChain& operator=(const RHISwapChain&) = delete;

    // Caller must wait for GPU completion before resizing.
    virtual bool Resize(uint32_t width, uint32_t height) = 0;
    virtual bool Present(uint32_t syncInterval = 1) = 0;

    virtual uint32_t GetCurrentBackBufferIndex() = 0;
    virtual RHITexture& GetBackBuffer(uint32_t index) = 0;
    virtual RHIDescriptorHandle GetBackBufferView(uint32_t index) = 0;

    virtual uint32_t GetWidth() const = 0;
    virtual uint32_t GetHeight() const = 0;
    virtual uint32_t GetBufferCount() const = 0;
    virtual RHIFormat GetFormat() const = 0;
};

} // namespace Aether::RHI
