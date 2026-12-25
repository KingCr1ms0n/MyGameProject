#pragma once

#include "RHI/RHIResource.h"
#include "RHI/RHITypes.h"

namespace Aether::RHI
{

class RHITexture : public RHIResource
{
public:
    virtual uint32_t GetWidth() const = 0;
    virtual uint32_t GetHeight() const = 0;
    virtual uint16_t GetArraySize() const = 0;
    virtual uint16_t GetMipLevels() const = 0;
    virtual RHITextureDimension GetDimension() const = 0;
    virtual RHIFormat GetFormat() const = 0;
    virtual RHITextureUsage GetUsage() const = 0;
    virtual RHIResourceState GetInitialState() const = 0;
};

} // namespace Aether::RHI
