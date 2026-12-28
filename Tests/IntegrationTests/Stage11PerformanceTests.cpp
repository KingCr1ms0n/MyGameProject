#include <gtest/gtest.h>

#include <cstring>
#include <fstream>
#include <iterator>
#include <vector>

#include "Core/Profiling/PerformanceStats.h"
#include "Platform/Windows/Win32Window.h"
#include "RHI/RHIBuffer.h"
#include "RHI/RHICommandList.h"
#include "RHI/RHIContext.h"
#include "RHI/RHIDescriptor.h"
#include "RHI/RHIDevice.h"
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

TEST(Stage11PerformanceIntegration, GpuTimestampDrawCountersAndGpuMemory)
{
#ifndef AETHER_TEST_VS_PATH
    GTEST_SKIP() << "Compiled test shaders were not generated (dxc unavailable)";
#else
    Aether::Win32Window window;
    ASSERT_TRUE(window.Initialize(L"AetherEngine Performance Test", 640, 360));
    window.Show();

    auto device = Aether::RHI::RHICreateDevice(Aether::RHI::RHIBackend::D3D12);
    ASSERT_NE(device, nullptr);
    ASSERT_GT(device->GetDedicatedVideoMemory(), 0ULL);

    Aether::RHI::RHIContext context;
    ASSERT_TRUE(context.Initialize(*device, window.GetHandle(), 640, 360));
    if (!context.IsGpuTimingEnabled())
    {
        GTEST_SKIP() << "GPU timestamp queries are unavailable on this adapter";
    }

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
    ASSERT_TRUE(cbvHeap->CreateConstantBufferView(*uploadBuffer, 0).Valid);

    const uint64_t baselineBytes = device->GetAllocatedGpuMemoryBytes();
    EXPECT_GT(baselineBytes, 0ULL);
    {
        Aether::RHI::RHITextureDesc textureDesc{};
        textureDesc.Width = 512;
        textureDesc.Height = 512;
        textureDesc.Format = Aether::RHI::RHIFormat::R8G8B8A8_UNORM;
        textureDesc.Usage = Aether::RHI::RHITextureUsage::ShaderResource;
        textureDesc.InitialState = Aether::RHI::RHIResourceState::Common;
        auto texture = device->CreateTexture(textureDesc);
        ASSERT_NE(texture, nullptr);
        EXPECT_GT(device->GetAllocatedGpuMemoryBytes(), baselineBytes);
        texture.reset();
        EXPECT_EQ(device->GetAllocatedGpuMemoryBytes(), baselineBytes);
    }

    const float clearColor[4] = { 0.05f, 0.07f, 0.11f, 1.0f };
    bool uploaded = false;
    for (int i = 0; i < 8; ++i)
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
    context.WaitForGPU();

    EXPECT_EQ(context.GetFrameCount(), 8u);
    EXPECT_EQ(context.GetLastFrameDrawCalls(), 1u);
    EXPECT_EQ(context.GetLastFrameTriangles(), 1u);
    EXPECT_GT(context.GetLastGpuFrameTimeMs(), 0.0f);
    EXPECT_LT(context.GetLastGpuFrameTimeMs(), 500.0f);

    // Feed the RHI telemetry into the CPU-side stats service and check P95.
    auto& stats = Aether::Profiling::GlobalPerformanceStats();
    stats.Reset();
    for (int i = 0; i < 4; ++i)
    {
        stats.RecordFrame(
            1.0f, context.GetLastGpuFrameTimeMs(),
            context.GetLastFrameDrawCalls(), context.GetLastFrameTriangles(),
            16.0f);
    }
    const auto snap = stats.GetSnapshot();
    EXPECT_EQ(snap.DrawCalls, 1u);
    EXPECT_EQ(snap.Triangles, 1u);
    EXPECT_GT(snap.GpuAvgMs, 0.0f);
    EXPECT_GE(snap.GpuP95Ms, snap.GpuAvgMs);

    EXPECT_EQ(context.GetDebugErrorCount(), 0u);
    EXPECT_EQ(device->FlushDebugMessages(), 0u);

    cbvHeap.reset();
    vertexBuffer.reset();
    uploadBuffer.reset();
    pipeline.reset();
    rootSignature.reset();
    context.Shutdown();
    device->Shutdown();
    EXPECT_EQ(device->GetAllocatedGpuMemoryBytes(), 0ULL);
#endif
}

} // namespace
