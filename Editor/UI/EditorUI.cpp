#include "Editor/UI/EditorUI.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <iomanip>
#include <sstream>
#include <utility>

#include "Core/Logging/Log.h"
#include "Core/Math/MathUtils.h"
#include "Core/Profiling/PerformanceStats.h"
#include "Editor/Tools/EnvironmentBrush.h"
#include "Scene/Component/AnimationComponent.h"
#include "Scene/Component/AudioListenerComponent.h"
#include "Scene/Component/AudioSourceComponent.h"
#include "Scene/Component/CameraComponent.h"
#include "Scene/Component/LightComponent.h"
#include "Scene/Component/MeshRendererComponent.h"
#include "Scene/Component/PhysicsComponent.h"
#include "Scene/Component/TransformComponent.h"
#include "Scene/Serialization/SceneSerializer.h"
#include "imgui.h"

// ImGui 1.92.2b implements these experimental user-texture hooks in imgui.cpp
// but does not declare them in imgui.h. Declaring them here lets custom GPU
// thumbnails participate in ImGui's per-frame PlatformIO.Textures rebuild.
namespace ImGui
{
void RegisterUserTexture(ImTextureData* tex);
void UnregisterUserTexture(ImTextureData* tex);
}

namespace Aether::Editor
{

namespace
{

constexpr float kToolbarHeight = 34.0f;
constexpr float kHierarchyWidth = 280.0f;
constexpr float kInspectorWidth = 320.0f;
constexpr float kBottomHeight = 220.0f;

const char* GizmoModeName(GizmoMode mode) noexcept
{
    switch (mode)
    {
    case GizmoMode::Translate: return "Translate";
    case GizmoMode::Rotate: return "Rotate";
    case GizmoMode::Scale: return "Scale";
    default: return "Translate";
    }
}

ImU32 AxisColor(GizmoAxis axis) noexcept
{
    switch (axis)
    {
    case GizmoAxis::X: return IM_COL32(235, 80, 80, 255);
    case GizmoAxis::Y: return IM_COL32(90, 220, 110, 255);
    case GizmoAxis::Z: return IM_COL32(90, 150, 245, 255);
    default: return IM_COL32(255, 255, 255, 255);
    }
}

void DrawEntityNode(
    Scene::World& world,
    Scene::Entity entity,
    Scene::EntityId selected,
    Scene::EntityId& outSelected,
    bool& outDeleteRequested)
{
    const char* name = world.GetEntityName(entity.GetId()).c_str();
    ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_Leaf |
                               ImGuiTreeNodeFlags_NoTreePushOnOpen |
                               ImGuiTreeNodeFlags_SpanFullWidth;
    if (entity.GetId() == selected)
    {
        flags |= ImGuiTreeNodeFlags_Selected;
    }
    ImGui::TreeNodeEx(name, flags);
    if (ImGui::IsItemClicked(ImGuiMouseButton_Left))
    {
        outSelected = entity.GetId();
        AETHER_LOG_INFO("EditorUI", "Selected entity: ", name);
    }
    if (ImGui::BeginPopupContextItem())
    {
        if (ImGui::MenuItem("Select")) outSelected = entity.GetId();
        if (ImGui::MenuItem("Delete"))
        {
            outSelected = entity.GetId();
            outDeleteRequested = true;
        }
        ImGui::EndPopup();
    }
}

} // namespace

EditorUI::EditorUI(
    EditorState& state,
    Scene::World& world,
    Resource::AssetManager& assets,
    Renderer::SceneRenderer& sceneRenderer,
    Renderer::Camera& camera,
    Input::WindowsInput& input,
    std::filesystem::path contentRoot,
    Callbacks callbacks)
    : m_state(state),
      m_world(world),
      m_assets(assets),
      m_sceneRenderer(sceneRenderer),
      m_camera(camera),
      m_input(input),
      m_contentRoot(std::move(contentRoot)),
      m_callbacks(std::move(callbacks))
{
}

EditorUI::~EditorUI()
{
    // Unregister custom user textures while the ImGui context is still alive.
    // EditorApp declares m_imgui before m_ui, so this destructor runs first.
    for (auto& [key, tex] : m_gpuThumbnails)
    {
        (void)key;
        if (!tex)
        {
            continue;
        }
        ImGui::UnregisterUserTexture(tex);
        IM_DELETE(tex);
    }
    m_gpuThumbnails.clear();
}

float EditorUI::UiScale() const noexcept
{
    return std::clamp(ImGui::GetIO().DisplaySize.y / 900.0f, 1.0f, 1.6f);
}

EditorUI::ViewportRect EditorUI::GetViewportRect() const noexcept
{
    const ImGuiIO& io = ImGui::GetIO();
    const float s = UiScale();
    const float w = io.DisplaySize.x;
    const float h = io.DisplaySize.y;
    const float top = (ImGui::GetFrameHeight() + kToolbarHeight) * s;
    const float bottom = m_state.ShowConsole ? kBottomHeight * s : 0.0f;
    const float left = m_state.ShowHierarchy ? kHierarchyWidth * s : 0.0f;
    const float right = m_state.ShowInspector ? kInspectorWidth * s : 0.0f;
    return ViewportRect{ left, top, std::max(left + 1.0f, w - right),
                         std::max(top + 1.0f, h - bottom) };
}

bool EditorUI::IsMouseOverViewport() const noexcept
{
    const ViewportRect vp = GetViewportRect();
    const float mx = static_cast<float>(m_input.GetMouseX());
    const float my = static_cast<float>(m_input.GetMouseY());
    return mx >= vp.MinX && mx <= vp.MaxX && my >= vp.MinY && my <= vp.MaxY;
}

bool EditorUI::HandleViewportInput()
{
    const ImGuiIO& io = ImGui::GetIO();
    const ViewportRect vp = GetViewportRect();
    if (io.WantCaptureMouse || !IsMouseOverViewport() ||
        vp.Width() < 80.0f || vp.Height() < 80.0f)
    {
        m_drag.Entity = Scene::EntityId::Invalid();
        return false;
    }
    const float mx = static_cast<float>(m_input.GetMouseX());
    const float my = static_cast<float>(m_input.GetMouseY());
    const float vx = mx - vp.MinX;
    const float vy = my - vp.MinY;

    if (m_tools && m_tools->GetActiveTool() != EnvironmentToolKind::Select &&
        !m_state.Playing)
    {
        Math::Vector3 hit;
        m_hasBrushHit = BrushWorldHit(vx, vy, vp, hit);
        if (m_hasBrushHit) m_lastBrushHit = hit;
        const EnvironmentToolKind tool = m_tools->GetActiveTool();
        const bool brushTool = tool == EnvironmentToolKind::TerrainSculpt ||
            tool == EnvironmentToolKind::TerrainPaint ||
            tool == EnvironmentToolKind::Vegetation;
        if (brushTool)
        {
            if (io.MouseDown[0] && m_hasBrushHit)
            {
                if (!m_tools->IsStroking())
                {
                    m_tools->BeginStroke(tool, hit.X, hit.Z);
                }
                else
                {
                    m_tools->ApplyStroke(hit.X, hit.Z);
                }
                return true;
            }
            if (m_tools->IsStroking())
            {
                m_tools->EndStroke();
                return true;
            }
        }
        else if (io.MouseDown[0] && m_hasBrushHit && !m_toolClickConsumed)
        {
            m_toolClickConsumed = true;
            auto& settings = m_tools->GetBrushSettings();
            if (tool == EnvironmentToolKind::Road)
            {
                const Math::Vector3 point{ hit.X, m_tools->GetDocument().Terrain.IsValid()
                    ? m_tools->GetDocument().Terrain.HeightAt(hit.X, hit.Z) : 0.0f, hit.Z };
                switch (settings.RoadMode)
                {
                case RoadEditMode::AddControlPoint:
                    m_tools->AddRoadControlPoint(point); break;
                case RoadEditMode::InsertControlPoint:
                    m_tools->InsertRoadControlPoint(settings.ControlPointIndex, point); break;
                case RoadEditMode::MoveControlPoint:
                    m_tools->MoveRoadControlPoint(settings.ControlPointIndex, point); break;
                case RoadEditMode::DeleteControlPoint:
                    m_tools->DeleteRoadControlPoint(settings.ControlPointIndex); break;
                default:
                    break;
                }
            }
            else if (tool == EnvironmentToolKind::Water)
            {
                const Math::Vector3 center{ hit.X, settings.WaterLevel, hit.Z };
                switch (settings.WaterMode)
                {
                case WaterEditMode::Place:
                    m_tools->PlaceWater(center, settings.WaterRadius, settings.WaterLevel);
                    break;
                case WaterEditMode::Remove:
                    if (!m_tools->GetDocument().Waters.empty())
                    {
                        m_tools->RemoveWater(m_tools->GetDocument().Waters.back().Id);
                    }
                    break;
                case WaterEditMode::SetLevel:
                    m_tools->SetWaterLevel(settings.WaterLevel);
                    break;
                default:
                    break;
                }
            }
            else if (tool == EnvironmentToolKind::Actor)
            {
                static uint32_t s_actorCounter = 1u;
                const std::string name = "EnvActor_" + std::to_string(s_actorCounter++);
                const Math::Vector3 point{ hit.X, m_tools->GetDocument().Terrain.IsValid()
                    ? m_tools->GetDocument().Terrain.HeightAt(hit.X, hit.Z) : 0.0f, hit.Z };
                m_tools->PlaceActor(name, point, settings.ActorIsNpc, settings.ActorBehaviorTree);
            }
        }
        return true;
    }
    m_toolClickConsumed = false;
    m_hasBrushHit = false;

    if (io.MouseDown[0])
    {
        if (!m_drag.Entity.IsValid())
        {
            const GizmoAxis axis = m_state.Selected.IsValid()
                ? EditorState::HitTestGizmo(
                    m_world, m_camera, m_state.Selected, vx, vy, vp.Width(), vp.Height(),
                    12.0f * UiScale())
                : GizmoAxis::None;
            if (axis != GizmoAxis::None)
            {
                EditorState::BeginGizmoDrag(
                    m_world, m_camera, m_state.Selected, axis, m_state.Mode,
                    vx, vy, vp.Width(), vp.Height(), m_drag);
            }
            else
            {
                Scene::EntityId picked = Scene::EntityId::Invalid();
                if (m_callbacks.GetBounds &&
                    EditorState::PickEntity(
                        m_world, m_camera, vx, vy, vp.Width(), vp.Height(),
                        m_callbacks.GetBounds, picked))
                {
                    m_state.Selected = picked;
                }
                else
                {
                    m_state.Selected = Scene::EntityId::Invalid();
                }
            }
        }
        else
        {
            EditorState::ApplyGizmoDrag(m_world, m_drag, vx, vy);
        }
        return true;
    }

    m_drag.Entity = Scene::EntityId::Invalid();
    return false;
}

void EditorUI::Draw(float deltaTime, float fps)
{
    const ImGuiIO& io = ImGui::GetIO();
    static float s_lastLoggedW = 0.0f, s_lastLoggedH = 0.0f;
    if (io.DisplaySize.x != s_lastLoggedW || io.DisplaySize.y != s_lastLoggedH)
    {
        s_lastLoggedW = io.DisplaySize.x;
        s_lastLoggedH = io.DisplaySize.y;
        AETHER_LOG_INFO("EditorUI", "DisplaySize=", io.DisplaySize.x, "x", io.DisplaySize.y);
    }
    const float s = UiScale();
    const float menuHeight = ImGui::GetFrameHeight() * s;
    const ViewportRect vp = GetViewportRect();
    auto undoCommand = [this]()
    {
        if (m_tools) m_tools->Undo(); else m_commands.Undo();
    };
    auto redoCommand = [this]()
    {
        if (m_tools) m_tools->Redo(); else m_commands.Redo();
    };

    if (io.KeyCtrl)
    {
        if (ImGui::IsKeyPressed(ImGuiKey_Z))
        {
            if (io.KeyShift) redoCommand();
            else undoCommand();
        }
        else if (ImGui::IsKeyPressed(ImGuiKey_Y))
        {
            redoCommand();
        }
    }

    if (ImGui::BeginMainMenuBar())
    {
        if (ImGui::BeginMenu("File"))
        {
            if (ImGui::MenuItem("Save Scene", "Ctrl+S"))
            {
                if (!m_state.ScenePath.empty() && m_callbacks.SaveScene)
                {
                    m_callbacks.SaveScene(m_state.ScenePath);
                }
                else
                {
                    m_showSaveAs = true;
                }
            }
            if (ImGui::MenuItem("Save Scene As..."))
            {
                m_saveAsPath = m_state.ScenePath;
                if (m_callbacks.OwnerWindowHandle)
                {
                    const auto chosen = Platform::Win32FileDialog::SaveFile(
                        m_callbacks.OwnerWindowHandle, "Save Scene As",
                        { { "Aether Scene", "*.scene.json" } },
                        m_saveAsPath, m_contentRoot);
                    if (chosen && m_callbacks.SaveScene && m_callbacks.SaveScene(*chosen))
                    {
                        m_state.ScenePath = chosen->generic_string();
                    }
                }
                else
                {
                    m_showSaveAs = true;
                }
            }
            if (ImGui::MenuItem("Load Scene..."))
            {
                if (m_callbacks.OwnerWindowHandle)
                {
                    const auto chosen = Platform::Win32FileDialog::OpenFile(
                        m_callbacks.OwnerWindowHandle, "Load Scene",
                        { { "Aether Scene", "*.scene.json" } }, m_contentRoot);
                    if (chosen && m_callbacks.LoadScene)
                    {
                        m_callbacks.LoadScene(*chosen);
                    }
                }
                else if (m_callbacks.LoadScene)
                {
                    m_callbacks.LoadScene(m_contentRoot / "Scenes/ManorEstate.scene.json");
                }
            }
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Edit"))
        {
            if (ImGui::MenuItem("Undo", "Ctrl+Z", nullptr, m_commands.CanUndo()))
            {
                undoCommand();
            }
            if (ImGui::MenuItem("Redo", "Ctrl+Y", nullptr, m_commands.CanRedo()))
            {
                redoCommand();
            }
            ImGui::Separator();
            if (ImGui::MenuItem(m_state.Playing ? "Stop Play" : "Play"))
            {
                m_state.Playing = !m_state.Playing;
            }
            if (ImGui::MenuItem("Translate")) m_state.Mode = GizmoMode::Translate;
            if (ImGui::MenuItem("Rotate")) m_state.Mode = GizmoMode::Rotate;
            if (ImGui::MenuItem("Scale")) m_state.Mode = GizmoMode::Scale;
            if (ImGui::MenuItem("Deselect"))
            {
                m_state.Selected = Scene::EntityId::Invalid();
            }
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("View"))
        {
            ImGui::MenuItem("Scene Hierarchy", nullptr, &m_state.ShowHierarchy);
            ImGui::MenuItem("Inspector", nullptr, &m_state.ShowInspector);
            ImGui::MenuItem("Asset Browser", nullptr, &m_state.ShowAssetBrowser);
            ImGui::MenuItem("Console", nullptr, &m_state.ShowConsole);
            ImGui::MenuItem("Performance", nullptr, &m_state.ShowPerformance);
            ImGui::MenuItem("Environment Tools", nullptr, &m_state.ShowEnvironmentTools);
            ImGui::EndMenu();
        }
        ImGui::EndMainMenuBar();
    }

    ImGui::SetNextWindowPos(ImVec2(0.0f, menuHeight), ImGuiCond_Always);
    ImGui::SetNextWindowSize(ImVec2(io.DisplaySize.x, kToolbarHeight * s), ImGuiCond_Always);
    ImGui::Begin("##Toolbar", nullptr,
        ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
        ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse);
    if (ImGui::Button(m_state.Playing ? "Stop" : "Play", ImVec2(64.0f, 0.0f)))
    {
        m_state.Playing = !m_state.Playing;
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(!m_commands.CanUndo());
    if (ImGui::Button("Undo", ImVec2(52.0f, 0.0f))) undoCommand();
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(!m_commands.CanRedo());
    if (ImGui::Button("Redo", ImVec2(52.0f, 0.0f))) redoCommand();
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("Trans", ImVec2(56.0f, 0.0f))) m_state.Mode = GizmoMode::Translate;
    ImGui::SameLine();
    if (ImGui::Button("Rot", ImVec2(48.0f, 0.0f))) m_state.Mode = GizmoMode::Rotate;
    ImGui::SameLine();
    if (ImGui::Button("Scale", ImVec2(56.0f, 0.0f))) m_state.Mode = GizmoMode::Scale;
    if (m_tools)
    {
        const auto toolButton = [this](const char* label, EnvironmentToolKind kind)
        {
            ImGui::SameLine();
            const bool active = m_tools->GetActiveTool() == kind;
            if (active) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.16f, 0.42f, 0.68f, 1.0f));
            if (ImGui::Button(label, ImVec2(44.0f, 0.0f))) m_tools->SetActiveTool(kind);
            if (active) ImGui::PopStyleColor();
        };
        toolButton("Sel", EnvironmentToolKind::Select);
        toolButton("Sculpt", EnvironmentToolKind::TerrainSculpt);
        toolButton("Paint", EnvironmentToolKind::TerrainPaint);
        toolButton("Veg", EnvironmentToolKind::Vegetation);
        toolButton("Road", EnvironmentToolKind::Road);
        toolButton("Water", EnvironmentToolKind::Water);
        toolButton("Actor", EnvironmentToolKind::Actor);
    }
    ImGui::SameLine();
    ImGui::TextDisabled("| %s |", GizmoModeName(m_state.Mode));
    ImGui::SameLine();
    ImGui::Text("FPS %.1f  Frame %.2f ms  Entities %zu",
        fps, deltaTime * 1000.0f, m_world.GetEntityCount());
    if (m_state.ShowPerformance)
    {
        const auto snap = Profiling::GlobalPerformanceStats().GetSnapshot();
        char gpuText[32]{};
        if (snap.GpuFrameTimeMs > 0.0f)
        {
            std::snprintf(gpuText, sizeof(gpuText), "%.2f ms", snap.GpuFrameTimeMs);
        }
        else
        {
            std::snprintf(gpuText, sizeof(gpuText), "N/A");
        }
        ImGui::SameLine();
        ImGui::TextDisabled("| CPU %.2f ms  GPU %s  Draws %u  Tris %.1fK",
            snap.CpuFrameTimeMs, gpuText,
            snap.DrawCalls, static_cast<double>(snap.Triangles) / 1000.0);
    }
    ImGui::SameLine(0.0f, 20.0f);
    ImGui::Text("Viewport: drag RMB to look, LMB pick / gizmo, WASD/QE move");
    ImGui::End();

    if (m_state.ShowHierarchy)
    {
        DrawHierarchy();
    }
    if (m_state.ShowInspector)
    {
        DrawInspector();
    }
    if (m_state.ShowAssetBrowser)
    {
        DrawAssetBrowser();
    }
    if (m_state.ShowConsole)
    {
        DrawConsole();
    }
    if (m_state.ShowPerformance)
    {
        DrawPerformance(vp);
    }
    if (m_state.ShowEnvironmentTools && m_tools)
    {
        DrawEnvironmentTools();
    }

    DrawViewportGizmo(vp);
    if (m_state.ShowEnvironmentTools && m_tools)
    {
        DrawBrushCursor(vp);
    }

    static char saveAsBuffer[512]{};
    if (m_showSaveAs)
    {
        std::snprintf(saveAsBuffer, sizeof(saveAsBuffer), "%s", m_saveAsPath.c_str());
        ImGui::OpenPopup("Save Scene As");
        m_showSaveAs = false;
    }
    if (ImGui::BeginPopupModal("Save Scene As", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
    {
        ImGui::InputText("Path", saveAsBuffer, sizeof(saveAsBuffer));
        if (ImGui::Button("Save", ImVec2(120.0f, 0.0f)))
        {
            const std::string path = saveAsBuffer;
            if (m_callbacks.SaveScene && m_callbacks.SaveScene(path))
            {
                m_state.ScenePath = path;
                ImGui::CloseCurrentPopup();
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel", ImVec2(120.0f, 0.0f)))
        {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
}

void EditorUI::DrawHierarchy()
{
    const ImGuiIO& io = ImGui::GetIO();
    const float s = UiScale();
    const float top = (ImGui::GetFrameHeight() + kToolbarHeight) * s;
    const float bottom = m_state.ShowAssetBrowser ? kBottomHeight * s : 0.0f;
    ImGui::SetNextWindowPos(ImVec2(0.0f, top), ImGuiCond_Always);
    ImGui::SetNextWindowSize(
        ImVec2(kHierarchyWidth * s, std::max(80.0f, io.DisplaySize.y - top - bottom)), ImGuiCond_Always);
    ImGui::Begin("Scene Hierarchy", nullptr,
        ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse);

    Scene::EntityId createdId = Scene::EntityId::Invalid();
    if (ImGui::Button("+ Empty Entity", ImVec2(-1.0f, 0.0f)))
    {
        m_commands.Execute(std::make_unique<CreateEntityCommand>(
            m_world, "New Entity", Resource::AssetId{}, &createdId, m_entityIdSlot));
    }
    if (ImGui::Button("+ Cube", ImVec2(-1.0f, 0.0f)))
    {
        m_commands.Execute(std::make_unique<CreateEntityCommand>(
            m_world, "New Cube",
            Renderer::SceneRenderer::BuiltinMeshId("cube"), &createdId, m_entityIdSlot));
    }
    if (createdId.IsValid())
    {
        m_state.Selected = createdId;
    }
    ImGui::Separator();

    bool deleteRequested = false;
    const auto entities = m_world.GetEntities();
    for (const Scene::Entity& entity : entities)
    {
        if (!m_world.GetParent(entity.GetId()).IsValid())
        {
            DrawEntityNode(m_world, entity, m_state.Selected, m_state.Selected, deleteRequested);
            for (const Scene::Entity& child : entities)
            {
                if (m_world.GetParent(child.GetId()) == entity.GetId())
                {
                    ImGui::Indent(14.0f);
                    DrawEntityNode(m_world, child, m_state.Selected, m_state.Selected, deleteRequested);
                    ImGui::Unindent(14.0f);
                }
            }
        }
    }
    if (deleteRequested && m_state.Selected.IsValid())
    {
        m_commands.Execute(std::make_unique<DeleteEntityCommand>(
            m_world, m_state.Selected, m_entityIdSlot));
        m_state.Selected = Scene::EntityId::Invalid();
    }
    if (ImGui::BeginDragDropTarget())
    {
        if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(
                std::string(kAssetDragPayloadType).c_str()))
        {
            std::string relativePath(
                static_cast<const char*>(payload->Data), payload->DataSize);
            HandleAssetDrop(relativePath);
        }
        ImGui::EndDragDropTarget();
    }
    ImGui::End();
}

void EditorUI::DrawInspector()
{
    const ImGuiIO& io = ImGui::GetIO();
    const float s = UiScale();
    const float top = (ImGui::GetFrameHeight() + kToolbarHeight) * s;
    const float bottom = m_state.ShowConsole ? kBottomHeight * s : 0.0f;
    ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x - kInspectorWidth * s, top), ImGuiCond_Always);
    ImGui::SetNextWindowSize(
        ImVec2(kInspectorWidth * s, std::max(80.0f, io.DisplaySize.y - top - bottom)), ImGuiCond_Always);
    ImGui::Begin("Inspector", nullptr,
        ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse);

    if (!m_state.Selected.IsValid() || !m_world.IsAlive(m_state.Selected))
    {
        ImGui::TextDisabled("Select an entity in the hierarchy or viewport.");
        ImGui::End();
        return;
    }

    char nameBuffer[256]{};
    const std::string& currentName = m_world.GetEntityName(m_state.Selected);
    std::snprintf(nameBuffer, sizeof(nameBuffer), "%s", currentName.c_str());
    if (ImGui::InputText("Name", nameBuffer, sizeof(nameBuffer),
            ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll))
    {
        const std::string nextName(nameBuffer);
        if (nextName != currentName)
        {
            m_commands.Execute(std::make_unique<SetEntityNameCommand>(
                m_world, m_state.Selected, currentName, nextName, m_entityIdSlot));
        }
    }
    ImGui::TextDisabled("ID: %u (gen %u)",
        m_state.Selected.GetIndex(), m_state.Selected.GetGeneration());
    ImGui::Separator();

    if (auto* transform = m_world.GetComponent<Scene::TransformComponent>(m_state.Selected))
    {
        if (ImGui::CollapsingHeader("Transform", ImGuiTreeNodeFlags_DefaultOpen))
        {
            if (transform->UseCustomLocalMatrix)
            {
                ImGui::TextWrapped("Custom local matrix (from animation/physics).");
                if (ImGui::Button("Reset to TRS"))
                {
                    transform->UseCustomLocalMatrix = false;
                    transform->RefreshLocal();
                }
            }
            else
            {
                auto captureBefore = [&]()
                {
                    if (!m_editTransformBeforeValid)
                    {
                        m_editTransformBefore = {
                            transform->Position, transform->Rotation, transform->Scale };
                        m_editTransformBeforeValid = true;
                    }
                };
                if (ImGui::InputFloat3("Position", &transform->Position.X, "%.3f"))
                {
                    captureBefore();
                }
                if (ImGui::IsItemActivated()) captureBefore();
                Math::Vector3 degrees = Math::Vector3(
                    Math::RadiansToDegrees(transform->Rotation.X),
                    Math::RadiansToDegrees(transform->Rotation.Y),
                    Math::RadiansToDegrees(transform->Rotation.Z));
                if (ImGui::InputFloat3("Rotation (deg)", &degrees.X, "%.1f"))
                {
                    captureBefore();
                    transform->Rotation = Math::Vector3(
                        Math::DegreesToRadians(degrees.X),
                        Math::DegreesToRadians(degrees.Y),
                        Math::DegreesToRadians(degrees.Z));
                }
                if (ImGui::IsItemActivated()) captureBefore();
                if (ImGui::InputFloat3("Scale", &transform->Scale.X, "%.3f"))
                {
                    captureBefore();
                }
                if (ImGui::IsItemActivated()) captureBefore();
                transform->RefreshLocal();
                transform->MarkDirty();
                const EntityTransformSnapshot current = {
                    transform->Position, transform->Rotation, transform->Scale };
                if (m_editTransformBeforeValid &&
                    (current.Position.X != m_editTransformBefore.Position.X ||
                     current.Position.Y != m_editTransformBefore.Position.Y ||
                     current.Position.Z != m_editTransformBefore.Position.Z ||
                     current.Rotation.X != m_editTransformBefore.Rotation.X ||
                     current.Rotation.Y != m_editTransformBefore.Rotation.Y ||
                     current.Rotation.Z != m_editTransformBefore.Rotation.Z ||
                     current.Scale.X != m_editTransformBefore.Scale.X ||
                     current.Scale.Y != m_editTransformBefore.Scale.Y ||
                     current.Scale.Z != m_editTransformBefore.Scale.Z))
                {
                    transform->Position = m_editTransformBefore.Position;
                    transform->Rotation = m_editTransformBefore.Rotation;
                    transform->Scale = m_editTransformBefore.Scale;
                    m_commands.Execute(std::make_unique<SetTransformCommand>(
                        m_world, m_state.Selected, m_editTransformBefore, current,
                        m_entityIdSlot));
                    m_editTransformBeforeValid = false;
                }
                if (m_editTransformBeforeValid &&
                    !ImGui::IsItemActive() && !ImGui::IsAnyItemActive())
                {
                    m_editTransformBeforeValid = false;
                }
            }
        }
    }

    if (auto* mesh = m_world.GetComponent<Scene::MeshRendererComponent>(m_state.Selected))
    {
        if (ImGui::CollapsingHeader("Mesh Renderer", ImGuiTreeNodeFlags_DefaultOpen))
        {
            ImGui::Checkbox("Visible", &mesh->Visible);
            ImGui::Checkbox("Cast Shadow", &mesh->CastShadow);
            ImGui::Checkbox("Receive Shadow", &mesh->ReceiveShadow);
            ImGui::InputInt("Submesh", &mesh->SubmeshIndex);
            ImGui::TextDisabled("Mesh: %s", mesh->MeshAsset.ToString().c_str());
            ImGui::TextDisabled("Material: %s", mesh->MaterialAsset.ToString().c_str());
            static const char* kBuiltinNames[] = { "cube", "sphere", "plane", "triangle" };
            if (ImGui::BeginCombo("Built-in Mesh", "Assign..."))
            {
                for (const char* name : kBuiltinNames)
                {
                    if (ImGui::Selectable(name))
                    {
                        mesh->MeshAsset = Renderer::SceneRenderer::BuiltinMeshId(name);
                    }
                }
                ImGui::EndCombo();
            }
            ImGui::SeparatorText("Material Editor");
            DrawMaterialSection(mesh->MaterialAsset);
        }
    }

    if (auto* light = m_world.GetComponent<Scene::LightComponent>(m_state.Selected))
    {
        if (ImGui::CollapsingHeader("Light"))
        {
            static const char* kTypes[] = { "Directional", "Point", "Spot" };
            int type = static_cast<int>(light->LightType);
            if (ImGui::Combo("Type", &type, kTypes, 3))
            {
                light->LightType = static_cast<Scene::LightComponent::Type>(type);
            }
            ImGui::ColorEdit3("Color", &light->Color.X);
            ImGui::DragFloat("Intensity", &light->Intensity, 0.05f, 0.0f, 50.0f);
            ImGui::DragFloat("Range", &light->Range, 0.1f, 0.0f, 500.0f);
            ImGui::Checkbox("Cast Shadow", &light->CastShadow);
        }
    }

    if (auto* camera = m_world.GetComponent<Scene::CameraComponent>(m_state.Selected))
    {
        if (ImGui::CollapsingHeader("Camera"))
        {
            ImGui::Checkbox("Active", &camera->Active);
            float fovDeg = Math::RadiansToDegrees(camera->FieldOfViewY);
            if (ImGui::SliderFloat("FOV Y", &fovDeg, 20.0f, 120.0f))
            {
                camera->FieldOfViewY = Math::DegreesToRadians(fovDeg);
            }
            ImGui::DragFloat("Near", &camera->NearPlane, 0.01f, 0.001f, 50.0f);
            ImGui::DragFloat("Far", &camera->FarPlane, 1.0f, 10.0f, 5000.0f);
        }
    }

    if (auto* physics = m_world.GetComponent<Scene::PhysicsComponent>(m_state.Selected))
    {
        if (ImGui::CollapsingHeader("Physics"))
        {
            ImGui::Checkbox("Enabled", &physics->Enabled);
            ImGui::Checkbox("Sensor", &physics->IsSensor);
            ImGui::DragFloat3("Half Extents", &physics->HalfExtents.X, 0.05f, 0.01f, 50.0f);
            ImGui::DragFloat("Mass", &physics->Mass, 0.1f, 0.01f, 1000.0f);
            ImGui::DragFloat("Friction", &physics->Friction, 0.01f, 0.0f, 2.0f);
        }
    }

    if (auto* animation = m_world.GetComponent<Scene::AnimationComponent>(m_state.Selected))
    {
        if (ImGui::CollapsingHeader("Animation"))
        {
            ImGui::Checkbox("Enabled", &animation->Enabled);
            ImGui::Checkbox("Loop", &animation->Loop);
            ImGui::DragFloat("Speed", &animation->Speed, 0.05f, 0.0f, 4.0f);
            ImGui::TextDisabled("Skeleton: %s", animation->SkeletonPath.c_str());
            ImGui::TextDisabled("Clips: %zu", animation->ClipPaths.size());
        }
    }

    if (auto* audio = m_world.GetComponent<Scene::AudioSourceComponent>(m_state.Selected))
    {
        if (ImGui::CollapsingHeader("Audio Source"))
        {
            ImGui::Checkbox("Enabled", &audio->Enabled);
            ImGui::Checkbox("Loop", &audio->Loop);
            ImGui::Checkbox("Spatialization", &audio->Spatialization);
            ImGui::SliderFloat("Volume", &audio->Volume, 0.0f, 2.0f);
            ImGui::TextDisabled("WAV: %s", audio->AudioPath.c_str());
        }
    }

    if (m_world.HasComponent<Scene::AudioListenerComponent>(m_state.Selected))
    {
        ImGui::TextDisabled("Audio Listener");
    }

    ImGui::End();
}

void EditorUI::DrawMaterialSection(Resource::AssetId materialAsset)
{
    const Renderer::PBRMaterial* material = m_sceneRenderer.GetMaterial(materialAsset);
    if (!material)
    {
        ImGui::TextDisabled("No uploaded PBR material for this asset.");
        return;
    }
    Renderer::PBRMaterialParams params = material->GetParameters();
    bool changed = false;
    changed |= ImGui::ColorEdit4("Base Color", &params.BaseColor.X);
    changed |= ImGui::SliderFloat("Metallic", &params.Metallic, 0.0f, 1.0f);
    changed |= ImGui::SliderFloat("Roughness", &params.Roughness, 0.0f, 1.0f);
    changed |= ImGui::SliderFloat("AO", &params.AmbientOcclusion, 0.0f, 1.0f);
    changed |= ImGui::SliderFloat("Normal Strength", &params.NormalStrength, 0.0f, 2.0f);
    changed |= ImGui::SliderFloat("Emissive", &params.EmissiveIntensity, 0.0f, 5.0f);
    ImGui::TextDisabled("BaseColor Map: %s / Normal Map: %s",
        material->HasBaseColorMap() ? "yes" : "no",
        material->HasNormalMap() ? "yes" : "no");
    if (changed)
    {
        m_sceneRenderer.UpdateMaterialParameters(materialAsset, params);
    }
}

ImTextureRef EditorUI::GetThumbnailTexture(const std::filesystem::path& path)
{
    const std::string key = path.generic_string();
    const auto it = m_gpuThumbnails.find(key);
    if (it != m_gpuThumbnails.end())
    {
        return it->second ? it->second->GetTexRef() : ImTextureRef{};
    }
    const AssetThumbnail* thumbnail = m_thumbnails.GetOrGenerate(path);
    if (!thumbnail || !thumbnail->Valid())
    {
        return ImTextureRef{};
    }
    auto* tex = IM_NEW(ImTextureData)();
    static int s_nextThumbnailUniqueId = 1000;
    tex->UniqueID = s_nextThumbnailUniqueId++;
    tex->Create(ImTextureFormat_RGBA32,
        static_cast<int>(thumbnail->Width), static_cast<int>(thumbnail->Height));
    std::memcpy(tex->GetPixels(), thumbnail->Pixels.data(), thumbnail->Pixels.size());
    // ImGui::EndFrame() rebuilds PlatformIO.Textures from FontAtlases and
    // UserTextures, so pushing directly into PlatformIO.Textures loses the
    // WantCreate request before the backend uploads it. RegisterUserTexture()
    // keeps the request visible to ImGui_ImplDX12_RenderDrawData() every frame.
    ImGui::RegisterUserTexture(tex);
    m_gpuThumbnails.emplace(key, tex);
    return tex->GetTexRef();
}

bool EditorUI::HandleAssetDrop(std::string_view relativePath)
{
    const auto resolved = ResolveAssetPath(m_contentRoot, relativePath);
    if (!resolved)
    {
        AETHER_LOG_ERROR("EditorUI", "Rejected unsafe asset path: ", relativePath);
        return false;
    }
    const AssetKind kind = ClassifyAsset(*resolved);
    if (kind == AssetKind::Scene)
    {
        return m_callbacks.LoadScene && m_callbacks.LoadScene(*resolved);
    }
    if (kind == AssetKind::Prefab)
    {
        PrefabData prefab;
        if (!LoadPrefab(*resolved, prefab))
        {
            AETHER_LOG_ERROR("EditorUI", "Failed to load prefab: ", resolved->string());
            return false;
        }
        std::vector<Scene::EntityId> spawned;
        const bool ok = InstantiatePrefab(prefab, m_world, &spawned);
        if (ok && m_callbacks.RebuildSystems) m_callbacks.RebuildSystems();
        if (!spawned.empty()) m_state.Selected = spawned.front();
        return ok;
    }
    if (kind == AssetKind::Model)
    {
        std::string error;
        if (m_sceneRenderer.ImportGltfScene(resolved->generic_string(), m_world, error))
        {
            if (m_callbacks.RebuildSystems) m_callbacks.RebuildSystems();
            return true;
        }
        AETHER_LOG_ERROR("EditorUI", "Failed to import glTF: ", error);
        return false;
    }
    return false;
}

void EditorUI::DrawAssetBrowser()
{
    const ImGuiIO& io = ImGui::GetIO();
    const float s = UiScale();
    const float bottom = io.DisplaySize.y - kBottomHeight * s;
    ImGui::SetNextWindowPos(ImVec2(0.0f, bottom), ImGuiCond_Always);
    ImGui::SetNextWindowSize(ImVec2(kHierarchyWidth * s, kBottomHeight * s), ImGuiCond_Always);
    ImGui::Begin("Asset Browser", nullptr,
        ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse);

    if (ImGui::Button("Refresh") || m_assetsDirty)
    {
        m_assetEntries = EditorState::EnumerateAssets(m_contentRoot);
        m_assetsDirty = false;
        m_thumbnails.Clear();
    }
    if (ImGui::BeginChild("AssetList", ImVec2(0, -64.0f), ImGuiChildFlags_Border))
    {
        for (const auto& entry : m_assetEntries)
        {
            const bool selected = (m_selectedAsset == entry.RelativePath);
            const std::string id = "##asset_" + entry.RelativePath;
            const auto fullPath = ResolveAssetPath(m_contentRoot, entry.RelativePath);
            if (fullPath)
            {
                const ImTextureRef tex = GetThumbnailTexture(*fullPath);
                ImGui::ImageButton(id.c_str(), tex, ImVec2(28.0f, 28.0f));
                ImGui::SameLine();
            }
            if (ImGui::Selectable(entry.RelativePath.c_str(), selected))
            {
                m_selectedAsset = entry.RelativePath;
            }
            if (ImGui::BeginDragDropSource())
            {
                const std::string payload = MakeAssetDragPayload(entry.RelativePath);
                ImGui::SetDragDropPayload(
                    std::string(kAssetDragPayloadType).c_str(),
                    payload.data(), payload.size());
                ImGui::TextUnformatted(entry.RelativePath.c_str());
                ImGui::EndDragDropSource();
            }
        }
    }
    ImGui::EndChild();
    if (!m_selectedAsset.empty())
    {
        const auto fullPath = ResolveAssetPath(m_contentRoot, m_selectedAsset);
        if (fullPath)
        {
            ImGui::TextDisabled("%s", AssetKindName(ClassifyAsset(*fullPath)));
            ImGui::SameLine();
        }
        if (ImGui::Button("Import", ImVec2(58.0f, 0.0f)))
        {
            HandleAssetDrop(m_selectedAsset);
        }
        ImGui::SameLine();
        if (ImGui::Button("Rename", ImVec2(62.0f, 0.0f)))
        {
            std::snprintf(m_renameBuffer, sizeof(m_renameBuffer), "%s",
                std::filesystem::path(m_selectedAsset).stem().string().c_str());
            m_showRename = true;
        }
        ImGui::SameLine();
        if (ImGui::Button("Delete", ImVec2(58.0f, 0.0f)))
        {
            m_showDeleteConfirm = true;
        }
        ImGui::SameLine();
        if (ImGui::Button("Prefab", ImVec2(58.0f, 0.0f)))
        {
            std::snprintf(m_prefabNameBuffer, sizeof(m_prefabNameBuffer), "NewPrefab");
            m_showPrefabName = true;
        }
        ImGui::SameLine();
        ImGui::TextDisabled("%zu", m_assetEntries.size());
    }

    if (m_showRename)
    {
        ImGui::OpenPopup("Rename Asset");
        m_showRename = false;
    }
    if (ImGui::BeginPopupModal("Rename Asset", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
    {
        ImGui::InputText("New Name", m_renameBuffer, sizeof(m_renameBuffer));
        if (ImGui::Button("OK", ImVec2(100.0f, 0.0f)))
        {
            const auto fullPath = ResolveAssetPath(m_contentRoot, m_selectedAsset);
            std::filesystem::path renamed;
            if (fullPath && RenameAsset(*fullPath, m_renameBuffer, renamed))
            {
                m_selectedAsset = std::filesystem::relative(renamed, m_contentRoot).generic_string();
                m_thumbnails.Invalidate(*fullPath);
                m_assetsDirty = true;
                ImGui::CloseCurrentPopup();
            }
            else
            {
                AETHER_LOG_ERROR("EditorUI", "Rename failed: ", m_renameBuffer);
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel", ImVec2(100.0f, 0.0f))) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }

    if (m_showDeleteConfirm)
    {
        ImGui::OpenPopup("Delete Asset");
        m_showDeleteConfirm = false;
    }
    if (ImGui::BeginPopupModal("Delete Asset", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
    {
        ImGui::Text("Delete '%s'?", m_selectedAsset.c_str());
        if (ImGui::Button("Delete", ImVec2(100.0f, 0.0f)))
        {
            const auto fullPath = ResolveAssetPath(m_contentRoot, m_selectedAsset);
            if (fullPath && DeleteAsset(*fullPath))
            {
                m_thumbnails.Invalidate(*fullPath);
                m_selectedAsset.clear();
                m_assetsDirty = true;
            }
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel", ImVec2(100.0f, 0.0f))) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }

    if (m_showPrefabName)
    {
        ImGui::OpenPopup("Create Prefab");
        m_showPrefabName = false;
    }
    if (ImGui::BeginPopupModal("Create Prefab", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
    {
        ImGui::InputText("Prefab Name", m_prefabNameBuffer, sizeof(m_prefabNameBuffer));
        if (ImGui::Button("Create", ImVec2(100.0f, 0.0f)))
        {
            PrefabData prefab;
            if (m_state.Selected.IsValid() &&
                CaptureEntityAsPrefab(m_world, m_state.Selected, m_prefabNameBuffer, prefab))
            {
                const auto path = ResolveAssetPath(m_contentRoot,
                    std::string("Prefabs/") + m_prefabNameBuffer + ".prefab.json");
                if (path && SavePrefab(prefab, *path))
                {
                    m_assetsDirty = true;
                    ImGui::CloseCurrentPopup();
                }
            }
            else
            {
                AETHER_LOG_ERROR("EditorUI", "Select an entity before creating a prefab");
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel", ImVec2(100.0f, 0.0f))) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    ImGui::End();
}

void EditorUI::DrawConsole()
{
    const ImGuiIO& io = ImGui::GetIO();
    const float s = UiScale();
    const float top = io.DisplaySize.y - kBottomHeight * s;
    const float left = m_state.ShowHierarchy ? kHierarchyWidth * s : 0.0f;
    const float right = m_state.ShowInspector ? kInspectorWidth * s : 0.0f;
    ImGui::SetNextWindowPos(ImVec2(left, top), ImGuiCond_Always);
    ImGui::SetNextWindowSize(
        ImVec2(std::max(100.0f, io.DisplaySize.x - left - right), kBottomHeight * s),
        ImGuiCond_Always);
    ImGui::Begin("Console", nullptr,
        ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse);
    if (ImGui::SmallButton("Clear"))
    {
        m_state.ClearConsole();
    }
    ImGui::SameLine();
    ImGui::TextDisabled("%zu entries", m_state.GetConsole().size());
    if (ImGui::BeginChild("ConsoleLog", ImVec2(0, -24.0f), ImGuiChildFlags_Border))
    {
        for (const auto& entry : m_state.GetConsole())
        {
            ImU32 color = IM_COL32(220, 220, 220, 255);
            if (entry.Level >= LogLevel::Error) color = IM_COL32(255, 110, 110, 255);
            else if (entry.Level >= LogLevel::Warning) color = IM_COL32(255, 210, 110, 255);
            ImGui::PushStyleColor(ImGuiCol_Text, color);
            ImGui::TextUnformatted(
                ("[" + entry.Category + "] " + entry.Message).c_str());
            ImGui::PopStyleColor();
        }
        if (ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - 2.0f)
        {
            ImGui::SetScrollHereY(1.0f);
        }
    }
    ImGui::EndChild();
    ImGui::End();
}

void EditorUI::DrawPerformance(const ViewportRect& viewport)
{
    const float s = UiScale();
    ImGui::SetNextWindowPos(
        ImVec2(viewport.MaxX - 326.0f * s, viewport.MinY + 8.0f * s),
        ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(
        ImVec2(318.0f * s, std::min(400.0f * s, viewport.Height() - 16.0f)),
        ImGuiCond_FirstUseEver);
    ImGui::Begin("Performance", &m_state.ShowPerformance,
        ImGuiWindowFlags_NoCollapse);

    auto& stats = Profiling::GlobalPerformanceStats();
    const auto snap = stats.GetSnapshot();
    const auto cpuHistory = stats.CpuHistory();
    const auto gpuHistory = stats.GpuHistory();

    if (ImGui::Button("Reset Stats", ImVec2(96.0f, 0.0f)))
    {
        stats.Reset();
    }
    ImGui::SameLine();
    ImGui::TextDisabled("Frame %llu", static_cast<unsigned long long>(snap.FrameNumber));

    ImGui::SeparatorText("Frame Timing");
    ImGui::Text("FPS                 %6.1f", snap.Fps);
    ImGui::Text("CPU Frame Time      %6.2f ms   (avg %.2f / p95 %.2f)",
        snap.CpuFrameTimeMs, snap.CpuAvgMs, snap.CpuP95Ms);
    const char* gpuStatus = snap.GpuFrameTimeMs > 0.0f ? "ms" : "N/A (timestamp unavailable)";
    ImGui::Text("GPU Frame Time      %6.2f %s",
        snap.GpuFrameTimeMs, gpuStatus);
    if (snap.GpuFrameTimeMs > 0.0f)
    {
        ImGui::SameLine();
        ImGui::TextDisabled("(avg %.2f / p95 %.2f)", snap.GpuAvgMs, snap.GpuP95Ms);
    }

    float maxCpu = 16.0f;
    for (float value : cpuHistory) maxCpu = std::max(maxCpu, value);
    float maxGpu = 16.0f;
    for (float value : gpuHistory) maxGpu = std::max(maxGpu, value);
    const ImVec2 graphSize(-1.0f, 48.0f * s);
    if (!cpuHistory.empty())
    {
        ImGui::PlotLines("CPU ms", cpuHistory.data(), static_cast<int>(cpuHistory.size()),
            0, nullptr, 0.0f, maxCpu * 1.25f, graphSize);
    }
    if (!gpuHistory.empty())
    {
        ImGui::PlotLines("GPU ms", gpuHistory.data(), static_cast<int>(gpuHistory.size()),
            0, nullptr, 0.0f, maxGpu * 1.25f, graphSize);
    }

    ImGui::SeparatorText("Render Workload");
    ImGui::Text("Draw Calls          %u", snap.DrawCalls);
    ImGui::Text("Triangles           %llu",
        static_cast<unsigned long long>(snap.Triangles));
    ImGui::Text("GPU Memory          %.1f MB / %.1f MB adapter",
        static_cast<double>(snap.GpuMemoryBytes) / (1024.0 * 1024.0),
        static_cast<double>(snap.AdapterVideoMemoryBytes) / (1024.0 * 1024.0));

    ImGui::SeparatorText("Loading & Compilation");
    ImGui::Text("Resource Loads      %u   total %.2f ms   last %.2f ms",
        snap.ResourceLoadCount, snap.ResourceLoadTotalMs, snap.ResourceLoadLastMs);
    ImGui::Text("Shader Compilations %u   total %.2f ms   last %.2f ms",
        snap.ShaderCompileCount, snap.ShaderCompileTotalMs, snap.ShaderCompileLastMs);

    ImGui::End();
}

void EditorUI::DrawViewportGrid(const ViewportRect& viewport, ImDrawList* drawList)
{
    constexpr float kExtent = 20.0f;
    constexpr float kStep = 2.0f;
    auto project = [&](const Math::Vector3& world, ImVec2& out) -> bool
    {
        const Math::Vector3 s = EditorState::ProjectToScreen(
            world, m_camera, viewport.Width(), viewport.Height());
        if (s.Z < -1.0f || s.Z > 1.0f) return false;
        out = ImVec2(viewport.MinX + s.X, viewport.MinY + s.Y);
        return true;
    };
    for (float i = -kExtent; i <= kExtent; i += kStep)
    {
        const ImU32 color = (i == 0.0f)
            ? IM_COL32(120, 120, 130, 120)
            : IM_COL32(70, 70, 80, 90);
        ImVec2 a, b;
        if (project({ i, 0.0f, -kExtent }, a) && project({ i, 0.0f, kExtent }, b))
        {
            drawList->AddLine(a, b, color, 1.0f);
        }
        if (project({ -kExtent, 0.0f, i }, a) && project({ kExtent, 0.0f, i }, b))
        {
            drawList->AddLine(a, b, color, 1.0f);
        }
    }
    ImVec2 origin, axisEnd;
    if (project(Math::Vector3::Zero(), origin))
    {
        struct Axis { Math::Vector3 Dir; ImU32 Color; const char* Label; };
        constexpr Axis kAxes[] = {
            { { 4.0f, 0.0f, 0.0f }, IM_COL32(235, 80, 80, 255), "X" },
            { { 0.0f, 4.0f, 0.0f }, IM_COL32(90, 220, 110, 255), "Y" },
            { { 0.0f, 0.0f, 4.0f }, IM_COL32(90, 150, 245, 255), "Z" }
        };
        for (const auto& axis : kAxes)
        {
            if (project(axis.Dir, axisEnd))
            {
                drawList->AddLine(origin, axisEnd, axis.Color, 2.0f);
                drawList->AddText(ImVec2(axisEnd.x + 4.0f, axisEnd.y - 8.0f),
                    axis.Color, axis.Label);
            }
        }
    }
}

void EditorUI::DrawViewportGizmo(const ViewportRect& viewport)
{
    ImDrawList* drawList = ImGui::GetBackgroundDrawList();
    if (!drawList || viewport.Width() < 80.0f || viewport.Height() < 80.0f)
    {
        return;
    }

    DrawViewportGrid(viewport, drawList);

    if (m_state.Selected.IsValid() && m_world.IsAlive(m_state.Selected))
    {
        const auto* transform = m_world.GetComponent<Scene::TransformComponent>(m_state.Selected);
        const auto* meshRenderer = m_world.GetComponent<Scene::MeshRendererComponent>(m_state.Selected);
        Math::Vector3 localMin, localMax;
        if (transform && meshRenderer && meshRenderer->Visible &&
            meshRenderer->MeshAsset.IsValid() && m_callbacks.GetBounds &&
            m_callbacks.GetBounds(meshRenderer->MeshAsset, localMin, localMax))
        {
            {
                std::array<Math::Vector3, 8> projected{};
                bool allInFront = true;
                for (uint32_t i = 0; i < 8; ++i)
                {
                    const Math::Vector3 corner(
                        (i & 1u) ? localMax.X : localMin.X,
                        (i & 2u) ? localMax.Y : localMin.Y,
                        (i & 4u) ? localMax.Z : localMin.Z);
                    const Math::Vector3 s = EditorState::ProjectToScreen(
                        transform->WorldMatrix.TransformPoint(corner),
                        m_camera, viewport.Width(), viewport.Height());
                    if (s.Z < -1.0f || s.Z > 1.0f) allInFront = false;
                    projected[i] = {
                        viewport.MinX + s.X, viewport.MinY + s.Y, s.Z };
                }
                if (allInFront)
                {
                    constexpr std::array<std::pair<uint32_t, uint32_t>, 12> kEdges = {{
                        {0,1},{1,3},{3,2},{2,0},{4,5},{5,7},{7,6},{6,4},
                        {0,4},{1,5},{2,6},{3,7}
                    }};
                    for (const auto& [a, b] : kEdges)
                    {
                        drawList->AddLine(
                            ImVec2(projected[a].X, projected[a].Y),
                            ImVec2(projected[b].X, projected[b].Y),
                            IM_COL32(255, 210, 90, 160), 1.0f);
                    }
                }
            }
        }

        Math::Vector3 originScreen, handleScreen;
        const char* labels[] = { "X", "Y", "Z" };
        uint32_t index = 0;
        for (GizmoAxis axis : { GizmoAxis::X, GizmoAxis::Y, GizmoAxis::Z })
        {
            if (EditorState::GetGizmoHandleScreenPos(
                    m_world, m_camera, m_state.Selected, axis,
                    viewport.Width(), viewport.Height(), originScreen, handleScreen))
            {
                const ImVec2 a(viewport.MinX + originScreen.X, viewport.MinY + originScreen.Y);
                const ImVec2 b(viewport.MinX + handleScreen.X, viewport.MinY + handleScreen.Y);
                const ImU32 color = AxisColor(axis);
                drawList->AddLine(a, b, color, 2.0f);
                drawList->AddCircleFilled(b, 6.0f, color);
                drawList->AddText(
                    ImVec2(b.x + 8.0f, b.y - 8.0f), color, labels[index]);
            }
            ++index;
        }
    }
}

bool EditorUI::BrushWorldHit(float vx, float vy, const ViewportRect& viewport,
    Math::Vector3& outHit) const
{
    Math::Vector3 origin, direction;
    if (!EditorState::ScreenRay(m_camera, vx, vy, viewport.Width(),
        viewport.Height(), origin, direction) ||
        std::fabs(direction.Y) < 0.0001f)
    {
        return false;
    }
    float t = -origin.Y / direction.Y;
    if (t <= 0.0f) t = 25.0f;
    Math::Vector3 hit = origin + direction * t;
    if (m_tools)
    {
        const auto& terrain = m_tools->GetDocument().Terrain;
        if (terrain.IsValid())
        {
            for (int i = 0; i < 3; ++i)
            {
                const float next = (terrain.HeightAt(hit.X, hit.Z) - origin.Y) / direction.Y;
                if (next <= 0.0f) break;
                hit = origin + direction * next;
            }
        }
    }
    outHit = hit;
    return true;
}

void EditorUI::DrawBrushCursor(const ViewportRect& viewport)
{
    if (!m_hasBrushHit || m_tools->GetActiveTool() == EnvironmentToolKind::Select ||
        m_tools->GetActiveTool() == EnvironmentToolKind::Road ||
        m_tools->GetActiveTool() == EnvironmentToolKind::Water ||
        m_tools->GetActiveTool() == EnvironmentToolKind::Actor)
    {
        return;
    }
    ImDrawList* drawList = ImGui::GetForegroundDrawList();
    if (!drawList) return;
    const auto& brush = m_tools->GetBrushSettings();
    const Math::Vector3 center = EditorState::ProjectToScreen(
        m_lastBrushHit, m_camera, viewport.Width(), viewport.Height());
    const Math::Vector3 edge = EditorState::ProjectToScreen(
        m_lastBrushHit + Math::Vector3{ brush.Radius, 0.0f, 0.0f },
        m_camera, viewport.Width(), viewport.Height());
    if (center.Z < -1.0f || center.Z > 1.0f) return;
    const ImVec2 c(viewport.MinX + center.X, viewport.MinY + center.Y);
    const float radius = std::clamp(std::fabs(edge.X - center.X), 3.0f, 400.0f);
    const ImU32 color = IM_COL32(255, 195, 70, 220);
    if (brush.Shape == BrushShape::Circle)
    {
        drawList->AddCircle(c, radius, color, 40, 1.5f);
        drawList->AddCircleFilled(c, 3.0f, color);
    }
    else
    {
        drawList->AddRect(ImVec2(c.x - radius, c.y - radius),
            ImVec2(c.x + radius, c.y + radius), color, 0.0f, 0, 1.5f);
    }
}

void EditorUI::DrawEnvironmentTools()
{
    if (!m_tools) return;
    auto& doc = m_tools->GetDocument();
    auto& brush = m_tools->GetBrushSettings();
    const char* kTools[] = { "Select", "Terrain Sculpt", "Terrain Paint",
        "Vegetation", "Road", "Water", "Actor" };
    const char* kSculpt[] = { "Raise", "Lower", "Flatten", "Smooth" };
    const char* kVeg[] = { "Add", "Remove", "Erase" };
    const char* kShapes[] = { "Circle", "Square" };
    const char* kFalloffs[] = { "Constant", "Linear", "Smooth" };
    const char* kRoadModes[] = { "Add Point", "Insert Point", "Move Point",
        "Delete Point", "Set Tangent", "Set Width", "Set Surface" };
    const char* kWaterModes[] = { "Place / Resize", "Remove Last", "Set Level" };

    ImGui::SetNextWindowPos(ImVec2(16.0f, 96.0f), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(ImVec2(290.0f, 420.0f), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("Environment Tools", &m_state.ShowEnvironmentTools))
    {
        ImGui::End();
        return;
    }
    int toolIndex = static_cast<int>(m_tools->GetActiveTool());
    if (ImGui::Combo("Tool", &toolIndex, kTools, 7))
    {
        m_tools->SetActiveTool(static_cast<EnvironmentToolKind>(toolIndex));
    }
    const EnvironmentToolKind tool = m_tools->GetActiveTool();
    ImGui::Separator();

    if (tool == EnvironmentToolKind::TerrainSculpt ||
        tool == EnvironmentToolKind::TerrainPaint ||
        tool == EnvironmentToolKind::Vegetation)
    {
        int shape = static_cast<int>(brush.Shape);
        int falloff = static_cast<int>(brush.Falloff);
        if (ImGui::Combo("Shape", &shape, kShapes, 2)) brush.Shape = static_cast<BrushShape>(shape);
        if (ImGui::Combo("Falloff", &falloff, kFalloffs, 3))
            brush.Falloff = static_cast<BrushFalloff>(falloff);
        ImGui::SliderFloat("Radius (m)", &brush.Radius, 1.0f, 64.0f, "%.1f");
        ImGui::SliderFloat("Strength", &brush.Strength, 0.02f, 2.0f, "%.2f");
        if (tool == EnvironmentToolKind::TerrainSculpt)
        {
            int mode = static_cast<int>(brush.SculptMode);
            if (ImGui::Combo("Mode", &mode, kSculpt, 4))
                brush.SculptMode = static_cast<TerrainBrushMode>(mode);
            ImGui::SliderFloat("Flatten Y", &brush.TargetHeight, -12.0f, 12.0f, "%.2f");
        }
        else if (tool == EnvironmentToolKind::TerrainPaint)
        {
            int layer = static_cast<int>(brush.SplatLayer);
            if (ImGui::SliderInt("Layer (0-3)", &layer, 0, 3))
                brush.SplatLayer = static_cast<uint32_t>(layer);
            ImGui::TextDisabled("0=Grass 1=Rock 2=Snow 3=Sand");
        }
        else
        {
            int mode = static_cast<int>(brush.VegMode);
            if (ImGui::Combo("Mode", &mode, kVeg, 3))
                brush.VegMode = static_cast<VegetationBrushMode>(mode);
            int species = static_cast<int>(brush.SpeciesId);
            if (ImGui::SliderInt("Species", &species, 0,
                std::max(1, static_cast<int>(doc.Species.size()) - 1)))
            {
                brush.SpeciesId = static_cast<uint32_t>(species);
            }
        }
        ImGui::TextDisabled("Hold LMB in viewport to apply brush");
    }
    else if (tool == EnvironmentToolKind::Road)
    {
        int mode = static_cast<int>(brush.RoadMode);
        if (ImGui::Combo("Mode", &mode, kRoadModes, 7))
            brush.RoadMode = static_cast<RoadEditMode>(mode);
        int roadId = static_cast<int>(brush.RoadId);
        if (ImGui::InputInt("Road Id", &roadId)) brush.RoadId = static_cast<uint32_t>(std::max(1, roadId));
        int cp = static_cast<int>(brush.ControlPointIndex);
        if (ImGui::InputInt("Point Index", &cp))
            brush.ControlPointIndex = static_cast<uint32_t>(std::max(0, cp));
        ImGui::SliderFloat("Width (m)", &brush.RoadWidth, 1.0f, 24.0f, "%.1f");
        ImGui::SliderFloat("Surface", &brush.RoadSurfaceType, 0.0f, 2.0f, "%.0f");
        ImGui::TextDisabled("LMB in viewport applies discrete road edit");
    }
    else if (tool == EnvironmentToolKind::Water)
    {
        int mode = static_cast<int>(brush.WaterMode);
        if (ImGui::Combo("Mode", &mode, kWaterModes, 3))
            brush.WaterMode = static_cast<WaterEditMode>(mode);
        ImGui::SliderFloat("Radius (m)", &brush.WaterRadius, 2.0f, 96.0f, "%.1f");
        ImGui::SliderFloat("Water Level (m)", &brush.WaterLevel, -10.0f, 10.0f, "%.2f");
    }
    else if (tool == EnvironmentToolKind::Actor)
    {
        ImGui::Checkbox("Is NPC", &brush.ActorIsNpc);
        static char behavior[64]{};
        std::snprintf(behavior, sizeof(behavior), "%s", brush.ActorBehaviorTree.c_str());
        if (ImGui::InputText("Behavior Tree", behavior, sizeof(behavior)))
            brush.ActorBehaviorTree = behavior;
        ImGui::TextDisabled("LMB in viewport places Character / NPC");
    }

    ImGui::Separator();
    ImGui::Text("Cells %zu  Roads %zu  Waters %zu  Actors %zu",
        doc.TouchedCells.size(), doc.Roads.size(), doc.Waters.size(), doc.Actors.size());
    ImGui::Text("Undo %zu  Redo %zu",
        m_commands.GetUndoCount(), m_commands.GetRedoCount());
    ImGui::End();
}

} // namespace Aether::Editor
