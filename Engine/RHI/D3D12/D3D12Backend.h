#pragma once

#include <memory>

#include "RHI/RHIDevice.h"

namespace Aether::RHI
{

// Creates the D3D12 backend independently of any application or renderer.
std::unique_ptr<RHIDevice> RHICreateD3D12Device();

} // namespace Aether::RHI
