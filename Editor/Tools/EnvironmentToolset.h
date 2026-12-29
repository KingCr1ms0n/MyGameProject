#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Editor/Tools/EnvironmentBrush.h"
#include "Editor/Tools/EnvironmentEditDocument.h"
#include "Editor/UI/EditorCommandStack.h"

namespace Aether::Editor
{

struct HeightDelta
{
    std::size_t Index = 0u;
    uint16_t Before = 0u;
    uint16_t After = 0u;
};

struct SplatDelta
{
    std::size_t Index = 0u; // flattened index * kLayerCount + layer
    uint8_t Before = 0u;
    uint8_t After = 0u;
};

struct DensityDelta
{
    std::size_t Index = 0u;
    float Before = 0.0f;
    float After = 0.0f;
    uint8_t SpeciesBefore = 0u;
    uint8_t SpeciesAfter = 0u;
};

// Reversible environment edit command covering all four tool families. Before
// and after values are captured explicitly so Undo/Redo never depend on live
// tool state or command execution ordering.
class EnvironmentEditCommand final : public EditorCommand
{
public:
    explicit EnvironmentEditCommand(EnvironmentEditDocument& document, std::string name);

    void AddHeight(std::size_t index, uint16_t before, uint16_t after);
    void AddSplat(std::size_t index, uint8_t before, uint8_t after);
    void AddDensity(std::size_t index, float before, float after,
        uint8_t speciesBefore, uint8_t speciesAfter);
    void SetRoads(bool hasBefore, std::vector<RoadEditData> before, std::vector<RoadEditData> after);
    void SetWaters(bool hasBefore, std::vector<WaterEditData> before, std::vector<WaterEditData> after);
    void SetActors(bool hasBefore, std::vector<EnvironmentActorEdit> before,
        std::vector<EnvironmentActorEdit> after);
    void SetTouchedCells(bool hasBefore, std::set<World::CellCoord> before,
        std::set<World::CellCoord> after);
    void SetWaterLevelChange(float before, float after);

    bool IsEmpty() const noexcept;
    void Execute() override;
    void Undo() override;
    std::string GetName() const override { return m_name; }

private:
    void Apply(bool after);

    EnvironmentEditDocument& m_document;
    std::string m_name;
    std::vector<HeightDelta> m_heights;
    std::vector<SplatDelta> m_splats;
    std::vector<DensityDelta> m_densities;
    bool m_hasRoads = false;
    std::vector<RoadEditData> m_roadsBefore;
    std::vector<RoadEditData> m_roadsAfter;
    bool m_hasWaters = false;
    std::vector<WaterEditData> m_watersBefore;
    std::vector<WaterEditData> m_watersAfter;
    bool m_hasActors = false;
    std::vector<EnvironmentActorEdit> m_actorsBefore;
    std::vector<EnvironmentActorEdit> m_actorsAfter;
    bool m_hasTouched = false;
    std::set<World::CellCoord> m_touchedBefore;
    std::set<World::CellCoord> m_touchedAfter;
    bool m_hasWaterLevel = false;
    float m_waterLevelBefore = 0.0f;
    float m_waterLevelAfter = 0.0f;
};

// OW-019 / OW-025: editor tool controller. Converts brush strokes and discrete
// road/water/actor edits into reversible commands on EditorCommandStack and
// keeps the editable document synchronized with Scene::World.
class EnvironmentToolset
{
public:
    EnvironmentToolset(EnvironmentEditDocument& document, EditorCommandStack& commands);

    void SetWorld(Scene::World* world) noexcept { m_world = world; }
    void SetRefreshCallback(std::function<void()> callback) { m_refresh = std::move(callback); }

    EnvironmentEditDocument& GetDocument() noexcept { return m_document; }
    const EnvironmentEditDocument& GetDocument() const noexcept { return m_document; }
    EditorCommandStack& GetCommandStack() noexcept { return m_commands; }
    EnvironmentBrushSettings& GetBrushSettings() noexcept { return m_settings; }
    const EnvironmentBrushSettings& GetBrushSettings() const noexcept { return m_settings; }

    EnvironmentToolKind GetActiveTool() const noexcept { return m_activeTool; }
    void SetActiveTool(EnvironmentToolKind tool) noexcept { m_activeTool = tool; }
    bool IsStroking() const noexcept { return m_stroke != nullptr; }
    bool IsPlaying() const noexcept { return m_playing; }
    const std::string& GetLastError() const noexcept { return m_lastError; }

    bool BeginStroke(EnvironmentToolKind tool, float x, float z);
    bool ApplyStroke(float x, float z);
    bool EndStroke();

    bool AddRoadControlPoint(const Math::Vector3& position);
    bool InsertRoadControlPoint(uint32_t index, const Math::Vector3& position);
    bool MoveRoadControlPoint(uint32_t index, const Math::Vector3& position);
    bool DeleteRoadControlPoint(uint32_t index);
    bool SetRoadTangent(uint32_t index, const Math::Vector3& tangent, float length);
    bool SetRoadWidth(uint32_t index, float width);
    bool SetRoadSurface(uint32_t index, float surfaceType);

    bool PlaceWater(const Math::Vector3& center, float radius, float waterLevel);
    bool ResizeWater(uint32_t id, float radius);
    bool RemoveWater(uint32_t id);
    bool SetWaterLevel(float level);

    bool PlaceActor(std::string name, const Math::Vector3& position,
        bool isNpc, std::string_view behaviorTree);

    bool Undo();
    bool Redo();

    void EnterPlay();
    void ExitPlay();

    // Re-applies the document to the scene world and notifies listeners.
    void SyncWorld();
    void Refresh();

private:
    struct StrokeState
    {
        EnvironmentToolKind Tool = EnvironmentToolKind::Select;
        EnvironmentBrushSettings Brush;
        TerrainBrushMode SculptMode = TerrainBrushMode::Raise;
        VegetationBrushMode VegMode = VegetationBrushMode::Add;
        std::map<std::size_t, uint16_t> HeightBefore;
        std::map<std::size_t, uint8_t> SplatBefore;
        std::map<std::size_t, std::pair<float, uint8_t>> DensityBefore;
        std::vector<uint16_t> BaseHeights;
        std::set<World::CellCoord> TouchedBefore;
        bool Changed = false;
    };

    void CaptureHeightBefore(StrokeState& stroke, std::size_t index);
    void CaptureSplatBefore(StrokeState& stroke, std::size_t flatIndex);
    void CaptureDensityBefore(StrokeState& stroke, std::size_t index);
    bool CommitStroke();
    bool ExecuteDiscrete(std::string name,
        const std::function<void()>& captureBefore,
        const std::function<void()>& mutate,
        const std::function<void(EnvironmentEditCommand&)>& captureAfter);

    uint16_t ToQuantized(float height) const noexcept;
    float FromQuantized(uint16_t value) const noexcept;

    EnvironmentEditDocument& m_document;
    EditorCommandStack& m_commands;
    Scene::World* m_world = nullptr;
    std::function<void()> m_refresh;
    EnvironmentBrushSettings m_settings;
    EnvironmentToolKind m_activeTool = EnvironmentToolKind::Select;
    std::unique_ptr<StrokeState> m_stroke;
    bool m_playing = false;
    std::string m_lastError;

    struct PlaySnapshot
    {
        EnvironmentEditDocument Document;
        std::vector<std::pair<std::string, Math::Vector3>> ActorTransforms;
    };
    PlaySnapshot m_playSnapshot;
};

} // namespace Aether::Editor
