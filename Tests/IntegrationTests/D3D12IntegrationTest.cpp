#include <gtest/gtest.h>

#include <d3d12.h>

#include "Platform/Windows/Win32Window.h"
#include "RHI/D3D12/D3D12Context.h"

namespace
{

TEST(D3D12Integration, InitializeRenderResizeAndShutdown)
{
    Aether::Win32Window window;
    ASSERT_TRUE(window.Initialize(L"AetherEngine D3D12 Test", 1280, 720));
    window.Show();

    Aether::RHI::D3D12Context context;
    ASSERT_TRUE(context.Initialize(window));
    EXPECT_GE(context.GetDevice().GetFeatureLevel(), D3D_FEATURE_LEVEL_11_0);
    EXPECT_EQ(context.GetWidth(), 1280u);
    EXPECT_EQ(context.GetHeight(), 720u);
    EXPECT_FALSE(context.GetDevice().GetAdapterName().empty());

    const float clearColor[4] = { 0.05f, 0.07f, 0.11f, 1.0f };

    for (int i = 0; i < 30; ++i)
    {
        context.BeginFrame(clearColor);
        context.EndFrame();
    }
    EXPECT_EQ(context.GetFrameCount(), 30u);

    ASSERT_TRUE(context.Resize(960, 540));
    EXPECT_EQ(context.GetWidth(), 960u);
    EXPECT_EQ(context.GetHeight(), 540u);

    for (int i = 0; i < 15; ++i)
    {
        context.BeginFrame(clearColor);
        context.EndFrame();
    }

    ASSERT_TRUE(context.Resize(1280, 720));
    EXPECT_EQ(context.GetWidth(), 1280u);
    EXPECT_EQ(context.GetHeight(), 720u);

    for (int i = 0; i < 15; ++i)
    {
        context.BeginFrame(clearColor);
        context.EndFrame();
    }
    EXPECT_EQ(context.GetFrameCount(), 60u);

    context.WaitForGPU();
    context.Shutdown();
    EXPECT_FALSE(context.IsInitialized());
    EXPECT_EQ(context.GetDebugErrorCount(), 0u);

    window.Shutdown();
}

} // namespace
