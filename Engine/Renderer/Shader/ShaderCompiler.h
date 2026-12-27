#pragma once

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace Aether::Renderer
{

struct ShaderCompileResult
{
    std::vector<uint8_t> Bytecode;
    std::string Diagnostics;
    bool Success = false;
};

// Runtime HLSL compiler backed by DXC (dxcompiler.dll).
// Loaded dynamically so the engine does not require a registry-installed
// compiler; the Windows SDK copy is used as a fallback.
class ShaderCompiler
{
public:
    ShaderCompiler();
    ~ShaderCompiler();
    ShaderCompiler(const ShaderCompiler&) = delete;
    ShaderCompiler& operator=(const ShaderCompiler&) = delete;

    bool Initialize();
    void Shutdown();
    bool IsInitialized() const;

    // Optional relocatable shader directory (used by packaged games). When set,
    // CompileFile redirects any absolute build-time shader path to the matching
    // file name inside this directory, if present.
    void SetShaderRoot(const std::filesystem::path& root);

    ShaderCompileResult CompileSource(
        std::string_view source,
        std::string_view entryPoint,
        std::string_view targetProfile,
        std::string_view sourceName = "shader.hlsl") const;

    ShaderCompileResult CompileFile(
        const std::string& filePath,
        std::string_view entryPoint,
        std::string_view targetProfile) const;

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
    std::filesystem::path m_shaderRoot;
};

} // namespace Aether::Renderer
