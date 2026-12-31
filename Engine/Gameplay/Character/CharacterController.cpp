#include "Gameplay/Character/CharacterController.h"

#include <algorithm>
#include <cmath>

#include "Core/Math/MathUtils.h"
#include "Renderer/Scene/Camera.h"
#include "World/Terrain/ITerrainQuery.h"

namespace Aether::Gameplay
{

namespace
{

using namespace Aether::Math;

Vector3 CameraForward(float yaw, float pitch) noexcept
{
    const float cp = std::cos(pitch);
    return { cp * std::sin(yaw), std::sin(pitch), cp * std::cos(yaw) };
}

float SlopeFromNormal(const Vector3& normal) noexcept
{
    return std::acos(Clamp(normal.Y, -1.0f, 1.0f)) * (180.0f / kPi);
}

} // namespace

CharacterController::CharacterController(Physics::PhysicsWorld& physics) noexcept
    : m_physics(physics)
{
}

CharacterController::~CharacterController()
{
    Shutdown();
}

bool CharacterController::Initialize(
    const Scene::CharacterComponent& config,
    const Vector3& feetPosition,
    const World::ITerrainQuery* terrain)
{
    Shutdown();
    m_config = config;
    m_cameraDistance = config.CameraDistance;
    m_speedScale = 1.0f;
    m_sprintAllowed = true;
    m_terrain = terrain;
    m_mode = config.Mode;
    m_snapshot.Yaw = 0.0f;
    m_snapshot.Pitch = 0.0f;
    m_verticalVelocity = 0.0f;

    Physics::CharacterDesc desc;
    desc.Position = feetPosition;
    desc.Radius = std::max(config.Radius, 0.05f);
    desc.HalfHeight = std::max(config.HalfHeight, 0.1f);
    desc.MaxSlopeDegrees = config.MaxSlopeDegrees;
    desc.MaxStepHeight = config.MaxStepHeight;
    desc.StickToFloorDistance = std::max(config.MaxStepHeight, 0.2f);
    m_handle = m_physics.CreateCharacter(desc);
    if (m_handle == 0)
    {
        return false;
    }

    Vector3 feet = feetPosition;
    Vector3 normal = Vector3::UnitY();
    float slope = 0.0f;
    bool grounded = false;
    SnapToTerrain(feet, normal, slope, grounded);
    if (feet.Y != feetPosition.Y)
    {
        m_physics.SetCharacterPosition(m_handle, feet);
    }
    m_snapshot.FeetPosition = feet;
    m_snapshot.GroundNormal = normal;
    m_snapshot.SlopeDegrees = slope;
    m_snapshot.Grounded = grounded;
    m_snapshot.Mode = m_mode;
    m_snapshot.State = Scene::CharacterComponent::MovementState::Idle;
    return true;
}

void CharacterController::Shutdown() noexcept
{
    if (m_handle != 0)
    {
        m_physics.DestroyCharacter(m_handle);
        m_handle = 0;
    }
}

void CharacterController::SetWaterLevel(float level) noexcept
{
    m_waterProvider = [level](float, float) { return level; };
}

void CharacterController::SetWaterLevelProvider(WaterLevelProvider provider)
{
    m_waterProvider = std::move(provider);
}

void CharacterController::SetControlMode(ControlMode mode, Renderer::Camera* camera)
{
    if (mode == m_mode)
    {
        return;
    }
    m_mode = mode;
    m_snapshot.Mode = mode;
    m_verticalVelocity = 0.0f;
    if (camera)
    {
        camera->Yaw = m_snapshot.Yaw;
        camera->Pitch = m_snapshot.Pitch;
        if (mode == ControlMode::FreeFly)
        {
            camera->Position = m_snapshot.FeetPosition +
                Vector3(0.0f, m_config.EyeHeight, 0.0f);
        }
    }
}

void CharacterController::SetLook(float yaw, float pitch) noexcept
{
    m_snapshot.Yaw = yaw;
    m_snapshot.Pitch = Clamp(pitch, -kHalfPi + 0.02f, kHalfPi - 0.02f);
}

void CharacterController::SetFeetPosition(const Vector3& feetPosition)
{
    m_snapshot.FeetPosition = feetPosition;
    m_verticalVelocity = 0.0f;
    if (m_handle != 0)
    {
        m_physics.SetCharacterPosition(m_handle, feetPosition);
    }
}

void CharacterController::SetCameraDistance(float distance) noexcept
{
    m_cameraDistance = Clamp(distance, 1.2f, 8.0f);
}

void CharacterController::SetMovementSpeedScale(float scale) noexcept
{
    m_speedScale = Clamp(scale, 0.05f, 2.0f);
}

float CharacterController::WaterLevelAt(float x, float z) const noexcept
{
    return m_waterProvider ? m_waterProvider(x, z) : m_config.WaterLevel;
}

void CharacterController::SnapToTerrain(
    Vector3& feet, Vector3& normal, float& slopeDegrees, bool& grounded,
    bool allowGroundSnap) const noexcept
{
    if (!m_terrain || !m_terrain->HasTerrain())
    {
        return;
    }
    const float terrainY = m_terrain->HeightAt(feet.X, feet.Z);
    normal = m_terrain->NormalAt(feet.X, feet.Z).Normalize();
    slopeDegrees = SlopeFromNormal(normal);
    // While ascending from a jump, never snap the character back to the
    // terrain: at high frame rates the first frame's rise is smaller than the
    // ground-snap threshold, which would otherwise cancel the jump entirely.
    if (!allowGroundSnap)
    {
        grounded = false;
        return;
    }
    if (feet.Y < terrainY)
    {
        feet.Y = terrainY;
        grounded = true;
    }
    else if (!grounded && feet.Y <= terrainY + 0.12f)
    {
        feet.Y = terrainY;
        grounded = true;
    }
    if (slopeDegrees > m_config.MaxSlopeDegrees && grounded)
    {
        grounded = false; // steep ground: slide instead of standing
    }
}

void CharacterController::UpdateCamera(Renderer::Camera& camera) noexcept
{
    camera.Yaw = m_snapshot.Yaw;
    camera.Pitch = m_snapshot.Pitch;
    const Vector3 forward = CameraForward(m_snapshot.Yaw, m_snapshot.Pitch);
    const Vector3 pivot = m_snapshot.FeetPosition +
        Vector3(0.0f, m_config.EyeHeight, 0.0f);
    const Vector3 desired = pivot - forward * m_cameraDistance +
        Vector3(0.0f, m_config.CameraHeight - m_config.EyeHeight, 0.0f);
    const Vector3 toCamera = desired - pivot;
    const float distance = toCamera.Length();
    Vector3 result = desired;
    if (distance > 1.0e-4f)
    {
        const Vector3 direction = toCamera / distance;
        Physics::RayCastHit hit;
        if (m_physics.RayCast(pivot, direction, distance, hit))
        {
            const float safeDistance = std::max(
                0.3f, hit.Distance - m_config.CameraCollisionPadding);
            result = pivot + direction * safeDistance;
        }
    }
    if (m_terrain && m_terrain->HasTerrain())
    {
        const float minY = m_terrain->HeightAt(result.X, result.Z) + 0.25f;
        result.Y = std::max(result.Y, minY);
    }
    camera.Position = result;
    m_snapshot.CameraPosition = result;
}

void CharacterController::Update(
    float deltaTime, const CharacterInput& input, Renderer::Camera& camera)
{
    if (m_handle == 0)
    {
        return;
    }
    SetLook(m_snapshot.Yaw + input.LookDeltaYaw,
        m_snapshot.Pitch + input.LookDeltaPitch);
    if (m_mode == ControlMode::FreeFly)
    {
        camera.Yaw = m_snapshot.Yaw;
        camera.Pitch = m_snapshot.Pitch;
        m_snapshot.CameraPosition = camera.Position;
        m_snapshot.Mode = m_mode;
        return;
    }
    if (deltaTime <= 0.0f)
    {
        UpdateCamera(camera);
        return;
    }
    // Clamp time step and fall speed so a thin static floor (e.g. 0.2 m) is
    // never tunneled through during a frame hitch or initial spawn drop.
    deltaTime = std::min(deltaTime, 0.05f);

    const Physics::CharacterState previous = m_physics.GetCharacterState(m_handle);
    // Terrain-only worlds (Demo001) have no Jolt ground body, so Jolt's
    // ground state alone cannot detect standing on the surface. Combine it
    // with the last terrain-snapped grounded state.
    const bool wasGrounded = m_snapshot.Grounded || previous.Grounded;
    const Vector3 startXZ{ previous.Position.X, 0.0f, previous.Position.Z };
    const float waterY = WaterLevelAt(previous.Position.X, previous.Position.Z);
    const bool swimming = previous.Position.Y < waterY - 0.30f;

    const bool sprinting = input.Sprint && m_sprintAllowed;
    const float effectiveWalkSpeed = m_config.WalkSpeed * m_speedScale;
    const float effectiveRunSpeed = m_config.RunSpeed * m_speedScale;
    const float horizontalSpeed = swimming ? m_config.SwimSpeed
        : (sprinting ? effectiveRunSpeed : effectiveWalkSpeed);
    Vector3 move = input.MoveDirection;
    move.Y = 0.0f;
    if (move.LengthSquared() > 1.0e-6f)
    {
        move = move.Normalize();
    }
    const Vector3 horizontalVelocity = move * horizontalSpeed;

    if (swimming)
    {
        const float targetY = waterY - 0.25f;
        m_verticalVelocity = Clamp(
            (targetY - previous.Position.Y) * 2.5f - m_verticalVelocity * 0.25f,
            -1.5f, 2.0f);
    }
    else
    {
        if (wasGrounded && input.JumpPressed)
        {
            m_verticalVelocity = m_config.JumpSpeed;
        }
        else if (wasGrounded && m_verticalVelocity < 0.0f)
        {
            m_verticalVelocity = std::max(m_verticalVelocity + m_config.Gravity * deltaTime, -1.0f);
        }
        else
        {
            m_verticalVelocity += m_config.Gravity * deltaTime;
        }
        m_verticalVelocity = std::max(m_verticalVelocity, -8.0f);
    }

    m_physics.SetCharacterVelocity(m_handle,
        horizontalVelocity + Vector3(0.0f, m_verticalVelocity, 0.0f));
    m_physics.UpdateCharacter(m_handle, deltaTime, Vector3(0.0f, m_config.Gravity, 0.0f));

    Physics::CharacterState state = m_physics.GetCharacterState(m_handle);
    Vector3 feet = state.Position;
    Vector3 groundNormal = state.GroundNormal;
    float slopeDegrees = state.SlopeDegrees;
    bool grounded = state.Grounded;
    const bool ascending = !swimming && m_verticalVelocity > 0.0f;
    SnapToTerrain(feet, groundNormal, slopeDegrees, grounded, !ascending);

    // Reject uphill movement onto slopes steeper than MaxSlopeDegrees.
    if (m_terrain && m_terrain->HasTerrain() && !swimming &&
        slopeDegrees > m_config.MaxSlopeDegrees)
    {
        const float startY = m_terrain->HeightAt(startXZ.X, startXZ.Z);
        const float desiredY = m_terrain->HeightAt(feet.X, feet.Z);
        if (desiredY > startY + 0.02f)
        {
            feet.X = startXZ.X;
            feet.Z = startXZ.Z;
            m_physics.SetCharacterPosition(m_handle, feet);
            if (m_verticalVelocity < 0.0f)
            {
                m_verticalVelocity = 0.0f;
            }
        }
    }

    if (grounded && !ascending)
    {
        m_verticalVelocity = 0.0f;
        m_physics.SetCharacterVelocity(m_handle,
            horizontalVelocity + Vector3(0.0f, -0.1f, 0.0f));
    }
    else if (feet.Y < waterY - 0.30f)
    {
        m_physics.SetCharacterVelocity(m_handle,
            horizontalVelocity + Vector3(0.0f, m_verticalVelocity, 0.0f));
    }
    if (std::fabs(feet.Y - state.Position.Y) > 1.0e-4f)
    {
        m_physics.SetCharacterPosition(m_handle, feet);
    }

    m_snapshot.FeetPosition = feet;
    m_snapshot.Velocity = horizontalVelocity + Vector3(0.0f, m_verticalVelocity, 0.0f);
    m_snapshot.GroundNormal = groundNormal;
    m_snapshot.Grounded = grounded;
    m_snapshot.Swimming = swimming;
    m_snapshot.SlopeDegrees = slopeDegrees;
    m_snapshot.Mode = m_mode;

    const float planarSpeed = horizontalVelocity.Length();
    if (swimming)
    {
        m_snapshot.State = Scene::CharacterComponent::MovementState::Swim;
    }
    else if (!grounded)
    {
        m_snapshot.State = m_verticalVelocity > 0.1f
            ? Scene::CharacterComponent::MovementState::Jump
            : Scene::CharacterComponent::MovementState::Fall;
    }
    else if (planarSpeed > effectiveRunSpeed * 0.75f)
    {
        m_snapshot.State = Scene::CharacterComponent::MovementState::Run;
    }
    else if (planarSpeed > 0.1f)
    {
        m_snapshot.State = Scene::CharacterComponent::MovementState::Walk;
    }
    else
    {
        m_snapshot.State = Scene::CharacterComponent::MovementState::Idle;
    }

    UpdateCamera(camera);
}

CharacterSnapshot CharacterController::GetSnapshot() const noexcept
{
    return m_snapshot;
}

void CharacterController::ApplyToComponent(
    Scene::CharacterComponent& component) const noexcept
{
    component = m_config;
    component.Mode = m_mode;
    component.State = m_snapshot.State;
    component.WaterLevel = m_waterProvider ? m_waterProvider(
        m_snapshot.FeetPosition.X, m_snapshot.FeetPosition.Z) : m_config.WaterLevel;
}

} // namespace Aether::Gameplay
