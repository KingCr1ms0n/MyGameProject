#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstring>
#include <fstream>
#include <memory>
#include <vector>

#include "Platform/Windows/Win32Window.h"
#include "Renderer/Texture/Texture2D.h"
#include "RHI/RHICommandList.h"
#include "RHI/RHICommandQueue.h"
#include "RHI/RHIDescriptor.h"
#include "RHI/RHIDevice.h"
#include "RHI/RHIFence.h"
#include "RHI/RHIPipeline.h"
#include "RHI/RHITypes.h"
#include "Scene/Component/TerrainComponent.h"

namespace
{

using Aether::RHI::RHIFormat;
using Aether::RHI::RHIResourceState;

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

struct TerrainRenderHarness
{
    Aether::Win32Window Window;
    std::unique_ptr<Aether::RHI::RHIDevice> Device;
    std::unique_ptr<Aether::RHI::RHICommandQueue> Queue;
    std::unique_ptr<Aether::RHI::RHIFence> Fence;
    std::unique_ptr<Aether::RHI::RHIRootSignature> RootSignature;
    std::unique_ptr<Aether::RHI::RHIPipelineState> Pipeline;
    std::unique_ptr<Aether::RHI::RHITexture> RenderTarget;
    std::unique_ptr<Aether::RHI::RHIDescriptorHeap> RtvHeap;
    Aether::RHI::RHIDescriptorHandle Rtv;
    std::unique_ptr<Aether::RHI::RHIBuffer> ConstantBuffer;
    std::unique_ptr<Aether::RHI::RHIBuffer> UploadVertexBuffer;
    std::unique_ptr<Aether::RHI::RHIBuffer> VertexBuffer;
    std::unique_ptr<Aether::RHI::RHIBuffer> Readback;

    bool Initialize()
    {
        if (!Window.Initialize(L"AetherEngine Terrain Layer Blend Test", 64, 64))
        {
            return false;
        }
        Device = Aether::RHI::RHICreateDevice(Aether::RHI::RHIBackend::D3D12);
        if (!Device) return false;
        Queue = Device->CreateCommandQueue(Aether::RHI::RHICommandQueueType::Direct);
        if (!Queue) return false;
        Fence = Device->CreateFence();
        if (!Fence) return false;

        const auto vs = ReadShaderBytecode(AETHER_TERRAIN_BLEND_VS_PATH);
        const auto ps = ReadShaderBytecode(AETHER_TERRAIN_BLEND_PS_PATH);
        if (vs.empty() || ps.empty()) return false;

        Aether::RHI::RHIRootSignatureDesc rootDesc{};
        rootDesc.RootConstantBufferCount = 1;
        Aether::RHI::RHIDescriptorTableDesc srvTable{};
        srvTable.Ranges.push_back({ Aether::RHI::RHIDescriptorType::SRV, 0, 1, 0 });
        srvTable.Visibility = Aether::RHI::RHIShaderVisibility::Pixel;
        rootDesc.Tables.push_back(srvTable);
        rootDesc.StaticSamplers.push_back({ 0, Aether::RHI::RHISamplerFilter::Point });
        RootSignature = Device->CreateRootSignature(rootDesc);
        if (!RootSignature) return false;

        Aether::RHI::RHIGraphicsPipelineDesc pipelineDesc{};
        pipelineDesc.RootSignature = RootSignature.get();
        pipelineDesc.VertexShader = { vs.data(), static_cast<uint32_t>(vs.size()) };
        pipelineDesc.PixelShader = { ps.data(), static_cast<uint32_t>(ps.size()) };
        pipelineDesc.VertexAttributes.push_back(
            { "POSITION", 0, RHIFormat::R32G32B32_FLOAT, 0, 0 });
        pipelineDesc.VertexAttributes.push_back(
            { "TEXCOORD", 0, RHIFormat::R32G32_FLOAT, 0, 12 });
        pipelineDesc.VertexStrideInBytes = 20;
        pipelineDesc.ColorTargetFormat = RHIFormat::R8G8B8A8_UNORM;
        pipelineDesc.DepthTestEnabled = false;
        pipelineDesc.DepthWriteEnabled = false;
        pipelineDesc.CullMode = Aether::RHI::RHICullMode::None;
        Pipeline = Device->CreateGraphicsPipeline(pipelineDesc);
        if (!Pipeline) return false;

        Aether::RHI::RHITextureDesc rtDesc{};
        rtDesc.Width = 4;
        rtDesc.Height = 4;
        rtDesc.Format = RHIFormat::R8G8B8A8_UNORM;
        rtDesc.Usage = Aether::RHI::RHITextureUsage::RenderTarget;
        rtDesc.InitialState = RHIResourceState::RenderTarget;
        RenderTarget = Device->CreateTexture(rtDesc);
        if (!RenderTarget) return false;

        Aether::RHI::RHIDescriptorHeapDesc rtvDesc{};
        rtvDesc.Type = Aether::RHI::RHIDescriptorHeapType::RTV;
        rtvDesc.Capacity = 1;
        RtvHeap = Device->CreateDescriptorHeap(rtvDesc);
        if (!RtvHeap) return false;
        Rtv = RtvHeap->CreateRenderTargetView(*RenderTarget, 0);
        if (!Rtv.Valid) return false;

        const float layerColors[16] = {
            0.20f, 0.80f, 0.10f, 1.0f, // grass
            0.60f, 0.60f, 0.60f, 1.0f, // rock
            0.95f, 0.95f, 0.98f, 1.0f, // snow
            0.90f, 0.80f, 0.50f, 1.0f  // sand
        };
        Aether::RHI::RHIBufferDesc cbDesc{};
        cbDesc.SizeInBytes = sizeof(layerColors);
        cbDesc.Usage = Aether::RHI::RHIBufferUsage::Constant;
        cbDesc.CPUAccessible = true;
        ConstantBuffer = Device->CreateBuffer(cbDesc);
        if (!ConstantBuffer) return false;
        void* cbMapped = ConstantBuffer->Map();
        if (!cbMapped) return false;
        std::memcpy(cbMapped, layerColors, sizeof(layerColors));
        ConstantBuffer->Unmap();

        const float vertices[15] = {
            -1.0f, -1.0f, 0.0f, 0.0f, 0.0f,
             3.0f, -1.0f, 0.0f, 2.0f, 0.0f,
            -1.0f,  3.0f, 0.0f, 0.0f, 2.0f
        };
        Aether::RHI::RHIBufferDesc uploadDesc{};
        uploadDesc.SizeInBytes = sizeof(vertices);
        uploadDesc.Usage = Aether::RHI::RHIBufferUsage::CopySource;
        uploadDesc.CPUAccessible = true;
        UploadVertexBuffer = Device->CreateBuffer(uploadDesc);
        if (!UploadVertexBuffer) return false;
        void* vbMapped = UploadVertexBuffer->Map();
        if (!vbMapped) return false;
        std::memcpy(vbMapped, vertices, sizeof(vertices));
        UploadVertexBuffer->Unmap();

        Aether::RHI::RHIBufferDesc vbDesc{};
        vbDesc.SizeInBytes = sizeof(vertices);
        vbDesc.Usage = Aether::RHI::RHIBufferUsage::Vertex |
                       Aether::RHI::RHIBufferUsage::CopyDest;
        VertexBuffer = Device->CreateBuffer(vbDesc);
        if (!VertexBuffer) return false;

        Aether::RHI::RHIBufferDesc rbDesc{};
        rbDesc.SizeInBytes = 256ull * 4u;
        rbDesc.Usage = Aether::RHI::RHIBufferUsage::Readback;
        rbDesc.CPUAccessible = true;
        Readback = Device->CreateBuffer(rbDesc);
        return Readback != nullptr;
    }

    void Shutdown()
    {
        Readback.reset();
        VertexBuffer.reset();
        UploadVertexBuffer.reset();
        ConstantBuffer.reset();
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

    std::array<uint8_t, 4> RenderWithSplat(Aether::Renderer::Texture2D& splat)
    {
        auto list = Device->CreateCommandList(Aether::RHI::RHICommandQueueType::Direct);
        EXPECT_NE(list, nullptr);
        if (!list->Reset()) return {};

        list->TransitionBarrier(*VertexBuffer, RHIResourceState::Common,
            RHIResourceState::CopyDest);
        list->CopyBuffer(*VertexBuffer, 0, *UploadVertexBuffer, 0,
            sizeof(float) * 15u);
        list->TransitionBarrier(*VertexBuffer, RHIResourceState::CopyDest,
            RHIResourceState::Common);

        list->SetRenderTarget(Rtv);
        list->SetViewport(0.0f, 0.0f, 4.0f, 4.0f);
        list->SetScissorRect(0, 0, 4, 4);
        list->SetPipelineState(*Pipeline);
        list->SetRootSignature(*RootSignature);
        list->SetGraphicsRootConstantBuffer(0, *ConstantBuffer);
        auto& srvHeap = splat.GetSRVHeap();
        list->SetDescriptorHeap(srvHeap);
        list->SetGraphicsRootDescriptorTable(1, srvHeap, 0);
        list->SetVertexBuffer(0, *VertexBuffer);
        list->Draw(3);
        list->TransitionBarrier(*RenderTarget, RHIResourceState::RenderTarget,
            RHIResourceState::CopySource);
        list->CopyTextureToBuffer(*RenderTarget, *Readback, 0, 0, 4, 4);
        list->TransitionBarrier(*RenderTarget, RHIResourceState::CopySource,
            RHIResourceState::RenderTarget);
        if (!list->Close()) return {};

        const uint64_t fenceValue = Fence->GetCompletedValue() + 1;
        Queue->Execute(*list);
        Queue->Signal(*Fence, fenceValue);
        if (!Fence->Wait(fenceValue)) return {};

        const auto* mapped = static_cast<const uint8_t*>(Readback->Map());
        if (!mapped) return {};
        // All 16 pixels use uniform splat weights; sample the first pixel.
        const std::array<uint8_t, 4> pixel = {
            mapped[0], mapped[1], mapped[2], mapped[3]
        };
        for (uint32_t row = 0; row < 4; ++row)
        {
            for (uint32_t col = 0; col < 4; ++col)
            {
                const uint8_t* p = mapped + row * 256u + col * 4u;
                EXPECT_EQ(p[0], pixel[0]);
                EXPECT_EQ(p[1], pixel[1]);
                EXPECT_EQ(p[2], pixel[2]);
            }
        }
        Readback->Unmap();
        return pixel;
    }
};

std::vector<uint8_t> MakeSplatPixels(const std::array<uint8_t, 4>& weights)
{
    std::vector<uint8_t> pixels(4u * 4u * 4u);
    for (std::size_t i = 0; i < 16; ++i)
    {
        std::memcpy(pixels.data() + i * 4u, weights.data(), 4u);
    }
    return pixels;
}

std::array<float, 3> ExpectedLayerBlend(const std::array<uint8_t, 4>& weights)
{
    const float colors[4][3] = {
        { 0.20f, 0.80f, 0.10f },
        { 0.60f, 0.60f, 0.60f },
        { 0.95f, 0.95f, 0.98f },
        { 0.90f, 0.80f, 0.50f }
    };
    const float sum = static_cast<float>(weights[0] + weights[1] +
        weights[2] + weights[3]);
    std::array<float, 3> out = { 0.0f, 0.0f, 0.0f };
    for (uint32_t layer = 0; layer < 4; ++layer)
    {
        const float w = static_cast<float>(weights[layer]) / sum;
        for (uint32_t c = 0; c < 3; ++c)
        {
            out[c] += colors[layer][c] * w;
        }
    }
    return out;
}

TEST(Stage12TerrainRender, SplatmapLayerWeightsProduceDistinctBlendedPixels)
{
    TerrainRenderHarness harness;
    ASSERT_TRUE(harness.Initialize());

    const std::array<uint8_t, 4> grassRock = { 200, 55, 0, 0 };
    const std::array<uint8_t, 4> snowSand = { 0, 0, 150, 105 };

    // Cross-check CPU TerrainComponent layer weights against the GPU splat bytes.
    Aether::Scene::TerrainComponent terrain;
    terrain.Resolution = 5;
    terrain.WorldSize = 4.0f;
    terrain.MinHeight = 0.0f;
    terrain.MaxHeight = 1.0f;
    terrain.QuantizedHeights.assign(25, 0);
    terrain.SplatWeights.assign(25u * 4u, 0);
    for (std::size_t i = 0; i < 25; ++i)
    {
        std::memcpy(terrain.SplatWeights.data() + i * 4u, grassRock.data(), 4u);
    }
    float weights[4] = {};
    ASSERT_EQ(terrain.LayerAt(2.0f, 2.0f, weights, 4), 4u);
    EXPECT_NEAR(weights[0], grassRock[0] / 255.0f, 1e-4f);
    EXPECT_NEAR(weights[1], grassRock[1] / 255.0f, 1e-4f);

    Aether::Renderer::Texture2D splatA;
    const auto pixelsA = MakeSplatPixels(grassRock);
    ASSERT_TRUE(splatA.Initialize(*harness.Device, *harness.Queue, *harness.Fence,
        4, 4, pixelsA.data(), pixelsA.size(), "TerrainSplatA"));
    const auto renderedA = harness.RenderWithSplat(splatA);
    const auto expectedA = ExpectedLayerBlend(grassRock);
    for (uint32_t c = 0; c < 3; ++c)
    {
        EXPECT_NEAR(renderedA[c] / 255.0f, expectedA[c], 0.025f);
    }

    Aether::Renderer::Texture2D splatB;
    const auto pixelsB = MakeSplatPixels(snowSand);
    ASSERT_TRUE(splatB.Initialize(*harness.Device, *harness.Queue, *harness.Fence,
        4, 4, pixelsB.data(), pixelsB.size(), "TerrainSplatB"));
    const auto renderedB = harness.RenderWithSplat(splatB);
    const auto expectedB = ExpectedLayerBlend(snowSand);
    float rgbDistanceSq = 0.0f;
    for (uint32_t c = 0; c < 3; ++c)
    {
        EXPECT_NEAR(renderedB[c] / 255.0f, expectedB[c], 0.025f);
        const float delta = static_cast<float>(renderedA[c]) -
            static_cast<float>(renderedB[c]);
        rgbDistanceSq += delta * delta;
    }
    EXPECT_GT(rgbDistanceSq, 10000.0f);
    EXPECT_EQ(harness.Device->GetDebugErrorCount(), 0u);

    splatB.Shutdown();
    splatA.Shutdown();
    harness.Shutdown();
}

} // namespace
