#pragma once

#include <d3d12.h>
#include <wrl/client.h>

#include "RHI/RHIPipeline.h"

namespace Aether::RHI
{

class D3D12RootSignature final : public RHIRootSignature
{
public:
    bool Initialize(ID3D12Device* device, const RHIRootSignatureDesc& desc);
    ID3D12RootSignature* GetNativeRootSignature() const { return m_signature.Get(); }

private:
    Microsoft::WRL::ComPtr<ID3D12RootSignature> m_signature;
};

class D3D12PipelineState final : public RHIPipelineState
{
public:
    bool Initialize(ID3D12Device* device, const RHIGraphicsPipelineDesc& desc);
    bool InitializeCompute(ID3D12Device* device, const RHIComputePipelineDesc& desc);
    ID3D12PipelineState* GetNativePipelineState() const { return m_pipeline.Get(); }
    uint32_t GetVertexStrideInBytes() const { return m_vertexStrideInBytes; }
    RHIPrimitiveTopology GetTopology() const { return m_topology; }

private:
    Microsoft::WRL::ComPtr<ID3D12PipelineState> m_pipeline;
    uint32_t m_vertexStrideInBytes = 0;
    RHIPrimitiveTopology m_topology = RHIPrimitiveTopology::TriangleList;
};

} // namespace Aether::RHI
