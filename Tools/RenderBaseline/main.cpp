// Stage 11.3 / OW-024 fixed-scene baseline tool.
//
// Captures or compares golden images from the fixed atmospheric reference scene
// (Tests/IntegrationTests/AtmosphereGoldenScene.h) or from the OW-024 open world
// integration scene (Tests/IntegrationTests/OpenWorldGoldenScene.h).
//
// Usage (run from the project root):
//   AetherRenderBaseline.exe --capture [path.png] --preset=<name>
//   AetherRenderBaseline.exe --compare [path.png] --preset=<name>
//   AetherRenderBaseline.exe --help

#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <string>
#include <vector>

#include "Core/Imaging/ImageDiff.h"
#include "Resource/Import/ImageCodec.h"
#include "AtmosphereGoldenScene.h"
#include "OpenWorldGoldenScene.h"

namespace
{

using namespace Aether;
using namespace Aether::Test;

std::filesystem::path BaselineDir()
{
#ifdef AETHER_BASELINE_DIR
    return std::filesystem::path(AETHER_BASELINE_DIR);
#else
    return std::filesystem::path("Tests/Baselines");
#endif
}

std::filesystem::path DefaultBaselinePath(AtmosphereGoldenScene::CameraPreset preset)
{
    return BaselineDir() / AtmosphereGoldenScene::BaselineFileName(preset);
}

std::filesystem::path DefaultBaselinePath(OpenWorldGoldenScene::CameraPreset preset)
{
    return BaselineDir() / OpenWorldGoldenScene::BaselineFileName(preset);
}

bool TryAtmospherePreset(
    const std::string& value, AtmosphereGoldenScene::CameraPreset& preset)
{
    if (value == "atmosphere") preset = AtmosphereGoldenScene::CameraPreset::Atmosphere;
    else if (value == "shadow") preset = AtmosphereGoldenScene::CameraPreset::Shadow;
    else if (value == "raytracing") preset = AtmosphereGoldenScene::CameraPreset::RayTracing;
    else if (value == "globalillumination") preset = AtmosphereGoldenScene::CameraPreset::GlobalIllumination;
    else if (value == "gpuculling") preset = AtmosphereGoldenScene::CameraPreset::GpuCulling;
    else if (value == "gpudriven") preset = AtmosphereGoldenScene::CameraPreset::GpuDriven;
    else if (value == "largescale") preset = AtmosphereGoldenScene::CameraPreset::LargeScale;
    else if (value == "streaming") preset = AtmosphereGoldenScene::CameraPreset::Streaming;
    else if (value == "memoryoptimization") preset = AtmosphereGoldenScene::CameraPreset::MemoryOptimization;
    else if (value == "virtualtexture") preset = AtmosphereGoldenScene::CameraPreset::VirtualTexture;
    else return false;
    return true;
}

bool TryOpenWorldPreset(
    const std::string& value, OpenWorldGoldenScene::CameraPreset& preset)
{
    if (value == "terrain") preset = OpenWorldGoldenScene::CameraPreset::Terrain;
    else if (value == "vegetation") preset = OpenWorldGoldenScene::CameraPreset::Vegetation;
    else if (value == "water") preset = OpenWorldGoldenScene::CameraPreset::Water;
    else if (value == "road") preset = OpenWorldGoldenScene::CameraPreset::Road;
    else if (value == "worldpartition") preset = OpenWorldGoldenScene::CameraPreset::WorldPartition;
    else if (value == "gameplay") preset = OpenWorldGoldenScene::CameraPreset::Gameplay;
    else if (value == "highres_overview") preset = OpenWorldGoldenScene::CameraPreset::HighResOverview;
    else if (value == "highres_gameplay") preset = OpenWorldGoldenScene::CameraPreset::HighResGameplay;
    else return false;
    return true;
}

void PrintUsage()
{
    std::cout
        << "AetherRenderBaseline - fixed-scene golden image tool\n"
        << "  --capture [path.png]     Render fixed scene and save PNG baseline\n"
        << "  --compare [path.png]     Render fixed scene and compare against PNG (default)\n"
        << "  --tolerance-mae=N        Max mean absolute channel error (default 1.0)\n"
        << "  --tolerance-p95=N        Max 95th percentile channel diff (default 6)\n"
        << "  --tolerance-outlier=N    Max percent of outlier pixels (default 0.5)\n"
        << "  --warmup=N               Warm-up frames before capture (default 4)\n"
        << "  --perturb=<name>         Apply an OW-024 open world perturbation (sun_direction, atmosphere_exposure_fog, camera_pose, content_group)\n"
        << "  --preset=atmosphere|shadow|raytracing|globalillumination|gpuculling|gpudriven|largescale|streaming|memoryoptimization|virtualtexture\n"
        << "  --preset=terrain|vegetation|water|road|worldpartition|gameplay|highres_overview|highres_gameplay (OW-024)\n"
        << "  --help                   Show this help\n";
}

bool HasArgValue(const std::vector<std::string>& args, std::size_t& index, std::string& value)
{
    if (index + 1 < args.size() && !args[index + 1].empty() && args[index + 1][0] != '-')
    {
        value = args[++index];
        return true;
    }
    return false;
}

int FinishCaptureOrCompare(
    bool capture,
    const std::filesystem::path& baselinePath,
    uint32_t width, uint32_t height,
    uint32_t debugErrors,
    const std::vector<uint8_t>& rgba,
    const Imaging::ImageDiffTolerance& tolerance)
{
    if (capture)
    {
        if (!Resource::SavePngRGBA8(baselinePath, width, height, rgba.data()))
        {
            std::cerr << "Failed to save baseline PNG: " << baselinePath.string() << "\n";
            return 5;
        }
        std::cout << "Saved golden image: " << baselinePath.string() << "\n";
        return debugErrors == 0 ? 0 : 6;
    }

    const Resource::Rgba8Image baseline = Resource::LoadPngRGBA8(baselinePath);
    if (!baseline.Valid() ||
        baseline.Width != width ||
        baseline.Height != height)
    {
        std::cerr << "Missing or incompatible baseline PNG: " << baselinePath.string() << "\n";
        return 7;
    }
    const Imaging::ImageDiffMetrics metrics = Imaging::ComputeImageDiff(
        rgba.data(), width * 4,
        baseline.Pixels.data(), baseline.Width * 4,
        width, height);
    const bool pass = Imaging::IsWithinTolerance(metrics, tolerance) && debugErrors == 0;
    std::cout << "Compare: " << baselinePath.string() << "\n"
              << Imaging::FormatImageDiff(metrics, tolerance) << "\n"
              << (pass ? "PASS" : "FAIL") << "\n";
    return pass ? 0 : 1;
}

int RunAtmospherePreset(
    AtmosphereGoldenScene::CameraPreset preset,
    bool capture,
    const std::filesystem::path& baselinePath,
    const Imaging::ImageDiffTolerance& tolerance,
    uint32_t warmupFrames)
{
    if (preset == AtmosphereGoldenScene::CameraPreset::VirtualTexture)
    {
        std::vector<uint8_t> rgba;
        uint32_t debugErrors = 0u;
        const bool rendered = AtmosphereGoldenScene::RenderVirtualTexture(
            rgba, &debugErrors);
        if (!rendered || rgba.size() !=
            static_cast<std::size_t>(AtmosphereGoldenScene::kWidth) *
            AtmosphereGoldenScene::kHeight * 4)
        {
            std::cerr << "Virtual texture golden render failed\n";
            return 4;
        }
        std::cout << "Fixed scene: " << AtmosphereGoldenScene::kWidth << "x"
                  << AtmosphereGoldenScene::kHeight << ", warmup=8"
                  << ", DebugLayerErrors=" << debugErrors << std::endl;
        return FinishCaptureOrCompare(capture, baselinePath,
            AtmosphereGoldenScene::kWidth, AtmosphereGoldenScene::kHeight,
            debugErrors, rgba, tolerance);
    }

    AtmosphereGoldenScene scene;
    if (!scene.Initialize())
    {
        std::cerr << "Failed to initialize fixed atmosphere scene\n";
        return 3;
    }
    scene.SetCameraPreset(preset);

    const bool needsRayTracing =
        preset == AtmosphereGoldenScene::CameraPreset::RayTracing ||
        preset == AtmosphereGoldenScene::CameraPreset::GlobalIllumination;
    if (needsRayTracing && !scene.IsRayTracingSupported())
    {
        std::cerr << "DXR Ray Tracing is unavailable on this device\n";
        scene.Shutdown();
        return 3;
    }

    std::vector<uint8_t> rgba;
    Renderer::Stage7Config config = AtmosphereGoldenScene::GoldenConfig();
    if (preset == AtmosphereGoldenScene::CameraPreset::RayTracing)
    {
        config = AtmosphereGoldenScene::RayTracingConfig();
    }
    else if (preset == AtmosphereGoldenScene::CameraPreset::GlobalIllumination)
    {
        config = AtmosphereGoldenScene::GlobalIlluminationConfig();
    }
    else if (preset == AtmosphereGoldenScene::CameraPreset::GpuCulling)
    {
        config = AtmosphereGoldenScene::GpuCullingConfig();
    }
    else if (preset == AtmosphereGoldenScene::CameraPreset::GpuDriven)
    {
        config = AtmosphereGoldenScene::GpuDrivenConfig();
    }
    const bool rendered = preset == AtmosphereGoldenScene::CameraPreset::LargeScale
        ? scene.RenderLargeScale(rgba)
        : (preset == AtmosphereGoldenScene::CameraPreset::Streaming
            ? scene.RenderStreaming(rgba)
            : (preset == AtmosphereGoldenScene::CameraPreset::MemoryOptimization
                ? scene.RenderMemoryOptimization(rgba)
                : scene.RenderWithConfig(
                    config, AtmosphereGoldenScene::LightDirection(), rgba, warmupFrames)));
    const uint32_t debugErrors = scene.GetDebugErrorCount();
    scene.Shutdown();

    if (!rendered || rgba.size() !=
        static_cast<std::size_t>(AtmosphereGoldenScene::kWidth) *
        AtmosphereGoldenScene::kHeight * 4)
    {
        std::cerr << "Fixed scene render failed\n";
        return 4;
    }

    std::cout << "Fixed scene: " << AtmosphereGoldenScene::kWidth << "x"
              << AtmosphereGoldenScene::kHeight << ", warmup=" << warmupFrames
              << ", DebugLayerErrors=" << debugErrors << std::endl;
    return FinishCaptureOrCompare(capture, baselinePath,
        AtmosphereGoldenScene::kWidth, AtmosphereGoldenScene::kHeight,
        debugErrors, rgba, tolerance);
}

int RunOpenWorldPreset(
    OpenWorldGoldenScene::CameraPreset preset,
    bool capture,
    const std::filesystem::path& baselinePath,
    const Imaging::ImageDiffTolerance& tolerance,
    const std::string& perturbationName)
{
    OpenWorldGoldenScene::RenderOptions options{};
    if (!perturbationName.empty())
    {
        bool found = false;
        for (const auto& perturbation : OpenWorldGoldenScene::PerturbationsFor(preset))
        {
            if (perturbationName == perturbation.Name)
            {
                options = perturbation.Options;
                found = true;
                break;
            }
        }
        if (!found)
        {
            std::cerr << "Unknown perturbation: " << perturbationName << "\n";
            return 2;
        }
    }

    OpenWorldGoldenScene scene;
    if (!scene.Initialize())
    {
        std::cerr << "Failed to initialize open world golden scene from '"
                  << OpenWorldGoldenScene::ScenePath().string() << "'\n";
        return 3;
    }
    std::vector<uint8_t> rgba;
    uint32_t debugErrors = 0u;
    const bool rendered = scene.RenderPreset(preset, rgba, options, &debugErrors);
    const std::size_t entities = scene.GetEntityCount();
    const std::size_t terrainChunks = scene.GetTerrainChunkCount();
    const std::size_t items = scene.GetVisibleItemCount(options);
    scene.Shutdown();

    const uint32_t width = OpenWorldGoldenScene::Width(preset);
    const uint32_t height = OpenWorldGoldenScene::Height(preset);
    if (!rendered || rgba.size() != OpenWorldGoldenScene::ExpectedPixelCount(preset))
    {
        std::cerr << "Open world preset render failed\n";
        return 4;
    }
    std::cout << "Open world scene: " << OpenWorldGoldenScene::ScenePath().string()
              << ", entities=" << entities << ", terrainChunks=" << terrainChunks
              << ", renderItems=" << items << "\n"
              << "Fixed scene: " << width << "x" << height
              << ", warmup=" << OpenWorldGoldenScene::kWarmupFrames
              << ", DebugLayerErrors=" << debugErrors << std::endl;
    return FinishCaptureOrCompare(
        capture, baselinePath, width, height, debugErrors, rgba, tolerance);
}

} // namespace

int main(int argc, char** argv)
{
    const std::vector<std::string> args(argv + 1, argv + argc);
    bool capture = false;
    std::string presetName = "atmosphere";
    std::string perturbationName;
    std::filesystem::path baselinePath;
    bool explicitPath = false;
    Imaging::ImageDiffTolerance tolerance;
    uint32_t warmupFrames = AtmosphereGoldenScene::kWarmupFrames;

    for (std::size_t i = 0; i < args.size(); ++i)
    {
        const std::string& arg = args[i];
        if (arg == "--help" || arg == "-h")
        {
            PrintUsage();
            return 0;
        }
        if (arg == "--capture")
        {
            capture = true;
            std::string value;
            if (HasArgValue(args, i, value))
            {
                baselinePath = value;
                explicitPath = true;
            }
        }
        else if (arg == "--compare")
        {
            capture = false;
            std::string value;
            if (HasArgValue(args, i, value))
            {
                baselinePath = value;
                explicitPath = true;
            }
        }
        else if (arg.rfind("--tolerance-mae=", 0) == 0)
        {
            tolerance.MaxMeanAbsoluteError = std::stof(arg.substr(16));
        }
        else if (arg.rfind("--tolerance-p95=", 0) == 0)
        {
            tolerance.MaxP95ChannelDiff = static_cast<uint32_t>(std::stoul(arg.substr(16)));
        }
        else if (arg.rfind("--tolerance-outlier=", 0) == 0)
        {
            tolerance.MaxOutlierRatio = std::stof(arg.substr(20)) / 100.0f;
        }
        else if (arg.rfind("--warmup=", 0) == 0)
        {
            warmupFrames = static_cast<uint32_t>(std::stoul(arg.substr(9)));
        }
        else if (arg.rfind("--preset=", 0) == 0)
        {
            presetName = arg.substr(9);
        }
        else if (arg.rfind("--perturb=", 0) == 0)
        {
            perturbationName = arg.substr(10);
        }
        else
        {
            std::cerr << "Unknown argument: " << arg << "\n";
            PrintUsage();
            return 2;
        }
    }

    AtmosphereGoldenScene::CameraPreset atmospherePreset{};
    OpenWorldGoldenScene::CameraPreset openWorldPreset{};
    bool isOpenWorld = false;
    if (TryAtmospherePreset(presetName, atmospherePreset))
    {
        if (!explicitPath) baselinePath = DefaultBaselinePath(atmospherePreset);
    }
    else if (TryOpenWorldPreset(presetName, openWorldPreset))
    {
        isOpenWorld = true;
        if (!explicitPath) baselinePath = DefaultBaselinePath(openWorldPreset);
    }
    else
    {
        std::cerr << "Unknown preset: " << presetName << "\n";
        return 2;
    }

    return isOpenWorld
        ? RunOpenWorldPreset(openWorldPreset, capture, baselinePath, tolerance,
            perturbationName)
        : RunAtmospherePreset(atmospherePreset, capture, baselinePath, tolerance,
            warmupFrames);
}
