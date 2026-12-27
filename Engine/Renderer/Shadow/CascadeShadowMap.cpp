#include "Renderer/Shadow/CascadeShadowMap.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "Core/Logging/Log.h"
#include "Renderer/Geometry/Mesh.h"
#include "Renderer/Shader/ShaderCompiler.h"
#include "RHI/RHIBuffer.h"
#include "RHI/RHICommandList.h"
#include "RHI/RHIContext.h"
#include "RHI/RHIDevice.h"

namespace Aether::Renderer
{

namespace
{

// Must match ShadowConstants (b0) in Shadow.hlsl.
struct CascadeConstants
{
    Math::Matrix4x4 ViewProjection;
};
static_assert(sizeof(CascadeConstants) == 64, "CascadeConstants layout mismatch");

constexpr float kPi = 3.14159265358979323846f;

Math::Vector3 WorldFrustumCorner(
    const Math::Vector3& eye,
    const Math::Vector3& forward,
    const Math::Vector3& right,
    const Math::Vector3& up,
    float halfWidth,
    float halfHeight,
    float distance,
    uint32_t corner)
{
    const float sx = (corner & 1u) ? halfWidth : -halfWidth;
    const float sy = (corner & 2u) ? halfHeight : -halfHeight;
    const float d = (corner & 4u) ? distance : 0.0f;
    return eye + forward * d + right * sx + up * sy;
}

} // namespace

std::array<float, kMaxCascadeCount> CascadeShadowMap::ComputeSplitDistances(
    float nearZ, float farZ, uint32_t cascadeCount, float lambda)
{
    std::array<float, kMaxCascadeCount> splits{};
    splits.fill(farZ);

    const uint32_t count = std::clamp<uint32_t>(cascadeCount, 1u, kMaxCascadeCount);
    nearZ = std::max(nearZ, 0.001f);
    farZ = std::max(farZ, nearZ + 0.001f);
    const float range = farZ - nearZ;
    const float ratio = farZ / nearZ;
    const float blend = std::clamp(lambda, 0.0f, 1.0f);

    for (uint32_t i = 0; i < count; ++i)
    {
        const float p = static_cast<float>(i + 1u) / static_cast<float>(count);
        const float logarithmic = nearZ * std::pow(ratio, p);
        const float linear = nearZ + range * p;
        splits[i] = logarithmic * (1.0f - blend) + linear * blend;
    }
    splits[count - 1u] = farZ;
    return splits;
}

std::array<float, kMaxCascadeCount> CascadeShadowMap::ComputeBlendWidths(
    float nearZ,
    const std::array<float, kMaxCascadeCount>& splits,
    uint32_t cascadeCount,
    float blendFraction)
{
    std::array<float, kMaxCascadeCount> widths{};
    const uint32_t count = std::clamp<uint32_t>(cascadeCount, 1u, kMaxCascadeCount);
    const float fraction = std::clamp(blendFraction, 0.0f, 0.25f);
    if (fraction <= 0.0f)
    {
        return widths;
    }

    float previousSplit = std::max(nearZ, 0.001f);
    for (uint32_t boundary = 0; boundary + 1u < count; ++boundary)
    {
        const float span = std::max(splits[boundary] - previousSplit, 0.0f);
        widths[boundary] = fraction * span;
        previousSplit = splits[boundary];
    }
    return widths;
}

float CascadeShadowMap::ComputeBlendWeight(
    float viewDepth, float split, float blendWidth)
{
    if (blendWidth <= 0.0f)
    {
        return viewDepth <= split ? 0.0f : 1.0f;
    }
    const float t = std::clamp(
        (viewDepth - (split - blendWidth)) / (2.0f * blendWidth), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

CascadeShadowFrameData CascadeShadowMap::BuildCascades(
    const Camera& camera,
    const Math::Vector4& lightDirection,
    const CascadeShadowMapConfig& config)
{
    using namespace Math;

    CascadeShadowFrameData frame{};
    frame.Count = std::clamp<uint32_t>(config.CascadeCount, 1u, kMaxCascadeCount);

    const float nearZ = std::max(camera.NearZ, 0.001f);
    const float farZ = std::max(nearZ + 1.0f,
        std::min(camera.FarZ, std::max(config.MaxDistance, nearZ + 1.0f)));
    const auto splits = ComputeSplitDistances(
        nearZ, farZ, frame.Count, config.SplitLambda);
    frame.Splits = {
        splits[0], splits[1], splits[2], splits[3]
    };
    frame.BlendFraction = std::clamp(config.CascadeBlendFraction, 0.0f, 0.25f);
    frame.BlendWidths = ComputeBlendWidths(
        nearZ, splits, frame.Count, frame.BlendFraction);

    const Vector3 forward = camera.GetForwardVector().Normalize();
    const Vector3 right = camera.GetRightVector().Normalize();
    const Vector3 up = camera.GetUpVector().Normalize();
    const float halfHeight = std::tan(camera.FovY * 0.5f);
    const float halfWidth = halfHeight * std::max(camera.Aspect, 0.1f);

    const Vector3 travel = lightDirection.XYZ().LengthSquared() > 1e-6f
        ? lightDirection.XYZ().Normalize() : Vector3(0.0f, -1.0f, 0.0f);
    const Vector3 lightUp = std::abs(travel.Y) > 0.98f
        ? Vector3::UnitZ() : Vector3::UnitY();
    const float resolution = static_cast<float>(std::max(config.Resolution, 64u));

    for (uint32_t cascade = 0; cascade < frame.Count; ++cascade)
    {
        // Extend each cascade into its neighbour's blend zone so both
        // cascades have valid light-frustum coverage throughout the transition
        // (no UV falloff pop at the split boundary).
        const float nearCascade = (cascade == 0u)
            ? nearZ
            : std::max(nearZ, splits[cascade - 1u] - frame.BlendWidths[cascade - 1u]);
        const float farCascade = (cascade + 1u < frame.Count)
            ? splits[cascade] + frame.BlendWidths[cascade]
            : splits[cascade];

        std::array<Vector3, 8> corners{};
        Vector3 center = Vector3::Zero();
        for (uint32_t c = 0; c < 8u; ++c)
        {
            const float distance = (c & 4u) ? farCascade : nearCascade;
            corners[c] = WorldFrustumCorner(
                camera.Position, forward, right, up,
                halfWidth, halfHeight, distance, c);
            center += corners[c];
        }
        center = center * (1.0f / 8.0f);

        float radius = 0.5f;
        for (const Vector3& corner : corners)
        {
            radius = std::max(radius, (corner - center).Length() + 0.5f);
        }

        const float distance = radius * 2.0f + 2.0f;
        Vector3 eye = center - travel * distance;
        Matrix4x4 view = Matrix4x4::LookAtLH(eye, center, lightUp);

        // Snap the light-space center to texel boundaries to reduce shimmering
        // when the camera or light direction moves slightly.
        const float worldPerTexel = (2.0f * radius) / resolution;
        frame.WorldPerTexel[cascade] = worldPerTexel;
        const Vector3 centerLS = view.TransformPoint(center);
        const float snappedX = std::round(centerLS.X / worldPerTexel) * worldPerTexel;
        const float snappedY = std::round(centerLS.Y / worldPerTexel) * worldPerTexel;
        const Vector3 xAxis(view.At(0, 0), view.At(1, 0), view.At(2, 0));
        const Vector3 yAxis(view.At(0, 1), view.At(1, 1), view.At(2, 1));
        eye += xAxis * (centerLS.X - snappedX) + yAxis * (centerLS.Y - snappedY);
        view = Matrix4x4::LookAtLH(eye, center, lightUp);

        const float nearPlane = 0.1f;
        const float farPlane = distance + radius + 2.0f;
        const Matrix4x4 projection = Matrix4x4::OrthographicLH(
            2.0f * radius, 2.0f * radius, nearPlane, farPlane);
        frame.DepthRanges[cascade] = farPlane - nearPlane;
        frame.ViewProjections[cascade] = view * projection;
    }

    return frame;
}

bool CascadeShadowMap::Initialize(
    RHI::RHIDevice& device,
    ShaderCompiler& compiler,
    const std::string& shaderFilePath,
    const CascadeShadowMapConfig& config)
{
    Shutdown();
    m_device = &device;
    m_config = config;
    m_config.CascadeCount = std::clamp<uint32_t>(
        m_config.CascadeCount, 1u, kMaxCascadeCount);
    m_config.Resolution = std::max<uint32_t>(m_config.Resolution, 64u);
    m_config.SplitLambda = std::clamp(m_config.SplitLambda, 0.0f, 1.0f);
    m_config.MaxDistance = std::max(m_config.MaxDistance, 1.0f);
    m_config.CascadeBlendFraction = std::clamp(
        m_config.CascadeBlendFraction, 0.0f, 0.25f);

    const ShaderCompileResult vs =
        compiler.CompileFile(shaderFilePath, "VSMain", "vs_6_0");
    if (!vs.Success)
    {
        AETHER_LOG_ERROR("Renderer", "Cascade shadow vertex shader compilation failed: ", vs.Diagnostics);
        Shutdown();
        return false;
    }
    m_vertexShader = std::move(vs.Bytecode);

    RHI::RHIRootSignatureDesc rootDesc{};
    rootDesc.RootConstantBufferCount = kObjectConstantsParameter + 1;
    m_rootSignature = device.CreateRootSignature(rootDesc);

    if (!InitializeResources(device) || !CreatePipeline(device, m_vertexShader))
    {
        Shutdown();
        return false;
    }

    m_constants.clear();
    m_constants.reserve(RHI::RHIContext::kFramesInFlight * kMaxCascadeCount);
    for (uint32_t frame = 0; frame < RHI::RHIContext::kFramesInFlight; ++frame)
    {
        for (uint32_t cascade = 0; cascade < kMaxCascadeCount; ++cascade)
        {
            RHI::RHIBufferDesc bufferDesc{};
            bufferDesc.SizeInBytes = sizeof(CascadeConstants);
            bufferDesc.Usage = RHI::RHIBufferUsage::Constant;
            bufferDesc.CPUAccessible = true;
            bufferDesc.DebugName = "CascadeShadowConstants";
            auto buffer = device.CreateBuffer(bufferDesc);
            if (!buffer)
            {
                Shutdown();
                return false;
            }
            m_constants.push_back(std::move(buffer));
        }
    }
    m_constantsReady = true;

    AETHER_LOG_INFO("Renderer", "Cascade shadow maps initialized (",
        m_config.CascadeCount, " cascades, ", m_config.Resolution, "x",
        m_config.Resolution, ", max distance = ", m_config.MaxDistance,
        ", lambda = ", m_config.SplitLambda, ", blend = ",
        m_config.CascadeBlendFraction, ")");
    return true;
}

bool CascadeShadowMap::InitializeResources(RHI::RHIDevice& device)
{
    m_dsvs.fill({});
    m_dsvHeap.reset();
    m_depthTexture.reset();
    m_inShaderResourceState = false;

    RHI::RHITextureDesc depthDesc{};
    depthDesc.Width = m_config.Resolution;
    depthDesc.Height = m_config.Resolution;
    depthDesc.DepthOrArraySize = static_cast<uint16_t>(m_config.CascadeCount);
    depthDesc.Format = RHI::RHIFormat::D32_FLOAT;
    depthDesc.Usage = RHI::RHITextureUsage::DepthStencil;
    depthDesc.InitialState = RHI::RHIResourceState::DepthWrite;
    depthDesc.DebugName = "CascadeShadowMapArray";
    m_depthTexture = device.CreateTexture(depthDesc);

    RHI::RHIDescriptorHeapDesc heapDesc{};
    heapDesc.Type = RHI::RHIDescriptorHeapType::DSV;
    heapDesc.Capacity = kMaxCascadeCount;
    m_dsvHeap = device.CreateDescriptorHeap(heapDesc);

    if (!m_depthTexture || !m_dsvHeap)
    {
        return false;
    }
    for (uint32_t cascade = 0; cascade < m_config.CascadeCount; ++cascade)
    {
        m_dsvs[cascade] = m_dsvHeap->CreateDepthStencilView(
            *m_depthTexture, cascade, cascade);
        if (!m_dsvs[cascade].Valid)
        {
            return false;
        }
    }
    return true;
}

bool CascadeShadowMap::CreatePipeline(
    RHI::RHIDevice& device, const std::vector<uint8_t>& vertexShader)
{
    RHI::RHIGraphicsPipelineDesc pipelineDesc{};
    pipelineDesc.RootSignature = m_rootSignature.get();
    pipelineDesc.VertexShader = { vertexShader.data(),
        static_cast<uint32_t>(vertexShader.size()) };
    pipelineDesc.VertexAttributes = {
        { "POSITION", 0, RHI::RHIFormat::R32G32B32_FLOAT, 0, 0 },
        { "NORMAL",   0, RHI::RHIFormat::R32G32B32_FLOAT, 0, 12 },
        { "TEXCOORD", 0, RHI::RHIFormat::R32G32_FLOAT,       0, 24 },
        { "TANGENT",  0, RHI::RHIFormat::R32G32B32A32_FLOAT, 0, 32 },
        { "COLOR",    0, RHI::RHIFormat::R32G32B32A32_FLOAT, 0, 48 }
    };
    pipelineDesc.VertexStrideInBytes = Mesh::kVertexStrideInBytes;
    pipelineDesc.ColorTargetFormat = RHI::RHIFormat::Unknown; // depth-only pass
    pipelineDesc.DepthStencilFormat = RHI::RHIFormat::D32_FLOAT;
    pipelineDesc.Topology = RHI::RHIPrimitiveTopology::TriangleList;
    pipelineDesc.CullMode = RHI::RHICullMode::None;
    pipelineDesc.DepthTestEnabled = true;
    pipelineDesc.DepthWriteEnabled = true;
    pipelineDesc.DepthBias = m_config.DepthBias;
    pipelineDesc.SlopeScaledDepthBias = m_config.SlopeScaledDepthBias;

    m_pipeline = device.CreateGraphicsPipeline(pipelineDesc);
    return m_pipeline != nullptr;
}

void CascadeShadowMap::SetConfig(const CascadeShadowMapConfig& config)
{
    if (!m_device || !IsInitialized())
    {
        return;
    }
    const CascadeShadowMapConfig previous = m_config;
    m_config = config;
    m_config.CascadeCount = std::clamp<uint32_t>(
        m_config.CascadeCount, 1u, kMaxCascadeCount);
    m_config.Resolution = std::max<uint32_t>(m_config.Resolution, 64u);
    m_config.SplitLambda = std::clamp(m_config.SplitLambda, 0.0f, 1.0f);
    m_config.MaxDistance = std::max(m_config.MaxDistance, 1.0f);
    m_config.CascadeBlendFraction = std::clamp(
        m_config.CascadeBlendFraction, 0.0f, 0.25f);

    if (m_config.Resolution != previous.Resolution ||
        m_config.CascadeCount != previous.CascadeCount)
    {
        if (!InitializeResources(*m_device))
        {
            AETHER_LOG_ERROR("Renderer", "Failed to resize cascade shadow map to ",
                m_config.CascadeCount, "x", m_config.Resolution, "x", m_config.Resolution);
            m_config = previous;
            InitializeResources(*m_device);
            return;
        }
    }
    if (m_config.DepthBias != previous.DepthBias ||
        m_config.SlopeScaledDepthBias != previous.SlopeScaledDepthBias)
    {
        CreatePipeline(*m_device, m_vertexShader);
    }
}

void CascadeShadowMap::BeginPass(RHI::RHICommandList& commandList)
{
    if (!IsInitialized())
    {
        return;
    }
    if (m_inShaderResourceState)
    {
        commandList.TransitionBarrier(
            *m_depthTexture,
            RHI::RHIResourceState::ShaderResource,
            RHI::RHIResourceState::DepthWrite);
        m_inShaderResourceState = false;
    }
    commandList.SetRootSignature(*m_rootSignature);
    commandList.SetPipelineState(*m_pipeline);
}

void CascadeShadowMap::BeginCascade(
    RHI::RHICommandList& commandList,
    uint32_t frameIndex,
    uint32_t cascadeIndex,
    const Math::Matrix4x4& viewProjection)
{
    if (!IsInitialized() || cascadeIndex >= m_config.CascadeCount ||
        frameIndex >= RHI::RHIContext::kFramesInFlight)
    {
        return;
    }

    CascadeConstants constants{};
    constants.ViewProjection = viewProjection;
    RHI::RHIBuffer& buffer = GetConstantsBuffer(frameIndex, cascadeIndex);
    void* mapped = buffer.Map();
    if (mapped)
    {
        std::memcpy(mapped, &constants, sizeof(constants));
        buffer.Unmap();
    }

    const float resolution = static_cast<float>(m_config.Resolution);
    commandList.ClearDepthStencil(m_dsvs[cascadeIndex], 1.0f);
    commandList.SetRenderTarget({}, m_dsvs[cascadeIndex]);
    commandList.SetViewport(0.0f, 0.0f, resolution, resolution);
    commandList.SetScissorRect(
        0, 0, static_cast<int32_t>(m_config.Resolution),
        static_cast<int32_t>(m_config.Resolution));
    commandList.SetGraphicsRootConstantBuffer(
        kShadowConstantsParameter, buffer);
}

void CascadeShadowMap::EndPass(RHI::RHICommandList& commandList)
{
    if (!IsInitialized() || m_inShaderResourceState)
    {
        return;
    }
    commandList.TransitionBarrier(
        *m_depthTexture,
        RHI::RHIResourceState::DepthWrite,
        RHI::RHIResourceState::ShaderResource);
    m_inShaderResourceState = true;
}

void CascadeShadowMap::Shutdown()
{
    m_constants.clear();
    m_pipeline.reset();
    m_rootSignature.reset();
    m_vertexShader.clear();
    m_dsvs.fill({});
    m_dsvHeap.reset();
    m_depthTexture.reset();
    m_constantsReady = false;
    m_inShaderResourceState = false;
    m_device = nullptr;
    m_config = {};
}

} // namespace Aether::Renderer
