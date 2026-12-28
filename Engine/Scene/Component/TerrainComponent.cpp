#include "Scene/Component/TerrainComponent.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>

namespace Aether::Scene
{

namespace
{

template <typename T>
void AppendPod(std::vector<uint8_t>& out, const T& value)
{
    const auto* bytes = reinterpret_cast<const uint8_t*>(&value);
    out.insert(out.end(), bytes, bytes + sizeof(T));
}

template <typename T>
bool ReadPod(const uint8_t* data, std::size_t size, std::size_t& offset, T& out)
{
    if (offset + sizeof(T) > size) return false;
    std::memcpy(&out, data + offset, sizeof(T));
    offset += sizeof(T);
    return true;
}

struct GridSample
{
    uint32_t X0 = 0;
    uint32_t Z0 = 0;
    float U = 0.0f;
    float V = 0.0f;
};

GridSample Locate(const TerrainComponent& terrain, float x, float z) noexcept
{
    const float maxIndex = static_cast<float>(terrain.Resolution - 1);
    const float step = terrain.Spacing();
    const float gx = std::clamp((x - terrain.Origin.X) / step, 0.0f, maxIndex);
    const float gz = std::clamp((z - terrain.Origin.Z) / step, 0.0f, maxIndex);
    const uint32_t x0 = std::min(static_cast<uint32_t>(gx), terrain.Resolution - 2);
    const uint32_t z0 = std::min(static_cast<uint32_t>(gz), terrain.Resolution - 2);
    return { x0, z0, gx - static_cast<float>(x0), gz - static_cast<float>(z0) };
}

float QuantizedToHeight(const TerrainComponent& terrain, uint16_t value) noexcept
{
    return terrain.MinHeight +
        (static_cast<float>(value) / 65535.0f) * (terrain.MaxHeight - terrain.MinHeight);
}

float SmoothStep(float edge0, float edge1, float x) noexcept
{
    const float t = std::clamp((x - edge0) / (edge1 - edge0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

} // namespace

float TerrainComponent::Spacing() const noexcept
{
    return WorldSize / static_cast<float>(std::max(1u, Resolution - 1));
}

bool TerrainComponent::IsValid() const noexcept
{
    return Resolution >= 2 && WorldSize > 0.0f && MaxHeight > MinHeight &&
        std::isfinite(WorldSize) && std::isfinite(MinHeight) &&
        std::isfinite(MaxHeight) &&
        QuantizedHeights.size() == static_cast<std::size_t>(Resolution) * Resolution &&
        SplatWeights.size() == QuantizedHeights.size() * kLayerCount;
}

void TerrainComponent::GenerateProcedural(
    uint32_t resolution, float worldSize, float heightScale)
{
    Resolution = std::max(2u, resolution);
    WorldSize = std::max(1.0f, worldSize);
    Origin = Math::Vector3::Zero();
    const float step = Spacing();
    const std::size_t count = static_cast<std::size_t>(Resolution) * Resolution;
    std::vector<float> raw(count, 0.0f);

    const auto rawHeight = [heightScale](float x, float z) noexcept
    {
        return heightScale * (
            0.40f * std::sin(x * 0.035f) * std::cos(z * 0.031f) +
            0.22f * std::sin((x + z) * 0.075f) +
            0.55f * std::exp(-(x * x + z * z) / (2.0f * 45.0f * 45.0f)));
    };

    float minH = std::numeric_limits<float>::max();
    float maxH = std::numeric_limits<float>::lowest();
    for (uint32_t z = 0; z < Resolution; ++z)
    {
        for (uint32_t x = 0; x < Resolution; ++x)
        {
            const float h = rawHeight(static_cast<float>(x) * step,
                static_cast<float>(z) * step);
            raw[static_cast<std::size_t>(z) * Resolution + x] = h;
            minH = std::min(minH, h);
            maxH = std::max(maxH, h);
        }
    }
    MinHeight = minH - 0.01f;
    MaxHeight = maxH + 0.01f;

    QuantizedHeights.resize(count);
    SplatWeights.resize(count * kLayerCount);
    const float range = MaxHeight - MinHeight;
    for (uint32_t z = 0; z < Resolution; ++z)
    {
        for (uint32_t x = 0; x < Resolution; ++x)
        {
            const std::size_t i = static_cast<std::size_t>(z) * Resolution + x;
            const float h = raw[i];
            QuantizedHeights[i] = static_cast<uint16_t>(std::round(
                std::clamp((h - MinHeight) / range, 0.0f, 1.0f) * 65535.0f));

            const float px = static_cast<float>(x) * step;
            const float pz = static_cast<float>(z) * step;
            const float dhdx = (rawHeight(px + step, pz) - rawHeight(px - step, pz)) /
                (2.0f * step);
            const float dhdz = (rawHeight(px, pz + step) - rawHeight(px, pz - step)) /
                (2.0f * step);
            const float invLen = 1.0f / std::sqrt(dhdx * dhdx + 1.0f + dhdz * dhdz);
            const float steep = 1.0f - invLen;
            const float elevation = (h - MinHeight) / range;

            float weights[kLayerCount] = {
                std::max(0.0f, 1.0f - steep * 4.0f - SmoothStep(0.65f, 0.90f, elevation) -
                    (1.0f - SmoothStep(0.05f, 0.30f, elevation))),
                steep * 5.0f,
                SmoothStep(0.65f, 0.90f, elevation),
                1.0f - SmoothStep(0.05f, 0.30f, elevation)
            };
            float sum = 0.0f;
            for (float w : weights) sum += w;
            if (sum <= 0.0f) weights[0] = 1.0f, sum = 1.0f;

            uint32_t bytes[kLayerCount] = {};
            uint32_t assigned = 0;
            uint32_t largest = 0;
            for (uint32_t layer = 0; layer < kLayerCount; ++layer)
            {
                bytes[layer] = static_cast<uint32_t>(
                    (weights[layer] / sum) * 255.0f);
                assigned += bytes[layer];
                if (weights[layer] > weights[largest]) largest = layer;
            }
            bytes[largest] += 255u - assigned;
            for (uint32_t layer = 0; layer < kLayerCount; ++layer)
            {
                SplatWeights[i * kLayerCount + layer] =
                    static_cast<uint8_t>(bytes[layer]);
            }
        }
    }
}

float TerrainComponent::HeightAt(float x, float z) const noexcept
{
    if (!IsValid()) return 0.0f;
    const GridSample s = Locate(*this, x, z);
    const float h00 = QuantizedToHeight(*this,
        QuantizedHeights[static_cast<std::size_t>(s.Z0) * Resolution + s.X0]);
    const float h10 = QuantizedToHeight(*this,
        QuantizedHeights[static_cast<std::size_t>(s.Z0) * Resolution + s.X0 + 1]);
    const float h01 = QuantizedToHeight(*this,
        QuantizedHeights[static_cast<std::size_t>(s.Z0 + 1) * Resolution + s.X0]);
    const float h11 = QuantizedToHeight(*this,
        QuantizedHeights[static_cast<std::size_t>(s.Z0 + 1) * Resolution + s.X0 + 1]);
    const float a = h00 + (h10 - h00) * s.U;
    const float b = h01 + (h11 - h01) * s.U;
    return a + (b - a) * s.V;
}

Math::Vector3 TerrainComponent::NormalAt(float x, float z) const noexcept
{
    if (!IsValid()) return { 0.0f, 1.0f, 0.0f };
    const float step = Spacing();
    const float dhdx = (HeightAt(x + step, z) - HeightAt(x - step, z)) / (2.0f * step);
    const float dhdz = (HeightAt(x, z + step) - HeightAt(x, z - step)) / (2.0f * step);
    const float invLen = 1.0f / std::sqrt(dhdx * dhdx + 1.0f + dhdz * dhdz);
    return { -dhdx * invLen, invLen, -dhdz * invLen };
}

uint32_t TerrainComponent::LayerAt(
    float x, float z, float* outWeights, uint32_t maxLayers) const noexcept
{
    if (!IsValid()) return 0;
    const GridSample s = Locate(*this, x, z);
    float weights[kLayerCount] = {};
    for (uint32_t layer = 0; layer < kLayerCount; ++layer)
    {
        const std::size_t i00 = (static_cast<std::size_t>(s.Z0) * Resolution + s.X0)
            * kLayerCount + layer;
        const std::size_t i10 = i00 + kLayerCount;
        const std::size_t i01 = i00 + static_cast<std::size_t>(Resolution) * kLayerCount;
        const std::size_t i11 = i01 + kLayerCount;
        const float w00 = SplatWeights[i00];
        const float w10 = SplatWeights[i10];
        const float w01 = SplatWeights[i01];
        const float w11 = SplatWeights[i11];
        const float a = w00 + (w10 - w00) * s.U;
        const float b = w01 + (w11 - w01) * s.U;
        weights[layer] = a + (b - a) * s.V;
    }
    float sum = 0.0f;
    for (float w : weights) sum += w;
    if (sum <= 0.0f) weights[0] = 1.0f, sum = 1.0f;

    const uint32_t count = std::min(kLayerCount, maxLayers);
    if (outWeights)
    {
        for (uint32_t layer = 0; layer < count; ++layer)
        {
            outWeights[layer] = weights[layer] / sum;
        }
    }
    return count;
}

bool TerrainComponent::Serialize(std::vector<uint8_t>& out) const
{
    if (!IsValid() || Resolution > 65535u) return false;
    out.clear();
    const char magic[4] = { 'A', 'E', 'H', 'F' };
    out.insert(out.end(), magic, magic + 4);
    const uint16_t version = 2;
    const uint16_t resolution = static_cast<uint16_t>(Resolution);
    const uint32_t heightCount = static_cast<uint32_t>(QuantizedHeights.size());
    const uint32_t splatCount = static_cast<uint32_t>(SplatWeights.size());

    // Build RLE runs first so we can pick the smaller of raw uint16 and RLE.
    struct Run { uint16_t Count; uint16_t Value; };
    std::vector<Run> runs;
    runs.reserve(QuantizedHeights.size());
    for (std::size_t i = 0; i < QuantizedHeights.size(); )
    {
        const uint16_t value = QuantizedHeights[i];
        uint32_t run = 1;
        while (i + run < QuantizedHeights.size() &&
            QuantizedHeights[i + run] == value && run < 65535u)
        {
            ++run;
        }
        runs.push_back({ static_cast<uint16_t>(run), value });
        i += run;
    }
    const bool useRle = runs.size() * 4u < static_cast<std::size_t>(heightCount) * 2u;
    const uint32_t encoding = useRle ? 1u : 0u;
    const uint32_t payloadCount = useRle ? static_cast<uint32_t>(runs.size()) : heightCount;

    AppendPod(out, version);
    AppendPod(out, resolution);
    AppendPod(out, WorldSize);
    AppendPod(out, MinHeight);
    AppendPod(out, MaxHeight);
    AppendPod(out, Origin.X);
    AppendPod(out, Origin.Y);
    AppendPod(out, Origin.Z);
    AppendPod(out, heightCount);
    AppendPod(out, splatCount);
    const std::size_t encodingOffset = out.size();
    AppendPod(out, encoding);
    const std::size_t payloadCountOffset = out.size();
    AppendPod(out, payloadCount);

    if (useRle)
    {
        for (const Run& run : runs)
        {
            AppendPod(out, run.Count);
            AppendPod(out, run.Value);
        }
    }
    else
    {
        out.insert(out.end(),
            reinterpret_cast<const uint8_t*>(QuantizedHeights.data()),
            reinterpret_cast<const uint8_t*>(QuantizedHeights.data()) +
                QuantizedHeights.size() * sizeof(uint16_t));
    }
    std::memcpy(out.data() + encodingOffset, &encoding, sizeof(encoding));
    std::memcpy(out.data() + payloadCountOffset, &payloadCount, sizeof(payloadCount));
    out.insert(out.end(), SplatWeights.begin(), SplatWeights.end());
    return true;
}

bool TerrainComponent::Deserialize(const uint8_t* data, std::size_t size)
{
    constexpr std::size_t kHeaderSize = 48;
    if (!data || size < kHeaderSize) return false;
    if (data[0] != 'A' || data[1] != 'E' || data[2] != 'H' || data[3] != 'F')
    {
        return false;
    }
    std::size_t offset = 4;
    uint16_t version = 0;
    uint16_t resolution = 0;
    if (!ReadPod(data, size, offset, version) || version != 2) return false;
    if (!ReadPod(data, size, offset, resolution)) return false;

    TerrainComponent parsed;
    parsed.Resolution = resolution;
    if (!ReadPod(data, size, offset, parsed.WorldSize) ||
        !ReadPod(data, size, offset, parsed.MinHeight) ||
        !ReadPod(data, size, offset, parsed.MaxHeight) ||
        !ReadPod(data, size, offset, parsed.Origin.X) ||
        !ReadPod(data, size, offset, parsed.Origin.Y) ||
        !ReadPod(data, size, offset, parsed.Origin.Z))
    {
        return false;
    }
    uint32_t heightCount = 0;
    uint32_t splatCount = 0;
    uint32_t encoding = 0;
    uint32_t payloadCount = 0;
    if (!ReadPod(data, size, offset, heightCount) ||
        !ReadPod(data, size, offset, splatCount) ||
        !ReadPod(data, size, offset, encoding) ||
        !ReadPod(data, size, offset, payloadCount))
    {
        return false;
    }
    if (parsed.Resolution < 2 ||
        heightCount != static_cast<uint32_t>(parsed.Resolution) * parsed.Resolution ||
        splatCount != heightCount * kLayerCount ||
        (encoding != 0 && encoding != 1) || payloadCount == 0)
    {
        return false;
    }
    parsed.QuantizedHeights.reserve(heightCount);
    if (encoding == 0)
    {
        if (payloadCount != heightCount) return false;
        for (uint32_t i = 0; i < heightCount; ++i)
        {
            uint16_t value = 0;
            if (!ReadPod(data, size, offset, value)) return false;
            parsed.QuantizedHeights.push_back(value);
        }
    }
    else
    {
        for (uint32_t pair = 0; pair < payloadCount; ++pair)
        {
            uint16_t run = 0;
            uint16_t value = 0;
            if (!ReadPod(data, size, offset, run) || !ReadPod(data, size, offset, value))
            {
                return false;
            }
            if (run == 0 || parsed.QuantizedHeights.size() + run > heightCount)
            {
                return false;
            }
            parsed.QuantizedHeights.insert(parsed.QuantizedHeights.end(), run, value);
        }
    }
    if (parsed.QuantizedHeights.size() != heightCount ||
        offset + splatCount != size)
    {
        return false;
    }
    parsed.SplatWeights.assign(data + offset, data + size);
    for (std::size_t i = 0; i < parsed.SplatWeights.size(); i += kLayerCount)
    {
        uint32_t sum = 0;
        uint32_t largest = 0;
        for (uint32_t layer = 0; layer < kLayerCount; ++layer)
        {
            sum += parsed.SplatWeights[i + layer];
            if (parsed.SplatWeights[i + layer] > parsed.SplatWeights[i + largest])
            {
                largest = layer;
            }
        }
        if (sum == 0) parsed.SplatWeights[i] = 255;
        else if (sum != 255)
        {
            const int32_t delta = 255 - static_cast<int32_t>(sum);
            const int32_t adjusted =
                static_cast<int32_t>(parsed.SplatWeights[i + largest]) + delta;
            parsed.SplatWeights[i + largest] = static_cast<uint8_t>(
                std::clamp(adjusted, 0, 255));
        }
    }
    if (!parsed.IsValid()) return false;
    *this = std::move(parsed);
    return true;
}

} // namespace Aether::Scene
