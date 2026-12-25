#include "RHI/D3D12/D3D12Backend.h"

#include "RHI/D3D12/Device/D3D12Device.h"

namespace Aether::RHI
{

std::unique_ptr<RHIDevice> RHICreateD3D12Device()
{
    auto device = std::make_unique<D3D12Device>();
    return device->Initialize() ? std::move(device) : nullptr;
}

} // namespace Aether::RHI
