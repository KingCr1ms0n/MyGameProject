#pragma once

#include <filesystem>
#include <functional>
#include <string>
#include <vector>

#include "Editor/UI/EditorState.h"
#include "Renderer/Scene/Camera.h"
#include "Renderer/Scene/SceneRenderer.h"
#include "Resource/Asset/AssetManager.h"
#include "Scene/World.h"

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

    // Draws all panels and the viewport gizmo. Call once per frame after
    // ImGuiRenderer::NewFrame().
    void Draw(float deltaTime, float fps);

    // Processes viewport picking/gizmo dragging. Returns true when the editor
    // consumed the mouse so camera input should be suppressed this frame.
    bool HandleViewportInput();

    bool IsMouseOverViewport() const noexcept;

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

    EditorState& m_state;
    Scene::World& m_world;
    Resource::AssetManager& m_assets;
    Renderer::SceneRenderer& m_sceneRenderer;
    Renderer::Camera& m_camera;
    Input::WindowsInput& m_input;
    std::filesystem::path m_contentRoot;
    Callbacks m_callbacks;

    std::vector<AssetEntry> m_assetEntries;
    bool m_assetsDirty = true;
    std::string m_selectedAsset;
    std::string m_saveAsPath;
    bool m_showSaveAs = false;
    GizmoDragState m_drag;
};

} // namespace Aether::Editor
