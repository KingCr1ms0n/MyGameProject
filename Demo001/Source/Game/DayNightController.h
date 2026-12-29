#pragma once

#include <array>
#include <cstdint>

#include "Core/Math/Vector4.h"
#include "Renderer/PostProcess/ModernPipeline.h"
#include "Renderer/Texture/EnvironmentMap.h"
#include "Scene/Component/GameTimeComponent.h"
#include "Scene/World.h"

namespace Aether::RHI
{
class RHIDevice;
class RHICommandQueue;
class RHIFence;
}

namespace Aether::Renderer
{
class Renderer;
}

namespace Aether::Demo001
{

// Unified day/night driver for Demo001 (GameplayContracts.md section 5).
// Keeps the SunLight LightComponent, Stage7Config and procedural sky in sync
// with the authoritative GameTimeComponent. Only existing public render
// setters are used; no renderer backend changes are required.
class DayNightController
{
public:
    static constexpr float kSkyRebuildThresholdDegrees = 0.25f;
    static constexpr uint32_t kSkyFaceSize = 128u;

    // RHI resources are needed to upload a rebuilt procedural sky. The caller
    // (Demo001 Application) holds the RHIContext and binds device/queue/fence
    // once at initialization; Apply keeps the contract's 3-argument signature.
    void BindRHI(RHI::RHIDevice& device, RHI::RHICommandQueue& queue,
                 RHI::RHIFence& fence) noexcept;

    ~DayNightController();

    // Unified picture scaling factors supplied by GameProject.json's render
    // section. Both default to 1.0 so existing day/night contracts are intact.
    void SetDirectionalLightIntensity(float intensity) noexcept
    {
        m_directionalLightIntensity = intensity > 0.0f ? intensity : 1.0f;
    }
    void SetAmbientIntensity(float intensity) noexcept
    {
        m_ambientIntensity = intensity >= 0.0f ? intensity : 1.0f;
    }

    void Apply(Scene::World& world, const Scene::GameTimeComponent& time,
               Renderer::Renderer& renderer);

    Math::Vector4 GetLastSunDirection() const noexcept { return m_lastSunDirection; }
    Math::Vector4 GetLastLightDirection() const noexcept
    {
        return { -m_lastSunDirection.X, -m_lastSunDirection.Y,
                 -m_lastSunDirection.Z, 0.0f };
    }
    Math::Vector4 GetLastSunColor() const noexcept { return m_lastSunColor; }
    Math::Vector4 GetLastAmbientLight() const noexcept { return m_lastAmbientLight; }
    const float* GetLastClearColor() const noexcept { return m_clearColor.data(); }
    const Renderer::Stage7Config& GetLastStage7Config() const noexcept
    {
        return m_lastStage7Config;
    }
    uint32_t GetSkyRebuildCount() const noexcept { return m_skyRebuildCount; }
    const Renderer::EnvironmentMap* GetEnvironmentMap() const noexcept
    {
        return m_envMap.IsInitialized() ? &m_envMap : nullptr;
    }

private:
    RHI::RHIDevice* m_device = nullptr;
    RHI::RHICommandQueue* m_queue = nullptr;
    RHI::RHIFence* m_fence = nullptr;
    Renderer::Renderer* m_renderer = nullptr;
    Renderer::EnvironmentMap m_envMap;
    Math::Vector3 m_lastSkySunDirection{ 0.0f, -1.0f, 0.0f };
    Math::Vector4 m_lastSunDirection{ 0.0f, 0.6634f, -0.5567f, 0.0f };
    Math::Vector4 m_lastSunColor{ 2.6f, 2.25f, 1.85f, 0.0f };
    Math::Vector4 m_lastAmbientLight{ 0.05f, 0.06f, 0.08f, 0.0f };
    Renderer::Stage7Config m_lastStage7Config{};
    std::array<float, 4> m_clearColor{ 0.04f, 0.06f, 0.10f, 1.0f };
    uint32_t m_skyRebuildCount = 0u;
    bool m_hasSky = false;
    float m_directionalLightIntensity = 1.0f;
    float m_ambientIntensity = 1.0f;
};

} // namespace Aether::Demo001
