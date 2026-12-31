#include "Renderer/Scene/SceneRenderer.h"

#include <algorithm>
#include <cstdlib>
#include <sstream>
#include <string>
#include <utility>

#include "Core/Logging/Log.h"
#include "Renderer/Geometry/Mesh.h"
#include "Resource/Asset/AssetTypes.h"
#include "Resource/Import/GLTFImporter.h"
#include "Resource/Import/TextureImporter.h"
#include "Resource/Material/MaterialResource.h"
#include "RHI/RHICommandQueue.h"
#include "RHI/RHIFence.h"
#include "Scene/Component/CameraComponent.h"
#include "Scene/Component/LightComponent.h"
#include "Scene/Component/MeshRendererComponent.h"
#include "Scene/Component/TransformComponent.h"

namespace Aether::Renderer
{

namespace
{

std::string CanonicalBuiltinPath(const char* name)
{
    return std::string("builtin://") + name;
}

MeshData ConvertImportedMesh(
    const Resource::ImportedMeshData& source, int32_t submeshIndex = -1)
{
    MeshData data;
    data.Vertices.reserve(source.Vertices.size());
    for (const auto& v : source.Vertices)
    {
        Vertex vertex;
        vertex.Position = v.Position;
        vertex.Normal = v.Normal;
        vertex.UV = v.TexCoord;
        vertex.Tangent = { v.Tangent.X, v.Tangent.Y, v.Tangent.Z, 1.0f };
        data.Vertices.push_back(vertex);
    }
    if (submeshIndex >= 0 &&
        static_cast<std::size_t>(submeshIndex) < source.Submeshes.size())
    {
        const Resource::ImportedSubmesh& submesh = source.Submeshes[submeshIndex];
        data.Indices.reserve(submesh.IndexCount);
        for (uint32_t i = 0; i < submesh.IndexCount; ++i)
        {
            const uint32_t index = submesh.FirstIndex + i;
            if (index < source.Indices.size())
            {
                data.Indices.push_back(source.Indices[index]);
            }
        }
    }
    else
    {
        data.Indices = source.Indices;
    }
    return data;
}

std::string SubmeshAssetPath(
    std::string_view gltfPath, uint32_t meshIndex, uint32_t submeshIndex)
{
    return std::string(gltfPath) + "#" + std::to_string(meshIndex) + "." +
           std::to_string(submeshIndex);
}

} // namespace

Resource::AssetId SceneRenderer::BuiltinMeshId(const char* name)
{
    return Resource::AssetId::FromPath(Resource::AssetType::Mesh, CanonicalBuiltinPath(name));
}

bool SceneRenderer::Initialize(
    RHI::RHIDevice& device,
    RHI::RHICommandQueue& queue,
    RHI::RHIFence& fence,
    Renderer& renderer,
    Resource::AssetManager& assets,
    RHI::RHIFormat colorFormat)
{
    Shutdown();
    m_device = &device;
    m_queue = &queue;
    m_fence = &fence;
    m_renderer = &renderer;
    m_assets = &assets;
    m_colorFormat = colorFormat;
    m_initialized = true;
    return true;
}

void SceneRenderer::Shutdown()
{
    m_materials.clear();
    m_importedMeshes.clear();
    m_textures.clear();
    m_failedMeshes.clear();
    m_initialized = false;
    m_device = nullptr;
    m_queue = nullptr;
    m_fence = nullptr;
    m_renderer = nullptr;
    m_assets = nullptr;
}

const Mesh* SceneRenderer::ResolveMesh(Resource::AssetId id)
{
    if (!m_renderer) return nullptr;
    std::string path;
    if (m_assets)
    {
        if (const Resource::AssetRecord* record = m_assets->Find(id))
        {
            path = record->SourcePath;
        }
    }
    if (path == "builtin://cube") return &m_renderer->GetCubeMesh();
    if (path == "builtin://sphere") return &m_renderer->GetSphereMesh();
    if (path == "builtin://plane") return &m_renderer->GetPlaneMesh();
    if (path == "builtin://triangle") return &m_renderer->GetTriangleMesh();
    if (!path.empty() && path.rfind("builtin://", 0) == 0)
    {
        return nullptr;
    }

    const auto it = m_importedMeshes.find(id);
    if (it != m_importedMeshes.end())
    {
        return it->second->IsInitialized() ? it->second.get() : nullptr;
    }
    if (m_failedMeshes.count(id) != 0)
    {
        return nullptr;
    }

    // Imported glTF submeshes are addressed as "path#meshIndex.submeshIndex".
    const std::size_t hash = path.find('#');
    if (hash != std::string::npos)
    {
        const std::string basePath = path.substr(0, hash);
        const std::string selector = path.substr(hash + 1);
        const std::size_t dot = selector.find('.');
        uint32_t meshIndex = 0;
        uint32_t submeshIndex = 0;
        try
        {
            meshIndex = static_cast<uint32_t>(std::stoul(
                dot == std::string::npos ? selector : selector.substr(0, dot)));
            submeshIndex = dot == std::string::npos
                ? 0u : static_cast<uint32_t>(std::stoul(selector.substr(dot + 1)));
        }
        catch (...)
        {
            m_failedMeshes.insert(id);
            return nullptr;
        }
        auto imported = m_assets->Load<Resource::ImportedSceneData>(
            Resource::AssetType::Mesh, basePath);
        if (!imported || meshIndex >= imported->Meshes.size())
        {
            m_failedMeshes.insert(id);
            return nullptr;
        }
        if (!UploadImportedSubmesh(id, imported->Meshes[meshIndex], submeshIndex))
        {
            m_failedMeshes.insert(id);
            return nullptr;
        }
        return ResolveMesh(id);
    }

    if (!UploadImportedMesh(id))
    {
        m_failedMeshes.insert(id);
        return nullptr;
    }
    return ResolveMesh(id);
}

bool SceneRenderer::UploadImportedSubmesh(
    Resource::AssetId id, const Resource::ImportedMeshData& source,
    uint32_t submeshIndex)
{
    if (!m_device || !m_queue || !m_fence || !id.IsValid())
    {
        return false;
    }
    const MeshData data = ConvertImportedMesh(
        source, static_cast<int32_t>(submeshIndex));
    if (data.Vertices.empty() || data.Indices.empty())
    {
        return false;
    }
    auto mesh = std::make_unique<Mesh>();
    if (!mesh->Initialize(*m_device, *m_queue, *m_fence, data))
    {
        return false;
    }
    m_importedMeshes.emplace(id, std::move(mesh));
    return true;
}

bool SceneRenderer::UploadImportedMesh(Resource::AssetId id)
{
    if (!m_device || !m_queue || !m_fence || !m_assets || !id.IsValid())
    {
        return false;
    }
    const Resource::AssetRecord* record = m_assets->Find(id);
    if (!record || record->SourcePath.empty())
    {
        return false;
    }
    std::string sourcePath = record->SourcePath;
    std::shared_ptr<Resource::ImportedSceneData> imported;
    if (record->Data && record->DataType == std::type_index(typeid(Resource::ImportedSceneData)))
    {
        imported = std::static_pointer_cast<Resource::ImportedSceneData>(record->Data);
    }
    else
    {
        const std::filesystem::path resolved = m_assets->ResolveFilePath(sourcePath);
        imported = Resource::GLTFImporter::ImportFile(resolved.string());
        if (!imported)
        {
            return false;
        }
        m_assets->Register(id, sourcePath, Resource::AssetOrigin::Imported,
            std::static_pointer_cast<void>(imported),
            std::type_index(typeid(Resource::ImportedSceneData)));
    }
    if (imported->Meshes.empty())
    {
        return false;
    }
    auto mesh = std::make_unique<Mesh>();
    const MeshData data = ConvertImportedMesh(imported->Meshes.front());
    if (!mesh->Initialize(*m_device, *m_queue, *m_fence, data))
    {
        AETHER_LOG_ERROR("SceneRenderer", "Failed to upload imported mesh '", sourcePath, "'");
        return false;
    }
    m_importedMeshes.emplace(id, std::move(mesh));
    return true;
}

std::shared_ptr<Resource::ImportedTextureData> SceneRenderer::ResolveEmbeddedTexture(
    std::string_view path)
{
    if (!m_assets || path.rfind("embedded://", 0) != 0)
    {
        return nullptr;
    }
    const std::string canonical = Resource::CanonicalizeAssetPath(path);
    if (const Resource::AssetRecord* record = m_assets->FindByPath(
            Resource::AssetType::Texture, canonical))
    {
        if (record->Data &&
            record->DataType == std::type_index(typeid(Resource::ImportedTextureData)))
        {
            return std::static_pointer_cast<Resource::ImportedTextureData>(record->Data);
        }
    }

    const std::size_t slash = canonical.rfind('/');
    if (slash <= 11) return nullptr;
    const std::string sceneName = canonical.substr(11, slash - 11);
    uint32_t index = 0;
    try
    {
        index = static_cast<uint32_t>(std::stoul(canonical.substr(slash + 1)));
    }
    catch (...)
    {
        return nullptr;
    }

    // Locate the imported glTF scene carrying the embedded image bytes.
    for (const auto& record : m_assets->GetRecords())
    {
        if (!record.Data ||
            record.DataType != std::type_index(typeid(Resource::ImportedSceneData)))
        {
            continue;
        }
        auto imported = std::static_pointer_cast<Resource::ImportedSceneData>(record.Data);
        if (imported->Name != sceneName || index >= imported->Textures.size())
        {
            continue;
        }
        const Resource::ImportedTextureData& source = imported->Textures[index];
        std::shared_ptr<Resource::ImportedTextureData> decoded;
        if (!source.EncodedBytes.empty())
        {
            decoded = Resource::TextureImporter::ImportFromMemory(
                source.EncodedBytes.data(), source.EncodedBytes.size(), source.Extension);
        }
        else if (source.Width > 0 && source.Height > 0 && !source.RGBA.empty())
        {
            decoded = std::make_shared<Resource::ImportedTextureData>();
            decoded->Width = source.Width;
            decoded->Height = source.Height;
            decoded->RGBA = source.RGBA;
            decoded->SourceFormat = source.SourceFormat;
        }
        if (!decoded || decoded->Width == 0 || decoded->Height == 0)
        {
            return nullptr;
        }
        m_assets->Register(Resource::AssetType::Texture, canonical,
            Resource::AssetOrigin::Imported, decoded);
        return decoded;
    }
    return nullptr;
}

const Texture2D* SceneRenderer::ResolveTexture(Resource::AssetId id, bool srgb)
{
    if (!id.IsValid() || !m_device || !m_queue || !m_fence || !m_assets) return nullptr;
    // sRGB and linear views of the same asset require different GPU formats
    // (R8G8B8A8_UNORM_SRGB vs R8G8B8A8_UNORM), so the cache key includes srgb.
    const uint64_t cacheKey = (id.GetHash() << 1) | (srgb ? 1ull : 0ull);
    const auto it = m_textures.find(cacheKey);
    if (it != m_textures.end())
    {
        return it->second->IsInitialized() ? it->second.get() : nullptr;
    }
    const Resource::AssetRecord* record = m_assets->Find(id);
    if (!record || record->SourcePath.empty()) return nullptr;

    std::shared_ptr<Resource::ImportedTextureData> imported;
    if (record->SourcePath.rfind("embedded://", 0) == 0)
    {
        imported = ResolveEmbeddedTexture(record->SourcePath);
    }
    else
    {
        imported = m_assets->Load<Resource::ImportedTextureData>(
            Resource::AssetType::Texture, record->SourcePath);
    }
    if (!imported || imported->Width == 0 || imported->Height == 0) return nullptr;

    auto texture = std::make_unique<Texture2D>();
    if (!texture->Initialize(*m_device, *m_queue, *m_fence,
            imported->Width, imported->Height,
            imported->RGBA.data(), imported->RGBA.size(), "ImportedTexture",
            nullptr, srgb))
    {
        return nullptr;
    }
    const Texture2D* result = texture.get();
    m_textures.emplace(cacheKey, std::move(texture));
    return result;
}

const PBRMaterial* SceneRenderer::ResolveMaterial(Resource::AssetId id)
{
    if (!m_device || !m_renderer || !m_assets || !id.IsValid()) return nullptr;
    const auto it = m_materials.find(id);
    if (it != m_materials.end())
    {
        return it->second->IsInitialized() ? it->second.get() : nullptr;
    }
    const Resource::AssetRecord* record = m_assets->Find(id);
    if (!record || !record->Data ||
        record->DataType != std::type_index(typeid(Resource::MaterialResource)))
    {
        return nullptr;
    }
    const auto* source = static_cast<const Resource::MaterialResource*>(record->Data.get());
    PBRMaterialDesc desc;
    desc.ColorTargetFormat = m_colorFormat;
    desc.DepthStencilFormat = RHI::RHIFormat::D32_FLOAT;
    desc.CullMode = source->DoubleSided ? RHI::RHICullMode::None : RHI::RHICullMode::Back;
    desc.AlphaBlendEnabled = source->AlphaMode == Resource::MaterialAlphaMode::Blend;
    desc.AlphaMode = static_cast<uint32_t>(source->AlphaMode);
    desc.AlphaCutoff = source->AlphaCutoff;
    desc.UVTransform = source->UVTransform;
    desc.UVRotation = source->UVRotation;
    desc.OcclusionStrength = source->OcclusionStrength;
    desc.NormalScale = source->NormalScale;
    desc.CombinedORM = source->CombinedORM;
    // sRGB: BaseColor + Emissive color textures. Linear: Normal + MR + AO.
    desc.BaseColorTexture = ResolveTexture(source->BaseColorTexture, true);
    desc.NormalTexture = ResolveTexture(source->NormalTexture, false);
    desc.MetallicRoughnessTexture = ResolveTexture(source->MetallicRoughnessTexture, false);
    desc.OcclusionTexture = source->CombinedORM
        ? desc.MetallicRoughnessTexture
        : ResolveTexture(source->OcclusionTexture, false);
    desc.EmissiveTexture = ResolveTexture(source->EmissiveTexture, true);

    PBRMaterialParams params;
    params.BaseColor = source->BaseColor;
    params.Metallic = source->Metallic;
    params.Roughness = source->Roughness;
    params.EmissiveColor = { source->Emissive.X, source->Emissive.Y, source->Emissive.Z, 1.0f };
    params.EmissiveIntensity = source->EmissiveIntensity;

    auto material = std::make_unique<PBRMaterial>();
    if (!material->Initialize(*m_device, m_renderer->GetShaderCompiler(),
            m_renderer->GetPBRShaderPath(), desc, params))
    {
        AETHER_LOG_ERROR("SceneRenderer", "Failed to initialize material '", source->Name, "'");
        return nullptr;
    }
    const PBRMaterial* result = material.get();
    m_materials.emplace(id, std::move(material));
    return result;
}

const PBRMaterial* SceneRenderer::GetMaterial(Resource::AssetId id) const noexcept
{
    const auto it = m_materials.find(id);
    return it == m_materials.end() ? nullptr : it->second.get();
}

bool SceneRenderer::UploadInstancedAsset(
    Resource::AssetId meshAsset, Resource::AssetId materialAsset)
{
    if (!m_initialized || !ResolveMesh(meshAsset)) return false;
    if (materialAsset.IsValid() && !ResolveMaterial(materialAsset)) return false;
    return true;
}

bool SceneRenderer::UpdateMaterialParameters(
    Resource::AssetId id, const PBRMaterialParams& params)
{
    auto it = m_materials.find(id);
    if (it == m_materials.end() || !it->second || !m_assets || !m_renderer)
    {
        return false;
    }

    // Constant buffers are not per-frame double buffered: wait for in-flight
    // GPU work before overwriting material parameters.
    m_renderer->WaitForGPU();
    if (!it->second->SetParameters(params))
    {
        return false;
    }

    const Resource::AssetRecord* record = m_assets->Find(id);
    if (record && record->Data &&
        record->DataType == std::type_index(typeid(Resource::MaterialResource)))
    {
        auto* source = static_cast<Resource::MaterialResource*>(record->Data.get());
        source->BaseColor = params.BaseColor;
        source->Metallic = params.Metallic;
        source->Roughness = params.Roughness;
        source->Emissive = {
            params.EmissiveColor.X * params.EmissiveIntensity,
            params.EmissiveColor.Y * params.EmissiveIntensity,
            params.EmissiveColor.Z * params.EmissiveIntensity };
    }
    return true;
}

bool SceneRenderer::SyncWorld(const Scene::World& world)
{
    if (!m_initialized) return false;
    world.ForEachComponent<Scene::MeshRendererComponent>(
        [this](Scene::EntityId, const Scene::MeshRendererComponent& renderer)
    {
        if (!renderer.Visible) return;
        ResolveMesh(renderer.MeshAsset);
        if (renderer.MaterialAsset.IsValid())
        {
            ResolveMaterial(renderer.MaterialAsset);
        }
    });
    return true;
}

bool SceneRenderer::PopulateGltfScene(
    const std::string& relativePath, Scene::World& world,
    Resource::AssetManager& assets, std::string& error)
{
    error.clear();
    const std::string canonical = Resource::CanonicalizeAssetPath(relativePath);
    auto imported = assets.Load<Resource::ImportedSceneData>(
        Resource::AssetType::Mesh, canonical);
    if (!imported || imported->Meshes.empty())
    {
        error = "Failed to import glTF scene: " + canonical;
        return false;
    }
    const auto* gltfRecord = assets.FindByPath(Resource::AssetType::Mesh, canonical);
    const std::string gltfPath = gltfRecord ? gltfRecord->SourcePath : canonical;

    // Expose embedded texture payloads (GLB / data URI) under logical paths.
    for (const auto& texture : imported->Textures)
    {
        if (!texture.Name.empty())
        {
            assets.RegisterSource(Resource::AssetType::Texture, texture.Name);
        }
    }

    // glTF texture URIs are relative to the glTF file's directory, while
    // AssetManager paths are relative to the Content root. Resolve them once
    // so serialized materials store stable Content-relative paths.
    const std::size_t gltfSlash = gltfPath.rfind('/');
    const std::string gltfDir = gltfSlash == std::string::npos
        ? std::string{} : gltfPath.substr(0, gltfSlash + 1);
    auto resolveTexturePath = [&](const std::string& path) -> std::string
    {
        if (path.empty() || path.rfind("embedded://", 0) == 0)
        {
            return path;
        }
        return Resource::CanonicalizeAssetPath(gltfDir + path);
    };
    auto registerTexturePath = [&](const std::string& path)
    {
        const std::string resolved = resolveTexturePath(path);
        if (!resolved.empty())
        {
            assets.RegisterSource(Resource::AssetType::Texture, resolved);
        }
    };
    for (const auto& material : imported->Materials)
    {
        registerTexturePath(material.BaseColorTexturePath);
        registerTexturePath(material.NormalTexturePath);
        registerTexturePath(material.MetallicRoughnessTexturePath);
        registerTexturePath(material.OcclusionTexturePath);
        registerTexturePath(material.EmissiveTexturePath);
    }

    // Derive a stable stem for runtime material asset paths.
    std::string stem = gltfPath;
    const std::size_t lastSlash = stem.rfind('/');
    if (lastSlash != std::string::npos) stem.erase(0, lastSlash + 1);
    const std::size_t dot = stem.rfind('.');
    if (dot != std::string::npos) stem.erase(dot);
    if (stem.empty()) stem = "gltf";

    std::vector<Resource::AssetId> materialIds;
    materialIds.reserve(imported->Materials.size());
    for (uint32_t i = 0; i < imported->Materials.size(); ++i)
    {
        Resource::MaterialResource material =
            Resource::MaterialResource::FromImported(imported->Materials[i], {});
        material.BaseColorTexture = Resource::AssetId::FromPath(
            Resource::AssetType::Texture,
            resolveTexturePath(imported->Materials[i].BaseColorTexturePath));
        material.NormalTexture = Resource::AssetId::FromPath(
            Resource::AssetType::Texture,
            resolveTexturePath(imported->Materials[i].NormalTexturePath));
        material.MetallicRoughnessTexture = Resource::AssetId::FromPath(
            Resource::AssetType::Texture,
            resolveTexturePath(imported->Materials[i].MetallicRoughnessTexturePath));
        material.OcclusionTexture = Resource::AssetId::FromPath(
            Resource::AssetType::Texture,
            resolveTexturePath(imported->Materials[i].OcclusionTexturePath));
        material.EmissiveTexture = Resource::AssetId::FromPath(
            Resource::AssetType::Texture,
            resolveTexturePath(imported->Materials[i].EmissiveTexturePath));
        if (material.Name.empty())
        {
            material.Name = "Material" + std::to_string(i);
        }
        const std::string materialPath =
            "materials/" + stem + "_" + std::to_string(i) + ".json";
        const auto materialId = Resource::AssetId::FromPath(
            Resource::AssetType::Material, materialPath);
        assets.Register(Resource::AssetType::Material, materialPath,
            Resource::AssetOrigin::Runtime,
            std::make_shared<Resource::MaterialResource>(std::move(material)));
        materialIds.push_back(materialId);
    }

    // Register one stable mesh path per (glTF mesh, submesh) pair; GPU upload
    // happens on demand through ResolveMesh so this function stays CPU-only.
    std::vector<std::vector<std::pair<Resource::AssetId, Resource::AssetId>>> meshSubmeshes(
        imported->Meshes.size());
    for (uint32_t m = 0; m < imported->Meshes.size(); ++m)
    {
        const Resource::ImportedMeshData& source = imported->Meshes[m];
        for (uint32_t s = 0; s < source.Submeshes.size(); ++s)
        {
            const std::string submeshPath = SubmeshAssetPath(gltfPath, m, s);
            const auto submeshId = Resource::AssetId::FromPath(
                Resource::AssetType::Mesh, submeshPath);
            assets.RegisterSource(Resource::AssetType::Mesh, submeshPath);
            const uint32_t materialIndex = source.Submeshes[s].MaterialIndex;
            const Resource::AssetId materialId = materialIndex < materialIds.size()
                ? materialIds[materialIndex] : Resource::AssetId::Invalid();
            meshSubmeshes[m].push_back({ submeshId, materialId });
        }
    }

    std::vector<Scene::EntityId> nodeEntities(
        imported->Nodes.size(), Scene::EntityId::Invalid());
    for (uint32_t n = 0; n < imported->Nodes.size(); ++n)
    {
        const Resource::ImportedNode& node = imported->Nodes[n];
        Scene::Entity entity = world.CreateEntity(node.Name);
        Scene::TransformComponent transform;
        transform.Position = node.Translation;
        transform.Rotation = node.Rotation;
        transform.Scale = node.Scale;
        transform.UseCustomLocalMatrix = node.UseCustomLocalMatrix;
        transform.CustomLocalMatrix = node.LocalMatrix;
        transform.RefreshLocal();
        world.AddComponent<Scene::TransformComponent>(entity.GetId(), transform);
        nodeEntities[n] = entity.GetId();
        if (node.ParentIndex >= 0 &&
            static_cast<std::size_t>(node.ParentIndex) < nodeEntities.size())
        {
            world.SetParent(entity.GetId(), nodeEntities[node.ParentIndex]);
        }
    }

    for (uint32_t n = 0; n < imported->Nodes.size(); ++n)
    {
        const Resource::ImportedNode& node = imported->Nodes[n];
        if (node.MeshIndex < 0 ||
            static_cast<std::size_t>(node.MeshIndex) >= meshSubmeshes.size())
        {
            continue;
        }
        const uint32_t meshIndex = static_cast<uint32_t>(node.MeshIndex);
        for (uint32_t s = 0; s < meshSubmeshes[meshIndex].size(); ++s)
        {
            const auto& [submeshId, materialId] = meshSubmeshes[meshIndex][s];
            const std::string& submeshName =
                imported->Meshes[meshIndex].Submeshes[s].Name;
            Scene::Entity part = world.CreateEntity(node.Name + "_" + submeshName);
            Scene::TransformComponent local;
            local.RefreshLocal();
            world.AddComponent<Scene::TransformComponent>(part.GetId(), local);
            world.SetParent(part.GetId(), nodeEntities[n]);
            Scene::MeshRendererComponent renderer;
            renderer.MeshAsset = submeshId;
            renderer.MaterialAsset = materialId;
            world.AddComponent<Scene::MeshRendererComponent>(part.GetId(), renderer);
        }
    }

    AETHER_LOG_INFO("SceneRenderer", "Populated glTF scene '", canonical, "': ",
        imported->Meshes.size(), " meshes, ", imported->Materials.size(),
        " materials, ", imported->Nodes.size(), " nodes, ",
        world.GetEntityCount(), " entities");
    return true;
}

bool SceneRenderer::ImportGltfScene(
    const std::string& relativePath, Scene::World& world, std::string& error)
{
    if (!m_initialized || !m_assets)
    {
        error = "SceneRenderer is not initialized";
        return false;
    }
    if (!PopulateGltfScene(relativePath, world, *m_assets, error))
    {
        return false;
    }
    return SyncWorld(world);
}

bool SceneRenderer::BuildFrame(Scene::World& world, SceneFrameData& out)
{
    if (!m_initialized) return false;
    out = SceneFrameData{};
    world.UpdateTransforms();

    // Primary directional light selection rule:
    //   1. Prefer the first Directional light with CastShadow == true.
    //   2. If none casts shadows, fall back to the first Directional light for
    //      shading only, and disable the directional shadow pass.
    //   3. Any remaining directional lights are added as local lights.
    Scene::EntityId firstDirectional = Scene::EntityId::Invalid();
    Scene::EntityId shadowDirectional = Scene::EntityId::Invalid();
    world.ForEachComponent<Scene::LightComponent>(
        [&](Scene::EntityId id, const Scene::LightComponent& light)
    {
        if (light.LightType != Scene::LightComponent::Type::Directional) return;
        if (!world.IsAlive(firstDirectional)) firstDirectional = id;
        if (light.CastShadow && !world.IsAlive(shadowDirectional)) shadowDirectional = id;
    });
    const Scene::EntityId primaryDirectional =
        world.IsAlive(shadowDirectional) ? shadowDirectional : firstDirectional;
    out.PrimaryDirectionalCastsShadow = world.IsAlive(shadowDirectional);

    world.ForEachComponent<Scene::LightComponent>(
        [&](Scene::EntityId id, const Scene::LightComponent& light)
    {
        const auto* transform = world.GetComponent<Scene::TransformComponent>(id);
        const Math::Matrix4x4 worldMatrix = transform ? transform->WorldMatrix
                                                      : Math::Matrix4x4::Identity();
        if (light.LightType == Scene::LightComponent::Type::Directional)
        {
            if (id == primaryDirectional)
            {
                const Math::Vector3 direction = light.GetDirection(worldMatrix);
                out.LightDirection = { direction.X, direction.Y, direction.Z, 0.0f };
                out.LightColor = { light.Color.X * light.Intensity,
                                   light.Color.Y * light.Intensity,
                                   light.Color.Z * light.Intensity, 0.0f };
                // Keep the legacy directional term visible alongside PBR IBL.
                out.LightColor = out.LightColor * 0.45f;
            }
            else if (out.LocalLights.size() < kMaxLights)
            {
                out.LocalLights.push_back(Light::MakeDirectional(
                    light.GetDirection(worldMatrix), light.Color, light.Intensity));
            }
        }
        else if (out.LocalLights.size() < kMaxLights)
        {
            const Math::Vector3 position{ worldMatrix.At(3, 0), worldMatrix.At(3, 1),
                                          worldMatrix.At(3, 2) };
            if (light.LightType == Scene::LightComponent::Type::Point)
            {
                out.LocalLights.push_back(Light::MakePoint(
                    position, light.Color, light.Intensity, light.Range));
            }
            else
            {
                out.LocalLights.push_back(Light::MakeSpot(
                    position, light.GetDirection(worldMatrix), light.Color,
                    light.Intensity, light.Range,
                    Math::RadiansToDegrees(light.InnerConeAngle),
                    Math::RadiansToDegrees(light.OuterConeAngle)));
            }
        }
    });

    world.ForEachComponent<Scene::CameraComponent>(
        [&](Scene::EntityId id, const Scene::CameraComponent& camera)
    {
        if (!camera.Active || out.HasActiveCamera) return;
        const auto* transform = world.GetComponent<Scene::TransformComponent>(id);
        const Math::Matrix4x4& worldMatrix = transform ? transform->WorldMatrix
                                                       : Math::Matrix4x4::Identity();
        out.CameraPosition = { worldMatrix.At(3, 0), worldMatrix.At(3, 1), worldMatrix.At(3, 2) };
        out.CameraForward = Math::Vector3(worldMatrix.At(2, 0), worldMatrix.At(2, 1),
                                          worldMatrix.At(2, 2)).Normalize();
        out.HasActiveCamera = true;
    });

    world.ForEachComponent<Scene::MeshRendererComponent>(
        [&](Scene::EntityId id, const Scene::MeshRendererComponent& component)
    {
        if (!component.Visible || out.Items.size() >= Renderer::kMaxRenderItems) return;
        const Mesh* mesh = ResolveMesh(component.MeshAsset);
        if (!mesh) return;
        const auto* transform = world.GetComponent<Scene::TransformComponent>(id);
        const Math::Matrix4x4 model = transform ? transform->WorldMatrix
                                                : Math::Matrix4x4::Identity();
        RenderItem item;
        item.Mesh = mesh;
        item.PBR = component.MaterialAsset.IsValid()
            ? ResolveMaterial(component.MaterialAsset) : nullptr;
        item.Model = model;
        item.NormalMatrix = model.NormalMatrix();
        item.BaseColor = Math::Vector4::One();
        item.CastShadow = component.CastShadow;
        out.Items.push_back(item);
    });
    return true;
}

} // namespace Aether::Renderer
