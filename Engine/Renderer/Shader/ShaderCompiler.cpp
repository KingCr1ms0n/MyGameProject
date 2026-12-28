#include "Renderer/Shader/ShaderCompiler.h"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <mutex>
#include <sstream>
#include <unordered_map>
#include <unordered_set>

#include <windows.h>
#include <unknwn.h>
#include <objbase.h>
#include <ole2.h>
#include <dxcapi.h>
#include <wrl/client.h>

#include "Core/Logging/Log.h"
#include "Core/Profiling/PerformanceStats.h"

namespace Aether::Renderer
{

struct ShaderCompiler::Impl
{
    HMODULE library = nullptr;
    DxcCreateInstanceProc createInstance = nullptr;
    Microsoft::WRL::ComPtr<IDxcUtils> utils;
    Microsoft::WRL::ComPtr<IDxcCompiler3> compiler;
    mutable std::mutex mutex;
    // Multiple PBR materials share the same shader entry points; caching by
    // file + entry + target avoids repeating expensive DXC compiles.
    mutable std::unordered_map<std::string, ShaderCompileResult> fileCache;
};

namespace
{

std::wstring Utf8ToWide(std::string_view utf8)
{
    if (utf8.empty())
    {
        return {};
    }
    const int length = MultiByteToWideChar(
        CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
    if (length <= 0)
    {
        return {};
    }
    std::wstring result(static_cast<std::size_t>(length), L'\0');
    MultiByteToWideChar(
        CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()),
        result.data(), length);
    return result;
}

std::string BlobToString(IDxcBlob* blob)
{
    if (!blob || blob->GetBufferSize() == 0)
    {
        return {};
    }
    const char* begin = static_cast<const char*>(blob->GetBufferPointer());
    return std::string(begin, begin + blob->GetBufferSize());
}

// Minimal deterministic #include expansion for engine HLSL helpers. Only
// quoted local includes are resolved relative to the shader's directory.
std::string ExpandIncludes(
    const std::filesystem::path& filePath,
    std::unordered_set<std::string>& visited,
    uint32_t depth = 0)
{
    if (depth > 8)
    {
        return {};
    }
    std::ifstream file(filePath, std::ios::binary);
    if (!file)
    {
        return {};
    }
    const std::string canonical = std::filesystem::weakly_canonical(filePath).string();
    if (!visited.insert(canonical).second)
    {
        return {};
    }
    const std::string source{
        std::istreambuf_iterator<char>(file),
        std::istreambuf_iterator<char>()
    };
    std::string result;
    result.reserve(source.size());
    std::size_t cursor = 0;
    while (cursor < source.size())
    {
        const std::size_t lineStart = cursor;
        const std::size_t lineEnd = source.find('\n', cursor);
        const std::size_t next = lineEnd == std::string::npos ? source.size() : lineEnd + 1;
        std::string line = source.substr(lineStart, next - lineStart);
        const std::size_t hash = line.find("#include");
        if (hash != std::string::npos)
        {
            const std::size_t quoteStart = line.find('"', hash);
            const std::size_t quoteEnd = quoteStart == std::string::npos
                ? std::string::npos : line.find('"', quoteStart + 1);
            if (quoteStart != std::string::npos && quoteEnd != std::string::npos)
            {
                const std::string includeName = line.substr(quoteStart + 1, quoteEnd - quoteStart - 1);
                const std::filesystem::path includePath =
                    filePath.parent_path() / includeName;
                const std::string expanded = ExpandIncludes(includePath, visited, depth + 1);
                if (expanded.empty())
                {
                    return {};
                }
                result += expanded;
                result += '\n';
                cursor = next;
                continue;
            }
        }
        result += line;
        cursor = next;
    }
    return result;
}

} // namespace

ShaderCompiler::ShaderCompiler() = default;

ShaderCompiler::~ShaderCompiler()
{
    Shutdown();
}

bool ShaderCompiler::Initialize()
{
    if (m_impl)
    {
        return true;
    }

    auto impl = std::make_unique<Impl>();
    // Prefer a dxcompiler.dll next to the executable (packaged games), loaded
    // by full path so its sibling dxil.dll is resolved from the same folder.
    HMODULE library = nullptr;
    wchar_t modulePath[MAX_PATH] = {};
    const DWORD moduleLength = GetModuleFileNameW(nullptr, modulePath, MAX_PATH);
    if (moduleLength > 0 && moduleLength < MAX_PATH)
    {
        const std::filesystem::path localDxc =
            std::filesystem::path(modulePath).parent_path() / L"dxcompiler.dll";
        if (std::filesystem::is_regular_file(localDxc))
        {
            library = LoadLibraryW(localDxc.c_str());
        }
    }
#ifdef AETHER_DXC_DLL_PATH
    if (!library)
    {
        library = LoadLibraryW(AETHER_DXC_DLL_PATH);
    }
#endif
    if (!library)
    {
        AETHER_LOG_ERROR("Shader", "Failed to load dxcompiler.dll");
        return false;
    }

    auto createInstance = reinterpret_cast<DxcCreateInstanceProc>(
        GetProcAddress(library, "DxcCreateInstance"));
    if (!createInstance)
    {
        AETHER_LOG_ERROR("Shader", "DxcCreateInstance not found in dxcompiler.dll");
        FreeLibrary(library);
        return false;
    }

    Microsoft::WRL::ComPtr<IDxcUtils> utils;
    Microsoft::WRL::ComPtr<IDxcCompiler3> compiler;
    if (FAILED(createInstance(CLSID_DxcUtils, IID_PPV_ARGS(&utils))) ||
        FAILED(createInstance(CLSID_DxcCompiler, IID_PPV_ARGS(&compiler))))
    {
        AETHER_LOG_ERROR("Shader", "Failed to instantiate DXC COM interfaces");
        FreeLibrary(library);
        return false;
    }

    impl->library = library;
    impl->createInstance = createInstance;
    impl->utils = std::move(utils);
    impl->compiler = std::move(compiler);
    m_impl = std::move(impl);

    AETHER_LOG_INFO("Shader", "DXC runtime shader compiler initialized");
    return true;
}

void ShaderCompiler::Shutdown()
{
    if (!m_impl)
    {
        return;
    }
    m_impl->compiler.Reset();
    m_impl->utils.Reset();
    if (m_impl->library)
    {
        FreeLibrary(m_impl->library);
        m_impl->library = nullptr;
    }
    m_impl.reset();
}

bool ShaderCompiler::IsInitialized() const
{
    return m_impl && m_impl->compiler;
}

ShaderCompileResult ShaderCompiler::CompileSource(
    std::string_view source,
    std::string_view entryPoint,
    std::string_view targetProfile,
    std::string_view sourceName) const
{
    ShaderCompileResult result;
    if (!IsInitialized() || source.empty() || targetProfile.empty())
    {
        result.Diagnostics = "ShaderCompiler is not initialized or arguments are empty";
        return result;
    }

    const auto compileStart = std::chrono::steady_clock::now();
    struct CompileTimer
    {
        std::chrono::steady_clock::time_point Start;
        ~CompileTimer()
        {
            const float ms = std::chrono::duration<float, std::milli>(
                std::chrono::steady_clock::now() - Start).count();
            Profiling::GlobalPerformanceStats().RecordShaderCompilation(ms);
        }
    } compileTimer{ compileStart };

    const std::wstring entry = Utf8ToWide(entryPoint);
    const std::wstring target = Utf8ToWide(targetProfile);
    // An empty entryPoint compiles a DXIL library (e.g. lib_6_3) that exports
    // all [shader("...")] functions, used by the DXR ray generation pipeline.
    std::vector<LPCWSTR> argPointers;
    if (!entryPoint.empty())
    {
        argPointers.push_back(L"-E");
        argPointers.push_back(entry.c_str());
    }
    argPointers.push_back(L"-T");
    argPointers.push_back(target.c_str());
    argPointers.push_back(L"-O3");

    DxcBuffer sourceBuffer{};
    sourceBuffer.Ptr = source.data();
    sourceBuffer.Size = source.size();
    sourceBuffer.Encoding = DXC_CP_UTF8;

    Microsoft::WRL::ComPtr<IDxcResult> compileResult;
    {
        std::lock_guard<std::mutex> lock(m_impl->mutex);
        const HRESULT hr = m_impl->compiler->Compile(
            &sourceBuffer, argPointers.data(), static_cast<UINT32>(argPointers.size()),
            nullptr, IID_PPV_ARGS(&compileResult));
        if (FAILED(hr))
        {
            result.Diagnostics = "IDxcCompiler3::Compile failed (hr=0x" +
                std::to_string(static_cast<uint32_t>(hr)) + ")";
            AETHER_LOG_ERROR("Shader", result.Diagnostics);
            return result;
        }
    }

    HRESULT status = S_OK;
    compileResult->GetStatus(&status);
    if (compileResult->HasOutput(DXC_OUT_ERRORS))
    {
        Microsoft::WRL::ComPtr<IDxcBlobUtf8> errors;
        if (SUCCEEDED(compileResult->GetOutput(
                DXC_OUT_ERRORS, IID_PPV_ARGS(&errors), nullptr)))
        {
            result.Diagnostics = BlobToString(errors.Get());
        }
    }

    if (FAILED(status))
    {
        AETHER_LOG_ERROR("Shader", "Compilation of ", sourceName, " (", entryPoint,
            ", ", targetProfile, ") failed: ", result.Diagnostics);
        return result;
    }

    if (!compileResult->HasOutput(DXC_OUT_OBJECT))
    {
        result.Diagnostics = "DXC produced no shader object";
        return result;
    }

    Microsoft::WRL::ComPtr<IDxcBlob> object;
    if (FAILED(compileResult->GetOutput(
            DXC_OUT_OBJECT, IID_PPV_ARGS(&object), nullptr)) || !object)
    {
        result.Diagnostics = "Failed to retrieve DXC object blob";
        return result;
    }

    const auto* begin = static_cast<const uint8_t*>(object->GetBufferPointer());
    result.Bytecode.assign(begin, begin + object->GetBufferSize());
    result.Success = !result.Bytecode.empty();
    return result;
}

void ShaderCompiler::SetShaderRoot(const std::filesystem::path& root)
{
    m_shaderRoot = root;
    if (m_impl)
    {
        std::lock_guard<std::mutex> lock(m_impl->mutex);
        m_impl->fileCache.clear();
    }
}

ShaderCompileResult ShaderCompiler::CompileFile(
    const std::string& filePath,
    std::string_view entryPoint,
    std::string_view targetProfile) const
{
    std::string resolvedPath = filePath;
    {
        std::lock_guard<std::mutex> lock(m_impl->mutex);
        if (!m_shaderRoot.empty())
        {
            const std::filesystem::path candidate =
                m_shaderRoot / std::filesystem::path(filePath).filename();
            if (std::filesystem::is_regular_file(candidate))
            {
                resolvedPath = candidate.string();
            }
        }
    }
    const std::string key = resolvedPath + "|" + std::string(entryPoint) + "|" +
                            std::string(targetProfile);
    {
        std::lock_guard<std::mutex> lock(m_impl->mutex);
        const auto cached = m_impl->fileCache.find(key);
        if (cached != m_impl->fileCache.end())
        {
            return cached->second;
        }
    }
    std::unordered_set<std::string> visited;
    const std::string source = ExpandIncludes(resolvedPath, visited);
    if (source.empty())
    {
        return { {}, "Failed to open or expand shader file: " + resolvedPath, false };
    }
    ShaderCompileResult result = CompileSource(source, entryPoint, targetProfile, resolvedPath);
    if (result.Success)
    {
        std::lock_guard<std::mutex> lock(m_impl->mutex);
        m_impl->fileCache[key] = result;
    }
    return result;
}

} // namespace Aether::Renderer
