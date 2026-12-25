#include "Renderer/Texture/EnvironmentMap.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "Core/Logging/Log.h"
#include "Core/Math/MathUtils.h"
#include "RHI/RHICommandList.h"
#include "RHI/RHICommandQueue.h"

namespace Aether::Renderer
{

namespace
{

constexpr uint32_t kCubeFaceCount = 6;

float SmoothStep(float edge0, float edge1, float x)
{
    const float t = Math::Clamp((x - edge0) / (edge1 - edge0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

} // namespace

Math::Vector3 EnvironmentMap::FaceDirection(uint32_t face, float u, float v)
{
    Math::Vector3 direction;
    switch (face)
    {
    case 0: direction = {  1.0f,  v, -u }; break; // +X
    case 1: direction = { -1.0f,  v,  u }; break; // -X
    case 2: direction = {  u,  1.0f, -v }; break; // +Y
    case 3: direction = {  u, -1.0f,  v }; break; // -Y
    case 4: direction = {  u,  v,  1.0f }; break; // +Z
    case 5: direction = { -u,  v, -1.0f }; break; // -Z
    default: direction = { 0.0f, 0.0f, 1.0f }; break;
    }
    return direction.Normalize();
}

uint16_t EnvironmentMap::FloatToHalf(float value)
{
    uint32_t bits = 0;
    std::memcpy(&bits, &value, sizeof(bits));
    const uint16_t sign = static_cast<uint16_t>((bits >> 16) & 0x8000u);
    int32_t exponent = static_cast<int32_t>((bits >> 23) & 0xFFu) - 127 + 15;
    const uint32_t mantissa = bits & 0x7FFFFFu;

    if (exponent <= 0)
    {
        if (exponent < -10)
        {
            return sign;
        }
        const uint32_t shifted = (mantissa | 0x800000u) >> static_cast<uint32_t>(14 - exponent);
        return static_cast<uint16_t>(sign | shifted);
    }
    if (exponent >= 31)
    {
        return static_cast<uint16_t>(sign | 0x7C00u);
    }
    return static_cast<uint16_t>(
        sign | (static_cast<uint32_t>(exponent) << 10) | (mantissa >> 13));
}

std::vector<uint16_t> EnvironmentMap::CreateProceduralSky(
    uint32_t faceSize, const SkyParams& params)
{
    std::vector<uint16_t> faces;
    if (faceSize == 0)
    {
        return faces;
    }

    const Math::Vector3 sunDirection = params.SunDirection.Normalize();
    const Math::Vector3 zenith{ 0.08f, 0.22f, 0.60f };
    const Math::Vector3 horizon{ 0.62f, 0.74f, 0.92f };
    const Math::Vector3 ground{ 0.16f, 0.13f, 0.10f };
    const Math::Vector3 sunColor{ 1.00f, 0.90f, 0.72f };

    faces.resize(static_cast<std::size_t>(kCubeFaceCount) * faceSize * faceSize * 4);
    for (uint32_t face = 0; face < kCubeFaceCount; ++face)
    {
        for (uint32_t y = 0; y < faceSize; ++y)
        {
            // v = +1 at the top row of each face (DirectX texture convention).
            const float v = 1.0f - (static_cast<float>(y) + 0.5f) * 2.0f / faceSize;
            for (uint32_t x = 0; x < faceSize; ++x)
            {
                const float u = (static_cast<float>(x) + 0.5f) * 2.0f / faceSize - 1.0f;
                const Math::Vector3 direction = FaceDirection(face, u, v);

                const float up = Math::Clamp(direction.Y, -1.0f, 1.0f);
                Math::Vector3 color = up >= 0.0f
                    ? horizon.Lerp(zenith, std::pow(up, 0.65f))
                    : horizon.Lerp(ground, std::pow(-up, 0.45f));
                color = color * params.SkyIntensity;

                const float sunDot = std::max(direction.Dot(sunDirection), 0.0f);
                const float disk = SmoothStep(0.996f, 0.999f, sunDot);
                const float glow = std::pow(sunDot, 48.0f);
                color = color + sunColor * (disk * params.SunIntensity + glow * 0.6f);

                const std::size_t offset =
                    ((static_cast<std::size_t>(face) * faceSize + y) * faceSize + x) * 4;
                faces[offset + 0] = FloatToHalf(color.X);
                faces[offset + 1] = FloatToHalf(color.Y);
                faces[offset + 2] = FloatToHalf(color.Z);
                faces[offset + 3] = FloatToHalf(1.0f);
            }
        }
    }
    return faces;
}

bool EnvironmentMap::Initialize(
    RHI::RHIDevice& device,
    RHI::RHICommandQueue& queue,
    RHI::RHIFence& fence,
    uint32_t faceSize,
    const uint16_t* rgba16fFaces,
    uint64_t halfFloatCount,
    const char* debugName)
{
    Shutdown();
    const uint64_t requiredHalfs =
        static_cast<uint64_t>(kCubeFaceCount) * faceSize * faceSize * 4;
    if (faceSize == 0 || !rgba16fFaces || halfFloatCount < requiredHalfs)
    {
        return false;
    }

    RHI::RHITextureDesc textureDesc{};
    textureDesc.Width = faceSize;
    textureDesc.Height = faceSize;
    textureDesc.DepthOrArraySize = 6;
    textureDesc.MipLevels = 1;
    textureDesc.Format = RHI::RHIFormat::R16G16B16A16_FLOAT;
    textureDesc.Dimension = RHI::RHITextureDimension::TextureCube;
    textureDesc.Usage = RHI::RHITextureUsage::ShaderResource |
                        RHI::RHITextureUsage::CopyDest;
    textureDesc.InitialState = RHI::RHIResourceState::ShaderResource;
    textureDesc.DebugName = debugName;
    m_texture = device.CreateTexture(textureDesc);

    RHI::RHIDescriptorHeapDesc heapDesc{};
    heapDesc.Type = RHI::RHIDescriptorHeapType::CBV_SRV_UAV;
    heapDesc.Capacity = 1;
    heapDesc.ShaderVisible = true;
    m_srvHeap = device.CreateDescriptorHeap(heapDesc);

    if (!m_texture || !m_srvHeap)
    {
        AETHER_LOG_ERROR("Renderer", "Failed to allocate environment map resources");
        Shutdown();
        return false;
    }
    m_srv = m_srvHeap->CreateShaderResourceView(*m_texture, 0);
    if (!m_srv.Valid)
    {
        AETHER_LOG_ERROR("Renderer", "Failed to create cube-map SRV");
        Shutdown();
        return false;
    }

    const uint32_t rowBytes = faceSize * 8u; // RGBA16F
    const uint32_t rowPitch = (rowBytes + 255u) & ~255u;
    const uint64_t faceUploadBytes = static_cast<uint64_t>(rowPitch) * faceSize;

    RHI::RHIBufferDesc uploadDesc{};
    uploadDesc.SizeInBytes = faceUploadBytes * kCubeFaceCount;
    uploadDesc.Usage = RHI::RHIBufferUsage::CopySource;
    uploadDesc.CPUAccessible = true;
    auto upload = device.CreateBuffer(uploadDesc);
    auto uploadList = device.CreateCommandList(RHI::RHICommandQueueType::Direct);
    if (!upload || !uploadList)
    {
        Shutdown();
        return false;
    }

    void* mapped = upload->Map();
    if (!mapped)
    {
        Shutdown();
        return false;
    }
    auto* dstBytes = static_cast<uint8_t*>(mapped);
    for (uint32_t face = 0; face < kCubeFaceCount; ++face)
    {
        const uint8_t* facePixels = reinterpret_cast<const uint8_t*>(
            rgba16fFaces + static_cast<std::size_t>(face) * faceSize * faceSize * 4);
        uint8_t* faceTarget = dstBytes + face * faceUploadBytes;
        for (uint32_t row = 0; row < faceSize; ++row)
        {
            std::memcpy(faceTarget + static_cast<uint64_t>(row) * rowPitch,
                        facePixels + static_cast<uint64_t>(row) * rowBytes,
                        rowBytes);
        }
    }
    upload->Unmap();

    if (!uploadList->Reset())
    {
        Shutdown();
        return false;
    }
    uploadList->TransitionBarrier(
        *m_texture,
        RHI::RHIResourceState::ShaderResource,
        RHI::RHIResourceState::CopyDest);
    for (uint32_t face = 0; face < kCubeFaceCount; ++face)
    {
        uploadList->CopyBufferToTexture(
            *upload, *m_texture, faceSize, faceSize, face,
            face * faceUploadBytes, RHI::RHIFormat::R16G16B16A16_FLOAT);
    }
    uploadList->TransitionBarrier(
        *m_texture,
        RHI::RHIResourceState::CopyDest,
        RHI::RHIResourceState::ShaderResource);
    if (!uploadList->Close())
    {
        Shutdown();
        return false;
    }

    const uint64_t fenceValue = fence.GetCompletedValue() + 1;
    queue.Execute(*uploadList);
    queue.Signal(fence, fenceValue);
    if (!fence.Wait(fenceValue))
    {
        AETHER_LOG_ERROR("Renderer", "Environment map upload fence wait failed");
        Shutdown();
        return false;
    }

    m_faceSize = faceSize;
    return true;
}

void EnvironmentMap::Shutdown()
{
    m_srv = {};
    m_srvHeap.reset();
    m_texture.reset();
    m_faceSize = 0;
}

} // namespace Aether::Renderer
