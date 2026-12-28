#include <gtest/gtest.h>

#include <atomic>

#include "Platform/Windows/Win32Window.h"
#include "RHI/RHIContext.h"
#include "RHI/RHIDevice.h"

namespace
{

TEST(Stage12FencedRelease, DeferReleaseWaitsForFenceLagAndFlushesOnShutdown)
{
    Aether::Win32Window window;
    ASSERT_TRUE(window.Initialize(L"AetherEngine Fenced Release Test", 320, 240));

    auto device = Aether::RHI::RHICreateDevice(Aether::RHI::RHIBackend::D3D12);
    ASSERT_NE(device, nullptr);

    Aether::RHI::RHIContext context;
    ASSERT_TRUE(context.Initialize(*device, window.GetHandle(), 320, 240));

    const float clearColor[4] = { 0.05f, 0.07f, 0.11f, 1.0f };
    std::atomic<int> released{0};
    context.DeferRelease([&]() { ++released; }, 2);
    EXPECT_EQ(context.GetDeferredReleaseCount(), 1u);
    EXPECT_EQ(released.load(), 0);

    for (int i = 0; i < 6; ++i)
    {
        ASSERT_NE(context.BeginFrame(clearColor), nullptr);
        context.EndFrame();
    }
    EXPECT_EQ(released.load(), 1);
    EXPECT_EQ(context.GetDeferredReleaseCount(), 0u);
    EXPECT_EQ(context.GetDebugErrorCount(), 0u);

    // Shutdown must flush anything still waiting on a long frame lag.
    std::atomic<int> shutdownReleased{0};
    context.DeferRelease([&]() { ++shutdownReleased; }, 8);
    EXPECT_EQ(shutdownReleased.load(), 0);
    context.Shutdown();
    EXPECT_EQ(shutdownReleased.load(), 1);
    EXPECT_FALSE(context.IsInitialized());
    EXPECT_EQ(device->GetDebugErrorCount(), 0u);

    device->Shutdown();
    window.Shutdown();
}

} // namespace
