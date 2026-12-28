#include "World/Spline/RoadSpline.h"

#include <algorithm>
#include <cmath>

namespace Aether::World
{

namespace
{

constexpr Math::Vector3 kUp{ 0.0f, 1.0f, 0.0f };

Math::Vector3 CatmullRom(const Math::Vector3& p0, const Math::Vector3& p1,
    const Math::Vector3& p2, const Math::Vector3& p3, float t) noexcept
{
    const float t2 = t * t;
    const float t3 = t2 * t;
    return (p1 * 2.0f +
        (p2 - p0) * t +
        (p0 * 2.0f - p1 * 5.0f + p2 * 4.0f - p3) * t2 +
        (p0 * -1.0f + p1 * 3.0f - p2 * 3.0f + p3) * t3) * 0.5f;
}

Math::Vector3 CatmullRomDerivative(const Math::Vector3& p0,
    const Math::Vector3& p1, const Math::Vector3& p2,
    const Math::Vector3& p3, float t) noexcept
{
    const float t2 = t * t;
    return ((p2 - p0) +
        (p0 * 2.0f - p1 * 5.0f + p2 * 4.0f - p3) * (2.0f * t) +
        (p0 * -1.0f + p1 * 3.0f - p2 * 3.0f + p3) * (3.0f * t2)) * 0.5f;
}

} // namespace

void RoadSpline::Initialize(uint32_t roadId,
    const std::vector<RoadControlPoint>& controlPoints,
    bool closed, uint32_t arcSamplesPerSegment)
{
    m_id = roadId;
    m_closed = closed;
    m_arcSamplesPerSegment = std::max(4u, arcSamplesPerSegment);
    m_controlPoints = controlPoints;
    if (m_closed && m_controlPoints.size() < 3u) m_closed = false;
    RebuildArcTable();
}

void RoadSpline::Shutdown() noexcept
{
    m_controlPoints.clear();
    m_arcLengths.clear();
    m_totalLength = 0.0f;
    m_id = 0;
    m_closed = false;
}

uint32_t RoadSpline::GetSpanCount() const noexcept
{
    if (m_controlPoints.size() < 2u) return 0u;
    return m_closed ? static_cast<uint32_t>(m_controlPoints.size())
                    : static_cast<uint32_t>(m_controlPoints.size() - 1u);
}

float RoadSpline::ClampU(float u) const noexcept
{
    const float spans = static_cast<float>(GetSpanCount());
    if (spans <= 0.0f) return 0.0f;
    if (m_closed)
    {
        float wrapped = std::fmod(u, spans);
        if (wrapped < 0.0f) wrapped += spans;
        return wrapped;
    }
    return Math::Clamp(u, 0.0f, spans);
}

void RoadSpline::GetSpanControlPoints(uint32_t span, Math::Vector3& p0,
    Math::Vector3& p1, Math::Vector3& p2, Math::Vector3& p3) const noexcept
{
    const uint32_t count = static_cast<uint32_t>(m_controlPoints.size());
    const auto index = [this, count](int32_t i) -> uint32_t
    {
        if (m_closed)
        {
            int32_t wrapped = i % static_cast<int32_t>(count);
            if (wrapped < 0) wrapped += static_cast<int32_t>(count);
            return static_cast<uint32_t>(wrapped);
        }
        return static_cast<uint32_t>(Math::Clamp(
            static_cast<float>(i), 0.0f, static_cast<float>(count - 1u)));
    };
    p0 = m_controlPoints[index(static_cast<int32_t>(span) - 1)].Position;
    p1 = m_controlPoints[index(static_cast<int32_t>(span))].Position;
    p2 = m_controlPoints[index(static_cast<int32_t>(span) + 1)].Position;
    p3 = m_controlPoints[index(static_cast<int32_t>(span) + 2)].Position;
}

Math::Vector3 RoadSpline::EvaluateRaw(float u) const noexcept
{
    const uint32_t spans = GetSpanCount();
    if (spans == 0u) return m_controlPoints.empty() ? Math::Vector3::Zero()
                                                    : m_controlPoints[0].Position;
    u = ClampU(u);
    uint32_t span = static_cast<uint32_t>(std::floor(u));
    if (span >= spans) span = m_closed ? 0u : spans - 1u;
    const float t = u - static_cast<float>(span);
    Math::Vector3 p0, p1, p2, p3;
    GetSpanControlPoints(span, p0, p1, p2, p3);
    return CatmullRom(p0, p1, p2, p3, t);
}

Math::Vector3 RoadSpline::DerivativeRaw(float u) const noexcept
{
    const uint32_t spans = GetSpanCount();
    if (spans == 0u) return Math::Vector3{ 0.0f, 0.0f, 1.0f };
    u = ClampU(u);
    uint32_t span = static_cast<uint32_t>(std::floor(u));
    if (span >= spans) span = m_closed ? 0u : spans - 1u;
    const float t = u - static_cast<float>(span);
    Math::Vector3 p0, p1, p2, p3;
    GetSpanControlPoints(span, p0, p1, p2, p3);
    return CatmullRomDerivative(p0, p1, p2, p3, t);
}

void RoadSpline::RebuildArcTable() noexcept
{
    m_arcLengths.clear();
    const uint32_t spans = GetSpanCount();
    if (spans == 0u)
    {
        m_totalLength = 0.0f;
        return;
    }
    const uint32_t steps = spans * m_arcSamplesPerSegment;
    m_arcLengths.reserve(static_cast<std::size_t>(steps) + 1u);
    m_arcLengths.push_back(0.0f);
    const float invSamples = 1.0f / static_cast<float>(m_arcSamplesPerSegment);
    Math::Vector3 previous = EvaluateRaw(0.0f);
    float total = 0.0f;
    for (uint32_t i = 1u; i <= steps; ++i)
    {
        const Math::Vector3 current = EvaluateRaw(static_cast<float>(i) * invSamples);
        total += (current - previous).Length();
        m_arcLengths.push_back(total);
        previous = current;
    }
    m_totalLength = total;
}

float RoadSpline::GetParamAtDistance(float distance) const noexcept
{
    if (!IsValid()) return 0.0f;
    const float target = Math::Clamp(distance, 0.0f, m_totalLength);
    auto it = std::lower_bound(m_arcLengths.begin(), m_arcLengths.end(), target);
    if (it == m_arcLengths.begin()) return 0.0f;
    if (it == m_arcLengths.end()) return static_cast<float>(GetSpanCount());
    const uint32_t hi = static_cast<uint32_t>(it - m_arcLengths.begin());
    const uint32_t lo = hi - 1u;
    const float len0 = m_arcLengths[lo];
    const float len1 = m_arcLengths[hi];
    const float denom = len1 - len0;
    const float alpha = denom > 1e-7f ? (target - len0) / denom : 0.0f;
    const float invSamples = 1.0f / static_cast<float>(m_arcSamplesPerSegment);
    return (static_cast<float>(lo) + alpha) * invSamples;
}

float RoadSpline::GetDistanceAtParam(float u) const noexcept
{
    if (!IsValid()) return 0.0f;
    const float index = ClampU(u) * static_cast<float>(m_arcSamplesPerSegment);
    const uint32_t lo = static_cast<uint32_t>(std::floor(index));
    const uint32_t hi = std::min(lo + 1u,
        static_cast<uint32_t>(m_arcLengths.size() - 1u));
    const float alpha = index - static_cast<float>(lo);
    return Math::Lerp(m_arcLengths[lo], m_arcLengths[hi], alpha);
}

void RoadSpline::InterpolateAttributes(float u, RoadFrame& frame) const noexcept
{
    const uint32_t spans = GetSpanCount();
    if (spans == 0u) return;
    const uint32_t count = static_cast<uint32_t>(m_controlPoints.size());
    uint32_t span = static_cast<uint32_t>(std::floor(ClampU(u)));
    if (span >= spans) span = m_closed ? 0u : spans - 1u;
    const uint32_t next = m_closed ? (span + 1u) % count : span + 1u;
    const float t = Math::Clamp(ClampU(u) - static_cast<float>(span), 0.0f, 1.0f);
    const auto& a = m_controlPoints[span];
    const auto& b = m_controlPoints[next];
    frame.Width = Math::Lerp(a.Width, b.Width, t);
    frame.ShoulderWidth = Math::Lerp(a.ShoulderWidth, b.ShoulderWidth, t);
    frame.BankAngle = Math::Lerp(a.BankAngle, b.BankAngle, t);
    frame.SurfaceType = Math::Lerp(a.SurfaceType, b.SurfaceType, t);
}

RoadFrame RoadSpline::FrameAtDistance(float distance) const noexcept
{
    RoadFrame frame;
    if (!IsValid()) return frame;
    const float u = GetParamAtDistance(distance);
    frame.ArcLength = Math::Clamp(distance, 0.0f, m_totalLength);
    frame.Position = EvaluateRaw(u);
    const Math::Vector3 rawTangent = DerivativeRaw(u);
    frame.Tangent = rawTangent.LengthSquared() > 1e-9f
        ? rawTangent.Normalize()
        : Math::Vector3{ 0.0f, 0.0f, 1.0f };

    // Stable right-handed-in-XZ basis: Up x Forward = Right (+X for +Z forward).
    Math::Vector3 right = kUp.Cross(frame.Tangent);
    if (right.LengthSquared() < 1e-8f)
    {
        right = Math::Vector3{ 1.0f, 0.0f, 0.0f };
    }
    else
    {
        right = right.Normalize();
    }
    Math::Vector3 normal = frame.Tangent.Cross(right).Normalize();

    InterpolateAttributes(u, frame);
    if (std::fabs(frame.BankAngle) > 1e-6f)
    {
        const float c = std::cos(frame.BankAngle);
        const float s = std::sin(frame.BankAngle);
        const Math::Vector3 bankedRight = right * c + normal * s;
        const Math::Vector3 bankedNormal = normal * c - right * s;
        right = bankedRight.Normalize();
        normal = bankedNormal.Normalize();
    }
    frame.Right = right;
    frame.Normal = normal;

    const float ds = std::max(0.05f, m_totalLength * 0.002f);
    const float u0 = GetParamAtDistance(
        Math::Clamp(frame.ArcLength - ds, 0.0f, m_totalLength));
    const float u1 = GetParamAtDistance(
        Math::Clamp(frame.ArcLength + ds, 0.0f, m_totalLength));
    const auto t0 = DerivativeRaw(u0);
    const auto t1 = DerivativeRaw(u1);
    const float a0 = std::atan2(t0.X, t0.Z);
    const float a1 = std::atan2(t1.X, t1.Z);
    float delta = a1 - a0;
    while (delta > Math::kPi) delta -= Math::kTwoPi;
    while (delta < -Math::kPi) delta += Math::kTwoPi;
    const float span = GetDistanceAtParam(u1) - GetDistanceAtParam(u0);
    frame.Curvature = span > 1e-5f ? delta / span : 0.0f;
    return frame;
}

Math::Vector3 RoadSpline::PositionAtDistance(float distance) const noexcept
{
    return FrameAtDistance(distance).Position;
}

Math::Vector3 RoadSpline::TangentAtDistance(float distance) const noexcept
{
    return FrameAtDistance(distance).Tangent;
}

Math::Vector3 RoadSpline::NormalAtDistance(float distance) const noexcept
{
    return FrameAtDistance(distance).Normal;
}

float RoadSpline::CurvatureAtDistance(float distance) const noexcept
{
    return FrameAtDistance(distance).Curvature;
}

float RoadSpline::FindClosestDistance(const Math::Vector2& xz,
    float& outDistanceSquared) const noexcept
{
    outDistanceSquared = 1.0e30f;
    if (!IsValid()) return 0.0f;
    const uint32_t samples = std::max(64u,
        static_cast<uint32_t>(std::ceil(m_totalLength / 0.5f)));
    float bestDistance = 0.0f;
    float bestSq = 1.0e30f;
    for (uint32_t i = 0; i <= samples; ++i)
    {
        const float d = static_cast<float>(i) / static_cast<float>(samples) * m_totalLength;
        const auto p = EvaluateRaw(GetParamAtDistance(d));
        const float dx = p.X - xz.X;
        const float dz = p.Z - xz.Y;
        const float sq = dx * dx + dz * dz;
        if (sq < bestSq)
        {
            bestSq = sq;
            bestDistance = d;
        }
    }
    // Ternary refinement around the best coarse sample.
    const float step = m_totalLength / static_cast<float>(samples);
    float lo = Math::Clamp(bestDistance - step, 0.0f, m_totalLength);
    float hi = Math::Clamp(bestDistance + step, 0.0f, m_totalLength);
    const auto sqAt = [this, &xz](float d) noexcept
    {
        const auto p = EvaluateRaw(GetParamAtDistance(d));
        const float dx = p.X - xz.X;
        const float dz = p.Z - xz.Y;
        return dx * dx + dz * dz;
    };
    for (int iter = 0; iter < 12; ++iter)
    {
        const float m1 = lo + (hi - lo) / 3.0f;
        const float m2 = hi - (hi - lo) / 3.0f;
        if (sqAt(m1) < sqAt(m2)) hi = m2;
        else lo = m1;
    }
    bestDistance = (lo + hi) * 0.5f;
    outDistanceSquared = sqAt(bestDistance);
    return bestDistance;
}

} // namespace Aether::World
