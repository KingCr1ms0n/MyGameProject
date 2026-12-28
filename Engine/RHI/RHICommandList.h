#pragma once

#include <cstdint>
#include <vector>

#include "RHI/RHITypes.h"

namespace Aether::RHI
{

class RHIBuffer;
class RHIDescriptorHeap;
class RHIPipelineState;
class RHIResource;
class RHIRootSignature;
class RHITexture;

class RHICommandList
{
public:
    virtual ~RHICommandList() = default;
    RHICommandList() = default;
    RHICommandList(const RHICommandList&) = delete;
    RHICommandList& operator=(const RHICommandList&) = delete;

    // Resets both the internal command allocator and the command list.
    // Caller must guarantee the GPU has finished with the previous recording.
    virtual bool Reset() = 0;
    virtual bool Close() = 0;

    // Explicit resource state transition; Stage 7 Render Graph will emit these.
    virtual void TransitionBarrier(
        RHIResource& resource, RHIResourceState before, RHIResourceState after) = 0;
    // UAV write-after-write / write-read ordering barrier (nullptr = global).
    virtual void UavBarrier(RHIResource* /*resource*/ = nullptr) {}

    virtual void ClearRenderTarget(RHIDescriptorHandle rtv, const float color[4]) = 0;
    virtual void ClearDepthStencil(
        RHIDescriptorHandle dsv, float depth, uint8_t stencil = 0) = 0;
    virtual void SetRenderTarget(
        RHIDescriptorHandle rtv, RHIDescriptorHandle dsv = {}) = 0;
    // Binds multiple RTVs (MRT) plus an optional DSV. Empty list binds 0 RTVs.
    virtual void SetRenderTargets(
        const std::vector<RHIDescriptorHandle>& rtvs,
        RHIDescriptorHandle dsv = {}) = 0;
    virtual void SetViewport(
        float x, float y, float width, float height,
        float minDepth = 0.0f, float maxDepth = 1.0f) = 0;
    virtual void SetScissorRect(
        int32_t left, int32_t top, int32_t right, int32_t bottom) = 0;

    virtual void SetPipelineState(RHIPipelineState& pipelineState) = 0;
    virtual void SetRootSignature(RHIRootSignature& rootSignature) = 0;
    virtual void SetDescriptorHeap(RHIDescriptorHeap& heap, uint32_t slot = 0) = 0;
    virtual void SetVertexBuffer(uint32_t slot, RHIBuffer& buffer, uint64_t offset = 0) = 0;
    virtual void SetIndexBuffer(
        RHIBuffer& buffer, uint64_t offset = 0,
        RHIFormat indexFormat = RHIFormat::R32_UINT) = 0;
    virtual void SetGraphicsRootConstantBuffer(
        uint32_t parameterIndex, RHIBuffer& buffer, uint64_t offset = 0) = 0;
    virtual void SetGraphicsRootDescriptorTable(
        uint32_t parameterIndex, RHIDescriptorHeap& heap,
        uint32_t descriptorOffset = 0) = 0;

    // Compute / GPU-driven rendering (Stage 11.8-11.9).
    virtual void SetComputePipelineState(RHIPipelineState& /*pipelineState*/) {}
    virtual void SetComputeRootSignature(RHIRootSignature& /*rootSignature*/) {}
    virtual void SetComputeRootConstantBuffer(
        uint32_t /*parameterIndex*/, RHIBuffer& /*buffer*/, uint64_t /*offset*/ = 0) {}
    virtual void SetComputeRootDescriptorTable(
        uint32_t /*parameterIndex*/, RHIDescriptorHeap& /*heap*/,
        uint32_t /*descriptorOffset*/ = 0) {}
    virtual void DispatchCompute(
        uint32_t /*groupsX*/, uint32_t /*groupsY*/ = 1, uint32_t /*groupsZ*/ = 1) {}
    virtual void ExecuteIndirectDrawIndexed(
        RHIBuffer& /*commandBuffer*/, uint64_t /*commandOffset*/,
        uint32_t /*maxCommandCount*/,
        RHIBuffer* /*countBuffer*/ = nullptr, uint64_t /*countOffset*/ = 0) {}

    virtual void Draw(
        uint32_t vertexCount, uint32_t instanceCount = 1,
        uint32_t firstVertex = 0, uint32_t firstInstance = 0) = 0;
    virtual void DrawIndexed(
        uint32_t indexCount, uint32_t instanceCount = 1,
        uint32_t firstIndex = 0, int32_t baseVertex = 0,
        uint32_t firstInstance = 0) = 0;
    virtual void CopyBuffer(
        RHIBuffer& destination, uint64_t destinationOffset,
        const RHIBuffer& source, uint64_t sourceOffset,
        uint64_t sizeInBytes) = 0;

    // Uploads tightly packed RGBA rows (256-byte aligned source pitch) into a
    // default-heap 2D texture or one face/slice of a 2D array / cube texture.
    // Source must be in CopySource state; destination must be in CopyDest state.
    virtual void CopyBufferToTexture(
        const RHIBuffer& source, RHITexture& destination,
        uint32_t width, uint32_t height,
        uint32_t subresourceIndex = 0,
        uint64_t sourceOffset = 0,
        RHIFormat sourceFormat = RHIFormat::R8G8B8A8_UNORM) = 0;

    // Copies a texture region into a CPU-readable buffer using the texture's
    // own format and 256-byte aligned rows. Used by render tests for pixel
    // readback and by future screenshot capture. Source must be in CopySource state.
    virtual void CopyTextureToBuffer(
        RHITexture& texture, RHIBuffer& destination,
        uint32_t sourceX, uint32_t sourceY,
        uint32_t width, uint32_t height,
        uint32_t subresourceIndex = 0) = 0;

    // Per-frame draw statistics accumulated by Draw/DrawIndexed (Stage 11.4).
    void ResetFrameCounters() noexcept { m_drawCalls = 0; m_triangles = 0; }
    uint32_t GetFrameDrawCalls() const noexcept { return m_drawCalls; }
    uint64_t GetFrameTriangles() const noexcept { return m_triangles; }

protected:
    void RecordTopology(RHIPrimitiveTopology topology) noexcept { m_topology = topology; }
    void RecordDraw(uint64_t primitiveCount, uint32_t instanceCount) noexcept
    {
        ++m_drawCalls;
        if (m_topology == RHIPrimitiveTopology::TriangleList)
        {
            m_triangles += (primitiveCount / 3) * instanceCount;
        }
        else if (m_topology == RHIPrimitiveTopology::TriangleStrip && primitiveCount >= 3)
        {
            m_triangles += (primitiveCount - 2) * instanceCount;
        }
    }

private:
    RHIPrimitiveTopology m_topology = RHIPrimitiveTopology::TriangleList;
    uint32_t m_drawCalls = 0;
    uint64_t m_triangles = 0;
};

} // namespace Aether::RHI
