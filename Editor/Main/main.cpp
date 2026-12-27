#include <cmath>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include "Core/Application/Application.h"
#include "Core/Logging/Log.h"
#include "Renderer/Renderer.h"
#include "Renderer/Scene/Camera.h"
#include "Renderer/Scene/SceneRenderer.h"
#include "Renderer/Texture/EnvironmentMap.h"
#include "Resource/Asset/AssetManager.h"
#include "Resource/Import/DefaultImporters.h"
#include "Scene/Serialization/SceneSerializer.h"
#include "Scene/World.h"

namespace
{

constexpr float kClearColor[4] = { 0.04f, 0.06f, 0.10f, 1.0f };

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
        if (std::filesystem::exists(candidate / "Content/Scenes/Stage6Demo.scene.json"))
        {
            return candidate;
        }
    }
    return {};
}

class EditorApplication : public Aether::Application
{
public:
    EditorApplication()
        : Application(L"AetherEngine Editor - Stage 7 Modern Rendering", 1280, 720)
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
        cascadeConfig.CascadeCount = 3;
        cascadeConfig.Resolution = 1024;
        cascadeConfig.MaxDistance = 24.0f;
        m_renderer.SetCascadeShadowConfig(cascadeConfig);
        m_renderer.SetCascadeShadowsEnabled(true);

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
        stage7Config.SSAORadius = 0.6f;
        stage7Config.SSAOStrength = 0.8f;
        stage7Config.BloomEnabled = true;
        stage7Config.BloomThreshold = 0.5f;
        stage7Config.BloomIntensity = 0.35f;
        stage7Config.BloomScale = 0.5f;
        stage7Config.ToneMappingEnabled = true;
        stage7Config.ToneMappingMode = 1; // ACES filmic
        stage7Config.Exposure = 1.0f;
        stage7Config.ColorGradingEnabled = true;
        stage7Config.Contrast = 1.02f;
        stage7Config.Saturation = 1.05f;
        stage7Config.TAAEnabled = true;
        stage7Config.TAABlend = 0.88f;
        m_renderer.SetStage7Config(stage7Config);

        auto uploadFence = GetDevice().CreateFence();
        Aether::Renderer::EnvironmentMap::SkyParams skyParams;
        skyParams.SunDirection = { 0.35f, 0.45f, 0.82f };
        const std::vector<uint16_t> skyPixels =
            Aether::Renderer::EnvironmentMap::CreateProceduralSky(128, skyParams);
        if (!uploadFence || !m_environmentMap.Initialize(
                GetDevice(), *GetRHI().GetQueue(), *uploadFence,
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

        const std::filesystem::path root = FindProjectRoot();
        if (root.empty())
        {
            AETHER_LOG_ERROR("Editor", "Cannot locate project Content directory");
            return false;
        }
        m_assets.SetRootDirectory(root / "Content");
        Aether::Resource::RegisterDefaultImporters(m_assets);

        const std::filesystem::path scenePath = root / "Content/Scenes/Stage6Demo.scene.json";
        std::string error;
        if (!Aether::Scene::Serialization::SceneSerializer::LoadFromFile(
                m_world, &m_assets, scenePath, error))
        {
            AETHER_LOG_ERROR("Editor", "Failed to load scene: ", error);
            return false;
        }

        if (!m_sceneRenderer.Initialize(
                GetDevice(), *GetRHI().GetQueue(), *uploadFence, m_renderer, m_assets,
                GetRHI().GetSwapChain()->GetFormat()) ||
            !m_sceneRenderer.SyncWorld(m_world))
        {
            AETHER_LOG_ERROR("Editor", "Failed to initialize scene renderer");
            return false;
        }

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

        AETHER_LOG_INFO("Editor", "Scene world initialized with ",
            m_world.GetEntityCount(), " entities (Stage 6 data-driven scene)");
        AETHER_LOG_INFO("Editor",
            "AetherEditor started (Stage 7 Deferred + GBuffer + RenderGraph + HDR + Bloom + ACES + SSAO + TAA; Stage 6 scene/asset pipeline)");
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

        Aether::Renderer::SceneFrameData frame;
        m_sceneRenderer.BuildFrame(m_world, frame);
        m_renderer.RenderFrame(
            m_camera, frame.Items, kClearColor,
            frame.LightDirection, frame.LightColor, frame.AmbientLight, frame.LocalLights);
    }

    void OnShutdown() override
    {
        // Renderer::Shutdown waits for the GPU before scene materials release
        // their constant buffers (critical after a swapchain resize).
        m_renderer.Shutdown();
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
    Aether::Renderer::Renderer m_renderer;
    Aether::Renderer::Camera m_camera;
    Aether::Renderer::EnvironmentMap m_environmentMap;
    Aether::Renderer::SceneRenderer m_sceneRenderer;
    Aether::Resource::AssetManager m_assets;
    Aether::Scene::World m_world;
    float m_elapsed = 0.0f;
};

} // namespace

int main()
{
    AETHER_LOG_INFO("Editor", "AetherEngine v0.1.0");
    EditorApplication app;
    return app.Run();
}
