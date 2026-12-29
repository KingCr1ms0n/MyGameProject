#include <gtest/gtest.h>

#include <chrono>
#include <cstring>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <vector>

#include "Core/Profiling/PerformanceBudget.h"
#include "Platform/Windows/Win32Window.h"
#include "Renderer/Optimization/MemoryBudgetManager.h"
#include "Resource/Streaming/ResourceStreamer.h"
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

using namespace Aether;
using namespace Aether::Profiling;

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

TEST(Stage12PerformanceBudgetIntegration, RealD3D12FrameTelemetryMeetsExplicitThresholds)
{
#ifndef AETHER_TEST_VS_PATH
    GTEST_SKIP() << "Compiled test shaders were not generated (dxc unavailable)";
#else
    Win32Window window;
    ASSERT_TRUE(window.Initialize(L"AetherEngine Budget Integration", 320, 240));
    window.Show();

    auto device = RHI::RHICreateDevice(RHI::RHIBackend::D3D12);
    ASSERT_NE(device, nullptr);
    RHI::RHIContext context;
    ASSERT_TRUE(context.Initialize(*device, window.GetHandle(), 320, 240));
    if (!context.IsGpuTimingEnabled())
    {
        GTEST_SKIP() << "GPU timestamp queries are unavailable on this adapter";
    }

    const std::vector<uint8_t> vs = ReadShaderBytecode(AETHER_TEST_VS_PATH);
    const std::vector<uint8_t> ps = ReadShaderBytecode(AETHER_TEST_PS_PATH);
    ASSERT_FALSE(vs.empty());
    ASSERT_FALSE(ps.empty());

    RHI::RHIRootSignatureDesc rootDesc{};
    auto rootSignature = device->CreateRootSignature(rootDesc);
    ASSERT_NE(rootSignature, nullptr);

    RHI::RHIGraphicsPipelineDesc pipelineDesc{};
    pipelineDesc.RootSignature = rootSignature.get();
    pipelineDesc.VertexShader = { vs.data(), static_cast<uint32_t>(vs.size()) };
    pipelineDesc.PixelShader = { ps.data(), static_cast<uint32_t>(ps.size()) };
    pipelineDesc.VertexAttributes.push_back(
        { "POSITION", 0, RHI::RHIFormat::R32G32B32_FLOAT, 0, 0 });
    pipelineDesc.VertexStrideInBytes = 12;
    pipelineDesc.ColorTargetFormat = context.GetSwapChain()->GetFormat();
    pipelineDesc.DepthTestEnabled = false;
    pipelineDesc.DepthWriteEnabled = false;
    pipelineDesc.CullMode = RHI::RHICullMode::None;
    auto pipeline = device->CreateGraphicsPipeline(pipelineDesc);
    ASSERT_NE(pipeline, nullptr);

    constexpr uint32_t kDrawCalls = 16u;
    std::vector<float> vertices;
    vertices.reserve(kDrawCalls * 9u);
    for (uint32_t i = 0; i < kDrawCalls; ++i)
    {
        const float cx = (static_cast<float>(i) - 7.5f) * 0.12f;
        vertices.insert(vertices.end(), {
            cx - 0.04f, -0.20f, 0.0f,
            cx + 0.04f, -0.20f, 0.0f,
            cx,          0.20f, 0.0f
        });
    }
    const uint64_t vertexBytes = static_cast<uint64_t>(vertices.size() * sizeof(float));
    RHI::RHIBufferDesc uploadDesc{};
    uploadDesc.SizeInBytes = vertexBytes;
    uploadDesc.Usage = RHI::RHIBufferUsage::CopySource;
    uploadDesc.CPUAccessible = true;
    auto uploadBuffer = device->CreateBuffer(uploadDesc);
    ASSERT_NE(uploadBuffer, nullptr);
    void* mapped = uploadBuffer->Map();
    ASSERT_NE(mapped, nullptr);
    std::memcpy(mapped, vertices.data(), static_cast<std::size_t>(vertexBytes));
    uploadBuffer->Unmap();

    RHI::RHIBufferDesc vertexDesc{};
    vertexDesc.SizeInBytes = vertexBytes;
    vertexDesc.Usage = RHI::RHIBufferUsage::Vertex | RHI::RHIBufferUsage::CopyDest;
    auto vertexBuffer = device->CreateBuffer(vertexDesc);
    ASSERT_NE(vertexBuffer, nullptr);

    const float clear[4] = { 0.05f, 0.07f, 0.11f, 1.0f };
    {
        auto* list = context.BeginFrame(clear);
        ASSERT_NE(list, nullptr);
        list->TransitionBarrier(*vertexBuffer, RHI::RHIResourceState::Common,
                                RHI::RHIResourceState::CopyDest);
        list->CopyBuffer(*vertexBuffer, 0, *uploadBuffer, 0, vertexBytes);
        list->TransitionBarrier(*vertexBuffer, RHI::RHIResourceState::CopyDest,
                                RHI::RHIResourceState::Common);
        context.EndFrame();
    }
    context.WaitForGPU();

    PerformanceBudgetLimits limits;
    limits.MaxCpuFrameP95Ms = 50.0f;
    limits.MaxGpuFrameP95Ms = 50.0f;
    limits.MaxWallFrameP95Ms = 100.0f;
    limits.MaxHitchFrameMs = 250.0f;
    limits.MaxHitchRatio = 0.05f;
    limits.MaxDrawCalls = 32u;
    limits.MaxTriangles = 64ull;
    limits.MaxGpuMemoryBytes = 128ull * 1024ull * 1024ull;
    // A short 0.2 s integration run cannot extrapolate a meaningful 1-hour
    // slope; bound absolute net growth explicitly below instead.
    limits.MaxGpuMemoryGrowthBytesPerHour = 64ull * 1024ull * 1024ull * 1024ull;
    limits.MaxChunkLoadP95Ms = 20.0f;
    limits.MaxChunkLoadHitchMs = 100.0f;
    limits.MaxStreamingPrepareP95Ms = 25.0f;
    limits.MaxLogErrors = 0u;
    limits.MaxLogWarnings = 0u;
    PerformanceBudget budget(limits);
    budget.InstallLogSink();

    Resource::ResourceStreamer streamer;
    Renderer::MemoryBudgetManager memoryManager;
    for (int32_t i = 0; i < 8; ++i)
    {
        const float angle = static_cast<float>(i) * 0.785398f;
        Resource::StreamingResourceDesc desc;
        desc.Id = "budget_chunk_" + std::to_string(i);
        desc.DebugName = desc.Id;
        desc.SizeBytes = 256ull * 1024ull;
        desc.WorldPosition = Math::Vector3(std::cos(angle) * 6.0f, 0.0f, std::sin(angle) * 6.0f);
        desc.Prepare = [&budget]() -> std::shared_ptr<void>
        {
            const auto start = std::chrono::steady_clock::now();
            auto payload = std::make_shared<std::vector<uint8_t>>(
                16u * 1024u, static_cast<uint8_t>(0x5Au));
            const auto end = std::chrono::steady_clock::now();
            budget.RecordResourcePrepare(
                std::chrono::duration<float, std::milli>(end - start).count());
            return payload;
        };
        const std::string id = desc.Id;
        desc.Commit = [&memoryManager, id](const std::shared_ptr<void>& payload)
        {
            return payload != nullptr && memoryManager.Register(id, 256ull * 1024ull);
        };
        desc.Release = [&memoryManager, id]() { memoryManager.Unregister(id); };
        streamer.Register(desc);
    }

    Resource::StreamingConfig streamConfig;
    streamConfig.Enabled = true;
    streamConfig.BudgetBytes = 2ull * 1024ull * 1024ull;
    streamConfig.MaxLoadsPerFrame = 2u;
    streamConfig.MaxEvictionsPerFrame = 2u;
    streamConfig.LoadDistance = 5.0f;
    streamConfig.UnloadDistance = 8.0f;
    streamConfig.CooldownFrames = 2u;

    Renderer::MemoryOptimizationConfig memoryConfig;
    memoryConfig.Enabled = true;
    memoryConfig.BudgetBytes = 32ull * 1024ull * 1024ull;

    auto lastFrame = std::chrono::steady_clock::now();
    for (int frame = 0; frame < 28; ++frame)
    {
        const auto frameStart = std::chrono::steady_clock::now();
        const float wallMs = std::chrono::duration<float, std::milli>(
            frameStart - lastFrame).count();
        lastFrame = frameStart;

        const auto chunkStart = std::chrono::steady_clock::now();
        const float phase = static_cast<float>(frame) * 0.35f;
        streamer.Update(Math::Vector3(std::cos(phase) * 6.0f, 0.0f, std::sin(phase) * 6.0f),
                        streamConfig);
        const auto& streamStats = streamer.GetStats();
        memoryConfig.ExternalPressureBytes = streamStats.ResidentBytes;
        memoryManager.Evaluate(memoryConfig);
        const float chunkLoadMs = std::chrono::duration<float, std::milli>(
            std::chrono::steady_clock::now() - chunkStart).count();

        const auto cpuStart = std::chrono::steady_clock::now();
        auto* list = context.BeginFrame(clear);
        ASSERT_NE(list, nullptr);
        list->SetPipelineState(*pipeline);
        list->SetRootSignature(*rootSignature);
        for (uint32_t draw = 0; draw < kDrawCalls; ++draw)
        {
            list->SetVertexBuffer(0, *vertexBuffer, static_cast<uint64_t>(draw) * 36ull);
            list->Draw(3u);
        }
        context.EndFrame();
        const float cpuMs = std::chrono::duration<float, std::milli>(
            std::chrono::steady_clock::now() - cpuStart).count();

        // Discard warm-up frames so PSO/first-load latency does not pollute P95.
        if (frame < 4)
        {
            continue;
        }
        BudgetFrameSample sample;
        sample.CpuFrameMs = cpuMs;
        sample.GpuFrameMs = context.GetLastGpuFrameTimeMs();
        sample.WallFrameMs = wallMs;
        sample.DrawCalls = context.GetLastFrameDrawCalls();
        sample.Triangles = context.GetLastFrameTriangles();
        sample.GpuMemoryBytes =
            device->GetAllocatedGpuMemoryBytes() + memoryManager.GetStats().TrackedBytes;
        sample.ChunkLoads = streamStats.LoadsThisFrame;
        sample.ChunkLoadMs = chunkLoadMs;
        budget.RecordFrame(sample);
    }
    context.WaitForGPU();

    const BudgetReport report = budget.Evaluate();
    EXPECT_TRUE(report.Passed()) << FormatBudgetReport(report);
    EXPECT_LE(report.CpuP95Ms, limits.MaxCpuFrameP95Ms);
    EXPECT_GT(report.GpuP95Ms, 0.0f);
    EXPECT_LE(report.GpuP95Ms, limits.MaxGpuFrameP95Ms);
    EXPECT_LE(report.WallP95Ms, limits.MaxWallFrameP95Ms);
    EXPECT_LE(report.HitchRatio, limits.MaxHitchRatio);
    EXPECT_EQ(report.DrawCallsMax, kDrawCalls);
    EXPECT_LE(report.DrawCallsMax, limits.MaxDrawCalls);
    EXPECT_EQ(report.TrianglesMax, static_cast<uint64_t>(kDrawCalls));
    EXPECT_LE(report.TrianglesMax, limits.MaxTriangles);
    EXPECT_GT(report.GpuMemoryMax, 0ull);
    EXPECT_LE(report.GpuMemoryMax, limits.MaxGpuMemoryBytes);
    EXPECT_LE(report.GpuMemoryNetGrowthBytes, 4LL * 1024LL * 1024LL);
    EXPECT_LE(report.ChunkLoadP95Ms, limits.MaxChunkLoadP95Ms);
    EXPECT_LE(report.StreamingPrepareP95Ms, limits.MaxStreamingPrepareP95Ms);
    EXPECT_EQ(report.LogErrorCount, 0u);
    EXPECT_EQ(report.LogWarningCount, 0u);
    EXPECT_EQ(context.GetDebugErrorCount(), 0u);
    EXPECT_EQ(device->FlushDebugMessages(), 0u);

    streamer.Clear();
    memoryManager.Clear();
    budget.UninstallLogSink();
    vertexBuffer.reset();
    uploadBuffer.reset();
    pipeline.reset();
    rootSignature.reset();
    context.Shutdown();
    device->Shutdown();
    EXPECT_EQ(device->GetAllocatedGpuMemoryBytes(), 0ull);
#endif
}

TEST(Stage12PerformanceBudgetIntegration, RepeatedGpuAllocationsDoNotTriggerLeakBudget)
{
    auto device = RHI::RHICreateDevice(RHI::RHIBackend::D3D12);
    ASSERT_NE(device, nullptr);
    const uint64_t baseline = device->GetAllocatedGpuMemoryBytes();

    PerformanceBudgetLimits limits;
    limits.MaxGpuMemoryGrowthBytesPerHour = 16ull * 1024ull * 1024ull;
    // Every texture is intentionally released each cycle; high-water gap is
    // expected to reach 100% and is not allocator fragmentation.
    limits.MaxFragmentationRatio = 1.0f;
    PerformanceBudget budget(limits);

    for (int cycle = 0; cycle < 12; ++cycle)
    {
        RHI::RHITextureDesc desc{};
        desc.Width = 512;
        desc.Height = 512;
        desc.Format = RHI::RHIFormat::R8G8B8A8_UNORM;
        desc.Usage = RHI::RHITextureUsage::ShaderResource;
        desc.InitialState = RHI::RHIResourceState::Common;
        {
            auto texture = device->CreateTexture(desc);
            ASSERT_NE(texture, nullptr);
            BudgetFrameSample sample;
            sample.CpuFrameMs = 1.0f;
            sample.GpuFrameMs = 1.0f;
            sample.WallFrameMs = 16.0f;
            sample.GpuMemoryBytes = device->GetAllocatedGpuMemoryBytes();
            budget.RecordFrame(sample);
        }
        BudgetFrameSample sample;
        sample.CpuFrameMs = 1.0f;
        sample.GpuFrameMs = 1.0f;
        sample.WallFrameMs = 16.0f;
        sample.GpuMemoryBytes = device->GetAllocatedGpuMemoryBytes();
        budget.RecordFrame(sample);
    }

    const BudgetReport report = budget.Evaluate();
    EXPECT_TRUE(report.Passed()) << FormatBudgetReport(report);
    EXPECT_EQ(report.GpuMemoryFirst, 1024ull * 1024ull);
    EXPECT_EQ(report.GpuMemoryMax, 1024ull * 1024ull);
    EXPECT_EQ(report.GpuMemoryLast, baseline);
    EXPECT_EQ(report.GpuMemoryNetGrowthBytes,
              -static_cast<int64_t>(1024ull * 1024ull));
    EXPECT_EQ(device->FlushDebugMessages(), 0u);
    device->Shutdown();
}

} // namespace
