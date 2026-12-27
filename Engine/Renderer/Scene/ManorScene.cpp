#include "Renderer/Scene/ManorScene.h"

#include "Core/Logging/Log.h"
#include "Renderer/Geometry/Mesh.h"
#include "Renderer/Material/PBRMaterial.h"
#include "Renderer/Renderer.h"
#include "RHI/RHICommandQueue.h"
#include "RHI/RHIDevice.h"
#include "RHI/RHIFence.h"

namespace Aether::Renderer
{

bool ManorScene::Initialize(
    RHI::RHIDevice& device,
    RHI::RHICommandQueue& queue,
    RHI::RHIFence& fence,
    Renderer& renderer,
    RHI::RHIFormat colorFormat,
    const Texture2D* normalTexture)
{
    Shutdown();
    m_geometry = ManorGeometry::Build();
    const auto& materials = ManorGeometry::GetMaterials();

    for (uint32_t i = 0; i < kManorMaterialSlotCount; ++i)
    {
        const MeshData& data = m_geometry.Parts[i].Data;
        if (data.Vertices.empty() || data.Indices.empty())
        {
            AETHER_LOG_ERROR("ManorScene", "Empty procedural geometry for material slot ", i);
            Shutdown();
            return false;
        }

        auto mesh = std::make_unique<Mesh>();
        if (!mesh->Initialize(device, queue, fence, data))
        {
            AETHER_LOG_ERROR("ManorScene", "Failed to upload mesh for '",
                materials[i].Name, "'");
            Shutdown();
            return false;
        }

        PBRMaterialDesc desc;
        desc.ColorTargetFormat = colorFormat;
        desc.DepthStencilFormat = RHI::RHIFormat::D32_FLOAT;
        desc.CullMode = RHI::RHICullMode::Back;
        desc.NormalTexture = normalTexture;

        PBRMaterialParams params;
        params.BaseColor = materials[i].BaseColor;
        params.Metallic = materials[i].Metallic;
        params.Roughness = materials[i].Roughness;
        params.EmissiveColor = materials[i].EmissiveColor;
        params.EmissiveIntensity = materials[i].EmissiveIntensity;

        auto material = std::make_unique<PBRMaterial>();
        if (!material->Initialize(device, renderer.GetShaderCompiler(),
                renderer.GetPBRShaderPath(), desc, params))
        {
            AETHER_LOG_ERROR("ManorScene", "Failed to initialize PBR material '",
                materials[i].Name, "'");
            Shutdown();
            return false;
        }

        m_meshes[i] = std::move(mesh);
        m_materials[i] = std::move(material);
        ++m_materialCount;
    }

    m_initialized = true;
    AETHER_LOG_INFO("ManorScene", "Procedural manor ready: ",
        m_geometry.VertexCount, " vertices, ", m_geometry.TriangleCount,
        " triangles, ", m_materialCount, " materials");
    return true;
}

void ManorScene::Shutdown()
{
    for (auto& material : m_materials) material.reset();
    for (auto& mesh : m_meshes) mesh.reset();
    m_materialCount = 0;
    m_geometry = ManorGeometryData{};
    m_initialized = false;
}

void ManorScene::BuildFrame(ManorFrameData& out) const
{
    out = ManorFrameData{};
    if (!m_initialized) return;

    out.Items.reserve(kManorMaterialSlotCount);
    for (uint32_t i = 0; i < kManorMaterialSlotCount; ++i)
    {
        RenderItem item;
        item.Mesh = m_meshes[i].get();
        item.PBR = m_materials[i].get();
        item.Model = Math::Matrix4x4::Identity();
        item.NormalMatrix = Math::Matrix4x4::Identity();
        item.BaseColor = Math::Vector4::One();
        out.Items.push_back(item);
    }

    // Low warm sun hitting the front facade (travel direction), matching the
    // glTF manor so deep roof overhangs cast eave shadows without blacking out
    // the full facade.
    out.LightDirection = { -0.759f, -0.375f, 0.532f, 0.0f };
    out.LightColor = { 2.00f, 1.75f, 1.40f, 0.0f };
    out.AmbientLight = { 0.05f, 0.05f, 0.06f, 0.0f };

    // Lantern point lights and a gentle facade accent spot light.
    out.LocalLights.push_back(Light::MakePoint(
        { -3.6f, 1.95f, -4.75f }, { 1.0f, 0.62f, 0.28f }, 10.0f, 11.0f));
    out.LocalLights.push_back(Light::MakePoint(
        {  3.6f, 1.95f, -4.75f }, { 1.0f, 0.62f, 0.28f }, 10.0f, 11.0f));
    const Math::Vector3 spotPos{ -8.5f, 7.5f, -9.5f };
    const Math::Vector3 spotTarget{ 0.0f, 3.0f, -2.0f };
    out.LocalLights.push_back(Light::MakeSpot(
        spotPos, (spotTarget - spotPos).Normalize(),
        { 0.95f, 0.90f, 0.78f }, 18.0f, 34.0f, 24.0f, 44.0f));
}

} // namespace Aether::Renderer
