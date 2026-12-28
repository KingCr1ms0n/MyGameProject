#include "Renderer/Road/RoadRenderer.h"

#include <cstring>

#include "Core/Logging/Log.h"
#include "RHI/RHIBuffer.h"
#include "RHI/RHIContext.h"

namespace Aether::Renderer
{

bool RoadRenderer::Initialize(RHI::RHIDevice& device,
    ShaderCompiler& compiler,
    const char* shaderPath,
    RHI::RHIFormat colorFormat,
    RHI::RHIFormat depthFormat)
{
    Shutdown();
    const auto vs = compiler.CompileFile(shaderPath, "VSMain", "vs_6_0");
    const auto ps = compiler.CompileFile(shaderPath, "PSMain", "ps_6_0");
    if (vs.Bytecode.empty() || ps.Bytecode.empty())
    {
        AETHER_LOG_ERROR("Renderer", "Failed to compile OW-015 Road.hlsl");
        return false;
    }
    m_device = &device;

    RHI::RHIRootSignatureDesc rootDesc{};
    rootDesc.RootConstantBufferCount = 1;
    m_rootSignature = device.CreateRootSignature(rootDesc);
    if (!m_rootSignature) return false;

    RHI::RHIGraphicsPipelineDesc desc{};
    desc.RootSignature = m_rootSignature.get();
    desc.VertexShader = { vs.Bytecode.data(), static_cast<uint32_t>(vs.Bytecode.size()) };
    desc.PixelShader = { ps.Bytecode.data(), static_cast<uint32_t>(ps.Bytecode.size()) };
    desc.VertexAttributes = {
        { "POSITION",     0, RHI::RHIFormat::R32G32B32_FLOAT, 0, 0 },
        { "EDGEMASK",     0, RHI::RHIFormat::R32_FLOAT,       0, 12 },
        { "NORMAL",       0, RHI::RHIFormat::R32G32B32_FLOAT, 0, 16 },
        { "SHOULDERMASK", 0, RHI::RHIFormat::R32_FLOAT,       0, 28 },
        { "TEXCOORD",     0, RHI::RHIFormat::R32G32_FLOAT,    0, 32 },
        { "SURFACETYPE",  0, RHI::RHIFormat::R32_FLOAT,       0, 40 },
        { "CUTFILL",      0, RHI::RHIFormat::R32_FLOAT,       0, 44 }
    };
    desc.VertexStrideInBytes = sizeof(RoadSurfaceVertex);
    desc.ColorTargetFormat = colorFormat;
    desc.DepthStencilFormat = depthFormat;
    desc.CullMode = RHI::RHICullMode::None;
    desc.DepthTestEnabled = true;
    desc.DepthWriteEnabled = true;
    m_pipeline = device.CreateGraphicsPipeline(desc);
    if (!m_pipeline)
    {
        AETHER_LOG_ERROR("Renderer", "Failed to create OW-015 road pipeline");
        return false;
    }

    m_constants.resize(RHI::RHIContext::kFramesInFlight);
    for (auto& cb : m_constants)
    {
        RHI::RHIBufferDesc cbDesc{};
        cbDesc.SizeInBytes = sizeof(RoadConstants);
        cbDesc.Usage = RHI::RHIBufferUsage::Constant;
        cbDesc.CPUAccessible = true;
        cbDesc.DebugName = "OW015RoadConstants";
        cb = device.CreateBuffer(cbDesc);
        if (!cb) return false;
    }
    return true;
}

void RoadRenderer::Shutdown() noexcept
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

bool RoadRenderer::Upload(const RoadSurfaceMesh& mesh)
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
            sizeof(RoadSurfaceVertex);
        desc.Usage = RHI::RHIBufferUsage::Vertex;
        desc.CPUAccessible = true;
        desc.DebugName = "OW015RoadVertices";
        auto next = m_device->CreateBuffer(desc);
        if (!next) return false;
        m_vertexBuffer = std::move(next);
        m_vertexCapacity = vertexCount;
    }
    void* vertexMapped = m_vertexBuffer->Map();
    if (!vertexMapped) return false;
    std::memcpy(vertexMapped, mesh.Vertices.data(),
        static_cast<std::size_t>(vertexCount) * sizeof(RoadSurfaceVertex));
    m_vertexBuffer->Unmap();

    if (m_indexCount > m_indexCapacity)
    {
        RHI::RHIBufferDesc desc{};
        desc.SizeInBytes = static_cast<uint64_t>(m_indexCount) * sizeof(uint32_t);
        desc.Usage = RHI::RHIBufferUsage::Index;
        desc.CPUAccessible = true;
        desc.DebugName = "OW015RoadIndices";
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

void RoadRenderer::SetConstants(uint32_t frameIndex,
    const RoadConstants& constants)
{
    if (m_constants.empty()) return;
    auto& cb = m_constants[frameIndex % m_constants.size()];
    if (!cb) return;
    void* mapped = cb->Map();
    if (!mapped) return;
    std::memcpy(mapped, &constants, sizeof(constants));
    cb->Unmap();
}

void RoadRenderer::Draw(RHI::RHICommandList& commandList, uint32_t frameIndex)
{
    if (!HasGeometry() || m_constants.empty()) return;
    auto& cb = m_constants[frameIndex % m_constants.size()];
    if (!cb) return;

    commandList.SetPipelineState(*m_pipeline);
    commandList.SetRootSignature(*m_rootSignature);
    commandList.SetGraphicsRootConstantBuffer(0, *cb);
    commandList.SetVertexBuffer(0, *m_vertexBuffer);
    commandList.SetIndexBuffer(*m_indexBuffer, 0, RHI::RHIFormat::R32_UINT);
    commandList.DrawIndexed(m_indexCount, 1);
}

} // namespace Aether::Renderer
