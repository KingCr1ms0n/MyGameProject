#include <windows.h>

#include <cmath>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include "Audio/AudioSystem.h"
#include "Core/Application/Application.h"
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
#include "Scene/Component/TransformComponent.h"
#include "Scene/Serialization/SceneSerializer.h"
#include "Scene/World.h"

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
        cascadeConfig.MaxDistance = 48.0f;
        cascadeConfig.NormalBiasTexels = 1.5f;
        cascadeConfig.DepthBiasTexels = 2.5f;
        cascadeConfig.ShadowStrength = 0.65f;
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
        stage7Config.Exposure = 0.88f;
        stage7Config.ColorGradingEnabled = true;
        stage7Config.Contrast = 1.18f;
        stage7Config.Saturation = 1.18f;
        stage7Config.Temperature = 0.12f;
        stage7Config.Gamma = 2.2f;
        stage7Config.TAAEnabled = true;
        stage7Config.TAABlend = 0.88f;
        m_renderer.SetStage7Config(stage7Config);

        m_uploadFence = GetDevice().CreateFence();
        Aether::Renderer::EnvironmentMap::SkyParams skyParams;
        skyParams.SunDirection = { 0.759f, 0.375f, -0.532f };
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
        m_assets.SetRootDirectory(root / "Content");
        m_audio.SetContentRoot(root / "Content");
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
        AETHER_LOG_INFO("Editor",
            "AetherEditor started (AssetManager -> glTF Import -> SceneRenderer -> Stage 7 Modern Rendering)");
        AETHER_LOG_INFO("Editor", "Controls: WASD/QE move, mouse drag look, Esc/Close exit");
        return true;
    }

    void OnRender(float deltaTime) override
    {
        m_elapsed += deltaTime;
        m_camera.SetAspect(
            static_cast<float>(GetRHI().GetWidth()) /
            static_cast<float>(GetRHI().GetHeight()));
        m_camera.ApplyInput(GetInput(), deltaTime);

        if (m_mode == SceneMode::ProceduralManor)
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
        m_audio.Shutdown();
        m_animations.Shutdown();
        m_physics.Shutdown();
        // Renderer::Shutdown waits for the GPU before scene materials release
        // their constant buffers (critical after a swapchain resize).
        m_renderer.Shutdown();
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
