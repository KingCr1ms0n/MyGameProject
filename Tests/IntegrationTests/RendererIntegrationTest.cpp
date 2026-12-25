#include <gtest/gtest.h>

#include <algorithm>
#include <cstring>
#include <vector>

#include "Core/Logging/Log.h"
#include "Core/Math/Matrix4x4.h"
#include "Platform/Windows/Win32Window.h"
#include "Renderer/Geometry/Mesh.h"
#include "Renderer/Material/BasicMaterial.h"
#include "Renderer/Renderer.h"
#include "Renderer/Scene/Camera.h"
#include "Renderer/Scene/Transform.h"
#include "Renderer/Shader/ShaderCompiler.h"
#include "RHI/RHICommandList.h"
#include "RHI/RHICommandQueue.h"
#include "RHI/RHIContext.h"
#include "RHI/RHIDescriptor.h"
#include "RHI/RHIDevice.h"
#include "RHI/RHIFence.h"
#include "RHI/RHITexture.h"

namespace
{

using namespace Aether;
using namespace Aether::Math;
using namespace Aether::RHI;
using namespace Aether::Renderer;

struct Pixel
{
    uint8_t R = 0;
    uint8_t G = 0;
    uint8_t B = 0;
    uint8_t A = 0;
};

class PixelImage
{
public:
    PixelImage(std::vector<uint8_t> data, uint32_t rowPitch, uint32_t width, uint32_t height)
        : m_data(std::move(data)), m_rowPitch(rowPitch), m_width(width), m_height(height) {}

    Pixel At(uint32_t x, uint32_t y) const
    {
        const std::size_t offset = static_cast<std::size_t>(y) * m_rowPitch + x * 4;
        return { m_data[offset], m_data[offset + 1], m_data[offset + 2], m_data[offset + 3] };
    }

    uint32_t Width() const { return m_width; }
    uint32_t Height() const { return m_height; }

private:
    std::vector<uint8_t> m_data;
    uint32_t m_rowPitch = 0;
    uint32_t m_width = 0;
    uint32_t m_height = 0;
};

// Offscreen render target + GPU readback helper used to verify actual pixels.
class RenderProbe
{
public:
    RenderProbe(RHIDevice& device, RHICommandQueue& queue, uint32_t width, uint32_t height)
        : m_device(&device), m_queue(&queue), m_width(width), m_height(height)
    {
        m_rowPitch = (width * 4u + 255u) & ~255u;

        RHITextureDesc colorDesc{};
        colorDesc.Width = width;
        colorDesc.Height = height;
        colorDesc.Format = RHIFormat::R8G8B8A8_UNORM;
        colorDesc.Usage = RHITextureUsage::RenderTarget;
        colorDesc.InitialState = RHIResourceState::RenderTarget;
        m_colorTexture = device.CreateTexture(colorDesc);

        RHIDescriptorHeapDesc rtvDesc{};
        rtvDesc.Type = RHIDescriptorHeapType::RTV;
        rtvDesc.Capacity = 1;
        m_rtvHeap = device.CreateDescriptorHeap(rtvDesc);

        RHITextureDesc depthDesc{};
        depthDesc.Width = width;
        depthDesc.Height = height;
        depthDesc.Format = RHIFormat::D32_FLOAT;
        depthDesc.Usage = RHITextureUsage::DepthStencil;
        depthDesc.InitialState = RHIResourceState::DepthWrite;
        m_depthTexture = device.CreateTexture(depthDesc);

        RHIDescriptorHeapDesc dsvDesc{};
        dsvDesc.Type = RHIDescriptorHeapType::DSV;
        dsvDesc.Capacity = 1;
        m_dsvHeap = device.CreateDescriptorHeap(dsvDesc);

        RHIBufferDesc readbackDesc{};
        readbackDesc.SizeInBytes = static_cast<uint64_t>(m_rowPitch) * height;
        readbackDesc.Usage = RHIBufferUsage::CopyDest | RHIBufferUsage::Readback;
        readbackDesc.CPUAccessible = true;
        m_readbackBuffer = device.CreateBuffer(readbackDesc);
        m_uploadFence = device.CreateFence();

        m_rtv = m_rtvHeap ? m_rtvHeap->CreateRenderTargetView(*m_colorTexture, 0) : RHIDescriptorHandle{};
        m_dsv = m_dsvHeap ? m_dsvHeap->CreateDepthStencilView(*m_depthTexture, 0) : RHIDescriptorHandle{};
    }

    bool IsValid() const
    {
        return m_colorTexture && m_rtvHeap && m_depthTexture && m_dsvHeap &&
               m_readbackBuffer && m_uploadFence && m_rtv.Valid && m_dsv.Valid;
    }

    RenderTargetDesc Target() const { return { m_rtv, m_dsv, m_width, m_height }; }

    PixelImage ReadPixels(uint64_t fenceValue)
    {
        auto commandList = m_device->CreateCommandList(RHICommandQueueType::Direct);
        if (!commandList || !commandList->Reset())
        {
            return { {}, m_rowPitch, m_width, m_height };
        }
        commandList->TransitionBarrier(
            *m_colorTexture, RHIResourceState::RenderTarget, RHIResourceState::CopySource);
        commandList->CopyTextureToBuffer(
            *m_colorTexture, *m_readbackBuffer, 0, 0, m_width, m_height);
        commandList->TransitionBarrier(
            *m_colorTexture, RHIResourceState::CopySource, RHIResourceState::RenderTarget);
        if (!commandList->Close())
        {
            m_device->FlushDebugMessages();
            return { {}, m_rowPitch, m_width, m_height };
        }

        m_queue->Execute(*commandList);
        m_queue->Signal(*m_uploadFence, fenceValue);
        m_uploadFence->Wait(fenceValue);

        void* mapped = m_readbackBuffer->Map();
        std::vector<uint8_t> pixels;
        if (mapped)
        {
            const auto* bytes = static_cast<const uint8_t*>(mapped);
            pixels.assign(bytes, bytes + static_cast<std::size_t>(m_rowPitch) * m_height);
            m_readbackBuffer->Unmap();
        }
        return { std::move(pixels), m_rowPitch, m_width, m_height };
    }

private:
    RHIDevice* m_device = nullptr;
    RHICommandQueue* m_queue = nullptr;
    uint32_t m_width = 0;
    uint32_t m_height = 0;
    uint32_t m_rowPitch = 0;
    std::unique_ptr<RHITexture> m_colorTexture;
    std::unique_ptr<RHIDescriptorHeap> m_rtvHeap;
    std::unique_ptr<RHITexture> m_depthTexture;
    std::unique_ptr<RHIDescriptorHeap> m_dsvHeap;
    std::unique_ptr<RHIBuffer> m_readbackBuffer;
    std::unique_ptr<RHIFence> m_uploadFence;
    RHIDescriptorHandle m_rtv;
    RHIDescriptorHandle m_dsv;
};

struct RenderHarness
{
    Win32Window Window;
    std::unique_ptr<RHIDevice> Device;
    RHIContext Context;
    Aether::Renderer::Renderer Stage4Renderer;

    bool Initialize()
    {
        if (!Window.Initialize(L"AetherEngine Stage 4 Render Test", 1280, 720))
        {
            return false;
        }
        Window.Show();
        Device = RHICreateDevice(RHIBackend::D3D12);
        if (!Device || !Context.Initialize(*Device, Window.GetHandle(), 1280, 720))
        {
            return false;
        }
        return Stage4Renderer.Initialize(*Device, Context, AETHER_BASIC_SHADER_PATH);
    }

    void Shutdown()
    {
        Stage4Renderer.Shutdown();
        Context.Shutdown();
        Device.reset();
        Window.Shutdown();
    }
};

uint32_t CountDifferentPixels(const PixelImage& a, const PixelImage& b)
{
    uint32_t differences = 0;
    for (uint32_t y = 0; y < a.Height(); ++y)
    {
        for (uint32_t x = 0; x < a.Width(); ++x)
        {
            const Pixel pa = a.At(x, y);
            const Pixel pb = b.At(x, y);
            if (pa.R != pb.R || pa.G != pb.G || pa.B != pb.B)
            {
                ++differences;
            }
        }
    }
    return differences;
}

RenderItem MakeItem(const Mesh& mesh, const Transform& transform, const Vector4& color)
{
    RenderItem item;
    item.Mesh = &mesh;
    item.Model = transform.GetWorldMatrix();
    item.NormalMatrix = transform.GetNormalMatrix();
    item.BaseColor = color;
    return item;
}

TEST(RendererIntegration, ShaderCompilerAndTriangle)
{
    ShaderCompiler compiler;
    ASSERT_TRUE(compiler.Initialize());
    const ShaderCompileResult vs = compiler.CompileFile(AETHER_BASIC_SHADER_PATH, "VSMain", "vs_6_0");
    const ShaderCompileResult ps = compiler.CompileFile(AETHER_BASIC_SHADER_PATH, "PSMain", "ps_6_0");
    ASSERT_TRUE(vs.Success) << vs.Diagnostics;
    ASSERT_TRUE(ps.Success) << ps.Diagnostics;
    EXPECT_GT(vs.Bytecode.size(), 100u);
    EXPECT_GT(ps.Bytecode.size(), 100u);

    const ShaderCompileResult bad = compiler.CompileSource(
        "float4 BadMain() : SV_TARGET { return undefined_symbol; }", "BadMain", "ps_6_0");
    EXPECT_FALSE(bad.Success);
    EXPECT_FALSE(bad.Diagnostics.empty());

    RenderHarness harness;
    ASSERT_TRUE(harness.Initialize());

    constexpr uint32_t kSize = 128;
    RenderProbe probe(*harness.Device, *harness.Context.GetQueue(), kSize, kSize);
    ASSERT_TRUE(probe.IsValid());

    Camera camera;
    camera.Position = { 0.0f, 0.0f, -3.0f };
    camera.SetAspect(1.0f);
    camera.LookAt(Vector3::Zero());

    Transform transform;
    const std::vector<RenderItem> items = {
        MakeItem(harness.Stage4Renderer.GetTriangleMesh(), transform, { 1.0f, 0.0f, 0.0f, 1.0f })
    };

    constexpr float clearColor[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
    const Vector4 lightDirection{ 0.0f, 0.0f, 1.0f, 0.0f }; // light travels +Z
    harness.Stage4Renderer.RenderFrameToTarget(probe.Target(), camera, items, clearColor, lightDirection);
    const PixelImage image = probe.ReadPixels(harness.Context.GetFrameCount());

    const Pixel center = image.At(64, 64);
    const Pixel corner = image.At(2, 2);
    EXPECT_GT(center.R, 235) << "Triangle center should be lit red";
    EXPECT_LT(center.G, 15);
    EXPECT_LT(center.B, 15);
    EXPECT_EQ(corner.R, 0);
    EXPECT_EQ(corner.G, 0);
    EXPECT_EQ(corner.B, 0);
    EXPECT_EQ(harness.Device->GetDebugErrorCount(), 0u);

    harness.Shutdown();
}

TEST(RendererIntegration, DepthTestAndDrawOrder)
{
    RenderHarness harness;
    ASSERT_TRUE(harness.Initialize());

    constexpr uint32_t kSize = 128;
    RenderProbe probe(*harness.Device, *harness.Context.GetQueue(), kSize, kSize);
    ASSERT_TRUE(probe.IsValid());

    Camera camera;
    camera.Position = { 0.0f, 0.0f, -3.0f };
    camera.SetAspect(1.0f);
    camera.LookAt(Vector3::Zero());

    Transform nearTransform;
    nearTransform.Position = { 0.0f, 0.0f, -0.5f };
    Transform farTransform;
    farTransform.Position = { 0.0f, 0.0f, 1.0f };
    farTransform.Scale = { 2.2f, 2.2f, 1.0f };

    const RenderItem nearRed = MakeItem(
        harness.Stage4Renderer.GetTriangleMesh(), nearTransform, { 1.0f, 0.0f, 0.0f, 1.0f });
    const RenderItem farGreen = MakeItem(
        harness.Stage4Renderer.GetTriangleMesh(), farTransform, { 0.0f, 1.0f, 0.0f, 1.0f });

    constexpr float clearColor[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
    const Vector4 lightDirection{ 0.0f, 0.0f, 1.0f, 0.0f };

    // Far first, near second.
    harness.Stage4Renderer.RenderFrameToTarget(
        probe.Target(), camera, { farGreen, nearRed }, clearColor, lightDirection);
    const PixelImage orderA = probe.ReadPixels(harness.Context.GetFrameCount());
    EXPECT_GT(orderA.At(64, 64).R, 235) << "Near red triangle must win at center";
    EXPECT_LT(orderA.At(64, 64).G, 15);
    EXPECT_GT(orderA.At(64, 16).G, 235) << "Far green triangle must appear above near triangle";

    // Near first, far second: depth test must still keep the near triangle.
    harness.Stage4Renderer.RenderFrameToTarget(
        probe.Target(), camera, { nearRed, farGreen }, clearColor, lightDirection);
    const PixelImage orderB = probe.ReadPixels(harness.Context.GetFrameCount());
    EXPECT_GT(orderB.At(64, 64).R, 235) << "Depth test must reject the farther triangle";
    EXPECT_LT(orderB.At(64, 64).G, 15);
    EXPECT_GT(orderB.At(64, 16).G, 235);

    // A material with depth test disabled proves the difference is depth testing.
    BasicMaterial noDepthMaterial;
    BasicMaterialDesc desc{};
    desc.ColorTargetFormat = RHIFormat::R8G8B8A8_UNORM;
    desc.DepthStencilFormat = RHIFormat::D32_FLOAT;
    desc.DepthTestEnabled = false;
    desc.DepthWriteEnabled = false;
    ASSERT_TRUE(noDepthMaterial.Initialize(
        *harness.Device, harness.Stage4Renderer.GetShaderCompiler(),
        AETHER_BASIC_SHADER_PATH, desc));
    RenderItem farGreenNoDepth = farGreen;
    farGreenNoDepth.Material = &noDepthMaterial;

    harness.Stage4Renderer.RenderFrameToTarget(
        probe.Target(), camera, { nearRed, farGreenNoDepth }, clearColor, lightDirection);
    const PixelImage orderC = probe.ReadPixels(harness.Context.GetFrameCount());
    EXPECT_GT(orderC.At(64, 64).G, 235) << "Without depth test the later draw overwrites center";
    EXPECT_LT(orderC.At(64, 64).R, 15);

    EXPECT_EQ(harness.Device->GetDebugErrorCount(), 0u);
    harness.Shutdown();
}

TEST(RendererIntegration, CubeMultipleObjectsTransformAndCamera)
{
    RenderHarness harness;
    ASSERT_TRUE(harness.Initialize());

    constexpr uint32_t kSize = 128;
    RenderProbe probe(*harness.Device, *harness.Context.GetQueue(), kSize, kSize);
    ASSERT_TRUE(probe.IsValid());

    Camera camera;
    camera.Position = { 0.0f, 0.0f, -5.0f };
    camera.SetAspect(1.0f);
    camera.LookAt(Vector3::Zero());

    Transform leftCube;
    leftCube.Position = { -1.2f, 0.0f, 0.0f };
    Transform rightCube;
    rightCube.Position = { 1.2f, 0.0f, 0.0f };
    Transform bottomTriangle;
    bottomTriangle.Position = { 0.0f, -1.2f, 0.0f };

    constexpr float clearColor[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
    const Vector4 lightDirection{ 0.4f, -0.4f, 0.825f, 0.0f };
    const Mesh& cube = harness.Stage4Renderer.GetCubeMesh();
    const Mesh& triangle = harness.Stage4Renderer.GetTriangleMesh();

    const std::vector<RenderItem> items = {
        MakeItem(cube, leftCube, { 1.0f, 0.0f, 0.0f, 1.0f }),
        MakeItem(cube, rightCube, { 0.0f, 0.0f, 1.0f, 1.0f }),
        MakeItem(triangle, bottomTriangle, { 0.0f, 1.0f, 0.0f, 1.0f })
    };

    harness.Stage4Renderer.RenderFrameToTarget(probe.Target(), camera, items, clearColor, lightDirection);
    const PixelImage initial = probe.ReadPixels(harness.Context.GetFrameCount());

    const Pixel leftBefore = initial.At(26, 64);
    const Pixel rightBefore = initial.At(102, 64);
    const Pixel bottomBefore = initial.At(64, 92);
    EXPECT_GT(leftBefore.R, 40) << "Left cube should be visible and red";
    EXPECT_GT(leftBefore.R, leftBefore.G * 2 + 10);
    EXPECT_GT(rightBefore.B, 40) << "Right cube should be visible and blue";
    EXPECT_GT(rightBefore.B, rightBefore.R * 2 + 10);
    EXPECT_GT(bottomBefore.G, 40) << "Bottom triangle should be visible and green";
    EXPECT_EQ(initial.At(64, 8).R, 0) << "Top center should remain clear";

    // Model transform: move the red cube to the center.
    Transform movedLeftCube = leftCube;
    movedLeftCube.Position = { 0.0f, 0.0f, 0.0f };
    std::vector<RenderItem> movedItems = items;
    movedItems[0] = MakeItem(cube, movedLeftCube, { 1.0f, 0.0f, 0.0f, 1.0f });
    harness.Stage4Renderer.RenderFrameToTarget(probe.Target(), camera, movedItems, clearColor, lightDirection);
    const PixelImage afterMove = probe.ReadPixels(harness.Context.GetFrameCount());
    EXPECT_GT(afterMove.At(64, 64).R, 40) << "Translated cube should cover screen center";
    EXPECT_LT(afterMove.At(26, 64).R, 10) << "Original left location should be clear now";

    // Rotation + non-uniform scale must change shading on visible faces.
    Transform rotatedCube = movedLeftCube;
    rotatedCube.Rotation.Y = 0.6f;
    rotatedCube.Scale = { 1.5f, 1.0f, 1.0f };
    movedItems[0] = MakeItem(cube, rotatedCube, { 1.0f, 0.0f, 0.0f, 1.0f });
    harness.Stage4Renderer.RenderFrameToTarget(probe.Target(), camera, movedItems, clearColor, lightDirection);
    const PixelImage afterRotate = probe.ReadPixels(harness.Context.GetFrameCount());
    EXPECT_NE(afterRotate.At(64, 64).R, afterMove.At(64, 64).R)
        << "Rotation/non-uniform scale should alter lit color via normal matrix";

    // Camera translation must shift the rendered image.
    Camera movedCamera = camera;
    movedCamera.MoveRight(1.5f);
    movedCamera.LookAt(Vector3::Zero());
    harness.Stage4Renderer.RenderFrameToTarget(
        probe.Target(), movedCamera, items, clearColor, lightDirection);
    const PixelImage afterCamera = probe.ReadPixels(harness.Context.GetFrameCount());
    EXPECT_GT(CountDifferentPixels(afterCamera, initial), 100u)
        << "Camera movement must visibly change the rendered image";

    // Multiple frames into the swapchain (on-screen path) with resize.
    constexpr float stageClear[4] = { 0.05f, 0.07f, 0.11f, 1.0f };
    for (int i = 0; i < 4; ++i)
    {
        harness.Stage4Renderer.RenderFrame(camera, items, stageClear, lightDirection);
    }
    ASSERT_TRUE(harness.Context.Resize(960, 540));
    for (int i = 0; i < 4; ++i)
    {
        harness.Stage4Renderer.RenderFrame(camera, items, stageClear, lightDirection);
    }
    harness.Context.WaitForGPU();
    EXPECT_EQ(harness.Device->GetDebugErrorCount(), 0u);

    harness.Shutdown();
}

} // namespace
