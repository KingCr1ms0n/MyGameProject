#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "Renderer/Shader/ShaderCompiler.h"
#include "RHI/RHICommandList.h"
#include "RHI/RHIDevice.h"
#include "RHI/RHIPipeline.h"
#include "RHI/RHITypes.h"

namespace Aether::Renderer
{

struct FullscreenPassDesc
{
    std::string Name;
    std::string ShaderFilePath;
    std::string EntryPoint = "PSMain";
    std::vector<RHI::RHIFormat> ColorTargetFormats;
    uint32_t RootConstantBufferCount = 1;
    uint32_t SRVCount = 8;
    std::vector<RHI::RHIStaticSamplerDesc> Samplers;
};

// Reusable fullscreen-triangle pixel pass with an explicit root signature:
// b0..b(N-1) root CBVs, one t0..t(SRVCount-1) SRV descriptor table, static
// samplers. No vertex buffers or input layout are required.
class FullscreenPass
{
public:
    static RHI::RHIStaticSamplerDesc MakeSampler(
        uint32_t shaderRegister,
        bool wrap = false,
        bool comparison = false,
        bool point = false);

    bool Initialize(
        RHI::RHIDevice& device,
        ShaderCompiler& compiler,
        const std::string& fullscreenVSPath,
        const FullscreenPassDesc& desc);
    void Shutdown();
    bool IsInitialized() const { return m_initialized; }

    void Draw(
        RHI::RHICommandList& commandList,
        const std::vector<RHI::RHIBuffer*>& constantBuffers,
        RHI::RHIDescriptorHeap& srvHeap,
        uint32_t srvOffset) const;

    RHI::RHIRootSignature& GetRootSignature() const { return *m_rootSignature; }
    RHI::RHIPipelineState& GetPipelineState() const { return *m_pipeline; }
    uint32_t GetRootConstantBufferCount() const { return m_rootConstantBufferCount; }

private:
    std::unique_ptr<RHI::RHIRootSignature> m_rootSignature;
    std::unique_ptr<RHI::RHIPipelineState> m_pipeline;
    std::vector<uint8_t> m_vertexShader;
    std::vector<uint8_t> m_pixelShader;
    uint32_t m_rootConstantBufferCount = 1;
    bool m_initialized = false;
};

} // namespace Aether::Renderer
