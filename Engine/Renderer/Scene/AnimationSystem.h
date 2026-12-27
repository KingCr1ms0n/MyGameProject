#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "Animation/AnimationController.h"
#include "Animation/Skeleton.h"
#include "Animation/Skinning.h"
#include "Renderer/Geometry/Mesh.h"
#include "Renderer/Scene/SceneRenderer.h"
#include "Resource/Asset/AssetManager.h"
#include "Scene/EntityId.h"
#include "Scene/World.h"

namespace Aether::RHI { class RHIDevice; class RHICommandQueue; class RHIFence; }

namespace Aether::Renderer
{

// Bridges imported glTF skeletons / animation clips to Scene::World entities.
// Drives both node-track animation (rigid joint / prop motion) and LBS
// skinning (CPU deformation + fenced vertex-buffer upload) so every render
// pass (GBuffer, shadow maps, forward) sees the animated geometry.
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
    };

    static bool ParseIndexedPath(
        std::string_view path, std::string& basePath, uint32_t& index);
    std::shared_ptr<Animation::Skeleton> ResolveSkeleton(std::string_view path);
    std::shared_ptr<const Animation::AnimationClip> ResolveClip(std::string_view path);
    EntityState& GetOrCreateState(Scene::EntityId id);

    // Caller must keep the device, queue and upload fence alive until Shutdown();
    // the fence is used for per-frame skinned mesh vertex uploads.
    RHI::RHIDevice* m_device = nullptr;
    RHI::RHICommandQueue* m_queue = nullptr;
    RHI::RHIFence* m_fence = nullptr;
    Resource::AssetManager* m_assets = nullptr;
    SceneRenderer* m_sceneRenderer = nullptr;
    bool m_initialized = false;
    std::unordered_map<uint32_t, EntityState> m_states;
};

} // namespace Aether::Renderer
