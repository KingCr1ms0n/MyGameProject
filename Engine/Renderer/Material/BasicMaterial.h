#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "Core/Math/Matrix4x4.h"
#include "Core/Math/Vector4.h"
#include "RHI/RHIPipeline.h"
#include "RHI/RHITypes.h"

namespace Aether::RHI { class RHIDevice; }

namespace Aether::Renderer
{

class ShaderCompiler;

// Must match the cbuffer layout in Basic.hlsl.
struct FrameConstants
{
    Math::Matrix4x4 ViewProjection;
    Math::Vector4 LightDirection;
    Math::Vector4 CameraPosition;
};
static_assert(sizeof(FrameConstants) == 96, "FrameConstants layout mismatch");

struct ObjectConstants
{
    Math::Matrix4x4 Model;
    Math::Matrix4x4 NormalMatrix;
    Math::Vector4 BaseColor;
};
static_assert(sizeof(ObjectConstants) == 144, "ObjectConstants layout mismatch");

struct BasicMaterialDesc
{
    RHI::RHIFormat ColorTargetFormat = RHI::RHIFormat::R8G8B8A8_UNORM;
    RHI::RHIFormat DepthStencilFormat = RHI::RHIFormat::D32_FLOAT;
    RHI::RHICullMode CullMode = RHI::RHICullMode::Back;
    bool DepthTestEnabled = true;
    bool DepthWriteEnabled = true;
    bool AlphaBlendEnabled = false;
};

class BasicMaterial
{
public:
    static constexpr uint32_t kFrameConstantsParameter = 0;
    static constexpr uint32_t kObjectConstantsParameter = 1;

    bool Initialize(
        RHI::RHIDevice& device,
        ShaderCompiler& compiler,
        const std::string& shaderFilePath,
        const BasicMaterialDesc& desc);
    void Shutdown();
    bool IsInitialized() const { return m_rootSignature != nullptr && m_pipeline != nullptr; }

    RHI::RHIRootSignature& GetRootSignature() const { return *m_rootSignature; }
    RHI::RHIPipelineState& GetPipelineState() const { return *m_pipeline; }

private:
    std::unique_ptr<RHI::RHIRootSignature> m_rootSignature;
    std::unique_ptr<RHI::RHIPipelineState> m_pipeline;
    std::vector<uint8_t> m_vertexShader;
    std::vector<uint8_t> m_pixelShader;
};

} // namespace Aether::Renderer
