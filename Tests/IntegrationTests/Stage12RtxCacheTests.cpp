#include <gtest/gtest.h>

#include <cstring>
#include <memory>
#include <vector>

#include "Core/Math/Matrix4x4.h"
#include "Platform/Windows/Win32Window.h"
#include "RHI/D3D12/RayTracing/D3D12RayTracing.h"
#include "RHI/RHICommandQueue.h"
#include "RHI/RHIContext.h"
#include "RHI/RHIDevice.h"
#include "Renderer/Geometry/Mesh.h"
#include "Renderer/Renderer.h"
#include "Renderer/Scene/RenderItem.h"

namespace
{

using namespace Aether;
using namespace Aether::RHI;
using namespace Aether::Renderer;

struct RtxHarness
{
    Win32Window Window;
    std::unique_ptr<RHIDevice> Device;
    std::unique_ptr<RHICommandQueue> Queue;
    std::unique_ptr<RHIRayTracing> RayTracing;
    D3D12BlasCache* Cache = nullptr;

    bool Initialize()
    {
        if (!Window.Initialize(L"AetherEngine OW-007 RTX Cache Test", 320, 240))
        {
            return false;
        }
        Device = RHICreateDevice(RHIBackend::D3D12);
        if (!Device || !Device->IsRayTracingSupported())
        {
            return false;
        }
        Queue = Device->CreateCommandQueue(RHICommandQueueType::Direct);
        RayTracing = Device->CreateRayTracing();
        if (!Queue || !RayTracing)
        {
            return false;
        }
        auto* d3d = dynamic_cast<D3D12RayTracing*>(RayTracing.get());
        Cache = d3d ? d3d->GetBlasCache().get() : nullptr;
        return Cache != nullptr;
    }

    void Shutdown()
    {
        if (Cache) Cache->Clear();
        RayTracing.reset();
        Queue.reset();
        if (Device)
        {
            Device->Shutdown();
            Device.reset();
        }
        Window.Shutdown();
    }

    std::unique_ptr<RHIBuffer> MakeBuffer(
        const void* data, uint64_t size, RHIBufferUsage usage)
    {
        RHIBufferDesc desc{};
        desc.SizeInBytes = (size + 255ULL) & ~255ULL;
        desc.Usage = usage;
        desc.CPUAccessible = true;
        auto buffer = Device->CreateBuffer(desc);
        if (!buffer) return nullptr;
        void* mapped = buffer->Map();
        if (!mapped) return nullptr;
        std::memcpy(mapped, data, static_cast<std::size_t>(size));
        buffer->Unmap();
        return buffer;
    }
};

TEST(Stage12RtxCache, BlasCacheReusesStaticGeometryAcrossScenes)
{
    RtxHarness harness;
    ASSERT_TRUE(harness.Initialize());

    const auto cube = MeshFactory::CreateCube();
    auto vb = harness.MakeBuffer(cube.Vertices.data(),
        cube.Vertices.size() * sizeof(Vertex), RHIBufferUsage::Vertex);
    auto ib = harness.MakeBuffer(cube.Indices.data(),
        cube.Indices.size() * sizeof(uint32_t), RHIBufferUsage::Index);
    ASSERT_NE(vb, nullptr);
    ASSERT_NE(ib, nullptr);

    RHIRayTracingGeometryDesc geometry{};
    geometry.VertexBuffer = vb.get();
    geometry.IndexBuffer = ib.get();
    geometry.VertexCount = static_cast<uint32_t>(cube.Vertices.size());
    geometry.IndexCount = static_cast<uint32_t>(cube.Indices.size());
    geometry.VertexStrideInBytes = Mesh::kVertexStrideInBytes;
    geometry.VertexFormat = RHIFormat::R32G32B32_FLOAT;
    geometry.IndexFormat = RHIFormat::R32_UINT;

    RHIRayTracingInstanceDesc instance{};
    std::memcpy(instance.Transform, Math::Matrix4x4::Identity().Data(),
        sizeof(instance.Transform));
    instance.GeometryIndex = 0;
    instance.InstanceId = 0;

    RHIRayTracingSceneDesc desc;
    desc.Geometries.push_back(geometry);
    desc.Instances.push_back(instance);

    auto first = harness.RayTracing->CreateScene(desc, *harness.Queue);
    ASSERT_NE(first, nullptr);
    EXPECT_EQ(first->GetStats().BlasBuildCount, 1u);
    EXPECT_EQ(first->GetStats().BlasReuseCount, 0u);
    EXPECT_EQ(harness.Cache->GetSize(), 1u);

    // Same geometry, different transform: BLAS must be reused, not rebuilt.
    instance.Transform[12] = 3.0f;
    desc.Instances[0] = instance;
    auto second = harness.RayTracing->CreateScene(desc, *harness.Queue);
    ASSERT_NE(second, nullptr);
    EXPECT_EQ(second->GetStats().BlasBuildCount, 0u);
    EXPECT_EQ(second->GetStats().BlasReuseCount, 1u);
    EXPECT_EQ(harness.Cache->GetSize(), 1u);

    harness.Shutdown();
}

TEST(Stage12RtxCache, UpdateInstancesOnlyChangesTransformsAndRejectsStructureChange)
{
    RtxHarness harness;
    ASSERT_TRUE(harness.Initialize());

    const auto cube = MeshFactory::CreateCube();
    auto vb = harness.MakeBuffer(cube.Vertices.data(),
        cube.Vertices.size() * sizeof(Vertex), RHIBufferUsage::Vertex);
    auto ib = harness.MakeBuffer(cube.Indices.data(),
        cube.Indices.size() * sizeof(uint32_t), RHIBufferUsage::Index);
    ASSERT_NE(vb, nullptr);
    ASSERT_NE(ib, nullptr);

    RHIRayTracingGeometryDesc geometry{};
    geometry.VertexBuffer = vb.get();
    geometry.IndexBuffer = ib.get();
    geometry.VertexCount = static_cast<uint32_t>(cube.Vertices.size());
    geometry.IndexCount = static_cast<uint32_t>(cube.Indices.size());
    geometry.VertexStrideInBytes = Mesh::kVertexStrideInBytes;
    geometry.VertexFormat = RHIFormat::R32G32B32_FLOAT;
    geometry.IndexFormat = RHIFormat::R32_UINT;

    RHIRayTracingInstanceDesc instance{};
    std::memcpy(instance.Transform, Math::Matrix4x4::Identity().Data(),
        sizeof(instance.Transform));
    instance.GeometryIndex = 0;
    instance.InstanceId = 7;

    RHIRayTracingSceneDesc desc;
    desc.Geometries.push_back(geometry);
    desc.Instances.push_back(instance);

    auto scene = harness.RayTracing->CreateScene(desc, *harness.Queue);
    ASSERT_NE(scene, nullptr);

    instance.Transform[12] = 12.5f;
    instance.Transform[13] = -4.0f;
    std::vector<RHIRayTracingInstanceDesc> moved{instance};
    EXPECT_TRUE(scene->UpdateInstances(moved));
    EXPECT_EQ(scene->GetStats().TlasUpdateCount, 1u);
    EXPECT_EQ(scene->GetStats().BlasBuildCount, 1u);
    EXPECT_EQ(scene->GetInstanceCount(), 1u);

    // Structure changes (count or geometry mapping) must be rejected.
    EXPECT_FALSE(scene->UpdateInstances({}));
    instance.GeometryIndex = 1;
    EXPECT_FALSE(scene->UpdateInstances({instance}));
    EXPECT_EQ(scene->GetStats().TlasUpdateCount, 1u);

    harness.Shutdown();
}

TEST(Stage12RtxCache, NewGeometryCreatesNewCacheEntry)
{
    RtxHarness harness;
    ASSERT_TRUE(harness.Initialize());

    const auto cube = MeshFactory::CreateCube();
    const auto sphere = MeshFactory::CreateSphere(0.5f, 12, 8);
    auto cubeVb = harness.MakeBuffer(cube.Vertices.data(),
        cube.Vertices.size() * sizeof(Vertex), RHIBufferUsage::Vertex);
    auto cubeIb = harness.MakeBuffer(cube.Indices.data(),
        cube.Indices.size() * sizeof(uint32_t), RHIBufferUsage::Index);
    auto sphereVb = harness.MakeBuffer(sphere.Vertices.data(),
        sphere.Vertices.size() * sizeof(Vertex), RHIBufferUsage::Vertex);
    auto sphereIb = harness.MakeBuffer(sphere.Indices.data(),
        sphere.Indices.size() * sizeof(uint32_t), RHIBufferUsage::Index);
    ASSERT_NE(cubeVb, nullptr);
    ASSERT_NE(cubeIb, nullptr);
    ASSERT_NE(sphereVb, nullptr);
    ASSERT_NE(sphereIb, nullptr);

    const auto makeGeometry = [](RHIBuffer* vb, RHIBuffer* ib, uint32_t verts, uint32_t indices)
    {
        RHIRayTracingGeometryDesc geo{};
        geo.VertexBuffer = vb;
        geo.IndexBuffer = ib;
        geo.VertexCount = verts;
        geo.IndexCount = indices;
        geo.VertexStrideInBytes = Mesh::kVertexStrideInBytes;
        geo.VertexFormat = RHIFormat::R32G32B32_FLOAT;
        geo.IndexFormat = RHIFormat::R32_UINT;
        return geo;
    };

    RHIRayTracingInstanceDesc instance{};
    std::memcpy(instance.Transform, Math::Matrix4x4::Identity().Data(),
        sizeof(instance.Transform));

    RHIRayTracingSceneDesc firstDesc;
    firstDesc.Geometries.push_back(makeGeometry(cubeVb.get(), cubeIb.get(),
        static_cast<uint32_t>(cube.Vertices.size()), static_cast<uint32_t>(cube.Indices.size())));
    firstDesc.Instances.push_back(instance);
    ASSERT_NE(harness.RayTracing->CreateScene(firstDesc, *harness.Queue), nullptr);
    EXPECT_EQ(harness.Cache->GetSize(), 1u);

    RHIRayTracingSceneDesc secondDesc;
    secondDesc.Geometries.push_back(makeGeometry(cubeVb.get(), cubeIb.get(),
        static_cast<uint32_t>(cube.Vertices.size()), static_cast<uint32_t>(cube.Indices.size())));
    secondDesc.Geometries.push_back(makeGeometry(sphereVb.get(), sphereIb.get(),
        static_cast<uint32_t>(sphere.Vertices.size()), static_cast<uint32_t>(sphere.Indices.size())));
    RHIRayTracingInstanceDesc secondInstance = instance;
    secondInstance.GeometryIndex = 1;
    secondDesc.Instances.push_back(instance);
    secondDesc.Instances.push_back(secondInstance);

    auto second = harness.RayTracing->CreateScene(secondDesc, *harness.Queue);
    ASSERT_NE(second, nullptr);
    EXPECT_EQ(second->GetStats().BlasBuildCount, 1u);
    EXPECT_EQ(second->GetStats().BlasReuseCount, 1u);
    EXPECT_EQ(harness.Cache->GetSize(), 2u);

    harness.Shutdown();
}

TEST(Stage12RtxCache, MovingRenderItemDoesNotRebuildScene)
{
    Win32Window window;
    ASSERT_TRUE(window.Initialize(L"AetherEngine OW-007 Pipeline Cache Test", 320, 240));
    auto device = RHICreateDevice(RHIBackend::D3D12);
    ASSERT_NE(device, nullptr);
    ASSERT_TRUE(device->IsRayTracingSupported());

    RHIContext context;
    ASSERT_TRUE(context.Initialize(*device, window.GetHandle(), 320, 240));
    Aether::Renderer::Renderer renderer;
    ASSERT_TRUE(renderer.Initialize(*device, context, AETHER_BASIC_SHADER_PATH));

    RenderItem item{};
    item.Mesh = &renderer.GetCubeMesh();
    item.Model = Math::Matrix4x4::Identity();
    std::vector<RenderItem> items{item};

    auto& modern = renderer.GetModernPipeline();
    ASSERT_TRUE(modern.UpdateRayTracingScene(items));
    const auto initial = modern.GetRayTracingCacheStats();
    EXPECT_EQ(initial.CreateSceneCount, 1u);
    EXPECT_GT(initial.BlasBuildCount, 0u);

    // Move the item: TLAS must update in place with zero new CreateScene calls.
    items[0].Model.At(3, 0) = 2.5f;
    ASSERT_TRUE(modern.UpdateRayTracingScene(items));
    const auto moved = modern.GetRayTracingCacheStats();
    EXPECT_EQ(moved.CreateSceneCount, initial.CreateSceneCount);
    EXPECT_EQ(moved.BlasBuildCount, initial.BlasBuildCount);
    EXPECT_EQ(moved.TlasUpdateCount, 1u);

    renderer.Shutdown();
    context.Shutdown();
    device->Shutdown();
    window.Shutdown();
}

} // namespace
