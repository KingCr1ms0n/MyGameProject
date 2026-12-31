#include "RHI/D3D12/Pipeline/D3D12Pipeline.h"

#include <vector>

#include "Core/Logging/Log.h"
#include "RHI/D3D12/D3D12Compat.h"

namespace Aether::RHI
{

namespace
{

D3D12_FILTER ToNativeFilter(
    RHISamplerFilter filter, bool comparison, uint32_t maxAnisotropy)
{
    if (comparison)
    {
        return D3D12_FILTER_COMPARISON_MIN_MAG_LINEAR_MIP_POINT;
    }
    if (maxAnisotropy > 1u)
    {
        return D3D12_FILTER_ANISOTROPIC;
    }
    return filter == RHISamplerFilter::Point
        ? D3D12_FILTER_MIN_MAG_MIP_POINT
        : D3D12_FILTER_MIN_MAG_MIP_LINEAR;
}

D3D12_TEXTURE_ADDRESS_MODE ToNativeAddress(RHISamplerAddressMode mode)
{
    switch (mode)
    {
    case RHISamplerAddressMode::Wrap: return D3D12_TEXTURE_ADDRESS_MODE_WRAP;
    case RHISamplerAddressMode::Mirror: return D3D12_TEXTURE_ADDRESS_MODE_MIRROR;
    case RHISamplerAddressMode::Clamp:
    default: return D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    }
}

} // namespace

bool D3D12RootSignature::Initialize(
    ID3D12Device* device, const RHIRootSignatureDesc& desc)
{
    if (!device)
    {
        return false;
    }

    std::vector<std::vector<D3D12_DESCRIPTOR_RANGE>> rangesPerTable;
    rangesPerTable.reserve(desc.Tables.size());
    std::vector<D3D12_ROOT_PARAMETER> parameters;
    parameters.reserve(desc.Tables.size() + desc.RootConstantBufferCount);

    for (const RHIDescriptorTableDesc& table : desc.Tables)
    {
        std::vector<D3D12_DESCRIPTOR_RANGE> ranges;
        ranges.reserve(table.Ranges.size());
        for (const RHIDescriptorRangeDesc& range : table.Ranges)
        {
            D3D12_DESCRIPTOR_RANGE native{};
            native.RangeType = D3D12Compat::ToDescriptorRangeType(range.Type);
            native.NumDescriptors = range.Count;
            native.BaseShaderRegister = range.BaseRegister;
            native.RegisterSpace = range.RegisterSpace;
            native.OffsetInDescriptorsFromTableStart = D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND;
            ranges.push_back(native);
        }
        rangesPerTable.push_back(std::move(ranges));
    }

    // Root CBVs come first so parameter indices match b0 .. b(N-1) regardless
    // of how many descriptor tables a material declares.
    for (uint32_t i = 0; i < desc.RootConstantBufferCount; ++i)
    {
        D3D12_ROOT_PARAMETER param{};
        param.ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
        param.Descriptor.ShaderRegister = i;
        param.Descriptor.RegisterSpace = 0;
        param.ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
        parameters.push_back(param);
    }

    for (std::size_t i = 0; i < rangesPerTable.size(); ++i)
    {
        D3D12_ROOT_PARAMETER param{};
        param.ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        param.DescriptorTable.NumDescriptorRanges =
            static_cast<UINT>(rangesPerTable[i].size());
        param.DescriptorTable.pDescriptorRanges = rangesPerTable[i].data();
        param.ShaderVisibility = D3D12Compat::ToShaderVisibility(desc.Tables[i].Visibility);
        parameters.push_back(param);
    }

    std::vector<D3D12_STATIC_SAMPLER_DESC> staticSamplers;
    staticSamplers.reserve(desc.StaticSamplers.size());
    for (const RHIStaticSamplerDesc& sampler : desc.StaticSamplers)
    {
        D3D12_STATIC_SAMPLER_DESC native{};
        native.Filter = ToNativeFilter(
            sampler.Filter, sampler.Comparison, sampler.MaxAnisotropy);
        native.AddressU = ToNativeAddress(sampler.AddressU);
        native.AddressV = ToNativeAddress(sampler.AddressV);
        native.AddressW = ToNativeAddress(sampler.AddressW);
        native.MipLODBias = 0.0f;
        native.MaxAnisotropy = sampler.Comparison ? 0u : sampler.MaxAnisotropy;
        native.ComparisonFunc = sampler.Comparison
            ? D3D12_COMPARISON_FUNC_LESS_EQUAL
            : D3D12_COMPARISON_FUNC_NEVER;
        native.BorderColor = D3D12_STATIC_BORDER_COLOR_OPAQUE_BLACK;
        native.MinLOD = 0.0f;
        native.MaxLOD = D3D12_FLOAT32_MAX;
        native.ShaderRegister = sampler.ShaderRegister;
        native.RegisterSpace = 0;
        native.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
        staticSamplers.push_back(native);
    }

    D3D12_ROOT_SIGNATURE_DESC signatureDesc{};
    signatureDesc.NumParameters = static_cast<UINT>(parameters.size());
    signatureDesc.pParameters = parameters.empty() ? nullptr : parameters.data();
    signatureDesc.NumStaticSamplers = static_cast<UINT>(staticSamplers.size());
    signatureDesc.pStaticSamplers = staticSamplers.empty() ? nullptr : staticSamplers.data();
    signatureDesc.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;

    Microsoft::WRL::ComPtr<ID3DBlob> blob;
    Microsoft::WRL::ComPtr<ID3DBlob> errorBlob;
    HRESULT hr = D3D12SerializeRootSignature(
        &signatureDesc, D3D_ROOT_SIGNATURE_VERSION_1, &blob, &errorBlob);
    if (FAILED(hr))
    {
        const char* message = errorBlob
            ? static_cast<const char*>(errorBlob->GetBufferPointer())
            : "unknown error";
        AETHER_LOG_ERROR("D3D12", "D3D12SerializeRootSignature failed: ", message);
        return false;
    }

    hr = device->CreateRootSignature(
        0, blob->GetBufferPointer(), blob->GetBufferSize(),
        IID_PPV_ARGS(&m_signature));
    if (FAILED(hr))
    {
        AETHER_LOG_ERROR("D3D12", "CreateRootSignature failed (hr=0x", std::hex,
            static_cast<uint32_t>(hr), std::dec, ")");
        return false;
    }
    return true;
}

bool D3D12PipelineState::Initialize(
    ID3D12Device* device, const RHIGraphicsPipelineDesc& desc)
{
    // Multiple render targets override the legacy single ColorTargetFormat.
    const bool useMRT = !desc.ColorTargetFormats.empty();
    const RHIFormat primaryFormat = useMRT
        ? desc.ColorTargetFormats.front() : desc.ColorTargetFormat;
    // Depth-only passes (e.g. shadow maps) have no color target and therefore
    // no pixel shader; all color-target pipelines still require one.
    const bool depthOnly = primaryFormat == RHIFormat::Unknown;
    if (!device || !desc.RootSignature ||
        !desc.VertexShader.Data || desc.VertexShader.SizeInBytes == 0 ||
        (!depthOnly && (!desc.PixelShader.Data || desc.PixelShader.SizeInBytes == 0)))
    {
        return false;
    }

    auto& rootSignature = static_cast<const D3D12RootSignature&>(*desc.RootSignature);
    m_vertexStrideInBytes = desc.VertexStrideInBytes;
    m_topology = desc.Topology;

    std::vector<D3D12_INPUT_ELEMENT_DESC> inputElements;
    inputElements.reserve(desc.VertexAttributes.size());
    for (const RHIVertexAttributeDesc& attribute : desc.VertexAttributes)
    {
        D3D12_INPUT_ELEMENT_DESC element{};
        element.SemanticName = attribute.SemanticName ? attribute.SemanticName : "POSITION";
        element.SemanticIndex = attribute.SemanticIndex;
        element.Format = D3D12Compat::ToDXGI(attribute.Format);
        element.InputSlot = attribute.InputSlot;
        element.AlignedByteOffset = attribute.AlignedByteOffset;
        element.InputSlotClass = D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA;
        element.InstanceDataStepRate = 0;
        inputElements.push_back(element);
    }

    D3D12_GRAPHICS_PIPELINE_STATE_DESC psoDesc{};
    psoDesc.pRootSignature = rootSignature.GetNativeRootSignature();
    psoDesc.VS.pShaderBytecode = desc.VertexShader.Data;
    psoDesc.VS.BytecodeLength = desc.VertexShader.SizeInBytes;
    if (!depthOnly)
    {
        psoDesc.PS.pShaderBytecode = desc.PixelShader.Data;
        psoDesc.PS.BytecodeLength = desc.PixelShader.SizeInBytes;
    }

    D3D12_BLEND_DESC& blend = psoDesc.BlendState;
    blend.AlphaToCoverageEnable = FALSE;
    blend.IndependentBlendEnable = FALSE;
    const UINT renderTargetCount = depthOnly ? 0u
        : static_cast<UINT>(useMRT ? desc.ColorTargetFormats.size() : 1u);
    for (UINT i = 0; i < renderTargetCount; ++i)
    {
        D3D12_RENDER_TARGET_BLEND_DESC& rtBlend = blend.RenderTarget[i];
        rtBlend.BlendEnable = desc.AlphaBlendEnabled ? TRUE : FALSE;
        rtBlend.SrcBlend = D3D12_BLEND_SRC_ALPHA;
        rtBlend.DestBlend = D3D12_BLEND_INV_SRC_ALPHA;
        rtBlend.BlendOp = D3D12_BLEND_OP_ADD;
        rtBlend.SrcBlendAlpha = D3D12_BLEND_ONE;
        rtBlend.DestBlendAlpha = D3D12_BLEND_ZERO;
        rtBlend.BlendOpAlpha = D3D12_BLEND_OP_ADD;
        rtBlend.RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
    }

    D3D12_RASTERIZER_DESC& raster = psoDesc.RasterizerState;
    raster.FillMode = D3D12Compat::ToFillMode(desc.FillMode);
    raster.CullMode = D3D12Compat::ToCullMode(desc.CullMode);
    raster.FrontCounterClockwise = FALSE;
    raster.DepthBias = desc.DepthBias;
    raster.DepthBiasClamp = 0.0f;
    raster.SlopeScaledDepthBias = desc.SlopeScaledDepthBias;
    raster.DepthClipEnable = TRUE;
    raster.MultisampleEnable = FALSE;
    raster.AntialiasedLineEnable = FALSE;

    D3D12_DEPTH_STENCIL_DESC& depth = psoDesc.DepthStencilState;
    depth.DepthEnable = desc.DepthTestEnabled ? TRUE : FALSE;
    depth.DepthWriteMask = desc.DepthWriteEnabled
        ? D3D12_DEPTH_WRITE_MASK_ALL
        : D3D12_DEPTH_WRITE_MASK_ZERO;
    depth.DepthFunc = D3D12_COMPARISON_FUNC_LESS;
    depth.StencilEnable = FALSE;
    depth.StencilReadMask = D3D12_DEFAULT_STENCIL_READ_MASK;
    depth.StencilWriteMask = D3D12_DEFAULT_STENCIL_WRITE_MASK;

    psoDesc.InputLayout.pInputElementDescs = inputElements.empty() ? nullptr : inputElements.data();
    psoDesc.InputLayout.NumElements = static_cast<UINT>(inputElements.size());
    psoDesc.SampleMask = 0xFFFFFFFF;
    psoDesc.IBStripCutValue = D3D12_INDEX_BUFFER_STRIP_CUT_VALUE_DISABLED;
    psoDesc.PrimitiveTopologyType = D3D12Compat::ToPrimitiveTopologyType(desc.Topology);
    psoDesc.NumRenderTargets = renderTargetCount;
    for (UINT i = 0; i < renderTargetCount; ++i)
    {
        const RHIFormat format = useMRT
            ? desc.ColorTargetFormats[i] : desc.ColorTargetFormat;
        psoDesc.RTVFormats[i] = D3D12Compat::ToDXGI(format);
    }
    psoDesc.DSVFormat = D3D12Compat::ToDXGI(desc.DepthStencilFormat);
    psoDesc.SampleDesc.Count = 1;
    psoDesc.SampleDesc.Quality = 0;
    psoDesc.NodeMask = 0;
    psoDesc.CachedPSO.pCachedBlob = nullptr;
    psoDesc.CachedPSO.CachedBlobSizeInBytes = 0;
    psoDesc.Flags = D3D12_PIPELINE_STATE_FLAG_NONE;

    const HRESULT hr = device->CreateGraphicsPipelineState(&psoDesc, IID_PPV_ARGS(&m_pipeline));
    if (FAILED(hr))
    {
        AETHER_LOG_ERROR("D3D12", "CreateGraphicsPipelineState failed (hr=0x", std::hex,
            static_cast<uint32_t>(hr), std::dec, ")");
        return false;
    }
    return true;
}

bool D3D12PipelineState::InitializeCompute(
    ID3D12Device* device, const RHIComputePipelineDesc& desc)
{
    if (!device || !desc.RootSignature || !desc.ComputeShader.Data ||
        desc.ComputeShader.SizeInBytes == 0)
    {
        return false;
    }
    auto* root = static_cast<const D3D12RootSignature*>(desc.RootSignature);
    D3D12_COMPUTE_PIPELINE_STATE_DESC psoDesc{};
    psoDesc.pRootSignature = root->GetNativeRootSignature();
    psoDesc.CS.pShaderBytecode = desc.ComputeShader.Data;
    psoDesc.CS.BytecodeLength = desc.ComputeShader.SizeInBytes;
    psoDesc.NodeMask = 0;
    psoDesc.Flags = D3D12_PIPELINE_STATE_FLAG_NONE;

    const HRESULT hr = device->CreateComputePipelineState(&psoDesc, IID_PPV_ARGS(&m_pipeline));
    if (FAILED(hr))
    {
        AETHER_LOG_ERROR("D3D12", "CreateComputePipelineState failed (hr=0x", std::hex,
            static_cast<uint32_t>(hr), std::dec, ")");
        return false;
    }
    m_topology = RHIPrimitiveTopology::TriangleList;
    return true;
}

} // namespace Aether::RHI
