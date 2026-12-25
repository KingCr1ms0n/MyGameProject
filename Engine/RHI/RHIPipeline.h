#pragma once

#include "RHI/RHITypes.h"

namespace Aether::RHI
{

class RHIRootSignature
{
public:
    virtual ~RHIRootSignature() = default;
    RHIRootSignature() = default;
    RHIRootSignature(const RHIRootSignature&) = delete;
    RHIRootSignature& operator=(const RHIRootSignature&) = delete;
};

class RHIPipelineState
{
public:
    virtual ~RHIPipelineState() = default;
    RHIPipelineState() = default;
    RHIPipelineState(const RHIPipelineState&) = delete;
    RHIPipelineState& operator=(const RHIPipelineState&) = delete;
};

} // namespace Aether::RHI
