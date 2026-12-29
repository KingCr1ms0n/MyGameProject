#include "Editor/Tools/EnvironmentEditDocument.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <limits>
#include <map>
#include <sstream>
#include <utility>

#include "Scene/Component/CharacterComponent.h"
#include "Scene/Component/NpcComponent.h"
#include "Scene/Component/TransformComponent.h"
#include "World/Spline/RoadSpline.h"

namespace Aether::Editor
{

namespace
{

using Json = Scene::Serialization::JsonValue;

std::string Base64Encode(const std::vector<uint8_t>& bytes)
{
    static constexpr char kAlphabet[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve(((bytes.size() + 2u) / 3u) * 4u);
    for (std::size_t i = 0; i < bytes.size(); i += 3u)
    {
        const uint32_t b0 = bytes[i];
        const uint32_t b1 = i + 1u < bytes.size() ? bytes[i + 1u] : 0u;
        const uint32_t b2 = i + 2u < bytes.size() ? bytes[i + 2u] : 0u;
        const uint32_t triple = (b0 << 16) | (b1 << 8) | b2;
        out.push_back(kAlphabet[(triple >> 18) & 0x3Fu]);
        out.push_back(kAlphabet[(triple >> 12) & 0x3Fu]);
        out.push_back(i + 1u < bytes.size() ? kAlphabet[(triple >> 6) & 0x3Fu] : '=');
        out.push_back(i + 2u < bytes.size() ? kAlphabet[triple & 0x3Fu] : '=');
    }
    return out;
}

std::vector<uint8_t> Base64Decode(std::string_view text)
{
    auto value = [](char c) -> int32_t
    {
        if (c >= 'A' && c <= 'Z') return c - 'A';
        if (c >= 'a' && c <= 'z') return c - 'a' + 26;
        if (c >= '0' && c <= '9') return c - '0' + 52;
        if (c == '+') return 62;
        if (c == '/') return 63;
        return -1;
    };
    std::vector<uint8_t> out;
    out.reserve((text.size() / 4u) * 3u);
    uint32_t accum = 0;
    int bits = 0;
    for (char c : text)
    {
        if (c == '=' || c == '\r' || c == '\n') continue;
        const int32_t v = value(c);
        if (v < 0) return {};
        accum = (accum << 6) | static_cast<uint32_t>(v);
        bits += 6;
        if (bits >= 8)
        {
            bits -= 8;
            out.push_back(static_cast<uint8_t>((accum >> bits) & 0xFFu));
        }
    }
    return out;
}

template <typename T>
std::vector<uint8_t> PodBytes(const std::vector<T>& values)
{
    std::vector<uint8_t> bytes(values.size() * sizeof(T));
    if (!bytes.empty())
    {
        std::memcpy(bytes.data(), values.data(), bytes.size());
    }
    return bytes;
}

template <typename T>
std::vector<T> BytesToPod(const std::vector<uint8_t>& bytes)
{
    if (bytes.size() % sizeof(T) != 0) return {};
    std::vector<T> values(bytes.size() / sizeof(T));
    if (!values.empty())
    {
        std::memcpy(values.data(), bytes.data(), bytes.size());
    }
    return values;
}

Json Vec3Json(const Math::Vector3& v)
{
    Json array = Json::Array();
    array.PushBack(Json(static_cast<double>(v.X)));
    array.PushBack(Json(static_cast<double>(v.Y)));
    array.PushBack(Json(static_cast<double>(v.Z)));
    return array;
}

Math::Vector3 JsonVec3(const Json* node, const Math::Vector3& fallback = {})
{
    if (!node || !node->IsArray() || node->Size() < 3u) return fallback;
    const auto& a = node->GetArray();
    return { a[0].AsFloat(), a[1].AsFloat(), a[2].AsFloat() };
}

std::pair<uint32_t, uint32_t> GridRange(
    float lo, float hi, float spacing, uint32_t resolution) noexcept
{
    if (spacing <= 0.0f || resolution < 2u) return { 0u, 0u };
    const float g0 = std::ceil(lo / spacing);
    const float g1 = std::floor(hi / spacing);
    const uint32_t maxIndex = resolution - 1u;
    const uint32_t a = static_cast<uint32_t>(
        std::clamp(g0, 0.0f, static_cast<float>(maxIndex)));
    const uint32_t b = static_cast<uint32_t>(
        std::clamp(g1, 0.0f, static_cast<float>(maxIndex)));
    return a <= b ? std::make_pair(a, b) : std::make_pair(0u, 0u);
}

} // namespace

void EnvironmentEditDocument::EnsureDensityArrays()
{
    const std::size_t count = DensityMap.IsValid()
        ? static_cast<std::size_t>(DensityMap.GetResolution()) * DensityMap.GetResolution()
        : 0u;
    if (SpeciesIds.size() != count) SpeciesIds.assign(count, 0u);
}

void EnvironmentEditDocument::ResetToDefaults()
{
    TouchedCells.clear();
    Roads.clear();
    Waters.clear();
    Actors.clear();

    Config.TerrainResolution = std::max(2u, Config.TerrainResolution);
    Config.DensityResolution = std::max(2u, Config.DensityResolution);
    Config.CellSize = std::max(1.0f, Config.CellSize);
    Config.TerrainWorldSize = std::max(1.0f, Config.TerrainWorldSize);
    Config.DensityWorldSize = std::max(1.0f, Config.DensityWorldSize);

    Terrain.Resolution = Config.TerrainResolution;
    Terrain.WorldSize = Config.TerrainWorldSize;
    Terrain.MinHeight = -12.0f;
    Terrain.MaxHeight = 12.0f;
    Terrain.Origin = Math::Vector3::Zero();
    const std::size_t terrainCount =
        static_cast<std::size_t>(Terrain.Resolution) * Terrain.Resolution;
    Terrain.QuantizedHeights.assign(terrainCount, 32768u);
    Terrain.SplatWeights.assign(terrainCount * Scene::TerrainComponent::kLayerCount, 0u);
    for (std::size_t i = 0; i < terrainCount; ++i)
    {
        Terrain.SplatWeights[i * Scene::TerrainComponent::kLayerCount] = 255u;
    }

    DensityMap.Initialize(Config.DensityResolution, Config.DensityWorldSize,
        World::VegetationBiome::Grassland, 1337u);
    const std::size_t densityCount = static_cast<std::size_t>(Config.DensityResolution) *
        Config.DensityResolution;
    for (uint32_t z = 0; z < Config.DensityResolution; ++z)
    {
        for (uint32_t x = 0; x < Config.DensityResolution; ++x)
        {
            DensityMap.Set(x, z, 0.0f);
        }
    }
    SpeciesIds.assign(densityCount, 0u);

    Species.clear();
    Species.push_back({ 0u, "Oak", { 0.16f, 0.62f, 0.22f }, 0.55f, -1000.0f, 1000.0f, 42.0f });
    Species.push_back({ 1u, "Pine", { 0.10f, 0.40f, 0.18f }, 0.50f, -1000.0f, 1000.0f, 48.0f });
    Species.push_back({ 2u, "Shrub", { 0.35f, 0.78f, 0.32f }, 0.40f, -1000.0f, 1000.0f, 55.0f });
}

void EnvironmentEditDocument::Initialize(const Settings& config)
{
    Config = config;
    ResetToDefaults();
    // Provide a deterministic, editable starting landscape so the editor can
    // immediately sculpt/paint and so baseline edit tests have a reference.
    Terrain.GenerateProcedural(Config.TerrainResolution, Config.TerrainWorldSize, 8.0f);
    DensityMap.Initialize(Config.DensityResolution, Config.DensityWorldSize,
        World::VegetationBiome::Grassland, 1337u);
    EnsureDensityArrays();
    // Tag the covered cells as resident so the initial terrain is serialized.
    const int32_t cells = static_cast<int32_t>(
        std::ceil(Config.TerrainWorldSize / Config.CellSize));
    for (int32_t z = 0; z < cells; ++z)
    {
        for (int32_t x = 0; x < cells; ++x)
        {
            TouchedCells.insert({ x, z });
        }
    }
}

bool EnvironmentEditDocument::IsValid() const noexcept
{
    return Terrain.IsValid() && DensityMap.IsValid() &&
        SpeciesIds.size() ==
            static_cast<std::size_t>(DensityMap.GetResolution()) * DensityMap.GetResolution() &&
        Config.CellSize > 0.0f;
}

World::CellCoord EnvironmentEditDocument::CellOf(float x, float z) const noexcept
{
    const float c = std::max(1.0f, Config.CellSize);
    return { static_cast<int32_t>(std::floor(x / c)),
             static_cast<int32_t>(std::floor(z / c)) };
}

void EnvironmentEditDocument::MarkCellDirty(float x, float z)
{
    TouchedCells.insert(CellOf(x, z));
}

const EnvironmentSpeciesConfig* EnvironmentEditDocument::FindSpecies(uint32_t id) const noexcept
{
    for (const auto& s : Species)
    {
        if (s.Id == id) return &s;
    }
    return nullptr;
}

RoadEditData* EnvironmentEditDocument::FindRoad(uint32_t roadId) noexcept
{
    for (auto& r : Roads)
    {
        if (r.RoadId == roadId) return &r;
    }
    return nullptr;
}

const RoadEditData* EnvironmentEditDocument::FindRoad(uint32_t roadId) const noexcept
{
    for (const auto& r : Roads)
    {
        if (r.RoadId == roadId) return &r;
    }
    return nullptr;
}

WaterEditData* EnvironmentEditDocument::FindWater(uint32_t id) noexcept
{
    for (auto& w : Waters)
    {
        if (w.Id == id) return &w;
    }
    return nullptr;
}

const WaterEditData* EnvironmentEditDocument::FindWater(uint32_t id) const noexcept
{
    for (const auto& w : Waters)
    {
        if (w.Id == id) return &w;
    }
    return nullptr;
}

EnvironmentActorEdit* EnvironmentEditDocument::FindActor(std::string_view name) noexcept
{
    for (auto& a : Actors)
    {
        if (a.Name == name) return &a;
    }
    return nullptr;
}

std::vector<World::RoadControlPoint> EnvironmentEditDocument::ExpandRoadControlPoints(
    const RoadEditData& road) const noexcept
{
    std::vector<World::RoadControlPoint> result;
    result.reserve(road.ControlPoints.size() * 3u);
    const std::size_t n = road.ControlPoints.size();
    for (std::size_t i = 0; i < n; ++i)
    {
        const auto& p = road.ControlPoints[i];
        const World::RoadControlPoint base{
            p.Position, p.Width, p.ShoulderWidth, p.BankAngle, p.SurfaceType
        };
        if (p.TangentLength <= 0.0001f)
        {
            result.push_back(base);
            continue;
        }
        Math::Vector3 tangent = p.Tangent;
        if (tangent.LengthSquared() < 0.000001f)
        {
            // Derive direction from neighboring control points.
            const auto& prev = road.ControlPoints[(i + n - 1u) % n];
            const auto& next = road.ControlPoints[(i + 1u) % n];
            tangent = next.Position - prev.Position;
            tangent.Y = 0.0f;
        }
        const float len = tangent.Length();
        if (len < 0.0001f)
        {
            result.push_back(base);
            continue;
        }
        const Math::Vector3 offset = (tangent / len) * (p.TangentLength / 3.0f);
        World::RoadControlPoint before = base;
        before.Position = p.Position - offset;
        World::RoadControlPoint after = base;
        after.Position = p.Position + offset;
        result.push_back(before);
        result.push_back(base);
        result.push_back(after);
    }
    return result;
}

EnvironmentEditDocument::CellData EnvironmentEditDocument::BuildCell(
    World::CellCoord coord) const
{
    CellData cell;
    cell.Coord = coord;
    const float c = std::max(1.0f, Config.CellSize);
    const float x0 = static_cast<float>(coord.X) * c;
    const float x1 = static_cast<float>(coord.X + 1) * c;
    const float z0 = static_cast<float>(coord.Z) * c;
    const float z1 = static_cast<float>(coord.Z + 1) * c;

    if (Terrain.IsValid())
    {
        const float spacing = Terrain.Spacing();
        const auto [gx0, gx1] = GridRange(x0 - Terrain.Origin.X, x1 - Terrain.Origin.X,
            spacing, Terrain.Resolution);
        const auto [gz0, gz1] = GridRange(z0 - Terrain.Origin.Z, z1 - Terrain.Origin.Z,
            spacing, Terrain.Resolution);
        if (gx1 >= gx0 && gz1 >= gz0)
        {
            cell.TerrainX0 = gx0;
            cell.TerrainZ0 = gz0;
            cell.TerrainWidth = gx1 - gx0 + 1u;
            cell.TerrainHeight = gz1 - gz0 + 1u;
            for (uint32_t z = gz0; z <= gz1; ++z)
            {
                for (uint32_t x = gx0; x <= gx1; ++x)
                {
                    const std::size_t i = static_cast<std::size_t>(z) * Terrain.Resolution + x;
                    cell.TerrainHeights.push_back(Terrain.QuantizedHeights[i]);
                    for (uint32_t layer = 0; layer < Scene::TerrainComponent::kLayerCount; ++layer)
                    {
                        cell.TerrainSplat.push_back(
                            Terrain.SplatWeights[i * Scene::TerrainComponent::kLayerCount + layer]);
                    }
                }
            }
        }
    }

    if (DensityMap.IsValid())
    {
        const float spacing = DensityMap.GetWorldSize() /
            static_cast<float>(DensityMap.GetResolution() - 1u);
        const auto [dx0, dx1] = GridRange(x0, x1, spacing, DensityMap.GetResolution());
        const auto [dz0, dz1] = GridRange(z0, z1, spacing, DensityMap.GetResolution());
        if (dx1 >= dx0 && dz1 >= dz0)
        {
            cell.DensityX0 = dx0;
            cell.DensityZ0 = dz0;
            cell.DensityWidth = dx1 - dx0 + 1u;
            cell.DensityHeight = dz1 - dz0 + 1u;
            for (uint32_t z = dz0; z <= dz1; ++z)
            {
                for (uint32_t x = dx0; x <= dx1; ++x)
                {
                    const std::size_t i = static_cast<std::size_t>(z) * DensityMap.GetResolution() + x;
                    cell.DensityValues.push_back(DensityMap.At(x, z));
                    cell.DensitySpecies.push_back(
                        i < SpeciesIds.size() ? SpeciesIds[i] : 0u);
                }
            }
        }
    }

    for (const auto& road : Roads)
    {
        bool belongs = false;
        const std::size_t n = road.ControlPoints.size();
        for (std::size_t i = 0; i < n && !belongs; ++i)
        {
            const Math::Vector3 a = road.ControlPoints[i].Position;
            const Math::Vector3 b = road.ControlPoints[(i + 1u) % n].Position;
            const int steps = road.Closed || i + 1u < n
                ? std::max(1, static_cast<int>(std::ceil((b - a).Length() / 4.0f)))
                : 1;
            for (int s = 0; s <= steps && !belongs; ++s)
            {
                const float t = static_cast<float>(s) / static_cast<float>(steps);
                const Math::Vector3 p = a + (b - a) * t;
                if (CellOf(p.X, p.Z) == coord) belongs = true;
            }
        }
        if (belongs) cell.RoadIds.push_back(road.RoadId);
    }

    for (const auto& water : Waters)
    {
        if (!water.Enabled) continue;
        const float reach = std::max(0.0f, water.Radius);
        const int32_t minX = static_cast<int32_t>(std::floor((water.Center.X - reach) / c));
        const int32_t maxX = static_cast<int32_t>(std::floor((water.Center.X + reach) / c));
        const int32_t minZ = static_cast<int32_t>(std::floor((water.Center.Z - reach) / c));
        const int32_t maxZ = static_cast<int32_t>(std::floor((water.Center.Z + reach) / c));
        if (coord.X >= minX && coord.X <= maxX && coord.Z >= minZ && coord.Z <= maxZ)
        {
            cell.WaterIds.push_back(water.Id);
        }
    }

    for (const auto& actor : Actors)
    {
        if (CellOf(actor.Position.X, actor.Position.Z) == coord)
        {
            cell.ActorNames.push_back(actor.Name);
        }
    }
    return cell;
}

std::vector<EnvironmentEditDocument::CellData> EnvironmentEditDocument::BuildCells() const
{
    std::vector<CellData> cells;
    cells.reserve(TouchedCells.size());
    for (World::CellCoord coord : TouchedCells)
    {
        cells.push_back(BuildCell(coord));
    }
    return cells;
}

void EnvironmentEditDocument::ApplyCell(const CellData& cell)
{
    const std::size_t terrainRect =
        static_cast<std::size_t>(cell.TerrainWidth) * cell.TerrainHeight;
    if (cell.TerrainHeights.size() == terrainRect &&
        cell.TerrainSplat.size() == terrainRect * Scene::TerrainComponent::kLayerCount &&
        Terrain.IsValid())
    {
        for (uint32_t z = 0; z < cell.TerrainHeight; ++z)
        {
            for (uint32_t x = 0; x < cell.TerrainWidth; ++x)
            {
                const uint32_t gx = cell.TerrainX0 + x;
                const uint32_t gz = cell.TerrainZ0 + z;
                if (gx >= Terrain.Resolution || gz >= Terrain.Resolution) continue;
                const std::size_t rect = static_cast<std::size_t>(z) * cell.TerrainWidth + x;
                const std::size_t dst = static_cast<std::size_t>(gz) * Terrain.Resolution + gx;
                Terrain.QuantizedHeights[dst] = cell.TerrainHeights[rect];
                for (uint32_t layer = 0; layer < Scene::TerrainComponent::kLayerCount; ++layer)
                {
                    Terrain.SplatWeights[dst * Scene::TerrainComponent::kLayerCount + layer] =
                        cell.TerrainSplat[rect * Scene::TerrainComponent::kLayerCount + layer];
                }
            }
        }
    }

    const std::size_t densityRect =
        static_cast<std::size_t>(cell.DensityWidth) * cell.DensityHeight;
    if (cell.DensityValues.size() == densityRect &&
        cell.DensitySpecies.size() == densityRect &&
        DensityMap.IsValid())
    {
        EnsureDensityArrays();
        for (uint32_t z = 0; z < cell.DensityHeight; ++z)
        {
            for (uint32_t x = 0; x < cell.DensityWidth; ++x)
            {
                const uint32_t gx = cell.DensityX0 + x;
                const uint32_t gz = cell.DensityZ0 + z;
                if (gx >= DensityMap.GetResolution() || gz >= DensityMap.GetResolution()) continue;
                const std::size_t rect = static_cast<std::size_t>(z) * cell.DensityWidth + x;
                const std::size_t dst =
                    static_cast<std::size_t>(gz) * DensityMap.GetResolution() + gx;
                DensityMap.Set(gx, gz, cell.DensityValues[rect]);
                SpeciesIds[dst] = cell.DensitySpecies[rect];
            }
        }
    }
}

bool EnvironmentEditDocument::ApplyCells(const std::vector<CellData>& cells)
{
    if (!IsValid()) return false;
    for (const auto& cell : cells)
    {
        ApplyCell(cell);
        TouchedCells.insert(cell.Coord);
    }
    return true;
}

Json EnvironmentEditDocument::ToJson() const
{
    Json root = Json::Object();
    Json cfg = Json::Object();
    cfg["terrainResolution"] = Json(static_cast<double>(Config.TerrainResolution));
    cfg["terrainWorldSize"] = Json(static_cast<double>(Config.TerrainWorldSize));
    cfg["densityResolution"] = Json(static_cast<double>(Config.DensityResolution));
    cfg["densityWorldSize"] = Json(static_cast<double>(Config.DensityWorldSize));
    cfg["cellSize"] = Json(static_cast<double>(Config.CellSize));
    cfg["waterLevel"] = Json(static_cast<double>(Config.WaterLevel));
    cfg["minHeight"] = Json(static_cast<double>(Terrain.MinHeight));
    cfg["maxHeight"] = Json(static_cast<double>(Terrain.MaxHeight));
    root["config"] = std::move(cfg);

    Json speciesArray = Json::Array();
    for (const auto& s : Species)
    {
        Json item = Json::Object();
        item["id"] = Json(static_cast<double>(s.Id));
        item["name"] = Json(s.Name);
        item["color"] = Vec3Json(s.Color);
        item["density"] = Json(static_cast<double>(s.Density));
        item["minHeight"] = Json(static_cast<double>(s.MinHeight));
        item["maxHeight"] = Json(static_cast<double>(s.MaxHeight));
        item["maxSlopeDegrees"] = Json(static_cast<double>(s.MaxSlopeDegrees));
        speciesArray.PushBack(std::move(item));
    }
    root["species"] = std::move(speciesArray);

    Json cellsArray = Json::Array();
    for (const auto& cell : BuildCells())
    {
        Json item = Json::Object();
        item["x"] = Json(static_cast<double>(cell.Coord.X));
        item["z"] = Json(static_cast<double>(cell.Coord.Z));
        item["terrainX0"] = Json(static_cast<double>(cell.TerrainX0));
        item["terrainZ0"] = Json(static_cast<double>(cell.TerrainZ0));
        item["terrainWidth"] = Json(static_cast<double>(cell.TerrainWidth));
        item["terrainHeight"] = Json(static_cast<double>(cell.TerrainHeight));
        item["terrainHeights"] = Json(Base64Encode(PodBytes(cell.TerrainHeights)));
        item["terrainSplat"] = Json(Base64Encode(cell.TerrainSplat));
        item["densityX0"] = Json(static_cast<double>(cell.DensityX0));
        item["densityZ0"] = Json(static_cast<double>(cell.DensityZ0));
        item["densityWidth"] = Json(static_cast<double>(cell.DensityWidth));
        item["densityHeight"] = Json(static_cast<double>(cell.DensityHeight));
        item["densityValues"] = Json(Base64Encode(PodBytes(cell.DensityValues)));
        item["densitySpecies"] = Json(Base64Encode(cell.DensitySpecies));

        Json roadIds = Json::Array();
        for (uint32_t id : cell.RoadIds) roadIds.PushBack(Json(static_cast<double>(id)));
        item["roadIds"] = std::move(roadIds);
        Json waterIds = Json::Array();
        for (uint32_t id : cell.WaterIds) waterIds.PushBack(Json(static_cast<double>(id)));
        item["waterIds"] = std::move(waterIds);
        Json actorNames = Json::Array();
        for (const auto& name : cell.ActorNames) actorNames.PushBack(Json(name));
        item["actorNames"] = std::move(actorNames);
        cellsArray.PushBack(std::move(item));
    }
    root["cells"] = std::move(cellsArray);

    Json roadsArray = Json::Array();
    for (const auto& road : Roads)
    {
        Json item = Json::Object();
        item["roadId"] = Json(static_cast<double>(road.RoadId));
        item["closed"] = Json(road.Closed);
        Json points = Json::Array();
        for (const auto& p : road.ControlPoints)
        {
            Json cp = Json::Object();
            cp["position"] = Vec3Json(p.Position);
            cp["width"] = Json(static_cast<double>(p.Width));
            cp["shoulderWidth"] = Json(static_cast<double>(p.ShoulderWidth));
            cp["bankAngle"] = Json(static_cast<double>(p.BankAngle));
            cp["surfaceType"] = Json(static_cast<double>(p.SurfaceType));
            cp["tangent"] = Vec3Json(p.Tangent);
            cp["tangentLength"] = Json(static_cast<double>(p.TangentLength));
            points.PushBack(std::move(cp));
        }
        item["controlPoints"] = std::move(points);
        roadsArray.PushBack(std::move(item));
    }
    root["roads"] = std::move(roadsArray);

    Json watersArray = Json::Array();
    for (const auto& water : Waters)
    {
        Json item = Json::Object();
        item["id"] = Json(static_cast<double>(water.Id));
        item["center"] = Vec3Json(water.Center);
        item["radius"] = Json(static_cast<double>(water.Radius));
        item["waterLevel"] = Json(static_cast<double>(water.WaterLevel));
        item["enabled"] = Json(water.Enabled);
        watersArray.PushBack(std::move(item));
    }
    root["waters"] = std::move(watersArray);

    Json actorsArray = Json::Array();
    for (const auto& actor : Actors)
    {
        Json item = Json::Object();
        item["name"] = Json(actor.Name);
        item["position"] = Vec3Json(actor.Position);
        item["isNpc"] = Json(actor.IsNpc);
        item["behaviorTree"] = Json(actor.BehaviorTree);
        actorsArray.PushBack(std::move(item));
    }
    root["actors"] = std::move(actorsArray);
    return root;
}

bool EnvironmentEditDocument::FromJson(const Json& root, std::string& error)
{
    if (!root.IsObject())
    {
        error = "environment document root must be an object";
        return false;
    }
    const Json* cfg = root.Find("config");
    if (!cfg || !cfg->IsObject())
    {
        error = "environment document missing config";
        return false;
    }
    Settings loaded;
    loaded.TerrainResolution = cfg->Find("terrainResolution")
        ? cfg->Find("terrainResolution")->AsUInt(loaded.TerrainResolution) : loaded.TerrainResolution;
    loaded.TerrainWorldSize = cfg->Find("terrainWorldSize")
        ? cfg->Find("terrainWorldSize")->AsFloat(loaded.TerrainWorldSize) : loaded.TerrainWorldSize;
    loaded.DensityResolution = cfg->Find("densityResolution")
        ? cfg->Find("densityResolution")->AsUInt(loaded.DensityResolution) : loaded.DensityResolution;
    loaded.DensityWorldSize = cfg->Find("densityWorldSize")
        ? cfg->Find("densityWorldSize")->AsFloat(loaded.DensityWorldSize) : loaded.DensityWorldSize;
    loaded.CellSize = cfg->Find("cellSize")
        ? cfg->Find("cellSize")->AsFloat(loaded.CellSize) : loaded.CellSize;
    loaded.WaterLevel = cfg->Find("waterLevel")
        ? cfg->Find("waterLevel")->AsFloat(loaded.WaterLevel) : loaded.WaterLevel;

    Config = loaded;
    ResetToDefaults();
    Config.WaterLevel = loaded.WaterLevel;
    Terrain.MinHeight = cfg->Find("minHeight") ? cfg->Find("minHeight")->AsFloat() : -12.0f;
    Terrain.MaxHeight = cfg->Find("maxHeight") ? cfg->Find("maxHeight")->AsFloat() : 12.0f;
    if (Terrain.MaxHeight <= Terrain.MinHeight)
    {
        error = "invalid terrain height range";
        return false;
    }

    if (const Json* speciesArray = root.Find("species"); speciesArray && speciesArray->IsArray())
    {
        Species.clear();
        for (const auto& item : speciesArray->GetArray())
        {
            EnvironmentSpeciesConfig s;
            s.Id = item.Find("id") ? item.Find("id")->AsUInt() : 0u;
            s.Name = item.Find("name") ? item.Find("name")->AsString() : "";
            s.Color = JsonVec3(item.Find("color"), s.Color);
            s.Density = item.Find("density") ? item.Find("density")->AsFloat() : 0.5f;
            s.MinHeight = item.Find("minHeight") ? item.Find("minHeight")->AsFloat() : -1000.0f;
            s.MaxHeight = item.Find("maxHeight") ? item.Find("maxHeight")->AsFloat() : 1000.0f;
            s.MaxSlopeDegrees = item.Find("maxSlopeDegrees")
                ? item.Find("maxSlopeDegrees")->AsFloat() : 45.0f;
            Species.push_back(std::move(s));
        }
    }

    std::vector<CellData> cells;
    if (const Json* cellsArray = root.Find("cells"); cellsArray && cellsArray->IsArray())
    {
        for (const auto& item : cellsArray->GetArray())
        {
            CellData cell;
            cell.Coord = {
                item.Find("x") ? item.Find("x")->AsInt() : 0,
                item.Find("z") ? item.Find("z")->AsInt() : 0
            };
            cell.TerrainX0 = item.Find("terrainX0") ? item.Find("terrainX0")->AsUInt() : 0u;
            cell.TerrainZ0 = item.Find("terrainZ0") ? item.Find("terrainZ0")->AsUInt() : 0u;
            cell.TerrainWidth = item.Find("terrainWidth") ? item.Find("terrainWidth")->AsUInt() : 0u;
            cell.TerrainHeight = item.Find("terrainHeight") ? item.Find("terrainHeight")->AsUInt() : 0u;
            if (const Json* v = item.Find("terrainHeights"))
            {
                auto bytes = Base64Decode(v->AsString());
                cell.TerrainHeights = BytesToPod<uint16_t>(bytes);
            }
            if (const Json* v = item.Find("terrainSplat"))
            {
                cell.TerrainSplat = Base64Decode(v->AsString());
            }
            cell.DensityX0 = item.Find("densityX0") ? item.Find("densityX0")->AsUInt() : 0u;
            cell.DensityZ0 = item.Find("densityZ0") ? item.Find("densityZ0")->AsUInt() : 0u;
            cell.DensityWidth = item.Find("densityWidth") ? item.Find("densityWidth")->AsUInt() : 0u;
            cell.DensityHeight = item.Find("densityHeight") ? item.Find("densityHeight")->AsUInt() : 0u;
            if (const Json* v = item.Find("densityValues"))
            {
                cell.DensityValues = BytesToPod<float>(Base64Decode(v->AsString()));
            }
            if (const Json* v = item.Find("densitySpecies"))
            {
                cell.DensitySpecies = Base64Decode(v->AsString());
            }
            if (const Json* v = item.Find("roadIds"); v && v->IsArray())
            {
                for (const auto& id : v->GetArray()) cell.RoadIds.push_back(id.AsUInt());
            }
            if (const Json* v = item.Find("waterIds"); v && v->IsArray())
            {
                for (const auto& id : v->GetArray()) cell.WaterIds.push_back(id.AsUInt());
            }
            if (const Json* v = item.Find("actorNames"); v && v->IsArray())
            {
                for (const auto& name : v->GetArray()) cell.ActorNames.push_back(name.AsString());
            }
            cells.push_back(std::move(cell));
        }
    }
    if (!ApplyCells(cells))
    {
        error = "failed to apply serialized environment cells";
        return false;
    }

    if (const Json* roadsArray = root.Find("roads"); roadsArray && roadsArray->IsArray())
    {
        for (const auto& item : roadsArray->GetArray())
        {
            RoadEditData road;
            road.RoadId = item.Find("roadId") ? item.Find("roadId")->AsUInt() : 0u;
            road.Closed = item.Find("closed") ? item.Find("closed")->AsBool() : false;
            if (const Json* pts = item.Find("controlPoints"); pts && pts->IsArray())
            {
                for (const auto& p : pts->GetArray())
                {
                    RoadControlPointEdit cp;
                    cp.Position = JsonVec3(p.Find("position"));
                    cp.Width = p.Find("width") ? p.Find("width")->AsFloat() : 6.0f;
                    cp.ShoulderWidth = p.Find("shoulderWidth")
                        ? p.Find("shoulderWidth")->AsFloat() : 1.0f;
                    cp.BankAngle = p.Find("bankAngle") ? p.Find("bankAngle")->AsFloat() : 0.0f;
                    cp.SurfaceType = p.Find("surfaceType")
                        ? p.Find("surfaceType")->AsFloat() : 0.0f;
                    cp.Tangent = JsonVec3(p.Find("tangent"));
                    cp.TangentLength = p.Find("tangentLength")
                        ? p.Find("tangentLength")->AsFloat() : 0.0f;
                    road.ControlPoints.push_back(cp);
                }
            }
            if (!FindRoad(road.RoadId)) Roads.push_back(std::move(road));
        }
    }

    if (const Json* watersArray = root.Find("waters"); watersArray && watersArray->IsArray())
    {
        for (const auto& item : watersArray->GetArray())
        {
            WaterEditData water;
            water.Id = item.Find("id") ? item.Find("id")->AsUInt() : 0u;
            water.Center = JsonVec3(item.Find("center"));
            water.Radius = item.Find("radius") ? item.Find("radius")->AsFloat() : 18.0f;
            water.WaterLevel = item.Find("waterLevel")
                ? item.Find("waterLevel")->AsFloat() : Config.WaterLevel;
            water.Enabled = item.Find("enabled") ? item.Find("enabled")->AsBool() : true;
            if (!FindWater(water.Id)) Waters.push_back(std::move(water));
        }
    }

    if (const Json* actorsArray = root.Find("actors"); actorsArray && actorsArray->IsArray())
    {
        for (const auto& item : actorsArray->GetArray())
        {
            EnvironmentActorEdit actor;
            actor.Name = item.Find("name") ? item.Find("name")->AsString() : "";
            actor.Position = JsonVec3(item.Find("position"));
            actor.IsNpc = item.Find("isNpc") ? item.Find("isNpc")->AsBool() : false;
            actor.BehaviorTree = item.Find("behaviorTree")
                ? item.Find("behaviorTree")->AsString() : "";
            if (!actor.Name.empty() && !FindActor(actor.Name)) Actors.push_back(std::move(actor));
        }
    }

    if (!IsValid())
    {
        error = "deserialized environment document is invalid";
        return false;
    }
    return true;
}

bool EnvironmentEditDocument::SaveToFile(
    const std::filesystem::path& path, std::string& error) const
{
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    if (!file)
    {
        error = "cannot open environment document for writing: " + path.string();
        return false;
    }
    file << ToJson().Dump(2);
    if (!file)
    {
        error = "failed writing environment document: " + path.string();
        return false;
    }
    return true;
}

bool EnvironmentEditDocument::LoadFromFile(
    const std::filesystem::path& path, std::string& error)
{
    std::ifstream file(path, std::ios::binary);
    if (!file)
    {
        error = "cannot open environment document: " + path.string();
        return false;
    }
    std::ostringstream buffer;
    buffer << file.rdbuf();
    Json root;
    if (!Json::Parse(buffer.str(), root, error)) return false;
    return FromJson(root, error);
}

void EnvironmentEditDocument::ApplyToWorld(Scene::World& world) const
{
    if (!IsValid()) return;
    // Opt-in: an untouched document (e.g. loading the legacy manor scene)
    // does not inject a flat terrain plane into the world.
    if (!TouchedCells.empty())
    {
        Scene::Entity terrainEntity = world.FindEntityByName(kTerrainEntityName);
        if (!terrainEntity.IsValid())
        {
            terrainEntity = world.CreateEntity(kTerrainEntityName);
        }
        auto& transform = world.AddComponent<Scene::TransformComponent>(terrainEntity.GetId());
        transform.Position = Terrain.Origin;
        transform.RefreshLocal();
        world.AddComponent<Scene::TerrainComponent>(terrainEntity.GetId()) = Terrain;
    }

    for (const auto& actor : Actors)
    {
        Scene::Entity entity = actor.Name.empty()
            ? Scene::Entity{} : world.FindEntityByName(actor.Name);
        if (!entity.IsValid()) entity = world.CreateEntity(actor.Name);
        auto& actorTransform = world.AddComponent<Scene::TransformComponent>(entity.GetId());
        actorTransform.Position = actor.Position;
        actorTransform.RefreshLocal();
        if (actor.IsNpc)
        {
            auto& npc = world.AddComponent<Scene::NpcComponent>(entity.GetId());
            npc.BehaviorTree = actor.BehaviorTree;
        }
        else
        {
            auto& character = world.AddComponent<Scene::CharacterComponent>(entity.GetId());
            character.Mode = Scene::CharacterComponent::ControlMode::Character;
        }
    }
}

void EnvironmentEditDocument::SyncFromWorld(Scene::World& world)
{
    const Scene::Entity terrainEntity = world.FindEntityByName(kTerrainEntityName);
    if (terrainEntity.IsValid())
    {
        if (const auto* terrain = world.GetComponent<Scene::TerrainComponent>(terrainEntity.GetId());
            terrain && terrain->IsValid())
        {
            Terrain = *terrain;
        }
    }
    for (auto& actor : Actors)
    {
        const Scene::Entity entity = world.FindEntityByName(actor.Name);
        if (!entity.IsValid()) continue;
        if (const auto* transform = world.GetComponent<Scene::TransformComponent>(entity.GetId()))
        {
            actor.Position = transform->Position;
        }
    }
}

} // namespace Aether::Editor
