#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

#include "Core/Application/Application.h"
#include "Core/Logging/Log.h"
#include "Renderer/Lighting/Light.h"
#include "Renderer/Material/PBRMaterial.h"
#include "Renderer/Renderer.h"
#include "Renderer/Scene/Camera.h"
#include "Renderer/Scene/Transform.h"
#include "Renderer/Texture/EnvironmentMap.h"
#include "Renderer/Texture/Texture2D.h"
#include "RHI/RHIDevice.h"
#include "Scene/World.h"

namespace
{

constexpr float kClearColor[4] = { 0.04f, 0.06f, 0.10f, 1.0f };
constexpr Aether::Math::Vector4 kLightDirection{ -0.45f, -0.55f, 0.70f, 0.0f };
constexpr Aether::Math::Vector4 kLightColor{ 0.40f, 0.40f, 0.40f, 0.0f };
constexpr Aether::Math::Vector4 kAmbientLight{ 0.04f, 0.04f, 0.04f, 0.0f };

std::vector<uint8_t> MakeRidgedNormalPixels(uint32_t size)
{
    std::vector<uint8_t> pixels(static_cast<std::size_t>(size) * size * 4);
    for (uint32_t y = 0; y < size; ++y)
    {
        for (uint32_t x = 0; x < size; ++x)
        {
            const float u = static_cast<float>(x) / size;
            const float v = static_cast<float>(y) / size;
            const float nx = 0.50f * std::sin(2.0f * Aether::Math::kPi * 8.0f * u);
            const float ny = 0.50f * std::sin(2.0f * Aether::Math::kPi * 8.0f * v);
            const float nz = std::sqrt(std::max(0.0f, 1.0f - nx * nx - ny * ny));
            const auto encode = [](float value) -> uint8_t
            {
                return static_cast<uint8_t>(std::lround((value * 0.5f + 0.5f) * 255.0f));
            };
            const std::size_t offset = (static_cast<std::size_t>(y) * size + x) * 4;
            pixels[offset] = encode(nx);
            pixels[offset + 1] = encode(ny);
            pixels[offset + 2] = encode(nz);
            pixels[offset + 3] = 255;
        }
    }
    return pixels;
}

class RuntimeApplication : public Aether::Application
{
public:
    RuntimeApplication()
        : Application(L"AetherEngine Runtime - Stage 5 Contact Shadows", 1280, 720)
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
            AETHER_LOG_ERROR("Runtime", "Failed to initialize renderer");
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

        auto uploadFence = GetDevice().CreateFence();
        Aether::Renderer::EnvironmentMap::SkyParams skyParams;
        skyParams.SunDirection = { -0.40f, 0.50f, 0.76f };
        const std::vector<uint16_t> skyPixels =
            Aether::Renderer::EnvironmentMap::CreateProceduralSky(128, skyParams);
        if (!uploadFence || !m_environmentMap.Initialize(
                GetDevice(), *GetRHI().GetQueue(), *uploadFence,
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

        const std::vector<uint8_t> normalPixels = MakeRidgedNormalPixels(64);
        if (!uploadFence || !m_normalTexture.Initialize(
                GetDevice(), *GetRHI().GetQueue(), *uploadFence,
                64, 64, normalPixels.data(), normalPixels.size(), "RuntimeNormalMap"))
        {
            AETHER_LOG_ERROR("Runtime", "Failed to upload normal map");
            return false;
        }

        Aether::Renderer::PBRMaterialDesc materialDesc{};
        materialDesc.ColorTargetFormat = GetRHI().GetSwapChain()->GetFormat();
        materialDesc.DepthStencilFormat = Aether::RHI::RHIFormat::D32_FLOAT;

        Aether::Renderer::PBRMaterialParams params;
        params.BaseColor = { 0.20f, 0.65f, 0.85f, 1.0f };
        params.Metallic = 0.0f;
        params.Roughness = 0.18f;
        materialDesc.NormalTexture = &m_normalTexture;
        if (!m_materials[0].Initialize(
                GetDevice(), m_renderer.GetShaderCompiler(),
                m_renderer.GetPBRShaderPath(), materialDesc, params))
        {
            return false;
        }
        params.Roughness = 0.85f;
        materialDesc.NormalTexture = nullptr;
        if (!m_materials[1].Initialize(
                GetDevice(), m_renderer.GetShaderCompiler(),
                m_renderer.GetPBRShaderPath(), materialDesc, params))
        {
            return false;
        }

        params.BaseColor = { 0.90f, 0.72f, 0.30f, 1.0f };
        params.Metallic = 1.0f;
        params.Roughness = 0.20f;
        materialDesc.NormalTexture = &m_normalTexture;
        if (!m_materials[2].Initialize(
                GetDevice(), m_renderer.GetShaderCompiler(),
                m_renderer.GetPBRShaderPath(), materialDesc, params))
        {
            return false;
        }
        params.Roughness = 0.85f;
        materialDesc.NormalTexture = nullptr;
        if (!m_materials[3].Initialize(
                GetDevice(), m_renderer.GetShaderCompiler(),
                m_renderer.GetPBRShaderPath(), materialDesc, params))
        {
            return false;
        }

        params.BaseColor = { 0.58f, 0.60f, 0.63f, 1.0f };
        params.Metallic = 0.0f;
        params.Roughness = 0.88f;
        materialDesc.NormalTexture = nullptr;
        if (!m_floorMaterial.Initialize(
                GetDevice(), m_renderer.GetShaderCompiler(),
                m_renderer.GetPBRShaderPath(), materialDesc, params))
        {
            return false;
        }

        m_camera.Position = { 0.0f, 0.0f, -9.0f };
        m_camera.LookAt(Aether::Math::Vector3::Zero());
        m_camera.SetAspect(
            static_cast<float>(GetRHI().GetWidth()) /
            static_cast<float>(GetRHI().GetHeight()));

        m_world.Reserve(16);
        m_world.CreateEntity("MainCamera");
        m_world.CreateEntity("Floor");
        for (uint32_t i = 0; i < 4; ++i)
        {
            m_world.CreateEntity("Sphere" + std::to_string(i));
        }
        m_world.CreateEntity("KeyLight");
        m_world.CreateEntity("PointLight");
        m_world.CreateEntity("SpotLight");

        AETHER_LOG_INFO("Runtime", "Scene world initialized with ",
            m_world.GetEntityCount(), " entities");
        AETHER_LOG_INFO("Runtime",
            "AetherRuntime started (Stage 5 PBR + point/spot lights + normal mapping + environment map + IBL + BRDF LUT + cascade shadow maps + point light shadows + contact shadows; Stage 6 World/Entity)");
        return true;
    }

    void OnRender(float deltaTime) override
    {
        m_elapsed += deltaTime;
        m_camera.SetAspect(
            static_cast<float>(GetRHI().GetWidth()) /
            static_cast<float>(GetRHI().GetHeight()));
        m_camera.ApplyInput(GetInput(), deltaTime);

        using namespace Aether::Renderer;
        const float positions[4] = { -3.8f, -1.3f, 1.3f, 3.8f };
        std::vector<RenderItem> items;
        items.reserve(5);
        RenderItem floor;
        floor.Mesh = &m_renderer.GetPlaneMesh();
        floor.PBR = &m_floorMaterial;
        floor.Model = Aether::Math::Matrix4x4::Scaling(7.5f, 7.5f, 1.0f) *
                      Aether::Math::Matrix4x4::RotationX(Aether::Math::kPi * 0.5f) *
                      Aether::Math::Matrix4x4::Translation(0.0f, -1.05f, 0.0f);
        floor.NormalMatrix = floor.Model.NormalMatrix();
        items.push_back(floor);
        for (uint32_t i = 0; i < 4; ++i)
        {
            Transform transform;
            transform.Position = { positions[i], 0.0f, 0.0f };
            transform.Rotation.Y = m_elapsed * 0.30f;
            RenderItem item;
            item.Mesh = &m_renderer.GetSphereMesh();
            item.PBR = &m_materials[i];
            item.Model = transform.GetWorldMatrix();
            item.NormalMatrix = transform.GetNormalMatrix();
            items.push_back(item);
        }

        const std::vector<Light> localLights = {
            Light::MakePoint(
                { std::cos(m_elapsed * 0.8f) * 3.2f, 1.2f, -2.8f },
                { 0.35f, 0.80f, 1.0f }, 22.0f, 12.0f),
            Light::MakeSpot(
                { 3.0f, 2.2f, -3.5f },
                { -0.45f - 0.20f * std::cos(m_elapsed * 0.5f), -0.30f, 1.0f },
                { 1.0f, 0.60f, 0.30f }, 34.0f, 14.0f, 18.0f, 42.0f)
        };
        m_renderer.RenderFrame(
            m_camera, items, kClearColor, kLightDirection, kLightColor,
            kAmbientLight, localLights);
    }

    void OnShutdown() override
    {
        m_renderer.Shutdown();
        m_floorMaterial.Shutdown();
        for (auto& material : m_materials)
        {
            material.Shutdown();
        }
        m_normalTexture.Shutdown();
        m_environmentMap.Shutdown();
        m_world.Clear();
        AETHER_LOG_INFO("Runtime", "AetherRuntime stopped");
        Application::OnShutdown();
    }

private:
    Aether::Renderer::Renderer m_renderer;
    Aether::Renderer::Camera m_camera;
    Aether::Renderer::Texture2D m_normalTexture;
    Aether::Renderer::EnvironmentMap m_environmentMap;
    std::array<Aether::Renderer::PBRMaterial, 4> m_materials;
    Aether::Renderer::PBRMaterial m_floorMaterial;
    Aether::Scene::World m_world;
    float m_elapsed = 0.0f;
};

} // namespace

int main()
{
    AETHER_LOG_INFO("Runtime", "AetherEngine v0.1.0");
    RuntimeApplication app;
    return app.Run();
}
