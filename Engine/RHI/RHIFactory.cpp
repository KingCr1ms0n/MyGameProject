#include "RHI/RHIDevice.h"

#include "RHI/D3D12/D3D12Backend.h"

namespace Aether::RHI
{

std::unique_ptr<RHIDevice> RHICreateDevice(RHIBackend backend)
{
    switch (backend)
    {
    case RHIBackend::D3D12:
        return RHICreateD3D12Device();
    default:
        return nullptr;
    }
}

} // namespace Aether::RHI
