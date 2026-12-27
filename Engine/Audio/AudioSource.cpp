#include "Audio/AudioSource.h"

#include <algorithm>
#include <cmath>

#pragma warning(push)
#pragma warning(disable: 4100 4127 4204 4242 4244 4267 4324 4389 4456 4457 4701 4702 4996)
#include "miniaudio.h"
#pragma warning(pop)

#include "Core/Logging/Log.h"

namespace Aether::Audio
{

namespace
{

ma_attenuation_model ToMaModel(AttenuationModel model) noexcept
{
    switch (model)
    {
    case AttenuationModel::None: return ma_attenuation_model_none;
    case AttenuationModel::Linear: return ma_attenuation_model_linear;
    case AttenuationModel::Exponential: return ma_attenuation_model_exponential;
    case AttenuationModel::Inverse:
    default: return ma_attenuation_model_inverse;
    }
}

} // namespace

AudioSource::AudioSource() = default;

AudioSource::~AudioSource()
{
    Shutdown();
}

bool AudioSource::Initialize(
    AudioDevice& device, const std::string& filePath, const AudioSourceDesc& desc)
{
    Shutdown();
    if (!device.IsInitialized() || filePath.empty())
    {
        return false;
    }
    m_sound = std::make_unique<ma_sound>();
    const ma_result result = ma_sound_init_from_file(
        device.GetEngine(), filePath.c_str(),
        MA_SOUND_FLAG_STREAM | MA_SOUND_FLAG_NO_DEFAULT_ATTACHMENT,
        nullptr, nullptr, m_sound.get());
    if (result != MA_SUCCESS)
    {
        AETHER_LOG_ERROR("Audio", "Failed to load sound '", filePath, "': ",
            ma_result_description(result));
        m_sound.reset();
        return false;
    }
    m_device = &device;
    m_filePath = filePath;
    m_desc = desc;

    ma_sound_set_volume(m_sound.get(), desc.Volume);
    ma_sound_set_looping(m_sound.get(), desc.Loop ? MA_TRUE : MA_FALSE);
    ma_sound_set_spatialization_enabled(m_sound.get(),
        desc.Spatialization ? MA_TRUE : MA_FALSE);
    ma_sound_set_attenuation_model(m_sound.get(), ToMaModel(desc.Model));
    ma_sound_set_min_distance(m_sound.get(), desc.MinDistance);
    ma_sound_set_max_distance(m_sound.get(), desc.MaxDistance);
    ma_sound_set_rolloff(m_sound.get(), desc.Rolloff);
    SetPosition(desc.Position);
    SetDirection(desc.Direction);
    if (desc.InnerConeAngle < 359.9f || desc.OuterConeAngle < 359.9f)
    {
        SetCone(desc.InnerConeAngle, desc.OuterConeAngle);
    }
    if (desc.AutoPlay)
    {
        Play();
    }
    return true;
}

void AudioSource::Shutdown()
{
    if (m_sound)
    {
        ma_sound_uninit(m_sound.get());
        m_sound.reset();
    }
    m_device = nullptr;
    m_filePath.clear();
}

void AudioSource::Play()
{
    if (m_sound) ma_sound_start(m_sound.get());
}

void AudioSource::Pause()
{
    if (m_sound) ma_sound_stop(m_sound.get());
}

void AudioSource::Stop()
{
    if (m_sound)
    {
        ma_sound_stop(m_sound.get());
        ma_sound_seek_to_pcm_frame(m_sound.get(), 0);
    }
}

bool AudioSource::IsPlaying() const noexcept
{
    return m_sound && ma_sound_is_playing(m_sound.get()) != 0;
}

void AudioSource::SetVolume(float volume)
{
    m_desc.Volume = std::clamp(volume, 0.0f, 4.0f);
    if (m_sound) ma_sound_set_volume(m_sound.get(), m_desc.Volume);
}

void AudioSource::SetLooping(bool loop)
{
    m_desc.Loop = loop;
    if (m_sound) ma_sound_set_looping(m_sound.get(), loop ? MA_TRUE : MA_FALSE);
}

void AudioSource::SetSpatializationEnabled(bool enabled)
{
    m_desc.Spatialization = enabled;
    if (m_sound) ma_sound_set_spatialization_enabled(m_sound.get(), enabled ? MA_TRUE : MA_FALSE);
}

void AudioSource::SetPosition(const Math::Vector3& position)
{
    m_desc.Position = position;
    if (m_sound) ma_sound_set_position(m_sound.get(), position.X, position.Y, position.Z);
}

void AudioSource::SetDirection(const Math::Vector3& direction)
{
    m_desc.Direction = direction.Normalize();
    if (m_sound) ma_sound_set_direction(m_sound.get(),
        m_desc.Direction.X, m_desc.Direction.Y, m_desc.Direction.Z);
}

void AudioSource::SetCone(float innerDegrees, float outerDegrees, float outerGain)
{
    m_desc.InnerConeAngle = std::clamp(innerDegrees, 0.0f, 360.0f);
    m_desc.OuterConeAngle = std::clamp(outerDegrees, 0.0f, 360.0f);
    if (m_sound)
    {
        ma_sound_set_cone(m_sound.get(),
            Math::DegreesToRadians(m_desc.InnerConeAngle),
            Math::DegreesToRadians(m_desc.OuterConeAngle),
            std::clamp(outerGain, 0.0f, 1.0f));
    }
}

void AudioSource::SetMinDistance(float distance)
{
    m_desc.MinDistance = std::max(distance, 0.01f);
    if (m_sound) ma_sound_set_min_distance(m_sound.get(), m_desc.MinDistance);
}

void AudioSource::SetMaxDistance(float distance)
{
    m_desc.MaxDistance = std::max(distance, m_desc.MinDistance + 0.01f);
    if (m_sound) ma_sound_set_max_distance(m_sound.get(), m_desc.MaxDistance);
}

void AudioSource::SetRolloff(float rolloff)
{
    m_desc.Rolloff = std::max(rolloff, 0.0f);
    if (m_sound) ma_sound_set_rolloff(m_sound.get(), m_desc.Rolloff);
}

void AudioSource::SetAttenuationModel(AttenuationModel model)
{
    m_desc.Model = model;
    if (m_sound) ma_sound_set_attenuation_model(m_sound.get(), ToMaModel(model));
}

float AudioSource::ComputeDistanceAttenuation(float distance) const noexcept
{
    if (!m_desc.Spatialization || m_desc.Model == AttenuationModel::None)
    {
        return 1.0f;
    }
    const float minD = std::max(m_desc.MinDistance, 0.01f);
    const float maxD = std::max(m_desc.MaxDistance, minD + 0.01f);
    const float d = std::max(distance, 0.0f);
    if (d >= maxD * 2.0f)
    {
        return 0.0f;
    }

    float gain = 1.0f;
    switch (m_desc.Model)
    {
    case AttenuationModel::Linear:
    {
        const float span = std::max(maxD - minD, 0.01f);
        gain = std::clamp(1.0f - m_desc.Rolloff * (d - minD) / span, 0.0f, 1.0f);
        break;
    }
    case AttenuationModel::Exponential:
        gain = std::pow(std::max(d / minD, 1.0f), -m_desc.Rolloff);
        break;
    case AttenuationModel::Inverse:
    default:
        gain = minD / (minD + m_desc.Rolloff * std::max(d - minD, 0.0f));
        break;
    }
    // Smooth fade-out in [maxDistance, 2 * maxDistance].
    if (d > maxD)
    {
        gain *= std::clamp(2.0f - d / maxD, 0.0f, 1.0f);
    }
    return std::clamp(gain, 0.0f, 1.0f);
}

} // namespace Aether::Audio
