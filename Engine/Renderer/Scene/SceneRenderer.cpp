#include "Renderer/Scene/SceneRenderer.h"

#include <algorithm>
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

MeshData ConvertImportedMesh(const Resource::ImportedMeshData& source)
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
    data.Indices = source.Indices;
    return data;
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
    if (!UploadImportedMesh(id))
    {
        m_failedMeshes.insert(id);
        return nullptr;
    }
    return ResolveMesh(id);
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

const Texture2D* SceneRenderer::ResolveNormalTexture(Resource::AssetId id)
{
    if (!id.IsValid() || !m_device || !m_queue || !m_fence || !m_assets) return nullptr;
    const auto it = m_textures.find(id);
    if (it != m_textures.end())
    {
        return it->second->IsInitialized() ? it->second.get() : nullptr;
    }
    const Resource::AssetRecord* record = m_assets->Find(id);
    if (!record || record->SourcePath.empty()) return nullptr;

    auto imported = m_assets->Load<Resource::ImportedTextureData>(
        Resource::AssetType::Texture, record->SourcePath);
    if (!imported || imported->Width == 0 || imported->Height == 0) return nullptr;

    auto texture = std::make_unique<Texture2D>();
    if (!texture->Initialize(*m_device, *m_queue, *m_fence,
            imported->Width, imported->Height,
            imported->RGBA.data(), imported->RGBA.size(), "ImportedNormalMap"))
    {
        return nullptr;
    }
    const Texture2D* result = texture.get();
    m_textures.emplace(id, std::move(texture));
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
    desc.NormalTexture = ResolveNormalTexture(source->NormalTexture);

    PBRMaterialParams params;
    params.BaseColor = source->BaseColor;
    params.Metallic = source->Metallic;
    params.Roughness = source->Roughness;
    params.EmissiveColor = { source->Emissive.X, source->Emissive.Y, source->Emissive.Z, 1.0f };
    params.EmissiveIntensity = source->Emissive.LengthSquared() > 1e-6f ? 1.0f : 0.0f;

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

bool SceneRenderer::BuildFrame(Scene::World& world, SceneFrameData& out)
{
    if (!m_initialized) return false;
    out = SceneFrameData{};
    world.UpdateTransforms();

    int32_t directionalLightIndex = -1;
    world.ForEachComponent<Scene::LightComponent>(
        [&](Scene::EntityId id, const Scene::LightComponent& light)
    {
        const auto* transform = world.GetComponent<Scene::TransformComponent>(id);
        const Math::Matrix4x4 worldMatrix = transform ? transform->WorldMatrix
                                                      : Math::Matrix4x4::Identity();
        if (light.LightType == Scene::LightComponent::Type::Directional)
        {
            if (directionalLightIndex < 0)
            {
                directionalLightIndex = static_cast<int32_t>(out.LocalLights.size());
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
    (void)directionalLightIndex;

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
        out.Items.push_back(item);
    });
    return true;
}

} // namespace Aether::Renderer
