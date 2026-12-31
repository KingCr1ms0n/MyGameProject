#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <sstream>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "Audio/AudioSystem.h"
#include "Core/Application/Application.h"
#include "Core/Logging/Log.h"
#include "Game/GameConfig.h"
#include "Game/GameProject.h"
#include "Gameplay/AI/NpcSystem.h"
#include "Gameplay/Character/CharacterController.h"
#include "Gameplay/Character/CharacterInputMapper.h"
#include "Gameplay/Navigation/NavigationSystem.h"
#include "Physics/PhysicsWorld.h"
#include "Renderer/Renderer.h"
#include "RHI/RHIFence.h"
#include "Renderer/Scene/AnimationSystem.h"
#include "Renderer/Scene/Camera.h"
#include "Renderer/Scene/ManorScene.h"
#include "Renderer/Scene/SceneRenderer.h"
#include "Renderer/Texture/EnvironmentMap.h"
#include "Renderer/Texture/Texture2D.h"
#include "Resource/Asset/AssetManager.h"
#include "Resource/Import/DefaultImporters.h"
#include "Resource/Streaming/ResourceStreamer.h"
#include "Scene/Component/AudioListenerComponent.h"
#include "Scene/Component/CharacterComponent.h"
#include "Scene/Component/NpcComponent.h"
#include "Scene/Component/TerrainComponent.h"
#include "Scene/Component/TransformComponent.h"
#include "World/Terrain/ITerrainQuery.h"
#include "Scene/Serialization/SceneSerializer.h"
#include "Scene/World.h"
#include "Scripting/ScriptRuntime.h"
#include "World/WorldPartition.h"
#include "World/WorldStreamingController.h"

namespace
{

using namespace Aether;

constexpr float kClearColor[4] = { 0.04f, 0.06f, 0.10f, 1.0f };

// OW-018: bridges the serialized Scene::TerrainComponent to the frozen
// ITerrainQuery contract consumed by OW-017 NavigationSystem / OW-018 NpcSystem.
class SceneTerrainBridge final : public Aether::World::ITerrainQuery
{
public:
    explicit SceneTerrainBridge(const Aether::Scene::TerrainComponent* terrain) noexcept
        : m_terrain(terrain) {}
    float HeightAt(float x, float z) const noexcept override
    {
        return m_terrain ? m_terrain->HeightAt(x, z) : 0.0f;
    }
    Aether::Math::Vector3 NormalAt(float x, float z) const noexcept override
    {
        return m_terrain ? m_terrain->NormalAt(x, z)
                         : Aether::Math::Vector3{ 0.0f, 1.0f, 0.0f };
    }
    uint32_t LayerAt(float x, float z, float* weights, uint32_t maxLayers) const noexcept override
    {
        return m_terrain ? m_terrain->LayerAt(x, z, weights, maxLayers) : 0u;
    }
    bool HasTerrain() const noexcept override
    {
        return m_terrain && m_terrain->IsValid();
    }

private:
    const Aether::Scene::TerrainComponent* m_terrain = nullptr;
};

struct LaunchOptions
{
    Game::GameProject Project;
    bool HasProject = false;
    std::filesystem::path ContentOverride;
    std::filesystem::path ShaderOverride;
    std::filesystem::path SceneOverride;
    std::vector<std::filesystem::path> ScriptOverrides;
    bool NoScripts = false;
    bool LegacyProcedural = false;
    bool LegacyStage6 = false;
    bool StartInCharacterMode = false;
    std::string CommandLine;
};

std::vector<std::string> SplitCommandLine(std::string_view commandLine)
{
    std::vector<std::string> tokens;
    std::string current;
    bool inQuotes = false;
    bool skipFirst = true;
    for (char c : commandLine)
    {
        if (c == '"')
        {
            inQuotes = !inQuotes;
            continue;
        }
        if (!inQuotes && (c == ' ' || c == '\t'))
        {
            if (!current.empty())
            {
                if (!skipFirst) tokens.push_back(current);
                skipFirst = false;
                current.clear();
            }
            continue;
        }
        current.push_back(c);
    }
    if (!current.empty() && !skipFirst)
    {
        tokens.push_back(current);
    }
    return tokens;
}

std::filesystem::path FindLegacyProjectRoot()
{
    const std::vector<std::filesystem::path> candidates = {
        std::filesystem::current_path(),
        std::filesystem::current_path().parent_path(),
        std::filesystem::current_path().parent_path().parent_path(),
        std::filesystem::current_path().parent_path().parent_path().parent_path()
    };
    for (const auto& candidate : candidates)
    {
        if (std::filesystem::exists(candidate / "Content/Models/ManorEstate.gltf") ||
            std::filesystem::exists(candidate / "Content/Scenes/Stage6Demo.scene.json"))
        {
            return candidate;
        }
    }
    return {};
}

std::wstring Utf8ToWide(std::string_view utf8)
{
    if (utf8.empty()) return L"AetherEngine Game";
    const int length = MultiByteToWideChar(
        CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
    if (length <= 0) return L"AetherEngine Game";
    std::wstring result(static_cast<std::size_t>(length), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), result.data(), length);
    return result;
}

bool ParseLaunchOptions(
    const std::string& commandLine,
    const std::filesystem::path& exeDir,
    LaunchOptions& options,
    std::string& error)
{
    options.CommandLine = commandLine;
    std::filesystem::path explicitProject;

    for (const std::string& token : SplitCommandLine(commandLine))
    {
        if (token.rfind("--project=", 0) == 0)
        {
            explicitProject = token.substr(10);
        }
        else if (token.rfind("--content=", 0) == 0)
        {
            options.ContentOverride = token.substr(10);
        }
        else if (token.rfind("--shaders=", 0) == 0)
        {
            options.ShaderOverride = token.substr(10);
        }
        else if (token.rfind("--scene=", 0) == 0)
        {
            const std::string value = token.substr(8);
            if (value == "procedural") options.LegacyProcedural = true;
            else if (value == "stage6") options.LegacyStage6 = true;
            else options.SceneOverride = value;
        }
        else if (token.rfind("--script=", 0) == 0)
        {
            options.ScriptOverrides.emplace_back(token.substr(9));
        }
        else if (token == "--no-scripts")
        {
            options.NoScripts = true;
        }
        else if (token == "--character")
        {
            options.StartInCharacterMode = true;
        }
    }

    if (explicitProject.empty() && !options.LegacyProcedural)
    {
        explicitProject = Game::GameProject::FindProjectFile(
            std::filesystem::current_path(), exeDir);
    }
    if (!explicitProject.empty())
    {
        if (!Game::GameProject::LoadFromFile(explicitProject, options.Project, error))
        {
            return false;
        }
        options.HasProject = true;
        options.Project.Settings.ApplyCommandLineOverrides(commandLine);
        AETHER_LOG_INFO("Runtime", "Loaded game project '", options.Project.Name,
            "' (v", options.Project.Version, ") from ", explicitProject.generic_string());
    }
    return true;
}

class RuntimeApplication : public Aether::Application
{
public:
    explicit RuntimeApplication(const LaunchOptions& options)
        : Application(
            options.HasProject
                ? Utf8ToWide(options.Project.Settings.Window.Title)
                : L"AetherEngine Runtime - Manor Estate (glTF 2.0 + Stage 8)",
            options.HasProject ? options.Project.Settings.Window.Width : 1280,
            options.HasProject ? options.Project.Settings.Window.Height : 720)
        , m_options(options)
    {
    }

protected:
    bool OnInit() override
    {
        if (!Application::OnInit())
        {
            return false;
        }

        // Packaged games carry their shaders next to the executable; redirect
        // compile-time shader paths when such a directory exists.
        std::filesystem::path shaderRoot = m_options.ShaderOverride;
        if (shaderRoot.empty())
        {
            const auto exeDir = GetExecutableDirectory();
            const auto projectShaderDir = m_options.HasProject
                ? m_options.Project.ResolveShaderDirectory() : std::filesystem::path{};
            shaderRoot = !projectShaderDir.empty() ? projectShaderDir : (exeDir / "Shaders");
        }
        if (std::filesystem::is_directory(shaderRoot))
        {
            m_renderer.SetShaderRoot(shaderRoot);
            AETHER_LOG_INFO("Runtime", "Using relocatable shader root: ", shaderRoot.generic_string());
        }

        if (!m_renderer.Initialize(GetDevice(), GetRHI(), AETHER_BASIC_SHADER_PATH))
        {
            AETHER_LOG_ERROR("Runtime", "Failed to initialize renderer");
            return false;
        }

        const Game::RenderConfig& rc = m_options.HasProject
            ? m_options.Project.Settings.Render : Game::RenderConfig{};
        Aether::Renderer::CascadeShadowMapConfig cascadeConfig;
        cascadeConfig.CascadeCount = static_cast<uint32_t>(rc.CascadeCount);
        cascadeConfig.Resolution = static_cast<uint32_t>(rc.CascadeResolution);
        cascadeConfig.MaxDistance = rc.CascadeMaxDistance;
        cascadeConfig.NormalBiasTexels = 1.5f;
        cascadeConfig.DepthBiasTexels = 2.5f;
        cascadeConfig.ShadowStrength = 0.65f;
        cascadeConfig.PCSSMaxPenumbraTexels = rc.PCSSMaxPenumbraTexels;
        m_renderer.SetCascadeShadowConfig(cascadeConfig);
        m_renderer.SetCascadeShadowsEnabled(rc.CascadeShadowsEnabled);
        m_renderer.SetShadowsEnabled(rc.ShadowsEnabled && !rc.CascadeShadowsEnabled);
        m_renderer.SetPBREnabled(rc.PBREnabled);

        Aether::Renderer::PointLightShadowMapConfig pointShadowConfig;
        pointShadowConfig.FaceResolution = 512;
        m_renderer.SetPointLightShadowConfig(pointShadowConfig);
        m_renderer.SetPointLightShadowsEnabled(rc.PointLightShadowsEnabled);

        Aether::Renderer::ContactShadowConfig contactShadowConfig;
        contactShadowConfig.MaxRayDistance = 0.65f;
        contactShadowConfig.Strength = 0.65f;
        m_renderer.SetContactShadowConfig(contactShadowConfig);
        m_renderer.SetContactShadowsEnabled(rc.ContactShadowsEnabled);

        Aether::Renderer::Stage7Config stage7Config;
        stage7Config.DeferredEnabled = rc.DeferredEnabled;
        stage7Config.HDREnabled = rc.HDREnabled;
        stage7Config.SSAOEnabled = rc.SSAOEnabled;
        stage7Config.SSAORadius = 0.45f;
        stage7Config.SSAOStrength = 0.65f;
        stage7Config.BloomEnabled = rc.BloomEnabled;
        stage7Config.BloomThreshold = 0.5f;
        stage7Config.BloomIntensity = 0.25f;
        stage7Config.BloomScale = 0.5f;
        stage7Config.ToneMappingEnabled = rc.ToneMappingEnabled;
        stage7Config.ToneMappingMode = 1; // ACES filmic
        stage7Config.Exposure = rc.Exposure;
        stage7Config.ColorGradingEnabled = rc.ToneMappingEnabled;
        stage7Config.Contrast = rc.Contrast;
        stage7Config.Saturation = rc.Saturation;
        stage7Config.Temperature = rc.Temperature;
        stage7Config.Gamma = rc.Gamma;
        stage7Config.TAAEnabled = rc.TAAEnabled;
        stage7Config.TAABlend = 0.88f;
        stage7Config.AtmosphereEnabled = rc.AtmosphereEnabled;
        stage7Config.VolumetricFogEnabled = rc.VolumetricFogEnabled;
        stage7Config.FogDensity = rc.FogDensity;
        stage7Config.FogHeightFalloff = rc.FogHeightFalloff;
        stage7Config.FogBaseHeight = rc.FogBaseHeight;
        stage7Config.FogAnisotropy = rc.FogAnisotropy;
        stage7Config.FogMaxDistance = rc.FogMaxDistance;
        stage7Config.RayleighScale = rc.RayleighScale;
        stage7Config.MieScale = rc.MieScale;
        stage7Config.FogStepCount = static_cast<uint32_t>(rc.FogStepCount);
        stage7Config.AerialPerspective = rc.AerialPerspective;
        stage7Config.SkyIntensity = rc.SkyIntensity;
        stage7Config.HighlightWarmth = rc.HighlightWarmth;
        stage7Config.ShadowCoolness = rc.ShadowCoolness;
        stage7Config.FilmicContrast = rc.FilmicContrast;
        stage7Config.MotionBlurEnabled = rc.MotionBlurEnabled;
        stage7Config.MotionBlurStrength = rc.MotionBlurStrength;
        stage7Config.MotionBlurMaxVelocity = rc.MotionBlurMaxVelocity;
        stage7Config.DepthOfFieldEnabled = rc.DepthOfFieldEnabled;
        stage7Config.DOFFocusDistance = rc.DOFFocusDistance;
        stage7Config.DOFFocusRange = rc.DOFFocusRange;
        stage7Config.DOFMaxBlurRadius = rc.DOFMaxBlurRadius;
        stage7Config.DOFStrength = rc.DOFStrength;
        stage7Config.SunShaftsEnabled = rc.SunShaftsEnabled;
        stage7Config.SunShaftsStrength = rc.SunShaftsStrength;
        stage7Config.SunShaftsDensity = rc.SunShaftsDensity;
        stage7Config.SunShaftsDecay = rc.SunShaftsDecay;
        stage7Config.VolumetricShaftsEnabled = rc.VolumetricShaftsEnabled;
        stage7Config.VolumetricShaftsShadowStrength = rc.VolumetricShaftsShadowStrength;
        stage7Config.VolumetricShaftsBoost = rc.VolumetricShaftsBoost;
        stage7Config.RayTracingEnabled = rc.RayTracingEnabled;
        stage7Config.RayTracedReflection = rc.RayTracedReflection;
        stage7Config.RayTracedReflectionStrength = rc.RayTracedReflectionStrength;
        stage7Config.RayTracedShadows = rc.RayTracedShadows;
        stage7Config.RayTracedShadowStrength = rc.RayTracedShadowStrength;
        stage7Config.GlobalIlluminationEnabled = rc.GlobalIlluminationEnabled;
        stage7Config.GIStrength = rc.GIStrength;
        stage7Config.GIRayCount = rc.GIRayCount;
        stage7Config.GIMaxDistance = rc.GIMaxDistance;
        stage7Config.GpuCullingEnabled = rc.GpuCullingEnabled;
        stage7Config.GpuDrivenRenderingEnabled = rc.GpuDrivenRenderingEnabled;
        stage7Config.GpuCullingMaxDistance = rc.GpuCullingMaxDistance;
        stage7Config.GpuCullingScreenSizeThreshold = rc.GpuCullingScreenSizeThreshold;
        m_renderer.SetStage7Config(stage7Config);

        Aether::Renderer::LargeScaleConfig largeScaleConfig;
        largeScaleConfig.Enabled = rc.LargeScaleOptimizationEnabled;
        largeScaleConfig.LodEnabled = rc.LargeScaleLodEnabled;
        largeScaleConfig.LodDistance0 = rc.LargeScaleLodDistance0;
        largeScaleConfig.LodDistance1 = rc.LargeScaleLodDistance1;
        largeScaleConfig.MaxDistance = rc.LargeScaleMaxDistance;
        m_renderer.SetLargeScaleConfig(largeScaleConfig);

        Aether::Renderer::MemoryOptimizationConfig memoryConfig;
        memoryConfig.Enabled = rc.MemoryOptimizationEnabled;
        memoryConfig.BudgetBytes =
            static_cast<uint64_t>(rc.MemoryBudgetMB) * 1024ull * 1024ull;
        memoryConfig.ExternalPressureBytes =
            static_cast<uint64_t>(rc.MemoryExternalPressureMB) * 1024ull * 1024ull;
        memoryConfig.EnableUploadBufferPool = rc.MemoryUploadBufferPool;
        m_renderer.SetMemoryOptimizationConfig(memoryConfig);

        m_streamingConfig.Enabled = rc.ResourceStreamingEnabled;
        m_streamingConfig.BudgetBytes =
            static_cast<uint64_t>(rc.StreamingBudgetMB) * 1024ull * 1024ull;
        m_streamingConfig.MaxLoadsPerFrame = rc.StreamingMaxLoadsPerFrame;
        m_streamingConfig.MaxEvictionsPerFrame = rc.StreamingMaxEvictionsPerFrame;
        m_streamingConfig.LoadDistance = rc.StreamingLoadDistance;
        m_streamingConfig.UnloadDistance = rc.StreamingUnloadDistance;
        m_streamingConfig.CooldownFrames = rc.StreamingCooldownFrames;

        m_uploadFence = GetDevice().CreateFence();
        Aether::Renderer::EnvironmentMap::SkyParams skyParams;
        skyParams.SunDirection = {
            rc.SunDirectionX, rc.SunDirectionY, rc.SunDirectionZ
        };
        skyParams.SkyIntensity = 0.58f;
        skyParams.SunIntensity = 8.0f;
        const std::vector<uint16_t> skyPixels =
            Aether::Renderer::EnvironmentMap::CreateProceduralSky(128, skyParams);
        if (!m_uploadFence || !m_environmentMap.Initialize(
                GetDevice(), *GetRHI().GetQueue(), *m_uploadFence,
                128, skyPixels.data(), skyPixels.size(), "RuntimeEnvironmentMap"))
        {
            AETHER_LOG_ERROR("Runtime", "Failed to upload environment map");
            return false;
        }
        if (!m_renderer.SetEnvironmentMap(&m_environmentMap))
        {
            AETHER_LOG_ERROR("Runtime", "Failed to generate IBL maps");
            return false;
        }

        if (m_options.LegacyProcedural)
        {
            if (!m_manorScene.Initialize(
                    GetDevice(), *GetRHI().GetQueue(), *m_uploadFence, m_renderer,
                    GetRHI().GetSwapChain()->GetFormat()))
            {
                AETHER_LOG_ERROR("Runtime", "Failed to initialize procedural manor scene");
                return false;
            }
            Aether::Renderer::ManorFrameData frame;
            m_manorScene.BuildFrame(frame);
            m_camera.Position = frame.SuggestedCameraPosition;
            m_camera.LookAt(frame.SuggestedCameraTarget);
            m_camera.SetAspect(
                static_cast<float>(GetRHI().GetWidth()) /
                static_cast<float>(GetRHI().GetHeight()));
            AETHER_LOG_INFO("Runtime",
                "AetherRuntime started (Procedural Manor + Stage 7 Deferred / GBuffer / RenderGraph / HDR / ACES / SSAO / TAA)");
            return true;
        }

        const std::filesystem::path root = m_options.HasProject
            ? m_options.Project.RootDirectory : FindLegacyProjectRoot();
        if (root.empty())
        {
            AETHER_LOG_ERROR("Runtime", "Cannot locate game project or Content directory");
            return false;
        }
        const std::filesystem::path contentRoot = !m_options.ContentOverride.empty()
            ? m_options.ContentOverride : (m_options.HasProject
                ? m_options.Project.ResolveContentPath() : root / "Content");
        m_assets.SetRootDirectory(contentRoot);
        m_audio.SetContentRoot(contentRoot);
        Aether::Resource::RegisterDefaultImporters(m_assets);

        std::filesystem::path scenePath;
        if (!m_options.SceneOverride.empty())
        {
            scenePath = m_options.SceneOverride.is_absolute()
                ? m_options.SceneOverride : (contentRoot / m_options.SceneOverride);
        }
        else if (m_options.HasProject)
        {
            scenePath = m_options.Project.ResolveSceneFile();
        }
        else
        {
            scenePath = root / (m_options.LegacyStage6
                ? "Content/Scenes/Stage6Demo.scene.json"
                : "Content/Scenes/ManorEstate.scene.json");
        }

        std::string error;
        if (!Aether::Scene::Serialization::SceneSerializer::LoadFromFile(
                m_world, &m_assets, scenePath, error))
        {
            AETHER_LOG_ERROR("Runtime", "Failed to load scene '", scenePath.string(), "': ", error);
            return false;
        }

        if (!m_sceneRenderer.Initialize(
                GetDevice(), *GetRHI().GetQueue(), *m_uploadFence, m_renderer, m_assets,
                GetRHI().GetSwapChain()->GetFormat()) ||
            !m_sceneRenderer.SyncWorld(m_world))
        {
            AETHER_LOG_ERROR("Runtime", "Failed to initialize scene renderer");
            return false;
        }

        if (!m_animations.Initialize(
                GetDevice(), *GetRHI().GetQueue(), *m_uploadFence, m_assets, m_sceneRenderer) ||
            !m_animations.SyncWorld(m_world))
        {
            AETHER_LOG_ERROR("Runtime", "Failed to initialize animation system");
            return false;
        }
        if (!m_audio.Initialize())
        {
            AETHER_LOG_ERROR("Runtime", "Failed to initialize audio system");
            return false;
        }
        if (!m_physics.Initialize() || !m_physics.SyncWorld(m_world))
        {
            AETHER_LOG_ERROR("Runtime", "Failed to initialize physics system");
            return false;
        }
        if (m_options.HasProject)
        {
            const Game::PhysicsConfig& pc = m_options.Project.Settings.Physics;
            m_physics.SetGravity({ pc.GravityX, pc.GravityY, pc.GravityZ });
        }
        AETHER_LOG_INFO("Runtime", "Stage 8 systems initialized: ",
            m_animations.GetControllerCount(), " animation controllers, ",
            m_animations.GetSkinnedMeshCount(), " skinned meshes, ",
            m_physics.GetBodyCount(), " physics bodies, ",
            m_audio.GetSourceCount(), " audio sources");

        Aether::Renderer::SceneFrameData frame;
        m_sceneRenderer.BuildFrame(m_world, frame);
        if (frame.HasActiveCamera)
        {
            m_camera.Position = frame.CameraPosition;
            m_camera.LookAt(frame.CameraPosition + frame.CameraForward);
        }
        m_camera.SetAspect(
            static_cast<float>(GetRHI().GetWidth()) /
            static_cast<float>(GetRHI().GetHeight()));

        // OW-016: opt-in character controller. FreeFly remains the default so
        // all existing demos and baseline captures are unchanged; pass
        // --character or press V (or call engine.set_character_mode) to switch.
        Scene::CharacterComponent characterConfig;
        characterConfig.Mode = m_options.StartInCharacterMode
            ? Scene::CharacterComponent::ControlMode::Character
            : Scene::CharacterComponent::ControlMode::FreeFly;
        m_world.ForEachComponent<Scene::CharacterComponent>(
            [&](Scene::EntityId, const Scene::CharacterComponent& component)
        {
            characterConfig = component;
            if (m_options.StartInCharacterMode)
            {
                characterConfig.Mode = Scene::CharacterComponent::ControlMode::Character;
            }
        });
        Math::Vector3 startFeet{ 0.0f, 0.0f, 0.0f };
        if (frame.HasActiveCamera)
        {
            startFeet = { frame.CameraPosition.X,
                frame.CameraPosition.Y - characterConfig.EyeHeight,
                frame.CameraPosition.Z };
        }
        if (!m_character.Initialize(characterConfig, startFeet, nullptr))
        {
            AETHER_LOG_ERROR("Runtime", "Failed to initialize character controller");
            return false;
        }
        m_character.SetLook(m_camera.Yaw, m_camera.Pitch);
        if (characterConfig.Mode == Scene::CharacterComponent::ControlMode::Character)
        {
            m_character.Update(0.0f, Gameplay::CharacterInput{}, m_camera);
        }
        AETHER_LOG_INFO("Runtime", "Character controller ready (mode=",
            m_character.GetControlMode() == Scene::CharacterComponent::ControlMode::Character
                ? "Character" : "FreeFly", ", press V to toggle)");

        UpdateStage8Systems(0.0f);

        AETHER_LOG_INFO("Runtime", "Scene world initialized with ",
            m_world.GetEntityCount(), " entities, ", m_assets.GetRecordCount(),
            " asset records, ", m_sceneRenderer.GetUploadedMeshCount(), " GPU meshes, ",
            m_sceneRenderer.GetUploadedMaterialCount(), " GPU materials (",
            scenePath.generic_string(), ")");

        ConfigureCellStreaming();

        if (!InitializeNpcs())
        {
            return false;
        }

        if (!InitializeScripts())
        {
            return false;
        }

        AETHER_LOG_INFO("Runtime", "AetherRuntime started (",
            (m_options.HasProject ? m_options.Project.Name : "StandaloneScene"),
            ", GameProject -> Scene -> Stage 7/8/11 -> Lua 5.4)");
        return true;
    }

    // OW-009: bind scene cell activation to real asset streaming (CPU decode
    // through AssetManager + GPU upload/release through Texture2D/DeferRelease).
    void ConfigureCellStreaming()
    {
        m_worldPartition.EnableSceneIntegration(m_world, false);
        std::vector<Aether::World::CellCoord> occupiedCells;
        m_world.ForEachEntityId([&](Aether::Scene::EntityId id)
        {
            const auto* transform =
                m_world.GetComponent<Aether::Scene::TransformComponent>(id);
            if (!transform) return;
            const Aether::World::CellCoord coord =
                m_worldPartition.GetSpace().CellAt(transform->Position);
            if (std::find(occupiedCells.begin(), occupiedCells.end(), coord) ==
                occupiedCells.end())
            {
                occupiedCells.push_back(coord);
            }
        });
        if (occupiedCells.empty())
        {
            occupiedCells.push_back({ 0, 0 });
        }

        std::vector<Aether::Resource::AssetRecord> textures;
        for (const auto& record : m_assets.GetRecords())
        {
            if (record.Type == Aether::Resource::AssetType::Texture &&
                !record.SourcePath.empty())
            {
                textures.push_back(record);
            }
        }
        if (textures.empty())
        {
            AETHER_LOG_INFO("Runtime", "Cell streaming: no texture assets registered");
            return;
        }

        std::unordered_map<Aether::World::CellId,
            std::vector<Aether::World::CellStreamingAsset>> byCell;
        for (std::size_t i = 0; i < textures.size(); ++i)
        {
            const auto& record = textures[i];
            const Aether::World::CellCoord coord = occupiedCells[i % occupiedCells.size()];
            const Aether::World::CellId cellId =
                m_worldPartition.GetSpace().ToCellId(coord);
            Aether::World::CellStreamingAsset asset;
            asset.Id = record.SourcePath;
            asset.DebugName = record.SourcePath;
            asset.SizeBytes = 256ull * 256ull * 4ull;
            asset.WorldPosition = m_worldPartition.GetSpace().CellCenter(coord);
            asset.Prepare = [&assets = m_assets, record]() -> std::shared_ptr<void>
            {
                return assets.Load<Aether::Resource::ImportedTextureData>(record.Id);
            };
            asset.Commit = [this, record](const std::shared_ptr<void>& payload) -> bool
            {
                const auto* data = static_cast<const Aether::Resource::ImportedTextureData*>(
                    payload.get());
                if (!data || data->Width == 0 || data->Height == 0 || data->RGBA.empty())
                {
                    return false;
                }
                auto texture = std::make_shared<Aether::Renderer::Texture2D>();
                if (!texture->Initialize(GetDevice(), *GetRHI().GetQueue(), *m_uploadFence,
                        data->Width, data->Height, data->RGBA.data(),
                        data->RGBA.size(), record.SourcePath.c_str(), &GetRHI()))
                {
                    return false;
                }
                std::lock_guard<std::mutex> lock(m_streamedTexturesMutex);
                m_streamedTextures[record.SourcePath] = std::move(texture);
                return true;
            };
            asset.Release = [this, record]()
            {
                std::shared_ptr<Aether::Renderer::Texture2D> texture;
                {
                    std::lock_guard<std::mutex> lock(m_streamedTexturesMutex);
                    auto it = m_streamedTextures.find(record.SourcePath);
                    if (it == m_streamedTextures.end()) return;
                    texture = std::move(it->second);
                    m_streamedTextures.erase(it);
                }
                if (texture)
                {
                    GetRHI().DeferRelease([tex = std::move(texture)]()
                    {
                        tex->Shutdown();
                    });
                }
            };
            byCell[cellId].push_back(std::move(asset));
        }

        m_cellStreamer.SetAssetProvider(
            [byCell = std::move(byCell)](Aether::World::CellId cell)
            {
                auto it = byCell.find(cell);
                return it == byCell.end()
                    ? std::vector<Aether::World::CellStreamingAsset>{}
                    : it->second;
            });
        AETHER_LOG_INFO("Runtime", "Cell streaming configured: ", occupiedCells.size(),
            " occupied cells, ", textures.size(), " texture assets, ",
            m_streamingConfig.Enabled ? "enabled" : "disabled");
    }

    // OW-018: NPC systems are opt-in — scenes with no NpcComponent keep the
    // exact same runtime path as before (no navmesh bake, no AI tick).
    bool InitializeNpcs()
    {
        struct NpcSpawn
        {
            Aether::Scene::EntityId Id;
            std::string Name;
            Aether::Scene::NpcComponent Component;
            Aether::Math::Vector3 Position;
        };
        std::vector<NpcSpawn> spawns;
        const Aether::Scene::TerrainComponent* terrainComponent = nullptr;
        m_world.ForEachComponent<Aether::Scene::TerrainComponent>(
            [&](Aether::Scene::EntityId, const Aether::Scene::TerrainComponent& terrain)
        {
            if (!terrainComponent && terrain.IsValid()) terrainComponent = &terrain;
        });
        m_world.ForEachComponent<Aether::Scene::NpcComponent>(
            [&](Aether::Scene::EntityId id, const Aether::Scene::NpcComponent& component)
        {
            const auto* transform = m_world.GetComponent<Aether::Scene::TransformComponent>(id);
            if (!transform) return;
            spawns.push_back({ id, m_world.GetEntityName(id), component, transform->Position });
        });
        if (spawns.empty()) return true;

        m_runtimeTerrain = std::make_unique<SceneTerrainBridge>(terrainComponent);
        const bool navReady = terrainComponent != nullptr &&
            m_navigation.Initialize(Aether::Gameplay::NavMeshConfig{}, m_runtimeTerrain.get());
        if (navReady)
        {
            const float cellSize = m_navigation.GetConfig().CellSize;
            std::unordered_set<Aether::Gameplay::NavCellCoord> cells;
            for (const NpcSpawn& spawn : spawns)
            {
                const int32_t cx = static_cast<int32_t>(std::floor(spawn.Position.X / cellSize));
                const int32_t cz = static_cast<int32_t>(std::floor(spawn.Position.Z / cellSize));
                for (int32_t dx = -1; dx <= 1; ++dx)
                {
                    for (int32_t dz = -1; dz <= 1; ++dz)
                    {
                        cells.insert({ cx + dx, cz + dz });
                    }
                }
            }
            for (const Aether::Gameplay::NavCellCoord cell : cells)
            {
                m_navigation.BakeCell(cell);
            }
        }

        Aether::Gameplay::NpcSystemConfig npcConfig;
        npcConfig.CellSize = m_worldPartition.GetSpace().GetCellSize();
        m_npcs.SetConfig(npcConfig);
        m_npcs.Initialize(&m_physics, navReady ? &m_navigation : nullptr,
            m_runtimeTerrain.get(), &m_worldPartition.GetLifecycle());
        for (const NpcSpawn& spawn : spawns)
        {
            m_npcs.RegisterNpc(spawn.Id, spawn.Component, spawn.Position, spawn.Name);
        }
        m_npcsInitialized = true;
        AETHER_LOG_INFO("Runtime", "NPC system ready (", spawns.size(), " NPCs, navmesh=",
            navReady ? "baked" : "kinematic fallback", ")");
        return true;
    }

    void OnUpdate(float deltaTime) override
    {
        TickGame(deltaTime);
        Aether::Application::OnUpdate(deltaTime);
    }

    void OnRender(float deltaTime) override
    {
        m_camera.SetAspect(
            static_cast<float>(GetRHI().GetWidth()) /
            static_cast<float>(GetRHI().GetHeight()));
        const auto& actions = m_options.HasProject
            ? m_options.Project.Settings.Input : Game::InputActionMap{};
        if (Gameplay::WasToggleCharacterModePressed(GetInput(), actions))
        {
            const Scene::CharacterComponent::ControlMode next =
                m_character.GetControlMode() == Scene::CharacterComponent::ControlMode::Character
                    ? Scene::CharacterComponent::ControlMode::FreeFly
                    : Scene::CharacterComponent::ControlMode::Character;
            m_character.SetControlMode(next, &m_camera);
            AETHER_LOG_INFO("Runtime", "Character mode switched to ",
                next == Scene::CharacterComponent::ControlMode::Character
                    ? "Character" : "FreeFly");
        }
        if (m_character.GetControlMode() == Scene::CharacterComponent::ControlMode::Character)
        {
            const Gameplay::CharacterInput input = Gameplay::BuildCharacterInput(
                GetInput(), actions, m_character.GetSnapshot().Yaw);
            m_character.Update(deltaTime, input, m_camera);
        }
        else
        {
            m_camera.ApplyInput(GetInput(), deltaTime);
            m_character.SetLook(m_camera.Yaw, m_camera.Pitch);
        }
        m_cellStreamer.Update(m_camera.Position, m_streamingConfig);
        const auto& streamingStats = m_streamer.GetStats();
        if (m_streamingConfig.Enabled && streamingStats.TotalCount > 0 &&
            (m_streamingLogTimer == 0 ||
             (!m_streamingResidentLogged && streamingStats.ResidentCount > 0)))
        {
            m_streamingResidentLogged = streamingStats.ResidentCount > 0;
            AETHER_LOG_INFO("Runtime", "Cell streaming stats: ResidentCount=",
                streamingStats.ResidentCount, " PendingCount=", streamingStats.PendingCount,
                " ResidentBytes=", streamingStats.ResidentBytes,
                " BudgetBytes=", streamingStats.BudgetBytes,
                " TotalPrepareMilliseconds=", streamingStats.TotalPrepareMilliseconds,
                " DegradeLevel=", m_cellStreamer.GetDegradeLevel());
            m_streamingLogTimer = 120;
        }
        else if (m_streamingLogTimer > 0)
        {
            --m_streamingLogTimer;
        }

        if (m_options.LegacyProcedural)
        {
            Aether::Renderer::ManorFrameData frame;
            m_manorScene.BuildFrame(frame);
            m_renderer.RenderFrame(
                m_camera, frame.Items, kClearColor,
                frame.LightDirection, frame.LightColor, frame.AmbientLight, frame.LocalLights);
            return;
        }

        UpdateStage8Systems(deltaTime);
        Aether::Renderer::SceneFrameData frame;
        m_sceneRenderer.BuildFrame(m_world, frame);
        m_renderer.SetDirectionalLightCastsShadow(frame.PrimaryDirectionalCastsShadow);
        m_renderer.RenderFrame(
            m_camera, frame.Items, kClearColor,
            frame.LightDirection, frame.LightColor, frame.AmbientLight, frame.LocalLights);
    }

    void OnShutdown() override
    {
        m_scripts.Shutdown();
        m_audio.Shutdown();
        m_animations.Shutdown();
        m_npcs.Shutdown();
        m_navigation.Shutdown();
        m_character.Shutdown();
        m_physics.Shutdown();
        m_cellStreamer.Shutdown();
        m_streamer.Clear();
        // Renderer::Shutdown waits for the GPU before scene materials release
        // their constant buffers (critical after a swapchain resize).
        m_renderer.Shutdown();
        m_manorScene.Shutdown();
        m_sceneRenderer.Shutdown();
        m_environmentMap.Shutdown();
        m_world.Clear();
        m_assets.Clear();
        AETHER_LOG_INFO("Runtime", "AetherRuntime stopped");
        Aether::Application::OnShutdown();
    }

private:
    static std::filesystem::path GetExecutableDirectory()
    {
        wchar_t buffer[MAX_PATH] = {};
        const DWORD length = GetModuleFileNameW(nullptr, buffer, MAX_PATH);
        if (length == 0 || length >= MAX_PATH) return {};
        return std::filesystem::path(buffer).parent_path();
    }

    bool InitializeScripts()
    {
        if (m_options.NoScripts)
        {
            return true;
        }
        Scripting::ScriptBindings bindings;
        bindings.Log = [](std::string_view message)
        {
            AETHER_LOG_INFO("Script", message);
        };
        bindings.GetConfig = [this](std::string_view key) -> std::string
        {
            if (!m_options.HasProject) return {};
            const auto it = m_options.Project.Settings.Properties.find(std::string(key));
            return it != m_options.Project.Settings.Properties.end() ? it->second : std::string{};
        };
        bindings.GetEntityCount = [this]() -> uint32_t
        {
            return static_cast<uint32_t>(m_world.GetEntityCount());
        };
        bindings.FindEntity = [this](std::string_view name, uint64_t& outId) -> bool
        {
            Scene::Entity entity = m_world.FindEntityByName(name);
            if (!entity.IsValid()) return false;
            outId = entity.GetId().GetValue();
            return true;
        };
        auto toEntityId = [](uint64_t value) -> Scene::EntityId
        {
            return Scene::EntityId(
                static_cast<uint32_t>(value & 0xFFFFFFFFull),
                static_cast<uint32_t>(value >> 32));
        };
        bindings.GetPosition = [this, toEntityId](
            uint64_t rawId, float& x, float& y, float& z) -> bool
        {
            const Scene::EntityId id = toEntityId(rawId);
            if (!m_world.IsAlive(id)) return false;
            const auto* transform = m_world.GetComponent<Scene::TransformComponent>(id);
            if (!transform) return false;
            x = transform->Position.X; y = transform->Position.Y; z = transform->Position.Z;
            return true;
        };
        bindings.SetPosition = [this, toEntityId](
            uint64_t rawId, float x, float y, float z) -> bool
        {
            const Scene::EntityId id = toEntityId(rawId);
            if (!m_world.IsAlive(id)) return false;
            auto* transform = m_world.GetComponent<Scene::TransformComponent>(id);
            if (!transform) return false;
            transform->UseCustomLocalMatrix = false;
            transform->Position = { x, y, z };
            transform->RefreshLocal();
            m_world.UpdateTransforms();
            return true;
        };
        bindings.GetRotation = [this, toEntityId](
            uint64_t rawId, float& pitch, float& yaw, float& roll) -> bool
        {
            const Scene::EntityId id = toEntityId(rawId);
            if (!m_world.IsAlive(id)) return false;
            const auto* transform = m_world.GetComponent<Scene::TransformComponent>(id);
            if (!transform) return false;
            pitch = transform->Rotation.X; yaw = transform->Rotation.Y; roll = transform->Rotation.Z;
            return true;
        };
        bindings.SetRotation = [this, toEntityId](
            uint64_t rawId, float pitch, float yaw, float roll) -> bool
        {
            const Scene::EntityId id = toEntityId(rawId);
            if (!m_world.IsAlive(id)) return false;
            auto* transform = m_world.GetComponent<Scene::TransformComponent>(id);
            if (!transform) return false;
            transform->UseCustomLocalMatrix = false;
            transform->Rotation = { pitch, yaw, roll };
            transform->RefreshLocal();
            m_world.UpdateTransforms();
            return true;
        };
        bindings.ApplyImpulse = [this, toEntityId](
            uint64_t rawId, float x, float y, float z) -> bool
        {
            return m_physics.ApplyImpulse(toEntityId(rawId), { x, y, z });
        };
        bindings.IsActionPressed = [this](std::string_view action) -> bool
        {
            const uint32_t code = m_options.HasProject
                ? m_options.Project.Settings.Input.KeyCode(action)
                : 0;
            if (code == 0) return false;
            if (code >= Game::InputActionMap::kMouseBase)
            {
                return GetInput().IsMouseButtonDown(code - Game::InputActionMap::kMouseBase);
            }
            return GetInput().IsKeyDown(code);
        };
        bindings.GetCharacterMode = [this]() -> std::string
        {
            return m_character.GetControlMode() ==
                Scene::CharacterComponent::ControlMode::Character
                ? "Character" : "FreeFly";
        };
        bindings.SetCharacterMode = [this](std::string_view mode) -> bool
        {
            if (mode != "Character" && mode != "FreeFly") return false;
            m_character.SetControlMode(
                mode == "Character"
                    ? Scene::CharacterComponent::ControlMode::Character
                    : Scene::CharacterComponent::ControlMode::FreeFly,
                &m_camera);
            return true;
        };
        bindings.GetCharacterPosition = [this](float& x, float& y, float& z) -> bool
        {
            if (!m_character.IsInitialized()) return false;
            const Gameplay::CharacterSnapshot snapshot = m_character.GetSnapshot();
            x = snapshot.FeetPosition.X;
            y = snapshot.FeetPosition.Y;
            z = snapshot.FeetPosition.Z;
            return true;
        };
        bindings.DefineBehavior = [this](std::string_view name, std::string_view spec) -> bool
        {
            if (!m_npcsInitialized) return false;
            std::string error;
            const bool ok = m_npcs.DefineBehavior(std::string(name), spec, error);
            if (!ok) AETHER_LOG_WARNING("Script", "define_behavior('", name, "') failed: ", error);
            return ok;
        };
        bindings.AssignBehavior = [this](std::string_view npc, std::string_view tree) -> bool
        {
            return m_npcsInitialized && m_npcs.AssignBehaviorByName(npc, tree);
        };
        bindings.SetNpcGoal = [this](std::string_view npc, float x, float y, float z) -> bool
        {
            return m_npcsInitialized && m_npcs.SetNpcGoalByName(npc, { x, y, z });
        };
        bindings.GetNpcPosition = [this](std::string_view npc,
            float& x, float& y, float& z) -> bool
        {
            if (!m_npcsInitialized) return false;
            Aether::Math::Vector3 position;
            if (!m_npcs.GetNpcPositionByName(npc, position)) return false;
            x = position.X; y = position.Y; z = position.Z;
            return true;
        };
        bindings.GetNpcState = [this](std::string_view npc) -> std::string
        {
            return m_npcsInitialized ? m_npcs.GetNpcStateByName(npc) : std::string{};
        };
        bindings.GetNpcCount = [this]() -> uint32_t
        {
            return m_npcsInitialized ? m_npcs.GetStats().RegisteredCount : 0u;
        };
        bindings.EmitSound = [this](float x, float y, float z, float radius)
        {
            if (m_npcsInitialized) m_npcs.EmitSound({ x, y, z }, radius);
        };
        bindings.EmitEvent = [this](std::string_view name, std::string_view payload)
        {
            m_scripts.DispatchEvent(name, payload);
        };

        if (!m_scripts.Initialize(std::move(bindings)))
        {
            return false;
        }

        std::string error;
        std::vector<std::filesystem::path> scripts;
        if (m_options.HasProject)
        {
            for (const std::string& relative : m_options.Project.Scripts)
            {
                scripts.push_back(m_options.Project.ResolveScriptFile(relative));
            }
        }
        for (const auto& script : m_options.ScriptOverrides)
        {
            scripts.push_back(script.is_absolute() ? script
                : (m_options.HasProject ? m_options.Project.RootDirectory : GetExecutableDirectory()) / script);
        }
        for (const auto& script : scripts)
        {
            if (!m_scripts.LoadScript(script, error))
            {
                return false;
            }
        }
        m_scripts.CallOnStart();
        AETHER_LOG_INFO("Runtime", "Script runtime ready (", m_scripts.GetScriptCount(), " scripts)");
        return true;
    }

    void TickGame(float deltaTime)
    {
        m_hotReloadTimer += deltaTime;
        if (m_hotReloadTimer >= 0.5f)
        {
            m_hotReloadTimer = 0.0f;
            std::string error;
            m_scripts.ReloadChangedScripts(error);
        }

        const auto& input = m_options.HasProject
            ? m_options.Project.Settings.Input : Game::InputActionMap{};
        if (const uint32_t pauseKey = input.KeyCode("Pause");
            pauseKey != 0 && GetInput().WasKeyPressed(pauseKey))
        {
            PostMessageW(GetWindow().GetHandle(), WM_CLOSE, 0, 0);
            return;
        }
        if (const uint32_t interactKey = input.KeyCode("Interact");
            interactKey != 0 && GetInput().WasKeyPressed(interactKey))
        {
            m_scripts.DispatchEvent("Interact", "pressed");
        }
        m_scripts.Tick(deltaTime);

        if (m_npcsInitialized)
        {
            const Aether::Math::Vector3 playerFeet =
                m_character.GetControlMode() ==
                Aether::Scene::CharacterComponent::ControlMode::Character
                    ? m_character.GetSnapshot().FeetPosition
                    : m_camera.Position;
            m_npcs.Tick(deltaTime, playerFeet, m_camera.GetForwardVector());
            m_npcs.SyncToWorld(m_world);
        }
    }

    void UpdateStage8Systems(float deltaTime)
    {
        m_world.ForEachComponent<Scene::AudioListenerComponent>(
            [this](Scene::EntityId id, const Scene::AudioListenerComponent& listener)
        {
            if (!listener.Active) return;
            auto* transform = m_world.GetComponent<Scene::TransformComponent>(id);
            if (!transform) return;
            transform->UseCustomLocalMatrix = false;
            transform->Position = m_camera.Position;
            transform->Rotation = { m_camera.Pitch, m_camera.Yaw, 0.0f };
            transform->RefreshLocal();
        });
        m_physics.Step(deltaTime, m_world);
        m_animations.Tick(deltaTime, m_world);
        m_audio.SyncWorld(m_world, m_camera.Position, m_camera.GetForwardVector());
    }

    LaunchOptions m_options;
    // Owned for the whole application lifetime: AnimationSystem keeps a raw
    // pointer for per-frame skinned vertex uploads.
    std::unique_ptr<Aether::RHI::RHIFence> m_uploadFence;
    Aether::Renderer::Renderer m_renderer;
    Aether::Renderer::Camera m_camera;
    Aether::Renderer::EnvironmentMap m_environmentMap;
    Aether::Renderer::ManorScene m_manorScene;
    Aether::Renderer::SceneRenderer m_sceneRenderer;
    Aether::Renderer::AnimationSystem m_animations;
    Aether::Audio::AudioSystem m_audio;
    Aether::Physics::PhysicsWorld m_physics;
    Aether::Gameplay::CharacterController m_character{ m_physics };
    Aether::Gameplay::NavigationSystem m_navigation;
    Aether::Gameplay::NpcSystem m_npcs;
    std::unique_ptr<SceneTerrainBridge> m_runtimeTerrain;
    bool m_npcsInitialized = false;
    Aether::Resource::AssetManager m_assets;
    Aether::Resource::ResourceStreamer m_streamer;
    Aether::World::WorldPartition m_worldPartition{ Aether::World::WorldSpace(64.0f) };
    Aether::World::WorldStreamingController m_cellStreamer{ m_worldPartition, m_streamer };
    Aether::Resource::StreamingConfig m_streamingConfig;
    std::mutex m_streamedTexturesMutex;
    std::unordered_map<std::string,
        std::shared_ptr<Aether::Renderer::Texture2D>> m_streamedTextures;
    uint32_t m_streamingLogTimer = 0;
    bool m_streamingResidentLogged = false;
    Aether::Scene::World m_world;
    Aether::Scripting::ScriptRuntime m_scripts;
    float m_hotReloadTimer = 0.0f;
};

} // namespace

int main()
{
    AETHER_LOG_INFO("Runtime", "AetherEngine v0.1.0");
    const std::string args = GetCommandLineA();
    char modulePath[MAX_PATH] = {};
    GetModuleFileNameA(nullptr, modulePath, MAX_PATH);
    const std::filesystem::path exeDir = std::filesystem::path(modulePath).parent_path();

    LaunchOptions options;
    std::string error;
    if (!ParseLaunchOptions(args, exeDir, options, error))
    {
        AETHER_LOG_ERROR("Runtime", "Failed to parse game project: ", error);
        return 1;
    }
    RuntimeApplication app(options);
    return app.Run();
}
