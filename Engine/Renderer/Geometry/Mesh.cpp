#include "Renderer/Geometry/Mesh.h"

#include <cstring>

#include "Core/Logging/Log.h"
#include "RHI/RHICommandList.h"
#include "RHI/RHIResource.h"

namespace Aether::Renderer
{

bool Mesh::Initialize(
    RHI::RHIDevice& device,
    RHI::RHICommandQueue& queue,
    RHI::RHIFence& fence,
    const MeshData& data)
{
    Shutdown();
    if (data.Vertices.empty() || data.Indices.empty())
    {
        return false;
    }

    const uint64_t vertexBytes = sizeof(Vertex) * data.Vertices.size();
    const uint64_t indexBytes = sizeof(uint32_t) * data.Indices.size();

    RHI::RHIBufferDesc vertexUploadDesc{};
    vertexUploadDesc.SizeInBytes = vertexBytes;
    vertexUploadDesc.Usage = RHI::RHIBufferUsage::CopySource;
    vertexUploadDesc.CPUAccessible = true;
    auto vertexUpload = device.CreateBuffer(vertexUploadDesc);
    if (!vertexUpload)
    {
        return false;
    }

    RHI::RHIBufferDesc indexUploadDesc{};
    indexUploadDesc.SizeInBytes = indexBytes;
    indexUploadDesc.Usage = RHI::RHIBufferUsage::CopySource;
    indexUploadDesc.CPUAccessible = true;
    auto indexUpload = device.CreateBuffer(indexUploadDesc);
    if (!indexUpload)
    {
        return false;
    }

    void* vertexMapped = vertexUpload->Map();
    void* indexMapped = indexUpload->Map();
    if (!vertexMapped || !indexMapped)
    {
        vertexUpload->Unmap();
        indexUpload->Unmap();
        return false;
    }
    std::memcpy(vertexMapped, data.Vertices.data(), vertexBytes);
    std::memcpy(indexMapped, data.Indices.data(), indexBytes);
    vertexUpload->Unmap();
    indexUpload->Unmap();

    RHI::RHIBufferDesc vertexDesc{};
    vertexDesc.SizeInBytes = vertexBytes;
    vertexDesc.Usage = RHI::RHIBufferUsage::Vertex | RHI::RHIBufferUsage::CopyDest;
    vertexDesc.DebugName = "MeshVertexBuffer";
    m_vertexBuffer = device.CreateBuffer(vertexDesc);

    RHI::RHIBufferDesc indexDesc{};
    indexDesc.SizeInBytes = indexBytes;
    indexDesc.Usage = RHI::RHIBufferUsage::Index | RHI::RHIBufferUsage::CopyDest;
    indexDesc.DebugName = "MeshIndexBuffer";
    m_indexBuffer = device.CreateBuffer(indexDesc);

    auto uploadList = device.CreateCommandList(RHI::RHICommandQueueType::Direct);
    if (!m_vertexBuffer || !m_indexBuffer || !uploadList)
    {
        AETHER_LOG_ERROR("Renderer", "Failed to allocate mesh GPU resources");
        Shutdown();
        return false;
    }

    if (!uploadList->Reset())
    {
        Shutdown();
        return false;
    }

    uploadList->TransitionBarrier(
        *m_vertexBuffer, RHI::RHIResourceState::Common, RHI::RHIResourceState::CopyDest);
    uploadList->TransitionBarrier(
        *m_indexBuffer, RHI::RHIResourceState::Common, RHI::RHIResourceState::CopyDest);
    uploadList->CopyBuffer(*m_vertexBuffer, 0, *vertexUpload, 0, vertexBytes);
    uploadList->CopyBuffer(*m_indexBuffer, 0, *indexUpload, 0, indexBytes);
    uploadList->TransitionBarrier(
        *m_vertexBuffer, RHI::RHIResourceState::CopyDest, RHI::RHIResourceState::Common);
    uploadList->TransitionBarrier(
        *m_indexBuffer, RHI::RHIResourceState::CopyDest, RHI::RHIResourceState::Common);

    if (!uploadList->Close())
    {
        Shutdown();
        return false;
    }

    queue.Execute(*uploadList);
    queue.Signal(fence, 1);
    if (!fence.Wait(1))
    {
        AETHER_LOG_ERROR("Renderer", "Mesh upload fence wait failed");
        Shutdown();
        return false;
    }

    m_vertexCount = static_cast<uint32_t>(data.Vertices.size());
    m_indexCount = static_cast<uint32_t>(data.Indices.size());
    return true;
}

void Mesh::Shutdown()
{
    m_indexBuffer.reset();
    m_vertexBuffer.reset();
    m_vertexCount = 0;
    m_indexCount = 0;
}

MeshData MeshFactory::CreateTriangle()
{
    MeshData data;
    const Math::Vector3 normal{ 0.0f, 0.0f, -1.0f };
    const Math::Vector4 white = Math::Vector4::One();
    data.Vertices = {
        { { -0.6f, -0.6f, 0.0f }, normal, white },
        { {  0.6f, -0.6f, 0.0f }, normal, white },
        { {  0.0f,  0.6f, 0.0f }, normal, white }
    };
    // Clockwise in NDC matches D3D12's default FrontCounterClockwise = FALSE.
    data.Indices = { 0, 2, 1 };
    return data;
}

MeshData MeshFactory::CreateCube()
{
    // Front faces are CW in NDC for D3D12's default FrontCounterClockwise = FALSE.
    // Tangent axes u,v satisfy cross(u, v) == -normal, and indices are reversed
    // so the outward-facing side is front-facing.
    MeshData data;
    const Math::Vector4 white = Math::Vector4::One();
    const float h = 0.5f;

    struct Face
    {
        Math::Vector3 Normal;
        Math::Vector3 Center;
        Math::Vector3 U;
        Math::Vector3 V;
    };

    const Face faces[] = {
        { {  0.0f,  0.0f, -1.0f }, {  0.0f,  0.0f, -h }, {  h, 0.0f, 0.0f }, { 0.0f,  h, 0.0f } },
        { {  0.0f,  0.0f,  1.0f }, {  0.0f,  0.0f,  h }, { -h, 0.0f, 0.0f }, { 0.0f,  h, 0.0f } },
        { {  1.0f,  0.0f,  0.0f }, {  h,     0.0f,  0.0f }, { 0.0f, 0.0f,  h }, { 0.0f,  h, 0.0f } },
        { { -1.0f,  0.0f,  0.0f }, { -h,     0.0f,  0.0f }, { 0.0f, 0.0f, -h }, { 0.0f,  h, 0.0f } },
        { {  0.0f,  1.0f,  0.0f }, {  0.0f,  h,     0.0f }, {  h, 0.0f, 0.0f }, { 0.0f, 0.0f,  h } },
        { {  0.0f, -1.0f,  0.0f }, {  0.0f, -h,     0.0f }, {  h, 0.0f, 0.0f }, { 0.0f, 0.0f, -h } }
    };

    for (const Face& face : faces)
    {
        const uint32_t base = static_cast<uint32_t>(data.Vertices.size());
        data.Vertices.push_back({ face.Center - face.U - face.V, face.Normal, white });
        data.Vertices.push_back({ face.Center + face.U - face.V, face.Normal, white });
        data.Vertices.push_back({ face.Center + face.U + face.V, face.Normal, white });
        data.Vertices.push_back({ face.Center - face.U + face.V, face.Normal, white });
        data.Indices.push_back(base + 0);
        data.Indices.push_back(base + 2);
        data.Indices.push_back(base + 1);
        data.Indices.push_back(base + 0);
        data.Indices.push_back(base + 3);
        data.Indices.push_back(base + 2);
    }
    return data;
}

} // namespace Aether::Renderer
