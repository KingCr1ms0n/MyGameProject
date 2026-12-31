#pragma once

#include <cstdint>
#include <memory>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "Renderer/Lighting/Light.h"
#include "Renderer/Material/PBRMaterial.h"
#include "Renderer/Renderer.h"
#include "Renderer/Texture/Texture2D.h"
#include "Resource/Asset/AssetId.h"
#include "Resource/Asset/AssetManager.h"
#include "RHI/RHITypes.h"
#include "Scene/World.h"

namespace Aether::RHI { class RHIDevice; class RHICommandQueue; class RHIFence; }

namespace Aether::Renderer
{

struct SceneFrameData
{
    std::vector<RenderItem> Items;
    Math::Vector4 LightDirection{ -0.45f, -0.55f, 0.70f, 0.0f };
    Math::Vector4 LightColor{ 0.45f, 0.45f, 0.45f, 0.0f };
    Math::Vector4 AmbientLight{ 0.04f, 0.04f, 0.04f, 0.0f };
    std::vector<Light> LocalLights;
    Math::Vector3 CameraPosition{};
    Math::Vector3 CameraForward{ 0.0f, 0.0f, 1.0f };
    bool HasActiveCamera = false;
    // True when the selected primary directional light has CastShadow enabled.
    bool PrimaryDirectionalCastsShadow = false;
};

// Bridges a data-driven Scene::World + Resource::AssetManager to the forward
// Renderer. Resolves built-in and glTF-imported meshes, PBR material resources
// and normal-map textures into GPU resources, then assembles a render frame
// from Transform / Camera / MeshRenderer / Light components.
class SceneRenderer
{
public:
    static Resource::AssetId BuiltinMeshId(const char* name);

    bool Initialize(
        RHI::RHIDevice& device,
        RHI::RHICommandQueue& queue,
        RHI::RHIFence& fence,
        Renderer& renderer,
        Resource::AssetManager& assets,
        RHI::RHIFormat colorFormat);
    void Shutdown();
    bool IsInitialized() const noexcept { return m_initialized; }

    bool SyncWorld(const Scene::World& world);
    bool BuildFrame(Scene::World& world, SceneFrameData& out);

    // CPU-only glTF 2.0 scene population through AssetManager: creates stable
    // material resources and hierarchical entities with submesh references.
    // The resulting world can be serialized with SceneSerializer and reloaded.
    static bool PopulateGltfScene(
        const std::string& relativePath, Scene::World& world,
        Resource::AssetManager& assets, std::string& error);

    // PopulateGltfScene + GPU resource synchronization for immediate rendering.
    bool ImportGltfScene(
        const std::string& relativePath, Scene::World& world, std::string& error);

    std::size_t GetUploadedMeshCount() const noexcept { return m_importedMeshes.size(); }
    std::size_t GetUploadedMaterialCount() const noexcept { return m_materials.size(); }
    Mesh* GetUploadedMesh(Resource::AssetId id) const noexcept
    {
        const auto it = m_importedMeshes.find(id);
        return it == m_importedMeshes.end() ? nullptr : it->second.get();
    }
    // Editor Material Editor access: updates material constant buffers and
    // their backing MaterialResource so edits survive scene serialization.
    const PBRMaterial* GetMaterial(Resource::AssetId id) const noexcept;
    bool UpdateMaterialParameters(Resource::AssetId id, const PBRMaterialParams& params);
    // Resolves either an uploaded imported mesh or a built-in primitive.
    const Mesh* GetMesh(Resource::AssetId id) { return ResolveMesh(id); }

    // Uploads GPU resources for assets consumed by GPU instancing (foliage,
    // rocks, etc.) without creating regular RenderItems. SyncWorld only visits
    // visible MeshRendererComponents, so instancing-only assets must be
    // preloaded explicitly to keep their Mesh/Material pointers valid.
    bool UploadInstancedAsset(
        Resource::AssetId meshAsset, Resource::AssetId materialAsset);

private:
    const Mesh* ResolveMesh(Resource::AssetId id);
    const PBRMaterial* ResolveMaterial(Resource::AssetId id);
    const Texture2D* ResolveTexture(Resource::AssetId id, bool srgb = false);
    const Texture2D* ResolveNormalTexture(Resource::AssetId id);
    std::shared_ptr<Resource::ImportedTextureData> ResolveEmbeddedTexture(
        std::string_view path);
    bool UploadImportedMesh(Resource::AssetId id);
    bool UploadImportedSubmesh(
        Resource::AssetId id, const Resource::ImportedMeshData& source,
        uint32_t submeshIndex);

    RHI::RHIDevice* m_device = nullptr;
    RHI::RHICommandQueue* m_queue = nullptr;
    RHI::RHIFence* m_fence = nullptr;
    Renderer* m_renderer = nullptr;
    Resource::AssetManager* m_assets = nullptr;
    RHI::RHIFormat m_colorFormat = RHI::RHIFormat::R8G8B8A8_UNORM;
    bool m_initialized = false;

    std::unordered_map<Resource::AssetId, std::unique_ptr<Mesh>> m_importedMeshes;
    std::unordered_map<Resource::AssetId, std::unique_ptr<PBRMaterial>> m_materials;
    // Keyed by (AssetId::GetHash(), srgb) so a BaseColor sRGB view and a
    // Normal/data linear view of the same asset never alias each other.
    std::unordered_map<uint64_t, std::unique_ptr<Texture2D>> m_textures;
    std::unordered_set<Resource::AssetId> m_failedMeshes;
};

} // namespace Aether::Renderer
