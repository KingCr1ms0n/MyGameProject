#include "RHI/D3D12/Device/D3D12Device.h"

#include <string_view>
#include <vector>

#include <d3d12sdklayers.h>
#include <dxgidebug.h>

#include "Core/Logging/Log.h"
#include "RHI/D3D12/Buffer/D3D12Buffer.h"
#include "RHI/D3D12/CommandList/D3D12CommandList.h"
#include "RHI/D3D12/CommandQueue/D3D12CommandQueue.h"
#include "RHI/D3D12/Descriptor/D3D12DescriptorHeap.h"
#include "RHI/D3D12/Fence/D3D12Fence.h"
#include "RHI/D3D12/Pipeline/D3D12Pipeline.h"
#include "RHI/D3D12/SwapChain/D3D12SwapChain.h"
#include "RHI/D3D12/Texture/D3D12Texture.h"
#include "RHI/D3D12/Timing/D3D12TimestampQuery.h"
#include "RHI/D3D12/RayTracing/D3D12RayTracing.h"

namespace Aether::RHI
{

namespace
{
constexpr D3D_FEATURE_LEVEL kFeatureLevels[] = {
    D3D_FEATURE_LEVEL_12_1,
    D3D_FEATURE_LEVEL_12_0,
    D3D_FEATURE_LEVEL_11_1,
    D3D_FEATURE_LEVEL_11_0
};

const char* FeatureLevelName(RHIFeatureLevel level)
{
    switch (level)
    {
    case RHIFeatureLevel::Level12_1: return "12_1";
    case RHIFeatureLevel::Level12_0: return "12_0";
    case RHIFeatureLevel::Level11_1: return "11_1";
    case RHIFeatureLevel::Level11_0:
    default: return "11_0";
    }
}

std::string ToUtf8(std::wstring_view wide)
{
    if (wide.empty())
    {
        return {};
    }

    const int length = WideCharToMultiByte(
        CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()),
        nullptr, 0, nullptr, nullptr);
    if (length <= 0)
    {
        return {};
    }

    std::string result(static_cast<std::size_t>(length), '\0');
    WideCharToMultiByte(
        CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()),
        result.data(), length, nullptr, nullptr);
    return result;
}
} // namespace

bool D3D12Device::EnableDebugLayer()
{
#ifdef _DEBUG
    HRESULT hr = D3D12GetDebugInterface(IID_PPV_ARGS(&m_debugController));
    if (FAILED(hr))
    {
        AETHER_LOG_WARNING("D3D12", "D3D12 Debug Layer unavailable (hr=0x", std::hex,
            static_cast<uint32_t>(hr), std::dec, ")");
        return false;
    }

    m_debugController->EnableDebugLayer();
    m_debugLayerEnabled = true;

    if (SUCCEEDED(m_debugController.As(&m_debugController1)))
    {
        m_debugController1->SetEnableGPUBasedValidation(TRUE);
        m_debugController1->SetEnableSynchronizedCommandQueueValidation(TRUE);
        m_gpuBasedValidation = true;
    }

    if (FAILED(DXGIGetDebugInterface1(0, IID_PPV_ARGS(&m_dxgiDebug))))
    {
        AETHER_LOG_WARNING("D3D12", "DXGI Debug interface unavailable");
    }

    AETHER_LOG_INFO("D3D12", "Debug Layer enabled, GPU-Based Validation = ",
        m_gpuBasedValidation ? "on" : "off");
    return true;
#else
    return false;
#endif
}

bool D3D12Device::SelectAdapter()
{
    Microsoft::WRL::ComPtr<IDXGIAdapter1> bestAdapter;
    DXGI_ADAPTER_DESC1 bestDesc{};
    uint32_t candidateCount = 0;

    for (UINT index = 0; index < 32; ++index)
    {
        Microsoft::WRL::ComPtr<IDXGIAdapter1> adapter;
        const HRESULT hr = m_factory->EnumAdapterByGpuPreference(
            index,
            DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,
            IID_PPV_ARGS(&adapter));

        if (hr == DXGI_ERROR_NOT_FOUND)
        {
            break;
        }
        if (FAILED(hr))
        {
            continue;
        }

        DXGI_ADAPTER_DESC1 desc{};
        if (FAILED(adapter->GetDesc1(&desc)))
        {
            continue;
        }

        ++candidateCount;
        if (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)
        {
            continue;
        }

        if (!bestAdapter || desc.DedicatedVideoMemory > bestDesc.DedicatedVideoMemory)
        {
            bestAdapter = adapter;
            bestDesc = desc;
        }
    }

    if (!bestAdapter)
    {
        AETHER_LOG_ERROR("D3D12", "No hardware DXGI adapter found (candidates = ",
            candidateCount, ")");
        return false;
    }

    m_adapter = bestAdapter;
    m_adapterName = ToUtf8(bestDesc.Description);
    m_dedicatedVideoMemory = bestDesc.DedicatedVideoMemory;
    return true;
}

bool D3D12Device::Initialize()
{
    if (m_initialized)
    {
        return false;
    }

    EnableDebugLayer();

    const UINT factoryFlags = m_debugLayerEnabled ? DXGI_CREATE_FACTORY_DEBUG : 0;
    if (FAILED(CreateDXGIFactory2(factoryFlags, IID_PPV_ARGS(&m_factory))))
    {
        AETHER_LOG_ERROR("D3D12", "Failed to create DXGI factory");
        return false;
    }

    if (!SelectAdapter())
    {
        Shutdown();
        return false;
    }

    bool created = false;
    for (D3D_FEATURE_LEVEL level : kFeatureLevels)
    {
        if (SUCCEEDED(D3D12CreateDevice(
                m_adapter.Get(), level, IID_PPV_ARGS(&m_device))))
        {
            switch (level)
            {
            case D3D_FEATURE_LEVEL_12_1: m_featureLevel = RHIFeatureLevel::Level12_1; break;
            case D3D_FEATURE_LEVEL_12_0: m_featureLevel = RHIFeatureLevel::Level12_0; break;
            case D3D_FEATURE_LEVEL_11_1: m_featureLevel = RHIFeatureLevel::Level11_1; break;
            case D3D_FEATURE_LEVEL_11_0:
            default: m_featureLevel = RHIFeatureLevel::Level11_0; break;
            }
            created = true;
            break;
        }
    }

    if (!created)
    {
        AETHER_LOG_ERROR("D3D12", "D3D12CreateDevice failed for all supported feature levels");
        Shutdown();
        return false;
    }

    m_device.As(&m_infoQueue);
    m_memoryTracker = std::make_shared<GpuMemoryTracker>();

    D3D12_FEATURE_DATA_D3D12_OPTIONS5 options5{};
    if (SUCCEEDED(m_device->CheckFeatureSupport(
            D3D12_FEATURE_D3D12_OPTIONS5, &options5, sizeof(options5))))
    {
        m_rayTracingTier = options5.RaytracingTier;
        if (m_rayTracingTier >= D3D12_RAYTRACING_TIER_1_0)
        {
            m_device.As(&m_device5);
        }
    }
    if (!IsRayTracingSupported())
    {
        m_rayTracingTier = D3D12_RAYTRACING_TIER_NOT_SUPPORTED;
    }

    m_initialized = true;

    AETHER_LOG_INFO("D3D12", "Adapter: ", m_adapterName,
        " (dedicated VRAM = ", m_dedicatedVideoMemory / (1024ULL * 1024ULL), " MB)");
    AETHER_LOG_INFO("D3D12", "Feature Level: ", FeatureLevelName(m_featureLevel),
        ", Ray Tracing = ", IsRayTracingSupported()
            ? ("Tier 1." + std::to_string(
                  static_cast<uint32_t>(m_rayTracingTier) - 10u))
            : "unavailable");
    return true;
}

uint32_t D3D12Device::FlushDebugMessages()
{
    // Surface driver-level device loss (e.g. DXGI_ERROR_DEVICE_HUNG) with its
    // actual reason instead of only the downstream 0x887A0005 creation failure.
    if (m_device)
    {
        const HRESULT removedReason = m_device->GetDeviceRemovedReason();
        if (FAILED(removedReason))
        {
            AETHER_LOG_ERROR("D3D12", "Device removed reason: hr=0x", std::hex,
                static_cast<uint32_t>(removedReason), std::dec);
        }
    }

    if (!m_infoQueue)
    {
        return 0;
    }

    const uint64_t count = m_infoQueue->GetNumStoredMessagesAllowedByRetrievalFilter();
    uint32_t errorCount = 0;

    for (uint64_t i = 0; i < count; ++i)
    {
        SIZE_T messageLength = 0;
        if (FAILED(m_infoQueue->GetMessage(i, nullptr, &messageLength)) || messageLength == 0)
        {
            continue;
        }

        std::vector<uint8_t> buffer(messageLength);
        auto* message = reinterpret_cast<D3D12_MESSAGE*>(buffer.data());
        if (FAILED(m_infoQueue->GetMessage(i, message, &messageLength)))
        {
            continue;
        }

        const std::string description = message->pDescription ? message->pDescription : "";
        switch (message->Severity)
        {
        case D3D12_MESSAGE_SEVERITY_CORRUPTION:
        case D3D12_MESSAGE_SEVERITY_ERROR:
            ++errorCount;
            AETHER_LOG_ERROR("D3D12-Debug", description);
            break;
        case D3D12_MESSAGE_SEVERITY_WARNING:
            AETHER_LOG_WARNING("D3D12-Debug", description);
            break;
        default:
            break;
        }
    }

    if (count > 0)
    {
        m_infoQueue->ClearStoredMessages();
    }

    m_totalDebugErrors += errorCount;
    return errorCount;
}

void D3D12Device::Shutdown()
{
    FlushDebugMessages();

    m_infoQueue.Reset();
    m_memoryTracker.reset();
    m_device5.Reset();
    m_device.Reset();
    m_adapter.Reset();
    m_factory.Reset();

#ifdef _DEBUG
    if (m_dxgiDebug)
    {
        m_dxgiDebug->ReportLiveObjects(DXGI_DEBUG_ALL, DXGI_DEBUG_RLO_SUMMARY);
    }
    m_dxgiDebug.Reset();
    m_debugController1.Reset();
    m_debugController.Reset();
#endif

    m_debugLayerEnabled = false;
    m_gpuBasedValidation = false;
    m_initialized = false;
}

std::unique_ptr<RHICommandQueue> D3D12Device::CreateCommandQueue(RHICommandQueueType type)
{
    auto queue = std::make_unique<D3D12CommandQueue>();
    return queue->Initialize(m_device.Get(), type) ? std::move(queue) : nullptr;
}

std::unique_ptr<RHICommandList> D3D12Device::CreateCommandList(RHICommandQueueType type)
{
    auto list = std::make_unique<D3D12CommandList>();
    return list->Initialize(m_device.Get(), type) ? std::move(list) : nullptr;
}

std::unique_ptr<RHISwapChain> D3D12Device::CreateSwapChain(
    RHICommandQueue& presentingQueue,
    void* nativeWindow,
    uint32_t width,
    uint32_t height,
    uint32_t bufferCount)
{
    auto& nativeQueue = static_cast<D3D12CommandQueue&>(presentingQueue);
    auto swapChain = std::make_unique<D3D12SwapChain>();
    return swapChain->Initialize(*this, nativeQueue, nativeWindow, width, height, bufferCount)
        ? std::move(swapChain)
        : nullptr;
}

std::unique_ptr<RHIFence> D3D12Device::CreateFence()
{
    auto fence = std::make_unique<D3D12Fence>();
    return fence->Initialize(m_device.Get()) ? std::move(fence) : nullptr;
}

std::unique_ptr<RHITimestampQuery> D3D12Device::CreateTimestampQuery(
    uint32_t frameSlots, double timestampFrequency)
{
    if (timestampFrequency <= 0.0)
    {
        return nullptr;
    }
    auto query = std::make_unique<D3D12TimestampQuery>();
    return query->Initialize(
        m_device.Get(), timestampFrequency, frameSlots, m_memoryTracker)
        ? std::move(query) : nullptr;
}

std::unique_ptr<RHIRayTracing> D3D12Device::CreateRayTracing()
{
    if (!IsRayTracingSupported())
    {
        return nullptr;
    }
    return std::make_unique<D3D12RayTracing>(
        m_device5.Get(), m_memoryTracker, m_rayTracingTier);
}

std::unique_ptr<RHIBuffer> D3D12Device::CreateBuffer(const RHIBufferDesc& desc)
{
    auto buffer = std::make_unique<D3D12Buffer>();
    return buffer->Initialize(m_device.Get(), desc, m_memoryTracker)
        ? std::move(buffer) : nullptr;
}

std::unique_ptr<RHITexture> D3D12Device::CreateTexture(const RHITextureDesc& desc)
{
    auto texture = std::make_unique<D3D12Texture>();
    return texture->Initialize(m_device.Get(), desc, m_memoryTracker)
        ? std::move(texture) : nullptr;
}

std::unique_ptr<RHIDescriptorHeap> D3D12Device::CreateDescriptorHeap(
    const RHIDescriptorHeapDesc& desc)
{
    auto heap = std::make_unique<D3D12DescriptorHeap>();
    return heap->Initialize(m_device.Get(), desc) ? std::move(heap) : nullptr;
}

std::unique_ptr<RHIRootSignature> D3D12Device::CreateRootSignature(
    const RHIRootSignatureDesc& desc)
{
    auto signature = std::make_unique<D3D12RootSignature>();
    return signature->Initialize(m_device.Get(), desc) ? std::move(signature) : nullptr;
}

std::unique_ptr<RHIPipelineState> D3D12Device::CreateGraphicsPipeline(
    const RHIGraphicsPipelineDesc& desc)
{
    auto pipeline = std::make_unique<D3D12PipelineState>();
    return pipeline->Initialize(m_device.Get(), desc) ? std::move(pipeline) : nullptr;
}

std::unique_ptr<RHIPipelineState> D3D12Device::CreateComputePipeline(
    const RHIComputePipelineDesc& desc)
{
    auto pipeline = std::make_unique<D3D12PipelineState>();
    return pipeline->InitializeCompute(m_device.Get(), desc) ? std::move(pipeline) : nullptr;
}

} // namespace Aether::RHI
