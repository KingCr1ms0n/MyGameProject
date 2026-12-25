#include "RHI/D3D12/Device/D3D12Device.h"

#include <string_view>
#include <vector>

#include <d3d12sdklayers.h>
#include <dxgidebug.h>

#include "Core/Logging/Log.h"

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

const char* FeatureLevelName(D3D_FEATURE_LEVEL level)
{
    switch (level)
    {
    case D3D_FEATURE_LEVEL_12_1: return "12_1";
    case D3D_FEATURE_LEVEL_12_0: return "12_0";
    case D3D_FEATURE_LEVEL_11_1: return "11_1";
    case D3D_FEATURE_LEVEL_11_0: return "11_0";
    default: return "unknown";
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
    m_adapterName = bestDesc.Description;
    m_dedicatedVideoMemory = bestDesc.DedicatedVideoMemory;
    return true;
}

bool D3D12Device::Initialize()
{
    EnableDebugLayer();

    const UINT factoryFlags = m_debugLayerEnabled ? DXGI_CREATE_FACTORY_DEBUG : 0;
    if (FAILED(CreateDXGIFactory2(factoryFlags, IID_PPV_ARGS(&m_factory))))
    {
        AETHER_LOG_ERROR("D3D12", "Failed to create DXGI factory");
        return false;
    }

    if (!SelectAdapter())
    {
        return false;
    }

    bool created = false;
    for (D3D_FEATURE_LEVEL level : kFeatureLevels)
    {
        if (SUCCEEDED(D3D12CreateDevice(
                m_adapter.Get(), level, IID_PPV_ARGS(&m_device))))
        {
            m_featureLevel = level;
            created = true;
            break;
        }
    }

    if (!created)
    {
        AETHER_LOG_ERROR("D3D12", "D3D12CreateDevice failed for all supported feature levels");
        return false;
    }

    m_device.As(&m_infoQueue);

    AETHER_LOG_INFO("D3D12", "Adapter: ", ToUtf8(m_adapterName),
        " (dedicated VRAM = ", m_dedicatedVideoMemory / (1024ULL * 1024ULL), " MB)");
    AETHER_LOG_INFO("D3D12", "Feature Level: ", FeatureLevelName(m_featureLevel));

    return true;
}

uint32_t D3D12Device::FlushDebugMessages()
{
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

    return errorCount;
}

void D3D12Device::Shutdown()
{
    FlushDebugMessages();

    m_infoQueue.Reset();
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
}

} // namespace Aether::RHI
