#include "Renderer/Water/WaterRenderer.h"

#include <algorithm>
#include <cstring>

#include "Core/Logging/Log.h"
#include "Renderer/PostProcess/FullscreenPass.h"
#include "RHI/RHIContext.h"

namespace Aether::Renderer
{

bool WaterRenderer::Initialize(RHI::RHIDevice& device,
    ShaderCompiler& compiler,
    const char* shaderPath,
    RHI::RHIFormat colorFormat,
    RHI::RHIFormat depthFormat,
    bool depthTestEnabled)
{
    Shutdown();
    const auto vs = compiler.CompileFile(shaderPath, "VSMain", "vs_6_0");
    const auto ps = compiler.CompileFile(shaderPath, "PSMain", "ps_6_0");
    if (vs.Bytecode.empty() || ps.Bytecode.empty())
    {
        AETHER_LOG_ERROR("Renderer", "Failed to compile OW-014 Water.hlsl");
        return false;
    }
    m_device = &device;

    RHI::RHIRootSignatureDesc rootDesc{};
    rootDesc.RootConstantBufferCount = 1;
    RHI::RHIDescriptorTableDesc table{};
    table.Visibility = RHI::RHIShaderVisibility::Pixel;
    table.Ranges.push_back({ RHI::RHIDescriptorType::SRV, 0, 2, 0 });
    rootDesc.Tables.push_back(table);
    rootDesc.StaticSamplers.push_back(
        FullscreenPass::MakeSampler(0));
    m_rootSignature = device.CreateRootSignature(rootDesc);
    if (!m_rootSignature) return false;

    RHI::RHIGraphicsPipelineDesc desc{};
    desc.RootSignature = m_rootSignature.get();
    desc.VertexShader = { vs.Bytecode.data(), static_cast<uint32_t>(vs.Bytecode.size()) };
    desc.PixelShader = { ps.Bytecode.data(), static_cast<uint32_t>(ps.Bytecode.size()) };
    desc.VertexAttributes = {
        { "POSITION",   0, RHI::RHIFormat::R32G32B32_FLOAT, 0, 0 },
        { "DEPTH",      0, RHI::RHIFormat::R32_FLOAT,       0, 12 },
        { "NORMAL",     0, RHI::RHIFormat::R32G32B32_FLOAT, 0, 16 },
        { "FOAM",       0, RHI::RHIFormat::R32_FLOAT,       0, 28 },
        { "TEXCOORD",   0, RHI::RHIFormat::R32G32_FLOAT,    0, 32 },
        { "WAVEHEIGHT", 0, RHI::RHIFormat::R32_FLOAT,       0, 40 },
        { "PAD",        0, RHI::RHIFormat::R32_FLOAT,       0, 44 }
    };
    desc.VertexStrideInBytes = sizeof(WaterSurfaceVertex);
    desc.ColorTargetFormat = colorFormat;
    desc.DepthStencilFormat = depthFormat;
    desc.CullMode = RHI::RHICullMode::None;
    desc.DepthTestEnabled = depthTestEnabled;
    desc.DepthWriteEnabled = false;
    m_pipeline = device.CreateGraphicsPipeline(desc);
    if (!m_pipeline)
    {
        AETHER_LOG_ERROR("Renderer", "Failed to create OW-014 water pipeline");
        return false;
    }

    m_constants.resize(RHI::RHIContext::kFramesInFlight);
    for (auto& cb : m_constants)
    {
        RHI::RHIBufferDesc cbDesc{};
        cbDesc.SizeInBytes = sizeof(WaterConstants);
        cbDesc.Usage = RHI::RHIBufferUsage::Constant;
        cbDesc.CPUAccessible = true;
        cbDesc.DebugName = "OW014WaterConstants";
        cb = device.CreateBuffer(cbDesc);
        if (!cb) return false;
    }
    return true;
}

void WaterRenderer::Shutdown() noexcept
{
    m_indexCount = 0;
    m_indexCapacity = 0;
    m_vertexCapacity = 0;
    m_constants.clear();
    m_indexBuffer.reset();
    m_vertexBuffer.reset();
    m_pipeline.reset();
    m_rootSignature.reset();
    m_device = nullptr;
}

bool WaterRenderer::Upload(const WaterSurfaceMesh& mesh)
{
    if (!m_device || !m_pipeline) return false;
    m_indexCount = static_cast<uint32_t>(mesh.Indices.size());
    if (mesh.Vertices.empty() || mesh.Indices.empty())
    {
        return true;
    }

    const uint32_t vertexCount = static_cast<uint32_t>(mesh.Vertices.size());
    if (vertexCount > m_vertexCapacity)
    {
        RHI::RHIBufferDesc desc{};
        desc.SizeInBytes = static_cast<uint64_t>(vertexCount) *
            sizeof(WaterSurfaceVertex);
        desc.Usage = RHI::RHIBufferUsage::Vertex;
        desc.CPUAccessible = true;
        desc.DebugName = "OW014WaterVertices";
        auto next = m_device->CreateBuffer(desc);
        if (!next) return false;
        m_vertexBuffer = std::move(next);
        m_vertexCapacity = vertexCount;
    }
    void* vertexMapped = m_vertexBuffer->Map();
    if (!vertexMapped) return false;
    std::memcpy(vertexMapped, mesh.Vertices.data(),
        static_cast<std::size_t>(vertexCount) * sizeof(WaterSurfaceVertex));
    m_vertexBuffer->Unmap();

    if (m_indexCount > m_indexCapacity)
    {
        RHI::RHIBufferDesc desc{};
        desc.SizeInBytes = static_cast<uint64_t>(m_indexCount) * sizeof(uint32_t);
        desc.Usage = RHI::RHIBufferUsage::Index;
        desc.CPUAccessible = true;
        desc.DebugName = "OW014WaterIndices";
        auto next = m_device->CreateBuffer(desc);
        if (!next) return false;
        m_indexBuffer = std::move(next);
        m_indexCapacity = m_indexCount;
    }
    void* indexMapped = m_indexBuffer->Map();
    if (!indexMapped) return false;
    std::memcpy(indexMapped, mesh.Indices.data(),
        static_cast<std::size_t>(m_indexCount) * sizeof(uint32_t));
    m_indexBuffer->Unmap();
    return true;
}

void WaterRenderer::SetConstants(uint32_t frameIndex, const WaterConstants& constants)
{
    if (m_constants.empty()) return;
    auto& cb = m_constants[frameIndex % m_constants.size()];
    if (!cb) return;
    void* mapped = cb->Map();
    if (!mapped) return;
    std::memcpy(mapped, &constants, sizeof(constants));
    cb->Unmap();
}

void WaterRenderer::Draw(RHI::RHICommandList& commandList, uint32_t frameIndex,
    RHI::RHIDescriptorHeap& srvHeap, uint32_t srvBaseOffset)
{
    if (!HasGeometry() || m_constants.empty()) return;
    auto& cb = m_constants[frameIndex % m_constants.size()];
    if (!cb) return;

    commandList.SetPipelineState(*m_pipeline);
    commandList.SetRootSignature(*m_rootSignature);
    commandList.SetGraphicsRootConstantBuffer(0, *cb);
    commandList.SetDescriptorHeap(srvHeap, 0);
    commandList.SetGraphicsRootDescriptorTable(1, srvHeap, srvBaseOffset);
    commandList.SetVertexBuffer(0, *m_vertexBuffer);
    commandList.SetIndexBuffer(*m_indexBuffer, 0, RHI::RHIFormat::R32_UINT);
    commandList.DrawIndexed(m_indexCount, 1);
}

} // namespace Aether::Renderer
