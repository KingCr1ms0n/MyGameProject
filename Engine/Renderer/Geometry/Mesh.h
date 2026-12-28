#pragma once

#include <cstdint>
#include <memory>
#include <vector>

#include "Core/Math/Vector2.h"
#include "Core/Math/Vector3.h"
#include "Core/Math/Vector4.h"
#include "RHI/RHIBuffer.h"
#include "RHI/RHICommandQueue.h"
#include "RHI/RHIDevice.h"
#include "RHI/RHIFence.h"

namespace Aether::RHI { class RHIContext; }

namespace Aether::Renderer
{

struct Vertex
{
    Math::Vector3 Position;
    Math::Vector3 Normal;
    Math::Vector2 UV{};
    Math::Vector4 Tangent{ 0.0f, 0.0f, 0.0f, 1.0f }; // xyz=tangent, w=bitangent sign
    Math::Vector4 Color = Math::Vector4::One();
};
static_assert(sizeof(Vertex) == 64, "Vertex layout must match the input layout");

struct MeshData
{
    std::vector<Vertex> Vertices;
    std::vector<uint32_t> Indices;
};

// GPU-resident indexed mesh. Upload is synchronous at initialization so the
// staging buffers and temporary command list can be released immediately.
class Mesh
{
public:
    static constexpr uint32_t kVertexStrideInBytes = sizeof(Vertex);

    bool Initialize(
        RHI::RHIDevice& device,
        RHI::RHICommandQueue& queue,
        RHI::RHIFence& fence,
        const MeshData& data,
        RHI::RHIContext* context = nullptr);
    // Re-uploads the vertex buffer in place (used by CPU skinning). Vertex
    // count must match the initialized mesh; the upload is fenced so the GPU
    // finishes reading the previous frame before the buffer is overwritten.
    bool UpdateVertices(
        RHI::RHIDevice& device,
        RHI::RHICommandQueue& queue,
        RHI::RHIFence& fence,
        const std::vector<Vertex>& vertices);
    void Shutdown();

    uint32_t GetVertexCount() const { return m_vertexCount; }
    uint32_t GetIndexCount() const { return m_indexCount; }
    const std::vector<Vertex>& GetVertices() const noexcept { return m_cpuVertices; }
    const std::vector<uint32_t>& GetIndices() const noexcept { return m_cpuIndices; }
    RHI::RHIBuffer& GetVertexBuffer() const { return *m_vertexBuffer; }
    RHI::RHIBuffer& GetIndexBuffer() const { return *m_indexBuffer; }
    bool IsInitialized() const { return m_vertexBuffer != nullptr; }
    const Math::Vector3& GetLocalMin() const { return m_localMin; }
    const Math::Vector3& GetLocalMax() const { return m_localMax; }

private:
    std::unique_ptr<RHI::RHIBuffer> m_vertexBuffer;
    std::unique_ptr<RHI::RHIBuffer> m_indexBuffer;
    uint32_t m_vertexCount = 0;
    uint32_t m_indexCount = 0;
    std::vector<Vertex> m_cpuVertices;
    std::vector<uint32_t> m_cpuIndices;
    Math::Vector3 m_localMin = Math::Vector3::Zero();
    Math::Vector3 m_localMax = Math::Vector3::Zero();
};

class MeshFactory
{
public:
    static MeshData CreateTriangle();
    static MeshData CreateCube();
    static MeshData CreateSphere(
        float radius = 1.0f, uint32_t slices = 32, uint32_t stacks = 16);
    static MeshData CreatePlane(float width = 2.0f, float height = 2.0f);

    // Derives per-vertex tangent and bitangent handedness from UV derivatives
    // so normal maps work consistently on any indexed mesh.
    static void ComputeTangents(MeshData& data);
};

} // namespace Aether::Renderer
