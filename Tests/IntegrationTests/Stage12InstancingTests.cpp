#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstring>
#include <fstream>
#include <memory>
#include <vector>

#include "Platform/Windows/Win32Window.h"
#include "Renderer/Geometry/Mesh.h"
#include "Renderer/Instancing/IndirectInstanceDrawer.h"
#include "Renderer/Instancing/InstanceBatchBuilder.h"
#include "Renderer/Instancing/InstanceBuffer.h"
#include "Renderer/Optimization/MemoryBudgetManager.h"
#include "RHI/RHICommandList.h"
#include "RHI/RHICommandQueue.h"
#include "RHI/RHIDescriptor.h"
#include "RHI/RHIDevice.h"
#include "RHI/RHIFence.h"
#include "RHI/RHIPipeline.h"
#include "RHI/RHITypes.h"

namespace
{

using Aether::Math::Matrix4x4;
using Aether::Math::Vector4;
using Aether::Renderer::IndirectDrawBinding;
using Aether::Renderer::IndirectDrawCommand;
using Aether::Renderer::IndirectInstanceDrawer;
using Aether::Renderer::InstanceBatchBuilder;
using Aether::Renderer::InstanceBuffer;
using Aether::Renderer::InstanceBufferData;
using Aether::Renderer::MemoryBudgetManager;
using Aether::Renderer::Mesh;
using Aether::Renderer::MeshData;
using Aether::Renderer::MeshFactory;
using Aether::RHI::RHIFormat;
using Aether::RHI::RHIResourceState;

constexpr uint32_t kWidth = 256;
constexpr uint32_t kHeight = 256;
constexpr uint32_t kRowPitch = 1024; // (256 * 4 + 255) & ~255
constexpr uint32_t kStressInstances = 100000u;

std::vector<uint8_t> ReadShaderBytecode(const char* path)
{
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file) return {};
    const auto size = file.tellg();
    if (size <= 0) return {};
    file.seekg(0, std::ios::beg);
    std::vector<uint8_t> bytes(static_cast<std::size_t>(size));
    file.read(reinterpret_cast<char*>(bytes.data()), size);
    return bytes;
}

std::vector<InstanceBufferData> MakeStressInstances(uint32_t count)
{
    std::vector<InstanceBufferData> data;
    data.reserve(count);
    for (uint32_t i = 0; i < count; ++i)
    {
        InstanceBufferData entry{};
        entry.World = Matrix4x4::Translation(static_cast<float>(i % 100u), 0.0f,
            static_cast<float>(i / 100u));
        entry.NormalMatrix = Matrix4x4::Identity();
        entry.BaseColor = Vector4::One();
        entry.Bounds = { static_cast<float>(i % 100u), 0.0f,
            static_cast<float>(i / 100u), 0.5f };
        entry.GroupIndex = 0;
        entry.IndexCount = 3u;
        entry.VertexCount = 3u;
        data.push_back(entry);
    }
    return data;
}

struct InstancingHarness
{
    Aether::Win32Window Window;
    std::unique_ptr<Aether::RHI::RHIDevice> Device;
    std::unique_ptr<Aether::RHI::RHICommandQueue> Queue;
    std::unique_ptr<Aether::RHI::RHIFence> Fence;
    std::unique_ptr<Aether::RHI::RHIRootSignature> RootSignature;
    std::unique_ptr<Aether::RHI::RHIPipelineState> Pipeline;
    std::unique_ptr<Aether::RHI::RHITexture> RenderTarget;
    std::unique_ptr<Aether::RHI::RHITexture> DepthTarget;
    std::unique_ptr<Aether::RHI::RHIDescriptorHeap> RtvHeap;
    std::unique_ptr<Aether::RHI::RHIDescriptorHeap> DsvHeap;
    Aether::RHI::RHIDescriptorHandle Rtv;
    Aether::RHI::RHIDescriptorHandle Dsv;
    std::unique_ptr<Aether::RHI::RHIBuffer> Readback;
    Mesh Triangle;

    bool Initialize()
    {
        if (!Window.Initialize(L"AetherEngine Instancing Stress Test", kWidth, kHeight))
        {
            return false;
        }
        Device = Aether::RHI::RHICreateDevice(Aether::RHI::RHIBackend::D3D12);
        if (!Device) return false;
        Queue = Device->CreateCommandQueue(Aether::RHI::RHICommandQueueType::Direct);
        if (!Queue) return false;
        Fence = Device->CreateFence();
        if (!Fence) return false;

        const auto vs = ReadShaderBytecode(AETHER_INSTANCING_STRESS_VS_PATH);
        const auto ps = ReadShaderBytecode(AETHER_INSTANCING_STRESS_PS_PATH);
        if (vs.empty() || ps.empty()) return false;

        Aether::RHI::RHIRootSignatureDesc rootDesc{};
        RootSignature = Device->CreateRootSignature(rootDesc);
        if (!RootSignature) return false;

        Aether::RHI::RHIGraphicsPipelineDesc pipelineDesc{};
        pipelineDesc.RootSignature = RootSignature.get();
        pipelineDesc.VertexShader = { vs.data(), static_cast<uint32_t>(vs.size()) };
        pipelineDesc.PixelShader = { ps.data(), static_cast<uint32_t>(ps.size()) };
        pipelineDesc.VertexAttributes.push_back(
            { "POSITION", 0, RHIFormat::R32G32B32_FLOAT, 0, 0 });
        pipelineDesc.VertexStrideInBytes = Mesh::kVertexStrideInBytes;
        pipelineDesc.ColorTargetFormat = RHIFormat::R8G8B8A8_UNORM;
        pipelineDesc.DepthStencilFormat = RHIFormat::D32_FLOAT;
        pipelineDesc.CullMode = Aether::RHI::RHICullMode::None;
        Pipeline = Device->CreateGraphicsPipeline(pipelineDesc);
        if (!Pipeline) return false;

        Aether::RHI::RHITextureDesc rtDesc{};
        rtDesc.Width = kWidth;
        rtDesc.Height = kHeight;
        rtDesc.Format = RHIFormat::R8G8B8A8_UNORM;
        rtDesc.Usage = Aether::RHI::RHITextureUsage::RenderTarget;
        rtDesc.InitialState = RHIResourceState::RenderTarget;
        rtDesc.ClearColor = std::array<float, 4>{ 1.0f, 0.0f, 1.0f, 1.0f };
        RenderTarget = Device->CreateTexture(rtDesc);
        if (!RenderTarget) return false;

        Aether::RHI::RHITextureDesc depthDesc{};
        depthDesc.Width = kWidth;
        depthDesc.Height = kHeight;
        depthDesc.Format = RHIFormat::D32_FLOAT;
        depthDesc.Usage = Aether::RHI::RHITextureUsage::DepthStencil;
        depthDesc.InitialState = RHIResourceState::DepthWrite;
        DepthTarget = Device->CreateTexture(depthDesc);
        if (!DepthTarget) return false;

        Aether::RHI::RHIDescriptorHeapDesc rtvDesc{};
        rtvDesc.Type = Aether::RHI::RHIDescriptorHeapType::RTV;
        rtvDesc.Capacity = 1;
        RtvHeap = Device->CreateDescriptorHeap(rtvDesc);
        if (!RtvHeap) return false;
        Rtv = RtvHeap->CreateRenderTargetView(*RenderTarget, 0);
        if (!Rtv.Valid) return false;

        Aether::RHI::RHIDescriptorHeapDesc dsvDesc{};
        dsvDesc.Type = Aether::RHI::RHIDescriptorHeapType::DSV;
        dsvDesc.Capacity = 1;
        DsvHeap = Device->CreateDescriptorHeap(dsvDesc);
        if (!DsvHeap) return false;
        Dsv = DsvHeap->CreateDepthStencilView(*DepthTarget, 0);
        if (!Dsv.Valid) return false;

        Aether::RHI::RHIBufferDesc rbDesc{};
        rbDesc.SizeInBytes = static_cast<uint64_t>(kRowPitch) * kHeight;
        rbDesc.Usage = Aether::RHI::RHIBufferUsage::Readback | Aether::RHI::RHIBufferUsage::CopyDest;
        rbDesc.CPUAccessible = true;
        Readback = Device->CreateBuffer(rbDesc);
        if (!Readback) return false;

        MeshData data = MeshFactory::CreateTriangle();
        return Triangle.Initialize(*Device, *Queue, *Fence, data);
    }

    void Shutdown()
    {
        Triangle.Shutdown();
        Readback.reset();
        Dsv = {};
        DsvHeap.reset();
        DepthTarget.reset();
        Rtv = {};
        RtvHeap.reset();
        RenderTarget.reset();
        Pipeline.reset();
        RootSignature.reset();
        Fence.reset();
        Queue.reset();
        if (Device) Device->Shutdown();
        Device.reset();
        Window.Shutdown();
    }

    std::vector<uint8_t> RenderIndirect(
        IndirectInstanceDrawer& drawer,
        const std::vector<IndirectDrawBinding>& bindings,
        uint64_t& elapsedMilliseconds)
    {
        auto list = Device->CreateCommandList(Aether::RHI::RHICommandQueueType::Direct);
        if (!list || !list->Reset()) return {};
        constexpr float clearColor[4] = { 1.0f, 0.0f, 1.0f, 1.0f };
        list->ClearRenderTarget(Rtv, clearColor);
        list->ClearDepthStencil(Dsv, 1.0f);
        list->SetRenderTarget(Rtv, Dsv);
        list->SetViewport(0.0f, 0.0f, kWidth, kHeight);
        list->SetScissorRect(0, 0, kWidth, kHeight);
        list->SetPipelineState(*Pipeline);
        list->SetRootSignature(*RootSignature);
        drawer.BeginFrame(*list);
        drawer.Execute(*list, bindings, nullptr);
        drawer.EndFrame(*list);
        list->TransitionBarrier(*RenderTarget, RHIResourceState::RenderTarget,
            RHIResourceState::CopySource);
        list->CopyTextureToBuffer(*RenderTarget, *Readback, 0, 0, kWidth, kHeight);
        list->TransitionBarrier(*RenderTarget, RHIResourceState::CopySource,
            RHIResourceState::RenderTarget);
        if (!list->Close()) return {};

        const uint64_t fenceValue = Fence->GetCompletedValue() + 1;
        const auto started = std::chrono::steady_clock::now();
        Queue->Execute(*list);
        Queue->Signal(*Fence, fenceValue);
        if (!Fence->Wait(fenceValue)) return {};
        elapsedMilliseconds = static_cast<uint64_t>(
            std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() - started).count());

        const auto* mapped = static_cast<const uint8_t*>(Readback->Map());
        if (!mapped) return {};
        std::vector<uint8_t> rgba(static_cast<std::size_t>(kWidth) * kHeight * 4u);
        for (uint32_t row = 0; row < kHeight; ++row)
        {
            std::memcpy(rgba.data() + static_cast<std::size_t>(row) * kWidth * 4u,
                mapped + static_cast<std::size_t>(row) * kRowPitch, kWidth * 4u);
        }
        Readback->Unmap();
        return rgba;
    }
};

TEST(Stage12InstancingTests, GenericInstanceBufferAndIndirectDrawAt100kInstances)
{
    InstancingHarness harness;
    ASSERT_TRUE(harness.Initialize());

    MemoryBudgetManager budget;
    InstanceBuffer instanceBuffer;
    ASSERT_TRUE(instanceBuffer.Initialize(*harness.Device, &budget, "Instancing.InstanceBuffer"));

    const auto instances = MakeStressInstances(kStressInstances);
    const auto started = std::chrono::steady_clock::now();
    ASSERT_TRUE(instanceBuffer.EnsureCapacity(kStressInstances));
    ASSERT_TRUE(instanceBuffer.Upload(instances));
    const auto uploadMs = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - started).count();
    EXPECT_EQ(instanceBuffer.GetCapacity(), kStressInstances);
    EXPECT_EQ(instanceBuffer.GetInstanceCount(), kStressInstances);
    EXPECT_EQ(instanceBuffer.GetGpuBytes(),
        static_cast<uint64_t>(kStressInstances) * sizeof(InstanceBufferData));
    budget.Evaluate({});
    EXPECT_EQ(budget.GetStats().TrackedBytes, instanceBuffer.GetGpuBytes());
    EXPECT_LT(uploadMs, 2000);

    IndirectInstanceDrawer drawer;
    ASSERT_TRUE(drawer.Initialize(*harness.Device, 1u, kStressInstances,
        &budget, "Instancing.IndirectArgs"));
    std::vector<IndirectDrawCommand> commands = { {} };
    commands[0].IndexCountPerInstance = harness.Triangle.GetIndexCount();
    commands[0].InstanceCount = kStressInstances;
    ASSERT_TRUE(drawer.UploadCommands(commands));
    budget.Evaluate({});
    EXPECT_EQ(budget.GetStats().TrackedBytes,
        instanceBuffer.GetGpuBytes() + drawer.GetGpuBytes());
    EXPECT_LE(budget.GetStats().TrackedBytes, 32ull * 1024ull * 1024ull);

    const std::vector<IndirectDrawBinding> bindings = { { &harness.Triangle, 0u, 0u, 1u, false } };
    uint64_t frameMs = 0;
    const auto rgba = harness.RenderIndirect(drawer, bindings, frameMs);
    ASSERT_EQ(rgba.size(), static_cast<std::size_t>(kWidth) * kHeight * 4u);
    EXPECT_LT(frameMs, 2000u);

    uint32_t coveredPixels = 0;
    for (std::size_t i = 0; i < rgba.size(); i += 4u)
    {
        if (!(rgba[i] == 255 && rgba[i + 1] == 0 && rgba[i + 2] == 255))
        {
            ++coveredPixels;
        }
    }
    EXPECT_GT(coveredPixels, 6000u);
    EXPECT_EQ(harness.Device->GetDebugErrorCount(), 0u);

    drawer.Shutdown();
    instanceBuffer.Shutdown();
    harness.Shutdown();
}

} // namespace
