#include "Core/Application/Application.h"
#include "Core/Logging/Log.h"

namespace
{

class EditorApplication : public Aether::Application
{
public:
    EditorApplication()
        : Application(L"AetherEngine Editor - Stage 2", 1280, 720)
    {
    }

protected:
    bool OnInit() override
    {
        AETHER_LOG_INFO("Editor", "AetherEditor started (Stage 2: DX12 clear screen)");
        return Application::OnInit();
    }

    void OnShutdown() override
    {
        AETHER_LOG_INFO("Editor", "AetherEditor stopped");
        Application::OnShutdown();
    }
};

} // namespace

int main()
{
    AETHER_LOG_INFO("Editor", "AetherEngine v0.1.0");
    EditorApplication app;
    return app.Run();
}
