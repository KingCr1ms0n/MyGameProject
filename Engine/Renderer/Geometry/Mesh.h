#pragma once

#include <cstdint>
#include <memory>
#include <vector>

#include "Core/Math/Vector3.h"
#include "Core/Math/Vector4.h"
#include "RHI/RHIBuffer.h"
#include "RHI/RHICommandQueue.h"
#include "RHI/RHIDevice.h"
#include "RHI/RHIFence.h"

namespace Aether::Renderer
{

struct Vertex
{
    Math::Vector3 Position;
    Math::Vector3 Normal;
    Math::Vector4 Color = Math::Vector4::One();
};
static_assert(sizeof(Vertex) == 40, "Vertex layout must match the input layout");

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
        const MeshData& data);
    void Shutdown();

    uint32_t GetVertexCount() const { return m_vertexCount; }
    uint32_t GetIndexCount() const { return m_indexCount; }
    RHI::RHIBuffer& GetVertexBuffer() const { return *m_vertexBuffer; }
    RHI::RHIBuffer& GetIndexBuffer() const { return *m_indexBuffer; }
    bool IsInitialized() const { return m_vertexBuffer != nullptr; }

private:
    std::unique_ptr<RHI::RHIBuffer> m_vertexBuffer;
    std::unique_ptr<RHI::RHIBuffer> m_indexBuffer;
    uint32_t m_vertexCount = 0;
    uint32_t m_indexCount = 0;
};

class MeshFactory
{
public:
    static MeshData CreateTriangle();
    static MeshData CreateCube();
    static MeshData CreateSphere(
        float radius = 1.0f, uint32_t slices = 32, uint32_t stacks = 16);
};

} // namespace Aether::Renderer
