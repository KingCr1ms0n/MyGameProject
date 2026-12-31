#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

#include "Core/Math/MathUtils.h"
#include "Platform/Windows/Win32Window.h"
#include "Renderer/Material/PBRMaterial.h"
#include "Renderer/Renderer.h"
#include "Renderer/Scene/Camera.h"
#include "Renderer/Scene/SceneRenderer.h"
#include "Renderer/Texture/Texture2D.h"
#include "RenderProbe.h"
#include "Resource/Asset/AssetManager.h"
#include "Resource/Import/DefaultImporters.h"
#include "Resource/Import/GLTFImporter.h"
#include "Resource/Import/TextureImporter.h"
#include "Resource/Material/MaterialResource.h"
#include "Scene/Component/LightComponent.h"
#include "Scene/Serialization/Json.h"
#include "Scene/Serialization/SceneSerializer.h"
#include "Scene/World.h"

namespace
{

using namespace Aether;
using namespace Aether::Math;
using namespace Aether::RHI;
using namespace Aether::Renderer;
using namespace Aether::Resource;
using namespace Aether::Scene;
using namespace Aether::Scene::Serialization;
using namespace Aether::Test;
using Json = Aether::Scene::Serialization::JsonValue;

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

std::string EscapeJsonPath(const std::filesystem::path& path)
{
    std::string out;
    for (const char c : path.generic_string())
    {
        if (c == '\\' || c == '"') out.push_back('\\');
        out.push_back(c);
    }
    return out;
}

uint32_t PixelDiffCount(const PixelImage& a, const PixelImage& b, uint8_t threshold = 4)
{
    EXPECT_EQ(a.Width(), b.Width());
    EXPECT_EQ(a.Height(), b.Height());
    uint32_t count = 0;
    for (uint32_t y = 0; y < a.Height(); ++y)
    {
        for (uint32_t x = 0; x < a.Width(); ++x)
        {
            const Pixel pa = a.At(x, y);
            const Pixel pb = b.At(x, y);
            if (std::max({ std::abs(static_cast<int>(pa.R) - static_cast<int>(pb.R)),
                           std::abs(static_cast<int>(pa.G) - static_cast<int>(pb.G)),
                           std::abs(static_cast<int>(pa.B) - static_cast<int>(pb.B)) }) >
                threshold)
            {
                ++count;
            }
        }
    }
    return count;
}

double MeanAbsDiff(const PixelImage& a, const PixelImage& b)
{
    EXPECT_EQ(a.Width(), b.Width());
    EXPECT_EQ(a.Height(), b.Height());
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

uint32_t MaxChannel(const PixelImage& image)
{
    uint32_t best = 0;
    for (uint32_t y = 0; y < image.Height(); ++y)
    {
        for (uint32_t x = 0; x < image.Width(); ++x)
        {
            const Pixel p = image.At(x, y);
            best = std::max<uint32_t>(best, std::max<uint32_t>(p.R, std::max(p.G, p.B)));
        }
    }
    return best;
}

uint32_t MeanChannel(const PixelImage& image, int channel)
{
    uint64_t sum = 0;
    for (uint32_t y = 0; y < image.Height(); ++y)
    {
        for (uint32_t x = 0; x < image.Width(); ++x)
        {
            const Pixel p = image.At(x, y);
            sum += channel == 0 ? p.R : (channel == 1 ? p.G : p.B);
        }
    }
    return static_cast<uint32_t>(sum / (image.Width() * image.Height()));
}

// Average a channel only over pixels covered by the reference geometry, so
// the black clear-color background does not dilute the measured material effect.
uint32_t MeanChannelOnGeometry(
    const PixelImage& image, const PixelImage& mask, int channel)
{
    uint64_t sum = 0;
    uint32_t count = 0;
    for (uint32_t y = 0; y < image.Height(); ++y)
    {
        for (uint32_t x = 0; x < image.Width(); ++x)
        {
            const Pixel m = mask.At(x, y);
            if (m.R + m.G + m.B <= 3) continue;
            const Pixel p = image.At(x, y);
            sum += channel == 0 ? p.R : (channel == 1 ? p.G : p.B);
            ++count;
        }
    }
    return count > 0 ? static_cast<uint32_t>(sum / count) : 0u;
}

struct PBRTextureHarness
{
    Win32Window Window;
    std::unique_ptr<RHIDevice> Device;
    RHIContext Context;
    Aether::Renderer::Renderer EngineRenderer;
    std::unique_ptr<RenderProbe> Probe;
    std::vector<std::unique_ptr<Texture2D>> Textures;
    std::unique_ptr<RHIFence> UploadFence;
    Camera ViewCamera;

    bool Initialize()
    {
        if (!Window.Initialize(L"Aether PBR Texture Chain", 256, 256)) return false;
        Window.Show();
        Device = RHICreateDevice(RHIBackend::D3D12);
        if (!Device || !Context.Initialize(*Device, Window.GetHandle(), 256, 256)) return false;
        if (!EngineRenderer.Initialize(*Device, Context, AETHER_BASIC_SHADER_PATH)) return false;
        UploadFence = Device->CreateFence();
        if (!UploadFence) return false;

        // Disable all shadow paths so Forward and Deferred see identical direct light.
        EngineRenderer.SetShadowsEnabled(false);
        EngineRenderer.SetCascadeShadowsEnabled(false);
        EngineRenderer.SetPointLightShadowsEnabled(false);
        EngineRenderer.SetContactShadowsEnabled(false);
        EngineRenderer.SetPBREnabled(true);

        ViewCamera.Position = { 0.0f, 0.0f, -3.1f };
        ViewCamera.LookAt(Vector3::Zero());
        ViewCamera.FovY = DegreesToRadians(55.0f);
        ViewCamera.SetAspect(1.0f);

        Probe = std::make_unique<RenderProbe>(
            *Device, *Context.GetQueue(), 256, 256, kClearColor);
        return Probe && Probe->IsValid();
    }

    const Texture2D* LoadTexture(const char* name, bool srgb)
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

    Stage7Config MakeConfig(bool deferred, float exposure = 1.0f) const
    {
        Stage7Config config{};
        config.DeferredEnabled = deferred;
        config.HDREnabled = true;
        config.ToneMappingEnabled = true;
        config.ToneMappingMode = 1u; // ACES
        config.Exposure = exposure;
        config.Contrast = 1.0f;
        config.Saturation = 1.0f;
        config.Temperature = 0.0f;
        config.Gamma = 2.2f;
        config.AmbientFillStrength = 0.0f;
        config.SSAOEnabled = false;
        config.BloomEnabled = false;
        config.TAAEnabled = false;
        config.AtmosphereEnabled = false;
        config.VolumetricFogEnabled = false;
        config.MotionBlurEnabled = false;
        config.DepthOfFieldEnabled = false;
        config.SunShaftsEnabled = false;
        config.HighlightWarmth = 0.0f;
        config.ShadowCoolness = 0.0f;
        config.FilmicContrast = 0.0f;
        return config;
    }

    PixelImage Render(const PBRMaterial& material, bool deferred,
        const Vector4& lightColor = kLightColor,
        const Vector4& ambient = kAmbient,
        float exposure = 1.0f)
    {
        RenderItem item{};
        item.Mesh = &EngineRenderer.GetSphereMesh();
        item.PBR = &material;
        item.Model = Matrix4x4::Identity();
        item.NormalMatrix = Matrix4x4::Identity();
        EngineRenderer.SetStage7Config(MakeConfig(deferred, exposure));
        EngineRenderer.RenderFrameToTarget(
            Probe->Target(), ViewCamera, { item },
            kClearColor, kLightDirection, lightColor, ambient);
        return Probe->ReadPixels(Context.GetFrameCount());
    }

    PBRMaterialDesc MakeDesc(
        bool base, bool normal, bool mr, bool ao, bool emissive,
        bool orm = false) const
    {
        PBRMaterialDesc desc{};
        desc.ColorTargetFormat = RHIFormat::R8G8B8A8_UNORM;
        desc.DepthStencilFormat = RHIFormat::D32_FLOAT;
        desc.BaseColorTexture = base ? loadCached("base_color.png", true) : nullptr;
        desc.NormalTexture = normal ? loadCached("normal_bump.png", false) : nullptr;
        desc.MetallicRoughnessTexture = mr ? loadCached("mr_smooth.png", false) : nullptr;
        desc.OcclusionTexture = ao ? loadCached("ao_dark.png", false) : nullptr;
        desc.EmissiveTexture = emissive ? loadCached("emissive_bright.png", true) : nullptr;
        desc.CombinedORM = orm;
        return desc;
    }

    const Texture2D* loadCached(const char* name, bool srgb) const
    {
        return const_cast<PBRTextureHarness*>(this)->LoadTexture(name, srgb);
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

// 1) Six required material map combinations must each produce a distinct GPU image.
TEST(PBRTextureChainRender, SixMaterialCombinationsProduceDistinctPixels)
{
    PBRTextureHarness harness;
    ASSERT_TRUE(harness.Initialize());

    const Texture2D* baseColor = harness.LoadTexture("base_color.png", true);
    const Texture2D* normalBump = harness.LoadTexture("normal_bump.png", false);
    const Texture2D* mrSmooth = harness.LoadTexture("mr_smooth.png", false);
    const Texture2D* orm = harness.LoadTexture("orm_full.png", false);
    const Texture2D* aoDark = harness.LoadTexture("ao_dark.png", false);
    const Texture2D* emissive = harness.LoadTexture("emissive_bright.png", true);
    ASSERT_NE(baseColor, nullptr);
    ASSERT_NE(normalBump, nullptr);
    ASSERT_NE(mrSmooth, nullptr);
    ASSERT_NE(orm, nullptr);
    ASSERT_NE(aoDark, nullptr);
    ASSERT_NE(emissive, nullptr);

    auto makeMaterial = [&](const PBRMaterialDesc& desc, float emissiveIntensity = 0.0f)
    {
        auto mat = std::make_unique<PBRMaterial>();
        PBRMaterialParams params{};
        params.BaseColor = Vector4::One();
        params.Metallic = 0.0f;
        params.Roughness = 0.5f;
        params.AmbientOcclusion = 1.0f;
        params.EmissiveIntensity = emissiveIntensity;
        params.EmissiveColor = emissiveIntensity > 0.0f ? Vector4::One() : Vector4::Zero();
        EXPECT_TRUE(mat->Initialize(*harness.Device,
            harness.EngineRenderer.GetShaderCompiler(), AETHER_PBR_SHADER_PATH,
            desc, params));
        return mat;
    };

    // 1. BaseColor only
    PBRMaterialDesc d1{}; d1.BaseColorTexture = baseColor;
    auto m1 = makeMaterial(d1);
    // 2. BaseColor + Normal
    PBRMaterialDesc d2 = d1; d2.NormalTexture = normalBump;
    auto m2 = makeMaterial(d2);
    // 3. BaseColor + Metallic-Roughness
    PBRMaterialDesc d3 = d1; d3.MetallicRoughnessTexture = mrSmooth;
    auto m3 = makeMaterial(d3);
    // 4. BaseColor + Normal + Metallic-Roughness
    PBRMaterialDesc d4 = d2; d4.MetallicRoughnessTexture = mrSmooth;
    auto m4 = makeMaterial(d4);
    // 5. Full ORM (R=AO, G=Roughness, B=Metallic) + BaseColor + Normal + Emissive
    PBRMaterialDesc d5 = d4;
    d5.MetallicRoughnessTexture = orm;
    d5.OcclusionTexture = orm;
    d5.CombinedORM = true;
    d5.EmissiveTexture = emissive;
    auto m5 = makeMaterial(d5, 1.0f);
    // 6. Emissive only (over neutral baseColor)
    PBRMaterialDesc d6 = d1; d6.EmissiveTexture = emissive;
    auto m6 = makeMaterial(d6, 1.0f);

    const PixelImage i1 = harness.Render(*m1, true);
    const PixelImage i2 = harness.Render(*m2, true);
    const PixelImage i3 = harness.Render(*m3, true);
    const PixelImage i4 = harness.Render(*m4, true);
    const PixelImage i5 = harness.Render(*m5, true);
    const PixelImage i6 = harness.Render(*m6, true);

    EXPECT_GT(PixelDiffCount(i1, i2), 250u) << "Normal map must alter lighting";
    EXPECT_GT(PixelDiffCount(i1, i3), 100u) << "Metallic-Roughness map must alter shading";
    EXPECT_GT(PixelDiffCount(i2, i4), 100u) << "MR map must alter normal-mapped shading";
    EXPECT_GT(PixelDiffCount(i4, i5), 100u) << "ORM + emissive must alter shading";
    EXPECT_GT(PixelDiffCount(i1, i6), 100u) << "Emissive map must alter HDR radiance";
    EXPECT_GT(MaxChannel(i1), 20u);

    m1->Shutdown(); m2->Shutdown(); m3->Shutdown();
    m4->Shutdown(); m5->Shutdown(); m6->Shutdown();
    harness.Shutdown();
}

// 2) Normal map changes surface lighting via tangent-space conversion.
TEST(PBRTextureChainRender, NormalMapChangesSurfaceLighting)
{
    PBRTextureHarness harness;
    ASSERT_TRUE(harness.Initialize());
    const Texture2D* base = harness.LoadTexture("base_color.png", true);
    const Texture2D* flat = harness.LoadTexture("normal_flat.png", false);
    const Texture2D* bump = harness.LoadTexture("normal_bump.png", false);
    ASSERT_NE(base, nullptr);
    ASSERT_NE(flat, nullptr);
    ASSERT_NE(bump, nullptr);

    PBRMaterialParams params{};
    params.Roughness = 0.45f;
    PBRMaterialDesc flatDesc{}; flatDesc.BaseColorTexture = base; flatDesc.NormalTexture = flat;
    PBRMaterialDesc bumpDesc{}; bumpDesc.BaseColorTexture = base; bumpDesc.NormalTexture = bump;
    PBRMaterial mFlat, mBump;
    ASSERT_TRUE(mFlat.Initialize(*harness.Device, harness.EngineRenderer.GetShaderCompiler(),
        AETHER_PBR_SHADER_PATH, flatDesc, params));
    ASSERT_TRUE(mBump.Initialize(*harness.Device, harness.EngineRenderer.GetShaderCompiler(),
        AETHER_PBR_SHADER_PATH, bumpDesc, params));

    const PixelImage a = harness.Render(mFlat, true);
    const PixelImage b = harness.Render(mBump, true);
    EXPECT_GT(PixelDiffCount(a, b), 250u);
    EXPECT_GT(MeanAbsDiff(a, b), 3.0);

    mFlat.Shutdown(); mBump.Shutdown();
    harness.Shutdown();
}

// 3) Roughness map channel G changes specular highlight width / peak.
TEST(PBRTextureChainRender, RoughnessMapGChannelChangesSpecularHighlight)
{
    PBRTextureHarness harness;
    ASSERT_TRUE(harness.Initialize());
    const Texture2D* base = harness.LoadTexture("base_color.png", true);
    const Texture2D* smooth = harness.LoadTexture("mr_smooth.png", false);
    const Texture2D* rough = harness.LoadTexture("mr_rough.png", false);
    ASSERT_NE(base, nullptr);
    ASSERT_NE(smooth, nullptr);
    ASSERT_NE(rough, nullptr);

    PBRMaterialParams params{};
    params.BaseColor = { 0.9f, 0.9f, 0.9f, 1.0f };
    params.Roughness = 1.0f; // multiplied by MR.G
    PBRMaterialDesc dSmooth{}; dSmooth.BaseColorTexture = base;
    dSmooth.MetallicRoughnessTexture = smooth;
    PBRMaterialDesc dRough = dSmooth; dRough.MetallicRoughnessTexture = rough;
    PBRMaterial mSmooth, mRough;
    ASSERT_TRUE(mSmooth.Initialize(*harness.Device, harness.EngineRenderer.GetShaderCompiler(),
        AETHER_PBR_SHADER_PATH, dSmooth, params));
    ASSERT_TRUE(mRough.Initialize(*harness.Device, harness.EngineRenderer.GetShaderCompiler(),
        AETHER_PBR_SHADER_PATH, dRough, params));

    const PixelImage a = harness.Render(mSmooth, true);
    const PixelImage b = harness.Render(mRough, true);
    EXPECT_GT(MaxChannel(a), MaxChannel(b) + 40u)
        << "Low MR.G roughness must produce a stronger specular peak";
    EXPECT_GT(PixelDiffCount(a, b), 80u);

    mSmooth.Shutdown(); mRough.Shutdown();
    harness.Shutdown();
}

// 4) Metallic map channel B switches diffuse/reflection properties.
TEST(PBRTextureChainRender, MetallicMapBChannelChangesReflection)
{
    PBRTextureHarness harness;
    ASSERT_TRUE(harness.Initialize());
    const Texture2D* base = harness.LoadTexture("base_color.png", true);
    const Texture2D* dielectric = harness.LoadTexture("mr_smooth.png", false);
    const Texture2D* metal = harness.LoadTexture("mr_metal.png", false);
    ASSERT_NE(base, nullptr);
    ASSERT_NE(dielectric, nullptr);
    ASSERT_NE(metal, nullptr);

    PBRMaterialParams params{};
    params.BaseColor = { 0.85f, 0.25f, 0.20f, 1.0f };
    params.Metallic = 1.0f; // multiplied by MR.B
    params.Roughness = 1.0f;
    PBRMaterialDesc dDielectric{}; dDielectric.MetallicRoughnessTexture = dielectric;
    PBRMaterialDesc dMetal = dDielectric; dMetal.MetallicRoughnessTexture = metal;
    PBRMaterial mDielectric, mMetal;
    ASSERT_TRUE(mDielectric.Initialize(*harness.Device, harness.EngineRenderer.GetShaderCompiler(),
        AETHER_PBR_SHADER_PATH, dDielectric, params));
    ASSERT_TRUE(mMetal.Initialize(*harness.Device, harness.EngineRenderer.GetShaderCompiler(),
        AETHER_PBR_SHADER_PATH, dMetal, params));

    const Vector4 ambientOnly{ 0.0f, 0.0f, 0.0f, 0.0f };
    const PixelImage a = harness.Render(mDielectric, true, ambientOnly, kAmbient);
    const PixelImage b = harness.Render(mMetal, true, ambientOnly, kAmbient);
    EXPECT_GT(MeanChannel(a, 0), MeanChannel(b, 0) + 20u)
        << "Dielectric receives diffuse ambient; metal does not";

    const PixelImage litMetal = harness.Render(mMetal, true, kLightColor, Vector4::Zero());
    EXPECT_GT(PixelDiffCount(litMetal, b), 100u)
        << "Metallic surface must respond to direct specular reflection";

    mDielectric.Shutdown(); mMetal.Shutdown();
    harness.Shutdown();
}

// 5) AO map R channel affects ambient and combines multiplicatively with SSAO.
TEST(PBRTextureChainRender, AOMapAffectsAmbientAndCombinesWithSSAO)
{
    PBRTextureHarness harness;
    ASSERT_TRUE(harness.Initialize());
    const Texture2D* base = harness.LoadTexture("base_color.png", true);
    const Texture2D* aoFull = harness.LoadTexture("ao_full.png", false);
    const Texture2D* aoDark = harness.LoadTexture("ao_dark.png", false);
    ASSERT_NE(base, nullptr);
    ASSERT_NE(aoFull, nullptr);
    ASSERT_NE(aoDark, nullptr);

    PBRMaterialParams params{};
    params.Roughness = 0.8f;
    PBRMaterialDesc dFull{}; dFull.BaseColorTexture = base; dFull.OcclusionTexture = aoFull;
    PBRMaterialDesc dDark = dFull; dDark.OcclusionTexture = aoDark;
    PBRMaterial mFull, mDark;
    ASSERT_TRUE(mFull.Initialize(*harness.Device, harness.EngineRenderer.GetShaderCompiler(),
        AETHER_PBR_SHADER_PATH, dFull, params));
    ASSERT_TRUE(mDark.Initialize(*harness.Device, harness.EngineRenderer.GetShaderCompiler(),
        AETHER_PBR_SHADER_PATH, dDark, params));

    const Vector4 ambientOnly{ 0.0f, 0.0f, 0.0f, 0.0f };
    const PixelImage a = harness.Render(mFull, true, ambientOnly, kAmbient);
    const PixelImage b = harness.Render(mDark, true, ambientOnly, kAmbient);
    EXPECT_GT(MeanChannelOnGeometry(a, a, 0), MeanChannelOnGeometry(b, a, 0) + 20u)
        << "Dark AO map must reduce ambient illumination";

    // Enable SSAO in the deferred config: material AO must still be applied and
    // multiply (not overwrite) with screen-space occlusion.
    Stage7Config ssaoConfig = harness.MakeConfig(true);
    ssaoConfig.SSAOEnabled = true;
    harness.EngineRenderer.SetStage7Config(ssaoConfig);
    RenderItem item{};
    item.Mesh = &harness.EngineRenderer.GetSphereMesh();
    item.PBR = &mDark;
    harness.EngineRenderer.RenderFrameToTarget(
        harness.Probe->Target(), harness.ViewCamera, { item },
        kClearColor, kLightDirection, ambientOnly, kAmbient);
    const PixelImage withSSAO = harness.Probe->ReadPixels(harness.Context.GetFrameCount());
    EXPECT_LE(MeanChannelOnGeometry(withSSAO, b, 0), MeanChannelOnGeometry(b, b, 0) + 2u)
        << "SSAO must combine with material AO without brightening the result";

    mFull.Shutdown(); mDark.Shutdown();
    harness.Shutdown();
}

// 6) Emissive participates in HDR before tone mapping (no premature saturate).
TEST(PBRTextureChainRender, EmissiveMapParticipatesInHDRBeforeToneMapping)
{
    PBRTextureHarness harness;
    ASSERT_TRUE(harness.Initialize());
    const Texture2D* base = harness.LoadTexture("base_color.png", true);
    const Texture2D* black = harness.LoadTexture("emissive_black.png", true);
    const Texture2D* bright = harness.LoadTexture("emissive_bright.png", true);
    ASSERT_NE(base, nullptr);
    ASSERT_NE(black, nullptr);
    ASSERT_NE(bright, nullptr);

    PBRMaterialParams params{};
    params.EmissiveColor = Vector4::One();
    PBRMaterialDesc desc{}; desc.BaseColorTexture = base; desc.EmissiveTexture = bright;
    PBRMaterial mBright;
    ASSERT_TRUE(mBright.Initialize(*harness.Device, harness.EngineRenderer.GetShaderCompiler(),
        AETHER_PBR_SHADER_PATH, desc, params));

    PBRMaterialDesc blackDesc = desc; blackDesc.EmissiveTexture = black;
    PBRMaterial mBlack;
    ASSERT_TRUE(mBlack.Initialize(*harness.Device, harness.EngineRenderer.GetShaderCompiler(),
        AETHER_PBR_SHADER_PATH, blackDesc, params));

    const Vector4 noLight{ 0.0f, 0.0f, 0.0f, 0.0f };
    params.EmissiveIntensity = 0.0f;
    mBlack.SetParameters(params);
    const PixelImage off = harness.Render(mBlack, true, noLight, noLight);

    params.EmissiveIntensity = 2.0f;
    mBright.SetParameters(params);
    const PixelImage hdr2 = harness.Render(mBright, true, noLight, noLight);

    params.EmissiveIntensity = 6.0f;
    mBright.SetParameters(params);
    const PixelImage hdr6 = harness.Render(mBright, true, noLight, noLight);

    EXPECT_GT(MeanChannelOnGeometry(hdr2, hdr2, 0),
              MeanChannelOnGeometry(off, hdr2, 0) + 40u);
    // If PSMain saturated to 1.0 before ACES tone mapping, 2.0 and 6.0 would be identical.
    EXPECT_GT(MeanChannelOnGeometry(hdr6, hdr2, 0),
              MeanChannelOnGeometry(hdr2, hdr2, 0) + 10u)
        << "Emissive HDR values above 1.0 must survive until ACES tone mapping";

    mBright.Shutdown(); mBlack.Shutdown();
    harness.Shutdown();
}

// 7) Forward and deferred renderers agree on every PBR map combination.
TEST(PBRTextureChainRender, ForwardAndDeferredAgreeWithinTolerance)
{
    PBRTextureHarness harness;
    ASSERT_TRUE(harness.Initialize());
    const Texture2D* base = harness.LoadTexture("base_color.png", true);
    const Texture2D* bump = harness.LoadTexture("normal_bump.png", false);
    const Texture2D* mr = harness.LoadTexture("mr_smooth.png", false);
    const Texture2D* orm = harness.LoadTexture("orm_full.png", false);
    const Texture2D* ao = harness.LoadTexture("ao_dark.png", false);
    const Texture2D* emissive = harness.LoadTexture("emissive_bright.png", true);
    ASSERT_NE(base, nullptr);
    ASSERT_NE(bump, nullptr);
    ASSERT_NE(mr, nullptr);
    ASSERT_NE(orm, nullptr);
    ASSERT_NE(ao, nullptr);
    ASSERT_NE(emissive, nullptr);

    struct Case { const char* Name; PBRMaterialDesc Desc; float Emissive; };
    PBRMaterialDesc d1{}; d1.BaseColorTexture = base;
    PBRMaterialDesc d2 = d1; d2.NormalTexture = bump;
    PBRMaterialDesc d3 = d1; d3.MetallicRoughnessTexture = mr;
    PBRMaterialDesc d4 = d2; d4.MetallicRoughnessTexture = mr;
    PBRMaterialDesc d5 = d4;
    d5.MetallicRoughnessTexture = orm;
    d5.OcclusionTexture = orm;
    d5.CombinedORM = true;
    d5.EmissiveTexture = emissive;
    PBRMaterialDesc d6 = d1; d6.OcclusionTexture = ao;

    const std::vector<Case> cases = {
        { "BaseColor", d1, 0.0f },
        { "BaseColor+Normal", d2, 0.0f },
        { "BaseColor+MR", d3, 0.0f },
        { "BaseColor+Normal+MR", d4, 0.0f },
        { "FullORM+Emissive", d5, 1.5f },
        { "BaseColor+AO", d6, 0.0f }
    };

    for (const Case& testCase : cases)
    {
        PBRMaterialParams params{};
        params.Metallic = 1.0f;
        params.Roughness = 1.0f;
        params.EmissiveIntensity = testCase.Emissive;
        params.EmissiveColor = testCase.Emissive > 0.0f ? Vector4::One() : Vector4::Zero();
        PBRMaterial material;
        ASSERT_TRUE(material.Initialize(*harness.Device,
            harness.EngineRenderer.GetShaderCompiler(), AETHER_PBR_SHADER_PATH,
            testCase.Desc, params)) << testCase.Name;
        const PixelImage forward = harness.Render(material, false);
        const PixelImage deferred = harness.Render(material, true);
        EXPECT_LT(MeanAbsDiff(forward, deferred), 6.0)
            << "Forward/Deferred mismatch in case: " << testCase.Name;
        material.Shutdown();
    }
    harness.Shutdown();
}

// 8) Assimp glTF compatibility: all five maps, texture transform, alpha, ORM.
TEST(PBRTextureChainImport, GLTFImporterPreservesAllMapsAndMaterialFlags)
{
    const auto root = FindRepoRoot();
    ASSERT_FALSE(root.empty());
    const auto t = root / "Tests/TestAssets/PBR";
    const std::string base = EscapeJsonPath(t / "base_color.png");
    const std::string normal = EscapeJsonPath(t / "normal_bump.png");
    const std::string mr = EscapeJsonPath(t / "orm_full.png");
    const std::string emissive = EscapeJsonPath(t / "emissive_bright.png");

    const std::string gltf = R"json({
      "asset": { "version": "2.0" },
      "scene": 0,
      "scenes": [ { "nodes": [ 0 ] } ],
      "nodes": [ { "mesh": 0 } ],
      "buffers": [ {
        "uri": "data:application/octet-stream;base64,AAAAAAAAAAAAAAAAAACAPwAAAAAAAAAAAAAAAAAAgD8AAAAA",
        "byteLength": 36
      } ],
      "bufferViews": [ { "buffer": 0, "byteOffset": 0, "byteLength": 36, "target": 34962 } ],
      "accessors": [ {
        "bufferView": 0, "componentType": 5126, "count": 3, "type": "VEC3",
        "min": [ 0, 0, 0 ], "max": [ 1, 1, 0 ]
      } ],
      "meshes": [ { "primitives": [ { "attributes": { "POSITION": 0 }, "material": 0 } ] } ],
      "extensionsUsed": [ "KHR_texture_transform" ],
      "images": [
        { "uri": ")json" + base + R"json(" },
        { "uri": ")json" + normal + R"json(" },
        { "uri": ")json" + mr + R"json(" },
        { "uri": ")json" + emissive + R"json(" }
      ],
      "samplers": [ { "magFilter": 9729, "minFilter": 9987,
                      "wrapS": 10497, "wrapT": 10497 } ],
      "textures": [
        { "source": 0, "sampler": 0 },
        { "source": 1, "sampler": 0 },
        { "source": 2, "sampler": 0 },
        { "source": 3, "sampler": 0 }
      ],
      "materials": [
        {
          "name": "FullPBR",
          "pbrMetallicRoughness": {
            "baseColorFactor": [ 0.8, 0.7, 0.6, 1.0 ],
            "metallicFactor": 0.9,
            "roughnessFactor": 0.8,
            "baseColorTexture": {
              "index": 0,
              "extensions": { "KHR_texture_transform": {
                "offset": [ 0.25, 0.5 ], "rotation": 0.785398, "scale": [ 2.0, 2.0 ]
              } }
            },
            "metallicRoughnessTexture": { "index": 2 }
          },
          "normalTexture": { "index": 1, "scale": 0.8 },
          "occlusionTexture": { "index": 2, "strength": 0.6 },
          "emissiveTexture": { "index": 3 },
          "emissiveFactor": [ 1.0, 0.5, 0.25 ],
          "alphaMode": "MASK",
          "alphaCutoff": 0.42,
          "doubleSided": true
        }
      ]
    })json";

    auto imported = GLTFImporter::ImportFromMemory(gltf, ".gltf");
    ASSERT_NE(imported, nullptr);
    // Assimp appends one default material after the glTF materials.
    ASSERT_GE(imported->Materials.size(), 1u);
    const auto& mat = imported->Materials[0];
    EXPECT_EQ(mat.Name, "FullPBR");
    EXPECT_FALSE(mat.BaseColorTexturePath.empty());
    EXPECT_FALSE(mat.NormalTexturePath.empty());
    EXPECT_FALSE(mat.MetallicRoughnessTexturePath.empty());
    EXPECT_FALSE(mat.OcclusionTexturePath.empty());
    EXPECT_FALSE(mat.EmissiveTexturePath.empty());
    EXPECT_TRUE(mat.CombinedORM);
    EXPECT_EQ(mat.AlphaMode, MaterialAlphaMode::Mask);
    EXPECT_NEAR(mat.AlphaCutoff, 0.42f, 1e-4f);
    EXPECT_TRUE(mat.DoubleSided);
    EXPECT_TRUE(mat.HasUVTransform);
    EXPECT_NEAR(mat.UVTransform.Z, 2.0f, 1e-4f);
    EXPECT_NEAR(mat.EmissiveFactor.X, 1.0f, 1e-4f);
    EXPECT_NEAR(mat.NormalScale, 0.8f, 1e-4f);

    auto material = MaterialResource::FromImported(mat, {});
    EXPECT_TRUE(material.BaseColorTexture.IsValid());
    EXPECT_TRUE(material.NormalTexture.IsValid());
    EXPECT_TRUE(material.MetallicRoughnessTexture.IsValid());
    EXPECT_TRUE(material.OcclusionTexture.IsValid());
    EXPECT_TRUE(material.EmissiveTexture.IsValid());
    EXPECT_TRUE(material.CombinedORM);
}

// 9) SunLight castShadow=true resolves the cascadeShadows=true scene conflict.
TEST(PBRTextureChainShadow, ManorEstateSunLightMatchesCascadeShadowConfig)
{
    const auto root = FindRepoRoot();
    ASSERT_FALSE(root.empty());

    std::string error;
    std::ifstream projectFile(root / "GameProject.json", std::ios::binary);
    ASSERT_TRUE(projectFile.is_open());
    const std::string projectText{ std::istreambuf_iterator<char>(projectFile),
                                   std::istreambuf_iterator<char>() };
    Json projectJson;
    ASSERT_TRUE(Json::Parse(projectText, projectJson, error)) << error;
    const Json* render = projectJson.Find("render");
    ASSERT_NE(render, nullptr);
    const Json* cascade = render->Find("cascadeShadows");
    ASSERT_NE(cascade, nullptr);
    EXPECT_TRUE(cascade->AsBool());

    PBRTextureHarness harness;
    ASSERT_TRUE(harness.Initialize());

    World world;
    AssetManager assets;
    assets.SetRootDirectory(root / "Content");
    ASSERT_TRUE(SceneSerializer::LoadFromFile(
        world, &assets, root / "Content/Scenes/ManorEstate.scene.json", error)) << error;

    Scene::EntityId sun = Scene::EntityId::Invalid();
    world.ForEachComponent<LightComponent>(
        [&](Scene::EntityId id, const LightComponent& light)
    {
        if (light.LightType == LightComponent::Type::Directional) sun = id;
    });
    ASSERT_TRUE(world.IsAlive(sun));
    const auto* light = world.GetComponent<LightComponent>(sun);
    ASSERT_NE(light, nullptr);
    EXPECT_TRUE(light->CastShadow) << "SunLight must cast shadows when cascadeShadows=true";

    SceneRenderer sceneRenderer;
    ASSERT_TRUE(sceneRenderer.Initialize(*harness.Device, *harness.Context.GetQueue(),
        *harness.UploadFence, harness.EngineRenderer, assets, RHIFormat::R8G8B8A8_UNORM));
    SceneFrameData frame;
    ASSERT_TRUE(sceneRenderer.BuildFrame(world, frame));
    EXPECT_TRUE(frame.PrimaryDirectionalCastsShadow);
    EXPECT_FALSE(frame.Items.empty());
    EXPECT_TRUE(frame.Items.front().CastShadow);
    sceneRenderer.Shutdown();
    harness.Shutdown();
}

} // namespace
