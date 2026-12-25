#pragma once

#include <cstdint>
#include <d3d12.h>
#include <dxgi1_6.h>
#include <dxgidebug.h>
#include <string>
#include <wrl/client.h>

namespace Aether::RHI
{

class D3D12Device
{
public:
    bool Initialize();
    void Shutdown();

    ID3D12Device* GetDevice() const { return m_device.Get(); }
    IDXGIFactory2* GetFactory() const { return m_factory.Get(); }
    D3D_FEATURE_LEVEL GetFeatureLevel() const { return m_featureLevel; }
    const std::wstring& GetAdapterName() const { return m_adapterName; }
    uint64_t GetDedicatedVideoMemory() const { return m_dedicatedVideoMemory; }
    bool IsDebugLayerEnabled() const { return m_debugLayerEnabled; }
    bool IsGpuBasedValidationEnabled() const { return m_gpuBasedValidation; }

    // Drains the D3D12 Info Queue into the log.
    // Returns the count of Corruption/Error messages.
    uint32_t FlushDebugMessages();

private:
    bool EnableDebugLayer();
    bool SelectAdapter();

    Microsoft::WRL::ComPtr<ID3D12Debug> m_debugController;
    Microsoft::WRL::ComPtr<ID3D12Debug1> m_debugController1;
    Microsoft::WRL::ComPtr<IDXGIDebug1> m_dxgiDebug;
    Microsoft::WRL::ComPtr<IDXGIFactory6> m_factory;
    Microsoft::WRL::ComPtr<IDXGIAdapter1> m_adapter;
    Microsoft::WRL::ComPtr<ID3D12Device> m_device;
    Microsoft::WRL::ComPtr<ID3D12InfoQueue> m_infoQueue;

    D3D_FEATURE_LEVEL m_featureLevel = D3D_FEATURE_LEVEL_11_0;
    std::wstring m_adapterName;
    uint64_t m_dedicatedVideoMemory = 0;
    bool m_debugLayerEnabled = false;
    bool m_gpuBasedValidation = false;
};

} // namespace Aether::RHI
