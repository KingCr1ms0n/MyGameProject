#include "Audio/AudioSystem.h"

#include <filesystem>

#include "Core/Logging/Log.h"
#include "Scene/Component/AudioListenerComponent.h"
#include "Scene/Component/AudioSourceComponent.h"
#include "Scene/Component/TransformComponent.h"

namespace Aether::Audio
{

AudioSystem::~AudioSystem()
{
    Shutdown();
}

bool AudioSystem::Initialize()
{
    Shutdown();
    return m_device.Initialize();
}

void AudioSystem::Shutdown()
{
    m_sources.clear();
    m_failedPaths.clear();
    m_device.Shutdown();
}

std::string AudioSystem::ResolveAudioPath(const std::string& audioPath) const
{
    std::filesystem::path resolved(audioPath);
    if (resolved.is_relative() && !m_contentRoot.empty())
    {
        resolved = m_contentRoot / resolved;
    }
    return resolved.string();
}

bool AudioSystem::AddSource(
    Scene::EntityId id, const std::string& filePath, const AudioSourceDesc& desc)
{
    if (!m_device.IsInitialized())
    {
        return false;
    }
    RemoveSource(id);
    auto source = std::make_unique<AudioSource>();
    if (!source->Initialize(m_device, filePath, desc))
    {
        return false;
    }
    m_sources.emplace(id.GetIndex(), std::move(source));
    return true;
}

void AudioSystem::RemoveSource(Scene::EntityId id)
{
    m_sources.erase(id.GetIndex());
    m_failedPaths.erase(id.GetIndex());
}

AudioSource* AudioSystem::GetSource(Scene::EntityId id) noexcept
{
    const auto it = m_sources.find(id.GetIndex());
    return it == m_sources.end() ? nullptr : it->second.get();
}

const AudioSource* AudioSystem::GetSource(Scene::EntityId id) const noexcept
{
    const auto it = m_sources.find(id.GetIndex());
    return it == m_sources.end() ? nullptr : it->second.get();
}

void AudioSystem::SyncWorld(
    Scene::World& world,
    const Math::Vector3& fallbackListenerPosition,
    const Math::Vector3& fallbackListenerForward)
{
    if (!m_device.IsInitialized())
    {
        return;
    }
    world.UpdateTransforms();

    Math::Vector3 listenerPosition = fallbackListenerPosition;
    Math::Vector3 listenerForward = fallbackListenerForward;
    bool foundListener = false;
    world.ForEachComponent<Scene::AudioListenerComponent>(
        [&](Scene::EntityId id, const Scene::AudioListenerComponent& listener)
    {
        if (!listener.Active || foundListener) return;
        const auto* transform = world.GetComponent<Scene::TransformComponent>(id);
        if (!transform) return;
        const Math::Matrix4x4& m = transform->WorldMatrix;
        listenerPosition = { m.At(3, 0), m.At(3, 1), m.At(3, 2) };
        listenerForward = Math::Vector3(m.At(2, 0), m.At(2, 1), m.At(2, 2)).Normalize();
        foundListener = true;
    });
    m_device.SetListener(listenerPosition, listenerForward);

    world.ForEachComponent<Scene::AudioSourceComponent>(
        [&](Scene::EntityId id, const Scene::AudioSourceComponent& component)
    {
        AudioSource* source = GetSource(id);
        if (!component.Enabled || component.AudioPath.empty())
        {
            if (source) source->Pause();
            return;
        }
        if (!source)
        {
            const std::string resolvedPath = ResolveAudioPath(component.AudioPath);
            const auto failed = m_failedPaths.find(id.GetIndex());
            if (failed != m_failedPaths.end() && failed->second == resolvedPath)
            {
                return; // Do not retry / log a permanently missing file every frame.
            }
            AudioSourceDesc desc;
            desc.Spatialization = component.Spatialization;
            desc.Model = static_cast<AttenuationModel>(component.AttenuationModel);
            desc.Volume = component.Volume;
            desc.MinDistance = component.MinDistance;
            desc.MaxDistance = component.MaxDistance;
            desc.Rolloff = component.Rolloff;
            desc.Loop = component.Loop;
            desc.AutoPlay = component.AutoPlay;
            desc.InnerConeAngle = component.InnerConeAngle;
            desc.OuterConeAngle = component.OuterConeAngle;
            if (!AddSource(id, resolvedPath, desc))
            {
                m_failedPaths[id.GetIndex()] = resolvedPath;
                return;
            }
            m_failedPaths.erase(id.GetIndex());
            source = GetSource(id);
        }
        const auto* transform = world.GetComponent<Scene::TransformComponent>(id);
        const Math::Matrix4x4& m = transform ? transform->WorldMatrix
                                             : Math::Matrix4x4::Identity();
        const Math::Vector3 worldPos = m.TransformPoint(component.LocalOffset);
        source->SetPosition(worldPos);
        source->SetVolume(component.Volume);
        source->SetLooping(component.Loop);
        source->SetSpatializationEnabled(component.Spatialization);
        const Math::Vector3 worldDir = m.TransformDirection(component.Direction);
        source->SetDirection(worldDir);
        if (source->IsPlaying() && !component.AutoPlay)
        {
            source->Pause();
        }
    });
}

} // namespace Aether::Audio
