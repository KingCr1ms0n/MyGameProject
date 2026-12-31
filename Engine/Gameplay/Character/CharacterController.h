#pragma once

#include <cstdint>
#include <functional>

#include "Core/Math/Vector3.h"
#include "Gameplay/Character/CharacterTypes.h"
#include "Physics/PhysicsWorld.h"
#include "Scene/Component/CharacterComponent.h"

namespace Aether::World { class ITerrainQuery; }
namespace Aether::Renderer { class Camera; }

namespace Aether::Gameplay
{

// OW-016: third-person character controller built on Jolt CharacterVirtual.
// Handles walk/run/jump/fall/swim state machine, ground/slope/step detection,
// terrain attachment through ITerrainQuery, third-person camera collision and
// switching between free-fly and character control modes.
class CharacterController
{
public:
    explicit CharacterController(Physics::PhysicsWorld& physics) noexcept;
    ~CharacterController();

    CharacterController(const CharacterController&) = delete;
    CharacterController& operator=(const CharacterController&) = delete;

    bool Initialize(
        const Scene::CharacterComponent& config,
        const Math::Vector3& feetPosition,
        const World::ITerrainQuery* terrain = nullptr);
    void Shutdown() noexcept;
    bool IsInitialized() const noexcept { return m_handle != 0; }

    void SetTerrainQuery(const World::ITerrainQuery* terrain) noexcept { m_terrain = terrain; }
    void SetWaterLevel(float level) noexcept;
    void SetWaterLevelProvider(WaterLevelProvider provider);

    // M8-04: runtime movement modifiers driven by CharacterStatsComponent.
    // The controller holds no copy of vital stats; it only scales walk/run
    // speed (carry weight) and gates sprinting (stamina exhaustion / death).
    void SetMovementSpeedScale(float scale) noexcept;
    void SetSprintAllowed(bool allowed) noexcept { m_sprintAllowed = allowed; }
    float GetMovementSpeedScale() const noexcept { return m_speedScale; }
    bool IsSprintAllowed() const noexcept { return m_sprintAllowed; }

    void SetControlMode(ControlMode mode, Renderer::Camera* camera = nullptr);
    ControlMode GetControlMode() const noexcept { return m_mode; }
    void SetLook(float yaw, float pitch) noexcept;
    void SetFeetPosition(const Math::Vector3& feetPosition);

    // Demo001: third-person camera distance, clamped to [1.2, 8.0] meters.
    // Takes effect on the next UpdateCamera call.
    void SetCameraDistance(float distance) noexcept;
    float GetCameraDistance() const noexcept { return m_cameraDistance; }

    // Updates physics, state machine and the third-person camera. In FreeFly
    // mode only the look angles are synchronized; the caller drives the camera
    // directly with Camera::ApplyInput.
    void Update(float deltaTime, const CharacterInput& input, Renderer::Camera& camera);

    CharacterSnapshot GetSnapshot() const noexcept;
    void ApplyToComponent(Scene::CharacterComponent& component) const noexcept;
    const Scene::CharacterComponent& GetConfig() const noexcept { return m_config; }

private:
    float WaterLevelAt(float x, float z) const noexcept;
    void UpdateCamera(Renderer::Camera& camera) noexcept;
    void SnapToTerrain(Math::Vector3& feet, Math::Vector3& normal,
        float& slopeDegrees, bool& grounded,
        bool allowGroundSnap = true) const noexcept;

    Physics::PhysicsWorld& m_physics;
    Physics::CharacterHandle m_handle = 0;
    const World::ITerrainQuery* m_terrain = nullptr;
    WaterLevelProvider m_waterProvider;
    Scene::CharacterComponent m_config;
    CharacterSnapshot m_snapshot;
    float m_verticalVelocity = 0.0f;
    float m_cameraDistance = 4.2f;
    float m_speedScale = 1.0f;
    bool m_sprintAllowed = true;
    ControlMode m_mode = ControlMode::FreeFly;
};

} // namespace Aether::Gameplay
