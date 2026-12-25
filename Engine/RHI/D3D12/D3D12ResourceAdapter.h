#pragma once

#include <d3d12.h>

namespace Aether::RHI
{

// Internal mixin shared by D3D12Buffer and D3D12Texture so command-list
// barriers and descriptor views can retrieve the native resource without
// knowing the concrete resource kind.
class D3D12ResourceAdapter
{
public:
    virtual ~D3D12ResourceAdapter() = default;
    virtual ID3D12Resource* GetNativeResource() const = 0;
};

} // namespace Aether::RHI
