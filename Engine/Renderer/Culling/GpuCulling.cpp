#include "Renderer/Culling/GpuCulling.h"

#include <algorithm>
#include <cstring>
#include <map>
#include <utility>

#include "Core/Logging/Log.h"
#include "Renderer/Geometry/Mesh.h"
#include "Renderer/Material/PBRMaterial.h"
#include "Renderer/PostProcess/FullscreenPass.h"
#include "RHI/RHIBuffer.h"
#include "RHI/RHIDescriptor.h"

namespace Aether::Renderer
{

namespace
{

constexpr uint32_t kMaterialConstantStride = 256u; // CBV 256-byte alignment

Math::Vector4 PlaneNormalized(const Math::Vector4& p)
{
    const float len = std::sqrt(p.X * p.X + p.Y * p.Y + p.Z * p.Z);
    if (len < 1e-6f) return p;
    return { p.X / len, p.Y / len, p.Z / len, p.W / len };
}

// Row-vector convention: v' = v * M.
Math::Vector4 TransformPoint(const Math::Vector4& v, const Math::Matrix4x4& m)
{
    return {
        v.X * m.At(0, 0) + v.Y * m.At(1, 0) + v.Z * m.At(2, 0) + v.W * m.At(3, 0),
        v.X * m.At(0, 1) + v.Y * m.At(1, 1) + v.Z * m.At(2, 1) + v.W * m.At(3, 1),
        v.X * m.At(0, 2) + v.Y * m.At(1, 2) + v.Z * m.At(2, 2) + v.W * m.At(3, 2),
        v.X * m.At(0, 3) + v.Y * m.At(1, 3) + v.Z * m.At(2, 3) + v.W * m.At(3, 3)
    };
}

} // namespace

bool GpuCulling::Initialize(
    RHI::RHIDevice& device, RHI::RHIContext& context, ShaderCompiler& compiler)
{
    Shutdown();
    m_device = &device;
    m_context = &context;
    m_compiler = &compiler;

    const ShaderCompileResult cullShader = compiler.CompileFile(
        AETHER_GPU_CULLING_SHADER_PATH, "CullMain", "cs_6_0");
    const ShaderCompileResult drivenVS = compiler.CompileFile(
        AETHER_GPU_DRIVEN_SHADER_PATH, "VSMain", "vs_6_0");
    const ShaderCompileResult drivenPS = compiler.CompileFile(
        AETHER_GPU_DRIVEN_SHADER_PATH, "GBufferPSMain", "ps_6_0");
    if (!cullShader.Success || !drivenVS.Success || !drivenPS.Success)
    {
        AETHER_LOG_ERROR("Renderer", "GPU culling / driven shader compile failed: ",
            cullShader.Success ? (drivenVS.Success ? drivenPS.Diagnostics : drivenVS.Diagnostics)
                               : cullShader.Diagnostics);
        Shutdown();
        return false;
    }

    RHI::RHIRootSignatureDesc cullRootDesc{};
    cullRootDesc.RootConstantBufferCount = 1;
    RHI::RHIDescriptorTableDesc instanceTable{};
    instanceTable.Visibility = RHI::RHIShaderVisibility::All;
    instanceTable.Ranges.push_back({ RHI::RHIDescriptorType::SRV, 0, 1, 0 });
    RHI::RHIDescriptorTableDesc outputTable{};
    outputTable.Visibility = RHI::RHIShaderVisibility::All;
    outputTable.Ranges.push_back({ RHI::RHIDescriptorType::UAV, 0, 4, 0 });
    cullRootDesc.Tables.push_back(instanceTable);
    cullRootDesc.Tables.push_back(outputTable);
    m_cullRootSignature = device.CreateRootSignature(cullRootDesc);

    RHI::RHIComputePipelineDesc computeDesc{};
    computeDesc.RootSignature = m_cullRootSignature.get();
    computeDesc.ComputeShader = { cullShader.Bytecode.data(),
        static_cast<uint32_t>(cullShader.Bytecode.size()) };
    m_cullPipeline = device.CreateComputePipeline(computeDesc);

    RHI::RHIDescriptorHeapDesc cullHeapDesc{};
    cullHeapDesc.Type = RHI::RHIDescriptorHeapType::CBV_SRV_UAV;
    cullHeapDesc.Capacity = 5;
    cullHeapDesc.ShaderVisible = true;
    m_cullSRVHeap = device.CreateDescriptorHeap(cullHeapDesc);
    if (!m_cullRootSignature || !m_cullPipeline || !m_cullSRVHeap)
    {
        Shutdown();
        return false;
    }

    RHI::RHIRootSignatureDesc drivenRootDesc{};
    drivenRootDesc.RootConstantBufferCount = 2;
    RHI::RHIDescriptorTableDesc drivenInstanceTable{};
    drivenInstanceTable.Visibility = RHI::RHIShaderVisibility::All;
    drivenInstanceTable.Ranges.push_back({ RHI::RHIDescriptorType::SRV, 0, 1, 0 });
    drivenRootDesc.Tables.push_back(drivenInstanceTable);
    drivenRootDesc.StaticSamplers.push_back(FullscreenPass::MakeSampler(0));
    m_drivenRootSignature = device.CreateRootSignature(drivenRootDesc);

    RHI::RHIGraphicsPipelineDesc drivenDesc{};
    drivenDesc.RootSignature = m_drivenRootSignature.get();
    drivenDesc.VertexShader = { drivenVS.Bytecode.data(),
        static_cast<uint32_t>(drivenVS.Bytecode.size()) };
    drivenDesc.PixelShader = { drivenPS.Bytecode.data(),
        static_cast<uint32_t>(drivenPS.Bytecode.size()) };
    drivenDesc.VertexAttributes = {
        { "POSITION", 0, RHI::RHIFormat::R32G32B32_FLOAT, 0, 0 },
        { "NORMAL",   0, RHI::RHIFormat::R32G32B32_FLOAT, 0, 12 },
        { "TEXCOORD", 0, RHI::RHIFormat::R32G32_FLOAT,       0, 24 },
        { "TANGENT",  0, RHI::RHIFormat::R32G32B32A32_FLOAT, 0, 32 },
        { "COLOR",    0, RHI::RHIFormat::R32G32B32A32_FLOAT, 0, 48 }
    };
    drivenDesc.VertexStrideInBytes = Mesh::kVertexStrideInBytes;
    drivenDesc.ColorTargetFormats = {
        RHI::RHIFormat::R16G16B16A16_FLOAT,
        RHI::RHIFormat::R16G16B16A16_FLOAT,
        RHI::RHIFormat::R16G16B16A16_FLOAT };
    drivenDesc.DepthStencilFormat = RHI::RHIFormat::D32_FLOAT;
    drivenDesc.CullMode = RHI::RHICullMode::Back;
    m_drivenPipeline = device.CreateGraphicsPipeline(drivenDesc);
    if (!m_drivenRootSignature || !m_drivenPipeline)
    {
        Shutdown();
        return false;
    }

    for (uint32_t frame = 0; frame < RHI::RHIContext::kFramesInFlight; ++frame)
    {
        RHI::RHIBufferDesc cullCB{};
        cullCB.SizeInBytes = sizeof(GpuCullingConstants);
        cullCB.Usage = RHI::RHIBufferUsage::Constant;
        cullCB.CPUAccessible = true;
        cullCB.DebugName = "Stage11GpuCullingConstants";
        m_cullConstants.push_back(device.CreateBuffer(cullCB));

        RHI::RHIBufferDesc drivenCB{};
        drivenCB.SizeInBytes = sizeof(GpuDrivenConstants);
        drivenCB.Usage = RHI::RHIBufferUsage::Constant;
        drivenCB.CPUAccessible = true;
        drivenCB.DebugName = "Stage11GpuDrivenConstants";
        m_drivenConstants.push_back(device.CreateBuffer(drivenCB));

        RHI::RHIBufferDesc materialCB{};
        materialCB.SizeInBytes = kMaxGroups * kMaterialConstantStride;
        materialCB.Usage = RHI::RHIBufferUsage::Constant;
        materialCB.CPUAccessible = true;
        materialCB.DebugName = "Stage11GpuDrivenMaterials";
        m_materialConstants.push_back(device.CreateBuffer(materialCB));

        if (!m_cullConstants.back() || !m_drivenConstants.back() ||
            !m_materialConstants.back())
        {
            Shutdown();
            return false;
        }
    }

    for (uint32_t group = 0; group < kMaxGroups; ++group)
    {
        RHI::RHIDescriptorHeapDesc heapDesc{};
        heapDesc.Type = RHI::RHIDescriptorHeapType::CBV_SRV_UAV;
        heapDesc.Capacity = 1;
        heapDesc.ShaderVisible = true;
        m_drivenSRVHeaps[group] = device.CreateDescriptorHeap(heapDesc);
        if (!m_drivenSRVHeaps[group])
        {
            Shutdown();
            return false;
        }
    }

    RHI::RHIBufferDesc visibleCountDesc{};
    visibleCountDesc.SizeInBytes = 256;
    visibleCountDesc.Usage = RHI::RHIBufferUsage::UnorderedAccess |
                             RHI::RHIBufferUsage::Indirect;
    visibleCountDesc.DebugName = "Stage11GpuVisibleCount";
    m_visibleCount = device.CreateBuffer(visibleCountDesc);

    RHI::RHIBufferDesc argsDesc{};
    argsDesc.SizeInBytes = kMaxGroups * kMaxInstancesPerGroup * 20u;
    argsDesc.Usage = RHI::RHIBufferUsage::UnorderedAccess |
                     RHI::RHIBufferUsage::Indirect;
    argsDesc.DebugName = "Stage11GpuIndirectArgs";
    m_groupIndirectArgs = device.CreateBuffer(argsDesc);

    RHI::RHIBufferDesc groupCountsDesc{};
    groupCountsDesc.SizeInBytes = kMaxGroups * 4u;
    groupCountsDesc.Usage = RHI::RHIBufferUsage::UnorderedAccess |
                            RHI::RHIBufferUsage::Indirect;
    groupCountsDesc.DebugName = "Stage11GpuGroupCounts";
    m_groupCounts = device.CreateBuffer(groupCountsDesc);

    RHI::RHIBufferDesc readbackDesc{};
    readbackDesc.SizeInBytes = 4096;
    readbackDesc.Usage = RHI::RHIBufferUsage::Readback | RHI::RHIBufferUsage::CopyDest;
    readbackDesc.CPUAccessible = true;
    readbackDesc.DebugName = "Stage11GpuCullingReadback";
    m_readback = device.CreateBuffer(readbackDesc);

    RHI::RHIBufferDesc zeroDesc{};
    zeroDesc.SizeInBytes = 1024;
    zeroDesc.Usage = RHI::RHIBufferUsage::CopySource;
    zeroDesc.CPUAccessible = true;
    zeroDesc.DebugName = "Stage11GpuCullingZero";
    m_zeroBuffer = device.CreateBuffer(zeroDesc);
    if (m_zeroBuffer)
    {
        if (void* mapped = m_zeroBuffer->Map())
        {
            std::memset(mapped, 0, static_cast<std::size_t>(m_zeroBuffer->GetSizeInBytes()));
            m_zeroBuffer->Unmap();
        }
    }
    if (!m_visibleCount || !m_groupIndirectArgs || !m_groupCounts ||
        !m_readback || !m_zeroBuffer)
    {
        Shutdown();
        return false;
    }

    m_cullSRVHeap->CreateRawBufferUAV(*m_visibleCount, 2);
    m_cullSRVHeap->CreateRawBufferUAV(*m_groupIndirectArgs, 3);
    m_cullSRVHeap->CreateRawBufferUAV(*m_groupCounts, 4);

    if (!EnsureCapacity(256u))
    {
        Shutdown();
        return false;
    }
    m_initialized = true;
    return true;
}

bool GpuCulling::EnsureCapacity(uint32_t instanceCount)
{
    if (instanceCount <= m_instanceCapacity && m_instanceData)
    {
        return true;
    }
    const uint32_t capacity = std::max(256u, instanceCount);
    RHI::RHIBufferDesc instanceDesc{};
    instanceDesc.SizeInBytes = static_cast<uint64_t>(capacity) * sizeof(GpuCullingInstanceData);
    instanceDesc.Usage = RHI::RHIBufferUsage::Structured;
    instanceDesc.StructureByteStride = sizeof(GpuCullingInstanceData);
    instanceDesc.CPUAccessible = true;
    instanceDesc.DebugName = "Stage11GpuInstanceData";
    auto instanceBuffer = m_device->CreateBuffer(instanceDesc);
    if (!instanceBuffer)
    {
        return false;
    }

    RHI::RHIBufferDesc visibleDesc{};
    visibleDesc.SizeInBytes = static_cast<uint64_t>(capacity) * sizeof(uint32_t);
    visibleDesc.Usage = RHI::RHIBufferUsage::Structured;
    visibleDesc.StructureByteStride = sizeof(uint32_t);
    visibleDesc.DebugName = "Stage11GpuVisibleIndices";
    auto visibleBuffer = m_device->CreateBuffer(visibleDesc);
    if (!visibleBuffer)
    {
        return false;
    }

    m_instanceData = std::move(instanceBuffer);
    m_visibleIndices = std::move(visibleBuffer);
    m_instanceCapacity = capacity;
    m_cullSRVHeap->CreateStructuredBufferSRV(*m_instanceData, 0);
    m_cullSRVHeap->CreateStructuredBufferUAV(*m_visibleIndices, 1);
    return true;
}

void GpuCulling::BuildFrustumPlanes(
    const Math::Matrix4x4& vp, Math::Vector4 planes[6]) const
{
    // For row-vector transform clip = v * M, clip.x/y/z/w coefficients are
    // the columns of M, so frustum planes are col(3) +/- col(0..2).
    const auto col = [&vp](int c) -> Math::Vector4
    {
        return { vp.At(0, c), vp.At(1, c), vp.At(2, c), vp.At(3, c) };
    };
    const Math::Vector4 c0 = col(0), c1 = col(1), c2 = col(2), c3 = col(3);
    planes[0] = PlaneNormalized(c3 + c0); // left
    planes[1] = PlaneNormalized(c3 - c0); // right
    planes[2] = PlaneNormalized(c3 + c1); // bottom
    planes[3] = PlaneNormalized(c3 - c1); // top
    planes[4] = PlaneNormalized(c3 + c2); // near
    planes[5] = PlaneNormalized(c3 - c2); // far
}

bool GpuCulling::BeginFrame(
    const Camera& camera,
    const std::vector<RenderItem>& items,
    const GpuCullingConfig& config,
    uint32_t width,
    uint32_t height)
{
    if (!m_initialized)
    {
        return false;
    }
    m_lastConfig = config;
    m_groups.clear();
    m_instanceCount = 0;

    std::vector<GpuCullingInstanceData> instances;
    std::map<std::pair<const Mesh*, const PBRMaterial*>, uint32_t> meshToGroup;
    instances.reserve(items.size());

    for (const auto& item : items)
    {
        if (!item.Mesh || !item.Mesh->IsInitialized())
        {
            continue;
        }
        const auto key = std::make_pair(item.Mesh,
            item.PBR && item.PBR->IsInitialized() ? item.PBR : nullptr);
        uint32_t groupIndex = 0;
        auto it = meshToGroup.find(key);
        if (it == meshToGroup.end())
        {
            if (m_groups.size() >= kMaxGroups)
            {
                break;
            }
            groupIndex = static_cast<uint32_t>(m_groups.size());
            meshToGroup.emplace(key, groupIndex);
            Group group{};
            group.Geometry = item.Mesh;
            group.Material = key.second;
            group.InstanceOffset = static_cast<uint32_t>(instances.size());
            m_groups.push_back(group);
        }
        else
        {
            groupIndex = it->second;
        }
        if (m_groups[groupIndex].InstanceCount >= kMaxInstancesPerGroup)
        {
            continue;
        }

        GpuCullingInstanceData data{};
        data.World = item.Model;
        data.NormalMatrix = item.NormalMatrix;
        data.BaseColor = item.BaseColor;
        // Conservative world-space bounding sphere from the transformed unit cube.
        const Math::Vector4 center = TransformPoint(
            { 0.0f, 0.0f, 0.0f, 1.0f }, item.Model);
        float radius = 0.1f;
        for (int sx = -1; sx <= 1; sx += 2)
        {
            for (int sy = -1; sy <= 1; sy += 2)
            {
                for (int sz = -1; sz <= 1; sz += 2)
                {
                    const Math::Vector4 corner = TransformPoint(
                        { sx * 0.6f, sy * 0.6f, sz * 0.6f, 1.0f }, item.Model);
                    const float dx = corner.X - center.X;
                    const float dy = corner.Y - center.Y;
                    const float dz = corner.Z - center.Z;
                    radius = std::max(radius, std::sqrt(dx * dx + dy * dy + dz * dz));
                }
            }
        }
        data.Bounds = { center.X, center.Y, center.Z, radius };
        data.GroupIndex = groupIndex;
        data.IndexCount = item.Mesh->GetIndexCount();
        data.FirstIndex = 0;
        data.VertexCount = item.Mesh->GetVertexCount();
        instances.push_back(data);
        ++m_groups[groupIndex].InstanceCount;
    }
    m_instanceCount = static_cast<uint32_t>(instances.size());
    if (m_instanceCount == 0)
    {
        return false;
    }
    if (!EnsureCapacity(m_instanceCount))
    {
        return false;
    }

    void* mapped = m_instanceData->Map();
    if (!mapped)
    {
        return false;
    }
    std::memcpy(mapped, instances.data(),
        static_cast<std::size_t>(m_instanceCount) * sizeof(GpuCullingInstanceData));
    m_instanceData->Unmap();

    for (uint32_t frame = 0; frame < RHI::RHIContext::kFramesInFlight; ++frame)
    {
        GpuCullingConstants constants{};
        constants.ViewProjection = camera.GetViewProjectionMatrix();
        constants.CameraPosition = Math::Vector4(camera.Position, 1.0f);
        BuildFrustumPlanes(constants.ViewProjection, constants.FrustumPlanes);
        constants.Params = {
            config.MaxDistance, config.ScreenSizeThreshold,
            static_cast<float>(m_instanceCount), config.Enabled ? 1.0f : 0.0f };
        constants.Viewport = { static_cast<float>(width), static_cast<float>(height), 0.0f, 0.0f };
        if (void* cb = m_cullConstants[frame]->Map())
        {
            std::memcpy(cb, &constants, sizeof(constants));
            m_cullConstants[frame]->Unmap();
        }

        GpuDrivenConstants driven{};
        driven.ViewProjection = constants.ViewProjection;
        driven.Params = { static_cast<float>(width), static_cast<float>(height), 0.0f, 0.0f };
        if (void* cb = m_drivenConstants[frame]->Map())
        {
            std::memcpy(cb, &driven, sizeof(driven));
            m_drivenConstants[frame]->Unmap();
        }

        if (void* cb = m_materialConstants[frame]->Map())
        {
            std::memset(cb, 0, m_materialConstants[frame]->GetSizeInBytes());
            auto* dst = static_cast<uint8_t*>(cb);
            for (uint32_t g = 0; g < m_groups.size(); ++g)
            {
                const PBRMaterial* materialPtr = m_groups[g].Material;
                GpuDrivenMaterialConstants material{};
                material.BaseColorFactor = Math::Vector4::One();
                material.PBRParams = { 0.0f, 0.5f, 1.0f, 0.0f };
                if (materialPtr)
                {
                    const auto& params = materialPtr->GetParameters();
                    material.BaseColorFactor = params.BaseColor;
                    material.PBRParams = {
                        params.Metallic, params.Roughness,
                        params.AmbientOcclusion, params.EmissiveIntensity };
                    material.EmissiveColor = params.EmissiveColor;
                    material.NormalParams = {
                        params.NormalStrength,
                        materialPtr->HasNormalMap() ? 1.0f : 0.0f,
                        0.0f, 0.0f };
                }
                std::memcpy(dst + static_cast<std::size_t>(g) * kMaterialConstantStride,
                    &material, sizeof(material));
            }
            m_materialConstants[frame]->Unmap();
        }
    }

    for (uint32_t g = 0; g < m_groups.size(); ++g)
    {
        m_drivenSRVHeaps[g]->CreateStructuredBufferSRV(
            *m_instanceData, 0, m_groups[g].InstanceOffset,
            m_groups[g].InstanceCount);
    }
    return true;
}

void GpuCulling::Dispatch(RHI::RHICommandList& list, uint32_t frameIndex)
{
    if (!m_initialized || m_instanceCount == 0)
    {
        return;
    }
    const RHI::RHIResourceState preArgs = RHI::RHIResourceState::UnorderedAccess;
    const RHI::RHIResourceState preIndices = RHI::RHIResourceState::UnorderedAccess;
    const RHI::RHIResourceState copyDest = RHI::RHIResourceState::CopyDest;
    // Atomic counters must start at zero every frame.
    list.TransitionBarrier(*m_visibleCount, m_visibleCountState, copyDest);
    list.TransitionBarrier(*m_groupCounts, m_groupCountsState, copyDest);
    list.CopyBuffer(*m_visibleCount, 0, *m_zeroBuffer, 0, 4u);
    list.CopyBuffer(*m_groupCounts, 0, *m_zeroBuffer, 0, kMaxGroups * 4u);
    list.TransitionBarrier(*m_visibleCount, copyDest, preArgs);
    list.TransitionBarrier(*m_groupCounts, copyDest, preArgs);
    m_visibleCountState = preArgs;
    m_groupCountsState = preArgs;

    list.TransitionBarrier(*m_visibleIndices, m_visibleIndicesState, preIndices);
    list.TransitionBarrier(*m_groupIndirectArgs, m_groupArgsState, preArgs);
    m_visibleIndicesState = preIndices;
    m_visibleCountState = preArgs;
    m_groupArgsState = preArgs;
    m_groupCountsState = preArgs;

    list.SetComputePipelineState(*m_cullPipeline);
    list.SetComputeRootSignature(*m_cullRootSignature);
    list.SetDescriptorHeap(*m_cullSRVHeap, 0);
    list.SetComputeRootConstantBuffer(0, *m_cullConstants[frameIndex]);
    list.SetComputeRootDescriptorTable(1, *m_cullSRVHeap, 0);
    list.SetComputeRootDescriptorTable(2, *m_cullSRVHeap, 1);
    list.DispatchCompute((m_instanceCount + 63u) / 64u, 1, 1);

    list.UavBarrier();
    list.TransitionBarrier(*m_groupIndirectArgs, preArgs,
        RHI::RHIResourceState::IndirectArgument);
    list.TransitionBarrier(*m_groupCounts, preArgs,
        RHI::RHIResourceState::IndirectArgument);
    list.TransitionBarrier(*m_visibleIndices, preIndices,
        RHI::RHIResourceState::ShaderResource);
    m_groupArgsState = RHI::RHIResourceState::IndirectArgument;
    m_groupCountsState = RHI::RHIResourceState::IndirectArgument;
    m_visibleIndicesState = RHI::RHIResourceState::ShaderResource;
}

void GpuCulling::QueueReadback(RHI::RHICommandList& list)
{
    if (!m_initialized || m_instanceCount == 0)
    {
        return;
    }
    const uint32_t bytes = std::min<uint32_t>(
        m_instanceCount * sizeof(uint32_t), static_cast<uint32_t>(m_readback->GetSizeInBytes()));
    list.TransitionBarrier(*m_visibleIndices, m_visibleIndicesState,
        RHI::RHIResourceState::CopySource);
    list.CopyBuffer(*m_readback, 0, *m_visibleIndices, 0, bytes);
    list.TransitionBarrier(*m_visibleIndices, RHI::RHIResourceState::CopySource,
        RHI::RHIResourceState::ShaderResource);
    m_visibleIndicesState = RHI::RHIResourceState::ShaderResource;
}

void GpuCulling::EndFrame(RHI::RHICommandList& list)
{
    if (!m_initialized || m_instanceCount == 0)
    {
        return;
    }
    const RHI::RHIResourceState common = RHI::RHIResourceState::Common;
    list.TransitionBarrier(*m_visibleIndices, m_visibleIndicesState, common);
    list.TransitionBarrier(*m_visibleCount, m_visibleCountState, common);
    list.TransitionBarrier(*m_groupIndirectArgs, m_groupArgsState, common);
    list.TransitionBarrier(*m_groupCounts, m_groupCountsState, common);
    m_visibleIndicesState = common;
    m_visibleCountState = common;
    m_groupArgsState = common;
    m_groupCountsState = common;
}

void GpuCulling::ReadVisibleIndices(std::vector<uint32_t>& visibleIndices) const
{
    visibleIndices.clear();
    if (!m_readback || m_instanceCount == 0)
    {
        return;
    }
    void* mapped = m_readback->Map();
    if (!mapped)
    {
        return;
    }
    const uint32_t* data = static_cast<const uint32_t*>(mapped);
    const uint32_t count = std::min<uint32_t>(
        m_instanceCount, static_cast<uint32_t>(m_readback->GetSizeInBytes() / 4u));
    for (uint32_t i = 0; i < count; ++i)
    {
        if (data[i] < m_instanceCount)
        {
            visibleIndices.push_back(data[i]);
        }
    }
    m_readback->Unmap();
}

void GpuCulling::DrawIndirectGBuffer(RHI::RHICommandList& list, uint32_t frameIndex)
{
    if (!m_initialized || m_instanceCount == 0)
    {
        return;
    }
    list.SetPipelineState(*m_drivenPipeline);
    list.SetRootSignature(*m_drivenRootSignature);
    for (uint32_t g = 0; g < m_groups.size(); ++g)
    {
        const Group& group = m_groups[g];
        list.SetDescriptorHeap(*m_drivenSRVHeaps[g], 0);
        list.SetGraphicsRootConstantBuffer(0, *m_drivenConstants[frameIndex]);
        list.SetGraphicsRootConstantBuffer(1, *m_materialConstants[frameIndex],
            static_cast<uint64_t>(g) * kMaterialConstantStride);
        list.SetGraphicsRootDescriptorTable(2, *m_drivenSRVHeaps[g], 0);
        list.SetVertexBuffer(0, group.Geometry->GetVertexBuffer());
        list.SetIndexBuffer(group.Geometry->GetIndexBuffer(), 0, RHI::RHIFormat::R32_UINT);
        list.ExecuteIndirectDrawIndexed(
            *m_groupIndirectArgs,
            static_cast<uint64_t>(g) * kMaxInstancesPerGroup * 20u,
            kMaxInstancesPerGroup,
            m_groupCounts.get(),
            static_cast<uint64_t>(g) * 4u);
    }
}

void GpuCulling::Shutdown()
{
    for (auto& heap : m_drivenSRVHeaps)
    {
        heap.reset();
    }
    m_cullRootSignature.reset();
    m_cullPipeline.reset();
    m_cullSRVHeap.reset();
    m_drivenRootSignature.reset();
    m_drivenPipeline.reset();
    m_drivenConstants.clear();
    m_materialConstants.clear();
    m_cullConstants.clear();
    m_instanceData.reset();
    m_visibleIndices.reset();
    m_visibleCount.reset();
    m_groupIndirectArgs.reset();
    m_groupCounts.reset();
    m_readback.reset();
    m_zeroBuffer.reset();
    m_instanceCapacity = 0;
    m_instanceCount = 0;
    m_groups.clear();
    m_visibleIndicesState = RHI::RHIResourceState::Common;
    m_visibleCountState = RHI::RHIResourceState::Common;
    m_groupArgsState = RHI::RHIResourceState::Common;
    m_groupCountsState = RHI::RHIResourceState::Common;
    m_initialized = false;
    m_device = nullptr;
    m_context = nullptr;
    m_compiler = nullptr;
}

} // namespace Aether::Renderer
