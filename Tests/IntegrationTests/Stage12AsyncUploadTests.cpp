#include <gtest/gtest.h>

#include <cstring>
#include <memory>
#include <vector>

#include "Platform/Windows/Win32Window.h"
#include "Renderer/Texture/Texture2D.h"
#include "RHI/RHICommandList.h"
#include "RHI/RHICommandQueue.h"
#include "RHI/RHIContext.h"
#include "RHI/RHIDevice.h"
#include "RHI/RHIFence.h"
#include "RHI/RHITypes.h"

namespace
{

struct AsyncHarness
{
    Aether::Win32Window Window;
    std::unique_ptr<Aether::RHI::RHIDevice> Device;
    std::unique_ptr<Aether::RHI::RHIContext> Context;
    std::unique_ptr<Aether::RHI::RHIFence> Fence;

    bool Initialize(const wchar_t* title)
    {
        if (!Window.Initialize(title, 320, 240))
        {
            return false;
        }
        Device = Aether::RHI::RHICreateDevice(Aether::RHI::RHIBackend::D3D12);
        if (!Device)
        {
            return false;
        }
        Context = std::make_unique<Aether::RHI::RHIContext>();
        if (!Context->Initialize(*Device, Window.GetHandle(), 320, 240) ||
            !Context->IsAsyncUploadEnabled())
        {
            return false;
        }
        Fence = Device->CreateFence();
        return Fence != nullptr;
    }

    void Shutdown()
    {
        Fence.reset();
        if (Context)
        {
            Context->Shutdown();
        }
        Context.reset();
        if (Device)
        {
            Device->Shutdown();
        }
        Device.reset();
        Window.Shutdown();
    }
};

TEST(Stage12AsyncUpload, TexturePixelsAreCorrectAfterCopyQueueUpload)
{
    AsyncHarness harness;
    ASSERT_TRUE(harness.Initialize(L"AetherEngine Async Upload Pixel Test"));

    constexpr uint32_t kSize = 8;
    std::vector<uint8_t> pixels(kSize * kSize * 4u);
    for (uint32_t i = 0; i < kSize * kSize; ++i)
    {
        pixels[i * 4u + 0u] = 200;
        pixels[i * 4u + 1u] = 100;
        pixels[i * 4u + 2u] = 50;
        pixels[i * 4u + 3u] = 255;
    }

    Aether::Renderer::Texture2D texture;
    ASSERT_TRUE(texture.Initialize(*harness.Device, *harness.Context->GetQueue(),
        *harness.Fence, kSize, kSize, pixels.data(), pixels.size(),
        "AsyncUploadPixels", harness.Context.get()));
    EXPECT_EQ(harness.Context->GetPendingAsyncUploadCount(), 1u);

    const float clearColor[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
    ASSERT_NE(harness.Context->BeginFrame(clearColor), nullptr);
    harness.Context->EndFrame();
    EXPECT_EQ(harness.Context->GetPendingAsyncUploadCount(), 0u);

    // Read back the uploaded texture through a Direct queue command list.
    Aether::RHI::RHIBufferDesc readbackDesc{};
    readbackDesc.SizeInBytes = 256ull * kSize;
    readbackDesc.Usage = Aether::RHI::RHIBufferUsage::Readback;
    readbackDesc.CPUAccessible = true;
    auto readback = harness.Device->CreateBuffer(readbackDesc);
    ASSERT_NE(readback, nullptr);

    auto list = harness.Device->CreateCommandList(Aether::RHI::RHICommandQueueType::Direct);
    ASSERT_NE(list, nullptr);
    ASSERT_TRUE(list->Reset());
    list->TransitionBarrier(texture.GetTexture(),
        Aether::RHI::RHIResourceState::ShaderResource,
        Aether::RHI::RHIResourceState::CopySource);
    list->CopyTextureToBuffer(texture.GetTexture(), *readback, 0, 0, kSize, kSize);
    list->TransitionBarrier(texture.GetTexture(),
        Aether::RHI::RHIResourceState::CopySource,
        Aether::RHI::RHIResourceState::ShaderResource);
    ASSERT_TRUE(list->Close());
    harness.Context->GetQueue()->Execute(*list);
    const uint64_t fenceValue = harness.Fence->GetCompletedValue() + 1;
    harness.Context->GetQueue()->Signal(*harness.Fence, fenceValue);
    ASSERT_TRUE(harness.Fence->Wait(fenceValue));

    const auto* mapped = static_cast<const uint8_t*>(readback->Map());
    ASSERT_NE(mapped, nullptr);
    EXPECT_EQ(mapped[0], 200);
    EXPECT_EQ(mapped[1], 100);
    EXPECT_EQ(mapped[2], 50);
    EXPECT_EQ(mapped[3], 255);
    readback->Unmap();
    EXPECT_EQ(harness.Context->GetDebugErrorCount(), 0u);

    texture.Shutdown();
    harness.Shutdown();
}

TEST(Stage12AsyncUpload, ResizeDuringPendingUploadIsSafe)
{
    AsyncHarness harness;
    ASSERT_TRUE(harness.Initialize(L"AetherEngine Async Upload Resize Test"));

    constexpr uint64_t kBytes = 256;
    std::vector<uint8_t> data(kBytes, 77);
    auto staging = harness.Device->CreateBuffer([&]()
    {
        Aether::RHI::RHIBufferDesc desc{};
        desc.SizeInBytes = kBytes;
        desc.Usage = Aether::RHI::RHIBufferUsage::CopySource;
        desc.CPUAccessible = true;
        return desc;
    }());
    ASSERT_NE(staging, nullptr);
    void* mapped = staging->Map();
    ASSERT_NE(mapped, nullptr);
    std::memcpy(mapped, data.data(), kBytes);
    staging->Unmap();

    Aether::RHI::RHIBufferDesc destDesc{};
    destDesc.SizeInBytes = kBytes;
    destDesc.Usage = Aether::RHI::RHIBufferUsage::CopyDest;
    auto dest = harness.Device->CreateBuffer(destDesc);
    ASSERT_NE(dest, nullptr);

    for (int i = 0; i < 4; ++i)
    {
        auto keepAlive = std::make_shared<std::vector<uint8_t>>(data);
        Aether::RHI::RHIContext::AsyncUploadRequest request;
        request.RecordCopy = [staging = staging.get(), dest = dest.get(), kBytes](
            Aether::RHI::RHICommandList& copyList)
        {
            copyList.CopyBuffer(*dest, 0, *staging, 0, kBytes);
        };
        request.RecordDirectTransition = [dest = dest.get()](Aether::RHI::RHICommandList& directList)
        {
            directList.TransitionBarrier(*dest,
                Aether::RHI::RHIResourceState::Common,
                Aether::RHI::RHIResourceState::CopyDest);
            directList.TransitionBarrier(*dest,
                Aether::RHI::RHIResourceState::CopyDest,
                Aether::RHI::RHIResourceState::Common);
        };
        request.KeepAlive.push_back(keepAlive);
        harness.Context->AsyncUpload(std::move(request));
    }
    EXPECT_EQ(harness.Context->GetPendingAsyncUploadCount(), 4u);

    EXPECT_TRUE(harness.Context->Resize(640, 480));
    EXPECT_EQ(harness.Context->GetWidth(), 640u);
    EXPECT_EQ(harness.Context->GetPendingAsyncUploadCount(), 0u);

    const float clearColor[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
    for (int i = 0; i < 2; ++i)
    {
        ASSERT_NE(harness.Context->BeginFrame(clearColor), nullptr);
        harness.Context->EndFrame();
    }
    EXPECT_EQ(harness.Context->GetDebugErrorCount(), 0u);

    dest.reset();
    staging.reset();
    harness.Shutdown();
}

TEST(Stage12AsyncUpload, CopyToDirectBarrierAndKeepAliveHaveNoValidationErrors)
{
    AsyncHarness harness;
    ASSERT_TRUE(harness.Initialize(L"AetherEngine Copy Direct Barrier Test"));

    Aether::RHI::RHIBufferDesc destDesc{};
    destDesc.SizeInBytes = 256;
    destDesc.Usage = Aether::RHI::RHIBufferUsage::CopyDest;
    auto dest = harness.Device->CreateBuffer(destDesc);
    ASSERT_NE(dest, nullptr);

    std::weak_ptr<int> observer;
    {
        auto payload = std::make_shared<int>(123);
        observer = payload;
        Aether::RHI::RHIContext::AsyncUploadRequest request;
        request.RecordCopy = [](Aether::RHI::RHICommandList&) {};
        request.RecordDirectTransition = [dest = dest.get()](Aether::RHI::RHICommandList& directList)
        {
            directList.TransitionBarrier(*dest,
                Aether::RHI::RHIResourceState::Common,
                Aether::RHI::RHIResourceState::CopyDest);
            directList.TransitionBarrier(*dest,
                Aether::RHI::RHIResourceState::CopyDest,
                Aether::RHI::RHIResourceState::Common);
        };
        request.KeepAlive.push_back(payload);
        EXPECT_GT(harness.Context->AsyncUpload(std::move(request)), 0u);
    }
    EXPECT_FALSE(observer.expired()); // keep-alive holds the payload until flush

    const float clearColor[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
    for (int i = 0; i < 8; ++i)
    {
        ASSERT_NE(harness.Context->BeginFrame(clearColor), nullptr);
        harness.Context->EndFrame();
    }
    EXPECT_EQ(harness.Context->GetPendingAsyncUploadCount(), 0u);
    EXPECT_EQ(harness.Context->GetDeferredReleaseCount(), 0u);
    EXPECT_TRUE(observer.expired());
    EXPECT_EQ(harness.Context->GetDebugErrorCount(), 0u);

    dest.reset();
    harness.Shutdown();
}

} // namespace
