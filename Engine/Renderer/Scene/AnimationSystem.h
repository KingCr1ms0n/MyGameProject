#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include "Animation/AnimationController.h"
#include "Animation/AnimationLayer.h"
#include "Animation/AnimationStateMachine.h"
#include "Animation/InverseKinematics.h"
#include "Animation/RootMotion.h"
#include "Animation/Skeleton.h"
#include "Animation/Skinning.h"
#include "Renderer/Geometry/Mesh.h"
#include "Renderer/Scene/SceneRenderer.h"
#include "Resource/Asset/AssetManager.h"
#include "Scene/EntityId.h"
#include "Scene/World.h"

namespace Aether::RHI
{
class RHIDevice;
class RHICommandQueue;
class RHICommandList;
class RHIFence;
class RHIContext;
}
namespace Aether::Renderer { class ShaderCompiler; }

namespace Aether::Renderer
{

// OW-021 telemetry: CPU-only pose update cost vs GPU skinning timestamp.
struct GpuSkinningStats
{
    bool Enabled = false;
    bool Initialized = false;
    bool GpuTimingAvailable = false;
    double LastCpuSkinningMs = 0.0;      // CPU path: DeformVertexBuffer cost
    double AverageCpuSkinningMs = 0.0;   // Running mean of the CPU path
    double LastGpuPoseUpdateMs = 0.0;    // GPU path: CPU pose + bone upload cost
    double LastGpuSkinningMs = 0.0;      // GPU path: compute + copy timestamp
    double AverageGpuSkinningMs = 0.0;   // Running mean of GPU timestamp
    uint64_t Frames = 0;
    uint64_t CpuSkinningFrames = 0;
    uint32_t DispatchedCharacters = 0;
    uint32_t DispatchedVertices = 0;
    uint32_t DispatchedBones = 0;
};

// Bridges imported glTF skeletons / animation clips to Scene::World entities.
// Drives both node-track animation (rigid joint / prop motion) and LBS
// skinning. The original CPU deformation path remains the default so all
// existing baselines / Stage 8 tests keep identical semantics. Opting in via
// SetGpuSkinningEnabled(true) + InitializeGpuSkinning() routes deformation to
// a Compute Shader that consumes a bone-matrix structured buffer.
class AnimationSystem
{
public:
    bool Initialize(
        RHI::RHIDevice& device,
        RHI::RHICommandQueue& queue,
        RHI::RHIFence& fence,
        Resource::AssetManager& assets,
        SceneRenderer& sceneRenderer);
    void Shutdown();
    bool IsInitialized() const noexcept { return m_initialized; }

    // Opt-in GPU skinning; disabled by default.
    void SetGpuSkinningEnabled(bool enabled) noexcept { m_gpuEnabled = enabled; }
    bool IsGpuSkinningEnabled() const noexcept { return m_gpuEnabled; }
    bool IsGpuSkinningReady() const noexcept { return m_gpuSkin.Initialized; }
    // Compiles Skinning.hlsl and allocates reusable GPU skinning resources.
    bool InitializeGpuSkinning(RHI::RHIContext& context, ShaderCompiler& compiler);
    const GpuSkinningStats& GetGpuSkinningStats() const noexcept { return m_gpuStats; }

    // Records compute dispatches + vertex-buffer copies into `list`; caller
    // executes `list` on the Direct queue. Tick() calls this on its own list.
    void DispatchGpuSkinning(RHI::RHICommandList& list, uint32_t frameIndex);

    // Optional per-entity animation graph attachments. When a state machine is
    // present it replaces the default AnimationController playback.
    std::shared_ptr<Animation::AnimationStateMachine> GetStateMachine(
        Scene::EntityId id) const noexcept;
    void SetStateMachine(
        Scene::EntityId id, std::shared_ptr<Animation::AnimationStateMachine> stateMachine);
    std::shared_ptr<Animation::AnimationLayerStack> GetLayerStack(
        Scene::EntityId id) const noexcept;
    void SetLayerStack(
        Scene::EntityId id, std::shared_ptr<Animation::AnimationLayerStack> layers);
    std::shared_ptr<Animation::RootMotionController> GetRootMotionController(
        Scene::EntityId id) const noexcept;
    void SetRootMotionController(
        Scene::EntityId id, std::shared_ptr<Animation::RootMotionController> rootMotion);
    void SetTwoBoneIK(Scene::EntityId id, const Animation::TwoBoneIKPoseConfig& config);
    void ClearTwoBoneIK(Scene::EntityId id) noexcept;

    // Registers Skeleton / AnimationClip runtime assets for a glTF scene and
    // ensures entities with node-named animation tracks carry AnimationComponent.
    bool RegisterImportedScene(const std::string& canonicalPath, Scene::World& world);

    // Binds AnimationComponent entities to controllers, skeletons and meshes.
    bool SyncWorld(Scene::World& world);

    // Advances all controllers by deltaTime and applies skinning / node motion.
    void Tick(float deltaTime, Scene::World& world);

    std::size_t GetControllerCount() const noexcept { return m_states.size(); }
    std::size_t GetSkinnedMeshCount() const noexcept;
    std::shared_ptr<Animation::AnimationController> GetController(
        Scene::EntityId id) const noexcept;
    std::shared_ptr<const Animation::Skeleton> GetSkeleton(
        Scene::EntityId id) const noexcept;

private:
    struct SkinBinding
    {
        Mesh* Mesh = nullptr;
        std::vector<Vertex> RestVertices;
        std::vector<Animation::SkinVertexWeights> Weights;
    };

    struct EntityState
    {
        std::shared_ptr<Animation::Skeleton> Skeleton;
        std::shared_ptr<Animation::AnimationController> Controller;
        std::unordered_map<std::string, Scene::EntityId> NodeEntities;
        SkinBinding Skin;
        bool HasSkin = false;

        // OW-021 optional animation graph
        std::shared_ptr<Animation::AnimationStateMachine> StateMachine;
        std::shared_ptr<Animation::AnimationLayerStack> LayerStack;
        std::shared_ptr<Animation::RootMotionController> RootMotion;
        bool HasIK = false;
        Animation::TwoBoneIKPoseConfig IK;
        Animation::AnimationPose LastPose;
        bool HasLastPose = false;

        // OW-021 GPU skinning slot assignments
        uint32_t GpuVertexOffset = 0;
        uint32_t GpuBoneOffset = 0;
        uint32_t GpuCharacterSlot = 0;
        bool HasGpuSkin = false;
    };

    struct GpuSkinResources
    {
        std::unique_ptr<RHI::RHIRootSignature> RootSignature;
        std::unique_ptr<RHI::RHIPipelineState> Pipeline;
        std::unique_ptr<RHI::RHIDescriptorHeap> DescriptorHeap;
        std::unique_ptr<RHI::RHIBuffer> Constants;
        std::unique_ptr<RHI::RHIBuffer> RestVertices;
        std::unique_ptr<RHI::RHIBuffer> JointWeights;
        std::unique_ptr<RHI::RHIBuffer> BoneMatrices;
        std::unique_ptr<RHI::RHIBuffer> SkinnedVertices;
        std::unique_ptr<RHI::RHITimestampQuery> TimestampQuery;
        std::unique_ptr<RHI::RHICommandList> CommandList;
        uint32_t VertexCapacity = 0;
        uint32_t BoneCapacity = 0;
        uint32_t CharacterCapacity = 0;
        bool Initialized = false;
    };

    static constexpr uint32_t kGpuConstantsStride = 256u;
    static constexpr uint32_t kGpuVertexSlots = 4u;   // 4 x float4 = 64 bytes
    static constexpr uint32_t kGpuWeightSlots = 2u;   // 2 x float4 = 32 bytes
    static constexpr uint32_t kGpuBoneSlots = 4u;     // 4 x float4 = 64 bytes
    static constexpr uint32_t kGpuThreadsPerGroup = 64u;

    struct GpuSkinConstants
    {
        uint32_t VertexOffset = 0;
        uint32_t BoneOffset = 0;
        uint32_t VertexCount = 0;
        uint32_t BoneCount = 0;
        std::array<float, 60> Padding{};
    };
    static_assert(sizeof(GpuSkinConstants) == kGpuConstantsStride,
        "GpuSkinConstants must be 256-byte aligned for root CBV slots");

    static bool ParseIndexedPath(
        std::string_view path, std::string& basePath, uint32_t& index);
    std::shared_ptr<Animation::Skeleton> ResolveSkeleton(std::string_view path);
    std::shared_ptr<const Animation::AnimationClip> ResolveClip(std::string_view path);
    EntityState& GetOrCreateState(Scene::EntityId id);

    bool EnsureGpuCapacity(uint32_t vertexCount, uint32_t boneCount, uint32_t characterCount);
    void RebuildGpuSkinBindings();
    void ShutdownGpuSkinning();
    void RecordGpuSkinning(RHI::RHICommandList& list, uint32_t frameIndex);
    bool UploadGpuBoneMatrices(
        const std::vector<std::pair<EntityState*, std::vector<Math::Matrix4x4>>>& uploads);
    bool EvaluatePose(
        EntityState& state, float deltaTime,
        Animation::AnimationPose& pose, std::vector<Math::Matrix4x4>& skinning);

    // Caller must keep the device, queue and upload fence alive until Shutdown();
    // the fence is used for per-frame skinned mesh vertex uploads.
    RHI::RHIDevice* m_device = nullptr;
    RHI::RHICommandQueue* m_queue = nullptr;
    RHI::RHIFence* m_fence = nullptr;
    Resource::AssetManager* m_assets = nullptr;
    SceneRenderer* m_sceneRenderer = nullptr;
    bool m_initialized = false;
    std::unordered_map<uint32_t, EntityState> m_states;

    bool m_gpuEnabled = false;
    GpuSkinResources m_gpuSkin;
    GpuSkinningStats m_gpuStats;
    std::vector<std::pair<EntityState*, std::vector<Math::Matrix4x4>>> m_gpuBoneUploads;
    double m_cpuSkinningMsAccum = 0.0;
    uint64_t m_cpuSkinningFrameAccum = 0;
    uint64_t m_gpuFrameCounter = 0;
};

} // namespace Aether::Renderer
