#pragma once

#include <filesystem>
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

#include "Editor/Tools/EnvironmentToolset.h"
#include "Editor/UI/AssetOperations.h"
#include "Editor/UI/AssetThumbnailCache.h"
#include "Editor/UI/EditorCommandStack.h"
#include "Editor/UI/EditorState.h"
#include "Platform/Windows/FileDialog/Win32FileDialog.h"
#include "Renderer/Scene/Camera.h"
#include "Renderer/Scene/SceneRenderer.h"
#include "Resource/Asset/AssetManager.h"
#include "Scene/World.h"

struct ImDrawList;
struct ImTextureData;
struct ImTextureRef;

namespace Aether::Editor
{

// ImGui-based Editor UI: menu/toolbar, Scene Hierarchy, Inspector (+ Material
// Editor), Asset Browser, Console, Viewport overlay and Transform Gizmo.
// The UI is opt-in for AetherEditor; Runtime and all existing tests are
// unaffected.
class EditorUI
{
public:
    struct Callbacks
    {
        std::function<bool(const std::filesystem::path&)> LoadScene;
        std::function<bool(const std::filesystem::path&)> SaveScene;
        std::function<void()> RebuildSystems;
        EditorState::BoundsLookup GetBounds;
        void* OwnerWindowHandle = nullptr;
    };

    EditorUI(
        EditorState& state,
        Scene::World& world,
        Resource::AssetManager& assets,
        Renderer::SceneRenderer& sceneRenderer,
        Renderer::Camera& camera,
        Input::WindowsInput& input,
        std::filesystem::path contentRoot,
        Callbacks callbacks);
    ~EditorUI();

    // Draws all panels and the viewport gizmo. Call once per frame after
    // ImGuiRenderer::NewFrame().
    void Draw(float deltaTime, float fps);

    // Processes viewport picking/gizmo dragging. Returns true when the editor
    // consumed the mouse so camera input should be suppressed this frame.
    bool HandleViewportInput();

    bool IsMouseOverViewport() const noexcept;

    // Handles a dropped asset path from the Asset Browser or OS drag/drop.
    // Returns true when the asset was imported, instantiated or opened.
    bool HandleAssetDrop(std::string_view relativePath);

    EditorCommandStack& GetCommandStack() noexcept { return m_commands; }
    AssetThumbnailCache& GetThumbnailCache() noexcept { return m_thumbnails; }
    void SetEnvironmentToolset(EnvironmentToolset* tools) noexcept { m_tools = tools; }
    EnvironmentToolset* GetEnvironmentToolset() const noexcept { return m_tools; }

private:
    struct ViewportRect
    {
        float MinX = 0.0f, MinY = 0.0f, MaxX = 0.0f, MaxY = 0.0f;
        float Width() const noexcept { return MaxX - MinX; }
        float Height() const noexcept { return MaxY - MinY; }
    };

    float UiScale() const noexcept;
    ViewportRect GetViewportRect() const noexcept;
    void DrawToolbar(float fps);
    void DrawHierarchy();
    void DrawInspector();
    void DrawMaterialSection(Resource::AssetId materialAsset);
    void DrawAssetBrowser();
    void DrawConsole();
    void DrawPerformance(const ViewportRect& viewport);
    void DrawViewportGizmo(const ViewportRect& viewport);
    void DrawViewportGrid(const ViewportRect& viewport, ImDrawList* drawList);
    void DrawEnvironmentTools();
    void DrawBrushCursor(const ViewportRect& viewport);
    bool BrushWorldHit(float vx, float vy, const ViewportRect& viewport,
        Math::Vector3& outHit) const;
    ImTextureRef GetThumbnailTexture(const std::filesystem::path& path);

    EditorState& m_state;
    Scene::World& m_world;
    Resource::AssetManager& m_assets;
    Renderer::SceneRenderer& m_sceneRenderer;
    Renderer::Camera& m_camera;
    Input::WindowsInput& m_input;
    std::filesystem::path m_contentRoot;
    Callbacks m_callbacks;

    EditorCommandStack m_commands;
    EnvironmentToolset* m_tools = nullptr;
    TrackedEntityId m_entityIdSlot =
        std::make_shared<Scene::EntityId>(Scene::EntityId::Invalid());
    AssetThumbnailCache m_thumbnails;
    std::unordered_map<std::string, ImTextureData*> m_gpuThumbnails;

    std::vector<AssetEntry> m_assetEntries;
    bool m_assetsDirty = true;
    std::string m_selectedAsset;
    std::string m_saveAsPath;
    bool m_showSaveAs = false;
    bool m_showRename = false;
    bool m_showDeleteConfirm = false;
    bool m_showPrefabName = false;
    char m_renameBuffer[128]{};
    char m_prefabNameBuffer[128]{};
    bool m_editTransformBeforeValid = false;
    EntityTransformSnapshot m_editTransformBefore;
    GizmoDragState m_drag;
    bool m_toolClickConsumed = false;
    bool m_hasBrushHit = false;
    Math::Vector3 m_lastBrushHit{};
};

} // namespace Aether::Editor
