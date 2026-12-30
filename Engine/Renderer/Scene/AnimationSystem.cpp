#include "Renderer/Scene/AnimationSystem.h"

#include <algorithm>
#include <chrono>
#include <cctype>
#include <cstring>
#include <iterator>
#include <string>
#include <unordered_set>
#include <utility>

#include "Core/Logging/Log.h"
#include "Renderer/Shader/ShaderCompiler.h"
#include "Resource/Asset/AssetTypes.h"
#include "RHI/RHICommandList.h"
#include "RHI/RHIContext.h"
#include "RHI/RHIDescriptor.h"
#include "Scene/Component/AnimationComponent.h"
#include "Scene/Component/MeshRendererComponent.h"
#include "Scene/Component/TransformComponent.h"

#ifndef AETHER_GPU_SKINNING_SHADER_PATH
#define AETHER_GPU_SKINNING_SHADER_PATH "Shaders/Skinning.hlsl"
#endif

namespace Aether::Renderer
{

namespace
{

constexpr const char* kSkeletonPrefix = "skeleton.";
constexpr const char* kClipPrefix = "clip.";
constexpr const char* kSkeletonSelector = "#skeleton.";
constexpr const char* kClipSelector = "#clip.";

// Matches the float4 slots consumed by Skinning.hlsl.
struct GpuFloat4
{
    float X = 0.0f;
    float Y = 0.0f;
    float Z = 0.0f;
    float W = 0.0f;
};
static_assert(sizeof(GpuFloat4) == 16, "GpuFloat4 must be 16 bytes");

float JointAsFloat(uint32_t joint) noexcept
{
    float value = 0.0f;
    std::memcpy(&value, &joint, sizeof(float));
    return value;
}

double ElapsedMs(std::chrono::steady_clock::time_point start) noexcept
{
    return std::chrono::duration<double, std::milli>(
        std::chrono::steady_clock::now() - start).count();
}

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
    ShutdownGpuSkinning();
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

std::shared_ptr<Animation::AnimationStateMachine> AnimationSystem::GetStateMachine(
    Scene::EntityId id) const noexcept
{
    const auto it = m_states.find(id.GetIndex());
    return it == m_states.end() ? nullptr : it->second.StateMachine;
}

void AnimationSystem::SetStateMachine(
    Scene::EntityId id, std::shared_ptr<Animation::AnimationStateMachine> stateMachine)
{
    GetOrCreateState(id).StateMachine = std::move(stateMachine);
}

std::shared_ptr<Animation::AnimationLayerStack> AnimationSystem::GetLayerStack(
    Scene::EntityId id) const noexcept
{
    const auto it = m_states.find(id.GetIndex());
    return it == m_states.end() ? nullptr : it->second.LayerStack;
}

void AnimationSystem::SetLayerStack(
    Scene::EntityId id, std::shared_ptr<Animation::AnimationLayerStack> layers)
{
    GetOrCreateState(id).LayerStack = std::move(layers);
}

std::shared_ptr<Animation::RootMotionController> AnimationSystem::GetRootMotionController(
    Scene::EntityId id) const noexcept
{
    const auto it = m_states.find(id.GetIndex());
    return it == m_states.end() ? nullptr : it->second.RootMotion;
}

void AnimationSystem::SetRootMotionController(
    Scene::EntityId id, std::shared_ptr<Animation::RootMotionController> rootMotion)
{
    GetOrCreateState(id).RootMotion = std::move(rootMotion);
}

void AnimationSystem::SetTwoBoneIK(
    Scene::EntityId id, const Animation::TwoBoneIKPoseConfig& config)
{
    EntityState& state = GetOrCreateState(id);
    state.IK = config;
    state.HasIK = true;
}

void AnimationSystem::ClearTwoBoneIK(Scene::EntityId id) noexcept
{
    const auto it = m_states.find(id.GetIndex());
    if (it != m_states.end())
    {
        it->second.HasIK = false;
    }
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

        EntityState& existing = GetOrCreateState(id);
        // Preserve opt-in animation graph attachments across world syncs.
        auto stateMachine = existing.StateMachine;
        auto layerStack = existing.LayerStack;
        auto rootMotion = existing.RootMotion;
        const bool hadIK = existing.HasIK;
        const Animation::TwoBoneIKPoseConfig ikConfig = existing.IK;

        existing = EntityState{};
        EntityState& state = existing;
        state.StateMachine = std::move(stateMachine);
        state.LayerStack = std::move(layerStack);
        state.RootMotion = std::move(rootMotion);
        state.HasIK = hadIK;
        state.IK = ikConfig;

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
    if (m_gpuSkin.Initialized)
    {
        RebuildGpuSkinBindings();
    }
    return true;
}

bool AnimationSystem::InitializeGpuSkinning(
    RHI::RHIContext& context, ShaderCompiler& compiler)
{
    if (!m_initialized || !m_device || !m_queue)
    {
        return false;
    }
    ShutdownGpuSkinning();

    const ShaderCompileResult shader = compiler.CompileFile(
        AETHER_GPU_SKINNING_SHADER_PATH, "SkinMain", "cs_6_0");
    if (!shader.Success)
    {
        AETHER_LOG_ERROR("Renderer", "GPU skinning shader compile failed: ", shader.Diagnostics);
        return false;
    }

    RHI::RHIRootSignatureDesc rootDesc{};
    rootDesc.RootConstantBufferCount = 1;
    RHI::RHIDescriptorTableDesc srvTable{};
    srvTable.Visibility = RHI::RHIShaderVisibility::All;
    srvTable.Ranges.push_back({ RHI::RHIDescriptorType::SRV, 0, 3, 0 });
    RHI::RHIDescriptorTableDesc uavTable{};
    uavTable.Visibility = RHI::RHIShaderVisibility::All;
    uavTable.Ranges.push_back({ RHI::RHIDescriptorType::UAV, 0, 1, 0 });
    rootDesc.Tables.push_back(srvTable);
    rootDesc.Tables.push_back(uavTable);
    m_gpuSkin.RootSignature = m_device->CreateRootSignature(rootDesc);

    RHI::RHIComputePipelineDesc pipelineDesc{};
    pipelineDesc.RootSignature = m_gpuSkin.RootSignature.get();
    pipelineDesc.ComputeShader = { shader.Bytecode.data(),
        static_cast<uint32_t>(shader.Bytecode.size()) };
    m_gpuSkin.Pipeline = m_device->CreateComputePipeline(pipelineDesc);

    RHI::RHIDescriptorHeapDesc heapDesc{};
    heapDesc.Type = RHI::RHIDescriptorHeapType::CBV_SRV_UAV;
    heapDesc.Capacity = 4;
    heapDesc.ShaderVisible = true;
    m_gpuSkin.DescriptorHeap = m_device->CreateDescriptorHeap(heapDesc);

    const double frequency = m_queue->GetGpuTimestampFrequency();
    if (frequency > 0.0)
    {
        m_gpuSkin.TimestampQuery = m_device->CreateTimestampQuery(
            RHI::RHIContext::kFramesInFlight, frequency);
    }
    m_gpuSkin.CommandList = m_device->CreateCommandList(RHI::RHICommandQueueType::Direct);

    if (!m_gpuSkin.RootSignature || !m_gpuSkin.Pipeline ||
        !m_gpuSkin.DescriptorHeap || !m_gpuSkin.CommandList)
    {
        ShutdownGpuSkinning();
        return false;
    }
    (void)context;
    if (!EnsureGpuCapacity(1024u, 64u, 8u))
    {
        ShutdownGpuSkinning();
        return false;
    }
    RebuildGpuSkinBindings();
    m_gpuSkin.Initialized = true;
    m_gpuStats.Initialized = true;
    m_gpuStats.GpuTimingAvailable = m_gpuSkin.TimestampQuery != nullptr;
    return true;
}

bool AnimationSystem::EnsureGpuCapacity(
    uint32_t vertexCount, uint32_t boneCount, uint32_t characterCount)
{
    if (!m_device)
    {
        return false;
    }
    const uint32_t newVertexCapacity = std::max(
        m_gpuSkin.VertexCapacity, std::max(1024u, vertexCount));
    const uint32_t newBoneCapacity = std::max(
        m_gpuSkin.BoneCapacity, std::max(64u, boneCount));
    const uint32_t newCharacterCapacity = std::max(
        m_gpuSkin.CharacterCapacity, std::max(8u, characterCount));
    if (newVertexCapacity == m_gpuSkin.VertexCapacity &&
        newBoneCapacity == m_gpuSkin.BoneCapacity &&
        newCharacterCapacity == m_gpuSkin.CharacterCapacity &&
        m_gpuSkin.RestVertices)
    {
        return true;
    }

    RHI::RHIBufferDesc restDesc{};
    restDesc.SizeInBytes = static_cast<uint64_t>(newVertexCapacity) * kGpuVertexSlots * 16u;
    restDesc.Usage = RHI::RHIBufferUsage::Structured;
    restDesc.StructureByteStride = 16u;
    restDesc.CPUAccessible = true;
    restDesc.DebugName = "OW021GpuRestVertices";
    auto restVertices = m_device->CreateBuffer(restDesc);

    RHI::RHIBufferDesc weightsDesc{};
    weightsDesc.SizeInBytes = static_cast<uint64_t>(newVertexCapacity) * kGpuWeightSlots * 16u;
    weightsDesc.Usage = RHI::RHIBufferUsage::Structured;
    weightsDesc.StructureByteStride = 16u;
    weightsDesc.CPUAccessible = true;
    weightsDesc.DebugName = "OW021GpuJointWeights";
    auto jointWeights = m_device->CreateBuffer(weightsDesc);

    RHI::RHIBufferDesc bonesDesc{};
    bonesDesc.SizeInBytes = static_cast<uint64_t>(newBoneCapacity) * kGpuBoneSlots * 16u;
    bonesDesc.Usage = RHI::RHIBufferUsage::Structured;
    bonesDesc.StructureByteStride = 16u;
    bonesDesc.CPUAccessible = true;
    bonesDesc.DebugName = "OW021GpuBoneMatrices";
    auto boneMatrices = m_device->CreateBuffer(bonesDesc);

    RHI::RHIBufferDesc outDesc{};
    outDesc.SizeInBytes = static_cast<uint64_t>(newVertexCapacity) * kGpuVertexSlots * 16u;
    outDesc.Usage = RHI::RHIBufferUsage::Structured | RHI::RHIBufferUsage::UnorderedAccess;
    outDesc.StructureByteStride = 16u;
    outDesc.CPUAccessible = false;
    outDesc.DebugName = "OW021GpuSkinnedVertices";
    auto skinnedVertices = m_device->CreateBuffer(outDesc);

    RHI::RHIBufferDesc constantsDesc{};
    constantsDesc.SizeInBytes = static_cast<uint64_t>(newCharacterCapacity) * kGpuConstantsStride;
    constantsDesc.Usage = RHI::RHIBufferUsage::Constant;
    constantsDesc.CPUAccessible = true;
    constantsDesc.DebugName = "OW021GpuSkinningConstants";
    auto constants = m_device->CreateBuffer(constantsDesc);

    if (!restVertices || !jointWeights || !boneMatrices || !skinnedVertices || !constants)
    {
        return false;
    }
    m_gpuSkin.RestVertices = std::move(restVertices);
    m_gpuSkin.JointWeights = std::move(jointWeights);
    m_gpuSkin.BoneMatrices = std::move(boneMatrices);
    m_gpuSkin.SkinnedVertices = std::move(skinnedVertices);
    m_gpuSkin.Constants = std::move(constants);
    m_gpuSkin.VertexCapacity = newVertexCapacity;
    m_gpuSkin.BoneCapacity = newBoneCapacity;
    m_gpuSkin.CharacterCapacity = newCharacterCapacity;

    m_gpuSkin.DescriptorHeap->CreateStructuredBufferSRV(*m_gpuSkin.RestVertices, 0);
    m_gpuSkin.DescriptorHeap->CreateStructuredBufferSRV(*m_gpuSkin.JointWeights, 1);
    m_gpuSkin.DescriptorHeap->CreateStructuredBufferSRV(*m_gpuSkin.BoneMatrices, 2);
    m_gpuSkin.DescriptorHeap->CreateStructuredBufferUAV(*m_gpuSkin.SkinnedVertices, 3);

    for (auto& [index, state] : m_states)
    {
        (void)index;
        state.HasGpuSkin = false;
    }
    return true;
}

void AnimationSystem::RebuildGpuSkinBindings()
{
    if (!m_gpuSkin.DescriptorHeap || !m_gpuSkin.RestVertices ||
        !m_gpuSkin.JointWeights || !m_gpuSkin.Constants)
    {
        return;
    }
    uint64_t totalVertices = 0;
    uint64_t totalBones = 0;
    uint32_t characterCount = 0;
    for (auto& [index, state] : m_states)
    {
        (void)index;
        state.HasGpuSkin = false;
        if (state.HasSkin && state.Skin.Mesh && state.Skeleton &&
            !state.Skin.RestVertices.empty() &&
            state.Skin.Weights.size() == state.Skin.RestVertices.size())
        {
            totalVertices += state.Skin.RestVertices.size();
            totalBones += state.Skeleton->GetBoneCount();
            ++characterCount;
        }
    }
    if (!EnsureGpuCapacity(
            static_cast<uint32_t>(std::min<uint64_t>(totalVertices, 0xFFFFFFFFull)),
            static_cast<uint32_t>(std::min<uint64_t>(totalBones, 0xFFFFFFFFull)),
            characterCount))
    {
        return;
    }

    void* restMapped = m_gpuSkin.RestVertices->Map();
    void* weightsMapped = m_gpuSkin.JointWeights->Map();
    void* constantsMapped = m_gpuSkin.Constants->Map();
    if (!restMapped || !weightsMapped || !constantsMapped)
    {
        if (restMapped) m_gpuSkin.RestVertices->Unmap();
        if (weightsMapped) m_gpuSkin.JointWeights->Unmap();
        if (constantsMapped) m_gpuSkin.Constants->Unmap();
        return;
    }
    auto* rest = static_cast<GpuFloat4*>(restMapped);
    auto* weights = static_cast<GpuFloat4*>(weightsMapped);
    auto* constants = static_cast<GpuSkinConstants*>(constantsMapped);

    uint32_t vertexOffset = 0;
    uint32_t boneOffset = 0;
    uint32_t characterSlot = 0;
    for (auto& [index, state] : m_states)
    {
        (void)index;
        if (!state.HasSkin || !state.Skin.Mesh || !state.Skeleton ||
            state.Skin.RestVertices.empty() ||
            state.Skin.Weights.size() != state.Skin.RestVertices.size())
        {
            continue;
        }
        const uint32_t vertexCount = static_cast<uint32_t>(state.Skin.RestVertices.size());
        const uint32_t boneCount = static_cast<uint32_t>(state.Skeleton->GetBoneCount());
        if (vertexOffset + vertexCount > m_gpuSkin.VertexCapacity ||
            boneOffset + boneCount > m_gpuSkin.BoneCapacity ||
            characterSlot >= m_gpuSkin.CharacterCapacity)
        {
            break;
        }
        state.GpuVertexOffset = vertexOffset;
        state.GpuBoneOffset = boneOffset;
        state.GpuCharacterSlot = characterSlot;
        state.HasGpuSkin = true;

        for (uint32_t v = 0; v < vertexCount; ++v)
        {
            const Vertex& src = state.Skin.RestVertices[v];
            const uint32_t base = (vertexOffset + v) * kGpuVertexSlots;
            rest[base + 0] = { src.Position.X, src.Position.Y, src.Position.Z, src.Normal.X };
            rest[base + 1] = { src.Normal.Y, src.Normal.Z, src.UV.X, src.UV.Y };
            rest[base + 2] = { src.Tangent.X, src.Tangent.Y, src.Tangent.Z, src.Tangent.W };
            rest[base + 3] = { src.Color.X, src.Color.Y, src.Color.Z, src.Color.W };

            const Animation::SkinVertexWeights& w = state.Skin.Weights[v];
            const uint32_t wBase = (vertexOffset + v) * kGpuWeightSlots;
            weights[wBase + 0] = {
                JointAsFloat(w.JointIndices[0]), JointAsFloat(w.JointIndices[1]),
                JointAsFloat(w.JointIndices[2]), JointAsFloat(w.JointIndices[3])
            };
            weights[wBase + 1] = { w.Weights[0], w.Weights[1], w.Weights[2], w.Weights[3] };
        }
        constants[characterSlot] = GpuSkinConstants{
            vertexOffset, boneOffset, vertexCount, boneCount, {} };
        vertexOffset += vertexCount;
        boneOffset += boneCount;
        ++characterSlot;
    }
    m_gpuSkin.RestVertices->Unmap();
    m_gpuSkin.JointWeights->Unmap();
    m_gpuSkin.Constants->Unmap();
}

void AnimationSystem::ShutdownGpuSkinning()
{
    m_gpuBoneUploads.clear();
    m_gpuSkin.CommandList.reset();
    m_gpuSkin.TimestampQuery.reset();
    m_gpuSkin.SkinnedVertices.reset();
    m_gpuSkin.BoneMatrices.reset();
    m_gpuSkin.JointWeights.reset();
    m_gpuSkin.RestVertices.reset();
    m_gpuSkin.Constants.reset();
    m_gpuSkin.DescriptorHeap.reset();
    m_gpuSkin.Pipeline.reset();
    m_gpuSkin.RootSignature.reset();
    m_gpuSkin.VertexCapacity = 0;
    m_gpuSkin.BoneCapacity = 0;
    m_gpuSkin.CharacterCapacity = 0;
    m_gpuSkin.Initialized = false;
    m_gpuStats.Initialized = false;
    m_gpuStats.GpuTimingAvailable = false;
    for (auto& [index, state] : m_states)
    {
        (void)index;
        state.HasGpuSkin = false;
    }
}

bool AnimationSystem::UploadGpuBoneMatrices(
    const std::vector<std::pair<EntityState*, std::vector<Math::Matrix4x4>>>& uploads)
{
    if (!m_gpuSkin.BoneMatrices || uploads.empty())
    {
        return false;
    }
    void* mapped = m_gpuSkin.BoneMatrices->Map();
    if (!mapped)
    {
        return false;
    }
    auto* dst = static_cast<GpuFloat4*>(mapped);
    for (const auto& entry : uploads)
    {
        const EntityState* state = entry.first;
        const std::vector<Math::Matrix4x4>& matrices = entry.second;
        if (!state->HasGpuSkin) continue;
        const uint32_t count = std::min<uint32_t>(
            static_cast<uint32_t>(matrices.size()),
            m_gpuSkin.BoneCapacity - state->GpuBoneOffset);
        for (uint32_t b = 0; b < count; ++b)
        {
            const float* data = matrices[b].Data();
            const uint32_t base = (state->GpuBoneOffset + b) * kGpuBoneSlots;
            std::memcpy(&dst[base], data, 16u * sizeof(float));
        }
    }
    m_gpuSkin.BoneMatrices->Unmap();
    return true;
}

void AnimationSystem::DispatchGpuSkinning(
    RHI::RHICommandList& list, uint32_t frameIndex)
{
    if (!m_gpuSkin.Initialized || m_gpuBoneUploads.empty())
    {
        return;
    }
    UploadGpuBoneMatrices(m_gpuBoneUploads);
    const std::size_t uploadCount = m_gpuBoneUploads.size();
    m_gpuBoneUploads.clear();

    std::vector<EntityState*> active;
    active.reserve(uploadCount);
    uint32_t totalVertices = 0;
    uint32_t totalBones = 0;
    for (auto& [index, state] : m_states)
    {
        (void)index;
        if (state.HasGpuSkin && state.HasSkin && state.Skin.Mesh &&
            state.Skeleton && !state.Skin.RestVertices.empty())
        {
            active.push_back(&state);
            totalVertices += static_cast<uint32_t>(state.Skin.RestVertices.size());
            totalBones += static_cast<uint32_t>(state.Skeleton->GetBoneCount());
        }
    }
    if (active.empty())
    {
        return;
    }

    const uint32_t slot = frameIndex % RHI::RHIContext::kFramesInFlight;
    if (m_gpuSkin.TimestampQuery)
    {
        m_gpuSkin.TimestampQuery->Begin(list, slot);
    }

    list.SetComputePipelineState(*m_gpuSkin.Pipeline);
    list.SetComputeRootSignature(*m_gpuSkin.RootSignature);
    list.SetDescriptorHeap(*m_gpuSkin.DescriptorHeap, 0);
    list.TransitionBarrier(*m_gpuSkin.SkinnedVertices,
        RHI::RHIResourceState::Common, RHI::RHIResourceState::UnorderedAccess);

    for (const EntityState* state : active)
    {
        const uint32_t vertexCount = static_cast<uint32_t>(state->Skin.RestVertices.size());
        list.SetComputeRootConstantBuffer(0, *m_gpuSkin.Constants,
            static_cast<uint64_t>(state->GpuCharacterSlot) * kGpuConstantsStride);
        list.SetComputeRootDescriptorTable(1, *m_gpuSkin.DescriptorHeap, 0);
        list.SetComputeRootDescriptorTable(2, *m_gpuSkin.DescriptorHeap, 3);
        list.DispatchCompute((vertexCount + kGpuThreadsPerGroup - 1u) / kGpuThreadsPerGroup, 1, 1);
    }
    list.UavBarrier();

    if (m_gpuSkin.TimestampQuery)
    {
        m_gpuSkin.TimestampQuery->End(list, slot);
        m_gpuSkin.TimestampQuery->Resolve(list, slot);
    }

    list.TransitionBarrier(*m_gpuSkin.SkinnedVertices,
        RHI::RHIResourceState::UnorderedAccess, RHI::RHIResourceState::CopySource);
    for (const EntityState* state : active)
    {
        Mesh* mesh = state->Skin.Mesh;
        const uint64_t bytes = static_cast<uint64_t>(state->Skin.RestVertices.size()) *
            kGpuVertexSlots * 16u;
        list.TransitionBarrier(mesh->GetVertexBuffer(),
            RHI::RHIResourceState::Common, RHI::RHIResourceState::CopyDest);
        list.CopyBuffer(mesh->GetVertexBuffer(), 0, *m_gpuSkin.SkinnedVertices,
            static_cast<uint64_t>(state->GpuVertexOffset) * kGpuVertexSlots * 16u, bytes);
        list.TransitionBarrier(mesh->GetVertexBuffer(),
            RHI::RHIResourceState::CopyDest, RHI::RHIResourceState::Common);
    }
    list.TransitionBarrier(*m_gpuSkin.SkinnedVertices,
        RHI::RHIResourceState::CopySource, RHI::RHIResourceState::Common);

    m_gpuStats.DispatchedCharacters = static_cast<uint32_t>(active.size());
    m_gpuStats.DispatchedVertices = totalVertices;
    m_gpuStats.DispatchedBones = totalBones;
}

bool AnimationSystem::EvaluatePose(
    EntityState& state, float deltaTime,
    Animation::AnimationPose& pose, std::vector<Math::Matrix4x4>& skinning)
{
    if (state.StateMachine)
    {
        if (!state.StateMachine->Tick(deltaTime, *state.Skeleton, pose, &skinning))
        {
            return false;
        }
    }
    else if (state.Controller)
    {
        if (!state.Controller->Update(deltaTime, *state.Skeleton, pose, &skinning))
        {
            return false;
        }
    }
    else
    {
        return false;
    }

    bool modified = false;
    if (state.LayerStack)
    {
        Animation::AnimationPose composed;
        if (state.LayerStack->Composite(pose, *state.Skeleton, composed))
        {
            pose = std::move(composed);
            modified = true;
        }
    }
    if (state.HasIK)
    {
        Animation::TwoBoneIKResult ikResult;
        if (Animation::ApplyTwoBoneIKToPose(*state.Skeleton, pose, state.IK, &ikResult))
        {
            modified = true;
        }
    }
    if (modified && !state.Skeleton->ComputeSkinningMatrices(pose.Bones, skinning))
    {
        return false;
    }
    if (state.RootMotion)
    {
        if (state.HasLastPose)
        {
            state.RootMotion->Update(deltaTime, *state.Skeleton, state.LastPose, pose);
        }
        state.LastPose = pose;
        state.HasLastPose = true;
    }
    return true;
}

void AnimationSystem::Tick(float deltaTime, Scene::World& world)
{
    if (!m_initialized || !m_device || !m_queue || !m_fence)
    {
        return;
    }
    const bool useGpu = m_gpuEnabled && m_gpuSkin.Initialized;
    const auto cpuStart = std::chrono::steady_clock::now();
    m_gpuBoneUploads.clear();

    for (auto& [index, state] : m_states)
    {
        (void)index;
        if (!state.Skeleton) continue;
        Animation::AnimationPose pose;
        std::vector<Math::Matrix4x4> skinning;
        if (!EvaluatePose(state, deltaTime, pose, skinning))
        {
            continue;
        }
        if (state.HasSkin && state.Skin.Mesh)
        {
            if (useGpu && state.HasGpuSkin)
            {
                // CPU only computes the pose / bone matrices; vertex deform is
                // dispatched to the Compute Shader once for all characters.
                m_gpuBoneUploads.emplace_back(&state, std::move(skinning));
            }
            else
            {
                std::vector<Vertex> deformed;
                if (Animation::DeformVertexBuffer(
                        state.Skin.RestVertices, state.Skin.Weights, skinning, deformed))
                {
                    state.Skin.Mesh->UpdateVertices(
                        *m_device, *m_queue, *m_fence, deformed);
                }
            }
        }
        // A state machine replaces the controller's playback; node tracks must
        // follow the state machine's active clip rather than a stale controller.
        std::shared_ptr<const Animation::AnimationClip> activeClip;
        if (state.StateMachine)
        {
            const Animation::AnimationState* activeState = state.StateMachine->GetState(
                state.StateMachine->GetCurrentStateId());
            activeClip = activeState ? activeState->Clip : nullptr;
        }
        else if (state.Controller)
        {
            activeClip = state.Controller->GetClip(state.Controller->GetActiveClipIndex());
        }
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

    if (useGpu && !m_gpuBoneUploads.empty())
    {
        m_gpuStats.LastGpuPoseUpdateMs = ElapsedMs(cpuStart);
        const uint32_t slot = static_cast<uint32_t>(
            m_gpuFrameCounter % RHI::RHIContext::kFramesInFlight);
        RHI::RHICommandList* list = m_gpuSkin.CommandList.get();
        if (list && list->Reset())
        {
            DispatchGpuSkinning(*list, slot);
            if (list->Close())
            {
                m_queue->Execute(*list);
                const uint64_t fenceValue = m_fence->GetCompletedValue() + 1;
                m_queue->Signal(*m_fence, fenceValue);
                (void)m_fence->Wait(fenceValue);
                if (m_gpuSkin.TimestampQuery)
                {
                    double ms = 0.0;
                    if (m_gpuSkin.TimestampQuery->TryRead(slot, ms))
                    {
                        m_gpuStats.LastGpuSkinningMs = ms;
                        const double alpha = m_gpuStats.AverageGpuSkinningMs > 0.0 ? 0.1 : 1.0;
                        m_gpuStats.AverageGpuSkinningMs +=
                            alpha * (ms - m_gpuStats.AverageGpuSkinningMs);
                    }
                }
            }
        }
        ++m_gpuFrameCounter;
    }
    else if (!useGpu)
    {
        const double ms = ElapsedMs(cpuStart);
        m_cpuSkinningMsAccum += ms;
        ++m_cpuSkinningFrameAccum;
        m_gpuStats.CpuSkinningFrames = m_cpuSkinningFrameAccum;
        m_gpuStats.LastCpuSkinningMs = ms;
        m_gpuStats.AverageCpuSkinningMs = m_cpuSkinningMsAccum /
            static_cast<double>(m_cpuSkinningFrameAccum);
    }
    m_gpuStats.Enabled = useGpu;
    ++m_gpuStats.Frames;
}

std::size_t AnimationSystem::GetSkinnedMeshCount() const noexcept
{
    std::size_t count = 0;
    for (const auto& [id, state] : m_states)
    {
        (void)id;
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

std::shared_ptr<const Animation::Skeleton> AnimationSystem::GetSkeleton(
    Scene::EntityId id) const noexcept
{
    const auto it = m_states.find(id.GetIndex());
    return it == m_states.end() ? nullptr : it->second.Skeleton;
}

} // namespace Aether::Renderer
