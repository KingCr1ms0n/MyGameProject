#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

#include "Core/Logging/Log.h"
#include "Core/Math/Matrix4x4.h"
#include "Platform/Windows/Win32Window.h"
#include "Renderer/Lighting/Light.h"
#include "Renderer/Material/PBRMaterial.h"
#include "Renderer/Renderer.h"
#include "Renderer/Scene/Camera.h"
#include "Renderer/Shadow/ContactShadow.h"
#include "RenderProbe.h"

namespace
{

using namespace Aether;
using namespace Aether::Math;
using namespace Aether::RHI;
using namespace Aether::Renderer;
using namespace Aether::Test;

constexpr float kPi = 3.14159265358979323846f;
constexpr Vector4 kDirectionalLight{ -0.55f, -0.75f, 0.35f, 0.0f };

struct ContactShadowHarness
{
    Win32Window Window;
    std::unique_ptr<RHIDevice> Device;
    RHIContext Context;
    Aether::Renderer::Renderer Stage5Renderer;

    bool Initialize()
    {
        if (!Window.Initialize(L"AetherEngine Contact Shadow Test", 1280, 720))
        {
            return false;
        }
        Window.Show();
        Device = RHICreateDevice(RHIBackend::D3D12);
        if (!Device || !Context.Initialize(*Device, Window.GetHandle(), 1280, 720))
        {
            return false;
        }
        return Stage5Renderer.Initialize(*Device, Context, AETHER_BASIC_SHADER_PATH);
    }

    void Shutdown()
    {
        Stage5Renderer.Shutdown();
        Context.Shutdown();
        Device.reset();
        Window.Shutdown();
    }
};

Camera MakeContactCamera()
{
    Camera camera;
    camera.Position = { 0.0f, 3.0f, -7.0f };
    camera.LookAt({ 0.0f, 0.5f, 0.0f });
    camera.FovY = kPi / 4.0f;
    camera.NearZ = 0.1f;
    camera.FarZ = 100.0f;
    camera.SetAspect(1.0f);
    return camera;
}

struct ContactScene
{
    PBRMaterial FloorMaterial;
    PBRMaterial CasterMaterial;
    std::vector<RenderItem> Items;

    bool Initialize(ContactShadowHarness& harness)
    {
        PBRMaterialDesc desc{};
        desc.ColorTargetFormat = RHIFormat::R8G8B8A8_UNORM;
        desc.DepthStencilFormat = RHIFormat::D32_FLOAT;

        PBRMaterialParams floorParams;
        floorParams.BaseColor = { 0.80f, 0.80f, 0.80f, 1.0f };
        floorParams.Roughness = 0.90f;
        if (!FloorMaterial.Initialize(
                *harness.Device, harness.Stage5Renderer.GetShaderCompiler(),
                AETHER_PBR_SHADER_PATH, desc, floorParams))
        {
            return false;
        }

        PBRMaterialParams casterParams;
        casterParams.BaseColor = { 0.65f, 0.35f, 0.20f, 1.0f };
        casterParams.Roughness = 0.65f;
        if (!CasterMaterial.Initialize(
                *harness.Device, harness.Stage5Renderer.GetShaderCompiler(),
                AETHER_PBR_SHADER_PATH, desc, casterParams))
        {
            return false;
        }

        RenderItem floor;
        floor.Mesh = &harness.Stage5Renderer.GetPlaneMesh();
        floor.PBR = &FloorMaterial;
        floor.Model = Matrix4x4::Scaling(20.0f, 20.0f, 1.0f) *
                      Matrix4x4::RotationX(kPi * 0.5f);
        floor.NormalMatrix = floor.Model.NormalMatrix();

        RenderItem sphere;
        sphere.Mesh = &harness.Stage5Renderer.GetSphereMesh();
        sphere.PBR = &CasterMaterial;
        sphere.Model = Matrix4x4::Scaling(0.7f, 0.7f, 0.7f) *
                       Matrix4x4::Translation(0.0f, 0.7f, 0.0f);
        sphere.NormalMatrix = sphere.Model.NormalMatrix();

        Items = { floor, sphere };
        return true;
    }

    void Shutdown()
    {
        CasterMaterial.Shutdown();
        FloorMaterial.Shutdown();
    }
};

PixelImage RenderContactFrame(
    ContactShadowHarness& harness, ContactScene& scene, RenderProbe& probe,
    const Camera& camera = MakeContactCamera(),
    const Vector4& lightDirection = kDirectionalLight)
{
    constexpr float clearColor[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
    const Vector4 lightColor{ 1.0f, 1.0f, 1.0f, 0.0f };
    const Vector4 ambientLight{ 0.02f, 0.02f, 0.02f, 0.0f };
    harness.Stage5Renderer.RenderFrameToTarget(
        probe.Target(), camera, scene.Items, clearColor,
        lightDirection, lightColor, ambientLight);
    return probe.ReadPixels(harness.Context.GetFrameCount());
}

std::pair<int32_t, int32_t> ProjectToPixel(
    const Vector3& world, const Camera& camera, uint32_t width, uint32_t height)
{
    const Vector4 clip = Vector4(world, 1.0f) * camera.GetViewProjectionMatrix();
    const float ndcX = clip.X / clip.W;
    const float ndcY = clip.Y / clip.W;
    return {
        static_cast<int32_t>((ndcX * 0.5f + 0.5f) * static_cast<float>(width)),
        static_cast<int32_t>((0.5f - ndcY * 0.5f) * static_cast<float>(height))
    };
}

TEST(ContactShadow, ConfigIsClampedToSafeBounds)
{
    ContactShadowConfig config;
    config.MaxRayDistance = 100.0f;
    config.DepthBias = -1.0f;
    config.Strength = 5.0f;
    config.SampleCount = 64u;

    ContactShadow shadow;
    // SetConfig sanitizes without requiring GPU resources.
    shadow.SetConfig(config);
    EXPECT_FLOAT_EQ(shadow.GetConfig().MaxRayDistance, 4.0f);
    EXPECT_FLOAT_EQ(shadow.GetConfig().DepthBias, 0.001f);
    EXPECT_FLOAT_EQ(shadow.GetConfig().Strength, 1.0f);
    EXPECT_EQ(shadow.GetConfig().SampleCount, 16u);

    config = { 0.5f, 0.02f, 0.8f, 8u };
    shadow.SetConfig(config);
    EXPECT_FLOAT_EQ(shadow.GetConfig().MaxRayDistance, 0.5f);
    EXPECT_FLOAT_EQ(shadow.GetConfig().DepthBias, 0.02f);
    EXPECT_FLOAT_EQ(shadow.GetConfig().Strength, 0.8f);
    EXPECT_EQ(shadow.GetConfig().SampleCount, 8u);
}

TEST(ContactShadow, DarkensOnlyNearOccluderBase)
{
    ContactShadowHarness harness;
    ASSERT_TRUE(harness.Initialize());
    ContactScene scene;
    ASSERT_TRUE(scene.Initialize(harness));
    RenderProbe probe(*harness.Device, *harness.Context.GetQueue(), 256, 256);
    ASSERT_TRUE(probe.IsValid());

    const Camera camera = MakeContactCamera();

    harness.Stage5Renderer.SetContactShadowsEnabled(false);
    const PixelImage baseline = RenderContactFrame(harness, scene, probe, camera);

    harness.Stage5Renderer.SetContactShadowsEnabled(true);
    const PixelImage contact = RenderContactFrame(harness, scene, probe, camera);

    const auto basePixel = ProjectToPixel(Vector3::Zero(), camera, 256, 256);
    uint32_t darkenedPixels = 0;
    uint32_t distantChanges = 0;
    int32_t maxDarkening = 0;
    for (uint32_t y = 0; y < baseline.Height(); ++y)
    {
        for (uint32_t x = 0; x < baseline.Width(); ++x)
        {
            const int32_t delta = static_cast<int32_t>(baseline.At(x, y).R) -
                                  static_cast<int32_t>(contact.At(x, y).R);
            maxDarkening = std::max(maxDarkening, delta);
            if (delta > 12)
            {
                ++darkenedPixels;
                const int32_t dx = static_cast<int32_t>(x) - basePixel.first;
                const int32_t dy = static_cast<int32_t>(y) - basePixel.second;
                if (dx * dx + dy * dy > 95 * 95)
                {
                    ++distantChanges;
                }
            }
        }
    }
    EXPECT_GT(darkenedPixels, 60u)
        << "Contact shadow must darken the floor around the occluder base";
    EXPECT_GT(maxDarkening, 30)
        << "Contact shadow must be visibly darker than unoccluded floor";
    EXPECT_EQ(distantChanges, 0u)
        << "Contact shadow must stay localized near the occluder";

    scene.Shutdown();
    harness.Shutdown();
}

TEST(ContactShadow, StrengthControlsOcclusionDepth)
{
    ContactShadowHarness harness;
    ASSERT_TRUE(harness.Initialize());
    ContactScene scene;
    ASSERT_TRUE(scene.Initialize(harness));
    RenderProbe probe(*harness.Device, *harness.Context.GetQueue(), 256, 256);
    ASSERT_TRUE(probe.IsValid());

    ContactShadowConfig config;
    config.Strength = 0.0f;
    harness.Stage5Renderer.SetContactShadowConfig(config);
    harness.Stage5Renderer.SetContactShadowsEnabled(true);
    const PixelImage zeroStrength = RenderContactFrame(harness, scene, probe);

    harness.Stage5Renderer.SetContactShadowsEnabled(false);
    const PixelImage disabled = RenderContactFrame(harness, scene, probe);
    EXPECT_EQ(CountDifferentPixels(zeroStrength, disabled), 0u)
        << "Strength 0 must match the disabled path exactly";

    harness.Stage5Renderer.SetContactShadowsEnabled(true);
    config.Strength = 0.35f;
    harness.Stage5Renderer.SetContactShadowConfig(config);
    const PixelImage soft = RenderContactFrame(harness, scene, probe);

    config.Strength = 0.90f;
    harness.Stage5Renderer.SetContactShadowConfig(config);
    const PixelImage strong = RenderContactFrame(harness, scene, probe);

    int32_t softDarkening = 0;
    int32_t strongDarkening = 0;
    for (uint32_t y = 0; y < disabled.Height(); ++y)
    {
        for (uint32_t x = 0; x < disabled.Width(); ++x)
        {
            const int32_t base = disabled.At(x, y).R;
            softDarkening = std::max(
                softDarkening, base - static_cast<int32_t>(soft.At(x, y).R));
            strongDarkening = std::max(
                strongDarkening, base - static_cast<int32_t>(strong.At(x, y).R));
        }
    }
    EXPECT_GT(softDarkening, 10);
    EXPECT_GT(strongDarkening, softDarkening + 20)
        << "Higher strength must produce deeper contact shadows";

    scene.Shutdown();
    harness.Shutdown();
}

TEST(ContactShadow, ResizeAndCoexistWithCascadeAndPointShadows)
{
    ContactShadowHarness harness;
    ASSERT_TRUE(harness.Initialize());
    ContactScene scene;
    ASSERT_TRUE(scene.Initialize(harness));

    harness.Stage5Renderer.SetCascadeShadowsEnabled(true);
    harness.Stage5Renderer.SetPointLightShadowsEnabled(true);
    harness.Stage5Renderer.SetContactShadowsEnabled(true);

    Light pointLight;
    pointLight.Type = LightType::Point;
    pointLight.Position = { 1.5f, 2.5f, -1.0f };
    pointLight.Color = { 0.4f, 0.4f, 0.4f };
    pointLight.Intensity = 1.0f;
    pointLight.Range = 10.0f;
    const std::vector<Light> lights{ pointLight };

    constexpr float clearColor[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
    const Vector4 lightColor{ 0.8f, 0.8f, 0.8f, 0.0f };
    const Vector4 ambientLight{ 0.02f, 0.02f, 0.02f, 0.0f };
    const Camera camera = MakeContactCamera();

    {
        RenderProbe probe(*harness.Device, *harness.Context.GetQueue(), 256, 256);
        ASSERT_TRUE(probe.IsValid());
        harness.Stage5Renderer.RenderFrameToTarget(
            probe.Target(), camera, scene.Items, clearColor,
            kDirectionalLight, lightColor, ambientLight, lights);
        const PixelImage withContact = probe.ReadPixels(harness.Context.GetFrameCount());
        EXPECT_EQ(withContact.Width(), 256u);
        EXPECT_EQ(withContact.Height(), 256u);
        EXPECT_EQ(harness.Stage5Renderer.GetContactShadow().GetWidth(), 256u);
        EXPECT_EQ(harness.Stage5Renderer.GetContactShadow().GetHeight(), 256u);

        harness.Stage5Renderer.SetContactShadowsEnabled(false);
        harness.Stage5Renderer.RenderFrameToTarget(
            probe.Target(), camera, scene.Items, clearColor,
            kDirectionalLight, lightColor, ambientLight, lights);
        const PixelImage withoutContact = probe.ReadPixels(harness.Context.GetFrameCount());
        EXPECT_GT(CountDifferentPixels(withContact, withoutContact), 0u)
            << "Contact shadow must remain active alongside CSM and point shadows";

        harness.Stage5Renderer.SetCascadeShadowsEnabled(false);
        harness.Stage5Renderer.RenderFrameToTarget(
            probe.Target(), camera, scene.Items, clearColor,
            kDirectionalLight, lightColor, ambientLight, lights);
        const PixelImage noCascade = probe.ReadPixels(harness.Context.GetFrameCount());
        EXPECT_GT(CountDifferentPixels(withoutContact, noCascade), 100u)
            << "Cascade shadows must still contribute when contact shadows are on";

        harness.Stage5Renderer.SetPointLightShadowsEnabled(false);
        harness.Stage5Renderer.RenderFrameToTarget(
            probe.Target(), camera, scene.Items, clearColor,
            kDirectionalLight, lightColor, ambientLight, lights);
        const PixelImage noPointShadow = probe.ReadPixels(harness.Context.GetFrameCount());
        EXPECT_GT(CountDifferentPixels(noCascade, noPointShadow), 10u)
            << "Point light shadows must still contribute when contact shadows are on";

        harness.Stage5Renderer.SetCascadeShadowsEnabled(true);
        harness.Stage5Renderer.SetPointLightShadowsEnabled(true);
        harness.Stage5Renderer.SetContactShadowsEnabled(true);
    }

    {
        RenderProbe probe(*harness.Device, *harness.Context.GetQueue(), 320, 240);
        ASSERT_TRUE(probe.IsValid());
        harness.Stage5Renderer.RenderFrameToTarget(
            probe.Target(), camera, scene.Items, clearColor,
            kDirectionalLight, lightColor, ambientLight, lights);
        const PixelImage resized = probe.ReadPixels(harness.Context.GetFrameCount());
        EXPECT_EQ(resized.Width(), 320u);
        EXPECT_EQ(resized.Height(), 240u);
        EXPECT_EQ(harness.Stage5Renderer.GetContactShadow().GetWidth(), 320u);
        EXPECT_EQ(harness.Stage5Renderer.GetContactShadow().GetHeight(), 240u);
    }

    {
        RenderProbe probe(*harness.Device, *harness.Context.GetQueue(), 256, 256);
        ASSERT_TRUE(probe.IsValid());
        harness.Stage5Renderer.RenderFrameToTarget(
            probe.Target(), camera, scene.Items, clearColor,
            kDirectionalLight, lightColor, ambientLight, lights);
        const PixelImage restored = probe.ReadPixels(harness.Context.GetFrameCount());
        EXPECT_EQ(restored.Width(), 256u);
        EXPECT_EQ(restored.Height(), 256u);
        EXPECT_EQ(harness.Stage5Renderer.GetContactShadow().GetWidth(), 256u);
        EXPECT_EQ(harness.Stage5Renderer.GetContactShadow().GetHeight(), 256u);
    }

    // On-screen frames exercise the swapchain path and the Renderer's own depth buffer.
    harness.Stage5Renderer.RenderFrame(
        camera, scene.Items, clearColor,
        kDirectionalLight, lightColor, ambientLight, lights);
    harness.Stage5Renderer.RenderFrame(
        camera, scene.Items, clearColor,
        kDirectionalLight, lightColor, ambientLight, lights);
    harness.Context.WaitForGPU();

    scene.Shutdown();
    harness.Shutdown();
}

} // namespace
