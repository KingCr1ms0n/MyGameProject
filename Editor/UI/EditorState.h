#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "Core/Logging/Log.h"
#include "Core/Math/Matrix4x4.h"
#include "Core/Math/Vector3.h"
#include "Renderer/Geometry/Mesh.h"
#include "Renderer/Scene/Camera.h"
#include "Resource/Asset/AssetId.h"
#include "Scene/Entity.h"
#include "Scene/EntityId.h"
#include "Scene/World.h"

namespace Aether::Editor
{

enum class GizmoMode : uint8_t
{
    Translate,
    Rotate,
    Scale
};

enum class GizmoAxis : uint8_t
{
    None,
    X,
    Y,
    Z
};

struct ConsoleEntry
{
    LogLevel Level = LogLevel::Info;
    std::string Category;
    std::string Message;
};

struct AssetEntry
{
    std::string RelativePath;
    std::string Extension;
    bool IsScene = false;
};

// Snapshot captured when a gizmo handle drag begins, so subsequent motion is
// computed from the original transform rather than accumulating errors.
struct GizmoDragState
{
    Scene::EntityId Entity = Scene::EntityId::Invalid();
    GizmoAxis Axis = GizmoAxis::None;
    GizmoMode Mode = GizmoMode::Translate;
    float StartX = 0.0f;
    float StartY = 0.0f;
    float ScreenAxisX = 0.0f;
    float ScreenAxisY = 0.0f;
    float WorldPerPixel = 0.0f;
    Math::Vector3 WorldAxis{ 1.0f, 0.0f, 0.0f };
    Math::Matrix4x4 ParentInverse = Math::Matrix4x4::Identity();
    Math::Vector3 StartPosition{};
    Math::Vector3 StartRotation{};
    Math::Vector3 StartScale = Math::Vector3::One();
};

// CPU-only Editor state and interaction logic. Contains no ImGui/D3D12
// dependency so selection, picking, gizmo and console behavior are testable.
class EditorState
{
public:
    static constexpr std::size_t kMaxConsoleEntries = 512;

    Scene::EntityId Selected = Scene::EntityId::Invalid();
    GizmoMode Mode = GizmoMode::Translate;
    bool Playing = false;
    bool ShowHierarchy = true;
    bool ShowInspector = true;
    bool ShowAssetBrowser = true;
    bool ShowConsole = true;
    bool ShowPerformance = false;
    bool ShowEnvironmentTools = true;
    std::string ScenePath;

    void PushLog(LogLevel level, std::string_view category, std::string_view message);
    void ClearConsole() { m_console.clear(); }
    const std::vector<ConsoleEntry>& GetConsole() const noexcept { return m_console; }

    static std::vector<AssetEntry> EnumerateAssets(const std::filesystem::path& contentRoot);
    static Scene::Entity CreateEntity(
        Scene::World& world, std::string name, Resource::AssetId meshAsset = {});
    static bool DeleteEntity(Scene::World& world, Scene::EntityId id);

    // Perspective projection from world space to viewport pixel coordinates.
    static Math::Vector3 ProjectToScreen(
        const Math::Vector3& worldPos, const Renderer::Camera& camera,
        float width, float height) noexcept;

    // Builds a world-space ray from viewport pixel coordinates.
    static bool ScreenRay(
        const Renderer::Camera& camera, float x, float y,
        float width, float height,
        Math::Vector3& origin, Math::Vector3& direction) noexcept;

    // Picks the nearest visible entity whose local AABB intersects the ray.
    // boundsLookup resolves an entity's MeshRendererComponent::MeshAsset into
    // local-space min/max bounds (decoupled from GPU mesh ownership).
    using BoundsLookup = std::function<bool(
        Resource::AssetId, Math::Vector3& outMin, Math::Vector3& outMax)>;
    static bool PickEntity(
        Scene::World& world,
        const Renderer::Camera& camera,
        float x, float y, float width, float height,
        const BoundsLookup& boundsLookup,
        Scene::EntityId& outEntity);

    // Computes the screen-space handle position for a selected entity's axis.
    static bool GetGizmoHandleScreenPos(
        Scene::World& world,
        const Renderer::Camera& camera,
        Scene::EntityId entity,
        GizmoAxis axis,
        float width, float height,
        Math::Vector3& originScreen,
        Math::Vector3& handleScreen);

    static GizmoAxis HitTestGizmo(
        Scene::World& world,
        const Renderer::Camera& camera,
        Scene::EntityId entity,
        float x, float y, float width, float height,
        float handleRadius = 12.0f);

    static bool BeginGizmoDrag(
        Scene::World& world,
        const Renderer::Camera& camera,
        Scene::EntityId entity,
        GizmoAxis axis,
        GizmoMode mode,
        float x, float y, float width, float height,
        GizmoDragState& outDrag);

    static void ApplyGizmoDrag(
        Scene::World& world, const GizmoDragState& drag,
        float x, float y);

private:
    std::vector<ConsoleEntry> m_console;
};

} // namespace Aether::Editor
