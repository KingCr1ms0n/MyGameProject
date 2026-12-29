// OW-023 long-running performance stress tool.
//
// Drives a real D3D12 frame loop, chunked ResourceStreamer residency churn,
// MemoryBudgetManager accounting and PerformanceBudget threshold assertions.
// The default invocation is a 1-hour soak test suitable for leak/hitch
// detection; --quick runs a 20-second verification pass.
//
// Usage:
//   AetherPerformanceStress.exe [--duration=3600] [--quick] [--target-fps=30]
//                               [--report=Build/PerformanceStressReport.txt]
//                               [--log=Build/PerformanceStress.log]
//   AetherPerformanceStress.exe --help

#include <algorithm>
#include <chrono>
#include <cmath>
#include <deque>
#include <cstdint>
#include <cstring>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "Core/Logging/Log.h"
#include "Core/Profiling/PerformanceBudget.h"
#include "Core/Profiling/PerformanceStats.h"
#include "Platform/Windows/Win32Window.h"
#include "Renderer/Optimization/MemoryBudgetManager.h"
#include "Renderer/Shader/ShaderCompiler.h"
#include "Resource/Streaming/ResourceStreamer.h"
#include "RHI/RHIBuffer.h"
#include "RHI/RHICommandList.h"
#include "RHI/RHIContext.h"
#include "RHI/RHIDevice.h"
#include "RHI/RHIPipeline.h"

namespace
{

using namespace Aether;
using namespace Aether::Profiling;

constexpr const char* kStressHlsl = R"HLSL(
struct VSInput
{
    float3 Position : POSITION;
};
struct VSOutput
{
    float4 Position : SV_Position;
};
VSOutput VSMain(VSInput input)
{
    VSOutput output;
    output.Position = float4(input.Position, 1.0);
    return output;
}
float4 PSMain(VSOutput input) : SV_Target
{
    return float4(0.18, 0.42, 0.72, 1.0);
}
)HLSL";

constexpr uint32_t kWidth = 320u;
constexpr uint32_t kHeight = 240u;
constexpr uint32_t kDrawCalls = 48u;
constexpr int32_t kInitialChunks = 20;
constexpr int32_t kChunkWindowRadius = 10;
constexpr float kChunkArcStep = 0.1f;
constexpr uint64_t kChunkBytes = 512ull * 1024ull;

struct StressOptions
{
    double DurationSeconds = 3600.0;
    double WarmupSeconds = 3.0;
    double TargetFps = 30.0;
    std::filesystem::path ReportPath = "Build/PerformanceStressReport.txt";
    std::filesystem::path LogPath = "Build/PerformanceStress.log";
};

void PrintUsage()
{
    std::cout
        << "AetherPerformanceStress - OW-023 long-running performance soak test\n"
        << "  --duration=N         Run for N seconds (default 3600 = 1 hour)\n"
        << "  --quick              Short verification run (20 seconds)\n"
        << "  --warmup=N           Steady-state warmup excluded from budget (default 3 s)\n"
        << "  --target-fps=N       Frame pacing cap, 0 = uncapped (default 30)\n"
        << "  --report=<path>      Budget report output (default Build/PerformanceStressReport.txt)\n"
        << "  --log=<path>         Engine log output (default Build/PerformanceStress.log)\n"
        << "  --help               Show this help\n";
}

bool ParseOptions(int argc, char** argv, StressOptions& options)
{
    for (int i = 1; i < argc; ++i)
    {
        const std::string arg = argv[i];
        if (arg == "--help" || arg == "-h")
        {
            PrintUsage();
            return false;
        }
        if (arg == "--quick")
        {
            options.DurationSeconds = 20.0;
        }
        else if (arg.rfind("--duration=", 0) == 0)
        {
            options.DurationSeconds = std::max(1.0, std::stod(arg.substr(11)));
        }
        else if (arg.rfind("--warmup=", 0) == 0)
        {
            options.WarmupSeconds = std::max(0.0, std::stod(arg.substr(9)));
        }
        else if (arg.rfind("--target-fps=", 0) == 0)
        {
            options.TargetFps = std::max(0.0, std::stod(arg.substr(13)));
        }
        else if (arg.rfind("--report=", 0) == 0)
        {
            options.ReportPath = arg.substr(9);
        }
        else if (arg.rfind("--log=", 0) == 0)
        {
            options.LogPath = arg.substr(6);
        }
    }
    return true;
}

PerformanceBudgetLimits MakeStressLimits(uint64_t adapterVideoMemoryBytes)
{
    PerformanceBudgetLimits limits;
    limits.MaxCpuFrameP95Ms = 16.0f;
    limits.MaxGpuFrameP95Ms = 16.0f;
    limits.MaxWallFrameP95Ms = 80.0f;
    limits.MaxHitchFrameMs = 250.0f;
    limits.MaxHitchRatio = 0.01f;
    limits.MaxDrawCalls = 128u;
    limits.MaxTriangles = 10000ull;
    limits.MaxGpuMemoryBytes = std::min<uint64_t>(
        1536ull * 1024ull * 1024ull, adapterVideoMemoryBytes / 2ull);
    limits.MaxGpuMemoryGrowthBytesPerHour = 32.0f * 1024.0f * 1024.0f;
    limits.MaxFragmentationRatio = 0.50f;
    limits.MaxChunkLoadP95Ms = 15.0f;
    limits.MaxChunkLoadHitchMs = 100.0f;
    limits.MaxStreamingPrepareP95Ms = 25.0f;
    limits.MaxLogErrors = 0u;
    limits.MaxLogWarnings = 0u;
    return limits;
}

uint32_t CountLogFileDiagnostics(const std::filesystem::path& path, uint32_t& errors, uint32_t& warnings)
{
    errors = 0u;
    warnings = 0u;
    std::ifstream file(path);
    std::string line;
    while (std::getline(file, line))
    {
        if (line.find("[ERROR]") != std::string::npos ||
            line.find("[FATAL]") != std::string::npos)
        {
            ++errors;
        }
        else if (line.find("[WARN]") != std::string::npos)
        {
            ++warnings;
        }
    }
    return errors + warnings;
}

} // namespace

int main(int argc, char** argv)
{
    StressOptions options;
    if (!ParseOptions(argc, argv, options))
    {
        return 0;
    }

    std::filesystem::create_directories(options.ReportPath.parent_path());
    std::filesystem::create_directories(options.LogPath.parent_path());
    std::ofstream logFile(options.LogPath, std::ios::trunc);
    if (!logFile)
    {
        std::cerr << "Failed to open log file: " << options.LogPath << '\n';
        return 2;
    }

    Aether::Win32Window window;
    if (!window.Initialize(L"AetherEngine Performance Stress", kWidth, kHeight))
    {
        std::cerr << "Failed to initialize Win32 window\n";
        return 2;
    }
    window.Show();

    auto device = RHI::RHICreateDevice(RHI::RHIBackend::D3D12);
    if (!device || !device->IsInitialized())
    {
        std::cerr << "Failed to initialize D3D12 device\n";
        return 2;
    }
    const uint64_t dedicatedVram = device->GetDedicatedVideoMemory();
    if (dedicatedVram == 0ull)
    {
        std::cerr << "Adapter reports zero dedicated video memory\n";
        return 2;
    }

    PerformanceBudget budget(MakeStressLimits(dedicatedVram));
    budget.InstallLogSink();
    Log::AddSink([&logFile](LogLevel level, std::string_view category, std::string_view message)
    {
        const char* levelName = "TRACE";
        switch (level)
        {
        case LogLevel::Trace: levelName = "TRACE"; break;
        case LogLevel::Info: levelName = "INFO"; break;
        case LogLevel::Warning: levelName = "WARN"; break;
        case LogLevel::Error: levelName = "ERROR"; break;
        case LogLevel::Fatal: levelName = "FATAL"; break;
        }
        logFile << '[' << levelName << "] [" << category << "] " << message << '\n';
        logFile.flush();
    });

    RHI::RHIContext context;
    if (!context.Initialize(*device, window.GetHandle(), kWidth, kHeight))
    {
        std::cerr << "Failed to initialize RHI context\n";
        budget.UninstallLogSink();
        device->Shutdown();
        return 2;
    }

    Renderer::ShaderCompiler compiler;
    if (!compiler.Initialize())
    {
        std::cerr << "Failed to initialize DXC shader compiler\n";
        context.Shutdown();
        budget.UninstallLogSink();
        device->Shutdown();
        return 2;
    }
    const Renderer::ShaderCompileResult vs = compiler.CompileSource(kStressHlsl, "VSMain", "vs_6_0");
    const Renderer::ShaderCompileResult ps = compiler.CompileSource(kStressHlsl, "PSMain", "ps_6_0");
    if (!vs.Success || !ps.Success)
    {
        std::cerr << "Failed to compile stress shaders: " << vs.Diagnostics << ps.Diagnostics << '\n';
        compiler.Shutdown();
        context.Shutdown();
        budget.UninstallLogSink();
        device->Shutdown();
        return 2;
    }

    RHI::RHIRootSignatureDesc rootDesc{};
    auto rootSignature = device->CreateRootSignature(rootDesc);
    RHI::RHIGraphicsPipelineDesc pipelineDesc{};
    pipelineDesc.RootSignature = rootSignature.get();
    pipelineDesc.VertexShader = { vs.Bytecode.data(), static_cast<uint32_t>(vs.Bytecode.size()) };
    pipelineDesc.PixelShader = { ps.Bytecode.data(), static_cast<uint32_t>(ps.Bytecode.size()) };
    pipelineDesc.VertexAttributes.push_back(
        { "POSITION", 0, RHI::RHIFormat::R32G32B32_FLOAT, 0, 0 });
    pipelineDesc.VertexStrideInBytes = 12;
    pipelineDesc.ColorTargetFormat = context.GetSwapChain()->GetFormat();
    pipelineDesc.DepthTestEnabled = false;
    pipelineDesc.DepthWriteEnabled = false;
    pipelineDesc.CullMode = RHI::RHICullMode::None;
    auto pipeline = device->CreateGraphicsPipeline(pipelineDesc);
    if (!rootSignature || !pipeline)
    {
        std::cerr << "Failed to create stress pipeline\n";
        pipeline.reset();
        rootSignature.reset();
        compiler.Shutdown();
        context.Shutdown();
        budget.UninstallLogSink();
        device->Shutdown();
        return 2;
    }

    // One triangle per draw call, spread across NDC.
    std::vector<float> vertices;
    vertices.reserve(kDrawCalls * 9u);
    for (uint32_t i = 0; i < kDrawCalls; ++i)
    {
        const float phase = static_cast<float>(i) * 0.13f;
        const float cx = std::sin(phase) * 0.7f;
        const float cy = std::cos(phase * 1.3f) * 0.7f;
        const float r = 0.06f;
        vertices.insert(vertices.end(), {
            cx - r, cy - r, 0.0f,
            cx + r, cy - r, 0.0f,
            cx,     cy + r, 0.0f
        });
    }
    const uint64_t vertexBytes = static_cast<uint64_t>(vertices.size() * sizeof(float));
    RHI::RHIBufferDesc uploadDesc{};
    uploadDesc.SizeInBytes = vertexBytes;
    uploadDesc.Usage = RHI::RHIBufferUsage::CopySource;
    uploadDesc.CPUAccessible = true;
    auto uploadBuffer = device->CreateBuffer(uploadDesc);
    void* mapped = uploadBuffer ? uploadBuffer->Map() : nullptr;
    if (!mapped)
    {
        std::cerr << "Failed to create upload buffer\n";
        uploadBuffer.reset();
        pipeline.reset();
        rootSignature.reset();
        compiler.Shutdown();
        context.Shutdown();
        budget.UninstallLogSink();
        device->Shutdown();
        return 2;
    }
    std::memcpy(mapped, vertices.data(), static_cast<std::size_t>(vertexBytes));
    uploadBuffer->Unmap();

    RHI::RHIBufferDesc vertexDesc{};
    vertexDesc.SizeInBytes = vertexBytes;
    vertexDesc.Usage = RHI::RHIBufferUsage::Vertex | RHI::RHIBufferUsage::CopyDest;
    auto vertexBuffer = device->CreateBuffer(vertexDesc);
    if (!vertexBuffer)
    {
        std::cerr << "Failed to create vertex buffer\n";
        uploadBuffer.reset();
        pipeline.reset();
        rootSignature.reset();
        compiler.Shutdown();
        context.Shutdown();
        budget.UninstallLogSink();
        device->Shutdown();
        return 2;
    }

    bool uploaded = false;
    const float clearColor[4] = { 0.04f, 0.06f, 0.09f, 1.0f };
    while (!uploaded)
    {
        auto* list = context.BeginFrame(clearColor);
        if (!list)
        {
            std::cerr << "Failed to begin upload frame\n";
            return 2;
        }
        list->TransitionBarrier(*vertexBuffer, RHI::RHIResourceState::Common,
                                RHI::RHIResourceState::CopyDest);
        list->CopyBuffer(*vertexBuffer, 0, *uploadBuffer, 0, vertexBytes);
        list->TransitionBarrier(*vertexBuffer, RHI::RHIResourceState::CopyDest,
                                RHI::RHIResourceState::Common);
        context.EndFrame();
        uploaded = true;
    }
    context.WaitForGPU();

    // Chunked streaming workload: 64 chunks arranged along a loop, paced by
    // MaxLoadsPerFrame/MaxEvictionsPerFrame so load/unload churn is continuous.
    bool warmupActive = options.WarmupSeconds > 0.0;
    Resource::ResourceStreamer streamer;
    Renderer::MemoryBudgetManager memoryManager;

    auto makeChunkDesc = [&](int32_t index) -> Resource::StreamingResourceDesc
    {
        const float angle = static_cast<float>(index) * kChunkArcStep;
        Resource::StreamingResourceDesc desc;
        desc.Id = "stress_chunk_" + std::to_string(index);
        desc.DebugName = desc.Id;
        desc.SizeBytes = kChunkBytes;
        desc.WorldPosition = Math::Vector3(std::cos(angle) * 20.0f, 0.0f, std::sin(angle) * 20.0f);
        desc.Prepare = [&budget, &warmupActive]() -> std::shared_ptr<void>
        {
            const auto start = std::chrono::steady_clock::now();
            auto payload = std::make_shared<std::vector<uint8_t>>(
                64u * 1024u, static_cast<uint8_t>(0xA5u));
            // Deterministic bounded CPU work resembling decode of a 512 KiB chunk.
            volatile uint32_t checksum = 0u;
            for (std::size_t j = 0; j < payload->size(); j += 64u)
            {
                checksum += (*payload)[j];
            }
            (void)checksum;
            const auto end = std::chrono::steady_clock::now();
            if (!warmupActive)
            {
                budget.RecordResourcePrepare(
                    std::chrono::duration<float, std::milli>(end - start).count());
            }
            return payload;
        };
        const std::string id = desc.Id;
        desc.Commit = [&memoryManager, id](const std::shared_ptr<void>& payload)
        {
            return payload != nullptr && memoryManager.Register(id, kChunkBytes);
        };
        desc.Release = [&memoryManager, id]()
        {
            memoryManager.Unregister(id);
        };
        return desc;
    };

    // World-partition-like sliding window of chunk registrations: old chunks
    // are unregistered behind the camera and new ones ahead, so residency
    // churn (prepare + commit + release) continues for the entire soak.
    std::deque<std::pair<int32_t, std::string>> activeChunks;
    int32_t nextChunkIndex = 0;
    for (int32_t i = 0; i < kInitialChunks; ++i)
    {
        Resource::StreamingResourceDesc desc = makeChunkDesc(nextChunkIndex);
        streamer.Register(desc);
        activeChunks.emplace_back(nextChunkIndex, desc.Id);
        ++nextChunkIndex;
    }

    Resource::StreamingConfig streamConfig;
    streamConfig.Enabled = true;
    streamConfig.BudgetBytes = 16ull * 1024ull * 1024ull;
    streamConfig.MaxLoadsPerFrame = 2u;
    streamConfig.MaxEvictionsPerFrame = 2u;
    streamConfig.LoadDistance = 24.0f;
    streamConfig.UnloadDistance = 30.0f;
    streamConfig.CooldownFrames = 3u;

    Renderer::MemoryOptimizationConfig memoryConfig;
    memoryConfig.Enabled = true;
    memoryConfig.BudgetBytes = 256ull * 1024ull * 1024ull;
    memoryConfig.EnableDegrade = true;
    memoryConfig.EnableUploadBufferPool = true;

    {
        std::ostringstream message;
        message << "Starting OW-023 soak: duration=" << options.DurationSeconds
                << "s targetFps=" << options.TargetFps
                << " adapter='" << device->GetAdapterName() << "' vram="
                << (dedicatedVram / (1024ull * 1024ull)) << " MiB";
        Log::Write(LogLevel::Info, "PerformanceStress", message.str());
    }

    const auto runStart = std::chrono::steady_clock::now();
    auto lastFrameStart = runStart;
    auto nextProgress = runStart + std::chrono::seconds(30);
    uint64_t frameIndex = 0ull;
    bool completed = true;

    for (;;)
    {
        const auto frameStart = std::chrono::steady_clock::now();
        const double elapsed = std::chrono::duration<double>(frameStart - runStart).count();
        if (elapsed >= options.DurationSeconds || window.ShouldClose())
        {
            completed = elapsed >= options.DurationSeconds;
            break;
        }
        window.ProcessMessages();

        const auto chunkStart = std::chrono::steady_clock::now();
        const double cameraAngle = elapsed * 0.6 + 1.0;
        const Math::Vector3 cameraPos(
            static_cast<float>(std::cos(cameraAngle) * 20.0),
            0.0f,
            static_cast<float>(std::sin(cameraAngle) * 20.0));
        if (frameIndex % 10u == 0u)
        {
            const int32_t centerIndex = static_cast<int32_t>(cameraAngle / kChunkArcStep);
            while (!activeChunks.empty() &&
                   activeChunks.front().first < centerIndex - kChunkWindowRadius)
            {
                streamer.Unregister(activeChunks.front().second);
                activeChunks.pop_front();
            }
            while (nextChunkIndex <= centerIndex + kChunkWindowRadius)
            {
                Resource::StreamingResourceDesc desc = makeChunkDesc(nextChunkIndex);
                streamer.Register(desc);
                activeChunks.emplace_back(nextChunkIndex, desc.Id);
                ++nextChunkIndex;
            }
        }
        streamer.Update(cameraPos, streamConfig);
        const auto& streamStats = streamer.GetStats();
        memoryConfig.ExternalPressureBytes = streamStats.ResidentBytes;
        memoryManager.Evaluate(memoryConfig);
        const float chunkLoadMs = std::chrono::duration<float, std::milli>(
            std::chrono::steady_clock::now() - chunkStart).count();

        const auto cpuStart = std::chrono::steady_clock::now();
        auto* commandList = context.BeginFrame(clearColor);
        if (!commandList)
        {
            Log::Write(LogLevel::Error, "PerformanceStress",
                "BeginFrame failed at frame " + std::to_string(frameIndex));
            completed = false;
            break;
        }
        commandList->SetPipelineState(*pipeline);
        commandList->SetRootSignature(*rootSignature);
        for (uint32_t draw = 0; draw < kDrawCalls; ++draw)
        {
            commandList->SetVertexBuffer(0, *vertexBuffer, static_cast<uint64_t>(draw) * 36ull);
            commandList->Draw(3u);
        }
        context.EndFrame();
        const float cpuFrameMs = std::chrono::duration<float, std::milli>(
            std::chrono::steady_clock::now() - cpuStart).count();

        const float wallFrameMs = std::chrono::duration<float, std::milli>(
            frameStart - lastFrameStart).count();
        lastFrameStart = frameStart;
        const float gpuFrameMs = context.GetLastGpuFrameTimeMs();
        const uint64_t trackedGpuBytes = device->GetAllocatedGpuMemoryBytes() +
                                        memoryManager.GetStats().TrackedBytes;

        BudgetFrameSample sample;
        sample.CpuFrameMs = cpuFrameMs;
        sample.GpuFrameMs = gpuFrameMs;
        sample.WallFrameMs = wallFrameMs;
        sample.DrawCalls = context.GetLastFrameDrawCalls();
        sample.Triangles = context.GetLastFrameTriangles();
        sample.GpuMemoryBytes = trackedGpuBytes;
        sample.ChunkLoads = streamStats.LoadsThisFrame;
        sample.ChunkLoadMs = chunkLoadMs;
        if (warmupActive)
        {
            if (elapsed >= options.WarmupSeconds)
            {
                warmupActive = false;
                Log::Write(LogLevel::Info, "PerformanceStress",
                    "Warmup complete; budget sampling starts at " + std::to_string(elapsed) + "s");
            }
        }
        else
        {
            budget.RecordFrame(sample);
            auto& stats = GlobalPerformanceStats();
            stats.RecordFrame(cpuFrameMs, gpuFrameMs, sample.DrawCalls, sample.Triangles, wallFrameMs);
            stats.SetGpuMemoryBytes(trackedGpuBytes, dedicatedVram);
        }

        ++frameIndex;
        if (frameStart >= nextProgress)
        {
            const BudgetReport partial = budget.Evaluate();
            std::cout << "[progress] elapsed=" << static_cast<int>(elapsed)
                      << "s frames=" << frameIndex
                      << " cpuP95=" << partial.CpuP95Ms << "ms"
                      << " gpuP95=" << partial.GpuP95Ms << "ms"
                      << " wallP95=" << partial.WallP95Ms << "ms"
                      << " vram=" << (trackedGpuBytes / (1024ull * 1024ull)) << "MiB"
                      << " residents=" << streamStats.ResidentCount
                      << " violations=" << partial.Violations.size() << std::endl;
            nextProgress = frameStart + std::chrono::seconds(30);
        }

        if (options.TargetFps > 0.0)
        {
            const double targetMs = 1000.0 / options.TargetFps;
            const double spentMs = std::chrono::duration<double, std::milli>(
                std::chrono::steady_clock::now() - frameStart).count();
            if (spentMs < targetMs)
            {
                std::this_thread::sleep_for(std::chrono::duration<double, std::milli>(targetMs - spentMs));
            }
        }
    }

    context.WaitForGPU();
    streamer.Clear();
    memoryManager.Clear();

    const uint32_t debugErrors = context.GetDebugErrorCount() + device->FlushDebugMessages();
    if (debugErrors > 0u)
    {
        budget.RecordLogCounts(debugErrors, 0u);
    }
    logFile.flush();
    uint32_t fileErrors = 0u;
    uint32_t fileWarnings = 0u;
    CountLogFileDiagnostics(options.LogPath, fileErrors, fileWarnings);
    budget.RecordLogCounts(fileErrors, fileWarnings);

    const BudgetReport report = budget.Evaluate();
    std::string reportText = FormatBudgetReport(report);
    reportText += "Adapter: " + device->GetAdapterName() + "\n";
    reportText += "Dedicated VRAM: " + std::to_string(dedicatedVram / (1024ull * 1024ull)) + " MiB\n";
    reportText += "Configured duration: " + std::to_string(options.DurationSeconds) + " s\n";
    reportText += "Warmup excluded: " + std::to_string(options.WarmupSeconds) + " s\n";
    reportText += "Completed full duration: " + std::string(completed ? "yes" : "no") + "\n";
    reportText += "Debug layer errors: " + std::to_string(debugErrors) + "\n";
    reportText += "Log file [ERROR]/[FATAL] lines: " + std::to_string(fileErrors) + "\n";
    reportText += "Log file [WARN] lines: " + std::to_string(fileWarnings) + "\n";

    std::ofstream reportFile(options.ReportPath, std::ios::trunc);
    if (reportFile)
    {
        reportFile << reportText;
    }
    std::cout << reportText;

    vertexBuffer.reset();
    uploadBuffer.reset();
    pipeline.reset();
    rootSignature.reset();
    compiler.Shutdown();
    context.Shutdown();
    budget.UninstallLogSink();
    logFile.close();
    device->Shutdown();

    return (report.Passed() && completed) ? 0 : 1;
}
