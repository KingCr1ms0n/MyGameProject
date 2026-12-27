#include "Audio/AudioDevice.h"

#include <algorithm>

#pragma warning(push)
#pragma warning(disable: 4100 4127 4204 4242 4244 4267 4324 4389 4456 4457 4701 4702 4996)
#define MINIAUDIO_IMPLEMENTATION
#include "miniaudio.h"
#pragma warning(pop)

#include "Core/Logging/Log.h"

namespace Aether::Audio
{

AudioDevice::AudioDevice() = default;

AudioDevice::~AudioDevice()
{
    Shutdown();
}

bool AudioDevice::Initialize(const std::string& name)
{
    Shutdown();
    m_engine = std::make_unique<ma_engine>();
    ma_engine_config config = ma_engine_config_init();
    config.channels = 2;
    config.sampleRate = 48000;
    (void)name;

    ma_result result = ma_engine_init(&config, m_engine.get());
    if (result != MA_SUCCESS)
    {
        // No physical output device (headless / CI): use miniaudio's null
        // backend so mixing, resource loading and spatialization still run.
        config = ma_engine_config_init();
        config.channels = 2;
        config.sampleRate = 48000;
        config.noDevice = MA_TRUE;
        result = ma_engine_init(&config, m_engine.get());
        if (result != MA_SUCCESS)
        {
            AETHER_LOG_ERROR("Audio", "Failed to initialize miniaudio engine: ", ma_result_description(result));
            m_engine.reset();
            return false;
        }
        m_usingNullBackend = true;
        AETHER_LOG_INFO("Audio", "miniaudio initialized with null backend (no audio output device)");
    }
    else
    {
        m_usingNullBackend = false;
        AETHER_LOG_INFO("Audio", "miniaudio engine initialized (", config.sampleRate, " Hz, ", config.channels, " ch)");
    }
    ma_engine_set_volume(m_engine.get(), m_masterVolume);
    SetListener(m_listenerPosition, m_listenerForward);
    return true;
}

void AudioDevice::Shutdown()
{
    if (m_engine)
    {
        ma_engine_uninit(m_engine.get());
        m_engine.reset();
    }
    m_usingNullBackend = false;
}

void AudioDevice::SetMasterVolume(float volume)
{
    m_masterVolume = std::clamp(volume, 0.0f, 4.0f);
    if (m_engine)
    {
        ma_engine_set_volume(m_engine.get(), m_masterVolume);
    }
}

void AudioDevice::SetListener(
    const Math::Vector3& position, const Math::Vector3& forward, const Math::Vector3& up)
{
    m_listenerPosition = position;
    m_listenerForward = forward.Normalize();
    if (!m_engine)
    {
        return;
    }
    ma_engine_listener_set_position(m_engine.get(), 0, position.X, position.Y, position.Z);
    ma_engine_listener_set_direction(m_engine.get(), 0,
        m_listenerForward.X, m_listenerForward.Y, m_listenerForward.Z);
    const Math::Vector3 upDir = up.Normalize();
    ma_engine_listener_set_world_up(m_engine.get(), 0, upDir.X, upDir.Y, upDir.Z);
}

} // namespace Aether::Audio
