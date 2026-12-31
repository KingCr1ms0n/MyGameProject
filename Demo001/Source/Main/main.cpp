#include <windows.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Audio/AudioSystem.h"
#include "Core/Application/Application.h"
#include "Core/Logging/Log.h"
#include "Core/Profiling/PerformanceStats.h"
#include "Demo001/Source/Game/CharacterAnimationRig.h"
#include "Demo001/Source/Game/DayNightController.h"
#include "Demo001/Source/Game/Demo001Config.h"
#include "Demo001/Source/UI/DemoUI.h"
#include "Game/GameConfig.h"
#include "Game/GameProject.h"
#include "Gameplay/Character/CharacterController.h"
#include "Gameplay/Character/CharacterInputMapper.h"
#include "Gameplay/Character/CharacterStatsSystem.h"
#include "Gameplay/Crafting/CraftingSystem.h"
#include "Gameplay/Interaction/InteractionSystem.h"
#include "Gameplay/Inventory/InventorySystem.h"
#include "Gameplay/Save/SaveGameSystem.h"
#include "Gameplay/Time/GameTimeSystem.h"
#include "Physics/PhysicsWorld.h"
#include "Renderer/Renderer.h"
#include "Renderer/Scene/AnimationSystem.h"
#include "Renderer/Scene/Camera.h"
#include "Renderer/Scene/SceneRenderer.h"
#include "Renderer/Texture/EnvironmentMap.h"
#include "Resource/Asset/AssetManager.h"
#include "Resource/Import/DefaultImporters.h"
#include "Resource/Import/ImageCodec.h"
#include "RHI/RHICommandList.h"
#include "RHI/RHIBuffer.h"
#include "RHI/RHIDescriptor.h"
#include "RHI/RHIFence.h"
#include "RHI/RHITexture.h"
#include "RHI/RHITypes.h"
#include "Scene/Component/AudioListenerComponent.h"
#include "Scene/Component/CharacterComponent.h"
#include "Scene/Component/CharacterStatsComponent.h"
#include "Scene/Component/GameTimeComponent.h"
#include "Scene/Component/InteractionComponent.h"
#include "Scene/Component/InventoryComponent.h"
#include "Scene/Component/TerrainComponent.h"
#include "Scene/Component/TransformComponent.h"
#include "Scene/Serialization/SceneSerializer.h"
#include "Scene/World.h"
#include "Renderer/Instancing/InstanceTypes.h"
#include "World/Terrain/ITerrainQuery.h"
#include "World/Vegetation/VegetationDensityMap.h"
#include "World/Vegetation/VegetationSystem.h"
#include "World/Water/WaterSystem.h"

namespace
{

using namespace Aether;
using namespace Aether::Demo001;

constexpr std::string_view kDefaultSceneRelative = "Demo001/Scenes/Demo001Manor.scene.json";
constexpr std::string_view kContractDefaultScene = "Content/Scenes/Demo001Manor.scene.json";
constexpr std::string_view kCharacterAssetPath = "demo001/models/character.gltf";
constexpr float kAutoSaveIntervalSeconds = 5.0f;

// Bridges the serialized Scene::TerrainComponent to the ITerrainQuery contract
// consumed by Gameplay::CharacterController.
class SceneTerrainBridge final : public World::ITerrainQuery
{
public:
    explicit SceneTerrainBridge(const Scene::TerrainComponent* terrain) noexcept
        : m_terrain(terrain) {}

    float HeightAt(float x, float z) const noexcept override
    {
        return m_terrain ? m_terrain->HeightAt(x, z) : 0.0f;
    }
    Math::Vector3 NormalAt(float x, float z) const noexcept override
    {
        return m_terrain ? m_terrain->NormalAt(x, z)
                         : Math::Vector3{ 0.0f, 1.0f, 0.0f };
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
    const Scene::TerrainComponent* m_terrain = nullptr;
};

// Offscreen render target + readback used only by --screenshot=<path>.
// Mirrors Tests/IntegrationTests/RenderProbe without depending on test code.
class ScreenshotProbe
{
public:
    ScreenshotProbe(RHI::RHIDevice& device, RHI::RHICommandQueue& queue,
                    uint32_t width, uint32_t height, const float clearColor[4])
        : m_device(&device), m_queue(&queue), m_width(width), m_height(height)
    {
        m_rowPitch = (width * 4u + 255u) & ~255u;

        RHI::RHITextureDesc colorDesc{};
        colorDesc.Width = width;
        colorDesc.Height = height;
        colorDesc.Format = RHI::RHIFormat::R8G8B8A8_UNORM;
        colorDesc.Usage = RHI::RHITextureUsage::RenderTarget;
        colorDesc.InitialState = RHI::RHIResourceState::RenderTarget;
        std::array<float, 4> optimal{};
        for (uint32_t i = 0; i < 4; ++i) optimal[i] = clearColor[i];
        colorDesc.ClearColor = optimal;
        m_colorTexture = device.CreateTexture(colorDesc);

        RHI::RHIDescriptorHeapDesc rtvDesc{};
        rtvDesc.Type = RHI::RHIDescriptorHeapType::RTV;
        rtvDesc.Capacity = 1;
        m_rtvHeap = device.CreateDescriptorHeap(rtvDesc);

        RHI::RHITextureDesc depthDesc{};
        depthDesc.Width = width;
        depthDesc.Height = height;
        depthDesc.Format = RHI::RHIFormat::D32_FLOAT;
        depthDesc.Usage = RHI::RHITextureUsage::DepthStencil;
        depthDesc.InitialState = RHI::RHIResourceState::DepthWrite;
        m_depthTexture = device.CreateTexture(depthDesc);

        RHI::RHIDescriptorHeapDesc dsvDesc{};
        dsvDesc.Type = RHI::RHIDescriptorHeapType::DSV;
        dsvDesc.Capacity = 1;
        m_dsvHeap = device.CreateDescriptorHeap(dsvDesc);

        RHI::RHIBufferDesc readbackDesc{};
        readbackDesc.SizeInBytes = static_cast<uint64_t>(m_rowPitch) * height;
        readbackDesc.Usage = RHI::RHIBufferUsage::CopyDest | RHI::RHIBufferUsage::Readback;
        readbackDesc.CPUAccessible = true;
        m_readbackBuffer = device.CreateBuffer(readbackDesc);
        m_uploadFence = device.CreateFence();

        m_rtv = m_rtvHeap ? m_rtvHeap->CreateRenderTargetView(*m_colorTexture, 0)
                          : RHI::RHIDescriptorHandle{};
        m_dsv = m_dsvHeap ? m_dsvHeap->CreateDepthStencilView(*m_depthTexture, 0)
                          : RHI::RHIDescriptorHandle{};
    }

    bool IsValid() const
    {
        return m_colorTexture && m_rtvHeap && m_depthTexture && m_dsvHeap &&
               m_readbackBuffer && m_uploadFence && m_rtv.Valid && m_dsv.Valid;
    }

    Renderer::RenderTargetDesc Target() const
    {
        return { m_rtv, m_dsv, m_width, m_height };
    }

    bool SavePng(const std::filesystem::path& path, uint64_t fenceValue)
    {
        auto commandList = m_device->CreateCommandList(RHI::RHICommandQueueType::Direct);
        if (!commandList || !commandList->Reset()) return false;
        commandList->TransitionBarrier(
            *m_colorTexture, RHI::RHIResourceState::RenderTarget,
            RHI::RHIResourceState::CopySource);
        commandList->CopyTextureToBuffer(
            *m_colorTexture, *m_readbackBuffer, 0, 0, m_width, m_height);
        commandList->TransitionBarrier(
            *m_colorTexture, RHI::RHIResourceState::CopySource,
            RHI::RHIResourceState::RenderTarget);
        if (!commandList->Close())
        {
            m_device->FlushDebugMessages();
            return false;
        }
        m_queue->Execute(*commandList);
        m_queue->Signal(*m_uploadFence, fenceValue);
        m_uploadFence->Wait(fenceValue);

        void* mapped = m_readbackBuffer->Map();
        if (!mapped) return false;
        const auto* bytes = static_cast<const uint8_t*>(mapped);
        std::vector<uint8_t> rgba(
            static_cast<std::size_t>(m_width) * m_height * 4u);
        for (uint32_t y = 0; y < m_height; ++y)
        {
            std::memcpy(rgba.data() + static_cast<std::size_t>(y) * m_width * 4u,
                        bytes + static_cast<std::size_t>(y) * m_rowPitch,
                        static_cast<std::size_t>(m_width) * 4u);
        }
        m_readbackBuffer->Unmap();
        return Resource::SavePngRGBA8(
            path.string(), m_width, m_height, rgba.data());
    }

private:
    RHI::RHIDevice* m_device = nullptr;
    RHI::RHICommandQueue* m_queue = nullptr;
    uint32_t m_width = 0;
    uint32_t m_height = 0;
    uint32_t m_rowPitch = 0;
    std::unique_ptr<RHI::RHITexture> m_colorTexture;
    std::unique_ptr<RHI::RHIDescriptorHeap> m_rtvHeap;
    std::unique_ptr<RHI::RHITexture> m_depthTexture;
    std::unique_ptr<RHI::RHIDescriptorHeap> m_dsvHeap;
    std::unique_ptr<RHI::RHIBuffer> m_readbackBuffer;
    std::unique_ptr<RHI::RHIFence> m_uploadFence;
    RHI::RHIDescriptorHandle m_rtv;
    RHI::RHIDescriptorHandle m_dsv;
};

struct LaunchOptions
{
    Demo001Config Config;
    Game::GameProject Project;
    bool HasProject = false;
    bool HasSpawnOverride = false;
    bool HasFixedCamera = false;
    float FixedCamera[5]{}; // px, py, pz, yaw(rad), pitch(rad)
    std::filesystem::path ProjectFile;
    std::filesystem::path ContentOverride;
    std::filesystem::path ShaderOverride;
    std::string ScreenshotPath;
    int HourOverride = -1;
    std::string CommandLine;
};

std::wstring Utf8ToWide(std::string_view utf8)
{
    if (utf8.empty()) return L"AetherEngine Demo001";
    const int length = MultiByteToWideChar(
        CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
    if (length <= 0) return L"AetherEngine Demo001";
    std::wstring result(static_cast<std::size_t>(length), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()),
        result.data(), length);
    return result;
}

std::filesystem::path GetExecutableDirectory()
{
    wchar_t buffer[MAX_PATH] = {};
    const DWORD length = GetModuleFileNameW(nullptr, buffer, MAX_PATH);
    if (length == 0 || length >= MAX_PATH) return {};
    return std::filesystem::path(buffer).parent_path();
}

std::filesystem::path FindDemoProjectFile(const std::filesystem::path& exeDir)
{
    // A packaged game carries GameProject.json next to its executable; prefer
    // it over any source-tree descriptor found by walking up from exeDir.
    if (!exeDir.empty())
    {
        const auto packaged = exeDir / "GameProject.json";
        if (std::filesystem::is_regular_file(packaged))
        {
            return packaged;
        }
    }
    const std::vector<std::filesystem::path> starts = {
        std::filesystem::current_path(), exeDir
    };
    for (const std::filesystem::path& start : starts)
    {
        std::filesystem::path root = start;
        for (int i = 0; i < 6 && !root.empty(); ++i)
        {
            const auto candidate = root / "Demo001/GameProject.json";
            if (std::filesystem::is_regular_file(candidate))
            {
                return candidate;
            }
            const std::filesystem::path parent = root.parent_path();
            if (parent == root) break;
            root = parent;
        }
    }
    return {};
}

std::filesystem::path FindContentRoot(const std::filesystem::path& exeDir)
{
    if (!exeDir.empty())
    {
        const auto packaged = exeDir / "Content/Demo001/Scenes/Demo001Manor.scene.json";
        if (std::filesystem::is_regular_file(packaged))
        {
            return exeDir / "Content";
        }
    }
    const std::vector<std::filesystem::path> starts = {
        std::filesystem::current_path(), exeDir
    };
    for (const std::filesystem::path& start : starts)
    {
        std::filesystem::path root = start;
        for (int i = 0; i < 6 && !root.empty(); ++i)
        {
            const auto candidate = root / "Content/Demo001/Scenes/Demo001Manor.scene.json";
            if (std::filesystem::is_regular_file(candidate))
            {
                return root / "Content";
            }
            const std::filesystem::path parent = root.parent_path();
            if (parent == root) break;
            root = parent;
        }
    }
    return {};
}

bool ParseLaunchOptions(int argc, char** argv, LaunchOptions& options, std::string& error)
{
    options.CommandLine = GetCommandLineA();
    options.Config = Demo001Config::FromCommandLine(argc, argv);

    for (int i = 0; i < argc; ++i)
    {
        if (!argv[i]) continue;
        const std::string_view arg(argv[i]);
        if (arg.starts_with("--project="))
        {
            options.ProjectFile = std::string(arg.substr(10));
        }
        else if (arg.starts_with("--content="))
        {
            options.ContentOverride = std::string(arg.substr(10));
        }
        else if (arg.starts_with("--shaders="))
        {
            options.ShaderOverride = std::string(arg.substr(10));
        }
        else if (arg.starts_with("--screenshot="))
        {
            options.ScreenshotPath = std::string(arg.substr(13));
        }
        else if (arg.starts_with("--hour="))
        {
            options.HourOverride = std::clamp(
                std::atoi(std::string(arg.substr(7)).c_str()), 0, 23);
        }
        else if (arg.starts_with("--spawn="))
        {
            options.HasSpawnOverride = true;
        }
        else if (arg.starts_with("--fixedCamera="))
        {
            // RenderQualityLab: px,py,pz,yaw,pitch (yaw/pitch in radians).
            const std::string values(arg.substr(14));
            float parsed[5]{};
            std::size_t start = 0;
            bool ok = true;
            for (uint32_t k = 0; k < 5 && ok; ++k)
            {
                const std::size_t comma = values.find(',', start);
                const std::string token = values.substr(
                    start, comma == std::string::npos ? std::string::npos : comma - start);
                try
                {
                    parsed[k] = std::stof(token);
                }
                catch (...)
                {
                    ok = false;
                }
                if (comma == std::string::npos)
                {
                    if (k != 4) ok = false;
                    break;
                }
                start = comma + 1;
            }
            if (ok)
            {
                options.HasFixedCamera = true;
                std::memcpy(options.FixedCamera, parsed, sizeof(parsed));
            }
        }
    }

    if (options.ProjectFile.empty())
    {
        options.ProjectFile = FindDemoProjectFile(GetExecutableDirectory());
    }
    if (options.ProjectFile.empty())
    {
        options.ProjectFile = Game::GameProject::FindProjectFile(
            std::filesystem::current_path(), GetExecutableDirectory());
    }
    if (!options.ProjectFile.empty())
    {
        if (!Game::GameProject::LoadFromFile(options.ProjectFile, options.Project, error))
        {
            return false;
        }
        options.HasProject = true;
        options.Project.Settings.ApplyCommandLineOverrides(options.CommandLine);
        // An explicit --scene= takes precedence; otherwise honor the project's
        // declared scene (e.g. RenderQualityLab.json) before the Demo001 default.
        if (options.Config.ScenePath == kContractDefaultScene)
        {
            const auto projectScene = options.Project.ResolveSceneFile();
            if (std::filesystem::is_regular_file(projectScene))
            {
                options.Config.ScenePath =
                    std::filesystem::absolute(projectScene).lexically_normal().generic_string();
            }
        }
        AETHER_LOG_INFO("Demo001", "Loaded game project '", options.Project.Name,
            "' (v", options.Project.Version, ") from ",
            options.ProjectFile.generic_string());
    }
    return true;
}

std::filesystem::path ResolveContentRoot(
    const LaunchOptions& options, const std::filesystem::path& exeDir)
{
    std::filesystem::path contentRoot;
    if (!options.ContentOverride.empty())
    {
        contentRoot = options.ContentOverride;
    }
    else if (options.HasProject)
    {
        contentRoot = options.Project.ResolveContentPath();
        // Demo001/GameProject.json declares ContentDirectory="Content" while
        // living in <repo>/Demo001; the actual content lives in <repo>/Content.
        if (!std::filesystem::is_directory(contentRoot))
        {
            const auto parentContent =
                options.Project.RootDirectory.parent_path() / "Content";
            if (std::filesystem::is_directory(parentContent))
            {
                contentRoot = parentContent;
            }
        }
    }
    if (contentRoot.empty() || !std::filesystem::is_directory(contentRoot))
    {
        contentRoot = FindContentRoot(exeDir);
    }
    if (contentRoot.is_relative())
    {
        contentRoot = std::filesystem::current_path() / contentRoot;
    }
    return contentRoot.lexically_normal();
}

std::filesystem::path ResolveScenePath(
    const LaunchOptions& options, const std::filesystem::path& contentRoot)
{
    std::string requested = options.Config.ScenePath;
    if (requested == kContractDefaultScene)
    {
        requested = std::string(kDefaultSceneRelative);
    }
    std::filesystem::path path(requested);
    if (path.is_absolute())
    {
        return path;
    }
    const std::string generic = path.generic_string();
    if (generic.rfind("Content/", 0) == 0)
    {
        return contentRoot / generic.substr(8);
    }
    const std::filesystem::path relativeToContent = contentRoot / path;
    if (std::filesystem::is_regular_file(relativeToContent))
    {
        return relativeToContent;
    }
    // Only the implicit default scene may fall back to the project descriptor;
    // an explicit --scene= pointing to a missing file must fail loudly.
    if (requested == kDefaultSceneRelative && options.HasProject)
    {
        const auto fromProject = options.Project.ResolveSceneFile();
        if (std::filesystem::is_regular_file(fromProject))
        {
            return fromProject;
        }
    }
    return relativeToContent;
}

class Demo001Application : public Aether::Application
{
public:
    explicit Demo001Application(const LaunchOptions& options)
        : Application(
            options.HasProject
                ? Utf8ToWide(options.Project.Settings.Window.Title)
                : L"AetherEngine Demo001 - Countryside Manor",
            options.HasProject ? options.Project.Settings.Window.Width : 1280,
            options.HasProject ? options.Project.Settings.Window.Height : 720)
        , m_options(options)
        , m_config(options.Config)
        , m_contentRoot(ResolveContentRoot(options, GetExecutableDirectory()))
        , m_saves(m_contentRoot.parent_path() / "Demo001" / "Saves")
    {
    }

protected:
    bool OnInit() override
    {
        if (!Application::OnInit())
        {
            return false;
        }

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
            AETHER_LOG_INFO("Demo001", "Using relocatable shader root: ",
                shaderRoot.generic_string());
        }

        if (!m_renderer.Initialize(GetDevice(), GetRHI(), AETHER_BASIC_SHADER_PATH))
        {
            AETHER_LOG_ERROR("Demo001", "Failed to initialize renderer");
            return false;
        }
        ConfigureRenderConfig(m_options.HasProject
            ? m_options.Project.Settings.Render : Game::RenderConfig{});

        m_uploadFence = GetDevice().CreateFence();
        if (!m_uploadFence)
        {
            AETHER_LOG_ERROR("Demo001", "Failed to create upload fence");
            return false;
        }
        Renderer::EnvironmentMap::SkyParams skyParams;
        const Game::RenderConfig& initialRender = m_options.HasProject
            ? m_options.Project.Settings.Render : Game::RenderConfig{};
        skyParams.SunDirection = {
            initialRender.SunDirectionX, initialRender.SunDirectionY,
            initialRender.SunDirectionZ };
        skyParams.SkyIntensity = initialRender.SkyIntensity;
        skyParams.SunIntensity = 8.0f;
        const std::vector<uint16_t> skyPixels =
            Renderer::EnvironmentMap::CreateProceduralSky(128, skyParams);
        if (!m_environmentMap.Initialize(
                GetDevice(), *GetRHI().GetQueue(), *m_uploadFence,
                128, skyPixels.data(), skyPixels.size(), "Demo001EnvironmentMap") ||
            !m_renderer.SetEnvironmentMap(&m_environmentMap))
        {
            AETHER_LOG_ERROR("Demo001", "Failed to upload initial environment map");
            return false;
        }

        m_assets.SetRootDirectory(m_contentRoot);
        m_audio.SetContentRoot(m_contentRoot);
        Resource::RegisterDefaultImporters(m_assets);

        const std::filesystem::path scenePath = ResolveScenePath(m_options, m_contentRoot);
        std::string error;
        if (!Scene::Serialization::SceneSerializer::LoadFromFile(
                m_world, &m_assets, scenePath, error))
        {
            AETHER_LOG_ERROR("Demo001", "Failed to load scene '", scenePath.string(),
                "': ", error);
            return false;
        }

        if (!m_sceneRenderer.Initialize(
                GetDevice(), *GetRHI().GetQueue(), *m_uploadFence, m_renderer,
                m_assets, GetRHI().GetSwapChain()->GetFormat()) ||
            !m_sceneRenderer.SyncWorld(m_world))
        {
            AETHER_LOG_ERROR("Demo001", "Failed to initialize scene renderer");
            return false;
        }

        if (!m_animations.Initialize(
                GetDevice(), *GetRHI().GetQueue(), *m_uploadFence,
                m_assets, m_sceneRenderer))
        {
            AETHER_LOG_ERROR("Demo001", "Failed to initialize animation system");
            return false;
        }
        if (!m_animations.RegisterImportedScene(std::string(kCharacterAssetPath), m_world))
        {
            AETHER_LOG_WARNING("Demo001",
                "Character glTF skeleton/clips unavailable; keeping static character mesh");
        }
        if (!m_animations.SyncWorld(m_world))
        {
            AETHER_LOG_ERROR("Demo001", "Failed to synchronize animation system");
            return false;
        }
        if (!m_audio.Initialize())
        {
            AETHER_LOG_ERROR("Demo001", "Failed to initialize audio system");
            return false;
        }
        if (!m_physics.Initialize() || !m_physics.SyncWorld(m_world))
        {
            AETHER_LOG_ERROR("Demo001", "Failed to initialize physics system");
            return false;
        }
        if (m_options.HasProject)
        {
            const Game::PhysicsConfig& pc = m_options.Project.Settings.Physics;
            m_physics.SetGravity({ pc.GravityX, pc.GravityY, pc.GravityZ });
        }

        Renderer::SceneFrameData frame;
        m_sceneRenderer.BuildFrame(m_world, frame);
        if (frame.HasActiveCamera)
        {
            m_camera.Position = frame.CameraPosition;
            m_camera.LookAt(frame.CameraPosition + frame.CameraForward);
        }
        m_camera.SetAspect(
            static_cast<float>(GetRHI().GetWidth()) /
            static_cast<float>(GetRHI().GetHeight()));

        EnsureGameplayComponents();
        const Scene::TerrainComponent* terrainComponent = nullptr;
        m_world.ForEachComponent<Scene::TerrainComponent>(
            [&](Scene::EntityId, const Scene::TerrainComponent& terrain)
        {
            if (!terrainComponent && terrain.IsValid()) terrainComponent = &terrain;
        });
        m_terrainBridge = std::make_unique<SceneTerrainBridge>(terrainComponent);
        InitializeWaterSystem();
        InitializeVegetationSystem();

        Scene::CharacterComponent characterConfig;
        m_world.ForEachComponent<Scene::CharacterComponent>(
            [&](Scene::EntityId, const Scene::CharacterComponent& component)
        {
            characterConfig = component;
        });
        Math::Vector3 startFeet = m_config.SpawnFeetPosition;
        if (m_options.HasSpawnOverride)
        {
            startFeet = m_config.SpawnFeetPosition;
        }
        else if (const auto* playerTransform =
                     m_world.GetComponent<Scene::TransformComponent>(m_player))
        {
            startFeet = playerTransform->Position;
        }
        else if (frame.HasActiveCamera)
        {
            startFeet = { frame.CameraPosition.X,
                frame.CameraPosition.Y - characterConfig.EyeHeight,
                frame.CameraPosition.Z };
        }
        characterConfig.Mode = m_config.StartInCharacterMode
            ? Scene::CharacterComponent::ControlMode::Character
            : Scene::CharacterComponent::ControlMode::FreeFly;
        if (!m_character.Initialize(characterConfig, startFeet, m_terrainBridge.get()))
        {
            AETHER_LOG_ERROR("Demo001", "Failed to initialize character controller");
            return false;
        }
        m_character.SetTerrainQuery(m_terrainBridge.get());
        m_character.SetControlMode(Scene::CharacterComponent::ControlMode::Character, &m_camera);
        m_character.SetCameraDistance(characterConfig.CameraDistance);
        m_character.SetLook(m_config.SpawnYaw, -0.14f);
        m_character.Update(0.0f, Gameplay::CharacterInput{}, m_camera);
        ApplyFixedCamera();
        SyncPlayerTransform();

        InitializeCharacterAnimationRig();
        // M8-04: manor start is the scene's initial player position, captured
        // before save restoration so death reset / new game always return here.
        m_manorStartFeet = startFeet;
        InitializeTimeAndSave(startFeet);
        UpdateCharacterAnimationBridge(0.0f);

        if (!m_ui.Initialize(GetDevice(), *GetRHI().GetQueue(), GetWindow(),
                GetRHI().GetSwapChain()->GetFormat(), RHI::RHIFormat::D32_FLOAT))
        {
            AETHER_LOG_ERROR("Demo001", "Failed to initialize DemoUI");
            return false;
        }
        m_ui.BindData(&m_world, m_player, &m_interactions, &m_inventory, &m_crafting);
        m_ui.GetDataBinding().SetDeathResetCallback([this]() { ResetAfterDeath(); });
        m_ui.GetDataBinding().SetSaveCallback([this]() { SaveCurrentProgress(); });
        m_ui.GetDataBinding().SetNewGameCallback([this]() { StartNewGame(); });
        RegisterUiOverlay();

        // Contract: DayNightController::BindRHI must be called once in OnInit.
        m_dayNight.BindRHI(GetDevice(), *GetRHI().GetQueue(), *m_uploadFence);
        if (const auto* time = m_world.GetComponent<Scene::GameTimeComponent>(m_player))
        {
            m_dayNight.Apply(m_world, *time, m_renderer);
        }

        if (!m_options.ScreenshotPath.empty())
        {
            m_screenshotPath = m_options.ScreenshotPath;
            m_screenshotProbe = std::make_unique<ScreenshotProbe>(
                GetDevice(), *GetRHI().GetQueue(),
                GetRHI().GetWidth(), GetRHI().GetHeight(),
                m_dayNight.GetLastClearColor());
            if (!m_screenshotProbe || !m_screenshotProbe->IsValid())
            {
                AETHER_LOG_WARNING("Demo001",
                    "Screenshot probe unavailable; --screenshot ignored");
                m_screenshotProbe.reset();
            }
        }

        UpdateStage8Systems(0.0f);
        ApplySurvivalMovementModifiers();
        AETHER_LOG_INFO("Demo001", "AetherDemo001 started (",
            m_world.GetEntityCount(), " entities, ",
            m_sceneRenderer.GetUploadedMeshCount(), " GPU meshes, ",
            m_animations.GetControllerCount(), " animation controllers, ",
            m_physics.GetBodyCount(), " physics bodies, ",
            scenePath.generic_string(), ")");
        AETHER_LOG_INFO("Demo001",
            "Controls: WASD move, Shift sprint, Space jump, wheel camera distance, "
            "E interact, Tab/I inventory, Esc pause, V character/free-fly, F5 save, R death reset");
        return true;
    }

    void RegisterUiOverlay()
    {
        GetRHI().SetFrameOverlay([this](RHI::RHICommandList& commandList)
        {
            if (m_ui.IsInitialized())
            {
                m_ui.Render(commandList);
            }
        });
    }

    void OnUpdate(float deltaTime) override
    {
        const auto& actions = m_options.HasProject
            ? m_options.Project.Settings.Input : Game::InputActionMap{};
        if (GetInput().WasKeyPressed(VK_ESCAPE))
        {
            m_ui.TogglePause();
        }
        if (GetInput().WasKeyPressed(VK_TAB) || GetInput().WasKeyPressed('I'))
        {
            m_ui.ToggleInventory();
        }
        if (Gameplay::WasToggleCharacterModePressed(GetInput(), actions))
        {
            const Scene::CharacterComponent::ControlMode next =
                m_character.GetControlMode() == Scene::CharacterComponent::ControlMode::Character
                    ? Scene::CharacterComponent::ControlMode::FreeFly
                    : Scene::CharacterComponent::ControlMode::Character;
            m_character.SetControlMode(next, &m_camera);
        }

        const bool paused = m_ui.IsPaused();
        const bool dead = m_ui.IsDead();
        if (dead)
        {
            m_ui.GetDataBinding().SetInventoryOpen(false);
            if (GetInput().WasKeyPressed('R'))
            {
                ResetAfterDeath();
            }
        }
        else if (GetInput().WasKeyPressed(VK_F5))
        {
            m_ui.GetDataBinding().SaveProgress();
        }
        if (!paused && !dead)
        {
            if (const uint32_t interactKey = actions.KeyCode("Interact");
                interactKey != 0 && GetInput().WasKeyPressed(interactKey))
            {
                std::string feedback;
                if (m_interactions.Execute(m_world, m_player, m_inventory, m_physics,
                        &feedback) && m_animRig)
                {
                    m_animRig->TriggerInteract();
                }
                if (!feedback.empty())
                {
                    m_ui.GetDataBinding().SetNotification(std::move(feedback));
                }
            }
            m_gameTime.Update(m_world, m_player, deltaTime);

            Gameplay::StatsUpdateContext statsContext;
            statsContext.DeltaTime = deltaTime;
            statsContext.Moving = !m_ui.IsInventoryOpen() &&
                (GetInput().IsKeyDown(actions.KeyCode("MoveForward")) ||
                 GetInput().IsKeyDown(actions.KeyCode("MoveBackward")) ||
                 GetInput().IsKeyDown(actions.KeyCode("MoveLeft")) ||
                 GetInput().IsKeyDown(actions.KeyCode("MoveRight")));
            statsContext.Sprinting = statsContext.Moving &&
                GetInput().IsKeyDown(actions.KeyCode("Sprint"));
            m_stats.Update(m_world, m_player, statsContext);
            ApplySurvivalMovementModifiers();
            m_interactions.Update(m_world, m_camera, m_physics);
            m_interactions.Tick(m_world, deltaTime);

            if (m_saveEnabled && !m_ui.IsDead())
            {
                m_saveTimer += deltaTime;
                if (m_saveTimer >= kAutoSaveIntervalSeconds)
                {
                    m_saveTimer = 0.0f;
                    SaveCurrentProgress();
                }
            }
        }
        if (const auto* time = m_world.GetComponent<Scene::GameTimeComponent>(m_player))
        {
            m_dayNight.Apply(m_world, *time, m_renderer);
        }
        Application::OnUpdate(deltaTime);
    }

    void OnRender(float deltaTime) override
    {
        m_camera.SetAspect(
            static_cast<float>(GetRHI().GetWidth()) /
            static_cast<float>(GetRHI().GetHeight()));
        m_ui.NewFrame();

        const auto& actions = m_options.HasProject
            ? m_options.Project.Settings.Input : Game::InputActionMap{};
        const bool paused = m_ui.IsPaused();
        const bool uiOpen = m_ui.IsInventoryOpen();
        if (!paused && !m_ui.IsDead())
        {
            const int wheel = GetInput().GetMouseWheelDelta();
            if (!uiOpen && wheel != 0)
            {
                const float step = (wheel > 0 ? -1.0f : 1.0f) * m_config.WheelStep;
                m_character.SetCameraDistance(m_character.GetCameraDistance() + step);
            }
            Gameplay::CharacterInput characterInput = Gameplay::BuildCharacterInput(
                GetInput(), actions, m_character.GetSnapshot().Yaw, m_config.CameraLookSpeed);
            if (uiOpen)
            {
                characterInput.LookDeltaYaw = 0.0f;
                characterInput.LookDeltaPitch = 0.0f;
                characterInput.WheelDelta = 0.0f;
            }
            if (m_character.GetControlMode() ==
                Scene::CharacterComponent::ControlMode::Character)
            {
                m_character.Update(deltaTime, characterInput, m_camera);
            }
            else
            {
                if (!uiOpen)
                {
                    m_camera.ApplyInput(GetInput(), deltaTime);
                }
                m_character.SetLook(m_camera.Yaw, m_camera.Pitch);
            }
            UpdateStage8Systems(deltaTime);
        }
        ApplyFixedCamera();
        SyncPlayerTransform();
        UpdateCharacterAnimationBridge(deltaTime);

        Renderer::SceneFrameData frame;
        m_sceneRenderer.BuildFrame(m_world, frame);
        UpdateWaterSurface(deltaTime);
        UpdateVegetation(deltaTime);

        if (!m_screenshotTaken && m_screenshotProbe)
        {
            // RenderFrameToTarget calls RHIContext::EndFrame(), which invokes
            // the ImGui frame overlay. Temporarily detach the overlay so the
            // normal swap-chain EndFrame remains the only ImGui::Render() call.
            GetRHI().SetFrameOverlay(nullptr);
            // Warm up TAA / exposure / shadow history before reading back.
            for (int frameIndex = 0; frameIndex < 8; ++frameIndex)
            {
                m_renderer.RenderFrameToTarget(
                    m_screenshotProbe->Target(), m_camera, frame.Items,
                    m_dayNight.GetLastClearColor(),
                    m_dayNight.GetLastLightDirection(), m_dayNight.GetLastSunColor(),
                    m_dayNight.GetLastAmbientLight(), frame.LocalLights);
            }
            const uint64_t fenceValue = 1u;
            if (m_screenshotProbe->SavePng(m_screenshotPath, fenceValue))
            {
                AETHER_LOG_INFO("Demo001", "Saved screenshot to '",
                    m_screenshotPath.string(), "'");
            }
            else
            {
                AETHER_LOG_WARNING("Demo001", "Failed to save screenshot to '",
                    m_screenshotPath.string(), "'");
            }
            RegisterUiOverlay();
            m_screenshotTaken = true;
        }

        m_renderer.SetDirectionalLightCastsShadow(frame.PrimaryDirectionalCastsShadow);
        m_renderer.RenderFrame(
            m_camera, frame.Items, m_dayNight.GetLastClearColor(),
            m_dayNight.GetLastLightDirection(), m_dayNight.GetLastSunColor(),
            m_dayNight.GetLastAmbientLight(), frame.LocalLights);

        if (++m_perfLogCounter >= 300u)
        {
            m_perfLogCounter = 0;
            const auto s = Profiling::GlobalPerformanceStats().GetSnapshot();
            AETHER_LOG_INFO("Demo001", "[Perf] frame=", s.FrameNumber,
                " fps=", s.Fps, " cpuP95=", s.CpuP95Ms, "ms gpuP95=", s.GpuP95Ms,
                "ms draws=", s.DrawCalls, " tris=", s.Triangles,
                " gpuMem=", s.GpuMemoryBytes / (1024u * 1024u), "MiB");
        }
    }

    void OnShutdown() override
    {
        if (m_saveEnabled && m_player.IsValid() && !m_ui.IsDead())
        {
            SaveCurrentProgress();
        }
        GetRHI().SetFrameOverlay(nullptr);
        GetRHI().WaitForGPU();
        m_ui.Shutdown();
        m_vegetation.Shutdown();
        m_vegetationDensity.Clear();
        m_waterSystem.Shutdown();
        m_character.Shutdown();
        m_audio.Shutdown();
        m_animations.Shutdown();
        m_physics.Shutdown();
        // ~DayNightController clears the sky pointer from Renderer before
        // releasing its EnvironmentMap; clear it here too so Renderer::Shutdown
        // never observes a sky that is about to be destroyed.
        m_renderer.SetEnvironmentMap(nullptr);
        m_renderer.Shutdown();
        m_sceneRenderer.Shutdown();
        m_environmentMap.Shutdown();
        m_world.Clear();
        m_assets.Clear();
        AETHER_LOG_INFO("Demo001", "AetherDemo001 stopped");
        Application::OnShutdown();
    }

private:
    void ConfigureRenderConfig(const Game::RenderConfig& rc)
    {
        Renderer::CascadeShadowMapConfig cascadeConfig;
        cascadeConfig.CascadeCount = static_cast<uint32_t>(rc.CascadeCount);
        cascadeConfig.Resolution = static_cast<uint32_t>(rc.CascadeResolution);
        cascadeConfig.MaxDistance = rc.CascadeMaxDistance;
        cascadeConfig.NormalBiasTexels = 1.5f;
        cascadeConfig.DepthBiasTexels = 2.5f;
        cascadeConfig.ShadowStrength = rc.ShadowStrength;
        cascadeConfig.PCSSMaxPenumbraTexels = rc.PCSSMaxPenumbraTexels;
        m_renderer.SetCascadeShadowConfig(cascadeConfig);
        m_renderer.SetCascadeShadowsEnabled(rc.CascadeShadowsEnabled);
        m_renderer.SetShadowsEnabled(rc.ShadowsEnabled && !rc.CascadeShadowsEnabled);
        m_renderer.SetPBREnabled(rc.PBREnabled);

        Renderer::PointLightShadowMapConfig pointShadowConfig;
        pointShadowConfig.FaceResolution = 512;
        m_renderer.SetPointLightShadowConfig(pointShadowConfig);
        m_renderer.SetPointLightShadowsEnabled(rc.PointLightShadowsEnabled);

        Renderer::ContactShadowConfig contactShadowConfig;
        contactShadowConfig.MaxRayDistance = 0.65f;
        contactShadowConfig.Strength = 0.65f;
        m_renderer.SetContactShadowConfig(contactShadowConfig);
        m_renderer.SetContactShadowsEnabled(rc.ContactShadowsEnabled);

        Renderer::Stage7Config stage7;
        stage7.DeferredEnabled = rc.DeferredEnabled;
        stage7.HDREnabled = rc.HDREnabled;
        stage7.SSAOEnabled = rc.SSAOEnabled;
        stage7.SSAORadius = 0.45f;
        stage7.SSAOStrength = 0.65f;
        stage7.BloomEnabled = rc.BloomEnabled;
        stage7.BloomThreshold = rc.BloomThreshold;
        stage7.BloomIntensity = rc.BloomIntensity;
        stage7.BloomScale = 0.5f;
        stage7.ToneMappingEnabled = rc.ToneMappingEnabled;
        stage7.ToneMappingMode = static_cast<uint32_t>(rc.ToneMappingMode);
        stage7.Exposure = rc.Exposure;
        stage7.ExposureCompensation = rc.ExposureCompensation;
        stage7.ColorGradingEnabled = rc.ToneMappingEnabled;
        stage7.Contrast = rc.Contrast;
        stage7.Saturation = rc.Saturation;
        stage7.Temperature = rc.Temperature;
        stage7.Gamma = rc.Gamma;
        stage7.TAAEnabled = rc.TAAEnabled;
        stage7.TAABlend = 0.88f;
        stage7.AtmosphereEnabled = rc.AtmosphereEnabled;
        stage7.VolumetricFogEnabled = rc.VolumetricFogEnabled;
        stage7.FogDensity = rc.FogDensity;
        stage7.FogStart = rc.FogStart;
        stage7.FogInScatterScale = rc.FogInScatterScale;
        stage7.FogColor = { rc.FogColorR, rc.FogColorG, rc.FogColorB, 1.0f };
        stage7.FogHeightFalloff = rc.FogHeightFalloff;
        stage7.FogBaseHeight = rc.FogBaseHeight;
        stage7.FogAnisotropy = rc.FogAnisotropy;
        stage7.FogMaxDistance = rc.FogMaxDistance;
        stage7.RayleighScale = rc.RayleighScale;
        stage7.MieScale = rc.MieScale;
        stage7.FogStepCount = static_cast<uint32_t>(rc.FogStepCount);
        stage7.AerialPerspective = rc.AerialPerspective;
        stage7.SkyIntensity = rc.SkyIntensity;
        stage7.AmbientFillStrength = rc.AmbientFillStrength;
        stage7.HighlightWarmth = rc.HighlightWarmth;
        stage7.ShadowCoolness = rc.ShadowCoolness;
        stage7.FilmicContrast = rc.FilmicContrast;
        stage7.MotionBlurEnabled = rc.MotionBlurEnabled;
        stage7.MotionBlurStrength = rc.MotionBlurStrength;
        stage7.MotionBlurMaxVelocity = rc.MotionBlurMaxVelocity;
        stage7.DepthOfFieldEnabled = rc.DepthOfFieldEnabled;
        stage7.DOFFocusDistance = rc.DOFFocusDistance;
        stage7.DOFFocusRange = rc.DOFFocusRange;
        stage7.DOFMaxBlurRadius = rc.DOFMaxBlurRadius;
        stage7.DOFStrength = rc.DOFStrength;
        stage7.SunShaftsEnabled = rc.SunShaftsEnabled;
        stage7.SunShaftsStrength = rc.SunShaftsStrength;
        stage7.SunShaftsDensity = rc.SunShaftsDensity;
        stage7.SunShaftsDecay = rc.SunShaftsDecay;
        stage7.VolumetricShaftsEnabled = rc.VolumetricShaftsEnabled;
        stage7.VolumetricShaftsShadowStrength = rc.VolumetricShaftsShadowStrength;
        stage7.VolumetricShaftsBoost = rc.VolumetricShaftsBoost;
        stage7.RayTracingEnabled = rc.RayTracingEnabled;
        stage7.RayTracedReflection = rc.RayTracedReflection;
        stage7.RayTracedReflectionStrength = rc.RayTracedReflectionStrength;
        stage7.RayTracedShadows = rc.RayTracedShadows;
        stage7.RayTracedShadowStrength = rc.RayTracedShadowStrength;
        stage7.GlobalIlluminationEnabled = rc.GlobalIlluminationEnabled;
        stage7.GIStrength = rc.GIStrength;
        stage7.GIRayCount = rc.GIRayCount;
        stage7.GIMaxDistance = rc.GIMaxDistance;
        stage7.GpuCullingEnabled = rc.GpuCullingEnabled;
        stage7.GpuDrivenRenderingEnabled = rc.GpuDrivenRenderingEnabled;
        stage7.GpuCullingMaxDistance = rc.GpuCullingMaxDistance;
        stage7.GpuCullingScreenSizeThreshold = rc.GpuCullingScreenSizeThreshold;
        stage7.DebugViewMode = static_cast<uint32_t>(
            std::clamp(rc.DebugViewMode, 0, 10));
        stage7.BloomFallbackWhiteVeilEnabled = rc.BloomFallbackWhiteVeilEnabled;
        // M7-03: Demo001 opts into the OW-014 dynamic water pass for the creek.
        stage7.WaterEnabled = true;
        stage7.WaterLevel = m_waterSystem.GetConfig().WaterLevel;
        stage7.WaterReflectionStrength = 0.72f;
        stage7.WaterRefractionStrength = 0.85f;
        stage7.WaterFoamEnabled = true;
        stage7.WaterUnderwaterTint = true;
        stage7.WaterShallowDepth = m_waterSystem.GetConfig().ShallowDepth;
        stage7.WaterFlowEnabled = true;
        stage7.WaterTimeSeconds = m_waterTimeSeconds;
        m_renderer.SetStage7Config(stage7);
        m_dayNight.SetAmbientIntensity(rc.AmbientIntensity);
        m_dayNight.SetDirectionalLightIntensity(rc.DirectionalLightIntensity);

        Renderer::LargeScaleConfig largeScale;
        largeScale.Enabled = rc.LargeScaleOptimizationEnabled;
        largeScale.LodEnabled = rc.LargeScaleLodEnabled;
        largeScale.LodDistance0 = rc.LargeScaleLodDistance0;
        largeScale.LodDistance1 = rc.LargeScaleLodDistance1;
        largeScale.MaxDistance = rc.LargeScaleMaxDistance;
        m_renderer.SetLargeScaleConfig(largeScale);

        Renderer::MemoryOptimizationConfig memory;
        memory.Enabled = rc.MemoryOptimizationEnabled;
        memory.BudgetBytes = static_cast<uint64_t>(rc.MemoryBudgetMB) * 1024ull * 1024ull;
        memory.ExternalPressureBytes =
            static_cast<uint64_t>(rc.MemoryExternalPressureMB) * 1024ull * 1024ull;
        memory.EnableUploadBufferPool = rc.MemoryUploadBufferPool;
        m_renderer.SetMemoryOptimizationConfig(memory);
    }

    void EnsureGameplayComponents()
    {
        const auto playerEntity = m_world.FindEntityByName("PlayerCharacter");
        m_player = playerEntity.GetId();
        if (!m_world.IsAlive(m_player))
        {
            m_world.ForEachComponent<Scene::CharacterComponent>(
                [this](Scene::EntityId id, const Scene::CharacterComponent&)
            {
                if (!m_world.IsAlive(m_player)) m_player = id;
            });
        }
        if (!m_world.IsAlive(m_player))
        {
            m_player = m_world.CreateEntity("PlayerCharacter").GetId();
        }
        if (!m_world.HasComponent<Scene::InventoryComponent>(m_player))
        {
            m_world.AddComponent<Scene::InventoryComponent>(m_player);
        }
        if (!m_world.HasComponent<Scene::CharacterStatsComponent>(m_player))
        {
            m_world.AddComponent<Scene::CharacterStatsComponent>(m_player);
        }
        if (!m_world.HasComponent<Scene::GameTimeComponent>(m_player))
        {
            m_world.AddComponent<Scene::GameTimeComponent>(m_player);
        }

        // The serialized scene may not carry interaction nodes yet; attach
        // minimal demo interactions so E-key inspection / pickup is functional.
        struct InteractionSeed
        {
            const char* EntityName;
            Scene::InteractionKind Kind;
            const char* Prompt;
            const char* Payload;
            float MaxDistance;
        };
        constexpr InteractionSeed kSeeds[] = {
            { "DiningTable", Scene::InteractionKind::InspectDiningTable,
              "E: 查看餐桌", "", 4.0f },
            { "OutdoorDiningSet", Scene::InteractionKind::InspectDiningTable,
              "E: 查看庭院餐桌", "", 4.0f },
            { "Flower_0", Scene::InteractionKind::Harvest,
              "E: 采摘药草", "herb", 2.8f },
            { "Shrub_0", Scene::InteractionKind::Harvest,
              "E: 采摘浆果", "berry", 3.2f }
        };
        for (const InteractionSeed& seed : kSeeds)
        {
            const auto entity = m_world.FindEntityByName(seed.EntityName);
            if (!entity || !m_world.IsAlive(entity.GetId())) continue;
            if (m_world.HasComponent<Scene::InteractionComponent>(entity.GetId())) continue;
            Scene::InteractionComponent interaction;
            interaction.Kind = seed.Kind;
            interaction.Prompt = seed.Prompt;
            interaction.Payload = seed.Payload;
            interaction.MaxDistance = seed.MaxDistance;
            interaction.Enabled = true;
            if (interaction.Kind == Scene::InteractionKind::Harvest)
            {
                interaction.CooldownDuration = 12.0f;
            }
            m_world.AddComponent<Scene::InteractionComponent>(
                entity.GetId(), std::move(interaction));
        }
    }

    void InitializeTimeAndSave(const Math::Vector3& startFeet)
    {
        m_saveEnabled = !m_config.NoSave && !m_config.SaveSlot.empty();
        bool loadedFromSave = false;
        if (m_saveEnabled && m_saves.Exists(m_config.SaveSlot))
        {
            Gameplay::SaveGameData data;
            if (m_saves.Load(m_config.SaveSlot, data))
            {
                m_gameTime.RestoreFromSave(m_world, m_player,
                    Gameplay::SystemLocalTime{ data.Time.Year, data.Time.Month, data.Time.Day,
                        data.Time.Hour, data.Time.Minute, data.Time.Second });
                Gameplay::SaveGameSystem::ApplyToWorld(m_world, m_player, data);
                m_character.SetFeetPosition(data.HasPlayer
                    ? data.PlayerFeetPosition : startFeet);
                m_character.Update(0.0f, Gameplay::CharacterInput{}, m_camera);
                loadedFromSave = true;
            }
        }
        if (!loadedFromSave)
        {
            // Only a brand-new game reads Windows local time; --hour=N is an
            // explicit QA/demo override and never applies to save restoration.
            Gameplay::SystemLocalTime local =
                Gameplay::GameTimeSystem::ReadWindowsLocalTime();
            if (m_options.HourOverride >= 0)
            {
                local.Hour = m_options.HourOverride;
                local.Minute = 0;
                local.Second = 0;
            }
            m_gameTime.InitializeNewGame(m_world, m_player, local);
            m_inventory.SyncCarryWeight(m_world, m_player);
        }
        AETHER_LOG_INFO("Demo001", loadedFromSave
            ? "Continuing game from save slot '" : "Starting new game (save slot '",
            m_config.SaveSlot, "')");
    }

    void SaveCurrentProgress()
    {
        if (!m_saveEnabled || !m_player.IsValid()) return;
        SyncPlayerTransform();
        const Gameplay::SaveGameData data =
            Gameplay::SaveGameSystem::CaptureFromWorld(m_world, m_player);
        m_saves.Save(m_config.SaveSlot, data);
        m_saveTimer = 0.0f;
    }

    // M8-04: feeds authoritative stats into the character controller without
    // duplicating any vital-stat values in the controller or UI.
    void ApplySurvivalMovementModifiers()
    {
        const auto* stats = m_world.GetComponent<Scene::CharacterStatsComponent>(m_player);
        if (!stats) return;
        const auto* inv = m_world.GetComponent<Scene::InventoryComponent>(m_player);
        const float maxCarry = inv ? inv->MaxCarryWeight : 60.0f;
        m_character.SetMovementSpeedScale(
            Gameplay::CharacterStatsSystem::CarrySpeedFactor(stats->CarryWeight, maxCarry));
        m_character.SetSprintAllowed(
            !stats->SprintExhausted && stats->Health > 0.0f);
    }

    // M8-04: death reset returns to the manor start with full vitals and an
    // empty inventory; door / harvest / pickup states and game time are kept.
    void ResetAfterDeath()
    {
        if (!m_world.IsAlive(m_player)) return;
        Gameplay::CharacterStatsSystem::ResetForNewGame(m_world, m_player);
        m_inventory.ClearInventory(m_world, m_player);
        m_character.SetMovementSpeedScale(1.0f);
        m_character.SetSprintAllowed(true);
        m_character.SetFeetPosition(m_manorStartFeet);
        m_character.SetControlMode(
            Scene::CharacterComponent::ControlMode::Character, &m_camera);
        m_character.SetLook(m_config.SpawnYaw, -0.14f);
        m_character.Update(0.0f, Gameplay::CharacterInput{}, m_camera);
        SyncPlayerTransform();
        m_ui.GetDataBinding().SetInventoryOpen(false);
        SaveCurrentProgress();
        AETHER_LOG_INFO("Demo001",
            "M8-04 death reset: manor start, full vitals, empty inventory");
    }

    // M8-04: new game deletes the save slot and resets stats, inventory, world
    // interaction state, game clock and player position before saving fresh.
    void StartNewGame()
    {
        if (!m_world.IsAlive(m_player)) return;
        if (m_saveEnabled)
        {
            m_saves.Delete(m_config.SaveSlot);
        }
        Gameplay::CharacterStatsSystem::ResetForNewGame(m_world, m_player);
        m_inventory.ClearInventory(m_world, m_player);
        bool doorRotationChanged = false;
        m_world.ForEachComponent<Scene::InteractionComponent>(
            [&](Scene::EntityId id, Scene::InteractionComponent& interaction)
        {
            interaction.Consumed = false;
            interaction.DoorOpen = false;
            interaction.CooldownSeconds = 0.0f;
            if (interaction.Kind == Scene::InteractionKind::ToggleDoor)
            {
                if (auto* transform =
                        m_world.GetComponent<Scene::TransformComponent>(id))
                {
                    transform->Rotation.Y = 0.0f;
                    transform->RefreshLocal();
                    doorRotationChanged = true;
                }
            }
        });
        if (doorRotationChanged)
        {
            m_world.UpdateTransforms();
        }
        Gameplay::SystemLocalTime local =
            Gameplay::GameTimeSystem::ReadWindowsLocalTime();
        if (m_options.HourOverride >= 0)
        {
            local.Hour = m_options.HourOverride;
            local.Minute = 0;
            local.Second = 0;
        }
        m_gameTime.InitializeNewGame(m_world, m_player, local);
        m_character.SetMovementSpeedScale(1.0f);
        m_character.SetSprintAllowed(true);
        m_character.SetFeetPosition(m_manorStartFeet);
        m_character.SetControlMode(
            Scene::CharacterComponent::ControlMode::Character, &m_camera);
        m_character.SetLook(m_config.SpawnYaw, -0.14f);
        m_character.Update(0.0f, Gameplay::CharacterInput{}, m_camera);
        SyncPlayerTransform();
        m_ui.GetDataBinding().SetInventoryOpen(false);
        if (auto* time = m_world.GetComponent<Scene::GameTimeComponent>(m_player))
        {
            time->Paused = false;
        }
        SaveCurrentProgress();
        AETHER_LOG_INFO("Demo001", "M8-04 new game: fresh save, vitals, inventory and world state");
    }

    void ApplyFixedCamera()
    {
        if (!m_options.HasFixedCamera) return;
        m_camera.Position = {
            m_options.FixedCamera[0],
            m_options.FixedCamera[1],
            m_options.FixedCamera[2]
        };
        m_camera.Yaw = m_options.FixedCamera[3];
        m_camera.Pitch = m_options.FixedCamera[4];
    }

    void SyncPlayerTransform()
    {
        const Gameplay::CharacterSnapshot snapshot = m_character.GetSnapshot();
        if (auto* transform = m_world.GetComponent<Scene::TransformComponent>(m_player))
        {
            transform->UseCustomLocalMatrix = false;
            transform->Position = snapshot.FeetPosition;
            transform->Rotation = { 0.0f, snapshot.Yaw, 0.0f };
            transform->RefreshLocal();
        }
        if (auto* character = m_world.GetComponent<Scene::CharacterComponent>(m_player))
        {
            character->State = snapshot.State;
        }
        m_world.UpdateTransforms();
    }

    // M8-02: attach the parameter-driven locomotion state machine to the
    // player entity so AnimationSystem::Tick evaluates cross-faded poses.
    void InitializeCharacterAnimationRig()
    {
        const auto controller = m_animations.GetController(m_player);
        if (!controller || controller->GetClipCount() < 4u)
        {
            return;
        }
        std::vector<std::shared_ptr<const Animation::AnimationClip>> clips;
        clips.reserve(controller->GetClipCount());
        for (uint32_t i = 0u; i < controller->GetClipCount(); ++i)
        {
            clips.push_back(controller->GetClip(i));
        }
        const auto skeleton = m_animations.GetSkeleton(m_player);
        const auto imported = m_assets.Load<Resource::ImportedSceneData>(
            Resource::AssetType::Mesh, std::string(kCharacterAssetPath));
        AETHER_LOG_INFO("Demo001", "M8-02 source clips=", controller->GetClipCount(),
            ", imported=", imported ? imported->Animations.size() : 0u,
            ", skeleton=", skeleton ? skeleton->GetBoneCount() : 0u,
            ", root=", m_contentRoot.string());
        m_animRig = std::make_unique<CharacterAnimationRig>(
            std::move(clips), skeleton.get());
        if (!m_animRig->IsValid())
        {
            AETHER_LOG_WARNING("Demo001",
                "M8-02 character animation rig invalid; using legacy clip bridge");
            m_animRig.reset();
            return;
        }
        m_animations.SetStateMachine(m_player, m_animRig->GetStateMachine());
        if (m_animRig->GetLayerStack())
        {
            m_animations.SetLayerStack(m_player, m_animRig->GetLayerStack());
        }
        if (m_animRig->HasExtendedActions())
        {
            AETHER_LOG_INFO("Demo001",
                "M8-02 character animation rig ready: 11-state locomotion + upper-body interact layer");
        }
        else
        {
            AETHER_LOG_INFO("Demo001",
                "M8-02 character animation rig ready: Idle/Walk/Run/Jump/Fall/Land");
        }
    }

    void UpdateCharacterAnimationBridge(float deltaTime)
    {
        const Gameplay::CharacterSnapshot snapshot = m_character.GetSnapshot();
        if (m_animRig && m_animRig->IsValid())
        {
            m_animRig->Update(deltaTime, snapshot);
            return;
        }
        const auto controller = m_animations.GetController(m_player);
        if (!controller || controller->GetClipCount() < 4u)
        {
            return;
        }
        uint32_t clipIndex = 0u; // Idle
        switch (snapshot.State)
        {
        case Gameplay::MovementState::Walk: clipIndex = 1u; break;
        case Gameplay::MovementState::Run: clipIndex = 2u; break;
        case Gameplay::MovementState::Jump:
        case Gameplay::MovementState::Fall:
            clipIndex = 3u; break;
        default: break;
        }
        if (controller->GetActiveClipIndex() != clipIndex)
        {
            controller->Play(clipIndex, 0.2f);
        }
        controller->SetPlaybackSpeed(clipIndex == 2u ? 1.35f : 1.0f);
    }

    // M7-03: reuse the OW-014 WaterSystem + WaterRenderer for the manor creek.
    // The static CreekWaterSurface ribbon is hidden so the dynamic, terrain-
    // clipped Gerstner surface is the single water representation.
    void InitializeWaterSystem()
    {
        if (!m_terrainBridge || !m_terrainBridge->HasTerrain()) return;

        float waterLevel = -1.05f;
        if (const Scene::TransformComponent* creek =
                m_world.GetComponent<Scene::TransformComponent>(
                    m_world.FindEntityByName("CreekWaterSurface").GetId()))
        {
            waterLevel = creek->Position.Y;
        }

        World::WaterConfig wc;
        wc.WaterLevel = waterLevel;
        wc.CellSize = 10.0f;
        wc.CellSegments = 20u;       // 0.5 m grid along the creek banks
        wc.MaxActiveCells = 96u;
        wc.MaxCullDistance = 170.0f;
        wc.ShallowDepth = 1.15f;
        wc.FoamWidth = 0.40f;
        wc.ClampToShore = true;
        // Downstream flow follows +X with mild cross-stream ripples.
        wc.Waves.Waves[0] = { { 1.0f,  0.05f }, 0.018f, 4.8f, 1.50f, 0.25f };
        wc.Waves.Waves[1] = { { 0.97f, -0.24f }, 0.012f, 2.6f, 1.90f, 0.22f };
        wc.Waves.Waves[2] = { { 0.92f,  0.39f }, 0.008f, 1.4f, 2.30f, 0.18f };
        wc.Waves.Waves[3] = { { 1.0f,   0.00f }, 0.005f, 0.75f, 2.80f, 0.14f };
        m_waterSystem.Initialize(m_terrainBridge.get(), wc);

        // Activate only cells whose terrain dips near the water level, so the
        // 150m x 150m estate streams just the creek corridor instead of a
        // full-heightfield grid.
        const int32_t cellCount = 16; // 16 x 10 m = 160 m covers [-75, 75]
        for (int32_t cz = -8; cz < 8; ++cz)
        {
            for (int32_t cx = -8; cx < 8; ++cx)
            {
                const float ox = static_cast<float>(cx) * wc.CellSize;
                const float oz = static_cast<float>(cz) * wc.CellSize;
                bool nearWater = false;
                for (int32_t j = 0; j <= 4 && !nearWater; ++j)
                {
                    for (int32_t i = 0; i <= 4; ++i)
                    {
                        const float sx = ox + (i / 4.0f) * wc.CellSize;
                        const float sz = oz + (j / 4.0f) * wc.CellSize;
                        if (std::abs(sx) <= 75.0f && std::abs(sz) <= 75.0f &&
                            m_terrainBridge->HeightAt(sx, sz) < waterLevel + 0.35f)
                        {
                            nearWater = true;
                            break;
                        }
                    }
                }
                if (nearWater)
                {
                    const uint32_t cellId = static_cast<uint32_t>(
                        (cz + 8) * cellCount + (cx + 8));
                    m_waterSystem.ActivateCell(cellId, cx, cz);
                }
            }
        }
        m_waterTimeSeconds = 2.5f;
        AETHER_LOG_INFO("Demo001", "M7-03 dynamic creek initialized: ",
            m_waterSystem.GetCellCount(), " active cells, level=", waterLevel);
    }

    void UpdateWaterSurface(float deltaTime)
    {
        if (!m_waterSystem.IsInitialized()) return;
        if (deltaTime > 0.0f) m_waterTimeSeconds += deltaTime;
        m_waterSystem.Update(m_camera.Position, m_waterTimeSeconds);

        const World::WaterMeshData& mesh = m_waterSystem.GetMesh();
        if (!mesh.IsEmpty())
        {
            static_assert(sizeof(World::WaterVertex) ==
                          sizeof(Renderer::WaterSurfaceVertex),
                "World and Renderer water vertex layouts must match");
            Renderer::WaterSurfaceMesh gpuMesh;
            gpuMesh.Vertices.resize(mesh.Vertices.size());
            std::memcpy(gpuMesh.Vertices.data(), mesh.Vertices.data(),
                mesh.Vertices.size() * sizeof(Renderer::WaterSurfaceVertex));
            gpuMesh.Indices = mesh.Indices;
            gpuMesh.WaterLevel = mesh.WaterLevel;
            gpuMesh.TimeSeconds = mesh.TimeSeconds;
            m_renderer.GetModernPipeline().SubmitWaterMesh(gpuMesh);
        }
        m_renderer.GetModernPipeline().SetWaterTimeSeconds(m_waterTimeSeconds);
    }

    // M7-02: reuse World::VegetationSystem and the OW-012 GPU instancing
    // contract for grass, tall grass, wildflowers and creek stones.
    void InitializeVegetationSystem()
    {
        if (!m_terrainBridge || !m_terrainBridge->HasTerrain()) return;
        m_vegetationDensity.Initialize(129u, 150.0f,
            World::VegetationBiome::Grassland, 20261230u);
        // The manor heightfield spans [-75, 75]^2; align the density map with
        // world coordinates so house/road/prop clearances land in the right place.
        m_vegetationDensity.SetOrigin(-75.0f, -75.0f);
        static const std::array<std::pair<float, float>, 8> road = {{
            { 10.0f, 72.0f }, {  8.0f, 63.0f }, {  4.0f, 54.0f }, {  0.0f, 42.0f },
            { -4.0f, 32.0f }, { -1.0f, 24.0f }, {  3.0f, 16.0f }, {  0.0f,  6.0f }
        }};
        for (uint32_t iz = 0; iz < 129u; ++iz)
        {
            for (uint32_t ix = 0; ix < 129u; ++ix)
            {
                // Density map origin is (-75, -75) so x/z are world coordinates.
                const float x = -75.0f + ix * (150.0f / 128.0f);
                const float z = -75.0f + iz * (150.0f / 128.0f);
                float density = 1.0f;
                if (std::hypot(x, z + 14.0f) < 16.0f) density = 0.0f;
                if (std::hypot(x + 9.0f, z - 7.0f) < 3.0f) density = 0.0f;
                if (std::hypot(x - 11.0f, z - 10.0f) < 3.4f) density = 0.0f;
                if (std::hypot(x - 6.0f, z - 18.0f) < 1.8f) density = 0.0f;
                // M7-05: keep meadow grass out of estate detail props.
                static const std::array<std::pair<float, float>, 10> propClear = {{
                    { -11.5f,  4.5f }, { 11.5f,  4.5f }, { 14.0f, 38.5f },
                    {  -4.8f, 14.2f }, {  8.8f, 14.2f }, { -7.6f, -15.2f },
                    {  -9.8f,  2.6f }, {  4.8f, -6.0f }, { -2.8f, -6.2f },
                    {   2.8f, -6.2f }
                }};
                for (const auto& prop : propClear)
                {
                    if (std::hypot(x - prop.first, z - prop.second) < 1.6f)
                        density = 0.0f;
                }
                // M7-05 garden beds are 2.6 x 1.2 m; clear their full footprint.
                if (std::abs(z + 5.2f) < 1.15f &&
                    (std::abs(x + 8.5f) < 1.85f || std::abs(x - 8.5f) < 1.85f))
                    density = 0.0f;
                for (uint32_t s = 0; s + 1u < road.size(); ++s)
                {
                    const float ax = road[s].first, az = road[s].second;
                    const float vx = road[s + 1u].first - ax;
                    const float vz = road[s + 1u].second - az;
                    const float t = std::clamp(
                        ((x - ax) * vx + (z - az) * vz) / (vx * vx + vz * vz),
                        0.0f, 1.0f);
                    // M7-04: let meadow grass reach the irregular road shoulder
                    // without encroaching on the compacted carriageway.
                    if (std::hypot(x - (ax + vx * t), z - (az + vz * t)) < 3.2f)
                    {
                        density = 0.0f;
                        break;
                    }
                }
                m_vegetationDensity.Set(ix, iz, density);
            }
        }

        auto makeSpecies = [this](uint32_t id, const char* name,
            const char* meshPath, const char* materialPath,
            World::VegetationBiome biome, float density,
            float minH, float maxH, float scaleMin, float scaleMax,
            float windStrength, bool castShadow) -> World::VegetationSpecies
        {
            World::VegetationSpecies spec;
            spec.Id = id;
            spec.Name = name;
            spec.Biome = biome;
            spec.Density = density;
            spec.MinHeight = minH;
            spec.MaxHeight = maxH;
            spec.MaxSlopeDegrees = 32.0f;
            spec.ScaleMin = scaleMin;
            spec.ScaleMax = scaleMax;
            spec.LodNear = 26.0f;
            spec.LodFar = 72.0f;
            spec.WindStrength = windStrength;
            spec.CastShadow = castShadow;
            const auto meshId = Resource::AssetId::FromPath(
                Resource::AssetType::Mesh, meshPath);
            const auto materialId = Resource::AssetId::FromPath(
                Resource::AssetType::Material, materialPath);
            m_sceneRenderer.UploadInstancedAsset(meshId, materialId);
            spec.Geometry = m_sceneRenderer.GetUploadedMesh(meshId);
            spec.Material = m_sceneRenderer.GetMaterial(materialId);
            return spec;
        };
        std::vector<World::VegetationSpecies> species;
        species.push_back(makeSpecies(0, "GrassTuft",
            "demo001/models/grasstuft.gltf#0.0", "materials/grasstuft_0.json",
            World::VegetationBiome::Grassland, 0.96f, -0.88f, 4.0f,
            0.90f, 1.40f, 0.14f, false));
        species.push_back(makeSpecies(1, "TallGrass",
            "demo001/models/tallgrass.gltf#0.0", "materials/tallgrass_0.json",
            World::VegetationBiome::Grassland, 0.03f, -0.75f, 4.0f,
            0.70f, 1.05f, 0.22f, false));
        species.push_back(makeSpecies(2, "Wildflower",
            "demo001/models/flower_cluster.gltf#0.0",
            "materials/flower_cluster_0.json",
            World::VegetationBiome::Grassland, 0.0005f, -0.55f, 4.0f,
            0.85f, 1.20f, 0.20f, false));
        // Creek stones stay in the submerged creek bed (below waterLevel -1.05 m)
        // so dry low meadows beside the fence are never littered with boulders.
        species.push_back(makeSpecies(3, "CreekRock",
            "demo001/models/creekrock.gltf#0.0", "materials/creekrock_0.json",
            World::VegetationBiome::Wetland, 0.34f, -3.0f, -1.10f,
            0.60f, 1.15f, 0.0f, true));

        World::VegetationSystemConfig vc;
        vc.CellSize = 12.0f;
        vc.MaxCullDistance = 170.0f;
        vc.MaxDrawCalls = 16u;
        vc.WindEnabled = true;
        vc.LodCrossfadeEnabled = true;
        vc.Scatter.AttemptsPerCell = 100u;
        vc.Scatter.DensityScale = 1.0f;
        vc.Scatter.Seed = 20261230u;
        m_vegetation.Initialize(m_terrainBridge.get(), &m_vegetationDensity,
            std::move(species), vc);
        m_vegetation.SetLodRebuildDistance(2.0f);
        for (int32_t cz = -7; cz <= 6; ++cz)
        {
            for (int32_t cx = -7; cx <= 6; ++cx)
            {
                m_vegetation.ActivateCell(
                    static_cast<uint32_t>((cz + 7) * 14 + (cx + 7)), cx, cz);
            }
        }
        m_vegetationTimeSeconds = 2.5f;
        m_vegetation.Update(m_camera.Position, m_vegetationTimeSeconds);
        AETHER_LOG_INFO("Demo001", "M7-02 vegetation initialized: ",
            m_vegetation.GetStats().InstanceCount, " instances, ",
            m_vegetation.GetStats().BatchCount, " batches");
        for (const World::VegetationBatch& batch : m_vegetation.GetBatches())
        {
            AETHER_LOG_INFO("Demo001", "  vegetation batch lod=", batch.LodLevel,
                " count=", batch.Count,
                " mesh=", batch.Key.Geometry != nullptr,
                " material=", batch.Key.Material != nullptr);
        }
    }

    void UpdateVegetation(float deltaTime)
    {
        if (!m_vegetation.IsInitialized()) return;
        if (deltaTime > 0.0f) m_vegetationTimeSeconds += deltaTime;
        m_vegetation.Update(m_camera.Position, m_vegetationTimeSeconds);
        if (m_vegetation.GetBatchRevision() == m_vegetationBatchRevision)
        {
            m_renderer.GetModernPipeline().UpdateFoliageTime(m_vegetationTimeSeconds);
            return;
        }
        m_vegetationBatchRevision = m_vegetation.GetBatchRevision();

        std::vector<Renderer::InstanceSource> sources;
        m_vegetation.BuildInstanceSources(sources);
        const std::vector<Math::Vector4> wind = m_vegetation.BuildGpuWindData();
        std::vector<Renderer::InstanceBufferData> gpuData(sources.size());
        for (std::size_t i = 0; i < sources.size(); ++i)
        {
            gpuData[i].World = sources[i].Model;
            gpuData[i].NormalMatrix = sources[i].Model;
            gpuData[i].BaseColor = sources[i].BaseColor;
            gpuData[i].Bounds = sources[i].Bounds;
            gpuData[i].IndexCount = sources[i].Geometry
                ? sources[i].Geometry->GetIndexCount() : 0u;
        }
        std::vector<Renderer::ModernPipeline::FoliageBatchDesc> batches;
        for (const World::VegetationBatch& batch : m_vegetation.GetBatches())
        {
            Renderer::ModernPipeline::FoliageBatchDesc desc;
            desc.Geometry = batch.Key.Geometry;
            desc.Material = batch.Key.Material;
            desc.InstanceOffset = batch.Offset;
            desc.InstanceCount = batch.Count;
            batches.push_back(desc);
        }
        m_renderer.GetModernPipeline().SubmitInstancedFoliage(
            gpuData, wind, batches, m_vegetationTimeSeconds);
    }

    void UpdateStage8Systems(float deltaTime)
    {
        m_world.ForEachComponent<Scene::AudioListenerComponent>(
            [this](Scene::EntityId, const Scene::AudioListenerComponent& listener)
        {
            if (!listener.Active) return;
            if (auto* transform = m_world.GetComponent<Scene::TransformComponent>(
                    m_world.FindEntityByName("MainCamera").GetId()))
            {
                transform->UseCustomLocalMatrix = false;
                transform->Position = m_camera.Position;
                transform->Rotation = { m_camera.Pitch, m_camera.Yaw, 0.0f };
                transform->RefreshLocal();
            }
        });
        m_physics.Step(deltaTime, m_world);
        m_animations.Tick(deltaTime, m_world);
        m_audio.SyncWorld(m_world, m_camera.Position, m_camera.GetForwardVector());
    }

    // Declared first so it outlives every system holding a raw pointer to it.
    LaunchOptions m_options;
    Demo001Config m_config;
    std::filesystem::path m_contentRoot;
    std::unique_ptr<RHI::RHIFence> m_uploadFence;
    Renderer::Renderer m_renderer;
    Renderer::Camera m_camera;
    Renderer::EnvironmentMap m_environmentMap;
    Renderer::SceneRenderer m_sceneRenderer;
    Renderer::AnimationSystem m_animations;
    std::unique_ptr<CharacterAnimationRig> m_animRig;
    Audio::AudioSystem m_audio;
    Physics::PhysicsWorld m_physics;
    Gameplay::CharacterController m_character{ m_physics };
    std::unique_ptr<SceneTerrainBridge> m_terrainBridge;
    World::WaterSystem m_waterSystem;
    float m_waterTimeSeconds = 2.5f;
    World::VegetationDensityMap m_vegetationDensity;
        World::VegetationSystem m_vegetation;
        float m_vegetationTimeSeconds = 2.5f;
        uint32_t m_vegetationBatchRevision = 0xFFFFFFFFu;
    Resource::AssetManager m_assets;
    Scene::World m_world;
    Gameplay::InventorySystem m_inventory;
    Gameplay::CraftingSystem m_crafting;
    Gameplay::CharacterStatsSystem m_stats;
    Gameplay::InteractionSystem m_interactions;
    Gameplay::GameTimeSystem m_gameTime;
    DemoUI m_ui;
    DayNightController m_dayNight;
    Gameplay::SaveGameSystem m_saves;
    Scene::EntityId m_player = Scene::EntityId::Invalid();
    Math::Vector3 m_manorStartFeet{ 0.0f, 0.0f, 0.0f };
    float m_saveTimer = 0.0f;
    bool m_saveEnabled = true;
    std::filesystem::path m_screenshotPath;
    std::unique_ptr<ScreenshotProbe> m_screenshotProbe;
    bool m_screenshotTaken = false;
    uint32_t m_perfLogCounter = 0u;
};

} // namespace

int main(int argc, char** argv)
{
    AETHER_LOG_INFO("Demo001", "AetherEngine Demo001 v0.1.0");
    LaunchOptions options;
    std::string error;
    if (!ParseLaunchOptions(argc, argv, options, error))
    {
        AETHER_LOG_ERROR("Demo001", "Failed to parse game project: ", error);
        return 1;
    }
    Demo001Application app(options);
    return app.Run();
}
