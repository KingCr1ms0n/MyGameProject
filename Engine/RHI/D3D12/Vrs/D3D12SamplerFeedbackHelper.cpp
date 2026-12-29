#include "RHI/D3D12/Vrs/D3D12SamplerFeedbackHelper.h"

#include <algorithm>

#include <wrl/client.h>

namespace Aether::RHI::D3D12Vrs
{

bool CreateFeedbackTexture(
    ID3D12Device* device,
    const Capabilities& caps,
    uint32_t pairedWidth,
    uint32_t pairedHeight,
    ID3D12Resource** outTexture) noexcept
{
    if (!device || !outTexture || !caps.SupportsSamplerFeedback() ||
        pairedWidth == 0u || pairedHeight == 0u)
    {
        return false;
    }
    *outTexture = nullptr;

    D3D12_FEATURE_DATA_FORMAT_SUPPORT formatSupport{};
    formatSupport.Format = DXGI_FORMAT_R8G8_UINT;
    if (FAILED(device->CheckFeatureSupport(
            D3D12_FEATURE_FORMAT_SUPPORT, &formatSupport, sizeof(formatSupport))) ||
        (formatSupport.Support2 & D3D12_FORMAT_SUPPORT2_SAMPLER_FEEDBACK) == 0)
    {
        return false;
    }

    constexpr uint32_t kFeedbackTileSize = 32u;
    D3D12_RESOURCE_DESC desc{};
    desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    desc.Alignment = 0;
    desc.Width = std::max(1u, (pairedWidth + kFeedbackTileSize - 1u) / kFeedbackTileSize);
    desc.Height = std::max(1u, (pairedHeight + kFeedbackTileSize - 1u) / kFeedbackTileSize);
    desc.DepthOrArraySize = 1;
    desc.MipLevels = 1;
    desc.Format = DXGI_FORMAT_R8G8_UINT;
    desc.SampleDesc.Count = 1;
    desc.SampleDesc.Quality = 0;
    desc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
    desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;

    D3D12_HEAP_PROPERTIES heapProps{};
    heapProps.Type = D3D12_HEAP_TYPE_DEFAULT;
    heapProps.CPUPageProperty = D3D12_CPU_PAGE_PROPERTY_UNKNOWN;
    heapProps.MemoryPoolPreference = D3D12_MEMORY_POOL_UNKNOWN;
    heapProps.CreationNodeMask = 0;
    heapProps.VisibleNodeMask = 0;

    Microsoft::WRL::ComPtr<ID3D12Resource> resource;
    if (FAILED(device->CreateCommittedResource(
            &heapProps, D3D12_HEAP_FLAG_NONE, &desc,
            D3D12_RESOURCE_STATE_UNORDERED_ACCESS, nullptr,
            IID_PPV_ARGS(&resource))))
    {
        return false;
    }
    *outTexture = resource.Detach();
    return true;
}

bool CreateSamplerFeedbackUAV(
    ID3D12Device* device,
    const Capabilities& caps,
    ID3D12Resource* pairedTexture,
    ID3D12Resource* feedbackTexture,
    D3D12_CPU_DESCRIPTOR_HANDLE destDescriptor) noexcept
{
    if (!device || !pairedTexture || !feedbackTexture ||
        destDescriptor.ptr == 0 || !caps.SupportsSamplerFeedback())
    {
        return false;
    }
    Microsoft::WRL::ComPtr<ID3D12Device8> device8;
    if (FAILED(device->QueryInterface(IID_PPV_ARGS(&device8))))
    {
        return false;
    }
    device8->CreateSamplerFeedbackUnorderedAccessView(
        pairedTexture, feedbackTexture, destDescriptor);
    return true;
}

} // namespace Aether::RHI::D3D12Vrs
