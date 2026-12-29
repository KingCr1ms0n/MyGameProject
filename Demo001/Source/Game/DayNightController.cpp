#include "Demo001/Source/Game/DayNightController.h"

#include <algorithm>
#include <cmath>
#include <vector>

#include "Core/Math/MathUtils.h"
#include "Gameplay/Time/GameTimeSystem.h"
#include "Renderer/Renderer.h"
#include "RHI/RHICommandQueue.h"
#include "RHI/RHIDevice.h"
#include "RHI/RHIFence.h"
#include "Scene/Component/LightComponent.h"
#include "Scene/Component/TransformComponent.h"

namespace Aether::Demo001
{

namespace
{
// Used only when the caller did not supply a Stage7Config via
// Renderer::SetStage7Config(); preserves the documented 10:00 AM reference
// baseline while letting an authored project configuration act as the single
// source of truth for all other callers.
Renderer::Stage7Config DefaultBaseConfig()
{
    Renderer::Stage7Config config;
    config.Exposure = 0.62f;
    config.SkyIntensity = 0.75f;
    config.FogDensity = 0.012f;
    config.HighlightWarmth = 0.65f;
    config.ShadowCoolness = 0.40f;
    config.AtmosphereEnabled = true;
    config.VolumetricFogEnabled = true;
    return config;
}
} // namespace

void DayNightController::BindRHI(RHI::RHIDevice& device,
                                 RHI::RHICommandQueue& queue,
                                 RHI::RHIFence& fence) noexcept
{
    const bool changed = (&device != m_device || &queue != m_queue || &fence != m_fence);
    m_device = &device;
    m_queue = &queue;
    m_fence = &fence;
    if (changed)
    {
        m_hasSky = false;
    }
}

DayNightController::~DayNightController()
{
    // Never leave a dangling EnvironmentMap pointer inside Renderer.
    if (m_renderer && m_renderer->GetEnvironmentMap() == &m_envMap)
    {
        m_renderer->SetEnvironmentMap(nullptr);
    }
    m_envMap.Shutdown();
}

void DayNightController::Apply(Scene::World& world,
                               const Scene::GameTimeComponent& time,
                               Renderer::Renderer& renderer)
{
    m_renderer = &renderer;

    const int hour = std::clamp(time.Hour, 0, 23);
    const int minute = std::clamp(time.Minute, 0, 59);
    const int second = std::clamp(time.Second, 0, 59);

    // 1. Pointing-toward-sun and light-travel direction (into the scene).
    const Math::Vector4 sun =
        Gameplay::GameTimeSystem::SunDirectionFromHour(hour, minute, second);
    const Math::Vector4 lightDirection{ -sun.X, -sun.Y, -sun.Z, 0.0f };

    // 2. Solar radiance, ambient and clear colour derived from sun elevation.
    const Math::Vector4 sunColor =
        Gameplay::GameTimeSystem::SunColorFromHour(hour, minute, second);
    const float skyBrightness =
        Gameplay::GameTimeSystem::SkyBrightnessFromHour(hour, minute, second);
    const float brightnessAt10 =
        Gameplay::GameTimeSystem::SkyBrightnessFromHour(10, 0, 0);
    const float daylight = Math::Clamp(skyBrightness / brightnessAt10, 0.0f, 1.0f);
    const float elevation = Math::Clamp((sun.Y + 0.15f) / 0.90f, 0.0f, 1.0f);

    m_lastAmbientLight = {
        Math::Lerp(0.015f, 0.05f, elevation) * m_ambientIntensity,
        Math::Lerp(0.020f, 0.06f, elevation) * m_ambientIntensity,
        Math::Lerp(0.040f, 0.08f, elevation) * m_ambientIntensity,
        0.0f
    };
    m_clearColor = {
        Math::Lerp(0.005f, 0.04f, elevation),
        Math::Lerp(0.008f, 0.06f, elevation),
        Math::Lerp(0.020f, 0.10f, elevation),
        1.0f
    };

    // 3. Synchronise the SunLight LightComponent and its TransformComponent so
    //    GetDirection(worldMatrix) == lightDirection == -sun.
    Scene::EntityId sunEntity = world.FindEntityByName("SunLight").GetId();
    if (!world.IsAlive(sunEntity))
    {
        Scene::EntityId firstDirectional = Scene::EntityId::Invalid();
        world.ForEachComponent<Scene::LightComponent>(
            [&](Scene::EntityId id, const Scene::LightComponent& light)
        {
            if (light.LightType != Scene::LightComponent::Type::Directional) return;
            if (!world.IsAlive(firstDirectional)) firstDirectional = id;
            if (light.CastShadow && !world.IsAlive(sunEntity))
            {
                sunEntity = id;
            }
        });
        if (!world.IsAlive(sunEntity)) sunEntity = firstDirectional;
    }
    if (world.IsAlive(sunEntity))
    {
        if (Scene::LightComponent* light =
                world.GetComponent<Scene::LightComponent>(sunEntity))
        {
            // Color * Intensity equals the HDR radiance; at 10:00 daylight == 1
            // so Intensity == DirectionalLightIntensity and Color == sunColor.
            const float lightIntensity =
                m_directionalLightIntensity * Math::Lerp(0.35f, 1.0f, daylight);
            light->Intensity = lightIntensity;
            light->Color = {
                sunColor.X / lightIntensity,
                sunColor.Y / lightIntensity,
                sunColor.Z / lightIntensity
            };
        }
        if (Scene::TransformComponent* transform =
                world.GetComponent<Scene::TransformComponent>(sunEntity))
        {
            // ComputeLocalMatrix() applies Scaling * Rz * Ry * Rx, so a row
            // vector (0,0,1) maps to (sinY, -cosY*sinX, cosY*cosX).
            // To make that equal -sun, choose:
            //   sinY = -sun.X, cosY = sqrt(sun.Y^2 + sun.Z^2)
            //   sinX = sun.Y / cosY, cosX = -sun.Z / cosY
            const float horizontal = std::sqrt(sun.Y * sun.Y + sun.Z * sun.Z);
            const float rotationX = horizontal > 1.0e-6f
                ? std::atan2(sun.Y, -sun.Z)
                : 0.0f;
            const float rotationY = std::atan2(-sun.X, horizontal);
            transform->Rotation = { rotationX, rotationY, 0.0f };
            transform->RefreshLocal();
            world.UpdateTransforms();
        }
    }

    // 4. Stage 7 / Stage 11 atmospheric and cinematic parameters. The authored
    //    project configuration (or DefaultBaseConfig when none was supplied)
    //    is the single source of truth at 10:00; only the day-night multiplier
    //    curves vary with solar elevation. All other tuned fields (contrast,
    //    saturation, fog start/colour/in-scatter scale, exposure compensation,
    //    light shafts, ...) are passed through untouched.
    const Renderer::Stage7Config base = renderer.HasStage7Config()
        ? renderer.GetStage7Config() : DefaultBaseConfig();
    Renderer::Stage7Config config = base;
    config.Exposure = base.Exposure * Math::Lerp(0.24f / 0.62f, 1.0f, daylight);
    config.SkyIntensity = base.SkyIntensity * Math::Lerp(0.08f / 0.75f, 1.0f, daylight);
    config.FogDensity = base.FogDensity * Math::Lerp(0.020f / 0.012f, 1.0f, daylight);
    config.HighlightWarmth = base.HighlightWarmth * Math::Lerp(0.15f / 0.65f, 1.0f, daylight);
    config.ShadowCoolness = base.ShadowCoolness * Math::Lerp(0.22f / 0.40f, 1.0f, daylight);
    const bool atmosphereVisible = daylight > 0.08f;
    config.AtmosphereEnabled = base.AtmosphereEnabled && atmosphereVisible;
    config.VolumetricFogEnabled = base.VolumetricFogEnabled && atmosphereVisible;
    renderer.SetStage7Config(config);
    m_lastStage7Config = config;

    m_lastSunDirection = sun;
    m_lastSunColor = sunColor;

    // 5. Rebuild the 128-face procedural sky only when the sun direction
    //    changes by at least 0.25 degrees (or on first bind / renderer change).
    if (m_device && m_queue && m_fence)
    {
        const Math::Vector3 sunXYZ = sun.XYZ().Normalize();
        const float cosThreshold =
            std::cos(Math::DegreesToRadians(kSkyRebuildThresholdDegrees));
        const float alignment =
            m_hasSky ? sunXYZ.Dot(m_lastSkySunDirection.Normalize()) : -1.0f;
        if (!m_hasSky || alignment < cosThreshold)
        {
            Renderer::EnvironmentMap::SkyParams skyParams{};
            skyParams.SunDirection = sunXYZ;
            skyParams.SunIntensity =
                std::max({ sunColor.X, sunColor.Y, sunColor.Z });
            skyParams.SkyIntensity = config.SkyIntensity;
            const std::vector<uint16_t> pixels =
                Renderer::EnvironmentMap::CreateProceduralSky(
                    kSkyFaceSize, skyParams);
            if (m_envMap.Initialize(*m_device, *m_queue, *m_fence,
                    kSkyFaceSize, pixels.data(),
                    static_cast<uint64_t>(pixels.size()),
                    "Demo001ProceduralSky"))
            {
                renderer.SetEnvironmentMap(&m_envMap);
                m_lastSkySunDirection = sunXYZ;
                m_hasSky = true;
                ++m_skyRebuildCount;
            }
        }
        else if (m_envMap.IsInitialized() && renderer.GetEnvironmentMap() != &m_envMap)
        {
            renderer.SetEnvironmentMap(&m_envMap);
        }
    }
    // SetEnvironmentMap resets IBL intensity to 1.0, so re-apply the authored
    // ambient/IBL gain after any sky upload.
    renderer.SetIBLIntensity(m_ambientIntensity);

    // lightDirection is kept as a diagnostic mirror of RenderFrame's input
    // (light travel direction); AtmosphereConstants::SunDirection is
    // normalize(-lightDirection), i.e. the pointing-toward-sun vector above.
    (void)lightDirection;
}

} // namespace Aether::Demo001
