#pragma once

#include <cstdint>
#include <vector>

#include "Core/Math/Vector2.h"
#include "World/Spline/RoadSpline.h"
#include "World/Spline/RoadTypes.h"
#include "World/Terrain/ITerrainQuery.h"

namespace Aether::World
{

// OW-015 road/terrain conformance and earthworks.
//
// The longitudinal center profile is sampled from ITerrainQuery::HeightAt,
// moving-average smoothed and grade-limited. Each cross-section is then
// conformed laterally: crowned pavement, sloped shoulder, smooth transition
// into untouched terrain. Two heights are produced per station:
//   - EarthworkDelta: signed cut/fill relative to raw terrain (negative = cut)
//     to feed OW-010 terrain modification / OW-020 baking.
//   - SurfaceHeight: rendered road height, clamped to at least
//     terrain + ConformOffset on the roadway so the road never intersects raw
//     terrain even before earthworks are applied.
class RoadTerrainConform
{
public:
    void Build(const std::vector<RoadSpline>& roads,
        const ITerrainQuery& terrain, const RoadConfig& config);
    void Clear() noexcept;

    bool IsBuilt() const noexcept { return !m_stations.empty(); }
    uint32_t GetStationCount() const noexcept {
        return static_cast<uint32_t>(m_stations.size());
    }
    const std::vector<RoadConformStation>& GetStations() const noexcept {
        return m_stations;
    }
    float GetMaxClearanceError() const noexcept { return m_maxClearanceError; }
    float GetCutVolume() const noexcept { return m_cutVolume; }
    float GetFillVolume() const noexcept { return m_fillVolume; }

    // Signed earthwork height delta at a world XZ position (0 outside roads).
    float EarthworkHeightAt(float x, float z) const noexcept;

    // Lateral position in meters for a normalized RoadStations::Lateral stop.
    static float LateralMeters(float normalized, float halfWidth,
        float shoulderWidth, float blendWidth) noexcept;

    // Material weights (paved, shoulder, natural terrain) for |normalized|.
    static void SurfaceWeights(float absNormalized,
        float& outPaved, float& outShoulder, float& outTerrain) noexcept;

private:
    std::vector<RoadConformStation> m_stations;
    float m_maxClearanceError = 0.0f;
    float m_cutVolume = 0.0f;
    float m_fillVolume = 0.0f;
};

} // namespace Aether::World
