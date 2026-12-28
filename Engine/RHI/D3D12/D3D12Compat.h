#pragma once

#include <d3d12.h>
#include <dxgi1_6.h>
#include <string>
#include <string_view>
#include <windows.h>

#include "RHI/RHITypes.h"

namespace Aether::RHI::D3D12Compat
{

inline std::wstring Utf8ToWide(std::string_view utf8)
{
    if (utf8.empty())
    {
        return {};
    }

    const int length = MultiByteToWideChar(
        CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
    if (length <= 0)
    {
        return {};
    }

    std::wstring result(static_cast<std::size_t>(length), L'\0');
    MultiByteToWideChar(
        CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()),
        result.data(), length);
    return result;
}

inline DXGI_FORMAT ToDXGI(RHIFormat format)
{
    switch (format)
    {
    case RHIFormat::R8G8B8A8_UNORM: return DXGI_FORMAT_R8G8B8A8_UNORM;
    case RHIFormat::R8G8B8A8_UNORM_SRGB: return DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
    case RHIFormat::R16G16B16A16_FLOAT: return DXGI_FORMAT_R16G16B16A16_FLOAT;
    case RHIFormat::R32G32_FLOAT: return DXGI_FORMAT_R32G32_FLOAT;
    case RHIFormat::R32G32B32_FLOAT: return DXGI_FORMAT_R32G32B32_FLOAT;
    case RHIFormat::R32G32B32A32_FLOAT: return DXGI_FORMAT_R32G32B32A32_FLOAT;
    case RHIFormat::R16_UINT: return DXGI_FORMAT_R16_UINT;
    case RHIFormat::R32_UINT: return DXGI_FORMAT_R32_UINT;
    case RHIFormat::D32_FLOAT: return DXGI_FORMAT_D32_FLOAT;
    case RHIFormat::D24_UNORM_S8_UINT: return DXGI_FORMAT_D24_UNORM_S8_UINT;
    case RHIFormat::R32_FLOAT: return DXGI_FORMAT_R32_FLOAT;
    case RHIFormat::Unknown:
    default: return DXGI_FORMAT_UNKNOWN;
    }
}

inline DXGI_FORMAT ToShaderResourceFormat(RHIFormat format)
{
    switch (format)
    {
    case RHIFormat::D32_FLOAT: return DXGI_FORMAT_R32_FLOAT;
    case RHIFormat::D24_UNORM_S8_UINT: return DXGI_FORMAT_R24_UNORM_X8_TYPELESS;
    default: return ToDXGI(format);
    }
}

inline D3D12_COMMAND_LIST_TYPE ToCommandListType(RHICommandQueueType type)
{
    switch (type)
    {
    case RHICommandQueueType::Compute: return D3D12_COMMAND_LIST_TYPE_COMPUTE;
    case RHICommandQueueType::Copy: return D3D12_COMMAND_LIST_TYPE_COPY;
    case RHICommandQueueType::Direct:
    default: return D3D12_COMMAND_LIST_TYPE_DIRECT;
    }
}

inline D3D12_RESOURCE_STATES ToResourceState(RHIResourceState state)
{
    switch (state)
    {
    case RHIResourceState::RenderTarget: return D3D12_RESOURCE_STATE_RENDER_TARGET;
    case RHIResourceState::DepthWrite: return D3D12_RESOURCE_STATE_DEPTH_WRITE;
    case RHIResourceState::DepthRead: return D3D12_RESOURCE_STATE_DEPTH_READ;
    case RHIResourceState::ShaderResource: return D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE |
                                                   D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
    case RHIResourceState::UnorderedAccess: return D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
    case RHIResourceState::CopyDest: return D3D12_RESOURCE_STATE_COPY_DEST;
    case RHIResourceState::CopySource: return D3D12_RESOURCE_STATE_COPY_SOURCE;
    case RHIResourceState::IndirectArgument: return D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT;
    case RHIResourceState::Present: return D3D12_RESOURCE_STATE_PRESENT;
    case RHIResourceState::Common:
    default: return D3D12_RESOURCE_STATE_COMMON;
    }
}

inline D3D12_RESOURCE_FLAGS ToTextureFlags(RHITextureUsage usage)
{
    D3D12_RESOURCE_FLAGS flags = D3D12_RESOURCE_FLAG_NONE;
    if (HasFlag(usage, RHITextureUsage::RenderTarget))
    {
        flags |= D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
    }
    if (HasFlag(usage, RHITextureUsage::DepthStencil))
    {
        flags |= D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;
    }
    if (HasFlag(usage, RHITextureUsage::UnorderedAccess))
    {
        flags |= D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
    }
    return flags;
}

inline D3D12_DESCRIPTOR_HEAP_TYPE ToHeapType(RHIDescriptorHeapType type)
{
    switch (type)
    {
    case RHIDescriptorHeapType::RTV: return D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
    case RHIDescriptorHeapType::DSV: return D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
    case RHIDescriptorHeapType::Sampler: return D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER;
    case RHIDescriptorHeapType::CBV_SRV_UAV:
    default: return D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
    }
}

inline D3D12_DESCRIPTOR_RANGE_TYPE ToDescriptorRangeType(RHIDescriptorType type)
{
    switch (type)
    {
    case RHIDescriptorType::CBV: return D3D12_DESCRIPTOR_RANGE_TYPE_CBV;
    case RHIDescriptorType::UAV: return D3D12_DESCRIPTOR_RANGE_TYPE_UAV;
    case RHIDescriptorType::Sampler: return D3D12_DESCRIPTOR_RANGE_TYPE_SAMPLER;
    case RHIDescriptorType::SRV:
    default: return D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
    }
}

inline D3D12_SHADER_VISIBILITY ToShaderVisibility(RHIShaderVisibility visibility)
{
    switch (visibility)
    {
    case RHIShaderVisibility::Vertex: return D3D12_SHADER_VISIBILITY_VERTEX;
    case RHIShaderVisibility::Pixel: return D3D12_SHADER_VISIBILITY_PIXEL;
    case RHIShaderVisibility::Compute: return D3D12_SHADER_VISIBILITY_ALL; // Compute root signatures use ALL
    case RHIShaderVisibility::All:
    default: return D3D12_SHADER_VISIBILITY_ALL;
    }
}

inline D3D12_PRIMITIVE_TOPOLOGY ToPrimitiveTopology(RHIPrimitiveTopology topology)
{
    switch (topology)
    {
    case RHIPrimitiveTopology::TriangleStrip: return D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP;
    case RHIPrimitiveTopology::LineList: return D3D_PRIMITIVE_TOPOLOGY_LINELIST;
    case RHIPrimitiveTopology::PointList: return D3D_PRIMITIVE_TOPOLOGY_POINTLIST;
    case RHIPrimitiveTopology::TriangleList:
    default: return D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST;
    }
}

inline D3D12_PRIMITIVE_TOPOLOGY_TYPE ToPrimitiveTopologyType(RHIPrimitiveTopology topology)
{
    switch (topology)
    {
    case RHIPrimitiveTopology::TriangleStrip:
    case RHIPrimitiveTopology::TriangleList:
    default: return D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    case RHIPrimitiveTopology::LineList: return D3D12_PRIMITIVE_TOPOLOGY_TYPE_LINE;
    case RHIPrimitiveTopology::PointList: return D3D12_PRIMITIVE_TOPOLOGY_TYPE_POINT;
    }
}

inline D3D12_CULL_MODE ToCullMode(RHICullMode mode)
{
    switch (mode)
    {
    case RHICullMode::None: return D3D12_CULL_MODE_NONE;
    case RHICullMode::Front: return D3D12_CULL_MODE_FRONT;
    case RHICullMode::Back:
    default: return D3D12_CULL_MODE_BACK;
    }
}

inline D3D12_FILL_MODE ToFillMode(RHIFillMode mode)
{
    switch (mode)
    {
    case RHIFillMode::Wireframe: return D3D12_FILL_MODE_WIREFRAME;
    case RHIFillMode::Solid:
    default: return D3D12_FILL_MODE_SOLID;
    }
}

inline RHIDescriptorHandle ToPublicHandle(
    D3D12_CPU_DESCRIPTOR_HANDLE cpu, D3D12_GPU_DESCRIPTOR_HANDLE gpu, uint32_t index)
{
    RHIDescriptorHandle handle{};
    handle.CPUHandle = cpu.ptr;
    handle.GPUHandle = gpu.ptr;
    handle.Index = index;
    handle.Valid = (cpu.ptr != 0);
    return handle;
}

inline D3D12_CPU_DESCRIPTOR_HANDLE ToCPUHandle(const RHIDescriptorHandle& handle)
{
    return D3D12_CPU_DESCRIPTOR_HANDLE{ static_cast<SIZE_T>(handle.CPUHandle) };
}

} // namespace Aether::RHI::D3D12Compat
