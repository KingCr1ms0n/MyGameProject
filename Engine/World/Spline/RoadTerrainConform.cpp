#include "World/Spline/RoadTerrainConform.h"

#include <algorithm>
#include <cmath>

namespace Aether::World
{

namespace
{

float SmoothStep(float t) noexcept
{
    t = Math::Clamp(t, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

} // namespace

float RoadTerrainConform::LateralMeters(float normalized, float halfWidth,
    float shoulderWidth, float blendWidth) noexcept
{
    const float absN = std::fabs(normalized);
    const float sign = normalized < 0.0f ? -1.0f : 1.0f;
    if (absN <= 1.0f)
    {
        return normalized * halfWidth;
    }
    if (absN <= RoadStations::ShoulderRatio)
    {
        const float t = (absN - 1.0f) /
            (RoadStations::ShoulderRatio - 1.0f);
        return sign * (halfWidth + t * shoulderWidth);
    }
    const float t = (absN - RoadStations::ShoulderRatio) /
        (RoadStations::BlendRatio - RoadStations::ShoulderRatio);
    return sign * (halfWidth + shoulderWidth + t * blendWidth);
}

void RoadTerrainConform::SurfaceWeights(float absNormalized,
    float& outPaved, float& outShoulder, float& outTerrain) noexcept
{
    if (absNormalized <= 1.0f)
    {
        outPaved = 1.0f;
        outShoulder = 0.0f;
        outTerrain = 0.0f;
    }
    else if (absNormalized <= RoadStations::ShoulderRatio)
    {
        const float t = SmoothStep((absNormalized - 1.0f) /
            (RoadStations::ShoulderRatio - 1.0f));
        outPaved = 1.0f - t;
        outShoulder = t;
        outTerrain = 0.0f;
    }
    else
    {
        const float t = SmoothStep((absNormalized - RoadStations::ShoulderRatio) /
            (RoadStations::BlendRatio - RoadStations::ShoulderRatio));
        outPaved = 0.0f;
        outShoulder = 1.0f - t;
        outTerrain = t;
    }
}

void RoadTerrainConform::Clear() noexcept
{
    m_stations.clear();
    m_maxClearanceError = 0.0f;
    m_cutVolume = 0.0f;
    m_fillVolume = 0.0f;
}

void RoadTerrainConform::Build(const std::vector<RoadSpline>& roads,
    const ITerrainQuery& terrain, const RoadConfig& config)
{
    Clear();
    const float spacing = std::max(0.5f, config.StationSpacing);
    const float maxGrade = std::max(0.001f, config.MaxGrade);
    const float crown = std::max(0.0f, config.CrownHeight);
    const float clearance = std::max(0.0f, config.ConformOffset);
    const float shoulderDrop = 0.08f;

    for (const RoadSpline& road : roads)
    {
        if (!road.IsValid() || road.GetTotalLength() < 0.01f) continue;
        const float total = road.GetTotalLength();
        const uint32_t count = std::max(2u,
            static_cast<uint32_t>(std::ceil(total / spacing)) + 1u);
        const float ds = total / static_cast<float>(count - 1u);

        std::vector<float> raw(count, 0.0f);
        for (uint32_t i = 0; i < count; ++i)
        {
            const auto frame = road.FrameAtDistance(static_cast<float>(i) * ds);
            raw[i] = terrain.HeightAt(frame.Position.X, frame.Position.Z);
        }

        // Longitudinal moving average over SmoothingRadius meters.
        const int radiusSteps = std::max(1,
            static_cast<int>(std::round(config.SmoothingRadius / ds)));
        std::vector<float> profile(count, 0.0f);
        for (uint32_t i = 0; i < count; ++i)
        {
            const int32_t lo = std::max(0, static_cast<int32_t>(i) - radiusSteps);
            const int32_t hi = std::min(static_cast<int32_t>(count - 1u),
                static_cast<int32_t>(i) + radiusSteps);
            float sum = 0.0f;
            for (int32_t k = lo; k <= hi; ++k) sum += raw[k];
            profile[i] = sum / static_cast<float>(hi - lo + 1);
        }
        // Forward/backward grade limiting keeps the road drivable.
        const float maxDelta = maxGrade * ds;
        for (uint32_t i = 1u; i < count; ++i)
        {
            profile[i] = Math::Clamp(profile[i],
                profile[i - 1u] - maxDelta, profile[i - 1u] + maxDelta);
        }
        for (uint32_t i = count - 1u; i > 0u; --i)
        {
            profile[i - 1u] = Math::Clamp(profile[i - 1u],
                profile[i] - maxDelta, profile[i] + maxDelta);
        }

        for (uint32_t i = 0; i < count; ++i)
        {
            const float distance = static_cast<float>(i) * ds;
            RoadConformStation station;
            station.RoadId = road.GetId();
            station.ArcLength = distance;
            station.Frame = road.FrameAtDistance(distance);
            station.TerrainCenterHeight = raw[i];
            station.ProfileHeight = profile[i];
            station.SignedCutFill = profile[i] - raw[i];

            const float halfWidth = std::max(0.5f, station.Frame.Width * 0.5f);
            const float shoulderWidth = std::max(0.1f, station.Frame.ShoulderWidth);
            const float blendWidth = std::max(0.25f, config.BlendWidth);
            const float bankY = station.Frame.Right.Y;

            for (std::size_t j = 0; j < RoadStations::Count; ++j)
            {
                const float normalized = RoadStations::Lateral[j];
                const float absN = std::fabs(normalized);
                const float lateral = LateralMeters(normalized,
                    halfWidth, shoulderWidth, blendWidth);
                const Math::Vector3 lateralOffset = station.Frame.Right * lateral;
                const float worldX = station.Frame.Position.X + lateralOffset.X;
                const float worldZ = station.Frame.Position.Z + lateralOffset.Z;
                const float terrainY = terrain.HeightAt(worldX, worldZ);
                const float bankDelta = bankY * lateral;

                float desiredY = 0.0f;
                float edgeWeight = 1.0f;
                if (absN <= 1.0f)
                {
                    desiredY = station.ProfileHeight + bankDelta +
                        crown * (1.0f - absN * absN);
                }
                else if (absN <= RoadStations::ShoulderRatio)
                {
                    const float t = (absN - 1.0f) /
                        (RoadStations::ShoulderRatio - 1.0f);
                    desiredY = station.ProfileHeight +
                        bankDelta * (1.0f - t) - shoulderDrop * t;
                }
                else
                {
                    const float t = (absN - RoadStations::ShoulderRatio) /
                        (RoadStations::BlendRatio - RoadStations::ShoulderRatio);
                    const float shoulderEdge = station.ProfileHeight -
                        shoulderDrop;
                    const float blend = SmoothStep(t);
                    desiredY = Math::Lerp(shoulderEdge, terrainY, blend);
                    edgeWeight = 1.0f - 0.5f * blend;
                }

                const float surfaceY = config.ApplyEarthworksToSurface
                    ? std::max(desiredY, terrainY + clearance * edgeWeight)
                    : desiredY;

                RoadCrossSectionSample sample;
                sample.Lateral = lateral;
                sample.SurfaceHeight = surfaceY;
                sample.TerrainHeight = terrainY;
                sample.EarthworkDelta = desiredY - terrainY;
                float pavedWeight = 0.0f;
                float shoulderWeight = 0.0f;
                float terrainWeight = 0.0f;
                SurfaceWeights(absN, pavedWeight, shoulderWeight, terrainWeight);
                sample.SurfaceWeight = pavedWeight;
                sample.ShoulderWeight = shoulderWeight;
                station.Samples[j] = sample;

                if (absN <= 1.0f)
                {
                    const float err = clearance - (surfaceY - terrainY);
                    if (err > station.MaxClearanceError)
                        station.MaxClearanceError = err;
                }
                if (i > 0u && absN <= 1.0f)
                {
                    const float area = ds * std::fabs(lateral) * 0.25f;
                    if (sample.EarthworkDelta < 0.0f)
                        m_cutVolume += -sample.EarthworkDelta * area;
                    else
                        m_fillVolume += sample.EarthworkDelta * area;
                }
            }
            if (station.MaxClearanceError > m_maxClearanceError)
                m_maxClearanceError = station.MaxClearanceError;
            m_stations.push_back(station);
        }
    }
}

float RoadTerrainConform::EarthworkHeightAt(float x, float z) const noexcept
{
    if (m_stations.empty()) return 0.0f;
    float bestSampleSq = 1.0e30f;
    float bestDelta = 0.0f;
    float bestRadius = 1.0f;

    for (const RoadConformStation& station : m_stations)
    {
        for (const RoadCrossSectionSample& sample : station.Samples)
        {
            const auto& p = station.Frame.Position;
            const float sx = p.X + station.Frame.Right.X * sample.Lateral;
            const float sz = p.Z + station.Frame.Right.Z * sample.Lateral;
            const float dx = sx - x;
            const float dz = sz - z;
            const float sq = dx * dx + dz * dz;
            if (sq < bestSampleSq)
            {
                bestSampleSq = sq;
                bestDelta = sample.EarthworkDelta;
                const float halfWidth = station.Frame.Width * 0.5f;
                bestRadius = std::max(2.0f,
                    (halfWidth + station.Frame.ShoulderWidth) * 0.5f);
            }
        }
    }
    const float dist = std::sqrt(bestSampleSq);
    if (dist > bestRadius) return 0.0f;
    return bestDelta * (1.0f - SmoothStep(dist / bestRadius));
}

} // namespace Aether::World
