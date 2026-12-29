#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <memory>
#include <vector>

#include "Core/Imaging/ImageDiff.h"
#include "Core/Math/MathUtils.h"
#include "Gameplay/Character/CharacterController.h"
#include "Physics/PhysicsWorld.h"
#include "Platform/Windows/Win32Window.h"
#include "Renderer/Scene/Camera.h"
#include "Renderer/Shader/ShaderCompiler.h"
#include "Resource/Import/ImageCodec.h"
#include "RHI/RHICommandList.h"
#include "RHI/RHICommandQueue.h"
#include "RHI/RHIDescriptor.h"
#include "RHI/RHIDevice.h"
#include "RHI/RHIFence.h"
#include "RHI/RHIPipeline.h"
#include "RHI/RHITypes.h"
#include "Scene/Component/CharacterComponent.h"
#include "Scene/Component/PhysicsComponent.h"
#include "Scene/Component/TransformComponent.h"
#include "Scene/World.h"
#include "World/Terrain/ITerrainQuery.h"

namespace
{

using Aether::Math::Matrix4x4;
using Aether::Math::Vector3;
using Aether::RHI::RHIFormat;
using Aether::RHI::RHIResourceState;
using Aether::World::ITerrainQuery;

constexpr uint32_t kWidth = 320;
constexpr uint32_t kHeight = 240;
constexpr uint32_t kRowPitch = 1280; // (320 * 4 + 255) & ~255

const std::filesystem::path GoldenPath()
{
#ifdef AETHER_BASELINE_DIR
    return std::filesystem::path(AETHER_BASELINE_DIR) / "CharacterGolden.png";
#else
    return std::filesystem::path("Tests/Baselines/CharacterGolden.png");
#endif
}

class HillTerrain final : public ITerrainQuery
{
public:
    float HeightAt(float x, float z) const noexcept override
    {
        return 1.6f * std::sin(x * 0.055f) +
               2.1f * std::cos(z * 0.045f) +
               0.02f * x;
    }
    Vector3 NormalAt(float x, float z) const noexcept override
    {
        const float step = 0.25f;
        const float dhdx = (HeightAt(x + step, z) - HeightAt(x - step, z)) / (2.0f * step);
        const float dhdz = (HeightAt(x, z + step) - HeightAt(x, z - step)) / (2.0f * step);
        return Vector3{ -dhdx, 1.0f, -dhdz }.Normalize();
    }
    uint32_t LayerAt(float, float, float* outWeights, uint32_t maxLayers) const noexcept override
    {
        const uint32_t count = std::min(4u, maxLayers);
        if (outWeights)
        {
            for (uint32_t i = 0; i < count; ++i) outWeights[i] = 1.0f / count;
        }
        return count;
    }
    bool HasTerrain() const noexcept override { return true; }
};

struct ProbeVertex
{
    Vector3 Position;
    Vector3 Normal;
};
static_assert(sizeof(ProbeVertex) == 24, "ProbeVertex layout mismatch");

struct MeshBuffers
{
    std::unique_ptr<Aether::RHI::RHIBuffer> Vertices;
    std::unique_ptr<Aether::RHI::RHIBuffer> Indices;
    uint32_t IndexCount = 0;
};

struct CharacterHarness
{
    Aether::Win32Window Window;
    std::unique_ptr<Aether::RHI::RHIDevice> Device;
    std::unique_ptr<Aether::RHI::RHICommandQueue> Queue;
    std::unique_ptr<Aether::RHI::RHIFence> Fence;
    Aether::Renderer::ShaderCompiler Compiler;
    std::unique_ptr<Aether::RHI::RHIRootSignature> Root;
    std::unique_ptr<Aether::RHI::RHIPipelineState> Pipeline;
    // One constant buffer per draw slot: reusing a single CBV across draws in
    // the same command list would make all draws see the last written tint.
    std::array<std::unique_ptr<Aether::RHI::RHIBuffer>, 3> Constants;
    MeshBuffers Terrain;
    MeshBuffers Wall;
    std::unique_ptr<Aether::RHI::RHITexture> RenderTarget;
    std::unique_ptr<Aether::RHI::RHITexture> DepthTarget;
    std::unique_ptr<Aether::RHI::RHIDescriptorHeap> RtvHeap;
    std::unique_ptr<Aether::RHI::RHIDescriptorHeap> DsvHeap;
    Aether::RHI::RHIDescriptorHandle Rtv;
    Aether::RHI::RHIDescriptorHandle Dsv;
    std::unique_ptr<Aether::RHI::RHIBuffer> Readback;

    bool Initialize()
    {
        if (!Window.Initialize(L"AetherEngine Character Regression", kWidth, kHeight))
        {
            return false;
        }
        Device = Aether::RHI::RHICreateDevice(Aether::RHI::RHIBackend::D3D12);
        if (!Device) return false;
        Queue = Device->CreateCommandQueue(Aether::RHI::RHICommandQueueType::Direct);
        Fence = Device->CreateFence();
        if (!Queue || !Fence) return false;
        if (!Compiler.Initialize()) return false;

        const auto vs = Compiler.CompileFile(
            AETHER_CHARACTER_PROBE_SHADER_PATH, "VSMain", "vs_6_0");
        const auto ps = Compiler.CompileFile(
            AETHER_CHARACTER_PROBE_SHADER_PATH, "PSMain", "ps_6_0");
        if (vs.Bytecode.empty() || ps.Bytecode.empty()) return false;
        Aether::RHI::RHIRootSignatureDesc rootDesc{};
        rootDesc.RootConstantBufferCount = 1;
        Root = Device->CreateRootSignature(rootDesc);
        if (!Root) return false;
        Aether::RHI::RHIGraphicsPipelineDesc pipelineDesc{};
        pipelineDesc.RootSignature = Root.get();
        pipelineDesc.VertexShader = { vs.Bytecode.data(), static_cast<uint32_t>(vs.Bytecode.size()) };
        pipelineDesc.PixelShader = { ps.Bytecode.data(), static_cast<uint32_t>(ps.Bytecode.size()) };
        pipelineDesc.VertexAttributes = {
            { "POSITION", 0, RHIFormat::R32G32B32_FLOAT, 0, 0 },
            { "NORMAL",   0, RHIFormat::R32G32B32_FLOAT, 0, 12 }
        };
        pipelineDesc.VertexStrideInBytes = sizeof(ProbeVertex);
        pipelineDesc.ColorTargetFormat = RHIFormat::R8G8B8A8_UNORM;
        pipelineDesc.DepthStencilFormat = RHIFormat::D32_FLOAT;
        pipelineDesc.CullMode = Aether::RHI::RHICullMode::None;
        pipelineDesc.DepthTestEnabled = true;
        pipelineDesc.DepthWriteEnabled = true;
        Pipeline = Device->CreateGraphicsPipeline(pipelineDesc);
        if (!Pipeline) return false;

        for (uint32_t i = 0; i < Constants.size(); ++i)
        {
            Aether::RHI::RHIBufferDesc cbDesc{};
            cbDesc.SizeInBytes = 80;
            cbDesc.Usage = Aether::RHI::RHIBufferUsage::Constant;
            cbDesc.CPUAccessible = true;
            cbDesc.DebugName = "OW016CharacterProbeConstants";
            Constants[i] = Device->CreateBuffer(cbDesc);
            if (!Constants[i]) return false;
        }

        if (!BuildTerrain(Terrain)) return false;
        if (!BuildWall(Wall, { 3.0f, 2.5f, 0.15f })) return false;

        Aether::RHI::RHITextureDesc colorDesc{};
        colorDesc.Width = kWidth;
        colorDesc.Height = kHeight;
        colorDesc.Format = RHIFormat::R8G8B8A8_UNORM;
        colorDesc.Usage = Aether::RHI::RHITextureUsage::RenderTarget;
        colorDesc.InitialState = RHIResourceState::RenderTarget;
        colorDesc.ClearColor = std::array<float, 4>{ 0.05f, 0.08f, 0.12f, 1.0f };
        RenderTarget = Device->CreateTexture(colorDesc);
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
        rbDesc.Usage = Aether::RHI::RHIBufferUsage::Readback |
                       Aether::RHI::RHIBufferUsage::CopyDest;
        rbDesc.CPUAccessible = true;
        Readback = Device->CreateBuffer(rbDesc);
        return Readback != nullptr;
    }

    bool UploadMesh(MeshBuffers& target, const std::vector<ProbeVertex>& vertices,
        const std::vector<uint32_t>& indices, const char* name)
    {
        Aether::RHI::RHIBufferDesc vbDesc{};
        vbDesc.SizeInBytes = static_cast<uint64_t>(vertices.size()) * sizeof(ProbeVertex);
        vbDesc.Usage = Aether::RHI::RHIBufferUsage::Vertex;
        vbDesc.CPUAccessible = true;
        vbDesc.DebugName = name;
        target.Vertices = Device->CreateBuffer(vbDesc);
        void* vbMapped = target.Vertices ? target.Vertices->Map() : nullptr;
        if (!vbMapped) return false;
        std::memcpy(vbMapped, vertices.data(),
            static_cast<std::size_t>(vertices.size()) * sizeof(ProbeVertex));
        target.Vertices->Unmap();

        Aether::RHI::RHIBufferDesc ibDesc{};
        ibDesc.SizeInBytes = static_cast<uint64_t>(indices.size()) * sizeof(uint32_t);
        ibDesc.Usage = Aether::RHI::RHIBufferUsage::Index;
        ibDesc.CPUAccessible = true;
        target.Indices = Device->CreateBuffer(ibDesc);
        void* ibMapped = target.Indices ? target.Indices->Map() : nullptr;
        if (!ibMapped) return false;
        std::memcpy(ibMapped, indices.data(),
            static_cast<std::size_t>(indices.size()) * sizeof(uint32_t));
        target.Indices->Unmap();
        target.IndexCount = static_cast<uint32_t>(indices.size());
        return true;
    }

    bool BuildTerrain(MeshBuffers& mesh)
    {
        constexpr uint32_t kGrid = 64u;
        constexpr uint32_t kStride = kGrid + 1u;
        HillTerrain terrain;
        std::vector<ProbeVertex> vertices;
        vertices.reserve(static_cast<std::size_t>(kStride) * kStride);
        for (uint32_t j = 0; j < kStride; ++j)
        {
            const float z = static_cast<float>(j) / kGrid * 128.0f;
            for (uint32_t i = 0; i < kStride; ++i)
            {
                const float x = static_cast<float>(i) / kGrid * 128.0f;
                vertices.push_back({ { x, terrain.HeightAt(x, z), z },
                                     terrain.NormalAt(x, z) });
            }
        }
        std::vector<uint32_t> indices;
        indices.reserve(static_cast<std::size_t>(kGrid) * kGrid * 6u);
        for (uint32_t j = 0; j < kGrid; ++j)
        {
            for (uint32_t i = 0; i < kGrid; ++i)
            {
                const uint32_t i00 = j * kStride + i;
                const uint32_t i10 = (j + 1u) * kStride + i;
                const uint32_t i01 = j * kStride + i + 1u;
                const uint32_t i11 = (j + 1u) * kStride + i + 1u;
                indices.push_back(i00); indices.push_back(i10); indices.push_back(i01);
                indices.push_back(i01); indices.push_back(i10); indices.push_back(i11);
            }
        }
        return UploadMesh(mesh, vertices, indices, "OW016TerrainVertices");
    }

    static std::vector<ProbeVertex> BuildCapsuleVertices(
        const Vector3& feet, float radius, float halfHeight)
    {
        struct ProfilePoint { float Y, Radius, NormalY, NormalRadial; };
        std::vector<ProfilePoint> profile;
        constexpr int kHemisphereSteps = 6;
        for (int i = 0; i <= kHemisphereSteps; ++i)
        {
            const float phi = Aether::Math::kHalfPi * i / kHemisphereSteps;
            profile.push_back({ halfHeight + radius * std::cos(phi),
                radius * std::sin(phi), std::cos(phi), std::sin(phi) });
        }
        profile.push_back({ -halfHeight, radius, 0.0f, 1.0f });
        for (int i = 1; i <= kHemisphereSteps; ++i)
        {
            const float phi = Aether::Math::kHalfPi +
                Aether::Math::kHalfPi * i / kHemisphereSteps;
            profile.push_back({ -halfHeight + radius * std::cos(phi),
                radius * std::sin(phi), std::cos(phi), std::sin(phi) });
        }
        constexpr uint32_t kSegments = 16u;
        const float yOffset = halfHeight + radius;
        std::vector<ProbeVertex> vertices;
        vertices.reserve(profile.size() * (kSegments + 1u));
        for (const auto& p : profile)
        {
            for (uint32_t s = 0; s <= kSegments; ++s)
            {
                const float theta = Aether::Math::kTwoPi * s / kSegments;
                const float ct = std::cos(theta), st = std::sin(theta);
                vertices.push_back({
                    { feet.X + radius * ct * (p.Radius / radius),
                      feet.Y + yOffset + p.Y,
                      feet.Z + radius * st * (p.Radius / radius) },
                    { ct * p.NormalRadial, p.NormalY, st * p.NormalRadial }
                });
            }
        }
        return vertices;
    }

    bool BuildWall(MeshBuffers& mesh, const Vector3& halfExtents)
    {
        constexpr uint32_t kSegments = 4u;
        const std::array<Vector3, kSegments> corners = {{
            { -halfExtents.X, -halfExtents.Y, -halfExtents.Z },
            {  halfExtents.X, -halfExtents.Y, -halfExtents.Z },
            {  halfExtents.X,  halfExtents.Y, -halfExtents.Z },
            { -halfExtents.X,  halfExtents.Y, -halfExtents.Z }
        }};
        const std::array<Vector3, 6> normals = {{
            { 0.0f, 0.0f, -1.0f }, { 0.0f, 0.0f, 1.0f },
            { -1.0f, 0.0f, 0.0f }, { 1.0f, 0.0f, 0.0f },
            { 0.0f, 1.0f, 0.0f }, { 0.0f, -1.0f, 0.0f }
        }};
        std::vector<ProbeVertex> vertices;
        std::vector<uint32_t> indices;
        for (const Vector3& normal : normals)
        {
            const uint32_t base = static_cast<uint32_t>(vertices.size());
            for (uint32_t i = 0; i < kSegments; ++i)
            {
                Vector3 p = corners[i];
                if (normal.Z > 0.0f) p.Z = -p.Z;
                else if (normal.X < 0.0f || normal.X > 0.0f)
                {
                    const float x = normal.X > 0.0f ? halfExtents.X : -halfExtents.X;
                    p = { x, corners[i].Y,
                        i == 0 || i == 3 ? -halfExtents.Z : halfExtents.Z };
                }
                else if (normal.Y > 0.0f) p.Y = halfExtents.Y;
                else p.Y = -halfExtents.Y;
                vertices.push_back({ p, normal });
            }
            indices.push_back(base); indices.push_back(base + 1); indices.push_back(base + 2);
            indices.push_back(base); indices.push_back(base + 2); indices.push_back(base + 3);
        }
        return UploadMesh(mesh, vertices, indices, "OW016WallVertices");
    }

    void Shutdown()
    {
        Compiler.Shutdown();
        Readback.reset();
        Dsv = {};
        DsvHeap.reset();
        Rtv = {};
        RtvHeap.reset();
        DepthTarget.reset();
        RenderTarget.reset();
        Wall.Indices.reset(); Wall.Vertices.reset();
        Terrain.Indices.reset(); Terrain.Vertices.reset();
        for (auto& cb : Constants) cb.reset();
        Pipeline.reset();
        Root.reset();
        Fence.reset();
        Queue.reset();
        if (Device) Device->Shutdown();
        Device.reset();
        Window.Shutdown();
    }

    std::vector<uint8_t> Render(
        const Matrix4x4& viewProjection,
        const Vector3& characterFeet,
        bool includeCharacter,
        bool includeWall,
        const Vector3& wallCenter,
        float capsuleScale = 1.0f)
    {
        struct ProbeConstants
        {
            Matrix4x4 ViewProjection;
            std::array<float, 4> Tint;
        };
        // Keep transient GPU buffers alive until the fence has completed.
        MeshBuffers characterMesh;
        MeshBuffers shiftedWall;
        const auto setConstants = [&](uint32_t slot, const std::array<float, 4>& tint)
        {
            ProbeConstants constants{ viewProjection, tint };
            void* mapped = Constants[slot]->Map();
            if (!mapped) return false;
            std::memcpy(mapped, &constants, sizeof(constants));
            Constants[slot]->Unmap();
            return true;
        };

        if (includeCharacter)
        {
            const auto vertices = BuildCapsuleVertices(
                characterFeet, 0.35f * capsuleScale, 0.85f * capsuleScale);
            std::vector<uint32_t> indices;
            constexpr uint32_t kSegments = 16u;
            for (std::size_t ring = 0; ring + 1 < vertices.size() / (kSegments + 1u); ++ring)
            {
                for (uint32_t s = 0; s < kSegments; ++s)
                {
                    const uint32_t a = static_cast<uint32_t>(ring * (kSegments + 1u) + s);
                    const uint32_t b = a + kSegments + 1u;
                    indices.push_back(a); indices.push_back(b); indices.push_back(a + 1);
                    indices.push_back(a + 1); indices.push_back(b); indices.push_back(b + 1);
                }
            }
            if (!UploadMesh(characterMesh, vertices, indices, "OW016CharacterVertices"))
            {
                return {};
            }
        }
        if (includeWall)
        {
            // Wall mesh is centered at origin; translate by re-uploading shifted vertices.
            std::vector<ProbeVertex> vertices;
            void* mapped = Wall.Vertices->Map();
            if (!mapped) return {};
            const auto* src = static_cast<const ProbeVertex*>(mapped);
            const auto* end = src + Wall.Vertices->GetSizeInBytes() / sizeof(ProbeVertex);
            vertices.assign(src, end);
            Wall.Vertices->Unmap();
            for (ProbeVertex& v : vertices)
            {
                v.Position += wallCenter;
            }
            std::vector<uint32_t> indices;
            mapped = Wall.Indices->Map();
            if (!mapped) return {};
            const auto* idx = static_cast<const uint32_t*>(mapped);
            indices.assign(idx, idx + Wall.IndexCount);
            Wall.Indices->Unmap();
            if (!UploadMesh(shiftedWall, vertices, indices, "OW016ShiftedWallVertices"))
            {
                return {};
            }
        }

        auto list = Device->CreateCommandList(Aether::RHI::RHICommandQueueType::Direct);
        if (!list || !list->Reset()) return {};
        list->SetViewport(0.0f, 0.0f, kWidth, kHeight);
        list->SetScissorRect(0, 0, kWidth, kHeight);
        constexpr float clearColor[4] = { 0.05f, 0.08f, 0.12f, 1.0f };
        list->SetRenderTarget(Rtv, Dsv);
        list->ClearRenderTarget(Rtv, clearColor);
        list->ClearDepthStencil(Dsv, 1.0f);
        list->SetPipelineState(*Pipeline);
        list->SetRootSignature(*Root);

        const auto drawMesh = [&](const MeshBuffers& mesh, uint32_t slot,
            const std::array<float, 4>& tint)
        {
            if (!setConstants(slot, tint)) return;
            list->SetGraphicsRootConstantBuffer(0, *Constants[slot]);
            list->SetVertexBuffer(0, *mesh.Vertices);
            list->SetIndexBuffer(*mesh.Indices, 0, RHIFormat::R32_UINT);
            list->DrawIndexed(mesh.IndexCount, 1);
        };
        drawMesh(Terrain, 0u, { 0.30f, 0.78f, 0.42f, 1.0f });
        if (includeWall)
        {
            drawMesh(shiftedWall, 1u, { 0.58f, 0.56f, 0.66f, 1.0f });
        }
        if (includeCharacter)
        {
            drawMesh(characterMesh, 2u, { 0.95f, 0.34f, 0.20f, 1.0f });
        }

        list->TransitionBarrier(*RenderTarget, RHIResourceState::RenderTarget,
            RHIResourceState::CopySource);
        list->CopyTextureToBuffer(*RenderTarget, *Readback, 0, 0, kWidth, kHeight);
        list->TransitionBarrier(*RenderTarget, RHIResourceState::CopySource,
            RHIResourceState::RenderTarget);
        if (!list->Close()) return {};

        const uint64_t fenceValue = Fence->GetCompletedValue() + 1;
        Queue->Execute(*list);
        Queue->Signal(*Fence, fenceValue);
        if (!Fence->Wait(fenceValue)) return {};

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

struct CharacterCase
{
    const char* Name;
    float CameraDistance = 4.2f;
    float StartX = 32.0f;
    float StartZ = 32.0f;
    float LookPitch = -0.18f;
    float CapsuleScale = 1.0f;
    bool Wall = false;
};

struct CaseResult
{
    std::vector<uint8_t> Rgba;
    Vector3 Feet;
    Vector3 Camera;
    float CameraDistance = 0.0f;
    bool Grounded = false;
};

CaseResult RunCase(CharacterHarness& harness, const CharacterCase& item)
{
    HillTerrain terrain;
    Aether::Physics::PhysicsWorld physics;
    EXPECT_TRUE(physics.Initialize());
    Aether::Scene::World world;
    const Vector3 startFeet{
        item.StartX, terrain.HeightAt(item.StartX, item.StartZ), item.StartZ };
    const Vector3 wallCenter{
        startFeet.X, startFeet.Y + 1.0f, startFeet.Z - 1.5f };
    if (item.Wall)
    {
        Aether::Scene::Entity wall = world.CreateEntity("CameraWall");
        Aether::Scene::TransformComponent transform;
        transform.Position = wallCenter;
        transform.RefreshLocal();
        world.AddComponent<Aether::Scene::TransformComponent>(wall.GetId(), transform);
        Aether::Scene::PhysicsComponent body;
        body.Shape = Aether::Scene::PhysicsComponent::ShapeType::Box;
        body.Motion = Aether::Scene::PhysicsComponent::MotionType::Static;
        body.HalfExtents = { 3.0f, 2.5f, 0.15f };
        body.Layer = 0;
        world.AddComponent<Aether::Scene::PhysicsComponent>(wall.GetId(), body);
        EXPECT_TRUE(physics.SyncWorld(world));
    }

    Aether::Scene::CharacterComponent config;
    config.Mode = Aether::Scene::CharacterComponent::ControlMode::Character;
    config.CameraDistance = item.CameraDistance;
    config.EyeHeight = 1.55f;
    config.CameraHeight = 1.80f;
    Aether::Gameplay::CharacterController controller(physics);
    EXPECT_TRUE(controller.Initialize(config, startFeet, &terrain));
    controller.SetLook(0.25f, item.LookPitch);

    Aether::Renderer::Camera camera;
    camera.FovY = Aether::Math::kPi / 3.2f;
    camera.Aspect = static_cast<float>(kWidth) / static_cast<float>(kHeight);
    camera.NearZ = 0.1f;
    camera.FarZ = 300.0f;
    Aether::Gameplay::CharacterInput input;
    input.MoveDirection = { 0.0f, 0.0f, 1.0f };
    for (int i = 0; i < 20; ++i)
    {
        controller.Update(1.0f / 60.0f, input, camera);
    }
    const auto snapshot = controller.GetSnapshot();
    CaseResult result;
    result.Feet = snapshot.FeetPosition;
    result.Camera = camera.Position;
    result.Grounded = snapshot.Grounded;
    const Vector3 pivot = result.Feet + Vector3(0.0f, config.EyeHeight, 0.0f);
    result.CameraDistance = (result.Camera - pivot).Length();
    result.Rgba = harness.Render(camera.GetViewProjectionMatrix(), result.Feet,
        true, item.Wall, wallCenter, item.CapsuleScale);

    controller.Shutdown();
    physics.Shutdown();
    world.Clear();
    return result;
}

TEST(Stage12CharacterRender, ThirdPersonCharacterFollowsTerrainAndMatchesGolden)
{
    CharacterHarness harness;
    ASSERT_TRUE(harness.Initialize());

    const CharacterCase baseline{ "baseline", 4.2f, 32.0f, 32.0f, -0.18f, 1.0f, false };
    const CaseResult base = RunCase(harness, baseline);
    ASSERT_EQ(base.Rgba.size(), static_cast<std::size_t>(kWidth) * kHeight * 4u);
    EXPECT_TRUE(base.Grounded);
    EXPECT_GT(base.Feet.Z, baseline.StartZ + 0.5f);
    EXPECT_NEAR(base.Feet.Y,
        HillTerrain{}.HeightAt(base.Feet.X, base.Feet.Z), 0.05f);
    EXPECT_NEAR(base.CameraDistance, baseline.CameraDistance, 0.1f);

    // The character capsule must be visible in the third-person render.
    uint32_t characterPixels = 0;
    uint32_t terrainPixels = 0;
    for (std::size_t i = 0; i < base.Rgba.size(); i += 4u)
    {
        const int r = base.Rgba[i], g = base.Rgba[i + 1], b = base.Rgba[i + 2];
        if (r > g + 40 && r > b + 60) ++characterPixels;
        if (g > r + 25 && g > b + 20) ++terrainPixels;
    }
    EXPECT_GT(characterPixels, 120u);
    EXPECT_GT(terrainPixels, 10000u);

    const auto path = GoldenPath();
    char* envValue = nullptr;
    _dupenv_s(&envValue, nullptr, "AETHER_CAPTURE_CHARACTER_GOLDEN");
    const bool captureGolden = envValue != nullptr;
    std::free(envValue);
    if (captureGolden)
    {
        ASSERT_TRUE(Aether::Resource::SavePngRGBA8(
            path, kWidth, kHeight, base.Rgba.data()));
        std::cout << "[CharacterGolden] Captured " << path.string() << std::endl;
    }
    const auto golden = Aether::Resource::LoadPngRGBA8(path);
    ASSERT_TRUE(golden.Valid()) << "Missing CharacterGolden.png: " << path.string();
    const Aether::Imaging::ImageDiffTolerance tolerance;
    const auto baselineMetrics = Aether::Imaging::ComputeImageDiff(
        base.Rgba.data(), kWidth * 4u, golden.Pixels.data(), golden.Width * 4u,
        kWidth, kHeight);
    EXPECT_TRUE(Aether::Imaging::IsWithinTolerance(baselineMetrics, tolerance))
        << Aether::Imaging::FormatImageDiff(baselineMetrics, tolerance);

    const std::vector<CharacterCase> perturbations = {
        { "CameraDistanceHalved",  2.0f, 32.0f, 32.0f, -0.18f, 1.0f, false },
        { "CharacterCapsuleScaled", 4.2f, 32.0f, 32.0f, -0.18f, 1.8f, false },
        { "CameraPitchRaised",     4.2f, 32.0f, 32.0f,  0.25f, 1.0f, false },
        { "CameraCollisionWall",   4.2f, 32.0f, 32.0f, -0.18f, 1.0f, true }
    };
    for (const auto& item : perturbations)
    {
        const CaseResult candidate = RunCase(harness, item);
        ASSERT_EQ(candidate.Rgba.size(), base.Rgba.size()) << item.Name;
        if (item.Wall)
        {
            EXPECT_LT(candidate.CameraDistance, base.CameraDistance - 1.0f)
                << "Camera collision should pull the camera closer to the character";
        }
        const auto metrics = Aether::Imaging::ComputeImageDiff(
            base.Rgba.data(), kWidth * 4u, candidate.Rgba.data(), kWidth * 4u,
            kWidth, kHeight);
        std::cout << "[CharacterProbe] " << item.Name << " -> "
                  << Aether::Imaging::FormatImageDiff(metrics, tolerance) << std::endl;
        EXPECT_FALSE(Aether::Imaging::IsWithinTolerance(metrics, tolerance))
            << item.Name << " was not detected as a regression";
    }
    EXPECT_EQ(harness.Device->GetDebugErrorCount(), 0u);
    harness.Shutdown();
}

} // namespace
