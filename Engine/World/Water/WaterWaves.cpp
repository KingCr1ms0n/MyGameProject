#include "World/Water/WaterWaves.h"

#include <algorithm>
#include <cmath>

namespace Aether::World
{

float WaterWaves::SafeSteepness(const WaterWave& wave) noexcept
{
    const float k = 2.0f * 3.14159265358979323846f /
        std::max(wave.Wavelength, 0.05f);
    const float amplitude = std::max(wave.Amplitude, 0.0f);
    const float maxQ = k * amplitude > 1e-5f
        ? 1.0f / (k * amplitude * 4.0f)
        : 1.0f;
    return std::clamp(wave.Steepness, 0.0f, std::min(1.0f, maxQ));
}

void WaterWaves::SampleWave(
    float x, float z, const WaterWave& wave, float timeSeconds,
    Math::Vector3& outDisplacement, Math::Vector3& outNormal,
    float& outJacobian) noexcept
{
    const float dirLen = std::sqrt(wave.Direction.X * wave.Direction.X +
                                   wave.Direction.Y * wave.Direction.Y);
    const float dx = dirLen > 1e-5f ? wave.Direction.X / dirLen : 1.0f;
    const float dz = dirLen > 1e-5f ? wave.Direction.Y / dirLen : 0.0f;
    const float wavelength = std::max(wave.Wavelength, 0.05f);
    const float amplitude = std::max(wave.Amplitude, 0.0f);
    const float k = 2.0f * 3.14159265358979323846f / wavelength;
    // Deep-water dispersion scaled by the per-wave speed factor.
    const float omega = std::sqrt(k * kGravity) * std::max(wave.Speed, 0.0f);
    const float q = SafeSteepness(wave);
    const float phase = k * (dx * x + dz * z) - omega * timeSeconds;
    const float sinP = std::sin(phase);
    const float cosP = std::cos(phase);

    outDisplacement = {
        q * amplitude * dx * cosP,
        amplitude * sinP,
        q * amplitude * dz * cosP
    };
    // Analytic upward normal from the height-field slope; horizontal
    // displacement is bounded by SafeSteepness so the surface stays monotone.
    const float slopeX = amplitude * k * dx * cosP;
    const float slopeZ = amplitude * k * dz * cosP;
    outNormal = { -slopeX, 1.0f, -slopeZ };
    outJacobian = 1.0f - q * amplitude * k * sinP;
}

void WaterWaves::Sample(
    float x, float z, const WaterWaveParams& params,
    Math::Vector3& outDisplacement, Math::Vector3& outNormal,
    float& outCrestSteepness) noexcept
{
    outDisplacement = { 0.0f, 0.0f, 0.0f };
    Math::Vector3 slopeAccum{ 0.0f, 1.0f, 0.0f };
    float jacobian = 1.0f;
    for (const WaterWave& wave : params.Waves)
    {
        Math::Vector3 disp;
        Math::Vector3 normal;
        float waveJacobian = 1.0f;
        SampleWave(x, z, wave, params.TimeSeconds, disp, normal, waveJacobian);
        outDisplacement += disp;
        slopeAccum.X += normal.X;
        slopeAccum.Z += normal.Z;
        jacobian *= waveJacobian;
    }
    outNormal = slopeAccum.Normalize();
    outCrestSteepness = std::clamp(1.0f - jacobian, 0.0f, 1.0f);
}

float WaterWaves::ElevationAt(
    float x, float z, const WaterWaveParams& params) noexcept
{
    float elevation = 0.0f;
    for (const WaterWave& wave : params.Waves)
    {
        const float dirLen = std::sqrt(wave.Direction.X * wave.Direction.X +
                                       wave.Direction.Y * wave.Direction.Y);
        const float dx = dirLen > 1e-5f ? wave.Direction.X / dirLen : 1.0f;
        const float dz = dirLen > 1e-5f ? wave.Direction.Y / dirLen : 0.0f;
        const float k = 2.0f * 3.14159265358979323846f /
            std::max(wave.Wavelength, 0.05f);
        const float omega = std::sqrt(k * kGravity) * std::max(wave.Speed, 0.0f);
        const float phase = k * (dx * x + dz * z) - omega * params.TimeSeconds;
        elevation += std::max(wave.Amplitude, 0.0f) * std::sin(phase);
    }
    return elevation;
}

float WaterWaves::HeightAt(
    float x, float z, const WaterWaveParams& params) noexcept
{
    return params.WaterLevel + ElevationAt(x, z, params);
}

} // namespace Aether::World
