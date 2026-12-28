#pragma once

#include <cstdint>

#include "RHI/RHIBuffer.h"
#include "RHI/RHITexture.h"
#include "RHI/RHITypes.h"

namespace Aether::RHI
{

class RHIDescriptorHeap
{
public:
    virtual ~RHIDescriptorHeap() = default;
    RHIDescriptorHeap() = default;
    RHIDescriptorHeap(const RHIDescriptorHeap&) = delete;
    RHIDescriptorHeap& operator=(const RHIDescriptorHeap&) = delete;

    virtual RHIDescriptorHeapType GetType() const = 0;
    virtual uint32_t GetCapacity() const = 0;
    virtual uint32_t GetDescriptorSize() const = 0;

    virtual RHIDescriptorHandle GetCPUHandle(uint32_t index) const = 0;
    virtual RHIDescriptorHandle GetGPUHandle(uint32_t index) const = 0;

    // Views are written into an explicit slot; all of these return a handle
    // whose Valid flag is false when the slot or resource is invalid.
    // arrayIndex selects a single face/slice of a 2D array or cube texture.
    virtual RHIDescriptorHandle CreateRenderTargetView(
        RHITexture& texture, uint32_t index, uint32_t mipLevel = 0,
        uint32_t arrayIndex = 0) = 0;
    virtual RHIDescriptorHandle CreateDepthStencilView(
        RHITexture& texture, uint32_t index, uint32_t arrayIndex = 0) = 0;
    // mipLevels == 0 selects all remaining mips starting at mostDetailedMip.
    virtual RHIDescriptorHandle CreateShaderResourceView(
        RHITexture& texture, uint32_t index,
        uint32_t mostDetailedMip = 0, uint32_t mipLevels = 0) = 0;
    virtual RHIDescriptorHandle CreateConstantBufferView(
        RHIBuffer& buffer, uint32_t index,
        uint64_t offsetInBytes = 0, uint64_t sizeInBytes = 0) = 0;
    // Structured buffer SRV starting at firstElement (elementCount == 0 selects all).
    virtual RHIDescriptorHandle CreateStructuredBufferSRV(
        RHIBuffer& /*buffer*/, uint32_t /*index*/,
        uint32_t /*firstElement*/ = 0, uint32_t /*elementCount*/ = 0)
    {
        return {};
    }
    // Structured buffer UAV starting at firstElement.
    virtual RHIDescriptorHandle CreateStructuredBufferUAV(
        RHIBuffer& /*buffer*/, uint32_t /*index*/,
        uint32_t /*firstElement*/ = 0, uint32_t /*elementCount*/ = 0)
    {
        return {};
    }
    // Byte-address (raw) UAV for 4-byte atomic counters / indirect arguments.
    virtual RHIDescriptorHandle CreateRawBufferUAV(
        RHIBuffer& /*buffer*/, uint32_t /*index*/)
    {
        return {};
    }
};

} // namespace Aether::RHI
