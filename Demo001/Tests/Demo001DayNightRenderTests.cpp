#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

#ifndef AETHER_BASIC_SHADER_PATH
#define AETHER_BASIC_SHADER_PATH "Shaders/Basic.hlsl"
#endif
#ifndef AETHER_PBR_SHADER_PATH
#define AETHER_PBR_SHADER_PATH "Shaders/PBR.hlsl"
#endif

#include "Demo001/Source/Game/DayNightController.h"
#include "Gameplay/Time/GameTimeSystem.h"
#include "Platform/Windows/Win32Window.h"
#include "Renderer/Material/PBRMaterial.h"
#include "Renderer/Renderer.h"
#include "RHI/RHICommandQueue.h"
#include "RHI/RHIContext.h"
#include "RHI/RHIDevice.h"
#include "RHI/RHIFence.h"
#include "Scene/Component/LightComponent.h"
#include "Scene/Component/TransformComponent.h"
#include "Scene/World.h"
#include "Tests/IntegrationTests/AtmosphereGoldenScene.h"
#include "Tests/IntegrationTests/RenderProbe.h"

namespace
{

using namespace Aether;
namespace AR = Aether::Renderer;

using Aether::Demo001::DayNightController;
using Aether::Gameplay::GameTimeSystem;
using Aether::Scene::GameTimeComponent;
using Aether::Scene::LightComponent;
using Aether::Scene::TransformComponent;
using Aether::Scene::World;
using Aether::Test::AtmosphereGoldenScene;
using Aether::Test::Pixel;
using Aether::Test::PixelImage;
using Aether::Test::RenderProbe;

Aether::Scene::EntityId AddSunLight(World& world)
{
    const auto sun = world.CreateEntity("SunLight");
    world.AddComponent<TransformComponent>(sun.GetId());
    auto& light = world.AddComponent<LightComponent>(sun.GetId());
    light.LightType = LightComponent::Type::Directional;
    light.Color = AtmosphereGoldenScene::LightColor().XYZ();
    light.Intensity = 1.0f;
    light.CastShadow = true;
    return sun.GetId();
}

GameTimeComponent MakeTime(int hour, int minute = 0, int second = 0)
{
    GameTimeComponent time;
    time.Year = 2026;
    time.Month = 12;
    time.Day = 29;
    time.Hour = hour;
    time.Minute = minute;
    time.Second = second;
    return time;
}

void ExpectSunLightMatches(const World& world, Aether::Scene::EntityId sun,
                           const Math::Vector4& sunDirection)
{
    const auto* light = world.GetComponent<LightComponent>(sun);
    const auto* transform = world.GetComponent<TransformComponent>(sun);
    ASSERT_NE(light, nullptr);
    ASSERT_NE(transform, nullptr);
    const Math::Vector3 direction = light->GetDirection(transform->WorldMatrix);
    EXPECT_NEAR(direction.X, -sunDirection.X, 1.0e-5f);
    EXPECT_NEAR(direction.Y, -sunDirection.Y, 1.0e-5f);
    EXPECT_NEAR(direction.Z, -sunDirection.Z, 1.0e-5f);
}

float MeanAbsoluteDifference(const std::vector<uint8_t>& a,
                             const std::vector<uint8_t>& b)
{
    if (a.size() != b.size() || a.empty()) return 0.0f;
    double sum = 0.0;
    for (std::size_t i = 0; i < a.size(); i += 4)
    {
        sum += std::fabs(static_cast<int>(a[i + 0]) - static_cast<int>(b[i + 0]));
        sum += std::fabs(static_cast<int>(a[i + 1]) - static_cast<int>(b[i + 1]));
        sum += std::fabs(static_cast<int>(a[i + 2]) - static_cast<int>(b[i + 2]));
    }
    return static_cast<float>(sum / (static_cast<double>(a.size() / 4) * 3.0));
}

// Self-contained GPU harness mirroring AtmosphereGoldenScene's setup: real
// D3D12 device, RHIContext, Renderer, PBR material and RenderProbe readback.
class DayNightGpuHarness
{
public:
    static constexpr uint32_t kWidth = AtmosphereGoldenScene::kWidth;
    static constexpr uint32_t kHeight = AtmosphereGoldenScene::kHeight;

    bool Initialize()
    {
        if (!m_window.Initialize(L"Demo001 DayNight Render Test",
                static_cast<int>(kWidth), static_cast<int>(kHeight)))
        {
            return false;
        }
        m_window.Show();
        m_device = RHI::RHICreateDevice(RHI::RHIBackend::D3D12);
        if (!m_device ||
            !m_context.Initialize(*m_device, m_window.GetHandle(), kWidth, kHeight))
        {
            return false;
        }
        if (!m_renderer.Initialize(*m_device, m_context, AETHER_BASIC_SHADER_PATH))
        {
            return false;
        }
        m_uploadFence = m_device->CreateFence();
        if (!m_uploadFence) return false;
        m_controller.BindRHI(*m_device, *m_context.GetQueue(), *m_uploadFence);
        // Preserve all GoldenConfig cinematic flags; Apply drives the 7
        // day/night fields so 10:00 reproduces the 10:00 AM golden baseline.
        m_renderer.SetStage7Config(AtmosphereGoldenScene::GoldenConfig());

        AR::PBRMaterialDesc desc{};
        desc.ColorTargetFormat = RHI::RHIFormat::R8G8B8A8_UNORM;
        desc.DepthStencilFormat = RHI::RHIFormat::D32_FLOAT;
        AR::PBRMaterialParams params;
        params.BaseColor = { 0.55f, 0.52f, 0.46f, 1.0f };
        params.Metallic = 0.0f;
        params.Roughness = 0.75f;
        if (!m_material.Initialize(*m_device, m_renderer.GetShaderCompiler(),
                AETHER_PBR_SHADER_PATH, desc, params))
        {
            return false;
        }

        m_sun = AddSunLight(m_world);

        Math::Matrix4x4 floorModel = Math::Matrix4x4::Translation(0.0f, 0.0f, -2.0f) *
                                     Math::Matrix4x4::Scaling(30.0f, 30.0f, 1.0f);
        AR::RenderItem floor;
        floor.Mesh = &m_renderer.GetPlaneMesh();
        floor.PBR = &m_material;
        floor.Model = floorModel;
        floor.NormalMatrix = floorModel.NormalMatrix();
        m_items.push_back(floor);

        AR::RenderItem sphere;
        sphere.Mesh = &m_renderer.GetSphereMesh();
        sphere.PBR = &m_material;
        sphere.Model = Math::Matrix4x4::Translation(1.0f, 1.0f, -3.5f);
        sphere.NormalMatrix = sphere.Model.NormalMatrix();
        m_items.push_back(sphere);

        AR::RenderItem cube;
        cube.Mesh = &m_renderer.GetCubeMesh();
        cube.PBR = &m_material;
        cube.Model = Math::Matrix4x4::Translation(-1.5f, -0.8f, -3.5f);
        cube.NormalMatrix = cube.Model.NormalMatrix();
        m_items.push_back(cube);

        m_camera.Position = { -4.0f, 3.0f, 3.0f };
        m_camera.LookAt({ 2.7f, 4.0f, -3.8f });
        m_camera.FovY = Math::DegreesToRadians(80.0f);
        m_camera.SetAspect(static_cast<float>(kWidth) / static_cast<float>(kHeight));

        m_probe = std::make_unique<RenderProbe>(
            *m_device, *m_context.GetQueue(), kWidth, kHeight,
            AtmosphereGoldenScene::ClearColor());
        return m_probe && m_probe->IsValid();
    }

    bool RenderTime(const GameTimeComponent& time, std::vector<uint8_t>& rgbaOut)
    {
        m_controller.Apply(m_world, time, m_renderer);
        const auto* light = m_world.GetComponent<LightComponent>(m_sun);
        const auto* transform = m_world.GetComponent<TransformComponent>(m_sun);
        if (!light || !transform) return false;
        const Math::Vector4 lightDirection{
            light->GetDirection(transform->WorldMatrix), 0.0f };
        const Math::Vector4 lightColor{
            light->Color.X * light->Intensity,
            light->Color.Y * light->Intensity,
            light->Color.Z * light->Intensity, 0.0f };

        std::optional<PixelImage> last;
        for (uint32_t frame = 0; frame < AtmosphereGoldenScene::kWarmupFrames; ++frame)
        {
            m_renderer.RenderFrameToTarget(
                m_probe->Target(), m_camera, m_items,
                m_controller.GetLastClearColor(),
                lightDirection, lightColor, m_controller.GetLastAmbientLight());
            last = m_probe->ReadPixels(m_context.GetFrameCount());
        }
        if (!last || last->Width() != kWidth || last->Height() != kHeight) return false;
        rgbaOut.resize(static_cast<std::size_t>(kWidth) * kHeight * 4u);
        for (uint32_t y = 0; y < kHeight; ++y)
        {
            for (uint32_t x = 0; x < kWidth; ++x)
            {
                const Pixel pixel = last->At(x, y);
                uint8_t* dst = rgbaOut.data() +
                    (static_cast<std::size_t>(y) * kWidth + x) * 4u;
                dst[0] = pixel.R; dst[1] = pixel.G; dst[2] = pixel.B; dst[3] = pixel.A;
            }
        }
        return true;
    }

    uint32_t GetDebugErrorCount() const { return m_context.GetDebugErrorCount(); }
    uint32_t GetSkyRebuildCount() const { return m_controller.GetSkyRebuildCount(); }
    const AR::EnvironmentMap* GetEnvironmentMap() const
    {
        return m_controller.GetEnvironmentMap();
    }
    AR::Renderer& GetRenderer() { return m_renderer; }

    void Shutdown()
    {
        m_probe.reset();
        m_items.clear();
        // The Renderer holds a raw pointer to the controller's sky map; clear
        // it before destroying the controller.
        m_renderer.SetEnvironmentMap(nullptr);
        m_material.Shutdown();
        m_renderer.Shutdown();
        m_context.Shutdown();
        m_uploadFence.reset();
        m_device.reset();
        m_window.Shutdown();
    }

private:
    Win32Window m_window;
    std::unique_ptr<RHI::RHIDevice> m_device;
    RHI::RHIContext m_context;
    std::unique_ptr<RHI::RHIFence> m_uploadFence;
    AR::Renderer m_renderer;
    AR::PBRMaterial m_material;
    std::unique_ptr<RenderProbe> m_probe;
    DayNightController m_controller;
    World m_world;
    Aether::Scene::EntityId m_sun = Aether::Scene::EntityId::Invalid();
    std::vector<AR::RenderItem> m_items;
    AR::Camera m_camera;
};

} // namespace

// CPU-side contract/compatibility verification: even without a D3D12 device,
// the uninitialized Renderer's public setters store Stage7Config safely.
TEST(Demo001DayNightRenderTests, Golden10AMConfigAndLightMatchReference)
{
    World world;
    const auto sun = AddSunLight(world);
    AR::Renderer renderer; // no GPU initialization required for config setters
    DayNightController controller;
    const GameTimeComponent time = MakeTime(10, 0, 0);

    controller.Apply(world, time, renderer);

    const auto golden = AtmosphereGoldenScene::GoldenConfig();
    const auto& config = renderer.GetStage7Config();
    EXPECT_NEAR(config.Exposure, golden.Exposure, 1.0e-5f);
    EXPECT_NEAR(config.SkyIntensity, golden.SkyIntensity, 1.0e-5f);
    EXPECT_NEAR(config.FogDensity, golden.FogDensity, 1.0e-5f);
    EXPECT_NEAR(config.HighlightWarmth, golden.HighlightWarmth, 1.0e-5f);
    EXPECT_NEAR(config.ShadowCoolness, golden.ShadowCoolness, 1.0e-5f);
    EXPECT_EQ(config.AtmosphereEnabled, golden.AtmosphereEnabled);
    EXPECT_EQ(config.VolumetricFogEnabled, golden.VolumetricFogEnabled);

    const auto sunDirection = GameTimeSystem::SunDirectionFromHour(10, 0, 0);
    EXPECT_NEAR(sunDirection.X, AtmosphereGoldenScene::SunDirection().X, 1.0e-6f);
    EXPECT_NEAR(sunDirection.Y, AtmosphereGoldenScene::SunDirection().Y, 1.0e-6f);
    EXPECT_NEAR(sunDirection.Z, AtmosphereGoldenScene::SunDirection().Z, 1.0e-6f);
    ExpectSunLightMatches(world, sun, sunDirection);

    const auto* light = world.GetComponent<LightComponent>(sun);
    ASSERT_NE(light, nullptr);
    EXPECT_NEAR(light->Color.X * light->Intensity,
                AtmosphereGoldenScene::LightColor().X, 1.0e-5f);
    EXPECT_NEAR(light->Color.Y * light->Intensity,
                AtmosphereGoldenScene::LightColor().Y, 1.0e-5f);
    EXPECT_NEAR(light->Color.Z * light->Intensity,
                AtmosphereGoldenScene::LightColor().Z, 1.0e-5f);
}

TEST(Demo001DayNightRenderTests, ThreeTimeBucketsDriveDistinctSunAndStageParameters)
{
    World world;
    const auto sun = AddSunLight(world);
    AR::Renderer renderer;
    DayNightController controller;

    struct Bucket
    {
        int Hour;
        Math::Vector4 Sun;
        Math::Vector4 SunColor;
        AR::Stage7Config Config;
        Math::Vector4 Ambient;
    };
    std::vector<Bucket> buckets;
    for (int hour : { 10, 18, 0 })
    {
        controller.Apply(world, MakeTime(hour), renderer);
        const auto* light = world.GetComponent<LightComponent>(sun);
        ASSERT_NE(light, nullptr);
        buckets.push_back(Bucket{
            hour,
            controller.GetLastSunDirection(),
            { light->Color.X * light->Intensity,
              light->Color.Y * light->Intensity,
              light->Color.Z * light->Intensity, 0.0f },
            renderer.GetStage7Config(),
            controller.GetLastAmbientLight()
        });
        ExpectSunLightMatches(world, sun, controller.GetLastSunDirection());
    }

    const auto& day = buckets[0];
    const auto& dusk = buckets[1];
    const auto& night = buckets[2];
    EXPECT_GT(day.Config.Exposure, night.Config.Exposure);
    EXPECT_GT(day.Config.SkyIntensity, dusk.Config.SkyIntensity);
    EXPECT_GT(dusk.Config.SkyIntensity, night.Config.SkyIntensity);
    EXPECT_TRUE(day.Config.AtmosphereEnabled);
    EXPECT_TRUE(dusk.Config.AtmosphereEnabled);
    EXPECT_FALSE(night.Config.AtmosphereEnabled);
    EXPECT_FALSE(night.Config.VolumetricFogEnabled);
    EXPECT_GT(dusk.SunColor.X, dusk.SunColor.Z);  // orange-red dusk
    EXPECT_GT(night.SunColor.Z, night.SunColor.X); // dark blue night
    EXPECT_GT(day.Ambient.Y, night.Ambient.Y);
    EXPECT_LT(day.Sun.Y, 1.0f);
    EXPECT_GT(day.Sun.Y, dusk.Sun.Y);
    EXPECT_GT(dusk.Sun.Y, night.Sun.Y);
}

TEST(Demo001DayNightRenderTests, RenderDayNightBucketsWithoutDebugErrorsAndWithPixelDiff)
{
    DayNightGpuHarness harness;
    if (!harness.Initialize())
    {
        GTEST_SKIP() << "D3D12/RHIContext initialization unavailable on this machine; "
                     << "CPU Stage7Config/LightComponent checks still cover the contract.";
    }

    const uint32_t debugErrorsBefore = harness.GetDebugErrorCount();
    std::vector<uint8_t> pixels10;
    std::vector<uint8_t> pixels18;
    std::vector<uint8_t> pixels00;
    ASSERT_TRUE(harness.RenderTime(MakeTime(10, 0, 0), pixels10));
    ASSERT_TRUE(harness.RenderTime(MakeTime(18, 0, 0), pixels18));
    ASSERT_TRUE(harness.RenderTime(MakeTime(0, 0, 0), pixels00));
    EXPECT_EQ(harness.GetDebugErrorCount(), debugErrorsBefore);

    const float diffDayNight = MeanAbsoluteDifference(pixels10, pixels00);
    const float diffDuskNight = MeanAbsoluteDifference(pixels18, pixels00);
    const float diffDayDusk = MeanAbsoluteDifference(pixels10, pixels18);
    EXPECT_GT(diffDayNight, 2.0f) << "10:00 vs 00:00 must differ visibly";
    EXPECT_GT(diffDuskNight, 0.5f) << "18:00 vs 00:00 must differ visibly";
    EXPECT_GT(diffDayDusk, 1.0f) << "10:00 vs 18:00 must differ visibly";

    // 128-face procedural sky is rebuilt only for >=0.25 deg sun changes.
    EXPECT_NE(harness.GetEnvironmentMap(), nullptr);
    const uint32_t rebuildsAfterBuckets = harness.GetSkyRebuildCount();
    EXPECT_GE(rebuildsAfterBuckets, 3u);
    // A 10-second change from the current 10:00 bucket is <0.25 deg and must
    // not rebuild the sky; first re-render 10:00 to return to that bucket.
    std::vector<uint8_t> pixels10Again;
    ASSERT_TRUE(harness.RenderTime(MakeTime(10, 0, 0), pixels10Again));
    const uint32_t rebuildsAt10 = harness.GetSkyRebuildCount();
    ASSERT_TRUE(harness.RenderTime(MakeTime(10, 0, 10), pixels10Again));
    EXPECT_EQ(harness.GetSkyRebuildCount(), rebuildsAt10);
    EXPECT_EQ(harness.GetDebugErrorCount(), debugErrorsBefore);

    harness.Shutdown();
}
