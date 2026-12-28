#include "Renderer/Geometry/Mesh.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "Core/Logging/Log.h"
#include "Renderer/Optimization/GpuResourcePool.h"
#include "RHI/RHICommandList.h"
#include "RHI/RHIContext.h"
#include "RHI/RHIResource.h"

namespace Aether::Renderer
{

bool Mesh::Initialize(
    RHI::RHIDevice& device,
    RHI::RHICommandQueue& queue,
    RHI::RHIFence& fence,
    const MeshData& data,
    RHI::RHIContext* context)
{
    Shutdown();
    const bool asyncUpload = context != nullptr && context->IsAsyncUploadEnabled();
    if (data.Vertices.empty() || data.Indices.empty())
    {
        return false;
    }

    const uint64_t vertexBytes = sizeof(Vertex) * data.Vertices.size();
    const uint64_t indexBytes = sizeof(uint32_t) * data.Indices.size();

    auto vertexUpload = GlobalUploadBufferPool().Acquire(device, vertexBytes);
    if (!vertexUpload)
    {
        return false;
    }

    auto indexUpload = GlobalUploadBufferPool().Acquire(device, indexBytes);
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

    if (!m_vertexBuffer || !m_indexBuffer)
    {
        AETHER_LOG_ERROR("Renderer", "Failed to allocate mesh GPU resources");
        Shutdown();
        return false;
    }

    if (asyncUpload)
    {
        RHI::RHIContext::AsyncUploadRequest request;
        request.RecordCopy = [this, vertexUpload, indexUpload, vertexBytes, indexBytes](
            RHI::RHICommandList& copyList)
        {
            copyList.CopyBuffer(*m_vertexBuffer, 0, *vertexUpload, 0, vertexBytes);
            copyList.CopyBuffer(*m_indexBuffer, 0, *indexUpload, 0, indexBytes);
        };
        // Both buffers remain in COMMON layout across the Copy queue; after
        // the GPU-side fence wait they are immediately usable on Direct.
        request.KeepAlive.push_back(vertexUpload);
        request.KeepAlive.push_back(indexUpload);
        context->AsyncUpload(std::move(request));
    }
    else
    {
        auto uploadList = device.CreateCommandList(RHI::RHICommandQueueType::Direct);
        if (!uploadList)
        {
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
        // Fence values must be strictly monotonic when the caller shares one fence
        // across multiple uploads (Renderer::Initialize uploads four meshes with a
        // single upload fence). Reusing a constant value lets subsequent Wait()
        // calls return immediately, destroying upload buffers before the GPU reads
        // them and racing the command stream.
        const uint64_t fenceValue = fence.GetCompletedValue() + 1;
        queue.Signal(fence, fenceValue);
        if (!fence.Wait(fenceValue))
        {
            AETHER_LOG_ERROR("Renderer", "Mesh upload fence wait failed");
            Shutdown();
            return false;
        }
    }

    m_localMin = data.Vertices.front().Position;
    m_localMax = data.Vertices.front().Position;
    for (const Vertex& vertex : data.Vertices)
    {
        m_localMin.X = std::min(m_localMin.X, vertex.Position.X);
        m_localMin.Y = std::min(m_localMin.Y, vertex.Position.Y);
        m_localMin.Z = std::min(m_localMin.Z, vertex.Position.Z);
        m_localMax.X = std::max(m_localMax.X, vertex.Position.X);
        m_localMax.Y = std::max(m_localMax.Y, vertex.Position.Y);
        m_localMax.Z = std::max(m_localMax.Z, vertex.Position.Z);
    }
    m_vertexCount = static_cast<uint32_t>(data.Vertices.size());
    m_indexCount = static_cast<uint32_t>(data.Indices.size());
    m_cpuVertices = data.Vertices;
    m_cpuIndices = data.Indices;
    return true;
}

bool Mesh::UpdateVertices(
    RHI::RHIDevice& device,
    RHI::RHICommandQueue& queue,
    RHI::RHIFence& fence,
    const std::vector<Vertex>& vertices)
{
    if (!m_vertexBuffer || vertices.size() != m_vertexCount || vertices.empty())
    {
        return false;
    }
    const uint64_t vertexBytes = sizeof(Vertex) * vertices.size();
    auto upload = GlobalUploadBufferPool().Acquire(device, vertexBytes);
    if (!upload)
    {
        return false;
    }
    void* mapped = upload->Map();
    if (!mapped)
    {
        return false;
    }
    std::memcpy(mapped, vertices.data(), vertexBytes);
    upload->Unmap();
    m_cpuVertices = vertices;

    auto uploadList = device.CreateCommandList(RHI::RHICommandQueueType::Direct);
    if (!uploadList || !uploadList->Reset())
    {
        return false;
    }
    uploadList->TransitionBarrier(
        *m_vertexBuffer, RHI::RHIResourceState::Common, RHI::RHIResourceState::CopyDest);
    uploadList->CopyBuffer(*m_vertexBuffer, 0, *upload, 0, vertexBytes);
    uploadList->TransitionBarrier(
        *m_vertexBuffer, RHI::RHIResourceState::CopyDest, RHI::RHIResourceState::Common);
    if (!uploadList->Close())
    {
        return false;
    }
    queue.Execute(*uploadList);
    const uint64_t fenceValue = fence.GetCompletedValue() + 1;
    queue.Signal(fence, fenceValue);
    if (!fence.Wait(fenceValue))
    {
        AETHER_LOG_ERROR("Renderer", "Skinned mesh vertex upload fence wait failed");
        return false;
    }
    return true;
}

void Mesh::Shutdown()
{
    m_indexBuffer.reset();
    m_vertexBuffer.reset();
    m_vertexCount = 0;
    m_indexCount = 0;
    m_localMin = Math::Vector3::Zero();
    m_localMax = Math::Vector3::Zero();
}

MeshData MeshFactory::CreateTriangle()
{
    MeshData data;
    const Math::Vector3 normal{ 0.0f, 0.0f, -1.0f };
    const Math::Vector4 white = Math::Vector4::One();
    data.Vertices = {
        { { -0.6f, -0.6f, 0.0f }, normal, { 0.0f, 1.0f }, {}, white },
        { {  0.6f, -0.6f, 0.0f }, normal, { 1.0f, 1.0f }, {}, white },
        { {  0.0f,  0.6f, 0.0f }, normal, { 0.5f, 0.0f }, {}, white }
    };
    // Clockwise in NDC matches D3D12's default FrontCounterClockwise = FALSE.
    data.Indices = { 0, 2, 1 };
    ComputeTangents(data);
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
        data.Vertices.push_back({ face.Center - face.U - face.V, face.Normal, { 0.0f, 1.0f }, {}, white });
        data.Vertices.push_back({ face.Center + face.U - face.V, face.Normal, { 1.0f, 1.0f }, {}, white });
        data.Vertices.push_back({ face.Center + face.U + face.V, face.Normal, { 1.0f, 0.0f }, {}, white });
        data.Vertices.push_back({ face.Center - face.U + face.V, face.Normal, { 0.0f, 0.0f }, {}, white });
        data.Indices.push_back(base + 0);
        data.Indices.push_back(base + 2);
        data.Indices.push_back(base + 1);
        data.Indices.push_back(base + 0);
        data.Indices.push_back(base + 3);
        data.Indices.push_back(base + 2);
    }
    ComputeTangents(data);
    return data;
}

MeshData MeshFactory::CreateSphere(float radius, uint32_t slices, uint32_t stacks)
{
    MeshData data;
    if (radius <= 0.0f || slices < 3 || stacks < 2)
    {
        return data;
    }

    const Math::Vector4 white = Math::Vector4::One();
    const float pi = 3.14159265359f;
    const float twoPi = 2.0f * pi;

    data.Vertices.reserve(static_cast<std::size_t>(slices + 1) * (stacks + 1));
    data.Indices.reserve(static_cast<std::size_t>(slices) * (stacks - 1) * 6);

    for (uint32_t row = 0; row <= stacks; ++row)
    {
        const float phi = (static_cast<float>(row) / stacks) * pi;
        const float sinPhi = std::sin(phi);
        const float cosPhi = std::cos(phi);

        for (uint32_t col = 0; col <= slices; ++col)
        {
            const float theta = (static_cast<float>(col) / slices) * twoPi;
            const float sinTheta = std::sin(theta);
            const float cosTheta = std::cos(theta);
            const Math::Vector3 normal{
                sinPhi * sinTheta, cosPhi, sinPhi * cosTheta
            };
            const Math::Vector2 uv{
                static_cast<float>(col) / slices,
                static_cast<float>(row) / stacks
            };
            data.Vertices.push_back({ normal * radius, normal, uv, {}, white });
        }
    }

    const uint32_t stride = slices + 1;
    for (uint32_t row = 0; row < stacks; ++row)
    {
        for (uint32_t col = 0; col < slices; ++col)
        {
            const uint32_t a = row * stride + col;
            const uint32_t b = a + 1;
            const uint32_t c = (row + 1) * stride + col + 1;
            const uint32_t d = (row + 1) * stride + col;

            // cross(c-a, b-a) aligns with the outward normal for FrontCounterClockwise=FALSE.
            // Skip triangles that collapse at the north/south poles.
            if (row > 0)
            {
                data.Indices.push_back(a);
                data.Indices.push_back(c);
                data.Indices.push_back(b);
            }
            if (row + 1 < stacks)
            {
                data.Indices.push_back(a);
                data.Indices.push_back(d);
                data.Indices.push_back(c);
            }
        }
    }
    ComputeTangents(data);
    return data;
}

MeshData MeshFactory::CreatePlane(float width, float height)
{
    MeshData data;
    if (width <= 0.0f || height <= 0.0f)
    {
        return data;
    }

    const Math::Vector3 normal{ 0.0f, 0.0f, -1.0f }; // faces a camera at -Z
    const Math::Vector4 white = Math::Vector4::One();
    const float hw = width * 0.5f;
    const float hh = height * 0.5f;
    data.Vertices = {
        { { -hw, -hh, 0.0f }, normal, { 0.0f, 1.0f }, {}, white },
        { {  hw, -hh, 0.0f }, normal, { 1.0f, 1.0f }, {}, white },
        { {  hw,  hh, 0.0f }, normal, { 1.0f, 0.0f }, {}, white },
        { { -hw,  hh, 0.0f }, normal, { 0.0f, 0.0f }, {}, white }
    };
    // Clockwise in NDC matches D3D12's default FrontCounterClockwise = FALSE.
    data.Indices = { 0, 2, 1, 0, 3, 2 };
    ComputeTangents(data);
    return data;
}

void MeshFactory::ComputeTangents(MeshData& data)
{
    const std::size_t vertexCount = data.Vertices.size();
    std::vector<Math::Vector3> tangentSum(vertexCount, Math::Vector3::Zero());
    std::vector<Math::Vector3> bitangentSum(vertexCount, Math::Vector3::Zero());

    for (std::size_t i = 0; i + 2 < data.Indices.size(); i += 3)
    {
        const uint32_t i0 = data.Indices[i];
        const uint32_t i1 = data.Indices[i + 1];
        const uint32_t i2 = data.Indices[i + 2];
        if (i0 >= vertexCount || i1 >= vertexCount || i2 >= vertexCount)
        {
            continue;
        }

        const Vertex& v0 = data.Vertices[i0];
        const Vertex& v1 = data.Vertices[i1];
        const Vertex& v2 = data.Vertices[i2];
        const Math::Vector3 e1 = v1.Position - v0.Position;
        const Math::Vector3 e2 = v2.Position - v0.Position;
        const float du1 = v1.UV.X - v0.UV.X;
        const float dv1 = v1.UV.Y - v0.UV.Y;
        const float du2 = v2.UV.X - v0.UV.X;
        const float dv2 = v2.UV.Y - v0.UV.Y;
        const float determinant = du1 * dv2 - du2 * dv1;
        if (std::fabs(determinant) < 1e-8f)
        {
            continue;
        }

        const float invDet = 1.0f / determinant;
        const Math::Vector3 tangent = (e1 * dv2 - e2 * dv1) * invDet;
        const Math::Vector3 bitangent = (e2 * du1 - e1 * du2) * invDet;
        for (const uint32_t index : { i0, i1, i2 })
        {
            tangentSum[index] += tangent;
            bitangentSum[index] += bitangent;
        }
    }

    for (std::size_t i = 0; i < vertexCount; ++i)
    {
        Vertex& vertex = data.Vertices[i];
        const Math::Vector3 n = vertex.Normal.Normalize();
        Math::Vector3 t = tangentSum[i] - n * tangentSum[i].Dot(n);
        if (t.LengthSquared() < 1e-10f)
        {
            const Math::Vector3 reference =
                std::fabs(n.Y) < 0.9f ? Math::Vector3::UnitY() : Math::Vector3::UnitX();
            t = reference.Cross(n);
        }
        t = t.Normalize();
        const Math::Vector3 b = n.Cross(t);
        const float sign = b.Dot(bitangentSum[i]) >= 0.0f ? 1.0f : -1.0f;
        vertex.Tangent = { t.X, t.Y, t.Z, sign };
    }
}

} // namespace Aether::Renderer
