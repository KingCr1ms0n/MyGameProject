#pragma once

// OW-024 deterministic open world integration test scene.
//
// Loads Content/Scenes/OpenWorldTest.scene.json through the real SceneSerializer
// and turns its serialized terrain chunks, vegetation anchors, lake, spline road,
// partition boundaries, player character and NPCs into a fixed, pixel-stable
// render harness. Eight camera presets provide golden baselines for terrain,
// vegetation, water, road, world partition, gameplay and two 1280x720 high
// resolution views, plus explicit perturbation hooks for regression detection.

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include "AtmosphereGoldenScene.h"
#include "RenderProbe.h"

#include "Core/Math/MathUtils.h"
#include "Core/Math/Matrix4x4.h"
#include "Core/Math/Vector3.h"
#include "Core/Math/Vector4.h"
#include "Platform/Windows/Win32Window.h"
#include "Renderer/Geometry/Mesh.h"
#include "Renderer/Material/PBRMaterial.h"
#include "Renderer/Renderer.h"
#include "Renderer/Scene/Camera.h"
#include "Renderer/Texture/EnvironmentMap.h"
#include "RHI/RHIContext.h"
#include "RHI/RHIDevice.h"
#include "Scene/Component/CharacterComponent.h"
#include "Scene/Component/NpcComponent.h"
#include "Scene/Component/TerrainComponent.h"
#include "Scene/Component/TransformComponent.h"
#include "Scene/Serialization/SceneSerializer.h"
#include "Scene/World.h"

namespace Aether::Test
{

class OpenWorldGoldenScene
{
public:
    static constexpr uint32_t kWidth = 320u;
    static constexpr uint32_t kHeight = 240u;
    static constexpr uint32_t kHighResWidth = 1280u;
    static constexpr uint32_t kHighResHeight = 720u;
    static constexpr uint32_t kWarmupFrames = 4u;

    static constexpr const char* kTerrainBaselineFileName = "OpenWorldTerrainGolden.png";
    static constexpr const char* kVegetationBaselineFileName = "OpenWorldVegetationGolden.png";
    static constexpr const char* kWaterBaselineFileName = "OpenWorldWaterGolden.png";
    static constexpr const char* kRoadBaselineFileName = "OpenWorldRoadGolden.png";
    static constexpr const char* kWorldPartitionBaselineFileName =
        "OpenWorldPartitionGolden.png";
    static constexpr const char* kGameplayBaselineFileName = "OpenWorldGameplayGolden.png";
    static constexpr const char* kHighResOverviewBaselineFileName =
        "OpenWorldHighResOverviewGolden.png";
    static constexpr const char* kHighResGameplayBaselineFileName =
        "OpenWorldHighResGameplayGolden.png";

    enum class CameraPreset
    {
        Terrain,
        Vegetation,
        Water,
        Road,
        WorldPartition,
        Gameplay,
        HighResOverview,
        HighResGameplay,
    };

    // Shared atmosphere grade for open world views. Compared with the close-up
    // Stage 11 golden scene, fog density and aerial perspective are reduced so
    // terrain splat layers, vegetation, water and road remain legible at
    // 20-60 m viewing distances while still exercising atmospheric scattering.
    static Renderer::Stage7Config OpenWorldConfig()
    {
        Renderer::Stage7Config config = AtmosphereGoldenScene::GoldenConfig();
        config.FogDensity = 0.0015f;
        config.AerialPerspective = 0.05f;
        config.HighlightWarmth = 0.35f;
        config.Temperature = 0.10f;
        config.Exposure = 0.68f;
        config.Contrast = 1.24f;
        config.Saturation = 1.25f;
        config.DOFStrength = 0.25f;
        config.MotionBlurStrength = 0.25f;
        return config;
    }

    static constexpr std::array<CameraPreset, 8u> AllPresets()
    {
        return {{
            CameraPreset::Terrain,
            CameraPreset::Vegetation,
            CameraPreset::Water,
            CameraPreset::Road,
            CameraPreset::WorldPartition,
            CameraPreset::Gameplay,
            CameraPreset::HighResOverview,
            CameraPreset::HighResGameplay,
        }};
    }

    static const char* PresetName(CameraPreset preset)
    {
        switch (preset)
        {
        case CameraPreset::Terrain: return "terrain";
        case CameraPreset::Vegetation: return "vegetation";
        case CameraPreset::Water: return "water";
        case CameraPreset::Road: return "road";
        case CameraPreset::WorldPartition: return "worldpartition";
        case CameraPreset::Gameplay: return "gameplay";
        case CameraPreset::HighResOverview: return "highres_overview";
        case CameraPreset::HighResGameplay: return "highres_gameplay";
        }
        return "terrain";
    }

    static const char* BaselineFileName(CameraPreset preset)
    {
        switch (preset)
        {
        case CameraPreset::Terrain: return kTerrainBaselineFileName;
        case CameraPreset::Vegetation: return kVegetationBaselineFileName;
        case CameraPreset::Water: return kWaterBaselineFileName;
        case CameraPreset::Road: return kRoadBaselineFileName;
        case CameraPreset::WorldPartition: return kWorldPartitionBaselineFileName;
        case CameraPreset::Gameplay: return kGameplayBaselineFileName;
        case CameraPreset::HighResOverview: return kHighResOverviewBaselineFileName;
        case CameraPreset::HighResGameplay: return kHighResGameplayBaselineFileName;
        }
        return kTerrainBaselineFileName;
    }

    static bool IsHighRes(CameraPreset preset)
    {
        return preset == CameraPreset::HighResOverview ||
               preset == CameraPreset::HighResGameplay;
    }

    static uint32_t Width(CameraPreset preset)
    {
        return IsHighRes(preset) ? kHighResWidth : kWidth;
    }

    static uint32_t Height(CameraPreset preset)
    {
        return IsHighRes(preset) ? kHighResHeight : kHeight;
    }

    static std::size_t ExpectedPixelCount(CameraPreset preset)
    {
        return static_cast<std::size_t>(Width(preset)) * Height(preset) * 4u;
    }

    static std::filesystem::path ScenePath()
    {
#ifdef AETHER_OPENWORLD_SCENE_PATH
        return std::filesystem::path(AETHER_OPENWORLD_SCENE_PATH);
#else
        return std::filesystem::path("Content/Scenes/OpenWorldTest.scene.json");
#endif
    }

    // Deterministic deviations applied to a golden capture. Each preset has
    // at least two meaningful perturbations so regression detection is proven
    // for lighting, atmosphere, camera and content-level changes.
    struct RenderOptions
    {
        bool TerrainEnabled = true;
        bool VegetationEnabled = true;
        bool WaterEnabled = true;
        bool RoadEnabled = true;
        bool PartitionEnabled = true;
        bool GameplayEnabled = true;
        float SunAzimuthDeltaDegrees = 0.0f;
        float SunElevationDeltaDegrees = 0.0f;
        float ExposureDelta = 0.0f;
        float FogDensityScale = 1.0f;
        Math::Vector3 CameraOffset = Math::Vector3::Zero();
        float CameraYawDeltaDegrees = 0.0f;
    };

    struct Perturbation
    {
        const char* Name = nullptr;
        RenderOptions Options{};
    };

    static std::vector<Perturbation> PerturbationsFor(CameraPreset preset)
    {
        RenderOptions sun;
        sun.SunAzimuthDeltaDegrees = 38.0f;
        sun.SunElevationDeltaDegrees = -8.0f;

        RenderOptions atmosphere;
        atmosphere.ExposureDelta = -0.28f;
        atmosphere.FogDensityScale = 2.4f;

        RenderOptions camera;
        camera.CameraYawDeltaDegrees = 9.0f;
        camera.CameraOffset = { 2.0f, -1.0f, 1.5f };

        RenderOptions content;
        switch (preset)
        {
        case CameraPreset::Terrain:
            content.VegetationEnabled = false;
            break;
        case CameraPreset::Vegetation:
            content.TerrainEnabled = false;
            break;
        case CameraPreset::Water:
            content.WaterEnabled = false;
            break;
        case CameraPreset::Road:
            content.RoadEnabled = false;
            break;
        case CameraPreset::WorldPartition:
            content.PartitionEnabled = false;
            break;
        case CameraPreset::Gameplay:
            content.GameplayEnabled = false;
            break;
        case CameraPreset::HighResOverview:
            content.VegetationEnabled = false;
            break;
        case CameraPreset::HighResGameplay:
            content.GameplayEnabled = false;
            break;
        }

        return {
            { "sun_direction", sun },
            { "atmosphere_exposure_fog", atmosphere },
            { "camera_pose", camera },
            { "content_group", content },
        };
    }

    bool Initialize()
    {
        if (!m_window.Initialize(L"AetherEngine OW-024 Open World Golden",
                kWidth, kHeight))
        {
            return false;
        }
        m_window.Show();
        m_device = RHI::RHICreateDevice(RHI::RHIBackend::D3D12);
        if (!m_device ||
            !m_context.Initialize(*m_device, m_window.GetHandle(), kWidth, kHeight))
        {
            return false;
        }
        if (!m_renderer.Initialize(*m_device, m_context, AETHER_BASIC_SHADER_PATH))
        {
            return false;
        }

        auto uploadFence = m_device->CreateFence();
        const Math::Vector4 sun = AtmosphereGoldenScene::SunDirection();
        Renderer::EnvironmentMap::SkyParams skyParams{};
        skyParams.SunDirection = { sun.X, sun.Y, sun.Z };
        const std::vector<uint16_t> skyPixels =
            Renderer::EnvironmentMap::CreateProceduralSky(128, skyParams);
        if (!uploadFence ||
            !m_sky.Initialize(*m_device, *m_context.GetQueue(), *uploadFence,
                128, skyPixels.data(), skyPixels.size(), "OpenWorldGoldenSky") ||
            !m_renderer.SetEnvironmentMap(&m_sky))
        {
            return false;
        }

        Renderer::PBRMaterialDesc desc{};
        desc.ColorTargetFormat = RHI::RHIFormat::R8G8B8A8_UNORM;
        desc.DepthStencilFormat = RHI::RHIFormat::D32_FLOAT;
        // Custom procedural terrain / road / water meshes use double-sided
        // rasterization so their winding never depends on the camera side.
        desc.CullMode = RHI::RHICullMode::None;

        Renderer::PBRMaterialParams params;
        params.BaseColor = Math::Vector4::One();
        params.Roughness = 0.78f;
        if (!m_surfaceMaterial.Initialize(*m_device, m_renderer.GetShaderCompiler(),
                AETHER_PBR_SHADER_PATH, desc, params))
        {
            return false;
        }
        params.Roughness = 0.12f;
        params.Metallic = 0.05f;
        if (!m_waterMaterial.Initialize(*m_device, m_renderer.GetShaderCompiler(),
                AETHER_PBR_SHADER_PATH, desc, params))
        {
            return false;
        }

        std::string error;
        if (!Scene::Serialization::SceneSerializer::LoadFromFile(
                m_world, nullptr, ScenePath(), error))
        {
            return false;
        }

        if (!BuildRenderItemsFromScene(*uploadFence))
        {
            return false;
        }

        m_renderer.SetCascadeShadowsEnabled(true);
        m_renderer.SetCascadeShadowConfig(AtmosphereGoldenScene::CascadeConfig());
        m_renderer.SetStage7Config(AtmosphereGoldenScene::GoldenConfig());

        m_probe320 = std::make_unique<RenderProbe>(
            *m_device, *m_context.GetQueue(), kWidth, kHeight,
            AtmosphereGoldenScene::ClearColor());
        m_probe720 = std::make_unique<RenderProbe>(
            *m_device, *m_context.GetQueue(), kHighResWidth, kHighResHeight,
            AtmosphereGoldenScene::ClearColor());
        return m_probe320 && m_probe320->IsValid() &&
               m_probe720 && m_probe720->IsValid();
    }

    bool RenderPreset(
        CameraPreset preset,
        std::vector<uint8_t>& rgbaOut,
        const RenderOptions& options = {},
        uint32_t* debugErrorsOut = nullptr)
    {
        if (debugErrorsOut) *debugErrorsOut = 0u;
        RenderProbe* probe = IsHighRes(preset) ? m_probe720.get() : m_probe320.get();
        if (!probe || !probe->IsValid())
        {
            return false;
        }

        SetCameraPreset(preset, options);
        std::vector<Renderer::RenderItem> items = BuildVisibleItems(options);
        if (items.empty())
        {
            return false;
        }

        Renderer::Stage7Config config = OpenWorldConfig();
        config.Exposure = std::max(0.05f, config.Exposure + options.ExposureDelta);
        config.FogDensity = std::max(0.0f, config.FogDensity * options.FogDensityScale);

        const Math::Vector4 lightDirection =
            RotatedLightDirection(options.SunAzimuthDeltaDegrees,
                options.SunElevationDeltaDegrees);
        Renderer::LargeScaleConfig disabledLargeScale{};
        m_renderer.SetStage7Config(config);
        m_renderer.SetLargeScaleConfig(disabledLargeScale);

        std::optional<PixelImage> last;
        for (uint32_t frame = 0u; frame < kWarmupFrames; ++frame)
        {
            m_renderer.RenderFrameToTarget(probe->Target(), m_camera, items,
                AtmosphereGoldenScene::ClearColor(), lightDirection,
                AtmosphereGoldenScene::LightColor(),
                AtmosphereGoldenScene::AmbientLight());
            last = probe->ReadPixels(m_context.GetFrameCount());
        }
        if (!last || last->Width() != Width(preset) ||
            last->Height() != Height(preset))
        {
            return false;
        }

        const uint32_t width = Width(preset);
        const uint32_t height = Height(preset);
        const uint32_t rowBytes = width * 4u;
        rgbaOut.resize(static_cast<std::size_t>(rowBytes) * height);
        for (uint32_t y = 0u; y < height; ++y)
        {
            for (uint32_t x = 0u; x < width; ++x)
            {
                const Pixel p = last->At(x, y);
                uint8_t* dst = rgbaOut.data() +
                    static_cast<std::size_t>(y) * rowBytes + x * 4u;
                dst[0] = p.R; dst[1] = p.G; dst[2] = p.B; dst[3] = p.A;
            }
        }
        if (debugErrorsOut) *debugErrorsOut = m_context.GetDebugErrorCount();
        return true;
    }

    uint32_t GetDebugErrorCount() const { return m_context.GetDebugErrorCount(); }
    std::size_t GetEntityCount() const { return m_world.GetEntityCount(); }
    std::size_t GetTerrainChunkCount() const { return m_terrainChunks; }
    std::size_t GetItemCount() const { return m_allItems.size(); }
    std::size_t GetVisibleItemCount(const RenderOptions& options) const
    {
        return BuildVisibleItems(options).size();
    }
    const Scene::World& GetWorld() const { return m_world; }

    void Shutdown()
    {
        m_probe720.reset();
        m_probe320.reset();
        m_allItems.clear();
        m_terrainMeshes.clear();
        m_seamMeshes.clear();
        m_roadMesh.Shutdown();
        m_waterMesh.Shutdown();
        m_renderer.Shutdown();
        m_waterMaterial.Shutdown();
        m_surfaceMaterial.Shutdown();
        m_sky.Shutdown();
        m_context.Shutdown();
        m_device.reset();
        m_window.Shutdown();
    }

private:
    enum class ItemGroup
    {
        Terrain,
        Vegetation,
        Water,
        Road,
        Partition,
        Gameplay,
    };

    struct TaggedItem
    {
        ItemGroup Group = ItemGroup::Terrain;
        Renderer::RenderItem Item{};
    };

    // ------------------------------------------------------------------
    // Scene-derived geometry construction
    // ------------------------------------------------------------------

    static Renderer::MeshData BuildTerrainChunkMesh(
        const Scene::TerrainComponent& terrain)
    {
        using namespace Math;
        const uint32_t res = terrain.Resolution;
        const float step = terrain.Spacing();
        const std::size_t count = static_cast<std::size_t>(res) * res;
        const float range = terrain.MaxHeight - terrain.MinHeight;

        std::vector<float> heights(count, 0.0f);
        for (std::size_t i = 0u; i < count; ++i)
        {
            heights[i] = terrain.MinHeight +
                (static_cast<float>(terrain.QuantizedHeights[i]) / 65535.0f) * range;
        }

        // Layer palette: grass, rock, snow, shore sand.
        static constexpr float kLayerColors[4][3] = {
            { 0.10f, 0.34f, 0.08f },
            { 0.30f, 0.28f, 0.26f },
            { 0.90f, 0.92f, 0.95f },
            { 0.70f, 0.56f, 0.30f },
        };

        Renderer::MeshData mesh;
        mesh.Vertices.reserve(count);
        mesh.Indices.reserve((static_cast<std::size_t>(res) - 1u) * (res - 1u) * 6u);
        for (uint32_t z = 0u; z < res; ++z)
        {
            for (uint32_t x = 0u; x < res; ++x)
            {
                const std::size_t i = static_cast<std::size_t>(z) * res + x;
                const uint32_t xm = (x > 0u) ? x - 1u : x;
                const uint32_t xp = (x + 1u < res) ? x + 1u : x;
                const uint32_t zm = (z > 0u) ? z - 1u : z;
                const uint32_t zp = (z + 1u < res) ? z + 1u : z;
                const float dhdx = (heights[static_cast<std::size_t>(z) * res + xp] -
                    heights[static_cast<std::size_t>(z) * res + xm]) /
                    (static_cast<float>(xp - xm) * step);
                const float dhdz = (heights[static_cast<std::size_t>(zp) * res + x] -
                    heights[static_cast<std::size_t>(zm) * res + x]) /
                    (static_cast<float>(zp - zm) * step);
                const float invLen = 1.0f / std::sqrt(dhdx * dhdx + 1.0f + dhdz * dhdz);
                const Vector3 normal = { -dhdx * invLen, invLen, -dhdz * invLen };

                Vector3 color = Vector3::Zero();
                float weightSum = 0.0f;
                for (uint32_t layer = 0u; layer < Scene::TerrainComponent::kLayerCount;
                     ++layer)
                {
                    const float w = static_cast<float>(
                        terrain.SplatWeights[i * Scene::TerrainComponent::kLayerCount + layer]);
                    weightSum += w;
                    color.X += kLayerColors[layer][0] * w;
                    color.Y += kLayerColors[layer][1] * w;
                    color.Z += kLayerColors[layer][2] * w;
                }
                if (weightSum > 0.0f)
                {
                    color.X /= weightSum;
                    color.Y /= weightSum;
                    color.Z /= weightSum;
                }
                else
                {
                    color = { kLayerColors[0][0], kLayerColors[0][1], kLayerColors[0][2] };
                }

                Renderer::Vertex vertex{};
                vertex.Position = { static_cast<float>(x) * step, heights[i],
                    static_cast<float>(z) * step };
                vertex.Normal = normal;
                vertex.UV = { static_cast<float>(x) / static_cast<float>(res - 1u),
                    static_cast<float>(z) / static_cast<float>(res - 1u) };
                vertex.Tangent = { 1.0f, 0.0f, 0.0f, 1.0f };
                vertex.Color = { color.X, color.Y, color.Z, 1.0f };
                mesh.Vertices.push_back(vertex);
            }
        }
        for (uint32_t z = 0u; z + 1u < res; ++z)
        {
            for (uint32_t x = 0u; x + 1u < res; ++x)
            {
                const uint32_t i00 = z * res + x;
                const uint32_t i10 = i00 + 1u;
                const uint32_t i01 = i00 + res;
                const uint32_t i11 = i01 + 1u;
                mesh.Indices.push_back(i00);
                mesh.Indices.push_back(i01);
                mesh.Indices.push_back(i10);
                mesh.Indices.push_back(i10);
                mesh.Indices.push_back(i01);
                mesh.Indices.push_back(i11);
            }
        }
        return mesh;
    }

    static Renderer::MeshData BuildHorizontalQuad(
        float width, float depth, const Math::Vector4& color)
    {
        Renderer::MeshData mesh;
        const float hx = width * 0.5f;
        const float hz = depth * 0.5f;
        const Math::Vector3 positions[4] = {
            { -hx, 0.0f, -hz }, { hx, 0.0f, -hz },
            { hx, 0.0f, hz },   { -hx, 0.0f, hz },
        };
        const Math::Vector2 uvs[4] = {
            { 0.0f, 0.0f }, { 1.0f, 0.0f }, { 1.0f, 1.0f }, { 0.0f, 1.0f },
        };
        mesh.Vertices.reserve(4u);
        for (uint32_t i = 0u; i < 4u; ++i)
        {
            Renderer::Vertex vertex{};
            vertex.Position = positions[i];
            vertex.Normal = { 0.0f, 1.0f, 0.0f };
            vertex.UV = uvs[i];
            vertex.Tangent = { 1.0f, 0.0f, 0.0f, 1.0f };
            vertex.Color = color;
            mesh.Vertices.push_back(vertex);
        }
        mesh.Indices = { 0u, 2u, 1u, 0u, 3u, 2u };
        return mesh;
    }

    static Renderer::MeshData BuildRoadRibbon(
        const std::vector<Math::Vector3>& points, float halfWidth,
        const Math::Vector4& color = { 0.52f, 0.45f, 0.34f, 1.0f })
    {
        Renderer::MeshData mesh;
        if (points.size() < 2u) return mesh;
        mesh.Vertices.reserve(points.size() * 2u);
        mesh.Indices.reserve((points.size() - 1u) * 6u);
        for (std::size_t i = 0u; i < points.size(); ++i)
        {
            const Math::Vector3 prev = points[i == 0u ? 0u : i - 1u];
            const Math::Vector3 next = points[i + 1u == points.size() ? i : i + 1u];
            float tx = next.X - prev.X;
            float tz = next.Z - prev.Z;
            const float len = std::sqrt(tx * tx + tz * tz);
            if (len > 1e-5f)
            {
                tx /= len;
                tz /= len;
            }
            else
            {
                tx = 1.0f;
                tz = 0.0f;
            }
            const float nx = -tz;
            const float nz = tx;
            for (int side = -1; side <= 1; side += 2)
            {
                Renderer::Vertex vertex{};
                vertex.Position = {
                    points[i].X + nx * halfWidth * static_cast<float>(side),
                    points[i].Y,
                    points[i].Z + nz * halfWidth * static_cast<float>(side),
                };
                vertex.Normal = { 0.0f, 1.0f, 0.0f };
                vertex.UV = {
                    static_cast<float>(i) / static_cast<float>(points.size() - 1u),
                    side < 0 ? 0.0f : 1.0f,
                };
                vertex.Tangent = { tx, 0.0f, tz, 1.0f };
                vertex.Color = color;
                mesh.Vertices.push_back(vertex);
            }
        }
        for (std::size_t i = 0u; i + 1u < points.size(); ++i)
        {
            const uint32_t a = static_cast<uint32_t>(i * 2u);
            const uint32_t b = a + 1u;
            const uint32_t c = a + 2u;
            const uint32_t d = a + 3u;
            mesh.Indices.push_back(a);
            mesh.Indices.push_back(b);
            mesh.Indices.push_back(c);
            mesh.Indices.push_back(b);
            mesh.Indices.push_back(d);
            mesh.Indices.push_back(c);
        }
        return mesh;
    }

    float TerrainHeightAt(float x, float z) const
    {
        for (const Scene::TerrainComponent* terrain : m_terrainComponents)
        {
            if (x >= terrain->Origin.X &&
                x <= terrain->Origin.X + terrain->WorldSize &&
                z >= terrain->Origin.Z &&
                z <= terrain->Origin.Z + terrain->WorldSize)
            {
                return terrain->HeightAt(x, z);
            }
        }
        return 0.0f;
    }

    void AddTagged(
        ItemGroup group,
        const Renderer::Mesh* mesh,
        const Renderer::PBRMaterial* pbr,
        const Math::Matrix4x4& model,
        const Math::Vector4& color)
    {
        Renderer::RenderItem item{};
        item.Mesh = mesh;
        item.PBR = pbr;
        item.Model = model;
        item.NormalMatrix = model.NormalMatrix();
        item.BaseColor = color;
        m_allItems.push_back({ group, item });
    }

    bool BuildRenderItemsFromScene(RHI::RHIFence& uploadFence)
    {
        using namespace Math;
        std::vector<Vector3> roadPoints;
        std::vector<Vector3> vegetationPositions;
        std::vector<Vector3> boundaryPositions;
        std::vector<Vector3> playerPositions;
        std::vector<Vector3> npcPositions;
        Vector3 lakePosition = { -12.0f, -0.35f, 14.0f };

        const std::vector<Scene::Entity> entities = m_world.GetEntities();
        for (const Scene::Entity& entity : entities)
        {
            const Scene::EntityId id = entity.GetId();
            const auto* transform = m_world.GetComponent<Scene::TransformComponent>(id);
            if (!transform) continue;
            const Vector3 position = transform->Position;
            const std::string& name = entity.GetName();

            if (const auto* terrain = m_world.GetComponent<Scene::TerrainComponent>(id))
            {
                if (!terrain->IsValid()) return false;
                m_terrainComponents.push_back(terrain);
                m_terrainMeshes.push_back(std::make_unique<Renderer::Mesh>());
                if (!m_terrainMeshes.back()->Initialize(*m_device,
                        *m_context.GetQueue(), uploadFence,
                        BuildTerrainChunkMesh(*terrain), &m_context))
                {
                    return false;
                }
                const Matrix4x4 model = Matrix4x4::Translation(
                    terrain->Origin.X, terrain->Origin.Y, terrain->Origin.Z);
                AddTagged(ItemGroup::Terrain, m_terrainMeshes.back().get(),
                    &m_surfaceMaterial, model, Vector4::One());
                ++m_terrainChunks;
            }
            else if (name.rfind("VegetationCluster_", 0u) == 0u)
            {
                vegetationPositions.push_back(position);
            }
            else if (name == "WaterLake")
            {
                lakePosition = position;
            }
            else if (name.rfind("RoadControl_", 0u) == 0u)
            {
                roadPoints.push_back(position);
            }
            else if (name.rfind("PartitionBoundary_", 0u) == 0u)
            {
                boundaryPositions.push_back(position);
            }
            else if (m_world.GetComponent<Scene::CharacterComponent>(id))
            {
                playerPositions.push_back(position);
            }
            else if (m_world.GetComponent<Scene::NpcComponent>(id))
            {
                npcPositions.push_back(position);
            }
        }

        if (m_terrainChunks != 4u || vegetationPositions.empty() ||
            roadPoints.size() < 2u || playerPositions.empty() ||
            npcPositions.empty())
        {
            return false;
        }

        // Vegetation: deterministic trunk + broad crown built from primitives.
        for (std::size_t i = 0u; i < vegetationPositions.size(); ++i)
        {
            const Vector3& p = vegetationPositions[i];
            const float heightScale = 0.80f +
                static_cast<float>(i % 4u) * 0.18f;
            const float trunkHeight = 2.6f * heightScale;
            const Matrix4x4 trunk = Matrix4x4::Translation(
                p.X, p.Y + trunkHeight * 0.5f, p.Z) *
                Matrix4x4::Scaling(0.34f, trunkHeight, 0.34f);
            AddTagged(ItemGroup::Vegetation, &m_renderer.GetCubeMesh(),
                &m_surfaceMaterial, trunk, { 0.36f, 0.24f, 0.14f, 1.0f });

            const float crownScale = 1.75f * heightScale;
            const Matrix4x4 crown = Matrix4x4::Translation(
                p.X, p.Y + trunkHeight + crownScale * 0.35f, p.Z) *
                Matrix4x4::Scaling(crownScale, crownScale * 0.78f, crownScale);
            const float green = 0.34f + static_cast<float>(i % 3u) * 0.05f;
            AddTagged(ItemGroup::Vegetation, &m_renderer.GetSphereMesh(),
                &m_surfaceMaterial, crown, { 0.12f, green, 0.14f, 1.0f });
        }

        // Lake surface conforming to the serialized anchor.
        if (!m_waterMesh.Initialize(*m_device, *m_context.GetQueue(), uploadFence,
                BuildHorizontalQuad(20.0f, 14.0f, { 0.10f, 0.36f, 0.62f, 1.0f }),
                &m_context))
        {
            return false;
        }
        AddTagged(ItemGroup::Water, &m_waterMesh, &m_waterMaterial,
            Matrix4x4::Translation(lakePosition.X, lakePosition.Y, lakePosition.Z),
            Vector4::One());

        // Spline road ribbon conforming to the terrain heightfield.
        std::vector<Vector3> conformedRoad;
        conformedRoad.reserve(roadPoints.size());
        for (const Vector3& p : roadPoints)
        {
            conformedRoad.push_back({ p.X, TerrainHeightAt(p.X, p.Z) + 0.10f, p.Z });
        }
        if (!m_roadMesh.Initialize(*m_device, *m_context.GetQueue(), uploadFence,
                BuildRoadRibbon(conformedRoad, 1.35f), &m_context))
        {
            return false;
        }
        AddTagged(ItemGroup::Road, &m_roadMesh, &m_surfaceMaterial,
            Matrix4x4::Identity(), Vector4::One());

        // World Partition boundary pillars and terrain-conforming seam ribbons
        // marking the x=0 / z=0 chunk edges.
        for (const Vector3& p : boundaryPositions)
        {
            const Matrix4x4 marker = Matrix4x4::Translation(
                p.X, TerrainHeightAt(p.X, p.Z) + 0.8f, p.Z) *
                Matrix4x4::Scaling(0.42f, 1.6f, 0.42f);
            AddTagged(ItemGroup::Partition, &m_renderer.GetCubeMesh(),
                &m_surfaceMaterial, marker, { 0.85f, 0.28f, 0.12f, 1.0f });
        }
        for (uint32_t axis = 0u; axis < 2u; ++axis)
        {
            std::vector<Vector3> seamPoints;
            for (int32_t t = -32; t <= 32; t += 4)
            {
                const float v = static_cast<float>(t);
                const float x = (axis == 0u) ? 0.0f : v;
                const float z = (axis == 0u) ? v : 0.0f;
                seamPoints.push_back({ x, TerrainHeightAt(x, z) + 0.12f, z });
            }
            m_seamMeshes.push_back(std::make_unique<Renderer::Mesh>());
            if (!m_seamMeshes.back()->Initialize(*m_device, *m_context.GetQueue(),
                    uploadFence,
                    BuildRoadRibbon(seamPoints, 0.22f,
                        { 0.90f, 0.32f, 0.12f, 1.0f }),
                    &m_context))
            {
                return false;
            }
            AddTagged(ItemGroup::Partition, m_seamMeshes.back().get(),
                &m_surfaceMaterial, Matrix4x4::Identity(), Vector4::One());
        }

        // Player character and NPC proxies with distinct silhouettes/colors.
        for (const Vector3& p : playerPositions)
        {
            const float ground = TerrainHeightAt(p.X, p.Z);
            const Matrix4x4 body = Matrix4x4::Translation(
                p.X, ground + 0.90f, p.Z) *
                Matrix4x4::Scaling(0.55f, 1.55f, 0.55f);
            AddTagged(ItemGroup::Gameplay, &m_renderer.GetCubeMesh(),
                &m_surfaceMaterial, body, { 0.14f, 0.34f, 0.86f, 1.0f });
            const Matrix4x4 head = Matrix4x4::Translation(
                p.X, ground + 1.95f, p.Z) *
                Matrix4x4::Scaling(0.38f, 0.38f, 0.38f);
            AddTagged(ItemGroup::Gameplay, &m_renderer.GetSphereMesh(),
                &m_surfaceMaterial, head, { 0.85f, 0.74f, 0.58f, 1.0f });
        }
        for (std::size_t i = 0u; i < npcPositions.size(); ++i)
        {
            const Vector3& p = npcPositions[i];
            const float ground = TerrainHeightAt(p.X, p.Z);
            const Matrix4x4 body = Matrix4x4::Translation(
                p.X, ground + 0.85f, p.Z) *
                Matrix4x4::Scaling(0.50f, 1.45f, 0.50f);
            const float tint = static_cast<float>(i) / std::max(1u,
                static_cast<uint32_t>(npcPositions.size()) - 1u);
            AddTagged(ItemGroup::Gameplay, &m_renderer.GetCubeMesh(),
                &m_surfaceMaterial, body,
                { 0.82f - tint * 0.35f, 0.28f + tint * 0.45f, 0.16f, 1.0f });
            const Matrix4x4 head = Matrix4x4::Translation(
                p.X, ground + 1.85f, p.Z) *
                Matrix4x4::Scaling(0.36f, 0.36f, 0.36f);
            AddTagged(ItemGroup::Gameplay, &m_renderer.GetSphereMesh(),
                &m_surfaceMaterial, head, { 0.86f, 0.76f, 0.62f, 1.0f });
        }
        return true;
    }

    std::vector<Renderer::RenderItem> BuildVisibleItems(
        const RenderOptions& options) const
    {
        std::vector<Renderer::RenderItem> items;
        items.reserve(m_allItems.size());
        for (const TaggedItem& tagged : m_allItems)
        {
            bool enabled = true;
            switch (tagged.Group)
            {
            case ItemGroup::Terrain: enabled = options.TerrainEnabled; break;
            case ItemGroup::Vegetation: enabled = options.VegetationEnabled; break;
            case ItemGroup::Water: enabled = options.WaterEnabled; break;
            case ItemGroup::Road: enabled = options.RoadEnabled; break;
            case ItemGroup::Partition: enabled = options.PartitionEnabled; break;
            case ItemGroup::Gameplay: enabled = options.GameplayEnabled; break;
            }
            if (enabled) items.push_back(tagged.Item);
        }
        return items;
    }

    static Math::Vector4 RotatedLightDirection(
        float azimuthDeltaDegrees, float elevationDeltaDegrees)
    {
        const Math::Vector4 sun = AtmosphereGoldenScene::SunDirection();
        const float baseAzimuth = std::atan2(sun.Z, sun.X);
        const float baseElevation = std::asin(std::clamp(sun.Y, -1.0f, 1.0f));
        const float azimuth = baseAzimuth +
            Math::DegreesToRadians(azimuthDeltaDegrees);
        const float elevation = std::clamp(
            baseElevation + Math::DegreesToRadians(elevationDeltaDegrees),
            Math::DegreesToRadians(5.0f), Math::DegreesToRadians(85.0f));
        const float cosElev = std::cos(elevation);
        const Math::Vector4 rotated = {
            cosElev * std::cos(azimuth),
            std::sin(elevation),
            cosElev * std::sin(azimuth),
            0.0f,
        };
        return { -rotated.X, -rotated.Y, -rotated.Z, 0.0f };
    }

    void SetCameraPreset(CameraPreset preset, const RenderOptions& options)
    {
        Math::Vector3 eye = Math::Vector3::Zero();
        Math::Vector3 target = Math::Vector3::Zero();
        float fovDegrees = 62.0f;
        switch (preset)
        {
        case CameraPreset::Terrain:
            eye = { -28.0f, 22.0f, 34.0f };
            target = { 6.0f, 0.0f, 2.0f };
            fovDegrees = 65.0f;
            break;
        case CameraPreset::Vegetation:
            eye = { -14.0f, 7.0f, 24.0f };
            target = { 2.0f, 3.0f, 4.0f };
            fovDegrees = 64.0f;
            break;
        case CameraPreset::Water:
            eye = { -22.0f, 7.0f, 28.0f };
            target = { -12.0f, -0.35f, 14.0f };
            fovDegrees = 60.0f;
            break;
        case CameraPreset::Road:
            eye = { -32.0f, 10.0f, 21.0f };
            target = { 6.0f, 1.0f, 4.0f };
            fovDegrees = 64.0f;
            break;
        case CameraPreset::WorldPartition:
            eye = { 0.0f, 54.0f, 0.01f };
            target = { 0.0f, 0.0f, 0.0f };
            fovDegrees = 62.0f;
            break;
        case CameraPreset::Gameplay:
            eye = { -15.0f, 7.0f, 16.0f };
            target = { -6.0f, 2.0f, 7.0f };
            fovDegrees = 58.0f;
            break;
        case CameraPreset::HighResOverview:
            eye = { -36.0f, 28.0f, 44.0f };
            target = { 4.0f, 0.0f, 2.0f };
            fovDegrees = 65.0f;
            break;
        case CameraPreset::HighResGameplay:
            eye = { -14.0f, 5.5f, 15.0f };
            target = { -5.0f, 1.5f, 7.0f };
            fovDegrees = 55.0f;
            break;
        }

        eye = eye + options.CameraOffset;
        if (std::abs(options.CameraYawDeltaDegrees) > 1e-4f)
        {
            const float yaw = Math::DegreesToRadians(options.CameraYawDeltaDegrees);
            const float dx = eye.X - target.X;
            const float dz = eye.Z - target.Z;
            const float c = std::cos(yaw);
            const float s = std::sin(yaw);
            eye.X = target.X + dx * c - dz * s;
            eye.Z = target.Z + dx * s + dz * c;
        }
        m_camera.Position = eye;
        m_camera.LookAt(target);
        m_camera.FovY = Math::DegreesToRadians(fovDegrees);
        m_camera.SetAspect(static_cast<float>(Width(preset)) /
            static_cast<float>(Height(preset)));
    }

    Win32Window m_window;
    std::unique_ptr<RHI::RHIDevice> m_device;
    RHI::RHIContext m_context;
    Renderer::Renderer m_renderer;
    Renderer::EnvironmentMap m_sky;
    Renderer::PBRMaterial m_surfaceMaterial;
    Renderer::PBRMaterial m_waterMaterial;
    Scene::World m_world;
    std::vector<const Scene::TerrainComponent*> m_terrainComponents;
    std::vector<std::unique_ptr<Renderer::Mesh>> m_terrainMeshes;
    std::vector<std::unique_ptr<Renderer::Mesh>> m_seamMeshes;
    Renderer::Mesh m_waterMesh;
    Renderer::Mesh m_roadMesh;
    std::vector<TaggedItem> m_allItems;
    std::size_t m_terrainChunks = 0u;
    std::unique_ptr<RenderProbe> m_probe320;
    std::unique_ptr<RenderProbe> m_probe720;
    Renderer::Camera m_camera;
};

} // namespace Aether::Test
