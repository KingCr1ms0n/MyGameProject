// RENDER-AUDIT-FIX-001 fixed-camera material comparison capture tool.
//
// Renders the same six glTF PBR material combinations on the same sphere with
// a fixed camera, light and neutral ACES tone mapping, and writes PNG evidence.
// Compiled with AETHER_PBR_AUDIT_FIX_001 for the post-fix full-map pipeline;
// without that define it builds against the pre-fix two-map pipeline so the
// exact same test cases can be captured before and after the fix.
//
// Usage (from the project root):
//   AetherPBRMaterialCapture.exe --output-dir=<dir> [--mode=deferred|forward|both]

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

#include "Core/Math/MathUtils.h"
#include "Platform/Windows/Win32Window.h"
#include "Renderer/Material/PBRMaterial.h"
#include "Renderer/Renderer.h"
#include "Renderer/Scene/Camera.h"
#include "Renderer/Texture/Texture2D.h"
#include "RenderProbe.h"
#include "Resource/Import/ImageCodec.h"
#include "Resource/Import/TextureImporter.h"

namespace
{

using namespace Aether;
using namespace Aether::Math;
using namespace Aether::RHI;
using namespace Aether::Renderer;
using namespace Aether::Resource;
using namespace Aether::Test;

constexpr float kClearColor[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
constexpr Vector4 kLightDirection{ -0.55f, -0.62f, 0.56f, 0.0f };
constexpr Vector4 kLightColor{ 3.2f, 3.2f, 3.2f, 0.0f };
constexpr Vector4 kAmbient{ 0.22f, 0.22f, 0.22f, 0.0f };

std::filesystem::path FindRepoRoot()
{
    const std::vector<std::filesystem::path> candidates = {
        std::filesystem::current_path(),
        std::filesystem::current_path().parent_path(),
        std::filesystem::current_path().parent_path().parent_path(),
        std::filesystem::current_path().parent_path().parent_path().parent_path()
    };
    for (const auto& candidate : candidates)
    {
        if (std::filesystem::exists(candidate / "Tests/TestAssets/PBR/base_color.png"))
        {
            return candidate;
        }
    }
    return {};
}

Stage7Config MakeNeutralConfig(bool deferred)
{
    Stage7Config config{};
    config.DeferredEnabled = deferred;
    config.HDREnabled = true;
    config.ToneMappingEnabled = true;
    config.ToneMappingMode = 1u; // ACES
    config.Exposure = 1.0f;
    config.Contrast = 1.0f;
    config.Saturation = 1.0f;
    config.Gamma = 2.2f;
    config.AmbientFillStrength = 0.0f;
    return config;
}

struct CaptureContext
{
    Win32Window Window;
    std::unique_ptr<RHIDevice> Device;
    RHIContext Context;
    Aether::Renderer::Renderer EngineRenderer;
    std::unique_ptr<RenderProbe> Probe;
    std::unique_ptr<RHIFence> UploadFence;
    std::vector<std::unique_ptr<Texture2D>> Textures;
    Camera ViewCamera;

    bool Initialize()
    {
        if (!Window.Initialize(L"Aether PBR Material Capture", 256, 256)) return false;
        Window.Show();
        Device = RHICreateDevice(RHIBackend::D3D12);
        if (!Device || !Context.Initialize(*Device, Window.GetHandle(), 256, 256)) return false;
        if (!EngineRenderer.Initialize(*Device, Context, AETHER_BASIC_SHADER_PATH)) return false;
        UploadFence = Device->CreateFence();
        if (!UploadFence) return false;
        EngineRenderer.SetShadowsEnabled(false);
        EngineRenderer.SetCascadeShadowsEnabled(false);
        EngineRenderer.SetPointLightShadowsEnabled(false);
        EngineRenderer.SetContactShadowsEnabled(false);
#ifdef AETHER_PBR_AUDIT_FIX_001
        EngineRenderer.SetPBREnabled(true);
#endif
        ViewCamera.Position = { 0.0f, 0.0f, -3.1f };
        ViewCamera.LookAt(Vector3::Zero());
        ViewCamera.FovY = DegreesToRadians(55.0f);
        ViewCamera.SetAspect(1.0f);
        Probe = std::make_unique<RenderProbe>(*Device, *Context.GetQueue(), 256, 256, kClearColor);
        return Probe && Probe->IsValid();
    }

    const Texture2D* Load(const char* name, bool srgb)
    {
        const auto path = FindRepoRoot() / "Tests/TestAssets/PBR" / name;
        auto imported = TextureImporter::ImportFile(path.string());
        if (!imported || imported->Width == 0 || imported->Height == 0) return nullptr;
        auto texture = std::make_unique<Texture2D>();
        if (!texture->Initialize(*Device, *Context.GetQueue(), *UploadFence,
                imported->Width, imported->Height,
                imported->RGBA.data(), imported->RGBA.size(), name, nullptr, srgb))
        {
            return nullptr;
        }
        const Texture2D* result = texture.get();
        Textures.push_back(std::move(texture));
        return result;
    }

    bool Save(const PixelImage& image, const std::filesystem::path& path) const
    {
        std::vector<uint8_t> rgba(static_cast<std::size_t>(image.Width()) * image.Height() * 4);
        for (uint32_t y = 0; y < image.Height(); ++y)
        {
            for (uint32_t x = 0; x < image.Width(); ++x)
            {
                const Pixel p = image.At(x, y);
                const std::size_t offset = (static_cast<std::size_t>(y) * image.Width() + x) * 4;
                rgba[offset + 0] = p.R;
                rgba[offset + 1] = p.G;
                rgba[offset + 2] = p.B;
                rgba[offset + 3] = p.A;
            }
        }
        return SavePngRGBA8(path, image.Width(), image.Height(), rgba.data());
    }

    PixelImage Render(const PBRMaterial& material, bool deferred)
    {
        RenderItem item{};
        item.Mesh = &EngineRenderer.GetSphereMesh();
        item.PBR = &material;
        item.Model = Matrix4x4::Identity();
        item.NormalMatrix = Matrix4x4::Identity();
        EngineRenderer.SetStage7Config(MakeNeutralConfig(deferred));
        EngineRenderer.RenderFrameToTarget(
            Probe->Target(), ViewCamera, { item },
            kClearColor, kLightDirection, kLightColor, kAmbient);
        return Probe->ReadPixels(Context.GetFrameCount());
    }

    void Shutdown()
    {
        Probe.reset();
        Textures.clear();
        UploadFence.reset();
        EngineRenderer.Shutdown();
        Context.Shutdown();
        Device.reset();
        Window.Shutdown();
    }
};

double MeanAbsDiff(const PixelImage& a, const PixelImage& b)
{
    double sum = 0.0;
    for (uint32_t y = 0; y < a.Height(); ++y)
    {
        for (uint32_t x = 0; x < a.Width(); ++x)
        {
            const Pixel pa = a.At(x, y);
            const Pixel pb = b.At(x, y);
            sum += std::abs(static_cast<int>(pa.R) - static_cast<int>(pb.R));
            sum += std::abs(static_cast<int>(pa.G) - static_cast<int>(pb.G));
            sum += std::abs(static_cast<int>(pa.B) - static_cast<int>(pb.B));
        }
    }
    return sum / (static_cast<double>(a.Width()) * a.Height() * 3.0);
}

struct MaterialCase
{
    const char* Name;
    PBRMaterialDesc Desc;
    float EmissiveIntensity = 0.0f;
};

} // namespace

int main(int argc, char** argv)
{
    std::filesystem::path outputDir = "Docs/RenderAuditFix001/Compare";
    std::string mode = "both";
    for (int i = 1; i < argc; ++i)
    {
        const std::string arg = argv[i];
        if (arg.rfind("--output-dir=", 0) == 0) outputDir = arg.substr(13);
        else if (arg.rfind("--mode=", 0) == 0) mode = arg.substr(7);
    }
    std::filesystem::create_directories(outputDir);

    CaptureContext capture;
    if (!capture.Initialize())
    {
        std::cerr << "Failed to initialize capture context\n";
        return 1;
    }

    const Texture2D* base = capture.Load("base_color.png", true);
    const Texture2D* normal = capture.Load("normal_bump.png", false);
#ifdef AETHER_PBR_AUDIT_FIX_001
    const Texture2D* mr = capture.Load("mr_smooth.png", false);
    const Texture2D* orm = capture.Load("orm_full.png", false);
    const Texture2D* ao = capture.Load("ao_dark.png", false);
    const Texture2D* emissive = capture.Load("emissive_bright.png", true);
    if (!base || !normal || !mr || !orm || !ao || !emissive)
#else
    if (!base || !normal)
#endif
    {
        std::cerr << "Failed to load PBR test textures\n";
        return 2;
    }

    PBRMaterialDesc d1{}; d1.BaseColorTexture = base;
    PBRMaterialDesc d2 = d1; d2.NormalTexture = normal;
#ifdef AETHER_PBR_AUDIT_FIX_001
    PBRMaterialDesc d3 = d1; d3.MetallicRoughnessTexture = mr;
    PBRMaterialDesc d4 = d2; d4.MetallicRoughnessTexture = mr;
    PBRMaterialDesc d5 = d4;
    d5.MetallicRoughnessTexture = orm;
    d5.OcclusionTexture = orm;
    d5.CombinedORM = true;
    d5.EmissiveTexture = emissive;
    PBRMaterialDesc d6 = d1; d6.EmissiveTexture = emissive;
    const std::vector<MaterialCase> cases = {
        { "01_basecolor", d1, 0.0f },
        { "02_basecolor_normal", d2, 0.0f },
        { "03_basecolor_mr", d3, 0.0f },
        { "04_basecolor_normal_mr", d4, 0.0f },
        { "05_full_orm_emissive", d5, 1.5f },
        { "06_emissive", d6, 1.5f }
    };
#else
    const std::vector<MaterialCase> cases = {
        { "01_basecolor", d1, 0.0f },
        { "02_basecolor_normal", d2, 0.0f },
        { "03_basecolor_mr", d1, 0.0f },
        { "04_basecolor_normal_mr", d2, 0.0f },
        { "05_full_orm_emissive", d2, 0.0f },
        { "06_emissive", d1, 0.0f }
    };
#endif

    const bool captureDeferred = mode == "deferred" || mode == "both";
    const bool captureForward = mode == "forward" || mode == "both";

    for (const MaterialCase& testCase : cases)
    {
        PBRMaterialParams params{};
        params.BaseColor = Vector4::One();
        params.Metallic = 1.0f;
        params.Roughness = 1.0f;
        params.EmissiveIntensity = testCase.EmissiveIntensity;
        params.EmissiveColor = testCase.EmissiveIntensity > 0.0f
            ? Vector4::One() : Vector4::Zero();
        PBRMaterial material;
        if (!material.Initialize(*capture.Device, capture.EngineRenderer.GetShaderCompiler(),
                AETHER_PBR_SHADER_PATH, testCase.Desc, params))
        {
            std::cerr << "Failed to initialize material " << testCase.Name << "\n";
            return 3;
        }
        if (captureDeferred)
        {
            const PixelImage image = capture.Render(material, true);
            const auto path = outputDir / (std::string(testCase.Name) + "_deferred.png");
            if (!capture.Save(image, path))
            {
                std::cerr << "Failed to save " << path.string() << "\n";
                return 4;
            }
        }
        if (captureForward)
        {
            const PixelImage image = capture.Render(material, false);
            const auto path = outputDir / (std::string(testCase.Name) + "_forward.png");
            if (!capture.Save(image, path))
            {
                std::cerr << "Failed to save " << path.string() << "\n";
                return 4;
            }
            if (captureDeferred)
            {
                const PixelImage deferred = capture.Render(material, true);
                std::cout << testCase.Name << " Forward/Deferred MeanAbsDiff = "
                          << MeanAbsDiff(image, deferred) << "\n";
            }
        }
        material.Shutdown();
    }

    capture.Shutdown();
    std::cout << "Captured " << cases.size() << " material cases into "
              << outputDir.string() << "\n";
    return 0;
}
