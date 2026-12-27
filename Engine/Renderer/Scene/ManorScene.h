#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <vector>

#include "Core/Math/Vector3.h"
#include "Core/Math/Vector4.h"
#include "Renderer/Geometry/ManorGeometry.h"
#include "Renderer/Lighting/Light.h"
#include "Renderer/Scene/RenderItem.h"
#include "RHI/RHITypes.h"

namespace Aether::RHI
{
class RHIDevice;
class RHICommandQueue;
class RHIFence;
}

namespace Aether::Renderer
{

class Mesh;
class PBRMaterial;
class Renderer;
class Texture2D;

struct ManorFrameData
{
    std::vector<RenderItem> Items;
    std::vector<Light> LocalLights;
    // Main directional sun (matches SceneFrameData contract with Renderer).
    Math::Vector4 LightDirection{ -0.45f, -0.62f, 0.64f, 0.0f };
    Math::Vector4 LightColor{ 2.00f, 1.75f, 1.40f, 0.0f };
    Math::Vector4 AmbientLight{ 0.05f, 0.05f, 0.06f, 0.0f };
    Math::Vector3 SuggestedCameraPosition{ 0.0f, 3.6f, -18.0f };
    Math::Vector3 SuggestedCameraTarget{ 0.0f, 4.0f, 1.0f };
};

// GPU residency and frame assembly for the procedural manor. Serves as the
// first step of the estate rendering milestone; a real glTF manor can later
// replace the same RenderItem / Light contract without touching the renderer.
class ManorScene
{
public:
    bool Initialize(
        RHI::RHIDevice& device,
        RHI::RHICommandQueue& queue,
        RHI::RHIFence& fence,
        Renderer& renderer,
        RHI::RHIFormat colorFormat,
        const Texture2D* normalTexture = nullptr);
    void Shutdown();
    bool IsInitialized() const noexcept { return m_initialized; }

    void BuildFrame(ManorFrameData& out) const;

    uint32_t GetTriangleCount() const noexcept { return m_geometry.TriangleCount; }
    uint32_t GetVertexCount() const noexcept { return m_geometry.VertexCount; }
    const ManorGeometryData& GetGeometry() const noexcept { return m_geometry; }
    std::size_t GetMaterialCount() const noexcept { return m_materialCount; }

private:
    ManorGeometryData m_geometry;
    std::array<std::unique_ptr<Mesh>, kManorMaterialSlotCount> m_meshes;
    std::array<std::unique_ptr<PBRMaterial>, kManorMaterialSlotCount> m_materials;
    std::size_t m_materialCount = 0;
    bool m_initialized = false;
};

} // namespace Aether::Renderer
