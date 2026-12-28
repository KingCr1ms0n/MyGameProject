#pragma once

#include <cstdint>
#include <vector>

#include "Core/Math/Vector3.h"
#include "World/Spline/RoadTypes.h"

namespace Aether::World
{

// OW-015 Catmull-Rom road spline with arc-length parameterization and a
// stable banked frame. Control point XZ defines the horizontal path; the Y
// component is only a hint because OW-015 conforms the road surface to the
// OW-010 ITerrainQuery. Width, shoulder, bank and surface type interpolate
// linearly per span.
class RoadSpline
{
public:
    void Initialize(uint32_t roadId,
        const std::vector<RoadControlPoint>& controlPoints,
        bool closed = false,
        uint32_t arcSamplesPerSegment = 24u);

    void Shutdown() noexcept;

    uint32_t GetId() const noexcept { return m_id; }
    bool IsValid() const noexcept { return m_arcLengths.size() >= 2u; }
    bool IsClosed() const noexcept { return m_closed; }
    uint32_t GetControlPointCount() const noexcept {
        return static_cast<uint32_t>(m_controlPoints.size());
    }
    const RoadControlPoint& GetControlPoint(uint32_t index) const noexcept {
        return m_controlPoints[index];
    }
    float GetTotalLength() const noexcept { return m_totalLength; }
    float GetArcSamplesPerSegment() const noexcept {
        return static_cast<float>(m_arcSamplesPerSegment);
    }

    // Raw Catmull-Rom parameter u in [0, segments]. At integer u the curve
    // passes exactly through the corresponding control point.
    Math::Vector3 EvaluateRaw(float u) const noexcept;
    Math::Vector3 DerivativeRaw(float u) const noexcept;

    // Arc-length parameterized sampling: distance in [0, TotalLength].
    RoadFrame FrameAtDistance(float distance) const noexcept;
    Math::Vector3 PositionAtDistance(float distance) const noexcept;
    Math::Vector3 TangentAtDistance(float distance) const noexcept;
    Math::Vector3 NormalAtDistance(float distance) const noexcept;
    float CurvatureAtDistance(float distance) const noexcept;

    // Normalized sampling s in [0, 1].
    RoadFrame FrameAtNormalized(float s) const noexcept {
        return FrameAtDistance(Math::Clamp(s, 0.0f, 1.0f) * m_totalLength);
    }

    // Closest point on the centerline to a world XZ position; returns arc
    // length and squared horizontal distance.
    float FindClosestDistance(const Math::Vector2& xz,
        float& outDistanceSquared) const noexcept;

    float GetParamAtDistance(float distance) const noexcept;
    float GetDistanceAtParam(float u) const noexcept;

private:
    uint32_t GetSpanCount() const noexcept;
    void RebuildArcTable() noexcept;
    void GetSpanControlPoints(uint32_t span, Math::Vector3& p0,
        Math::Vector3& p1, Math::Vector3& p2, Math::Vector3& p3) const noexcept;
    void InterpolateAttributes(float u, RoadFrame& frame) const noexcept;
    float ClampU(float u) const noexcept;

    uint32_t m_id = 0;
    bool m_closed = false;
    uint32_t m_arcSamplesPerSegment = 24u;
    std::vector<RoadControlPoint> m_controlPoints;

    // Cumulative arc length at uniform u steps: entry k has u = k / samplesPerSegment.
    std::vector<float> m_arcLengths;
    float m_totalLength = 0.0f;
};

} // namespace Aether::World
