#include <gtest/gtest.h>

#include <cstring>
#include <fstream>
#include <iterator>
#include <vector>

#include "Platform/Windows/Win32Window.h"
#include "RHI/RHICommandList.h"
#include "RHI/RHICommandQueue.h"
#include "RHI/RHIContext.h"
#include "RHI/RHIDescriptor.h"
#include "RHI/RHIDevice.h"
#include "RHI/RHIFence.h"
#include "RHI/RHIPipeline.h"
#include "RHI/RHISwapChain.h"
#include "RHI/RHITexture.h"

namespace
{

std::vector<uint8_t> ReadShaderBytecode(const char* path)
{
    std::ifstream file(path, std::ios::binary);
    if (!file)
    {
        return {};
    }
    return std::vector<uint8_t>(
        std::istreambuf_iterator<char>(file),
        std::istreambuf_iterator<char>());
}

TEST(RHIIntegration, BackendIndependentCreateAndDestroy)
{
    auto device = Aether::RHI::RHICreateDevice(Aether::RHI::RHIBackend::D3D12);
    ASSERT_NE(device, nullptr);
    EXPECT_TRUE(device->IsInitialized());
    EXPECT_EQ(device->GetBackend(), Aether::RHI::RHIBackend::D3D12);
    EXPECT_GE(device->GetFeatureLevel(), Aether::RHI::RHIFeatureLevel::Level11_0);
    EXPECT_FALSE(device->GetAdapterName().empty());
    EXPECT_GT(device->GetDedicatedVideoMemory(), 0ULL);

    auto queue = device->CreateCommandQueue(Aether::RHI::RHICommandQueueType::Direct);
    ASSERT_NE(queue, nullptr);
    EXPECT_EQ(queue->GetType(), Aether::RHI::RHICommandQueueType::Direct);

    auto commandList = device->CreateCommandList(Aether::RHI::RHICommandQueueType::Direct);
    ASSERT_NE(commandList, nullptr);

    auto fence = device->CreateFence();
    ASSERT_NE(fence, nullptr);
    queue->Signal(*fence, 1);
    EXPECT_TRUE(fence->Wait(1));

    Aether::RHI::RHIBufferDesc bufferDesc{};
    bufferDesc.SizeInBytes = 256;
    bufferDesc.Usage = Aether::RHI::RHIBufferUsage::Constant;
    bufferDesc.CPUAccessible = true;
    auto buffer = device->CreateBuffer(bufferDesc);
    ASSERT_NE(buffer, nullptr);
    EXPECT_TRUE(buffer->IsCPUAccessible());
    void* mapped = buffer->Map();
    ASSERT_NE(mapped, nullptr);
    std::memset(mapped, 0, 256);
    buffer->Unmap();

    Aether::RHI::RHITextureDesc textureDesc{};
    textureDesc.Width = 64;
    textureDesc.Height = 64;
    textureDesc.Format = Aether::RHI::RHIFormat::R8G8B8A8_UNORM;
    textureDesc.Usage = Aether::RHI::RHITextureUsage::RenderTarget |
                        Aether::RHI::RHITextureUsage::ShaderResource;
    textureDesc.InitialState = Aether::RHI::RHIResourceState::Common;
    auto texture = device->CreateTexture(textureDesc);
    ASSERT_NE(texture, nullptr);
    EXPECT_EQ(texture->GetWidth(), 64u);
    EXPECT_EQ(texture->GetHeight(), 64u);

    Aether::RHI::RHIDescriptorHeapDesc heapDesc{};
    heapDesc.Type = Aether::RHI::RHIDescriptorHeapType::CBV_SRV_UAV;
    heapDesc.Capacity = 4;
    heapDesc.ShaderVisible = true;
    auto heap = device->CreateDescriptorHeap(heapDesc);
    ASSERT_NE(heap, nullptr);
    EXPECT_EQ(heap->GetCapacity(), 4u);
    EXPECT_TRUE(heap->CreateConstantBufferView(*buffer, 0).Valid);
    EXPECT_FALSE(heap->CreateConstantBufferView(*buffer, 99).Valid);

    Aether::RHI::RHIRootSignatureDesc rootDesc{};
    rootDesc.RootConstantBufferCount = 1;
    auto rootSignature = device->CreateRootSignature(rootDesc);
    ASSERT_NE(rootSignature, nullptr);

    // Destroy all child objects before the device, then create a second
    // independent backend instance to verify clean backend lifecycle.
    rootSignature.reset();
    heap.reset();
    texture.reset();
    buffer.reset();
    fence.reset();
    commandList.reset();
    queue.reset();
    EXPECT_EQ(device->GetDebugErrorCount(), 0u);
    device->Shutdown();
    EXPECT_FALSE(device->IsInitialized());
    device.reset();

    auto secondDevice = Aether::RHI::RHICreateDevice(Aether::RHI::RHIBackend::D3D12);
    ASSERT_NE(secondDevice, nullptr);
    EXPECT_TRUE(secondDevice->IsInitialized());
    secondDevice->Shutdown();
    secondDevice.reset();
}

TEST(RHIIntegration, FrameLoopResizeAndFullPipeline)
{
    Aether::Win32Window window;
    ASSERT_TRUE(window.Initialize(L"AetherEngine RHI Test", 1280, 720));
    window.Show();

    auto device = Aether::RHI::RHICreateDevice(Aether::RHI::RHIBackend::D3D12);
    ASSERT_NE(device, nullptr);

    Aether::RHI::RHIContext context;
    ASSERT_TRUE(context.Initialize(
        *device, window.GetHandle(), 1280, 720));
    EXPECT_EQ(context.GetWidth(), 1280u);
    EXPECT_EQ(context.GetHeight(), 720u);
    ASSERT_NE(context.GetSwapChain(), nullptr);
    EXPECT_EQ(context.GetSwapChain()->GetBufferCount(), 2u);

    // Build a real graphics pipeline if compiled test shaders are available.
    const std::vector<uint8_t> vs = ReadShaderBytecode(AETHER_TEST_VS_PATH);
    const std::vector<uint8_t> ps = ReadShaderBytecode(AETHER_TEST_PS_PATH);
    ASSERT_FALSE(vs.empty());
    ASSERT_FALSE(ps.empty());

    Aether::RHI::RHIRootSignatureDesc rootDesc{};
    rootDesc.RootConstantBufferCount = 1;
    auto rootSignature = device->CreateRootSignature(rootDesc);
    ASSERT_NE(rootSignature, nullptr);

    Aether::RHI::RHIGraphicsPipelineDesc pipelineDesc{};
    pipelineDesc.RootSignature = rootSignature.get();
    pipelineDesc.VertexShader = { vs.data(), static_cast<uint32_t>(vs.size()) };
    pipelineDesc.PixelShader = { ps.data(), static_cast<uint32_t>(ps.size()) };
    pipelineDesc.VertexAttributes.push_back(
        { "POSITION", 0, Aether::RHI::RHIFormat::R32G32B32_FLOAT, 0, 0 });
    pipelineDesc.VertexStrideInBytes = 12;
    pipelineDesc.ColorTargetFormat = context.GetSwapChain()->GetFormat();
    pipelineDesc.DepthTestEnabled = false;
    pipelineDesc.DepthWriteEnabled = false;
    pipelineDesc.CullMode = Aether::RHI::RHICullMode::None;
    auto pipeline = device->CreateGraphicsPipeline(pipelineDesc);
    ASSERT_NE(pipeline, nullptr);

    // Upload vertex data through a CPU-visible buffer into a default-heap buffer.
    const float vertices[] = {
        -0.5f, -0.5f, 0.0f,
         0.5f, -0.5f, 0.0f,
         0.0f,  0.5f, 0.0f
    };
    Aether::RHI::RHIBufferDesc uploadDesc{};
    uploadDesc.SizeInBytes = sizeof(vertices);
    uploadDesc.Usage = Aether::RHI::RHIBufferUsage::CopySource;
    uploadDesc.CPUAccessible = true;
    auto uploadBuffer = device->CreateBuffer(uploadDesc);
    ASSERT_NE(uploadBuffer, nullptr);
    void* mapped = uploadBuffer->Map();
    ASSERT_NE(mapped, nullptr);
    std::memcpy(mapped, vertices, sizeof(vertices));
    uploadBuffer->Unmap();

    Aether::RHI::RHIBufferDesc vertexBufferDesc{};
    vertexBufferDesc.SizeInBytes = sizeof(vertices);
    vertexBufferDesc.Usage = Aether::RHI::RHIBufferUsage::Vertex |
                             Aether::RHI::RHIBufferUsage::CopyDest;
    auto vertexBuffer = device->CreateBuffer(vertexBufferDesc);
    ASSERT_NE(vertexBuffer, nullptr);

    Aether::RHI::RHIDescriptorHeapDesc heapDesc{};
    heapDesc.Type = Aether::RHI::RHIDescriptorHeapType::CBV_SRV_UAV;
    heapDesc.Capacity = 4;
    heapDesc.ShaderVisible = true;
    auto cbvHeap = device->CreateDescriptorHeap(heapDesc);
    ASSERT_NE(cbvHeap, nullptr);
    EXPECT_TRUE(cbvHeap->CreateConstantBufferView(*uploadBuffer, 0).Valid);

    Aether::RHI::RHITextureDesc depthDesc{};
    depthDesc.Width = 64;
    depthDesc.Height = 64;
    depthDesc.Format = Aether::RHI::RHIFormat::D32_FLOAT;
    depthDesc.Usage = Aether::RHI::RHITextureUsage::DepthStencil |
                      Aether::RHI::RHITextureUsage::ShaderResource;
    depthDesc.InitialState = Aether::RHI::RHIResourceState::DepthWrite;
    auto depthTexture = device->CreateTexture(depthDesc);
    ASSERT_NE(depthTexture, nullptr);

    Aether::RHI::RHIDescriptorHeapDesc dsvHeapDesc{};
    dsvHeapDesc.Type = Aether::RHI::RHIDescriptorHeapType::DSV;
    dsvHeapDesc.Capacity = 1;
    auto dsvHeap = device->CreateDescriptorHeap(dsvHeapDesc);
    ASSERT_NE(dsvHeap, nullptr);
    EXPECT_TRUE(dsvHeap->CreateDepthStencilView(*depthTexture, 0).Valid);

    Aether::RHI::RHIDescriptorHeapDesc srvHeapDesc{};
    srvHeapDesc.Type = Aether::RHI::RHIDescriptorHeapType::CBV_SRV_UAV;
    srvHeapDesc.Capacity = 1;
    auto srvHeap = device->CreateDescriptorHeap(srvHeapDesc);
    ASSERT_NE(srvHeap, nullptr);
    EXPECT_TRUE(srvHeap->CreateShaderResourceView(*depthTexture, 0).Valid);

    const float clearColor[4] = { 0.05f, 0.07f, 0.11f, 1.0f };
    bool uploaded = false;

    for (int i = 0; i < 20; ++i)
    {
        auto* commandList = context.BeginFrame(clearColor);
        ASSERT_NE(commandList, nullptr);

        if (!uploaded)
        {
            commandList->TransitionBarrier(
                *vertexBuffer,
                Aether::RHI::RHIResourceState::Common,
                Aether::RHI::RHIResourceState::CopyDest);
            commandList->CopyBuffer(*vertexBuffer, 0, *uploadBuffer, 0, sizeof(vertices));
            commandList->TransitionBarrier(
                *vertexBuffer,
                Aether::RHI::RHIResourceState::CopyDest,
                Aether::RHI::RHIResourceState::Common);
            uploaded = true;
        }

        commandList->SetPipelineState(*pipeline);
        commandList->SetRootSignature(*rootSignature);
        commandList->SetDescriptorHeap(*cbvHeap);
        commandList->SetGraphicsRootConstantBuffer(0, *uploadBuffer);
        commandList->SetVertexBuffer(0, *vertexBuffer);
        commandList->Draw(3);
        context.EndFrame();
    }
    EXPECT_EQ(context.GetFrameCount(), 20u);
    context.WaitForGPU();

    ASSERT_TRUE(context.Resize(960, 540));
    EXPECT_EQ(context.GetWidth(), 960u);

    for (int i = 0; i < 10; ++i)
    {
        auto* commandList = context.BeginFrame(clearColor);
        ASSERT_NE(commandList, nullptr);
        commandList->SetPipelineState(*pipeline);
        commandList->SetRootSignature(*rootSignature);
        commandList->SetVertexBuffer(0, *vertexBuffer);
        commandList->Draw(3);
        context.EndFrame();
    }
    EXPECT_EQ(context.GetFrameCount(), 30u);

    ASSERT_TRUE(context.Resize(1280, 720));
    context.WaitForGPU();

    srvHeap.reset();
    dsvHeap.reset();
    depthTexture.reset();
    cbvHeap.reset();
    vertexBuffer.reset();
    uploadBuffer.reset();
    pipeline.reset();
    rootSignature.reset();

    context.Shutdown();
    EXPECT_FALSE(context.IsInitialized());
    EXPECT_EQ(device->GetDebugErrorCount(), 0u);
    device->Shutdown();
    device.reset();
    window.Shutdown();
}

} // namespace
