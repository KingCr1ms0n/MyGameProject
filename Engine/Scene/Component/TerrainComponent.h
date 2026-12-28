#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "Core/Math/Vector3.h"

namespace Aether::Scene
{

// OW-010: quantized heightfield + 4-layer splatmap weights stored in AetherScene
// so SceneSerializer can round-trip terrain without depending on AetherWorld.
// QuantizedHeights[index] maps linearly to [MinHeight, MaxHeight];
// SplatWeights[index*4 + layer] are normalized uint8 weights summing to 255.
struct TerrainComponent
{
    static constexpr uint32_t kLayerCount = 4;

    uint32_t Resolution = 65;
    float WorldSize = 256.0f;
    float MinHeight = -12.0f;
    float MaxHeight = 12.0f;
    Math::Vector3 Origin = Math::Vector3::Zero();
    std::vector<uint16_t> QuantizedHeights;
    std::vector<uint8_t> SplatWeights;

    float Spacing() const noexcept;
    bool IsValid() const noexcept;

    // Deterministic procedural heightfield + slope/height-based layer weights.
    void GenerateProcedural(uint32_t resolution = 65,
        float worldSize = 256.0f, float heightScale = 12.0f);

    float HeightAt(float x, float z) const noexcept;
    Math::Vector3 NormalAt(float x, float z) const noexcept;
    uint32_t LayerAt(float x, float z, float* outWeights,
        uint32_t maxLayers) const noexcept;

    // Lossless codec for quantized heights (adaptive raw uint16 / RLE)
    // plus packed splat weights.
    bool Serialize(std::vector<uint8_t>& out) const;
    bool Deserialize(const uint8_t* data, std::size_t size);
};

} // namespace Aether::Scene
