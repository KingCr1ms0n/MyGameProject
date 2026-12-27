#pragma once

#include <cstdint>
#include <memory>
#include <string>

#include "Audio/AudioDevice.h"
#include "Core/Math/Vector3.h"

struct ma_sound;

namespace Aether::Audio
{

enum class AttenuationModel : uint8_t
{
    None = 0,
    Inverse = 1,
    Linear = 2,
    Exponential = 3
};

struct AudioSourceDesc
{
    bool Spatialization = true;
    AttenuationModel Model = AttenuationModel::Inverse;
    float Volume = 1.0f;
    float MinDistance = 1.0f;
    float MaxDistance = 30.0f;
    float Rolloff = 1.0f;
    bool Loop = false;
    bool AutoPlay = false;
    Math::Vector3 Position{};
    Math::Vector3 Direction{ 0.0f, 0.0f, 1.0f };
    float InnerConeAngle = 360.0f; // degrees
    float OuterConeAngle = 360.0f; // degrees
};

// A single decoded WAV/FLAC/OGG sound instance attached to a miniaudio engine,
// with full 3D spatialization (position, direction cone, distance attenuation).
class AudioSource
{
public:
    AudioSource();
    ~AudioSource();
    AudioSource(const AudioSource&) = delete;
    AudioSource& operator=(const AudioSource&) = delete;

    bool Initialize(
        AudioDevice& device, const std::string& filePath,
        const AudioSourceDesc& desc = {});
    void Shutdown();
    bool IsInitialized() const noexcept { return m_sound != nullptr; }

    void Play();
    void Pause();
    void Stop();
    bool IsPlaying() const noexcept;

    void SetVolume(float volume);
    void SetLooping(bool loop);
    void SetSpatializationEnabled(bool enabled);
    void SetPosition(const Math::Vector3& position);
    void SetDirection(const Math::Vector3& direction);
    void SetCone(float innerDegrees, float outerDegrees, float outerGain = 0.0f);
    void SetMinDistance(float distance);
    void SetMaxDistance(float distance);
    void SetRolloff(float rolloff);
    void SetAttenuationModel(AttenuationModel model);

    const AudioSourceDesc& GetDesc() const noexcept { return m_desc; }
    const std::string& GetFilePath() const noexcept { return m_filePath; }

    // Analytic distance gain matching the configured attenuation model,
    // useful for headless verification and audio debugging.
    float ComputeDistanceAttenuation(float distance) const noexcept;

private:
    std::unique_ptr<ma_sound> m_sound;
    AudioDevice* m_device = nullptr;
    std::string m_filePath;
    AudioSourceDesc m_desc;
};

} // namespace Aether::Audio
