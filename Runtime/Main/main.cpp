#include <array>

#include "Core/Application/Application.h"
#include "Core/Logging/Log.h"
#include "Renderer/Material/PBRMaterial.h"
#include "Renderer/Renderer.h"
#include "Renderer/Scene/Camera.h"
#include "Renderer/Scene/Transform.h"
#include "RHI/RHIDevice.h"

namespace
{

constexpr float kClearColor[4] = { 0.04f, 0.06f, 0.10f, 1.0f };
constexpr Aether::Math::Vector4 kLightDirection{ -0.45f, -0.55f, 0.70f, 0.0f };
constexpr Aether::Math::Vector4 kLightColor{ 1.0f, 1.0f, 1.0f, 0.0f };
constexpr Aether::Math::Vector4 kAmbientLight{ 0.06f, 0.06f, 0.06f, 0.0f };

class RuntimeApplication : public Aether::Application
{
public:
    RuntimeApplication()
        : Application(L"AetherEngine Runtime - Stage 5 PBR", 1280, 720)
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

        Aether::Renderer::PBRMaterialDesc materialDesc{};
        materialDesc.ColorTargetFormat = GetRHI().GetSwapChain()->GetFormat();
        materialDesc.DepthStencilFormat = Aether::RHI::RHIFormat::D32_FLOAT;

        Aether::Renderer::PBRMaterialParams params;
        params.BaseColor = { 0.20f, 0.65f, 0.85f, 1.0f };
        params.Metallic = 0.0f;
        params.Roughness = 0.18f;
        if (!m_materials[0].Initialize(
                GetDevice(), m_renderer.GetShaderCompiler(),
                m_renderer.GetPBRShaderPath(), materialDesc, params))
        {
            return false;
        }
        params.Roughness = 0.85f;
        if (!m_materials[1].Initialize(
                GetDevice(), m_renderer.GetShaderCompiler(),
                m_renderer.GetPBRShaderPath(), materialDesc, params))
        {
            return false;
        }

        params.BaseColor = { 0.90f, 0.72f, 0.30f, 1.0f };
        params.Metallic = 1.0f;
        params.Roughness = 0.20f;
        if (!m_materials[2].Initialize(
                GetDevice(), m_renderer.GetShaderCompiler(),
                m_renderer.GetPBRShaderPath(), materialDesc, params))
        {
            return false;
        }
        params.Roughness = 0.85f;
        if (!m_materials[3].Initialize(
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

        AETHER_LOG_INFO("Runtime", "AetherRuntime started (Stage 5 PBR showcase)");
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
        items.reserve(4);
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
        m_renderer.RenderFrame(
            m_camera, items, kClearColor, kLightDirection, kLightColor, kAmbientLight);
    }

    void OnShutdown() override
    {
        m_renderer.Shutdown();
        for (auto& material : m_materials)
        {
            material.Shutdown();
        }
        AETHER_LOG_INFO("Runtime", "AetherRuntime stopped");
        Application::OnShutdown();
    }

private:
    Aether::Renderer::Renderer m_renderer;
    Aether::Renderer::Camera m_camera;
    std::array<Aether::Renderer::PBRMaterial, 4> m_materials;
    float m_elapsed = 0.0f;
};

} // namespace

int main()
{
    AETHER_LOG_INFO("Runtime", "AetherEngine v0.1.0");
    RuntimeApplication app;
    return app.Run();
}
