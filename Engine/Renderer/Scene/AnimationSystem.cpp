#include "Renderer/Scene/AnimationSystem.h"

#include <algorithm>
#include <cctype>
#include <iterator>
#include <string>
#include <unordered_set>
#include <utility>

#include "Core/Logging/Log.h"
#include "Resource/Asset/AssetTypes.h"
#include "Scene/Component/AnimationComponent.h"
#include "Scene/Component/MeshRendererComponent.h"
#include "Scene/Component/TransformComponent.h"

namespace Aether::Renderer
{

namespace
{

constexpr const char* kSkeletonPrefix = "skeleton.";
constexpr const char* kClipPrefix = "clip.";
constexpr const char* kSkeletonSelector = "#skeleton.";
constexpr const char* kClipSelector = "#clip.";

bool ParseSelector(std::string_view selector, const char* prefix, uint32_t& index)
{
    const std::size_t prefixLen = std::char_traits<char>::length(prefix);
    if (selector.size() <= prefixLen || selector.substr(0, prefixLen) != prefix)
    {
        return false;
    }
    try
    {
        index = static_cast<uint32_t>(std::stoul(std::string(selector.substr(prefixLen))));
        return true;
    }
    catch (...)
    {
        return false;
    }
}

} // namespace

bool AnimationSystem::Initialize(
    RHI::RHIDevice& device,
    RHI::RHICommandQueue& queue,
    RHI::RHIFence& fence,
    Resource::AssetManager& assets,
    SceneRenderer& sceneRenderer)
{
    Shutdown();
    m_device = &device;
    m_queue = &queue;
    m_fence = &fence;
    m_assets = &assets;
    m_sceneRenderer = &sceneRenderer;
    m_initialized = true;
    return true;
}

void AnimationSystem::Shutdown()
{
    m_states.clear();
    m_device = nullptr;
    m_queue = nullptr;
    m_fence = nullptr;
    m_assets = nullptr;
    m_sceneRenderer = nullptr;
    m_initialized = false;
}

bool AnimationSystem::ParseIndexedPath(
    std::string_view path, std::string& basePath, uint32_t& index)
{
    const std::size_t hash = path.find('#');
    if (hash == std::string_view::npos)
    {
        return false;
    }
    const std::string_view selector = path.substr(hash + 1);
    if (ParseSelector(selector, kSkeletonPrefix, index) ||
        ParseSelector(selector, kClipPrefix, index))
    {
        basePath = std::string(path.substr(0, hash));
        return true;
    }
    return false;
}

std::shared_ptr<Animation::Skeleton> AnimationSystem::ResolveSkeleton(std::string_view path)
{
    if (!m_assets) return nullptr;
    const auto cached = m_assets->FindByPath(
        Resource::AssetType::Animation, Resource::CanonicalizeAssetPath(path));
    if (cached && cached->Data &&
        cached->DataType == std::type_index(typeid(Animation::Skeleton)))
    {
        return std::static_pointer_cast<Animation::Skeleton>(cached->Data);
    }
    std::string basePath;
    uint32_t index = 0;
    if (!ParseIndexedPath(path, basePath, index))
    {
        return nullptr;
    }
    auto imported = m_assets->Load<Resource::ImportedSceneData>(
        Resource::AssetType::Mesh, basePath);
    if (!imported || index >= imported->Skeletons.size())
    {
        return nullptr;
    }
    const Resource::ImportedSkeletonData& source = imported->Skeletons[index];
    std::vector<Animation::Bone> bones;
    bones.reserve(source.BoneNames.size());
    for (std::size_t b = 0; b < source.BoneNames.size(); ++b)
    {
        Animation::Bone bone;
        bone.Name = source.BoneNames[b];
        bone.ParentIndex = b < source.BoneParentIndices.size() ? source.BoneParentIndices[b] : -1;
        bone.RestTranslation = b < source.RestTranslations.size()
            ? source.RestTranslations[b] : Math::Vector3{};
        bone.RestRotation = b < source.RestRotations.size()
            ? source.RestRotations[b] : Math::Vector4{ 0.0f, 0.0f, 0.0f, 1.0f };
        bone.RestScale = b < source.RestScales.size()
            ? source.RestScales[b] : Math::Vector3::One();
        bone.InverseBindPose = b < source.InverseBindPoses.size()
            ? source.InverseBindPoses[b] : Math::Matrix4x4::Identity();
        bones.push_back(std::move(bone));
    }
    auto skeleton = std::make_shared<Animation::Skeleton>();
    if (!skeleton->Initialize(std::move(bones)))
    {
        return nullptr;
    }
    skeleton->SetName(source.Name);
    m_assets->Register(
        Resource::AssetType::Animation, Resource::CanonicalizeAssetPath(path),
        Resource::AssetOrigin::Runtime, skeleton);
    return skeleton;
}

std::shared_ptr<const Animation::AnimationClip> AnimationSystem::ResolveClip(std::string_view path)
{
    if (!m_assets) return nullptr;
    const auto cached = m_assets->FindByPath(
        Resource::AssetType::Animation, Resource::CanonicalizeAssetPath(path));
    if (cached && cached->Data &&
        cached->DataType == std::type_index(typeid(Animation::AnimationClip)))
    {
        return std::static_pointer_cast<const Animation::AnimationClip>(cached->Data);
    }
    std::string basePath;
    uint32_t index = 0;
    if (!ParseIndexedPath(path, basePath, index))
    {
        return nullptr;
    }
    auto imported = m_assets->Load<Resource::ImportedSceneData>(
        Resource::AssetType::Mesh, basePath);
    if (!imported || index >= imported->Animations.size())
    {
        return nullptr;
    }
    const Resource::ImportedAnimationClip& source = imported->Animations[index];
    auto clip = std::make_shared<Animation::AnimationClip>();
    clip->Name = source.Name;
    clip->Duration = source.Duration;
    clip->TicksPerSecond = source.TicksPerSecond;
    clip->Loop = true;
    for (const Resource::ImportedAnimationTrack& trackSource : source.Tracks)
    {
        Animation::AnimationTrack track;
        track.BoneName = trackSource.NodeName;
        for (const auto& key : trackSource.Translations)
        {
            track.Translations.push_back({ key.Time, key.Value });
        }
        for (const auto& key : trackSource.Rotations)
        {
            track.Rotations.push_back({ key.Time, key.Value });
        }
        for (const auto& key : trackSource.Scales)
        {
            track.Scales.push_back({ key.Time, key.Value });
        }
        clip->Tracks.push_back(std::move(track));
    }
    m_assets->Register(
        Resource::AssetType::Animation, Resource::CanonicalizeAssetPath(path),
        Resource::AssetOrigin::Runtime, clip);
    return clip;
}

AnimationSystem::EntityState& AnimationSystem::GetOrCreateState(Scene::EntityId id)
{
    auto it = m_states.find(id.GetIndex());
    if (it == m_states.end())
    {
        it = m_states.emplace(id.GetIndex(), EntityState{}).first;
    }
    return it->second;
}

bool AnimationSystem::RegisterImportedScene(
    const std::string& canonicalPath, Scene::World& world)
{
    if (!m_initialized || !m_assets)
    {
        return false;
    }
    auto imported = m_assets->Load<Resource::ImportedSceneData>(
        Resource::AssetType::Mesh, canonicalPath);
    if (!imported || imported->Animations.empty())
    {
        return false;
    }

    std::vector<std::string> clipPaths;
    for (uint32_t c = 0; c < imported->Animations.size(); ++c)
    {
        const std::string clipPath = canonicalPath + kClipSelector + std::to_string(c);
        if (!ResolveClip(clipPath))
        {
            return false;
        }
        clipPaths.push_back(clipPath);
    }

    std::string skeletonPath;
    if (!imported->Skeletons.empty())
    {
        for (uint32_t s = 0; s < imported->Skeletons.size(); ++s)
        {
            const std::string candidate = canonicalPath + kSkeletonSelector + std::to_string(s);
            if (ResolveSkeleton(candidate))
            {
                skeletonPath = candidate;
                break;
            }
        }
    }
    else
    {
        // Node-only animation: synthesize a one-bone-per-track rest skeleton.
        skeletonPath = canonicalPath + kSkeletonSelector + "0";
        const auto cached = m_assets->FindByPath(
            Resource::AssetType::Animation, Resource::CanonicalizeAssetPath(skeletonPath));
        if (!cached || !cached->Data)
        {
            std::vector<Animation::Bone> bones;
            for (const auto& clip : imported->Animations)
            {
                for (const auto& track : clip.Tracks)
                {
                    if (track.NodeName.empty()) continue;
                    bool exists = false;
                    for (const auto& bone : bones)
                    {
                        if (bone.Name == track.NodeName) { exists = true; break; }
                    }
                    if (!exists)
                    {
                        Animation::Bone bone;
                        bone.Name = track.NodeName;
                        bones.push_back(std::move(bone));
                    }
                }
            }
            auto skeleton = std::make_shared<Animation::Skeleton>();
            if (!skeleton->Initialize(std::move(bones)))
            {
                return false;
            }
            m_assets->Register(
                Resource::AssetType::Animation,
                Resource::CanonicalizeAssetPath(skeletonPath),
                Resource::AssetOrigin::Runtime, skeleton);
        }
    }
    if (skeletonPath.empty())
    {
        return false;
    }

    // Attach an AnimationComponent to an entity whose name matches an
    // animation track or that owns a skinned mesh from this glTF scene.
    std::vector<Scene::EntityId> targets;
    for (const auto& entity : world.GetEntities())
    {
        if (world.HasComponent<Scene::AnimationComponent>(entity.GetId()))
        {
            continue;
        }
        bool matchesTrack = false;
        for (const auto& clip : imported->Animations)
        {
            for (const auto& track : clip.Tracks)
            {
                if (!track.NodeName.empty() &&
                    world.GetEntityName(entity.GetId()) == track.NodeName)
                {
                    matchesTrack = true;
                    break;
                }
            }
            if (matchesTrack) break;
        }
        if (matchesTrack)
        {
            targets.push_back(entity.GetId());
            continue;
        }
        const auto* meshComponent =
            world.GetComponent<Scene::MeshRendererComponent>(entity.GetId());
        if (meshComponent)
        {
            const auto* record = m_assets->Find(meshComponent->MeshAsset);
            if (record && record->SourcePath.rfind(canonicalPath, 0) == 0)
            {
                targets.push_back(entity.GetId());
            }
        }
    }
    for (Scene::EntityId id : targets)
    {
        Scene::AnimationComponent component;
        component.SkeletonPath = skeletonPath;
        component.ClipPaths = clipPaths;
        component.AutoPlay = true;
        component.Loop = true;
        world.AddComponent<Scene::AnimationComponent>(id, std::move(component));
    }
    return true;
}

bool AnimationSystem::SyncWorld(Scene::World& world)
{
    if (!m_initialized || !m_assets || !m_sceneRenderer)
    {
        return false;
    }
    world.UpdateTransforms();
    std::unordered_map<std::string, Scene::EntityId> entitiesByName;
    for (const auto& entity : world.GetEntities())
    {
        entitiesByName.emplace(entity.GetName(), entity.GetId());
    }

    std::unordered_set<uint32_t> aliveIndices;
    for (Scene::EntityId id : world.GetEntityIds())
    {
        aliveIndices.insert(id.GetIndex());
    }
    for (auto it = m_states.begin(); it != m_states.end();)
    {
        it = aliveIndices.count(it->first) == 0 ? m_states.erase(it) : std::next(it);
    }

    world.ForEachComponent<Scene::AnimationComponent>(
        [&](Scene::EntityId id, const Scene::AnimationComponent& component)
    {
        if (!component.Enabled) return;
        auto skeleton = ResolveSkeleton(component.SkeletonPath);
        if (!skeleton) return;
        std::vector<std::shared_ptr<const Animation::AnimationClip>> clips;
        for (const auto& clipPath : component.ClipPaths)
        {
            if (auto clip = ResolveClip(clipPath))
            {
                clips.push_back(std::move(clip));
            }
        }
        if (clips.empty()) return;

        EntityState& state = GetOrCreateState(id);
        state.Skeleton = std::move(skeleton);
        state.Controller = std::make_shared<Animation::AnimationController>();
        state.Controller->SetClips(std::move(clips));
        state.Controller->SetPlaybackSpeed(component.Speed);
        state.Controller->SetLoop(component.Loop);
        if (component.AutoPlay && component.InitialClip < state.Controller->GetClipCount())
        {
            state.Controller->Play(component.InitialClip);
        }
        else
        {
            state.Controller->Pause();
        }
        state.NodeEntities = entitiesByName;

        state.HasSkin = false;
        state.Skin = SkinBinding{};
        const auto* meshComponent = world.GetComponent<Scene::MeshRendererComponent>(id);
        if (meshComponent)
        {
            std::string basePath;
            uint32_t meshIndex = 0;
            const auto* meshRecord = m_assets->Find(meshComponent->MeshAsset);
            const std::string meshPath = meshRecord ? meshRecord->SourcePath : "";
            const std::size_t hash = meshPath.find('#');
            if (hash != std::string::npos)
            {
                basePath = meshPath.substr(0, hash);
                const std::string selector = meshPath.substr(hash + 1);
                const std::size_t dot = selector.find('.');
                try
                {
                    meshIndex = static_cast<uint32_t>(std::stoul(
                        dot == std::string::npos ? selector : selector.substr(0, dot)));
                }
                catch (...)
                {
                    meshIndex = 0;
                }
            }
            auto imported = m_assets->Load<Resource::ImportedSceneData>(
                Resource::AssetType::Mesh, basePath);
            Mesh* mesh = m_sceneRenderer->GetUploadedMesh(meshComponent->MeshAsset);
            if (imported && mesh)
            {
                for (const auto& skin : imported->MeshSkins)
                {
                    if (skin.MeshIndex < 0 ||
                        static_cast<uint32_t>(skin.MeshIndex) != meshIndex ||
                        skin.SkeletonIndex < 0 ||
                        skin.VertexWeights.size() != mesh->GetVertices().size())
                    {
                        continue;
                    }
                    std::vector<Animation::SkinVertexWeights> weights;
                    weights.reserve(skin.VertexWeights.size());
                    for (const auto& w : skin.VertexWeights)
                    {
                        Animation::SkinVertexWeights converted;
                        converted.JointIndices = w.JointIndices;
                        converted.Weights = w.Weights;
                        weights.push_back(converted);
                    }
                    state.Skin.Mesh = mesh;
                    state.Skin.RestVertices = mesh->GetVertices();
                    state.Skin.Weights = std::move(weights);
                    state.HasSkin = true;
                    break;
                }
            }
        }
    });
    return true;
}

void AnimationSystem::Tick(float deltaTime, Scene::World& world)
{
    if (!m_initialized || !m_device || !m_queue || !m_fence)
    {
        return;
    }
    for (auto& [index, state] : m_states)
    {
        if (!state.Controller || !state.Skeleton) continue;
        Animation::AnimationPose pose;
        std::vector<Math::Matrix4x4> skinning;
        if (!state.Controller->Update(deltaTime, *state.Skeleton, pose, &skinning))
        {
            continue;
        }
        if (state.HasSkin && state.Skin.Mesh)
        {
            std::vector<Vertex> deformed;
            if (Animation::DeformVertexBuffer(
                    state.Skin.RestVertices, state.Skin.Weights, skinning, deformed))
            {
                state.Skin.Mesh->UpdateVertices(*m_device, *m_queue, *m_fence, deformed);
            }
        }
        const auto activeClip = state.Controller->GetClip(state.Controller->GetActiveClipIndex());
        if (!activeClip) continue;
        for (const auto& track : activeClip->Tracks)
        {
            const int32_t boneIndex = state.Skeleton->GetBoneIndex(track.BoneName);
            if (boneIndex < 0 || static_cast<std::size_t>(boneIndex) >= pose.Bones.size())
            {
                continue;
            }
            const auto entityIt = state.NodeEntities.find(track.BoneName);
            if (entityIt == state.NodeEntities.end() ||
                !world.IsAlive(entityIt->second))
            {
                continue;
            }
            auto* transform = world.GetComponent<Scene::TransformComponent>(entityIt->second);
            if (!transform) continue;
            transform->UseCustomLocalMatrix = true;
            transform->CustomLocalMatrix = pose.Bones[static_cast<std::size_t>(boneIndex)].ToMatrix();
            transform->RefreshLocal();
        }
    }
}

std::size_t AnimationSystem::GetSkinnedMeshCount() const noexcept
{
    std::size_t count = 0;
    for (const auto& [id, state] : m_states)
    {
        if (state.HasSkin) ++count;
    }
    return count;
}

std::shared_ptr<Animation::AnimationController> AnimationSystem::GetController(
    Scene::EntityId id) const noexcept
{
    const auto it = m_states.find(id.GetIndex());
    return it == m_states.end() ? nullptr : it->second.Controller;
}

} // namespace Aether::Renderer
