#pragma once

#include <cstdint>
#include <memory>
#include <string>

#include "Core/Math/Vector3.h"

struct ma_engine;

namespace Aether::Audio
{

// Owns the miniaudio engine (WASAPI playback on Windows) and the 3D listener.
// Falls back to a null audio backend when no output device is available so
// headless tests and CI can still validate resource loading and 3D audio math.
class AudioDevice
{
public:
    AudioDevice();
    ~AudioDevice();
    AudioDevice(const AudioDevice&) = delete;
    AudioDevice& operator=(const AudioDevice&) = delete;

    bool Initialize(const std::string& name = "AetherAudio");
    void Shutdown();
    bool IsInitialized() const noexcept { return m_engine != nullptr; }
    bool IsUsingNullBackend() const noexcept { return m_usingNullBackend; }

    void SetMasterVolume(float volume);
    float GetMasterVolume() const noexcept { return m_masterVolume; }

    void SetListener(
        const Math::Vector3& position,
        const Math::Vector3& forward,
        const Math::Vector3& up = Math::Vector3::UnitY());
    const Math::Vector3& GetListenerPosition() const noexcept { return m_listenerPosition; }
    const Math::Vector3& GetListenerForward() const noexcept { return m_listenerForward; }

    ma_engine* GetEngine() noexcept { return m_engine.get(); }
    const ma_engine* GetEngine() const noexcept { return m_engine.get(); }

private:
    std::unique_ptr<ma_engine> m_engine;
    bool m_usingNullBackend = false;
    float m_masterVolume = 1.0f;
    Math::Vector3 m_listenerPosition{};
    Math::Vector3 m_listenerForward{ 0.0f, 0.0f, 1.0f };
};

} // namespace Aether::Audio
