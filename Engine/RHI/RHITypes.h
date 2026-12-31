#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

#define AETHER_RHI_DECLARE_FLAGS(EnumType)                                           \
    constexpr EnumType operator|(EnumType a, EnumType b)                             \
    {                                                                                \
        return static_cast<EnumType>(static_cast<uint32_t>(a) | static_cast<uint32_t>(b)); \
    }                                                                                \
    constexpr EnumType operator&(EnumType a, EnumType b)                             \
    {                                                                                \
        return static_cast<EnumType>(static_cast<uint32_t>(a) & static_cast<uint32_t>(b)); \
    }                                                                                \
    constexpr bool HasFlag(EnumType value, EnumType flag)                            \
    {                                                                                \
        return (static_cast<uint32_t>(value) & static_cast<uint32_t>(flag)) != 0;     \
    }

namespace Aether::RHI
{

// RHI public headers deliberately contain no platform graphics API includes.
// Backend-specific types live exclusively under Engine/RHI/D3D12/.

enum class RHIBackend : uint32_t
{
    D3D12
};

enum class RHIFeatureLevel : uint32_t
{
    Level11_0,
    Level11_1,
    Level12_0,
    Level12_1
};

enum class RHIFormat : uint32_t
{
    Unknown,
    R8G8B8A8_UNORM,
    R8G8B8A8_UNORM_SRGB,
    R16G16B16A16_FLOAT,
    R32G32_FLOAT,
    R32G32B32_FLOAT,
    R32G32B32A32_FLOAT,
    R16_UINT,
    R32_UINT,
    D32_FLOAT,
    D24_UNORM_S8_UINT,
    R32_FLOAT
};

enum class RHICommandQueueType : uint32_t
{
    Direct,
    Compute,
    Copy
};

enum class RHIResourceState : uint32_t
{
    Common,
    RenderTarget,
    DepthWrite,
    DepthRead,
    ShaderResource,
    UnorderedAccess,
    CopyDest,
    CopySource,
    IndirectArgument,
    Present
};

enum class RHIBufferUsage : uint32_t
{
    None = 0,
    Vertex = 1u << 0,
    Index = 1u << 1,
    Constant = 1u << 2,
    Structured = 1u << 3,
    CopyDest = 1u << 4,
    CopySource = 1u << 5,
    Readback = 1u << 6,
    RayTracing = 1u << 7,
    RayTracingScratch = 1u << 8,
    Indirect = 1u << 9,
    UnorderedAccess = 1u << 10
};
AETHER_RHI_DECLARE_FLAGS(RHIBufferUsage)

enum class RHITextureUsage : uint32_t
{
    None = 0,
    RenderTarget = 1u << 0,
    DepthStencil = 1u << 1,
    ShaderResource = 1u << 2,
    UnorderedAccess = 1u << 3,
    CopyDest = 1u << 4
};
AETHER_RHI_DECLARE_FLAGS(RHITextureUsage)

enum class RHITextureDimension : uint32_t
{
    Texture2D,
    TextureCube,
    // An array of cube maps. DepthOrArraySize specifies the number of cubes;
    // the underlying resource has 6 * DepthOrArraySize array slices.
    TextureCubeArray
};

enum class RHIDescriptorType : uint32_t
{
    CBV,
    SRV,
    UAV,
    RTV,
    DSV,
    Sampler
};

enum class RHIDescriptorHeapType : uint32_t
{
    CBV_SRV_UAV,
    RTV,
    DSV,
    Sampler
};

enum class RHIShaderVisibility : uint32_t
{
    All = 0,
    Vertex = 1,
    Pixel = 2,
    Compute = 4
};

enum class RHIPrimitiveTopology : uint32_t
{
    TriangleList,
    TriangleStrip,
    LineList,
    PointList
};

enum class RHICullMode : uint32_t
{
    None,
    Front,
    Back
};

enum class RHIFillMode : uint32_t
{
    Solid,
    Wireframe
};

// Opaque descriptor handle. Only the backend interprets the numeric fields;
// upper layers pass handles back to RHICommandList / RHIDescriptorHeap.
struct RHIDescriptorHandle
{
    uint64_t CPUHandle = 0;
    uint64_t GPUHandle = 0;
    uint32_t Index = 0;
    bool Valid = false;
};

struct RHIBufferDesc
{
    uint64_t SizeInBytes = 0;
    RHIBufferUsage Usage = RHIBufferUsage::None;
    bool CPUAccessible = false;
    // Non-zero for structured buffers (SRV/UAV element stride).
    uint32_t StructureByteStride = 0;
    const char* DebugName = nullptr;
};

struct RHITextureDesc
{
    uint32_t Width = 0;
    uint32_t Height = 0;
    uint16_t DepthOrArraySize = 1;
    uint16_t MipLevels = 1;
    RHIFormat Format = RHIFormat::R8G8B8A8_UNORM;
    RHITextureUsage Usage = RHITextureUsage::RenderTarget;
    RHIResourceState InitialState = RHIResourceState::Common;
    RHITextureDimension Dimension = RHITextureDimension::Texture2D;
    // Creates a typeless backing resource (D32_FLOAT -> R32_TYPELESS) so the
    // same texture can be bound both as a DSV and as a shader-readable depth SRV.
    bool Typeless = false;
    // Optional optimized clear value for color render targets. When unset,
    // the RT accepts ClearRenderTargetView with any value without a debug
    // warning (useful for post-processing targets cleared with dynamic colors).
    std::optional<std::array<float, 4>> ClearColor;
    const char* DebugName = nullptr;
};

struct RHIDescriptorHeapDesc
{
    RHIDescriptorHeapType Type = RHIDescriptorHeapType::CBV_SRV_UAV;
    uint32_t Capacity = 1;
    bool ShaderVisible = false;
};

struct RHIDescriptorRangeDesc
{
    RHIDescriptorType Type = RHIDescriptorType::SRV;
    uint32_t BaseRegister = 0;
    uint32_t Count = 1;
    uint32_t RegisterSpace = 0;
};

struct RHIDescriptorTableDesc
{
    std::vector<RHIDescriptorRangeDesc> Ranges;
    RHIShaderVisibility Visibility = RHIShaderVisibility::All;
};

enum class RHISamplerFilter : uint32_t
{
    Point,
    Linear
};

enum class RHISamplerAddressMode : uint32_t
{
    Wrap,
    Clamp,
    Mirror
};

struct RHIStaticSamplerDesc
{
    uint32_t ShaderRegister = 0;
    RHISamplerFilter Filter = RHISamplerFilter::Linear;
    RHISamplerAddressMode AddressU = RHISamplerAddressMode::Clamp;
    RHISamplerAddressMode AddressV = RHISamplerAddressMode::Clamp;
    RHISamplerAddressMode AddressW = RHISamplerAddressMode::Clamp;
    // Comparison samplers perform hardware PCF via SampleCmpLevelZero using
    // LESS_EQUAL ( shadow depth <= stored depth means lit ).
    bool Comparison = false;
    // 1 = bilinear/trilinear; >1 enables anisotropic filtering on material maps.
    uint32_t MaxAnisotropy = 1;
};

struct RHIRootSignatureDesc
{
    std::vector<RHIDescriptorTableDesc> Tables;
    uint32_t RootConstantBufferCount = 0; // bound as b0 .. b(N-1), visibility ALL
    std::vector<RHIStaticSamplerDesc> StaticSamplers; // bound as s0 .. s(N-1), visibility PIXEL
};

struct RHIVertexAttributeDesc
{
    const char* SemanticName = nullptr;
    uint32_t SemanticIndex = 0;
    RHIFormat Format = RHIFormat::R32G32B32_FLOAT;
    uint32_t InputSlot = 0;
    uint32_t AlignedByteOffset = 0;
};

struct RHIShaderBytecode
{
    const void* Data = nullptr;
    uint32_t SizeInBytes = 0;
};

struct RHIGraphicsPipelineDesc
{
    const class RHIRootSignature* RootSignature = nullptr;
    RHIShaderBytecode VertexShader;
    RHIShaderBytecode PixelShader;
    std::vector<RHIVertexAttributeDesc> VertexAttributes;
    uint32_t VertexStrideInBytes = 0;
    RHIFormat ColorTargetFormat = RHIFormat::R8G8B8A8_UNORM;
    // Stage 7 multiple render targets (GBuffer). When non-empty, overrides
    // ColorTargetFormat; each entry maps to SV_Target[i].
    std::vector<RHIFormat> ColorTargetFormats;
    RHIFormat DepthStencilFormat = RHIFormat::Unknown;
    RHIPrimitiveTopology Topology = RHIPrimitiveTopology::TriangleList;
    RHICullMode CullMode = RHICullMode::Back;
    RHIFillMode FillMode = RHIFillMode::Solid;
    bool DepthTestEnabled = true;
    bool DepthWriteEnabled = true;
    bool AlphaBlendEnabled = false;
    // Rasterizer depth offsets (shadow depth pass uses slope-scaled bias).
    int32_t DepthBias = 0;
    float SlopeScaledDepthBias = 0.0f;
};

struct RHIComputePipelineDesc
{
    const class RHIRootSignature* RootSignature = nullptr;
    RHIShaderBytecode ComputeShader;
};

// Matches D3D12_DRAW_INDEXED_ARGUMENTS (20 bytes, 4-byte aligned).
struct RHIIndirectDrawIndexedArgs
{
    uint32_t IndexCountPerInstance = 0;
    uint32_t InstanceCount = 0;
    uint32_t StartIndexLocation = 0;
    int32_t BaseVertexLocation = 0;
    uint32_t StartInstanceLocation = 0;
};
static_assert(sizeof(RHIIndirectDrawIndexedArgs) == 20,
    "RHIIndirectDrawIndexedArgs layout mismatch");

} // namespace Aether::RHI
