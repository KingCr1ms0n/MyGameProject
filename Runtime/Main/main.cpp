#include "Core/Application/Application.h"
#include "Core/Logging/Log.h"

namespace
{

class RuntimeApplication : public Aether::Application
{
public:
    RuntimeApplication()
        : Application(L"AetherEngine Runtime - Stage 2", 1280, 720)
    {
    }

protected:
    bool OnInit() override
    {
        AETHER_LOG_INFO("Runtime", "AetherRuntime started (Stage 2: DX12 clear screen)");
        return Application::OnInit();
    }

    void OnShutdown() override
    {
        AETHER_LOG_INFO("Runtime", "AetherRuntime stopped");
        Application::OnShutdown();
    }
};

} // namespace

int main()
{
    AETHER_LOG_INFO("Runtime", "AetherEngine v0.1.0");
    RuntimeApplication app;
    return app.Run();
}
