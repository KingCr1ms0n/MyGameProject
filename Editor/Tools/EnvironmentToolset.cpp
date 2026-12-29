#include "Editor/Tools/EnvironmentToolset.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

#include "Scene/Component/TransformComponent.h"

namespace Aether::Editor
{

namespace
{

constexpr std::size_t kLayerCount = Scene::TerrainComponent::kLayerCount;

uint16_t QuantizeHeight(const Scene::TerrainComponent& terrain, float height) noexcept
{
    const float range = std::max(0.0001f, terrain.MaxHeight - terrain.MinHeight);
    const float t = std::clamp((height - terrain.MinHeight) / range, 0.0f, 1.0f);
    return static_cast<uint16_t>(std::round(t * 65535.0f));
}

float DequantizeHeight(const Scene::TerrainComponent& terrain, uint16_t value) noexcept
{
    return terrain.MinHeight +
        (static_cast<float>(value) / 65535.0f) * (terrain.MaxHeight - terrain.MinHeight);
}

uint32_t NextId(const std::vector<uint32_t>& ids, uint32_t start = 1u) noexcept
{
    uint32_t id = start;
    while (std::find(ids.begin(), ids.end(), id) != ids.end()) ++id;
    return id;
}

void MarkBrushCells(EnvironmentEditDocument& doc, float x, float z, float radius)
{
    const float c = std::max(1.0f, doc.Config.CellSize);
    const int32_t x0 = static_cast<int32_t>(std::floor((x - radius) / c));
    const int32_t x1 = static_cast<int32_t>(std::floor((x + radius) / c));
    const int32_t z0 = static_cast<int32_t>(std::floor((z - radius) / c));
    const int32_t z1 = static_cast<int32_t>(std::floor((z + radius) / c));
    for (int32_t cz = z0; cz <= z1; ++cz)
    {
        for (int32_t cx = x0; cx <= x1; ++cx)
        {
            doc.MarkCellDirty({ cx, cz });
        }
    }
}

} // namespace

EnvironmentEditCommand::EnvironmentEditCommand(
    EnvironmentEditDocument& document, std::string name)
    : m_document(document), m_name(std::move(name))
{
}

void EnvironmentEditCommand::AddHeight(
    std::size_t index, uint16_t before, uint16_t after)
{
    if (before != after) m_heights.push_back({ index, before, after });
}

void EnvironmentEditCommand::AddSplat(
    std::size_t index, uint8_t before, uint8_t after)
{
    if (before != after) m_splats.push_back({ index, before, after });
}

void EnvironmentEditCommand::AddDensity(
    std::size_t index, float before, float after,
    uint8_t speciesBefore, uint8_t speciesAfter)
{
    if (std::fabs(before - after) > 0.00001f || speciesBefore != speciesAfter)
    {
        m_densities.push_back({ index, before, after, speciesBefore, speciesAfter });
    }
}

void EnvironmentEditCommand::SetRoads(
    bool hasBefore, std::vector<RoadEditData> before, std::vector<RoadEditData> after)
{
    m_hasRoads = hasBefore;
    m_roadsBefore = std::move(before);
    m_roadsAfter = std::move(after);
}

void EnvironmentEditCommand::SetWaters(
    bool hasBefore, std::vector<WaterEditData> before, std::vector<WaterEditData> after)
{
    m_hasWaters = hasBefore;
    m_watersBefore = std::move(before);
    m_watersAfter = std::move(after);
}

void EnvironmentEditCommand::SetActors(
    bool hasBefore, std::vector<EnvironmentActorEdit> before,
    std::vector<EnvironmentActorEdit> after)
{
    m_hasActors = hasBefore;
    m_actorsBefore = std::move(before);
    m_actorsAfter = std::move(after);
}

void EnvironmentEditCommand::SetTouchedCells(
    bool hasBefore, std::set<World::CellCoord> before, std::set<World::CellCoord> after)
{
    m_hasTouched = hasBefore;
    m_touchedBefore = std::move(before);
    m_touchedAfter = std::move(after);
}

void EnvironmentEditCommand::SetWaterLevelChange(float before, float after)
{
    m_hasWaterLevel = true;
    m_waterLevelBefore = before;
    m_waterLevelAfter = after;
}

bool EnvironmentEditCommand::IsEmpty() const noexcept
{
    return m_heights.empty() && m_splats.empty() && m_densities.empty() &&
        (!m_hasRoads || m_roadsBefore == m_roadsAfter) &&
        (!m_hasWaters || m_watersBefore == m_watersAfter) &&
        (!m_hasActors || m_actorsBefore == m_actorsAfter) &&
        (!m_hasTouched || m_touchedBefore == m_touchedAfter) &&
        (!m_hasWaterLevel || std::fabs(m_waterLevelBefore - m_waterLevelAfter) < 0.00001f);
}

void EnvironmentEditCommand::Apply(bool after)
{
    auto& terrain = m_document.Terrain;
    for (const auto& d : m_heights)
    {
        if (d.Index < terrain.QuantizedHeights.size())
        {
            terrain.QuantizedHeights[d.Index] = after ? d.After : d.Before;
        }
    }
    for (const auto& d : m_splats)
    {
        if (d.Index < terrain.SplatWeights.size())
        {
            terrain.SplatWeights[d.Index] = after ? d.After : d.Before;
        }
    }
    for (const auto& d : m_densities)
    {
        if (d.Index < m_document.SpeciesIds.size())
        {
            const uint32_t res = m_document.DensityMap.GetResolution();
            m_document.DensityMap.Set(static_cast<uint32_t>(d.Index % res), static_cast<uint32_t>(d.Index / res),
                after ? d.After : d.Before);
            m_document.SpeciesIds[d.Index] = after ? d.SpeciesAfter : d.SpeciesBefore;
        }
    }
    if (m_hasRoads) m_document.Roads = after ? m_roadsAfter : m_roadsBefore;
    if (m_hasWaters) m_document.Waters = after ? m_watersAfter : m_watersBefore;
    if (m_hasActors) m_document.Actors = after ? m_actorsAfter : m_actorsBefore;
    if (m_hasTouched) m_document.TouchedCells = after ? m_touchedAfter : m_touchedBefore;
    if (m_hasWaterLevel)
    {
        m_document.Config.WaterLevel = after ? m_waterLevelAfter : m_waterLevelBefore;
        for (auto& w : m_document.Waters) w.WaterLevel = m_document.Config.WaterLevel;
    }
}

void EnvironmentEditCommand::Execute() { Apply(true); }
void EnvironmentEditCommand::Undo() { Apply(false); }

EnvironmentToolset::EnvironmentToolset(
    EnvironmentEditDocument& document, EditorCommandStack& commands)
    : m_document(document), m_commands(commands)
{
}

uint16_t EnvironmentToolset::ToQuantized(float height) const noexcept
{
    return QuantizeHeight(m_document.Terrain, height);
}

float EnvironmentToolset::FromQuantized(uint16_t value) const noexcept
{
    return DequantizeHeight(m_document.Terrain, value);
}

void EnvironmentToolset::SyncWorld()
{
    if (m_world) m_document.ApplyToWorld(*m_world);
}

void EnvironmentToolset::Refresh()
{
    if (m_refresh) m_refresh();
}

void EnvironmentToolset::CaptureHeightBefore(StrokeState& stroke, std::size_t index)
{
    if (index >= m_document.Terrain.QuantizedHeights.size()) return;
    stroke.HeightBefore.try_emplace(index, m_document.Terrain.QuantizedHeights[index]);
}

void EnvironmentToolset::CaptureSplatBefore(StrokeState& stroke, std::size_t flatIndex)
{
    if (flatIndex >= m_document.Terrain.SplatWeights.size()) return;
    stroke.SplatBefore.try_emplace(flatIndex, m_document.Terrain.SplatWeights[flatIndex]);
}

void EnvironmentToolset::CaptureDensityBefore(StrokeState& stroke, std::size_t index)
{
    if (index >= m_document.SpeciesIds.size()) return;
    const uint32_t res = m_document.DensityMap.GetResolution();
    stroke.DensityBefore.try_emplace(index, std::make_pair(
        m_document.DensityMap.At(static_cast<uint32_t>(index % res), static_cast<uint32_t>(index / res)), m_document.SpeciesIds[index]));
}

bool EnvironmentToolset::BeginStroke(EnvironmentToolKind tool, float x, float z)
{
    if (m_playing) return false;
    if (tool != EnvironmentToolKind::TerrainSculpt &&
        tool != EnvironmentToolKind::TerrainPaint &&
        tool != EnvironmentToolKind::Vegetation)
    {
        return false;
    }
    m_stroke = std::make_unique<StrokeState>();
    m_stroke->Tool = tool;
    m_stroke->Brush = m_settings;
    m_stroke->SculptMode = m_settings.SculptMode;
    m_stroke->VegMode = m_settings.VegMode;
    m_stroke->TouchedBefore = m_document.TouchedCells;
    if (tool == EnvironmentToolKind::TerrainSculpt && m_document.Terrain.IsValid())
    {
        m_stroke->BaseHeights = m_document.Terrain.QuantizedHeights;
    }
    return ApplyStroke(x, z);
}

bool EnvironmentToolset::ApplyStroke(float x, float z)
{
    if (!m_stroke || m_playing) return false;
    const auto& brush = m_stroke->Brush;
    MarkBrushCells(m_document, x, z, brush.Radius);

    auto& terrain = m_document.Terrain;
    if (m_stroke->Tool == EnvironmentToolKind::TerrainSculpt && terrain.IsValid())
    {
        const uint32_t res = terrain.Resolution;
        EnvironmentBrush::ForEachGridSample(x, z, brush, res, terrain.WorldSize,
            terrain.Origin, [&](uint32_t gx, uint32_t gz, float weight)
        {
            const std::size_t index = static_cast<std::size_t>(gz) * res + gx;
            CaptureHeightBefore(*m_stroke, index);
            const uint16_t baseQ = m_stroke->BaseHeights.empty()
                ? terrain.QuantizedHeights[index] : m_stroke->BaseHeights[index];
            const float base = DequantizeHeight(terrain, baseQ);
            const float alpha = std::clamp(brush.Strength * weight, 0.0f, 1.0f);
            float target = base;
            switch (m_stroke->SculptMode)
            {
            case TerrainBrushMode::Raise:
                target = base + brush.Strength * weight;
                break;
            case TerrainBrushMode::Lower:
                target = base - brush.Strength * weight;
                break;
            case TerrainBrushMode::Flatten:
                target = base + (brush.TargetHeight - base) * alpha;
                break;
            case TerrainBrushMode::Smooth:
            {
                const auto sample = [&](uint32_t sx, uint32_t sz) -> float
                {
                    const std::size_t si = static_cast<std::size_t>(sz) * res + sx;
                    const uint16_t q = m_stroke->BaseHeights.empty()
                        ? terrain.QuantizedHeights[si] : m_stroke->BaseHeights[si];
                    return DequantizeHeight(terrain, q);
                };
                const uint32_t xm = gx > 0u ? gx - 1u : 0u;
                const uint32_t xp = std::min(gx + 1u, res - 1u);
                const uint32_t zm = gz > 0u ? gz - 1u : 0u;
                const uint32_t zp = std::min(gz + 1u, res - 1u);
                const float avg = (sample(xm, gz) + sample(xp, gz) +
                    sample(gx, zm) + sample(gx, zp)) * 0.25f;
                target = base + (avg - base) * alpha;
                break;
            }
            default:
                break;
            }
            terrain.QuantizedHeights[index] = QuantizeHeight(terrain, target);
        });
    }
    else if (m_stroke->Tool == EnvironmentToolKind::TerrainPaint && terrain.IsValid())
    {
        const uint32_t res = terrain.Resolution;
        const uint32_t layer = brush.SplatLayer % kLayerCount;
        EnvironmentBrush::ForEachGridSample(x, z, brush, res, terrain.WorldSize,
            terrain.Origin, [&](uint32_t gx, uint32_t gz, float weight)
        {
            const std::size_t flat = (static_cast<std::size_t>(gz) * res + gx) * kLayerCount;
            for (std::size_t k = 0; k < kLayerCount; ++k)
            {
                CaptureSplatBefore(*m_stroke, flat + k);
            }
            std::array<float, kLayerCount> w{};
            float sum = 0.0f;
            for (std::size_t k = 0; k < kLayerCount; ++k)
            {
                w[k] = static_cast<float>(terrain.SplatWeights[flat + k]) / 255.0f;
                sum += w[k];
            }
            if (sum <= 0.0f) w[layer] = 1.0f, sum = 1.0f;
            for (std::size_t k = 0; k < kLayerCount; ++k) w[k] /= sum;

            const float alpha = std::clamp(brush.Strength * weight, 0.0f, 1.0f);
            w[layer] += (1.0f - w[layer]) * alpha;
            for (std::size_t k = 0; k < kLayerCount; ++k)
            {
                if (k != layer) w[k] *= (1.0f - alpha);
            }
            std::array<uint32_t, kLayerCount> bytes{};
            uint32_t assigned = 0u;
            std::size_t largest = layer;
            for (std::size_t k = 0; k < kLayerCount; ++k)
            {
                bytes[k] = static_cast<uint32_t>(std::round(w[k] * 255.0f));
                assigned += bytes[k];
                if (w[k] > w[largest]) largest = k;
            }
            const int32_t adjusted = static_cast<int32_t>(bytes[largest]) +
                (255 - static_cast<int32_t>(assigned));
            bytes[largest] = static_cast<uint32_t>(std::clamp(adjusted, 0, 255));
            for (std::size_t k = 0; k < kLayerCount; ++k)
            {
                terrain.SplatWeights[flat + k] = static_cast<uint8_t>(bytes[k]);
            }
        });
    }
    else if (m_stroke->Tool == EnvironmentToolKind::Vegetation &&
        m_document.DensityMap.IsValid())
    {
        auto& density = m_document.DensityMap;
        const uint32_t res = density.GetResolution();
        EnvironmentBrush::ForEachGridSample(x, z, brush, res, density.GetWorldSize(),
            Math::Vector3::Zero(), [&](uint32_t gx, uint32_t gz, float weight)
        {
            const std::size_t index = static_cast<std::size_t>(gz) * res + gx;
            CaptureDensityBefore(*m_stroke, index);
            float value = density.At(gx, gz);
            uint8_t species = m_document.SpeciesIds[index];
            const float alpha = std::clamp(brush.Strength * weight, 0.0f, 1.0f);
            switch (m_stroke->VegMode)
            {
            case VegetationBrushMode::Add:
                value += (1.0f - value) * alpha;
                species = static_cast<uint8_t>(brush.SpeciesId);
                break;
            case VegetationBrushMode::Remove:
                if (species == brush.SpeciesId) value *= (1.0f - alpha);
                break;
            case VegetationBrushMode::Erase:
                value *= (1.0f - alpha);
                break;
            default:
                break;
            }
            density.Set(gx, gz, value);
            m_document.SpeciesIds[index] = species;
        });
    }
    return true;
}

bool EnvironmentToolset::EndStroke()
{
    return CommitStroke();
}

bool EnvironmentToolset::CommitStroke()
{
    if (!m_stroke) return false;
    auto stroke = std::move(m_stroke);
    auto command = std::make_unique<EnvironmentEditCommand>(
        m_document, stroke->Tool == EnvironmentToolKind::TerrainSculpt
            ? "Sculpt Terrain"
            : (stroke->Tool == EnvironmentToolKind::TerrainPaint
                ? "Paint Terrain Layer"
                : "Edit Vegetation"));
    for (const auto& [index, before] : stroke->HeightBefore)
    {
        command->AddHeight(index, before, m_document.Terrain.QuantizedHeights[index]);
    }
    for (const auto& [index, before] : stroke->SplatBefore)
    {
        command->AddSplat(index, before, m_document.Terrain.SplatWeights[index]);
    }
    for (const auto& [index, before] : stroke->DensityBefore)
    {
        const uint32_t res = m_document.DensityMap.GetResolution();
        command->AddDensity(index, before.first,
            m_document.DensityMap.At(static_cast<uint32_t>(index % res),
                static_cast<uint32_t>(index / res)),
            before.second, m_document.SpeciesIds[index]);
    }
    command->SetTouchedCells(true, stroke->TouchedBefore, m_document.TouchedCells);
    bool applied = false;
    if (!command->IsEmpty())
    {
        m_commands.Execute(std::move(command));
        applied = true;
        SyncWorld();
        Refresh();
    }
    return applied;
}

bool EnvironmentToolset::ExecuteDiscrete(std::string name,
    const std::function<void()>& captureBefore,
    const std::function<void()>& mutate,
    const std::function<void(EnvironmentEditCommand&)>& captureAfter)
{
    if (m_playing) return false;
    auto command = std::make_unique<EnvironmentEditCommand>(m_document, std::move(name));
    captureBefore();
    mutate();
    captureAfter(*command);
    if (command->IsEmpty()) return false;
    m_commands.Execute(std::move(command));
    SyncWorld();
    Refresh();
    return true;
}

bool EnvironmentToolset::AddRoadControlPoint(const Math::Vector3& position)
{
    std::vector<RoadEditData> roadsBefore;
    std::set<World::CellCoord> touchedBefore;
    return ExecuteDiscrete("Add Road Control Point",
        [&]() { roadsBefore = m_document.Roads; touchedBefore = m_document.TouchedCells; },
        [&]()
        {
            RoadEditData* road = m_document.FindRoad(m_settings.RoadId);
            if (!road)
            {
                RoadEditData created;
                created.RoadId = m_settings.RoadId;
                m_document.Roads.push_back(created);
                road = &m_document.Roads.back();
            }
            RoadControlPointEdit cp;
            cp.Position = position;
            cp.Width = m_settings.RoadWidth;
            cp.ShoulderWidth = m_settings.RoadShoulderWidth;
            cp.SurfaceType = m_settings.RoadSurfaceType;
            road->ControlPoints.push_back(cp);
            MarkBrushCells(m_document, position.X, position.Z, std::max(4.0f, cp.Width));
        },
        [&](EnvironmentEditCommand& cmd)
        {
            cmd.SetRoads(true, std::move(roadsBefore), m_document.Roads);
            cmd.SetTouchedCells(true, std::move(touchedBefore), m_document.TouchedCells);
        });
}

bool EnvironmentToolset::InsertRoadControlPoint(
    uint32_t index, const Math::Vector3& position)
{
    RoadEditData* road = m_document.FindRoad(m_settings.RoadId);
    if (!road || index > road->ControlPoints.size()) return false;
    std::vector<RoadEditData> roadsBefore;
    std::set<World::CellCoord> touchedBefore;
    return ExecuteDiscrete("Insert Road Control Point",
        [&]() { roadsBefore = m_document.Roads; touchedBefore = m_document.TouchedCells; },
        [&]()
        {
            RoadControlPointEdit cp;
            cp.Position = position;
            cp.Width = m_settings.RoadWidth;
            cp.ShoulderWidth = m_settings.RoadShoulderWidth;
            cp.SurfaceType = m_settings.RoadSurfaceType;
            road = m_document.FindRoad(m_settings.RoadId);
            road->ControlPoints.insert(road->ControlPoints.begin() + index, cp);
            MarkBrushCells(m_document, position.X, position.Z, std::max(4.0f, cp.Width));
        },
        [&](EnvironmentEditCommand& cmd)
        {
            cmd.SetRoads(true, std::move(roadsBefore), m_document.Roads);
            cmd.SetTouchedCells(true, std::move(touchedBefore), m_document.TouchedCells);
        });
}

bool EnvironmentToolset::MoveRoadControlPoint(
    uint32_t index, const Math::Vector3& position)
{
    RoadEditData* road = m_document.FindRoad(m_settings.RoadId);
    if (!road || index >= road->ControlPoints.size()) return false;
    std::vector<RoadEditData> roadsBefore;
    std::set<World::CellCoord> touchedBefore;
    return ExecuteDiscrete("Move Road Control Point",
        [&]() { roadsBefore = m_document.Roads; touchedBefore = m_document.TouchedCells; },
        [&]()
        {
            const Math::Vector3 old = road->ControlPoints[index].Position;
            road->ControlPoints[index].Position = position;
            MarkBrushCells(m_document, old.X, old.Z, std::max(4.0f, road->ControlPoints[index].Width));
            MarkBrushCells(m_document, position.X, position.Z,
                std::max(4.0f, road->ControlPoints[index].Width));
        },
        [&](EnvironmentEditCommand& cmd)
        {
            cmd.SetRoads(true, std::move(roadsBefore), m_document.Roads);
            cmd.SetTouchedCells(true, std::move(touchedBefore), m_document.TouchedCells);
        });
}

bool EnvironmentToolset::DeleteRoadControlPoint(uint32_t index)
{
    RoadEditData* road = m_document.FindRoad(m_settings.RoadId);
    if (!road || index >= road->ControlPoints.size() ||
        road->ControlPoints.size() <= 2u)
    {
        return false;
    }
    std::vector<RoadEditData> roadsBefore;
    std::set<World::CellCoord> touchedBefore;
    return ExecuteDiscrete("Delete Road Control Point",
        [&]() { roadsBefore = m_document.Roads; touchedBefore = m_document.TouchedCells; },
        [&]()
        {
            const Math::Vector3 old = road->ControlPoints[index].Position;
            road->ControlPoints.erase(road->ControlPoints.begin() + index);
            MarkBrushCells(m_document, old.X, old.Z, 8.0f);
        },
        [&](EnvironmentEditCommand& cmd)
        {
            cmd.SetRoads(true, std::move(roadsBefore), m_document.Roads);
            cmd.SetTouchedCells(true, std::move(touchedBefore), m_document.TouchedCells);
        });
}

bool EnvironmentToolset::SetRoadTangent(
    uint32_t index, const Math::Vector3& tangent, float length)
{
    RoadEditData* road = m_document.FindRoad(m_settings.RoadId);
    if (!road || index >= road->ControlPoints.size()) return false;
    std::vector<RoadEditData> roadsBefore;
    std::set<World::CellCoord> touchedBefore;
    return ExecuteDiscrete("Set Road Tangent",
        [&]() { roadsBefore = m_document.Roads; touchedBefore = m_document.TouchedCells; },
        [&]()
        {
            road->ControlPoints[index].Tangent = tangent;
            road->ControlPoints[index].TangentLength = std::max(0.0f, length);
            MarkBrushCells(m_document, road->ControlPoints[index].Position.X,
                road->ControlPoints[index].Position.Z, 8.0f);
        },
        [&](EnvironmentEditCommand& cmd)
        {
            cmd.SetRoads(true, std::move(roadsBefore), m_document.Roads);
            cmd.SetTouchedCells(true, std::move(touchedBefore), m_document.TouchedCells);
        });
}

bool EnvironmentToolset::SetRoadWidth(uint32_t index, float width)
{
    RoadEditData* road = m_document.FindRoad(m_settings.RoadId);
    if (!road || index >= road->ControlPoints.size()) return false;
    std::vector<RoadEditData> roadsBefore;
    std::set<World::CellCoord> touchedBefore;
    return ExecuteDiscrete("Set Road Width",
        [&]() { roadsBefore = m_document.Roads; touchedBefore = m_document.TouchedCells; },
        [&]()
        {
            road->ControlPoints[index].Width = std::clamp(width, 1.0f, 40.0f);
            MarkBrushCells(m_document, road->ControlPoints[index].Position.X,
                road->ControlPoints[index].Position.Z, road->ControlPoints[index].Width);
        },
        [&](EnvironmentEditCommand& cmd)
        {
            cmd.SetRoads(true, std::move(roadsBefore), m_document.Roads);
            cmd.SetTouchedCells(true, std::move(touchedBefore), m_document.TouchedCells);
        });
}

bool EnvironmentToolset::SetRoadSurface(uint32_t index, float surfaceType)
{
    RoadEditData* road = m_document.FindRoad(m_settings.RoadId);
    if (!road || index >= road->ControlPoints.size()) return false;
    std::vector<RoadEditData> roadsBefore;
    std::set<World::CellCoord> touchedBefore;
    return ExecuteDiscrete("Set Road Surface",
        [&]() { roadsBefore = m_document.Roads; touchedBefore = m_document.TouchedCells; },
        [&]()
        {
            road->ControlPoints[index].SurfaceType = std::clamp(surfaceType, 0.0f, 2.0f);
            MarkBrushCells(m_document, road->ControlPoints[index].Position.X,
                road->ControlPoints[index].Position.Z, 8.0f);
        },
        [&](EnvironmentEditCommand& cmd)
        {
            cmd.SetRoads(true, std::move(roadsBefore), m_document.Roads);
            cmd.SetTouchedCells(true, std::move(touchedBefore), m_document.TouchedCells);
        });
}

bool EnvironmentToolset::PlaceWater(
    const Math::Vector3& center, float radius, float waterLevel)
{
    const float r = std::max(1.0f, radius);
    std::vector<WaterEditData> watersBefore;
    std::set<World::CellCoord> touchedBefore;
    const float levelBefore = m_document.Config.WaterLevel;
    std::vector<uint32_t> ids;
    for (const auto& w : m_document.Waters) ids.push_back(w.Id);
    return ExecuteDiscrete("Place Water",
        [&]()
        {
            watersBefore = m_document.Waters;
            touchedBefore = m_document.TouchedCells;
        },
        [&]()
        {
            WaterEditData* target = nullptr;
            for (auto& w : m_document.Waters)
            {
                const Math::Vector3 d = w.Center - center;
                if (d.X * d.X + d.Z * d.Z <= (w.Radius + r) * (w.Radius + r))
                {
                    target = &w;
                    break;
                }
            }
            if (target)
            {
                target->Center = center;
                target->Radius = r;
                target->WaterLevel = waterLevel;
                target->Enabled = true;
            }
            else
            {
                WaterEditData water;
                water.Id = NextId(ids);
                water.Center = center;
                water.Radius = r;
                water.WaterLevel = waterLevel;
                water.Enabled = true;
                m_document.Waters.push_back(water);
            }
            m_document.Config.WaterLevel = waterLevel;
            MarkBrushCells(m_document, center.X, center.Z, r);
        },
        [&](EnvironmentEditCommand& cmd)
        {
            cmd.SetWaters(true, std::move(watersBefore), m_document.Waters);
            cmd.SetTouchedCells(true, std::move(touchedBefore), m_document.TouchedCells);
            cmd.SetWaterLevelChange(levelBefore, waterLevel);
        });
}

bool EnvironmentToolset::ResizeWater(uint32_t id, float radius)
{
    WaterEditData* water = m_document.FindWater(id);
    if (!water) return false;
    std::vector<WaterEditData> watersBefore;
    std::set<World::CellCoord> touchedBefore;
    return ExecuteDiscrete("Resize Water",
        [&]() { watersBefore = m_document.Waters; touchedBefore = m_document.TouchedCells; },
        [&]()
        {
            water = m_document.FindWater(id);
            water->Radius = std::max(1.0f, radius);
            MarkBrushCells(m_document, water->Center.X, water->Center.Z, water->Radius);
        },
        [&](EnvironmentEditCommand& cmd)
        {
            cmd.SetWaters(true, std::move(watersBefore), m_document.Waters);
            cmd.SetTouchedCells(true, std::move(touchedBefore), m_document.TouchedCells);
        });
}

bool EnvironmentToolset::RemoveWater(uint32_t id)
{
    if (!m_document.FindWater(id)) return false;
    std::vector<WaterEditData> watersBefore;
    std::set<World::CellCoord> touchedBefore;
    return ExecuteDiscrete("Remove Water",
        [&]() { watersBefore = m_document.Waters; touchedBefore = m_document.TouchedCells; },
        [&]()
        {
            const auto* water = m_document.FindWater(id);
            if (water) MarkBrushCells(m_document, water->Center.X, water->Center.Z, water->Radius);
            m_document.Waters.erase(std::remove_if(m_document.Waters.begin(),
                m_document.Waters.end(),
                [id](const WaterEditData& w) { return w.Id == id; }),
                m_document.Waters.end());
        },
        [&](EnvironmentEditCommand& cmd)
        {
            cmd.SetWaters(true, std::move(watersBefore), m_document.Waters);
            cmd.SetTouchedCells(true, std::move(touchedBefore), m_document.TouchedCells);
        });
}

bool EnvironmentToolset::SetWaterLevel(float level)
{
    std::vector<WaterEditData> watersBefore;
    const float levelBefore = m_document.Config.WaterLevel;
    return ExecuteDiscrete("Set Water Level",
        [&]() { watersBefore = m_document.Waters; },
        [&]()
        {
            m_document.Config.WaterLevel = level;
            for (auto& w : m_document.Waters) w.WaterLevel = level;
        },
        [&](EnvironmentEditCommand& cmd)
        {
            cmd.SetWaters(true, std::move(watersBefore), m_document.Waters);
            cmd.SetWaterLevelChange(levelBefore, level);
        });
}

bool EnvironmentToolset::PlaceActor(std::string name, const Math::Vector3& position,
    bool isNpc, std::string_view behaviorTree)
{
    if (name.empty()) return false;
    std::vector<EnvironmentActorEdit> actorsBefore;
    std::set<World::CellCoord> touchedBefore;
    return ExecuteDiscrete("Place Actor",
        [&]() { actorsBefore = m_document.Actors; touchedBefore = m_document.TouchedCells; },
        [&]()
        {
            EnvironmentActorEdit* actor = m_document.FindActor(name);
            if (!actor)
            {
                EnvironmentActorEdit created;
                created.Name = std::move(name);
                m_document.Actors.push_back(created);
                actor = &m_document.Actors.back();
            }
            actor->Position = position;
            actor->IsNpc = isNpc;
            actor->BehaviorTree = std::string(behaviorTree);
            m_document.MarkCellDirty(position.X, position.Z);
        },
        [&](EnvironmentEditCommand& cmd)
        {
            cmd.SetActors(true, std::move(actorsBefore), m_document.Actors);
            cmd.SetTouchedCells(true, std::move(touchedBefore), m_document.TouchedCells);
        });
}

bool EnvironmentToolset::Undo()
{
    if (m_playing) return false;
    const bool ok = m_commands.Undo();
    if (ok)
    {
        SyncWorld();
        Refresh();
    }
    return ok;
}

bool EnvironmentToolset::Redo()
{
    if (m_playing) return false;
    const bool ok = m_commands.Redo();
    if (ok)
    {
        SyncWorld();
        Refresh();
    }
    return ok;
}

void EnvironmentToolset::EnterPlay()
{
    if (m_playing) return;
    if (m_stroke) CommitStroke();
    m_playSnapshot.Document = m_document;
    m_playSnapshot.ActorTransforms.clear();
    if (m_world)
    {
        for (const auto& actor : m_document.Actors)
        {
            Scene::Entity entity = m_world->FindEntityByName(actor.Name);
            if (!entity.IsValid()) continue;
            if (const auto* transform =
                m_world->GetComponent<Scene::TransformComponent>(entity.GetId()))
            {
                m_playSnapshot.ActorTransforms.emplace_back(actor.Name, transform->Position);
            }
        }
    }
    m_playing = true;
}

void EnvironmentToolset::ExitPlay()
{
    if (!m_playing) return;
    m_playing = false;
    m_document = m_playSnapshot.Document;
    if (m_world)
    {
        for (const auto& [name, position] : m_playSnapshot.ActorTransforms)
        {
            Scene::Entity entity = m_world->FindEntityByName(name);
            if (!entity.IsValid()) continue;
            if (auto* transform =
                m_world->GetComponent<Scene::TransformComponent>(entity.GetId()))
            {
                transform->Position = position;
                transform->RefreshLocal();
            }
        }
    }
    SyncWorld();
    Refresh();
}

} // namespace Aether::Editor
