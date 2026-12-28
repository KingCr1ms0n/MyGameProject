#pragma once

#include <cstdint>
#include <d3d12.h>
#include <wrl/client.h>

#include "RHI/RHICommandList.h"

namespace Aether::RHI
{

class D3D12CommandList final : public RHICommandList
{
public:
    bool Initialize(ID3D12Device* device, RHICommandQueueType type);

    bool Reset() override;
    bool Close() override;

    void TransitionBarrier(
        RHIResource& resource, RHIResourceState before, RHIResourceState after) override;
    void UavBarrier(RHIResource* resource = nullptr) override;
    void ClearRenderTarget(RHIDescriptorHandle rtv, const float color[4]) override;
    void ClearDepthStencil(
        RHIDescriptorHandle dsv, float depth, uint8_t stencil = 0) override;
    void SetRenderTarget(
        RHIDescriptorHandle rtv, RHIDescriptorHandle dsv = {}) override;
    void SetRenderTargets(
        const std::vector<RHIDescriptorHandle>& rtvs,
        RHIDescriptorHandle dsv = {}) override;
    void SetViewport(
        float x, float y, float width, float height,
        float minDepth = 0.0f, float maxDepth = 1.0f) override;
    void SetScissorRect(
        int32_t left, int32_t top, int32_t right, int32_t bottom) override;

    void SetPipelineState(RHIPipelineState& pipelineState) override;
    void SetRootSignature(RHIRootSignature& rootSignature) override;
    void SetDescriptorHeap(RHIDescriptorHeap& heap, uint32_t slot = 0) override;
    void SetVertexBuffer(uint32_t slot, RHIBuffer& buffer, uint64_t offset = 0) override;
    void SetIndexBuffer(
        RHIBuffer& buffer, uint64_t offset = 0,
        RHIFormat indexFormat = RHIFormat::R32_UINT) override;
    void SetGraphicsRootConstantBuffer(
        uint32_t parameterIndex, RHIBuffer& buffer, uint64_t offset = 0) override;
    void SetGraphicsRootDescriptorTable(
        uint32_t parameterIndex, RHIDescriptorHeap& heap,
        uint32_t descriptorOffset = 0) override;
    void SetComputePipelineState(RHIPipelineState& pipelineState) override;
    void SetComputeRootSignature(RHIRootSignature& rootSignature) override;
    void SetComputeRootConstantBuffer(
        uint32_t parameterIndex, RHIBuffer& buffer, uint64_t offset = 0) override;
    void SetComputeRootDescriptorTable(
        uint32_t parameterIndex, RHIDescriptorHeap& heap,
        uint32_t descriptorOffset = 0) override;
    void DispatchCompute(
        uint32_t groupsX, uint32_t groupsY = 1, uint32_t groupsZ = 1) override;
    void ExecuteIndirectDrawIndexed(
        RHIBuffer& commandBuffer, uint64_t commandOffset,
        uint32_t maxCommandCount,
        RHIBuffer* countBuffer = nullptr, uint64_t countOffset = 0) override;

    void Draw(
        uint32_t vertexCount, uint32_t instanceCount = 1,
        uint32_t firstVertex = 0, uint32_t firstInstance = 0) override;
    void DrawIndexed(
        uint32_t indexCount, uint32_t instanceCount = 1,
        uint32_t firstIndex = 0, int32_t baseVertex = 0,
        uint32_t firstInstance = 0) override;
    void CopyBuffer(
        RHIBuffer& destination, uint64_t destinationOffset,
        const RHIBuffer& source, uint64_t sourceOffset,
        uint64_t sizeInBytes) override;
    void CopyBufferToTexture(
        const RHIBuffer& source, RHITexture& destination,
        uint32_t width, uint32_t height,
        uint32_t subresourceIndex = 0,
        uint64_t sourceOffset = 0,
        RHIFormat sourceFormat = RHIFormat::R8G8B8A8_UNORM) override;
    void CopyTextureToBuffer(
        RHITexture& texture, RHIBuffer& destination,
        uint32_t sourceX, uint32_t sourceY,
        uint32_t width, uint32_t height,
        uint32_t subresourceIndex = 0) override;

    ID3D12GraphicsCommandList* GetNativeList() const { return m_list.Get(); }
    ID3D12GraphicsCommandList4* GetNativeList4() const { return m_list4.Get(); }

private:
    Microsoft::WRL::ComPtr<ID3D12CommandAllocator> m_allocator;
    Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList> m_list;
    Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList4> m_list4;
    Microsoft::WRL::ComPtr<ID3D12CommandSignature> m_indirectDrawSignature;
    RHICommandQueueType m_type = RHICommandQueueType::Direct;
    uint32_t m_vertexStrideInBytes = 0;
};

} // namespace Aether::RHI
