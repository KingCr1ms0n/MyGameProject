#pragma once

namespace Aether::RHI
{

// Common base for GPU resources accepted by RHICommandList::TransitionBarrier.
// Stage 7's Render Graph will build its dependency tracking on top of this.
class RHIResource
{
public:
    virtual ~RHIResource() = default;
    RHIResource() = default;
    RHIResource(const RHIResource&) = delete;
    RHIResource& operator=(const RHIResource&) = delete;
};

} // namespace Aether::RHI
