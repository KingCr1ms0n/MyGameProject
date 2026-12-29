#include "Editor/Tools/Rendering/EnvironmentPreview.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace Aether::Editor
{

namespace
{

using Renderer::MeshData;
using Renderer::Vertex;

constexpr std::array<Math::Vector3, Scene::TerrainComponent::kLayerCount> kLayerColors = {{
    { 0.24f, 0.68f, 0.28f }, // grass
    { 0.54f, 0.54f, 0.56f }, // rock
    { 0.92f, 0.94f, 0.97f }, // snow
    { 0.88f, 0.78f, 0.52f }  // sand
}};

Vertex MakeVertex(const Math::Vector3& position, const Math::Vector3& normal,
    const Math::Vector2& uv, const Math::Vector3& color) noexcept
{
    return Vertex{ position, normal, uv, {}, Math::Vector4(color.X, color.Y, color.Z, 1.0f) };
}

void AppendCross(MeshData& out, const Math::Vector3& base, float width,
    float height, const Math::Vector3& color)
{
    const float hw = width * 0.5f;
    const Math::Vector3 n0{ 1.0f, 0.0f, 0.0f };
    const Math::Vector3 n1{ 0.0f, 0.0f, 1.0f };
    const auto quad = [&](const Math::Vector3& a, const Math::Vector3& b,
        const Math::Vector3& c, const Math::Vector3& d, const Math::Vector3& normal)
    {
        const uint32_t i = static_cast<uint32_t>(out.Vertices.size());
        out.Vertices.push_back(MakeVertex(a, normal, { 0.0f, 0.0f }, color));
        out.Vertices.push_back(MakeVertex(b, normal, { 1.0f, 0.0f }, color));
        out.Vertices.push_back(MakeVertex(c, normal, { 1.0f, 1.0f }, color));
        out.Vertices.push_back(MakeVertex(d, normal, { 0.0f, 1.0f }, color));
        // Emit both windings so the cross is visible from every direction.
        out.Indices.insert(out.Indices.end(), { i, i + 1u, i + 2u, i, i + 2u, i + 3u });
        out.Indices.insert(out.Indices.end(), { i, i + 2u, i + 1u, i, i + 3u, i + 2u });
    };
    const Math::Vector3 top = base + Math::Vector3{ 0.0f, height, 0.0f };
    quad(base + Math::Vector3{ -hw, 0.0f, 0.0f },
         base + Math::Vector3{  hw, 0.0f, 0.0f },
         top  + Math::Vector3{  hw, 0.0f, 0.0f },
         top  + Math::Vector3{ -hw, 0.0f, 0.0f }, n1);
    quad(base + Math::Vector3{ 0.0f, 0.0f, -hw },
         base + Math::Vector3{ 0.0f, 0.0f,  hw },
         top  + Math::Vector3{ 0.0f, 0.0f,  hw },
         top  + Math::Vector3{ 0.0f, 0.0f, -hw }, n0);
    // Horizontal canopy cap so top-down views and regressions see the foliage
    // instead of only the edge-on vertical crossed quads.
    const Math::Vector3 up{ 0.0f, 1.0f, 0.0f };
    quad(top + Math::Vector3{ -hw, 0.0f, -hw },
         top + Math::Vector3{  hw, 0.0f, -hw },
         top + Math::Vector3{  hw, 0.0f,  hw },
         top + Math::Vector3{ -hw, 0.0f,  hw }, up);
}

MeshData BuildTerrainMesh(const EnvironmentEditDocument& doc)
{
    MeshData out;
    const auto& terrain = doc.Terrain;
    // Opt-in: an untouched editor document does not inject a terrain plane into
    // the existing manor scene, so default Editor visuals stay unchanged.
    if (!terrain.IsValid() || doc.TouchedCells.empty()) return out;
    const uint32_t res = terrain.Resolution;
    const float spacing = terrain.Spacing();
    out.Vertices.reserve(static_cast<std::size_t>(res) * res);
    out.Indices.reserve(static_cast<std::size_t>(res - 1u) * (res - 1u) * 6u);

    for (uint32_t z = 0; z < res; ++z)
    {
        for (uint32_t x = 0; x < res; ++x)
        {
            const float px = terrain.Origin.X + static_cast<float>(x) * spacing;
            const float pz = terrain.Origin.Z + static_cast<float>(z) * spacing;
            float weights[Scene::TerrainComponent::kLayerCount] = {};
            terrain.LayerAt(px, pz, weights, Scene::TerrainComponent::kLayerCount);
            Math::Vector3 color{ 0.0f, 0.0f, 0.0f };
            for (std::size_t k = 0; k < kLayerColors.size(); ++k)
            {
                color = color + kLayerColors[k] * weights[k];
            }
            out.Vertices.push_back(MakeVertex(
                { px, terrain.HeightAt(px, pz), pz },
                terrain.NormalAt(px, pz),
                { px / 4.0f, pz / 4.0f }, color));
        }
    }
    for (uint32_t z = 0; z + 1u < res; ++z)
    {
        for (uint32_t x = 0; x + 1u < res; ++x)
        {
            const uint32_t i00 = z * res + x;
            const uint32_t i10 = i00 + 1u;
            const uint32_t i01 = i00 + res;
            const uint32_t i11 = i01 + 1u;
            out.Indices.insert(out.Indices.end(), { i00, i01, i10, i10, i01, i11 });
        }
    }
    return out;
}

MeshData BuildVegetationMesh(const EnvironmentEditDocument& doc,
    const World::VegetationSystem* vegetation)
{
    MeshData out;
    const auto& density = doc.DensityMap;
    if (!density.IsValid() && (!vegetation || vegetation->GetStats().InstanceCount == 0u))
    {
        return out;
    }
    // Density-map authoring is authoritative for the editor preview; when the
    // map is valid, sample it on a 2-cell stride to bound triangle counts.
    if (density.IsValid())
    {
        const uint32_t res = density.GetResolution();
        const float spacing = density.GetWorldSize() / static_cast<float>(res - 1u);
        for (uint32_t z = 0; z < res; z += 2u)
        {
            for (uint32_t x = 0; x < res; x += 2u)
            {
                const float d = density.At(x, z);
                if (d <= 0.18f) continue;
                const std::size_t index = static_cast<std::size_t>(z) * res + x;
                const uint32_t speciesId = index < doc.SpeciesIds.size()
                    ? doc.SpeciesIds[index] : 0u;
                const auto* species = doc.FindSpecies(speciesId);
                const Math::Vector3 tint = species ? species->Color : Math::Vector3{ 0.2f, 0.7f, 0.25f };
                const float px = static_cast<float>(x) * spacing;
                const float pz = static_cast<float>(z) * spacing;
                const float py = doc.Terrain.IsValid() ? doc.Terrain.HeightAt(px, pz) : 0.0f;
                AppendCross(out, { px, py, pz },
                    0.55f + 0.75f * d, 1.1f + 1.6f * d,
                    tint * (0.45f + 0.55f * d));
            }
        }
    }
    return out;
}

MeshData BuildRoadMesh(const World::RoadSystem* roads)
{
    MeshData out;
    if (!roads || roads->GetMesh().IsEmpty()) return out;
    const auto& mesh = roads->GetMesh();
    out.Vertices.reserve(mesh.Vertices.size());
    out.Indices = mesh.Indices;
    const Math::Vector3 grass{ 0.24f, 0.68f, 0.28f };
    for (const auto& v : mesh.Vertices)
    {
        Math::Vector3 surface{ 0.30f, 0.31f, 0.34f };
        if (v.SurfaceType > 1.5f) surface = { 0.44f, 0.35f, 0.24f };
        else if (v.SurfaceType > 0.5f) surface = { 0.48f, 0.45f, 0.40f };
        if (v.ShoulderMask > 0.01f)
        {
            surface = surface * (1.0f - v.ShoulderMask) +
                Math::Vector3{ 0.55f, 0.52f, 0.46f } * v.ShoulderMask;
        }
        const float edge = std::clamp(v.EdgeMask, 0.0f, 1.0f);
        surface = surface * (1.0f - edge) + grass * edge;
        out.Vertices.push_back(MakeVertex(
            v.Position, v.Normal, v.UV, surface));
    }
    return out;
}

MeshData BuildWaterMesh(const EnvironmentEditDocument& doc,
    const World::WaterSystem* water)
{
    MeshData out;
    if (!water || water->GetMesh().IsEmpty()) return out;
    const auto& mesh = water->GetMesh();
    out.Vertices.reserve(mesh.Vertices.size());
    const Math::Vector3 shallow{ 0.28f, 0.68f, 0.92f };
    const Math::Vector3 deep{ 0.06f, 0.24f, 0.58f };
    const float shallowDepth = std::max(0.5f, water->GetConfig().ShallowDepth);
    for (const auto& v : mesh.Vertices)
    {
        const float t = std::clamp(v.Depth / shallowDepth, 0.0f, 1.0f);
        Math::Vector3 color = shallow * (1.0f - t) + deep * t;
        const float foam = std::clamp(v.Foam, 0.0f, 1.0f);
        color = color * (1.0f - foam) + Math::Vector3{ 0.92f, 0.96f, 1.0f } * foam;
        out.Vertices.push_back(MakeVertex(
            v.Position, v.Normal, v.UV, color));
    }
    // Clip the cell-streamed water surface to the authored circular regions so
    // Place/Resize/Remove water edits directly control the rendered extent.
    for (std::size_t i = 0; i + 2u < mesh.Indices.size(); i += 3u)
    {
        const auto& a = out.Vertices[mesh.Indices[i]].Position;
        const auto& b = out.Vertices[mesh.Indices[i + 1u]].Position;
        const auto& c = out.Vertices[mesh.Indices[i + 2u]].Position;
        const float cx = (a.X + b.X + c.X) / 3.0f;
        const float cz = (a.Z + b.Z + c.Z) / 3.0f;
        bool inside = false;
        for (const auto& region : doc.Waters)
        {
            if (!region.Enabled) continue;
            const float dx = cx - region.Center.X;
            const float dz = cz - region.Center.Z;
            if (dx * dx + dz * dz <= region.Radius * region.Radius)
            {
                inside = true;
                break;
            }
        }
        if (inside)
        {
            out.Indices.push_back(mesh.Indices[i]);
            out.Indices.push_back(mesh.Indices[i + 1u]);
            out.Indices.push_back(mesh.Indices[i + 2u]);
        }
    }
    return out;
}

} // namespace

std::vector<MeshData> EnvironmentPreview::BuildCpuMeshes(
    const EnvironmentEditDocument& document,
    const World::VegetationSystem* vegetation,
    const World::RoadSystem* roads,
    const World::WaterSystem* water)
{
    std::vector<MeshData> meshes;
    meshes.push_back(BuildTerrainMesh(document));
    meshes.push_back(BuildVegetationMesh(document, vegetation));
    meshes.push_back(BuildRoadMesh(roads));
    meshes.push_back(BuildWaterMesh(document, water));
    meshes.erase(std::remove_if(meshes.begin(), meshes.end(),
        [](const MeshData& m) { return m.Vertices.empty() || m.Indices.empty(); }),
        meshes.end());
    return meshes;
}

bool EnvironmentPreview::Initialize(RHI::RHIDevice& device,
    RHI::RHICommandQueue& queue, RHI::RHIFence& fence)
{
    m_device = &device;
    m_queue = &queue;
    m_fence = &fence;
    return true;
}

void EnvironmentPreview::Shutdown() noexcept
{
    m_meshes.clear();
    m_device = nullptr;
    m_queue = nullptr;
    m_fence = nullptr;
}

bool EnvironmentPreview::Rebuild(const EnvironmentEditDocument& document,
    const World::VegetationSystem* vegetation,
    const World::RoadSystem* roads,
    const World::WaterSystem* water)
{
    if (!IsInitialized()) return false;
    std::vector<std::unique_ptr<Renderer::Mesh>> next;
    for (auto& data : BuildCpuMeshes(document, vegetation, roads, water))
    {
        auto mesh = std::make_unique<Renderer::Mesh>();
        if (!mesh->Initialize(*m_device, *m_queue, *m_fence, data))
        {
            return false;
        }
        next.push_back(std::move(mesh));
    }
    m_meshes = std::move(next);
    return true;
}

void EnvironmentPreview::AppendRenderItems(
    std::vector<Renderer::RenderItem>& items) const
{
    for (const auto& mesh : m_meshes)
    {
        if (!mesh || !mesh->IsInitialized()) continue;
        Renderer::RenderItem item;
        item.Mesh = mesh.get();
        item.BaseColor = Math::Vector4::One();
        items.push_back(item);
    }
}

std::size_t EnvironmentPreview::GetTriangleCount() const noexcept
{
    std::size_t count = 0;
    for (const auto& mesh : m_meshes)
    {
        if (mesh) count += mesh->GetIndexCount() / 3u;
    }
    return count;
}

} // namespace Aether::Editor
