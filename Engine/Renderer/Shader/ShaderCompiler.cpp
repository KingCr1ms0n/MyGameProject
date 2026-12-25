#include "Renderer/Shader/ShaderCompiler.h"

#include <fstream>
#include <iterator>
#include <mutex>
#include <sstream>

#include <windows.h>
#include <unknwn.h>
#include <objbase.h>
#include <ole2.h>
#include <dxcapi.h>
#include <wrl/client.h>

#include "Core/Logging/Log.h"

namespace Aether::Renderer
{

struct ShaderCompiler::Impl
{
    HMODULE library = nullptr;
    DxcCreateInstanceProc createInstance = nullptr;
    Microsoft::WRL::ComPtr<IDxcUtils> utils;
    Microsoft::WRL::ComPtr<IDxcCompiler3> compiler;
    mutable std::mutex mutex;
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
    HMODULE library = nullptr;
#ifdef AETHER_DXC_DLL_PATH
    library = LoadLibraryW(AETHER_DXC_DLL_PATH);
#endif
    if (!library)
    {
        library = LoadLibraryW(L"dxcompiler.dll");
    }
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
    if (!IsInitialized() || source.empty() || entryPoint.empty() || targetProfile.empty())
    {
        result.Diagnostics = "ShaderCompiler is not initialized or arguments are empty";
        return result;
    }

    const std::wstring entry = Utf8ToWide(entryPoint);
    const std::wstring target = Utf8ToWide(targetProfile);
    const std::wstring args[] = { L"-E", entry.c_str(), L"-T", target.c_str(), L"-O3" };
    std::vector<LPCWSTR> argPointers;
    argPointers.reserve(std::size(args));
    for (const std::wstring& arg : args)
    {
        argPointers.push_back(arg.c_str());
    }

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

ShaderCompileResult ShaderCompiler::CompileFile(
    const std::string& filePath,
    std::string_view entryPoint,
    std::string_view targetProfile) const
{
    std::ifstream file(filePath, std::ios::binary);
    if (!file)
    {
        return { {}, "Failed to open shader file: " + filePath, false };
    }
    const std::string source{
        std::istreambuf_iterator<char>(file),
        std::istreambuf_iterator<char>()
    };
    return CompileSource(source, entryPoint, targetProfile, filePath);
}

} // namespace Aether::Renderer
