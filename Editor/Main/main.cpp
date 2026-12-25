#include "Core/Application/Application.h"
#include "Core/Logging/Log.h"
#include "Renderer/Renderer.h"
#include "Renderer/Scene/Camera.h"
#include "Renderer/Scene/Transform.h"
#include "RHI/RHIDevice.h"

namespace
{

constexpr float kClearColor[4] = { 0.05f, 0.07f, 0.11f, 1.0f };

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

class EditorApplication : public Aether::Application
{
public:
    EditorApplication()
        : Application(L"AetherEngine Editor - Stage 4", 1280, 720)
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
            AETHER_LOG_ERROR("Editor", "Failed to initialize Stage 4 renderer");
            return false;
        }

        m_camera.Position = { 0.0f, 0.0f, -6.0f };
        m_camera.LookAt(Aether::Math::Vector3::Zero());
        m_camera.SetAspect(
            static_cast<float>(GetRHI().GetWidth()) /
            static_cast<float>(GetRHI().GetHeight()));

        AETHER_LOG_INFO("Editor",
            "AetherEditor started (Stage 4: triangle, cube, depth, camera, transform, material)");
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

        using namespace Aether::Renderer;
        Transform centerCube;
        centerCube.Rotation.Y = m_elapsed * 0.7f;
        centerCube.Rotation.X = m_elapsed * 0.3f;

        Transform leftCube;
        leftCube.Position = { -2.2f, 0.0f, 0.5f };
        leftCube.Scale = { 0.8f, 1.2f, 0.8f };
        leftCube.Rotation.Y = -m_elapsed * 0.4f;

        Transform rightCube;
        rightCube.Position = { 2.2f, 0.0f, 0.5f };
        rightCube.Rotation.Z = m_elapsed * 0.5f;

        Transform triangle;
        triangle.Position = { 0.0f, -1.8f, -0.5f };
        triangle.Scale = { 1.2f, 1.2f, 1.2f };

        const std::vector<RenderItem> items = {
            MakeItem(m_renderer.GetCubeMesh(), centerCube, { 1.0f, 0.40f, 0.15f, 1.0f }),
            MakeItem(m_renderer.GetCubeMesh(), leftCube, { 0.20f, 0.65f, 1.0f, 1.0f }),
            MakeItem(m_renderer.GetCubeMesh(), rightCube, { 0.35f, 0.85f, 0.45f, 1.0f }),
            MakeItem(m_renderer.GetTriangleMesh(), triangle, { 0.95f, 0.85f, 0.30f, 1.0f })
        };
        m_renderer.RenderFrame(m_camera, items, kClearColor);
    }

    void OnShutdown() override
    {
        m_renderer.Shutdown();
        AETHER_LOG_INFO("Editor", "AetherEditor stopped");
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
    AETHER_LOG_INFO("Editor", "AetherEngine v0.1.0");
    EditorApplication app;
    return app.Run();
}
