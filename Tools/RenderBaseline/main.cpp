// Stage 11.3 Render Test baseline tool.
//
// Captures or compares the fixed atmospheric reference scene defined in
// Tests/IntegrationTests/AtmosphereGoldenScene.h.
//
// Usage (run from the project root):
//   AetherRenderBaseline.exe --capture [path.png]
//   AetherRenderBaseline.exe --compare [path.png] [--tolerance-mae=2.0]
//   AetherRenderBaseline.exe --help

#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <string>
#include <vector>

#include "Core/Imaging/ImageDiff.h"
#include "Resource/Import/ImageCodec.h"
#include "AtmosphereGoldenScene.h"

namespace
{

using namespace Aether;
using namespace Aether::Test;

std::filesystem::path DefaultBaselinePath(AtmosphereGoldenScene::CameraPreset preset)
{
#ifdef AETHER_BASELINE_DIR
    return std::filesystem::path(AETHER_BASELINE_DIR) /
           AtmosphereGoldenScene::BaselineFileName(preset);
#else
    return std::filesystem::path("Tests/Baselines") /
           AtmosphereGoldenScene::BaselineFileName(preset);
#endif
}

void PrintUsage()
{
    std::cout
        << "AetherRenderBaseline - Stage 11.3 fixed-scene golden image tool\n"
        << "  --capture [path.png]     Render fixed scene and save PNG baseline\n"
        << "  --compare [path.png]     Render fixed scene and compare against PNG (default)\n"
        << "  --tolerance-mae=N        Max mean absolute channel error (default 1.0)\n"
        << "  --tolerance-p95=N        Max 95th percentile channel diff (default 6)\n"
        << "  --tolerance-outlier=N    Max percent of outlier pixels (default 0.5)\n"
        << "  --warmup=N               Warm-up frames before capture (default 4)\n"
        << "  --preset=atmosphere|shadow|raytracing|globalillumination|gpuculling|gpudriven|largescale|streaming|memoryoptimization|virtualtexture  Fixed camera preset (default atmosphere)\n"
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

} // namespace

int main(int argc, char** argv)
{
    const std::vector<std::string> args(argv + 1, argv + argc);
    bool capture = false;
    auto preset = AtmosphereGoldenScene::CameraPreset::Atmosphere;
    std::filesystem::path baselinePath = DefaultBaselinePath(preset);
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
            if (HasArgValue(args, i, value)) baselinePath = value;
        }
        else if (arg == "--compare")
        {
            capture = false;
            std::string value;
            if (HasArgValue(args, i, value)) baselinePath = value;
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
            const std::string value = arg.substr(9);
            if (value == "shadow")
            {
                preset = AtmosphereGoldenScene::CameraPreset::Shadow;
                baselinePath = DefaultBaselinePath(preset);
            }
            else if (value == "atmosphere")
            {
                preset = AtmosphereGoldenScene::CameraPreset::Atmosphere;
                baselinePath = DefaultBaselinePath(preset);
            }
            else if (value == "raytracing")
            {
                preset = AtmosphereGoldenScene::CameraPreset::RayTracing;
                baselinePath = DefaultBaselinePath(preset);
            }
            else if (value == "globalillumination")
            {
                preset = AtmosphereGoldenScene::CameraPreset::GlobalIllumination;
                baselinePath = DefaultBaselinePath(preset);
            }
            else if (value == "gpuculling")
            {
                preset = AtmosphereGoldenScene::CameraPreset::GpuCulling;
                baselinePath = DefaultBaselinePath(preset);
            }
            else if (value == "gpudriven")
            {
                preset = AtmosphereGoldenScene::CameraPreset::GpuDriven;
                baselinePath = DefaultBaselinePath(preset);
            }
            else if (value == "largescale")
            {
                preset = AtmosphereGoldenScene::CameraPreset::LargeScale;
                baselinePath = DefaultBaselinePath(preset);
            }
            else if (value == "streaming")
            {
                preset = AtmosphereGoldenScene::CameraPreset::Streaming;
                baselinePath = DefaultBaselinePath(preset);
            }
            else if (value == "memoryoptimization")
            {
                preset = AtmosphereGoldenScene::CameraPreset::MemoryOptimization;
                baselinePath = DefaultBaselinePath(preset);
            }
            else if (value == "virtualtexture")
            {
                preset = AtmosphereGoldenScene::CameraPreset::VirtualTexture;
                baselinePath = DefaultBaselinePath(preset);
            }
            else
            {
                std::cerr << "Unknown preset: " << value << "\n";
                return 2;
            }
        }
        else
        {
            std::cerr << "Unknown argument: " << arg << "\n";
            PrintUsage();
            return 2;
        }
    }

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
        if (capture)
        {
            if (!Resource::SavePngRGBA8(baselinePath,
                    AtmosphereGoldenScene::kWidth, AtmosphereGoldenScene::kHeight,
                    rgba.data()))
            {
                std::cerr << "Failed to save baseline PNG: " << baselinePath.string() << "\n";
                return 5;
            }
            std::cout << "Saved golden image: " << baselinePath.string() << "\n";
            return debugErrors == 0 ? 0 : 6;
        }
        const Resource::Rgba8Image baseline = Resource::LoadPngRGBA8(baselinePath);
        if (!baseline.Valid() ||
            baseline.Width != AtmosphereGoldenScene::kWidth ||
            baseline.Height != AtmosphereGoldenScene::kHeight)
        {
            std::cerr << "Missing or incompatible baseline PNG: " << baselinePath.string() << "\n";
            return 7;
        }
        const Imaging::ImageDiffMetrics metrics = Imaging::ComputeImageDiff(
            rgba.data(), AtmosphereGoldenScene::kWidth * 4,
            baseline.Pixels.data(), baseline.Width * 4,
            AtmosphereGoldenScene::kWidth, AtmosphereGoldenScene::kHeight);
        const bool pass = Imaging::IsWithinTolerance(metrics, tolerance) && debugErrors == 0;
        std::cout << "Compare: " << baselinePath.string() << "\n"
                  << Imaging::FormatImageDiff(metrics, tolerance) << "\n"
                  << (pass ? "PASS" : "FAIL") << "\n";
        return pass ? 0 : 1;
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

    if (capture)
    {
        if (!Resource::SavePngRGBA8(baselinePath,
                AtmosphereGoldenScene::kWidth, AtmosphereGoldenScene::kHeight, rgba.data()))
        {
            std::cerr << "Failed to save baseline PNG: " << baselinePath.string() << "\n";
            return 5;
        }
        std::cout << "Saved golden image: " << baselinePath.string() << "\n";
        return debugErrors == 0 ? 0 : 6;
    }

    const Resource::Rgba8Image baseline = Resource::LoadPngRGBA8(baselinePath);
    if (!baseline.Valid() ||
        baseline.Width != AtmosphereGoldenScene::kWidth ||
        baseline.Height != AtmosphereGoldenScene::kHeight)
    {
        std::cerr << "Missing or incompatible baseline PNG: " << baselinePath.string() << "\n";
        return 7;
    }

    const Imaging::ImageDiffMetrics metrics = Imaging::ComputeImageDiff(
        rgba.data(), AtmosphereGoldenScene::kWidth * 4,
        baseline.Pixels.data(), baseline.Width * 4,
        AtmosphereGoldenScene::kWidth, AtmosphereGoldenScene::kHeight);
    const bool pass = Imaging::IsWithinTolerance(metrics, tolerance) && debugErrors == 0;
    std::cout << "Compare: " << baselinePath.string() << "\n"
              << Imaging::FormatImageDiff(metrics, tolerance) << "\n"
              << (pass ? "PASS" : "FAIL") << "\n";
    return pass ? 0 : 1;
}
