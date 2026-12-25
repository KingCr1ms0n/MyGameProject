#include "Core/Application/Application.h"
#include "Core/Logging/Log.h"
#include "Renderer/Renderer.h"
#include "Renderer/Scene/Camera.h"
#include "Renderer/Scene/Transform.h"
#include "RHI/RHIDevice.h"

namespace
{

constexpr float kClearColor[4] = { 0.04f, 0.06f, 0.10f, 1.0f };

Aether::Renderer::RenderItem MakeItem(
    const Aether::Renderer::Mesh& mesh,
    const Aether::Renderer::Transform& transform,
    const Aether::Math::Vector4& color)
{
    Aether::Renderer::RenderItem item;
    item.Mesh = &mesh;
    item.Model = transform.GetWorldMatrix();
    item.NormalMatrix = transform.GetNormalMatrix();
    item.BaseColor = color;
    return item;
}

class RuntimeApplication : public Aether::Application
{
public:
    RuntimeApplication()
        : Application(L"AetherEngine Runtime - Stage 4", 1280, 720)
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
            AETHER_LOG_ERROR("Runtime", "Failed to initialize Stage 4 renderer");
            return false;
        }

        m_camera.Position = { 0.0f, 0.0f, -6.5f };
        m_camera.LookAt(Aether::Math::Vector3::Zero());
        m_camera.SetAspect(
            static_cast<float>(GetRHI().GetWidth()) /
            static_cast<float>(GetRHI().GetHeight()));

        AETHER_LOG_INFO("Runtime", "AetherRuntime started (Stage 4: basic 3D renderer)");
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
        Transform cubeA;
        cubeA.Position = { -1.5f, 0.0f, 0.0f };
        cubeA.Rotation.Y = m_elapsed * 0.8f;

        Transform cubeB;
        cubeB.Position = { 1.5f, 0.0f, 0.0f };
        cubeB.Rotation.X = m_elapsed * 0.5f;
        cubeB.Scale = { 0.7f, 1.3f, 0.7f };

        Transform triangle;
        triangle.Position = { 0.0f, 1.7f, -0.5f };

        const std::vector<RenderItem> items = {
            MakeItem(m_renderer.GetCubeMesh(), cubeA, { 0.85f, 0.25f, 0.35f, 1.0f }),
            MakeItem(m_renderer.GetCubeMesh(), cubeB, { 0.25f, 0.55f, 0.95f, 1.0f }),
            MakeItem(m_renderer.GetTriangleMesh(), triangle, { 0.95f, 0.85f, 0.25f, 1.0f })
        };
        m_renderer.RenderFrame(m_camera, items, kClearColor);
    }

    void OnShutdown() override
    {
        m_renderer.Shutdown();
        AETHER_LOG_INFO("Runtime", "AetherRuntime stopped");
        Application::OnShutdown();
    }

private:
    Aether::Renderer::Renderer m_renderer;
    Aether::Renderer::Camera m_camera;
    float m_elapsed = 0.0f;
};

} // namespace

int main()
{
    AETHER_LOG_INFO("Runtime", "AetherEngine v0.1.0");
    RuntimeApplication app;
    return app.Run();
}
