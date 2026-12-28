#pragma once

#include <cstdint>

#include "RHI/RHIResource.h"
#include "RHI/RHITypes.h"

namespace Aether::RHI
{

class RHIBuffer : public RHIResource
{
public:
    virtual void* Map() = 0;
    virtual void Unmap() = 0;

    virtual uint64_t GetSizeInBytes() const = 0;
    virtual uint32_t GetStructureByteStride() const { return 0; }
    virtual RHIBufferUsage GetUsage() const = 0;
    virtual bool IsCPUAccessible() const = 0;
};

} // namespace Aether::RHI
