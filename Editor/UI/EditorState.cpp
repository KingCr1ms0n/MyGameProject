#include "Editor/UI/EditorState.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

#include "Scene/Component/MeshRendererComponent.h"
#include "Scene/Component/TransformComponent.h"

namespace Aether::Editor
{

namespace
{

constexpr float kGizmoScreenHandleRadius = 12.0f;

Math::Vector3 AxisVector(GizmoAxis axis) noexcept
{
    switch (axis)
    {
    case GizmoAxis::X: return Math::Vector3::UnitX();
    case GizmoAxis::Y: return Math::Vector3::UnitY();
    case GizmoAxis::Z: return Math::Vector3::UnitZ();
    case GizmoAxis::None:
    default: return Math::Vector3::Zero();
    }
}

uint32_t AxisIndex(GizmoAxis axis) noexcept
{
    switch (axis)
    {
    case GizmoAxis::X: return 0;
    case GizmoAxis::Y: return 1;
    case GizmoAxis::Z: return 2;
    case GizmoAxis::None:
    default: return 0;
    }
}

bool IntersectRayAabb(
    const Math::Vector3& origin,
    const Math::Vector3& direction,
    const Math::Vector3& boxMin,
    const Math::Vector3& boxMax,
    float& outDistance) noexcept
{
    float tMin = 0.0f;
    float tMax = std::numeric_limits<float>::max();
    for (uint32_t axis = 0; axis < 3; ++axis)
    {
        const float d = direction[axis];
        if (std::abs(d) < 1e-8f)
        {
            if (origin[axis] < boxMin[axis] || origin[axis] > boxMax[axis])
            {
                return false;
            }
            continue;
        }
        float t1 = (boxMin[axis] - origin[axis]) / d;
        float t2 = (boxMax[axis] - origin[axis]) / d;
        if (t1 > t2) std::swap(t1, t2);
        tMin = std::max(tMin, t1);
        tMax = std::min(tMax, t2);
        if (tMin > tMax)
        {
            return false;
        }
    }
    outDistance = tMin;
    return true;
}

void WorldAabb(
    const Math::Vector3& localMin,
    const Math::Vector3& localMax,
    const Math::Matrix4x4& worldMatrix,
    Math::Vector3& outMin,
    Math::Vector3& outMax) noexcept
{
    outMin = Math::Vector3(
        std::numeric_limits<float>::max(),
        std::numeric_limits<float>::max(),
        std::numeric_limits<float>::max());
    outMax = Math::Vector3(
        -std::numeric_limits<float>::max(),
        -std::numeric_limits<float>::max(),
        -std::numeric_limits<float>::max());
    for (uint32_t i = 0; i < 8; ++i)
    {
        const Math::Vector3 corner(
            (i & 1u) ? localMax.X : localMin.X,
            (i & 2u) ? localMax.Y : localMin.Y,
            (i & 4u) ? localMax.Z : localMin.Z);
        const Math::Vector3 world = worldMatrix.TransformPoint(corner);
        outMin.X = std::min(outMin.X, world.X);
        outMin.Y = std::min(outMin.Y, world.Y);
        outMin.Z = std::min(outMin.Z, world.Z);
        outMax.X = std::max(outMax.X, world.X);
        outMax.Y = std::max(outMax.Y, world.Y);
        outMax.Z = std::max(outMax.Z, world.Z);
    }
}

float GizmoWorldLength(
    const Renderer::Camera& camera,
    const Math::Vector3& pivot) noexcept
{
    return std::clamp((camera.Position - pivot).Length() * 0.12f, 0.15f, 4.0f);
}

} // namespace

void EditorState::PushLog(
    LogLevel level, std::string_view category, std::string_view message)
{
    if (m_console.size() >= kMaxConsoleEntries)
    {
        m_console.erase(m_console.begin(), m_console.begin() + 64);
    }
    m_console.push_back(ConsoleEntry{
        level, std::string(category), std::string(message) });
}

std::vector<AssetEntry> EditorState::EnumerateAssets(
    const std::filesystem::path& contentRoot)
{
    std::vector<AssetEntry> result;
    if (!std::filesystem::is_directory(contentRoot))
    {
        return result;
    }
    std::error_code ec;
    for (const auto& entry : std::filesystem::recursive_directory_iterator(
             contentRoot, std::filesystem::directory_options::skip_permission_denied, ec))
    {
        if (!entry.is_regular_file(ec))
        {
            continue;
        }
        const std::string ext = entry.path().extension().string();
        const bool isScene = (ext == ".json" &&
            entry.path().filename().string().find(".scene.json") != std::string::npos);
        if (!isScene && ext != ".gltf" && ext != ".glb" && ext != ".png" &&
            ext != ".jpg" && ext != ".jpeg" && ext != ".dds" && ext != ".wav")
        {
            continue;
        }
        const std::string relative =
            std::filesystem::relative(entry.path(), contentRoot, ec).generic_string();
        if (!relative.empty())
        {
            result.push_back(AssetEntry{ relative, ext, isScene });
        }
    }
    std::sort(result.begin(), result.end(),
        [](const AssetEntry& a, const AssetEntry& b) { return a.RelativePath < b.RelativePath; });
    return result;
}

Scene::Entity EditorState::CreateEntity(
    Scene::World& world, std::string name, Resource::AssetId meshAsset)
{
    Scene::Entity entity = world.CreateEntity(std::move(name));
    world.AddComponent<Scene::TransformComponent>(entity.GetId());
    if (meshAsset.IsValid())
    {
        auto& renderer = world.AddComponent<Scene::MeshRendererComponent>(entity.GetId());
        renderer.MeshAsset = meshAsset;
    }
    return entity;
}

bool EditorState::DeleteEntity(Scene::World& world, Scene::EntityId id)
{
    return world.DestroyEntity(id);
}

Math::Vector3 EditorState::ProjectToScreen(
    const Math::Vector3& worldPos, const Renderer::Camera& camera,
    float width, float height) noexcept
{
    const Math::Vector4 clip = Math::Vector4(worldPos, 1.0f) * camera.GetViewProjectionMatrix();
    if (std::abs(clip.W) < 1e-6f)
    {
        return { -1.0f, -1.0f, -1.0f };
    }
    const float ndcX = clip.X / clip.W;
    const float ndcY = clip.Y / clip.W;
    const float ndcZ = clip.Z / clip.W;
    return {
        (ndcX * 0.5f + 0.5f) * width,
        (0.5f - ndcY * 0.5f) * height,
        ndcZ
    };
}

bool EditorState::ScreenRay(
    const Renderer::Camera& camera, float x, float y,
    float width, float height,
    Math::Vector3& origin, Math::Vector3& direction) noexcept
{
    if (width <= 0.0f || height <= 0.0f)
    {
        return false;
    }
    const Math::Matrix4x4 inverseVP = camera.GetViewProjectionMatrix().Invert();
    const float ndcX = (x / width) * 2.0f - 1.0f;
    const float ndcY = 1.0f - (y / height) * 2.0f;
    const Math::Vector4 nearClip = Math::Vector4(ndcX, ndcY, 0.0f, 1.0f) * inverseVP;
    const Math::Vector4 farClip = Math::Vector4(ndcX, ndcY, 1.0f, 1.0f) * inverseVP;
    if (std::abs(nearClip.W) < 1e-6f || std::abs(farClip.W) < 1e-6f)
    {
        return false;
    }
    const Math::Vector3 nearPoint = nearClip.XYZ() / nearClip.W;
    const Math::Vector3 farPoint = farClip.XYZ() / farClip.W;
    direction = (farPoint - nearPoint).Normalize();
    origin = nearPoint;
    return direction.LengthSquared() > 0.5f;
}

bool EditorState::PickEntity(
    Scene::World& world,
    const Renderer::Camera& camera,
    float x, float y, float width, float height,
    const BoundsLookup& boundsLookup,
    Scene::EntityId& outEntity)
{
    world.UpdateTransforms();
    Math::Vector3 rayOrigin, rayDir;
    if (!ScreenRay(camera, x, y, width, height, rayOrigin, rayDir) || !boundsLookup)
    {
        return false;
    }

    float bestDistance = std::numeric_limits<float>::max();
    bool found = false;
    world.ForEachEntityId([&](Scene::EntityId id)
    {
        const auto* transform = world.GetComponent<Scene::TransformComponent>(id);
        const auto* meshRenderer = world.GetComponent<Scene::MeshRendererComponent>(id);
        if (!transform || !meshRenderer || !meshRenderer->Visible ||
            !meshRenderer->MeshAsset.IsValid())
        {
            return;
        }
        Math::Vector3 localMin, localMax;
        if (!boundsLookup(meshRenderer->MeshAsset, localMin, localMax))
        {
            return;
        }
        Math::Vector3 boxMin, boxMax;
        WorldAabb(localMin, localMax, transform->WorldMatrix, boxMin, boxMax);
        float distance = 0.0f;
        if (IntersectRayAabb(rayOrigin, rayDir, boxMin, boxMax, distance) &&
            distance < bestDistance)
        {
            bestDistance = distance;
            outEntity = id;
            found = true;
        }
    });
    return found;
}

bool EditorState::GetGizmoHandleScreenPos(
    Scene::World& world,
    const Renderer::Camera& camera,
    Scene::EntityId entity,
    GizmoAxis axis,
    float width, float height,
    Math::Vector3& originScreen,
    Math::Vector3& handleScreen)
{
    world.UpdateTransforms();
    const auto* transform = world.GetComponent<Scene::TransformComponent>(entity);
    if (!transform || axis == GizmoAxis::None)
    {
        return false;
    }
    const Math::Matrix4x4& wm = transform->WorldMatrix;
    const Math::Vector3 pivot(wm.At(3, 0), wm.At(3, 1), wm.At(3, 2));
    const Math::Vector3 axisWorld = wm.TransformDirection(AxisVector(axis)).Normalize();
    if (axisWorld.LengthSquared() < 0.5f)
    {
        return false;
    }
    originScreen = ProjectToScreen(pivot, camera, width, height);
    handleScreen = ProjectToScreen(
        pivot + axisWorld * GizmoWorldLength(camera, pivot), camera, width, height);
    return originScreen.Z >= -1.0f && originScreen.Z <= 1.0f;
}

GizmoAxis EditorState::HitTestGizmo(
    Scene::World& world,
    const Renderer::Camera& camera,
    Scene::EntityId entity,
    float x, float y, float width, float height,
    float handleRadius)
{
    float bestDistance = handleRadius;
    GizmoAxis bestAxis = GizmoAxis::None;
    for (GizmoAxis axis : { GizmoAxis::X, GizmoAxis::Y, GizmoAxis::Z })
    {
        Math::Vector3 originScreen, handleScreen;
        if (!GetGizmoHandleScreenPos(
                world, camera, entity, axis, width, height, originScreen, handleScreen))
        {
            continue;
        }
        const float dx = handleScreen.X - x;
        const float dy = handleScreen.Y - y;
        const float distance = std::sqrt(dx * dx + dy * dy);
        if (distance <= bestDistance)
        {
            bestDistance = distance;
            bestAxis = axis;
        }
    }
    return bestAxis;
}

bool EditorState::BeginGizmoDrag(
    Scene::World& world,
    const Renderer::Camera& camera,
    Scene::EntityId entity,
    GizmoAxis axis,
    GizmoMode mode,
    float x, float y, float width, float height,
    GizmoDragState& outDrag)
{
    const auto* transform = world.GetComponent<Scene::TransformComponent>(entity);
    if (!transform || axis == GizmoAxis::None)
    {
        return false;
    }
    Math::Vector3 originScreen, handleScreen;
    if (!GetGizmoHandleScreenPos(
            world, camera, entity, axis, width, height, originScreen, handleScreen))
    {
        return false;
    }
    const float sx = handleScreen.X - originScreen.X;
    const float sy = handleScreen.Y - originScreen.Y;
    const float screenLength = std::sqrt(sx * sx + sy * sy);
    if (screenLength < 1.0f)
    {
        return false;
    }

    const Math::Matrix4x4& wm = transform->WorldMatrix;
    const Math::Vector3 pivot(wm.At(3, 0), wm.At(3, 1), wm.At(3, 2));
    outDrag = GizmoDragState{};
    outDrag.Entity = entity;
    outDrag.Axis = axis;
    outDrag.Mode = mode;
    outDrag.StartX = x;
    outDrag.StartY = y;
    outDrag.ScreenAxisX = sx / screenLength;
    outDrag.ScreenAxisY = sy / screenLength;
    outDrag.WorldPerPixel = GizmoWorldLength(camera, pivot) / screenLength;
    outDrag.WorldAxis = wm.TransformDirection(AxisVector(axis)).Normalize();
    outDrag.StartPosition = transform->Position;
    outDrag.StartRotation = transform->Rotation;
    outDrag.StartScale = transform->Scale;

    const Scene::EntityId parent = world.GetParent(entity);
    if (parent.IsValid())
    {
        const auto* parentTransform = world.GetComponent<Scene::TransformComponent>(parent);
        if (parentTransform)
        {
            outDrag.ParentInverse = parentTransform->WorldMatrix.Invert();
        }
    }
    return true;
}

void EditorState::ApplyGizmoDrag(
    Scene::World& world, const GizmoDragState& drag, float x, float y)
{
    auto* transform = world.GetComponent<Scene::TransformComponent>(drag.Entity);
    if (!transform || drag.Axis == GizmoAxis::None)
    {
        return;
    }
    const float pixels =
        (x - drag.StartX) * drag.ScreenAxisX + (y - drag.StartY) * drag.ScreenAxisY;
    const uint32_t axisIndex = AxisIndex(drag.Axis);

    switch (drag.Mode)
    {
    case GizmoMode::Translate:
    {
        const Math::Vector3 worldDelta = drag.WorldAxis * (pixels * drag.WorldPerPixel);
        const Math::Vector3 localDelta = drag.ParentInverse.TransformDirection(worldDelta);
        transform->Position = drag.StartPosition + localDelta;
        break;
    }
    case GizmoMode::Rotate:
        transform->Rotation[axisIndex] = drag.StartRotation[axisIndex] + pixels * 0.01f;
        break;
    case GizmoMode::Scale:
        transform->Scale[axisIndex] = std::max(
            0.01f, drag.StartScale[axisIndex] + pixels * 0.01f);
        break;
    }

    transform->UseCustomLocalMatrix = false;
    transform->RefreshLocal();
    transform->MarkDirty();
}

} // namespace Aether::Editor
