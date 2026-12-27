#pragma once

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <unordered_map>

#include "Audio/AudioDevice.h"
#include "Audio/AudioSource.h"
#include "Core/Math/Vector3.h"
#include "Scene/EntityId.h"
#include "Scene/World.h"

namespace Aether::Audio
{

// Bridges Scene::World audio components to miniaudio sources and listener.
class AudioSystem
{
public:
    AudioSystem() = default;
    ~AudioSystem();
    AudioSystem(const AudioSystem&) = delete;
    AudioSystem& operator=(const AudioSystem&) = delete;

    bool Initialize();
    void Shutdown();
    bool IsInitialized() const noexcept { return m_device.IsInitialized(); }

    // Content root used to resolve relative AudioSourceComponent paths.
    void SetContentRoot(std::filesystem::path root) { m_contentRoot = std::move(root); }
    const std::filesystem::path& GetContentRoot() const noexcept { return m_contentRoot; }

    AudioDevice& GetDevice() noexcept { return m_device; }
    const AudioDevice& GetDevice() const noexcept { return m_device; }

    bool AddSource(
        Scene::EntityId id, const std::string& filePath, const AudioSourceDesc& desc);
    void RemoveSource(Scene::EntityId id);
    AudioSource* GetSource(Scene::EntityId id) noexcept;
    const AudioSource* GetSource(Scene::EntityId id) const noexcept;
    std::size_t GetSourceCount() const noexcept { return m_sources.size(); }

    // Synchronizes listener transform and all per-entity emitter transforms.
    void SyncWorld(
        Scene::World& world,
        const Math::Vector3& fallbackListenerPosition,
        const Math::Vector3& fallbackListenerForward);

private:
    std::string ResolveAudioPath(const std::string& audioPath) const;

    AudioDevice m_device;
    std::filesystem::path m_contentRoot;
    std::unordered_map<uint32_t, std::unique_ptr<AudioSource>> m_sources;
    std::unordered_map<uint32_t, std::string> m_failedPaths;
};

} // namespace Aether::Audio
