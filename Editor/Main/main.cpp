#include <windows.h>

#include <cmath>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include "Audio/AudioSystem.h"
#include "Core/Application/Application.h"
#include "Editor/Tools/EnvironmentEditDocument.h"
#include "Editor/Tools/EnvironmentToolset.h"
#include "Editor/Tools/Rendering/EnvironmentPreview.h"
#include "Editor/UI/EditorState.h"
#include "Editor/UI/EditorUI.h"
#include "Editor/UI/ImGuiRenderer.h"
#include "Core/Logging/Log.h"
#include "Physics/PhysicsWorld.h"
#include "Renderer/Renderer.h"
#include "RHI/RHIFence.h"
#include "Renderer/Scene/AnimationSystem.h"
#include "Renderer/Scene/Camera.h"
#include "Renderer/Scene/ManorScene.h"
#include "Renderer/Scene/SceneRenderer.h"
#include "Renderer/Texture/EnvironmentMap.h"
#include "Resource/Asset/AssetManager.h"
#include "Resource/Import/DefaultImporters.h"
#include "Scene/Component/AudioListenerComponent.h"
#include "Scene/Component/TerrainComponent.h"
#include "Scene/Component/TransformComponent.h"
#include "Scene/Serialization/SceneSerializer.h"
#include "Scene/World.h"
#include "World/Spline/RoadSystem.h"
#include "World/Terrain/TerrainHeightfield.h"
#include "World/Vegetation/VegetationSystem.h"
#include "World/Water/WaterSystem.h"

namespace
{

constexpr float kClearColor[4] = { 0.04f, 0.06f, 0.10f, 1.0f };

enum class SceneMode
{
    GltfManor,
    ProceduralManor,
    Stage6Demo
};

SceneMode ParseSceneMode(const std::string& args)
{
    if (args.find("--scene=stage6") != std::string::npos)
    {
        return SceneMode::Stage6Demo;
    }
    if (args.find("--scene=procedural") != std::string::npos)
    {
        return SceneMode::ProceduralManor;
    }
    return SceneMode::GltfManor;
}

std::filesystem::path FindProjectRoot()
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

class EditorApplication : public Aether::Application
{
public:
    explicit EditorApplication(SceneMode mode)
        : Application(
            mode == SceneMode::Stage6Demo
                ? L"AetherEngine Editor - Stage 6 Data-Driven Scene"
                : (mode == SceneMode::ProceduralManor
                    ? L"AetherEngine Editor - Procedural Manor Estate"
                    : L"AetherEngine Editor - Manor Estate (glTF 2.0 + Stage 8)"),
            1280, 720)
        , m_mode(mode)
    {
    }

protected:
    bool OnInit() override
    {
        if (!Application::OnInit())
        {
            return false;
        }
        if (!m_renderer.Initialize(GetDevice(), GetRHI(), AETHER_BASIC_SHADER_PATH))
        {
            AETHER_LOG_ERROR("Editor", "Failed to initialize renderer");
            return false;
        }
        Aether::Renderer::CascadeShadowMapConfig cascadeConfig;
        cascadeConfig.CascadeCount = 4;
        cascadeConfig.Resolution = 2048;
        cascadeConfig.MaxDistance = 96.0f;
        cascadeConfig.NormalBiasTexels = 1.5f;
        cascadeConfig.DepthBiasTexels = 2.5f;
        cascadeConfig.ShadowStrength = 0.65f;
        cascadeConfig.PCSSMaxPenumbraTexels = 3.5f;
        m_renderer.SetCascadeShadowConfig(cascadeConfig);
        // Scale-aware CSM bias and geometric-normal offsets allow directional
        // shadows on the large manor facades without self-shadowing.
        m_renderer.SetCascadeShadowsEnabled(true);
        m_renderer.SetShadowsEnabled(false);

        Aether::Renderer::PointLightShadowMapConfig pointShadowConfig;
        pointShadowConfig.FaceResolution = 512;
        m_renderer.SetPointLightShadowConfig(pointShadowConfig);
        m_renderer.SetPointLightShadowsEnabled(true);

        Aether::Renderer::ContactShadowConfig contactShadowConfig;
        contactShadowConfig.MaxRayDistance = 0.65f;
        contactShadowConfig.Strength = 0.70f;
        m_renderer.SetContactShadowConfig(contactShadowConfig);
        m_renderer.SetContactShadowsEnabled(true);

        Aether::Renderer::Stage7Config stage7Config;
        stage7Config.DeferredEnabled = true;
        stage7Config.HDREnabled = true;
        stage7Config.SSAOEnabled = true;
        stage7Config.SSAORadius = 0.45f;
        stage7Config.SSAOStrength = 0.65f;
        stage7Config.BloomEnabled = true;
        stage7Config.BloomThreshold = 0.5f;
        stage7Config.BloomIntensity = 0.25f;
        stage7Config.BloomScale = 0.5f;
        stage7Config.ToneMappingEnabled = true;
        stage7Config.ToneMappingMode = 1; // ACES filmic
        stage7Config.Exposure = 0.62f;
        stage7Config.ColorGradingEnabled = true;
        stage7Config.Contrast = 1.32f;
        stage7Config.Saturation = 1.25f;
        stage7Config.Temperature = 0.30f;
        stage7Config.Gamma = 2.2f;
        stage7Config.TAAEnabled = true;
        stage7Config.TAABlend = 0.88f;
        stage7Config.AtmosphereEnabled = true;
        stage7Config.VolumetricFogEnabled = true;
        stage7Config.FogDensity = 0.0012f;
        stage7Config.FogHeightFalloff = 0.04f;
        stage7Config.FogBaseHeight = 0.0f;
        stage7Config.FogAnisotropy = 0.78f;
        stage7Config.FogMaxDistance = 220.0f;
        stage7Config.RayleighScale = 1.0f;
        stage7Config.MieScale = 1.0f;
        stage7Config.FogStepCount = 24;
        stage7Config.AerialPerspective = 0.35f;
        stage7Config.SkyIntensity = 0.75f;
        stage7Config.HighlightWarmth = 0.65f;
        stage7Config.ShadowCoolness = 0.40f;
        stage7Config.FilmicContrast = 0.55f;
        stage7Config.MotionBlurEnabled = true;
        stage7Config.MotionBlurStrength = 0.45f;
        stage7Config.MotionBlurMaxVelocity = 0.03f;
        stage7Config.DepthOfFieldEnabled = true;
        stage7Config.DOFFocusDistance = 18.0f;
        stage7Config.DOFFocusRange = 10.0f;
        stage7Config.DOFMaxBlurRadius = 5.0f;
        stage7Config.DOFStrength = 0.55f;
        stage7Config.SunShaftsEnabled = true;
        stage7Config.SunShaftsStrength = 0.35f;
        stage7Config.SunShaftsDensity = 0.9f;
        stage7Config.SunShaftsDecay = 0.94f;
        stage7Config.VolumetricShaftsEnabled = true;
        stage7Config.VolumetricShaftsShadowStrength = 0.9f;
        stage7Config.VolumetricShaftsBoost = 1.6f;
        m_renderer.SetStage7Config(stage7Config);

        m_uploadFence = GetDevice().CreateFence();
        Aether::Renderer::EnvironmentMap::SkyParams skyParams;
        skyParams.SunDirection = { 0.5000f, 0.6634f, -0.5567f };
        skyParams.SkyIntensity = 0.58f;
        skyParams.SunIntensity = 8.0f;
        const std::vector<uint16_t> skyPixels =
            Aether::Renderer::EnvironmentMap::CreateProceduralSky(128, skyParams);
        if (!m_uploadFence || !m_environmentMap.Initialize(
                GetDevice(), *GetRHI().GetQueue(), *m_uploadFence,
                128, skyPixels.data(), skyPixels.size(), "EditorEnvironmentMap"))
        {
            AETHER_LOG_ERROR("Editor", "Failed to upload environment map");
            return false;
        }
        if (!m_renderer.SetEnvironmentMap(&m_environmentMap))
        {
            AETHER_LOG_ERROR("Editor", "Failed to generate IBL maps");
            return false;
        }

        if (m_mode == SceneMode::ProceduralManor)
        {
            if (!m_manorScene.Initialize(
                    GetDevice(), *GetRHI().GetQueue(), *m_uploadFence, m_renderer,
                    GetRHI().GetSwapChain()->GetFormat()))
            {
                AETHER_LOG_ERROR("Editor", "Failed to initialize procedural manor scene");
                return false;
            }
            Aether::Renderer::ManorFrameData frame;
            m_manorScene.BuildFrame(frame);
            m_camera.Position = frame.SuggestedCameraPosition;
            m_camera.LookAt(frame.SuggestedCameraTarget);
            m_camera.SetAspect(
                static_cast<float>(GetRHI().GetWidth()) /
                static_cast<float>(GetRHI().GetHeight()));
            AETHER_LOG_INFO("Editor",
                "AetherEditor started (Procedural Manor + Stage 7 Deferred / GBuffer / RenderGraph / HDR / ACES / SSAO / TAA)");
            AETHER_LOG_INFO("Editor", "Controls: WASD/QE move, mouse drag look, Esc/Close exit");
            return true;
        }

        const std::filesystem::path root = FindProjectRoot();
        if (root.empty())
        {
            AETHER_LOG_ERROR("Editor", "Cannot locate project Content directory");
            return false;
        }
        m_contentRoot = root / "Content";
        m_assets.SetRootDirectory(m_contentRoot);
        m_audio.SetContentRoot(m_contentRoot);
        Aether::Resource::RegisterDefaultImporters(m_assets);

        const std::filesystem::path scenePath = root / (m_mode == SceneMode::GltfManor
            ? "Content/Scenes/ManorEstate.scene.json"
            : "Content/Scenes/Stage6Demo.scene.json");
        std::string error;
        if (!Aether::Scene::Serialization::SceneSerializer::LoadFromFile(
                m_world, &m_assets, scenePath, error))
        {
            AETHER_LOG_ERROR("Editor", "Failed to load scene: ", error);
            return false;
        }

        if (!m_sceneRenderer.Initialize(
                GetDevice(), *GetRHI().GetQueue(), *m_uploadFence, m_renderer, m_assets,
                GetRHI().GetSwapChain()->GetFormat()) ||
            !m_sceneRenderer.SyncWorld(m_world))
        {
            AETHER_LOG_ERROR("Editor", "Failed to initialize scene renderer");
            return false;
        }

        if (!m_animations.Initialize(
                GetDevice(), *GetRHI().GetQueue(), *m_uploadFence, m_assets, m_sceneRenderer) ||
            !m_animations.SyncWorld(m_world))
        {
            AETHER_LOG_ERROR("Editor", "Failed to initialize animation system");
            return false;
        }
        if (!m_audio.Initialize())
        {
            AETHER_LOG_ERROR("Editor", "Failed to initialize audio system");
            return false;
        }
        if (!m_physics.Initialize() || !m_physics.SyncWorld(m_world))
        {
            AETHER_LOG_ERROR("Editor", "Failed to initialize physics system");
            return false;
        }
        AETHER_LOG_INFO("Editor", "Stage 8 systems initialized: ",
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
        UpdateStage8Systems(0.0f);

        AETHER_LOG_INFO("Editor", "Scene world initialized with ",
            m_world.GetEntityCount(), " entities, ", m_assets.GetRecordCount(),
            " asset records, ", m_sceneRenderer.GetUploadedMeshCount(), " GPU meshes, ",
            m_sceneRenderer.GetUploadedMaterialCount(), " GPU materials (",
            m_mode == SceneMode::GltfManor ? "real glTF manor" : "Stage 6 demo", ")");

        if (!InitializeEditorUI(root / "Content"))
        {
            return false;
        }
        InitializeEnvironmentTools();
        if (std::string(GetCommandLineA()).find("--stats") != std::string::npos)
        {
            m_editorState.ShowPerformance = true;
        }

        AETHER_LOG_INFO("Editor",
            "AetherEditor started (AssetManager -> glTF Import -> SceneRenderer -> Stage 7/11 Atmosphere / Volumetric Fog / DOF / Motion Blur -> Stage 9 Editor UI)");
        AETHER_LOG_INFO("Editor", "Controls: WASD/QE move, RMB drag look, LMB pick/gizmo, Esc/Close exit");
        return true;
    }

    void OnRender(float deltaTime) override
    {
        m_elapsed += deltaTime;
        m_camera.SetAspect(
            static_cast<float>(GetRHI().GetWidth()) /
            static_cast<float>(GetRHI().GetHeight()));

        bool uiCapturedMouse = false;
        if (m_ui)
        {
            m_imgui.NewFrame();
            uiCapturedMouse = m_ui->HandleViewportInput();
            // Build the UI draw lists before RenderFrame: RHIContext::EndFrame
            // composites the overlay as part of the same command list.
            m_ui->Draw(deltaTime, deltaTime > 1e-5f ? 1.0f / deltaTime : 0.0f);
        }
        const ImGuiIO* io = m_imgui.IsInitialized() ? &ImGui::GetIO() : nullptr;
        if (!uiCapturedMouse &&
            (!io || (!io->WantCaptureMouse && !io->WantCaptureKeyboard)))
        {
            m_camera.ApplyInput(GetInput(), deltaTime);
        }

        if (m_mode == SceneMode::ProceduralManor)
        {
            Aether::Renderer::ManorFrameData frame;
            m_manorScene.BuildFrame(frame);
            m_renderer.RenderFrame(
                m_camera, frame.Items, kClearColor,
                frame.LightDirection, frame.LightColor, frame.AmbientLight, frame.LocalLights);
            return;
        }

        // Editor Play/Stop toggles Stage 8 simulation; edit mode freezes it so
        // transforms and materials can be adjusted without physics fighting.
        if (m_envTools && m_editorState.Playing != m_wasPlaying)
        {
            if (m_editorState.Playing) m_envTools->EnterPlay();
            else m_envTools->ExitPlay();
            m_wasPlaying = m_editorState.Playing;
        }
        if (m_editorState.Playing)
        {
            UpdateStage8Systems(deltaTime);
        }
        Aether::Renderer::SceneFrameData frame;
        m_sceneRenderer.BuildFrame(m_world, frame);
        std::vector<Aether::Renderer::RenderItem> envItems;
        m_envPreview.AppendRenderItems(envItems);
        for (const auto& item : envItems)
        {
            if (frame.Items.size() >= Aether::Renderer::Renderer::kMaxRenderItems) break;
            frame.Items.push_back(item);
        }
        m_renderer.RenderFrame(
            m_camera, frame.Items, kClearColor,
            frame.LightDirection, frame.LightColor, frame.AmbientLight, frame.LocalLights);
    }

    void UpdateStage8Systems(float deltaTime)
    {
        m_world.ForEachComponent<Aether::Scene::AudioListenerComponent>(
            [this](Aether::Scene::EntityId id, const Aether::Scene::AudioListenerComponent& listener)
        {
            if (!listener.Active) return;
            auto* transform = m_world.GetComponent<Aether::Scene::TransformComponent>(id);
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

    void OnShutdown() override
    {
        m_envTools.reset();
        m_ui.reset();
        GetRHI().SetFrameOverlay(nullptr);
        // ImGui owns a shader-visible SRV heap and font texture; wait for the
        // last frame overlay to finish before releasing them (Release builds
        // otherwise reported DXGI_ERROR_DEVICE_HUNG during rapid shutdown).
        GetRHI().WaitForGPU();
        m_imgui.Shutdown();
        Aether::Log::ClearSinks();
        m_audio.Shutdown();
        m_animations.Shutdown();
        m_physics.Shutdown();
        // Renderer::Shutdown waits for the GPU before scene materials release
        // their constant buffers (critical after a swapchain resize).
        m_renderer.Shutdown();
        m_envPreview.Shutdown();
        m_water.Shutdown();
        m_roads.Shutdown();
        m_vegetation.Shutdown();
        m_terrainBridge.reset();
        m_manorScene.Shutdown();
        m_sceneRenderer.Shutdown();
        m_environmentMap.Shutdown();
        AETHER_LOG_INFO("Editor", "Shutdown step 2: scene world and assets");
        m_world.Clear();
        m_assets.Clear();
        AETHER_LOG_INFO("Editor", "Shutdown complete");
        AETHER_LOG_INFO("Editor", "AetherEditor stopped");
        Application::OnShutdown();
    }

private:
    bool InitializeEditorUI(const std::filesystem::path& contentRoot)
    {
        m_editorState.ScenePath = m_contentRoot.empty()
            ? "" : (m_contentRoot / (m_mode == SceneMode::Stage6Demo
                ? "Scenes/Stage6Demo.scene.json"
                : "Scenes/ManorEstate.scene.json")).generic_string();
        if (!m_imgui.Initialize(
                GetDevice(), *GetRHI().GetQueue(), GetWindow(),
                GetRHI().GetSwapChain()->GetFormat(), Aether::RHI::RHIFormat::D32_FLOAT))
        {
            AETHER_LOG_ERROR("Editor", "Failed to initialize ImGui renderer");
            return false;
        }

        Aether::Log::AddSink(
            [this](Aether::LogLevel level, std::string_view category, std::string_view message)
        {
            m_editorState.PushLog(level, category, message);
        });

        GetRHI().SetFrameOverlay([this](Aether::RHI::RHICommandList& commandList)
        {
            if (m_imgui.IsInitialized())
            {
                m_imgui.Render(commandList);
            }
        });

        Aether::Editor::EditorUI::Callbacks callbacks;
        callbacks.LoadScene = [this](const std::filesystem::path& path)
        {
            return LoadSceneFile(path);
        };
        callbacks.SaveScene = [this](const std::filesystem::path& path)
        {
            return SaveSceneFile(path);
        };
        callbacks.RebuildSystems = [this]() { RebuildSystems(); };
        callbacks.GetBounds = [this](
            Aether::Resource::AssetId id,
            Aether::Math::Vector3& outMin,
            Aether::Math::Vector3& outMax) -> bool
        {
            const auto* mesh = m_sceneRenderer.GetMesh(id);
            if (!mesh || !mesh->IsInitialized()) return false;
            outMin = mesh->GetLocalMin();
            outMax = mesh->GetLocalMax();
            return true;
        };
        callbacks.OwnerWindowHandle = static_cast<void*>(GetWindow().GetHandle());

        m_ui = std::make_unique<Aether::Editor::EditorUI>(
            m_editorState, m_world, m_assets, m_sceneRenderer, m_camera,
            GetInput(), contentRoot, callbacks);
        return true;
    }

    static std::filesystem::path EnvironmentScenePath(const std::filesystem::path& scenePath)
    {
        return std::filesystem::path(scenePath).replace_extension(".env.json");
    }

    void InitializeEnvironmentTools()
    {
        m_envDocument.ResetToDefaults();
        const auto envPath = EnvironmentScenePath(m_editorState.ScenePath);
        if (!envPath.empty() && std::filesystem::exists(envPath))
        {
            std::string error;
            if (!m_envDocument.LoadFromFile(envPath, error))
            {
                AETHER_LOG_ERROR("Editor", "Failed to load environment edits: ", error);
            }
        }
        m_envTools = std::make_unique<Aether::Editor::EnvironmentToolset>(
            m_envDocument, m_ui->GetCommandStack());
        m_envTools->SetWorld(&m_world);
        m_envTools->SetRefreshCallback([this]() { RebuildEnvironmentSystems(); });
        m_ui->SetEnvironmentToolset(m_envTools.get());
        m_envPreview.Initialize(GetDevice(), *GetRHI().GetQueue(), *m_uploadFence);
        RebuildSystems();
    }

    void RebuildEnvironmentSystems()
    {
        m_envPreview.Shutdown();
        m_water.Shutdown();
        m_roads.Shutdown();
        m_vegetation.Shutdown();
        m_terrainBridge.reset();
        if (m_envDocument.TouchedCells.empty()) return;

        m_envDocument.ApplyToWorld(m_world);
        const auto terrainEntity = m_world.FindEntityByName(
            Aether::Editor::EnvironmentEditDocument::kTerrainEntityName);
        if (!terrainEntity.IsValid()) return;
        const auto* terrainComp =
            m_world.GetComponent<Aether::Scene::TerrainComponent>(terrainEntity.GetId());
        if (!terrainComp || !terrainComp->IsValid()) return;
        m_terrainBridge = std::make_unique<Aether::World::TerrainHeightfield>(*terrainComp);

        m_vegetation.Initialize(m_terrainBridge.get(), &m_envDocument.DensityMap, {}, {});
        m_roads.Initialize(m_terrainBridge.get(), {});
        Aether::World::WaterConfig waterCfg;
        waterCfg.WaterLevel = m_envDocument.Config.WaterLevel;
        m_water.Initialize(m_terrainBridge.get(), waterCfg);

        for (const auto& road : m_envDocument.Roads)
        {
            if (road.ControlPoints.size() < 2u) continue;
            m_roads.AddRoad(road.RoadId,
                m_envDocument.ExpandRoadControlPoints(road), road.Closed);
        }
        for (const auto& cell : m_envDocument.TouchedCells)
        {
            const uint32_t cellId = static_cast<uint32_t>(cell.X + 512) * 4096u +
                static_cast<uint32_t>(cell.Z + 512);
            m_roads.ActivateCell(cellId, cell.X, cell.Z);
            m_vegetation.ActivateCell(cellId, cell.X, cell.Z);
            m_water.ActivateCell(cellId, cell.X, cell.Z);
        }
        m_vegetation.Update(m_camera.Position, m_elapsed);
        m_roads.Update(m_camera.Position);
        m_water.Update(m_camera.Position, m_elapsed);
        m_envPreview.Rebuild(m_envDocument, &m_vegetation, &m_roads, &m_water);
    }

    bool LoadSceneFile(const std::filesystem::path& path)
    {
        std::string error;
        m_envPreview.Shutdown();
        m_water.Shutdown();
        m_roads.Shutdown();
        m_vegetation.Shutdown();
        m_terrainBridge.reset();
        m_world.Clear();
        if (!Aether::Scene::Serialization::SceneSerializer::LoadFromFile(
                m_world, &m_assets, path, error))
        {
            AETHER_LOG_ERROR("EditorUI", "Failed to load scene '", path.string(), "': ", error);
            return false;
        }
        m_envDocument.ResetToDefaults();
        const auto envPath = EnvironmentScenePath(path);
        if (std::filesystem::exists(envPath))
        {
            std::string envError;
            if (!m_envDocument.LoadFromFile(envPath, envError))
            {
                AETHER_LOG_ERROR("EditorUI", "Failed to load environment edits '",
                    envPath.string(), "': ", envError);
            }
        }
        if (m_envTools) m_envTools->GetCommandStack().Clear();
        RebuildSystems();
        m_editorState.ScenePath = path.generic_string();
        m_editorState.Selected = Aether::Scene::EntityId::Invalid();
        m_wasPlaying = false;
        AETHER_LOG_INFO("EditorUI", "Scene loaded: ", path.generic_string(),
            " (", m_world.GetEntityCount(), " entities, ",
            m_envDocument.TouchedCells.size(), " edited cells)");
        return true;
    }

    bool SaveSceneFile(const std::filesystem::path& path)
    {
        std::string error;
        if (!Aether::Scene::Serialization::SceneSerializer::SaveToFile(
                m_world, &m_assets, "AetherEditorScene", path, error))
        {
            AETHER_LOG_ERROR("EditorUI", "Failed to save scene '", path.string(), "': ", error);
            return false;
        }
        if (!m_envDocument.TouchedCells.empty() || !m_envDocument.Roads.empty() ||
            !m_envDocument.Waters.empty() || !m_envDocument.Actors.empty())
        {
            std::string envError;
            if (!m_envDocument.SaveToFile(EnvironmentScenePath(path), envError))
            {
                AETHER_LOG_ERROR("EditorUI", "Failed to save environment edits: ", envError);
                return false;
            }
        }
        m_editorState.ScenePath = path.generic_string();
        AETHER_LOG_INFO("EditorUI", "Scene saved to ", path.generic_string());
        return true;
    }

    void RebuildSystems()
    {
        m_sceneRenderer.SyncWorld(m_world);
        m_animations.SyncWorld(m_world);
        m_physics.SyncWorld(m_world);
        m_audio.SyncWorld(m_world, m_camera.Position, m_camera.GetForwardVector());
        if (m_envTools) RebuildEnvironmentSystems();
    }

    // Owned for the whole application lifetime: AnimationSystem keeps a raw
    // pointer for per-frame skinned vertex uploads.
    std::unique_ptr<Aether::RHI::RHIFence> m_uploadFence;
    SceneMode m_mode = SceneMode::GltfManor;
    Aether::Renderer::Renderer m_renderer;
    Aether::Renderer::Camera m_camera;
    Aether::Renderer::EnvironmentMap m_environmentMap;
    Aether::Renderer::ManorScene m_manorScene;
    Aether::Renderer::SceneRenderer m_sceneRenderer;
    Aether::Renderer::AnimationSystem m_animations;
    Aether::Audio::AudioSystem m_audio;
    Aether::Physics::PhysicsWorld m_physics;
    Aether::Resource::AssetManager m_assets;
    Aether::Scene::World m_world;
    std::filesystem::path m_contentRoot;
    Aether::Editor::EditorState m_editorState;
    Aether::Editor::ImGuiRenderer m_imgui;
    std::unique_ptr<Aether::Editor::EditorUI> m_ui;
    Aether::Editor::EnvironmentEditDocument m_envDocument;
    std::unique_ptr<Aether::Editor::EnvironmentToolset> m_envTools;
    Aether::Editor::EnvironmentPreview m_envPreview;
    std::unique_ptr<Aether::World::TerrainHeightfield> m_terrainBridge;
    Aether::World::VegetationSystem m_vegetation;
    Aether::World::RoadSystem m_roads;
    Aether::World::WaterSystem m_water;
    bool m_wasPlaying = false;
    float m_elapsed = 0.0f;
};

} // namespace

int main()
{
    AETHER_LOG_INFO("Editor", "AetherEngine v0.1.0");
    const std::string args = GetCommandLineA();
    EditorApplication app(ParseSceneMode(args));
    return app.Run();
}
