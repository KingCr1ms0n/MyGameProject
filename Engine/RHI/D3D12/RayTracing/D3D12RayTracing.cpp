#include "RHI/D3D12/RayTracing/D3D12RayTracing.h"

#include <cstring>

#include "Core/Logging/Log.h"
#include "RHI/D3D12/Buffer/D3D12Buffer.h"
#include "RHI/D3D12/CommandList/D3D12CommandList.h"
#include "RHI/D3D12/CommandQueue/D3D12CommandQueue.h"
#include "RHI/D3D12/D3D12Compat.h"
#include "RHI/D3D12/Descriptor/D3D12DescriptorHeap.h"
#include "RHI/D3D12/Texture/D3D12Texture.h"

namespace Aether::RHI
{

namespace
{

std::unique_ptr<D3D12Buffer> MakeAsBuffer(
    ID3D12Device5* device5,
    uint64_t sizeInBytes,
    std::shared_ptr<GpuMemoryTracker> tracker,
    bool isScratch,
    bool cpuAccessible,
    const char* name)
{
    RHIBufferDesc desc{};
    desc.SizeInBytes = sizeInBytes;
    desc.CPUAccessible = cpuAccessible;
    desc.Usage = cpuAccessible ? RHIBufferUsage::None
        : (isScratch ? RHIBufferUsage::RayTracingScratch : RHIBufferUsage::RayTracing);
    desc.DebugName = name;
    auto buffer = std::make_unique<D3D12Buffer>();
    return buffer->Initialize(device5, desc, std::move(tracker))
        ? std::move(buffer) : nullptr;
}

void TransitionScratch(
    ID3D12GraphicsCommandList4* list, ID3D12Resource* resource,
    D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after)
{
    D3D12_RESOURCE_BARRIER barrier{};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Flags = D3D12_RESOURCE_BARRIER_FLAG_NONE;
    barrier.Transition.pResource = resource;
    barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    barrier.Transition.StateBefore = before;
    barrier.Transition.StateAfter = after;
    list->ResourceBarrier(1, &barrier);
}

} // namespace

const D3D12BlasCache::Entry* D3D12BlasCache::Find(const D3D12BlasCacheKey& key) const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    const auto it = m_entries.find(key);
    return it == m_entries.end() ? nullptr : &it->second;
}

void D3D12BlasCache::Insert(const D3D12BlasCacheKey& key, Entry entry)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_entries[key] = std::move(entry);
}

void D3D12BlasCache::Clear() noexcept
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_entries.clear();
}

std::size_t D3D12BlasCache::GetSize() const noexcept
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_entries.size();
}

bool D3D12RayTracingScene::Initialize(
    ID3D12Device5* device5,
    const RHIRayTracingSceneDesc& desc,
    RHICommandQueue& queue,
    std::shared_ptr<GpuMemoryTracker> tracker,
    std::shared_ptr<D3D12BlasCache> blasCache)
{
    if (!device5 || !blasCache || desc.Geometries.empty() || desc.Instances.empty())
    {
        return false;
    }
    m_device5 = device5;
    m_memoryTracker = std::move(tracker);
    m_geometries = desc.Geometries;
    m_instances = desc.Instances;

    Microsoft::WRL::ComPtr<ID3D12CommandAllocator> allocator;
    Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList4> list;
    Microsoft::WRL::ComPtr<ID3D12Fence> fence;
    const D3D12_COMMAND_LIST_TYPE listType =
        D3D12Compat::ToCommandListType(queue.GetType());
    if (FAILED(device5->CreateCommandAllocator(
            listType, IID_PPV_ARGS(&allocator))) ||
        FAILED(device5->CreateCommandList(
            0, listType, allocator.Get(), nullptr,
            IID_PPV_ARGS(&list))) ||
        FAILED(device5->CreateFence(
            0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence))))
    {
        AETHER_LOG_ERROR("D3D12", "RayTracing: failed to create BLAS build command objects");
        return false;
    }

    // Build one bottom-level acceleration structure per geometry so that each
    // TLAS instance references only its own mesh, while its InstanceID carries
    // the material index used by the ray generation shader.
    m_blases.reserve(m_geometries.size());
    for (uint32_t i = 0; i < m_geometries.size(); ++i)
    {
        const auto& geo = m_geometries[i];
        const auto* vb = static_cast<const D3D12Buffer*>(geo.VertexBuffer);
        const auto* ib = static_cast<const D3D12Buffer*>(geo.IndexBuffer);
        if (!vb || !ib || geo.VertexCount == 0 || geo.IndexCount == 0)
        {
            AETHER_LOG_ERROR("D3D12", "RayTracing: geometry ", i, " has invalid buffers");
            return false;
        }

        D3D12BlasCacheKey key{};
        key.VertexBuffer = vb->GetNativeResource();
        key.IndexBuffer = ib->GetNativeResource();
        key.VertexCount = geo.VertexCount;
        key.IndexCount = geo.IndexCount;
        key.VertexStrideInBytes = geo.VertexStrideInBytes;
        key.VertexFormat = static_cast<uint32_t>(geo.VertexFormat);
        key.IndexFormat = static_cast<uint32_t>(geo.IndexFormat);
        if (const auto* cached = blasCache->Find(key))
        {
            if (!cached->Blas)
            {
                return false;
            }
            m_blases.push_back(cached->Blas);
            m_blasScratch.push_back(cached->Scratch);
            ++m_stats.BlasReuseCount;
            continue;
        }

        D3D12_RAYTRACING_GEOMETRY_DESC geometryDesc{};
        geometryDesc.Type = D3D12_RAYTRACING_GEOMETRY_TYPE_TRIANGLES;
        geometryDesc.Flags = D3D12_RAYTRACING_GEOMETRY_FLAG_OPAQUE;
        geometryDesc.Triangles.VertexBuffer.StartAddress =
            vb->GetNativeResource()->GetGPUVirtualAddress();
        geometryDesc.Triangles.VertexBuffer.StrideInBytes = geo.VertexStrideInBytes;
        geometryDesc.Triangles.VertexFormat = D3D12Compat::ToDXGI(geo.VertexFormat);
        geometryDesc.Triangles.VertexCount = geo.VertexCount;
        geometryDesc.Triangles.IndexBuffer =
            ib->GetNativeResource()->GetGPUVirtualAddress();
        geometryDesc.Triangles.IndexFormat = D3D12Compat::ToDXGI(geo.IndexFormat);
        geometryDesc.Triangles.IndexCount = geo.IndexCount;
        geometryDesc.Triangles.Transform3x4 = 0;

        D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS inputs{};
        inputs.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL;
        inputs.Flags = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_TRACE;
        inputs.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY;
        inputs.NumDescs = 1;
        inputs.pGeometryDescs = &geometryDesc;

        D3D12_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO info{};
        device5->GetRaytracingAccelerationStructurePrebuildInfo(&inputs, &info);
        if (info.ResultDataMaxSizeInBytes == 0)
        {
            AETHER_LOG_ERROR("D3D12", "RayTracing: BLAS prebuild info failed for geometry ", i);
            return false;
        }

        auto scratch = MakeAsBuffer(device5, info.ScratchDataSizeInBytes,
            m_memoryTracker, true, false, "RTBlasScratch");
        auto result = MakeAsBuffer(device5, info.ResultDataMaxSizeInBytes,
            m_memoryTracker, false, false, "RTBlas");
        if (!scratch || !result)
        {
            return false;
        }

        D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC buildDesc{};
        buildDesc.DestAccelerationStructureData =
            result->GetNativeResource()->GetGPUVirtualAddress();
        buildDesc.Inputs = inputs;
        buildDesc.ScratchAccelerationStructureData =
            scratch->GetNativeResource()->GetGPUVirtualAddress();
        TransitionScratch(list.Get(), scratch->GetNativeResource(),
            D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
        list->BuildRaytracingAccelerationStructure(&buildDesc, 0, nullptr);
        TransitionScratch(list.Get(), scratch->GetNativeResource(),
            D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COMMON);
        auto sharedResult = std::shared_ptr<D3D12Buffer>(std::move(result));
        auto sharedScratch = std::shared_ptr<D3D12Buffer>(std::move(scratch));
        blasCache->Insert(key, {sharedResult, sharedScratch});
        m_blasScratch.push_back(sharedScratch);
        m_blases.push_back(sharedResult);
        ++m_stats.BlasBuildCount;
    }

    // Top-level acceleration structure resources are double-buffered by frame
    // slot so CPU instance uploads never race with in-flight GPU commands.
    D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS tlasInputs{};
    tlasInputs.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL;
    tlasInputs.Flags = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_TRACE;
    tlasInputs.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY;
    tlasInputs.NumDescs = static_cast<UINT>(m_instances.size());

    D3D12_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO tlasInfo{};
    device5->GetRaytracingAccelerationStructurePrebuildInfo(&tlasInputs, &tlasInfo);
    if (tlasInfo.ResultDataMaxSizeInBytes == 0)
    {
        AETHER_LOG_ERROR("D3D12", "RayTracing: TLAS prebuild info failed");
        return false;
    }

    for (uint32_t slot = 0; slot < kFrameSlots; ++slot)
    {
        auto& frame = m_frames[slot];
        frame.Tlas = MakeAsBuffer(device5, tlasInfo.ResultDataMaxSizeInBytes,
            m_memoryTracker, false, false, "RTTlas");
        frame.Scratch = MakeAsBuffer(device5, tlasInfo.ScratchDataSizeInBytes,
            m_memoryTracker, true, false, "RTTlasScratch");
        frame.InstanceUpload = MakeAsBuffer(
            device5,
            static_cast<uint64_t>(m_instances.size()) * sizeof(D3D12_RAYTRACING_INSTANCE_DESC),
            m_memoryTracker, false, true, "RTInstanceUpload");
        if (!frame.Tlas || !frame.Scratch || !frame.InstanceUpload)
        {
            return false;
        }
    }

    // DXR requires a UAV barrier before a TLAS build that references BLASes
    // built earlier in the same command list.
    D3D12_RESOURCE_BARRIER uavBarrier{};
    uavBarrier.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
    uavBarrier.Flags = D3D12_RESOURCE_BARRIER_FLAG_NONE;
    list->ResourceBarrier(1, &uavBarrier);

    // Initial synchronous TLAS build so DispatchRays can use the scene even if
    // the caller does not request a per-frame rebuild.
    BuildTLAS(list.Get(), 0);
    if (FAILED(list->Close()))
    {
        AETHER_LOG_ERROR("D3D12", "RayTracing: failed to close BLAS/TLAS build list");
        return false;
    }

    auto* nativeQueue = static_cast<D3D12CommandQueue&>(queue).GetNativeQueue();
    ID3D12CommandList* commandLists[] = { list.Get() };
    nativeQueue->ExecuteCommandLists(1, commandLists);
    nativeQueue->Signal(fence.Get(), 1);
    HANDLE waitEvent = CreateEvent(nullptr, FALSE, FALSE, nullptr);
    if (!waitEvent || FAILED(fence->SetEventOnCompletion(1, waitEvent)) ||
        WaitForSingleObject(waitEvent, INFINITE) != WAIT_OBJECT_0)
    {
        if (waitEvent) CloseHandle(waitEvent);
        AETHER_LOG_ERROR("D3D12", "RayTracing: acceleration structure build wait failed");
        return false;
    }
    CloseHandle(waitEvent);

    AETHER_LOG_INFO("D3D12", "RayTracing: BLAS built=", m_stats.BlasBuildCount,
        " reused=", m_stats.BlasReuseCount, ", TLAS instances=", m_instances.size());
    return true;
}

bool D3D12RayTracingScene::UpdateInstances(
    const std::vector<RHIRayTracingInstanceDesc>& instances)
{
    if (instances.size() != m_instances.size())
    {
        return false;
    }
    for (std::size_t i = 0; i < instances.size(); ++i)
    {
        if (instances[i].GeometryIndex >= m_blases.size() ||
            instances[i].GeometryIndex != m_instances[i].GeometryIndex)
        {
            return false;
        }
    }
    m_instances = instances;
    ++m_stats.TlasUpdateCount;
    return true;
}

void D3D12RayTracingScene::BuildTLAS(
    ID3D12GraphicsCommandList4* list, uint32_t frameSlot)
{
    if (!list || m_instances.empty())
    {
        return;
    }
    auto& frame = m_frames[frameSlot % kFrameSlots];
    auto* instances = static_cast<D3D12_RAYTRACING_INSTANCE_DESC*>(frame.InstanceUpload->Map());
    if (!instances)
    {
        return;
    }
    std::memset(instances, 0,
        sizeof(D3D12_RAYTRACING_INSTANCE_DESC) * m_instances.size());

    for (uint32_t i = 0; i < m_instances.size(); ++i)
    {
        const auto& instance = m_instances[i];
        auto& native = instances[i];
        // Matrix4x4::Data() is stored in HLSL column-major upload order
        // (M_row^T), while DXR expects the row-vector transform's first three
        // rows directly: Transform[row][col] = M_row[row][col] = src[col*4+row].
        for (uint32_t row = 0; row < 3; ++row)
        {
            for (uint32_t col = 0; col < 4; ++col)
            {
                native.Transform[row][col] = instance.Transform[col * 4 + row];
            }
        }
        native.InstanceID = instance.InstanceId;
        native.InstanceMask = 0xFF;
        native.Flags = D3D12_RAYTRACING_INSTANCE_FLAG_NONE;
        native.AccelerationStructure =
            m_blases[instance.GeometryIndex]->GetNativeResource()->GetGPUVirtualAddress();
    }
    frame.InstanceUpload->Unmap();

    D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS inputs{};
    inputs.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL;
    inputs.Flags = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_TRACE;
    inputs.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY;
    inputs.NumDescs = static_cast<UINT>(m_instances.size());
    inputs.InstanceDescs = frame.InstanceUpload->GetNativeResource()->GetGPUVirtualAddress();

    D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC buildDesc{};
    buildDesc.DestAccelerationStructureData = GetTLASAddress(frameSlot);
    buildDesc.Inputs = inputs;
    buildDesc.ScratchAccelerationStructureData =
        frame.Scratch->GetNativeResource()->GetGPUVirtualAddress();
    TransitionScratch(list, frame.Scratch->GetNativeResource(),
        D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    list->BuildRaytracingAccelerationStructure(&buildDesc, 0, nullptr);
    TransitionScratch(list, frame.Scratch->GetNativeResource(),
        D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COMMON);
}

bool D3D12RayTracingPipeline::Initialize(
    ID3D12Device5* device5,
    const RHIRayTracingPipelineDesc& desc,
    std::shared_ptr<GpuMemoryTracker> tracker)
{
    if (!device5 || desc.LibraryBytecode.empty() || !desc.RayGenEntry)
    {
        return false;
    }

    // Root signature shared by the ray generation shader:
    //   b0 root CBV, t0..t5 descriptor table, u0 descriptor table.
    D3D12_ROOT_PARAMETER parameters[3]{};
    parameters[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
    parameters[0].Descriptor.ShaderRegister = 0;
    parameters[0].Descriptor.RegisterSpace = 0;
    parameters[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

    D3D12_DESCRIPTOR_RANGE srvRange{};
    srvRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
    srvRange.NumDescriptors = 6;
    srvRange.BaseShaderRegister = 0;
    srvRange.RegisterSpace = 0;
    srvRange.OffsetInDescriptorsFromTableStart = D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND;
    parameters[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    parameters[1].DescriptorTable.NumDescriptorRanges = 1;
    parameters[1].DescriptorTable.pDescriptorRanges = &srvRange;
    parameters[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

    D3D12_DESCRIPTOR_RANGE uavRange{};
    uavRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_UAV;
    uavRange.NumDescriptors = 1;
    uavRange.BaseShaderRegister = 0;
    uavRange.RegisterSpace = 0;
    uavRange.OffsetInDescriptorsFromTableStart = D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND;
    parameters[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    parameters[2].DescriptorTable.NumDescriptorRanges = 1;
    parameters[2].DescriptorTable.pDescriptorRanges = &uavRange;
    parameters[2].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

    D3D12_ROOT_SIGNATURE_DESC rootDesc{};
    rootDesc.NumParameters = 3;
    rootDesc.pParameters = parameters;
    rootDesc.Flags = D3D12_ROOT_SIGNATURE_FLAG_NONE;

    Microsoft::WRL::ComPtr<ID3DBlob> serializedRoot;
    Microsoft::WRL::ComPtr<ID3DBlob> rootErrors;
    if (FAILED(D3D12SerializeRootSignature(
            &rootDesc, D3D_ROOT_SIGNATURE_VERSION_1,
            &serializedRoot, &rootErrors)) ||
        FAILED(device5->CreateRootSignature(
            0, serializedRoot->GetBufferPointer(), serializedRoot->GetBufferSize(),
            IID_PPV_ARGS(&m_rootSignature))))
    {
        AETHER_LOG_ERROR("D3D12", "RayTracing: failed to create raygen root signature");
        return false;
    }

    const std::wstring exportName(
        desc.RayGenEntry, desc.RayGenEntry + std::strlen(desc.RayGenEntry));
    D3D12_EXPORT_DESC libraryExport{};
    libraryExport.Name = exportName.c_str();
    D3D12_DXIL_LIBRARY_DESC libraryDesc{};
    libraryDesc.DXILLibrary.pShaderBytecode = desc.LibraryBytecode.data();
    libraryDesc.DXILLibrary.BytecodeLength = desc.LibraryBytecode.size();
    libraryDesc.NumExports = 1;
    libraryDesc.pExports = &libraryExport;

    D3D12_GLOBAL_ROOT_SIGNATURE globalRoot{};
    globalRoot.pGlobalRootSignature = m_rootSignature.Get();

    D3D12_RAYTRACING_SHADER_CONFIG shaderConfig{};
    shaderConfig.MaxAttributeSizeInBytes = 8;
    shaderConfig.MaxPayloadSizeInBytes = 32;

    D3D12_RAYTRACING_PIPELINE_CONFIG pipelineConfig{};
    pipelineConfig.MaxTraceRecursionDepth = desc.MaxRecursionDepth;

    D3D12_STATE_SUBOBJECT subobjects[4]{};
    subobjects[0].Type = D3D12_STATE_SUBOBJECT_TYPE_DXIL_LIBRARY;
    subobjects[0].pDesc = &libraryDesc;
    subobjects[1].Type = D3D12_STATE_SUBOBJECT_TYPE_GLOBAL_ROOT_SIGNATURE;
    subobjects[1].pDesc = &globalRoot;
    subobjects[2].Type = D3D12_STATE_SUBOBJECT_TYPE_RAYTRACING_SHADER_CONFIG;
    subobjects[2].pDesc = &shaderConfig;
    subobjects[3].Type = D3D12_STATE_SUBOBJECT_TYPE_RAYTRACING_PIPELINE_CONFIG;
    subobjects[3].pDesc = &pipelineConfig;

    D3D12_STATE_OBJECT_DESC stateDesc{};
    stateDesc.Type = D3D12_STATE_OBJECT_TYPE_RAYTRACING_PIPELINE;
    stateDesc.NumSubobjects = 4;
    stateDesc.pSubobjects = subobjects;

    if (FAILED(device5->CreateStateObject(&stateDesc, IID_PPV_ARGS(&m_stateObject))))
    {
        AETHER_LOG_ERROR("D3D12", "RayTracing: CreateStateObject failed");
        return false;
    }
    if (FAILED(m_stateObject.As(&m_properties)))
    {
        return false;
    }

    const void* shaderId = m_properties->GetShaderIdentifier(exportName.c_str());
    if (!shaderId)
    {
        AETHER_LOG_ERROR("D3D12", "RayTracing: missing RayGen shader identifier");
        return false;
    }

    RHIBufferDesc tableDesc{};
    tableDesc.SizeInBytes = D3D12_SHADER_IDENTIFIER_SIZE_IN_BYTES;
    tableDesc.Usage = RHIBufferUsage::None;
    tableDesc.CPUAccessible = true;
    tableDesc.DebugName = "RTRayGenShaderTable";
    m_shaderTable = std::make_unique<D3D12Buffer>();
    if (!m_shaderTable->Initialize(device5, tableDesc, std::move(tracker)))
    {
        return false;
    }
    std::memcpy(m_shaderTable->Map(), shaderId, D3D12_SHADER_IDENTIFIER_SIZE_IN_BYTES);
    m_shaderTable->Unmap();
    m_valid = true;
    return true;
}

std::unique_ptr<RHIRayTracingScene> D3D12RayTracing::CreateScene(
    const RHIRayTracingSceneDesc& desc, RHICommandQueue& queue)
{
    auto scene = std::make_unique<D3D12RayTracingScene>();
    return scene->Initialize(m_device5, desc, queue, m_memoryTracker, m_blasCache)
        ? std::move(scene) : nullptr;
}

std::unique_ptr<RHIRayTracingPipeline> D3D12RayTracing::CreatePipeline(
    const RHIRayTracingPipelineDesc& desc)
{
    auto pipeline = std::make_unique<D3D12RayTracingPipeline>();
    return pipeline->Initialize(m_device5, desc, m_memoryTracker)
        ? std::move(pipeline) : nullptr;
}

bool D3D12RayTracing::Dispatch(
    RHICommandList& commandList, const RHIRayTracingDispatchDesc& desc)
{
    auto* pipeline = static_cast<D3D12RayTracingPipeline*>(desc.Pipeline);
    auto* scene = static_cast<D3D12RayTracingScene*>(desc.Bindings.Scene);
    auto* nativeHeap = static_cast<D3D12DescriptorHeap*>(desc.DescriptorHeap);
    auto* list = static_cast<D3D12CommandList&>(commandList).GetNativeList4();
    if (!pipeline || !pipeline->IsValid() || !scene || !nativeHeap || !list ||
        !desc.Constants || !desc.Bindings.GBuffer0 || !desc.Bindings.GBuffer1 ||
        !desc.Bindings.Depth || !desc.Bindings.HDR || !desc.Bindings.Output ||
        !desc.Bindings.MaterialBuffer || desc.Width == 0 || desc.Height == 0)
    {
        return false;
    }

    if (desc.RebuildTLAS)
    {
        scene->BuildTLAS(list, desc.FrameIndex);
    }

    const D3D12_GPU_VIRTUAL_ADDRESS tlasAddress =
        scene->GetTLASAddress(desc.RebuildTLAS ? desc.FrameIndex : 0);
    if (!tlasAddress)
    {
        return false;
    }

    const uint32_t base = desc.DescriptorOffset;
    const uint32_t descriptorSize = m_device5->GetDescriptorHandleIncrementSize(
        D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    D3D12_CPU_DESCRIPTOR_HANDLE cpuBase =
        nativeHeap->GetNativeHeap()->GetCPUDescriptorHandleForHeapStart();
    cpuBase.ptr += static_cast<SIZE_T>(base) * descriptorSize;

    const auto writeTextureSRV = [this, cpuBase, descriptorSize](
        uint32_t slot, const RHITexture* texture)
    {
        D3D12_CPU_DESCRIPTOR_HANDLE handle = cpuBase;
        handle.ptr += static_cast<SIZE_T>(slot) * descriptorSize;
        D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
        srv.Format = D3D12Compat::ToShaderResourceFormat(texture->GetFormat());
        srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
        srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        srv.Texture2D.MipLevels = 1;
        m_device5->CreateShaderResourceView(
            static_cast<const D3D12Texture*>(texture)->GetNativeResource(),
            &srv, handle);
    };

    writeTextureSRV(0, desc.Bindings.GBuffer0);
    writeTextureSRV(1, desc.Bindings.GBuffer1);
    writeTextureSRV(2, desc.Bindings.Depth);
    writeTextureSRV(3, desc.Bindings.HDR);

    // t4: top-level acceleration structure
    {
        D3D12_CPU_DESCRIPTOR_HANDLE handle = cpuBase;
        handle.ptr += static_cast<SIZE_T>(4) * descriptorSize;
        D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
        srv.ViewDimension = D3D12_SRV_DIMENSION_RAYTRACING_ACCELERATION_STRUCTURE;
        srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        srv.RaytracingAccelerationStructure.Location = tlasAddress;
        m_device5->CreateShaderResourceView(nullptr, &srv, handle);
    }

    // t5: per-instance material structured buffer
    {
        D3D12_CPU_DESCRIPTOR_HANDLE handle = cpuBase;
        handle.ptr += static_cast<SIZE_T>(5) * descriptorSize;
        const auto* materialBuffer =
            static_cast<const D3D12Buffer*>(desc.Bindings.MaterialBuffer);
        D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
        srv.Format = DXGI_FORMAT_UNKNOWN;
        srv.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
        srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        srv.Buffer.FirstElement = 0;
        srv.Buffer.NumElements = static_cast<UINT>(
            desc.Bindings.MaterialBuffer->GetSizeInBytes() / 32u);
        srv.Buffer.StructureByteStride = 32u;
        m_device5->CreateShaderResourceView(
            materialBuffer->GetNativeResource(), &srv, handle);
    }

    // u0: HDR ray tracing output
    {
        D3D12_CPU_DESCRIPTOR_HANDLE handle = cpuBase;
        handle.ptr += static_cast<SIZE_T>(6) * descriptorSize;
        D3D12_UNORDERED_ACCESS_VIEW_DESC uav{};
        uav.Format = D3D12Compat::ToShaderResourceFormat(desc.Bindings.Output->GetFormat());
        uav.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
        uav.Texture2D.MipSlice = 0;
        m_device5->CreateUnorderedAccessView(
            static_cast<const D3D12Texture*>(desc.Bindings.Output)->GetNativeResource(),
            nullptr, &uav, handle);
    }

    ID3D12DescriptorHeap* heaps[] = { nativeHeap->GetNativeHeap() };
    list->SetPipelineState1(pipeline->GetStateObject());
    list->SetComputeRootSignature(pipeline->GetRootSignature());
    list->SetDescriptorHeaps(1, heaps);
    list->SetComputeRootConstantBufferView(0,
        static_cast<D3D12Buffer*>(desc.Constants)->GetNativeResource()
            ->GetGPUVirtualAddress());
    D3D12_GPU_DESCRIPTOR_HANDLE srvTable{};
    srvTable.ptr = nativeHeap->GetGPUHandle(base).GPUHandle;
    D3D12_GPU_DESCRIPTOR_HANDLE uavTable{};
    uavTable.ptr = nativeHeap->GetGPUHandle(base + 6).GPUHandle;
    list->SetComputeRootDescriptorTable(1, srvTable);
    list->SetComputeRootDescriptorTable(2, uavTable);

    const D3D12_GPU_VIRTUAL_ADDRESS tableAddress = pipeline->GetShaderTableAddress();
    D3D12_DISPATCH_RAYS_DESC rays{};
    rays.RayGenerationShaderRecord.StartAddress = tableAddress;
    rays.RayGenerationShaderRecord.SizeInBytes = D3D12_SHADER_IDENTIFIER_SIZE_IN_BYTES;
    // Inline RayQuery uses no miss/hit shaders, but keep valid aligned table
    // addresses for drivers that validate them even when SizeInBytes is zero.
    rays.MissShaderTable.StartAddress = tableAddress;
    rays.MissShaderTable.SizeInBytes = 0;
    rays.MissShaderTable.StrideInBytes = D3D12_SHADER_IDENTIFIER_SIZE_IN_BYTES;
    rays.HitGroupTable.StartAddress = tableAddress;
    rays.HitGroupTable.SizeInBytes = 0;
    rays.HitGroupTable.StrideInBytes = D3D12_SHADER_IDENTIFIER_SIZE_IN_BYTES;
    rays.Width = desc.Width;
    rays.Height = desc.Height;
    rays.Depth = 1;
    list->DispatchRays(&rays);
    return true;
}

} // namespace Aether::RHI
