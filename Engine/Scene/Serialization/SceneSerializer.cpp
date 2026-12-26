#include "Scene/Serialization/SceneSerializer.h"

#include <array>
#include <fstream>
#include <sstream>
#include <unordered_map>
#include <vector>

#include "Resource/Material/MaterialResource.h"
#include "Scene/Component/CameraComponent.h"
#include "Scene/Component/LightComponent.h"
#include "Scene/Component/MeshRendererComponent.h"
#include "Scene/Component/TransformComponent.h"
#include "Scene/Serialization/Json.h"

namespace Aether::Scene::Serialization
{

namespace
{

using Json = JsonValue;

Json Vec3Json(const Math::Vector3& v)
{
    Json array = Json::Array();
    array.PushBack(Json(static_cast<double>(v.X)));
    array.PushBack(Json(static_cast<double>(v.Y)));
    array.PushBack(Json(static_cast<double>(v.Z)));
    return array;
}

Json Vec4Json(const Math::Vector4& v)
{
    Json array = Json::Array();
    array.PushBack(Json(static_cast<double>(v.X)));
    array.PushBack(Json(static_cast<double>(v.Y)));
    array.PushBack(Json(static_cast<double>(v.Z)));
    array.PushBack(Json(static_cast<double>(v.W)));
    return array;
}

Json MatrixJson(const Math::Matrix4x4& m)
{
    Json array = Json::Array();
    for (uint32_t i = 0; i < 16; ++i)
    {
        array.PushBack(Json(static_cast<double>(m[i])));
    }
    return array;
}

Math::Vector3 ReadVec3(const Json* node, const Math::Vector3& fallback)
{
    if (!node || !node->IsArray() || node->Size() < 3) return fallback;
    const auto& items = node->GetArray();
    return { items[0].AsFloat(), items[1].AsFloat(), items[2].AsFloat() };
}

Math::Vector4 ReadVec4(const Json* node, const Math::Vector4& fallback)
{
    if (!node || !node->IsArray() || node->Size() < 4) return fallback;
    const auto& items = node->GetArray();
    return { items[0].AsFloat(), items[1].AsFloat(),
             items[2].AsFloat(), items[3].AsFloat() };
}

Math::Matrix4x4 ReadMatrix(const Json* node)
{
    if (!node || !node->IsArray() || node->Size() < 16)
    {
        return Math::Matrix4x4::Identity();
    }
    std::array<float, 16> elements{};
    for (uint32_t i = 0; i < 16; ++i)
    {
        elements[i] = node->GetArray()[i].AsFloat();
    }
    return Math::Matrix4x4(elements);
}

std::string AssetPathOrId(const Resource::AssetManager* assets, Resource::AssetId id)
{
    if (!id.IsValid()) return {};
    if (assets)
    {
        if (const Resource::AssetRecord* record = assets->Find(id))
        {
            if (!record->SourcePath.empty()) return record->SourcePath;
        }
    }
    return id.ToString();
}

Resource::AssetId ReadAssetId(const JsonValue* node, Resource::AssetType type)
{
    if (!node || !node->IsString()) return Resource::AssetId::Invalid();
    return Resource::AssetId::FromPath(type, node->AsString());
}

Json MaterialToJson(const Resource::MaterialResource& material,
    const Resource::AssetManager* assets)
{
    Json object = Json::Object();
    object["name"] = Json(material.Name);
    object["baseColor"] = Vec4Json(material.BaseColor);
    object["metallic"] = Json(static_cast<double>(material.Metallic));
    object["roughness"] = Json(static_cast<double>(material.Roughness));
    object["emissive"] = Vec3Json(material.Emissive);
    object["doubleSided"] = Json(material.DoubleSided);
    object["baseColorTexture"] = Json(AssetPathOrId(assets, material.BaseColorTexture));
    object["normalTexture"] = Json(AssetPathOrId(assets, material.NormalTexture));
    object["metallicRoughnessTexture"] = Json(AssetPathOrId(assets, material.MetallicRoughnessTexture));
    return object;
}

Resource::MaterialResource ReadMaterial(const Json& object)
{
    Resource::MaterialResource material;
    material.Name = object.Find("name") ? object.Find("name")->AsString() : "";
    material.BaseColor = ReadVec4(object.Find("baseColor"), material.BaseColor);
    material.Metallic = object.Find("metallic") ? object.Find("metallic")->AsFloat() : material.Metallic;
    material.Roughness = object.Find("roughness") ? object.Find("roughness")->AsFloat() : material.Roughness;
    material.Emissive = ReadVec3(object.Find("emissive"), material.Emissive);
    material.DoubleSided = object.Find("doubleSided") ? object.Find("doubleSided")->AsBool() : false;
    material.BaseColorTexture = ReadAssetId(object.Find("baseColorTexture"), Resource::AssetType::Texture);
    material.NormalTexture = ReadAssetId(object.Find("normalTexture"), Resource::AssetType::Texture);
    material.MetallicRoughnessTexture = ReadAssetId(
        object.Find("metallicRoughnessTexture"), Resource::AssetType::Texture);
    return material;
}

} // namespace

bool SceneSerializer::SaveToString(const World& world, const Resource::AssetManager* assets,
    std::string_view sceneName, std::string& output, std::string& error)
{
    error.clear();
    Json root = Json::Object();
    root["version"] = Json(1.0);
    root["name"] = Json(std::string(sceneName));

    Json assetArray = Json::Array();
    if (assets)
    {
        for (const auto& record : assets->GetRecords())
        {
            if (record.SourcePath.empty()) continue;
            Json entry = Json::Object();
            entry["id"] = Json(record.Id.ToString());
            entry["type"] = Json(Resource::AssetTypeToString(record.Type));
            entry["path"] = Json(record.SourcePath);
            entry["origin"] = Json(Resource::AssetOriginToString(record.Origin));
            if (record.Data && record.DataType == std::type_index(typeid(Resource::MaterialResource)))
            {
                const auto* material = static_cast<const Resource::MaterialResource*>(record.Data.get());
                entry["material"] = MaterialToJson(*material, assets);
            }
            assetArray.PushBack(std::move(entry));
        }
    }
    root["assets"] = std::move(assetArray);

    const std::vector<Entity> entities = world.GetEntities();
    std::unordered_map<EntityId, int32_t> entityToIndex;
    entityToIndex.reserve(entities.size());
    for (std::size_t i = 0; i < entities.size(); ++i)
    {
        entityToIndex.emplace(entities[i].GetId(), static_cast<int32_t>(i));
    }

    Json entityArray = Json::Array();
    for (const Entity& entity : entities)
    {
        const EntityId id = entity.GetId();
        Json entry = Json::Object();
        entry["name"] = Json(entity.GetName());
        entry["slotIndex"] = Json(static_cast<double>(id.GetIndex()));
        entry["generation"] = Json(static_cast<double>(id.GetGeneration()));

        if (const auto* transform = world.GetComponent<TransformComponent>(id))
        {
            Json t = Json::Object();
            t["position"] = Vec3Json(transform->Position);
            t["rotation"] = Vec3Json(transform->Rotation);
            t["scale"] = Vec3Json(transform->Scale);
            const auto parentIt = entityToIndex.find(transform->Parent);
            t["parent"] = Json(static_cast<double>(
                parentIt == entityToIndex.end() ? -1 : parentIt->second));
            t["useCustomLocalMatrix"] = Json(transform->UseCustomLocalMatrix);
            if (transform->UseCustomLocalMatrix)
            {
                t["customMatrix"] = MatrixJson(transform->CustomLocalMatrix);
            }
            entry["transform"] = std::move(t);
        }
        if (const auto* camera = world.GetComponent<CameraComponent>(id))
        {
            Json c = Json::Object();
            c["type"] = Json(camera->Type == CameraComponent::Projection::Orthographic
                ? "Orthographic" : "Perspective");
            c["fovY"] = Json(static_cast<double>(camera->FieldOfViewY));
            c["near"] = Json(static_cast<double>(camera->NearPlane));
            c["far"] = Json(static_cast<double>(camera->FarPlane));
            c["aspect"] = Json(static_cast<double>(camera->AspectRatio));
            c["orthoWidth"] = Json(static_cast<double>(camera->OrthographicWidth));
            c["active"] = Json(camera->Active);
            entry["camera"] = std::move(c);
        }
        if (const auto* mesh = world.GetComponent<MeshRendererComponent>(id))
        {
            Json m = Json::Object();
            m["mesh"] = Json(AssetPathOrId(assets, mesh->MeshAsset));
            m["material"] = Json(AssetPathOrId(assets, mesh->MaterialAsset));
            m["visible"] = Json(mesh->Visible);
            m["castShadow"] = Json(mesh->CastShadow);
            m["receiveShadow"] = Json(mesh->ReceiveShadow);
            m["submeshIndex"] = Json(static_cast<double>(mesh->SubmeshIndex));
            entry["meshRenderer"] = std::move(m);
        }
        if (const auto* light = world.GetComponent<LightComponent>(id))
        {
            Json l = Json::Object();
            l["type"] = Json(light->LightType == LightComponent::Type::Directional
                ? "Directional" : (light->LightType == LightComponent::Type::Point ? "Point" : "Spot"));
            l["color"] = Vec3Json(light->Color);
            l["intensity"] = Json(static_cast<double>(light->Intensity));
            l["range"] = Json(static_cast<double>(light->Range));
            l["innerConeAngle"] = Json(static_cast<double>(light->InnerConeAngle));
            l["outerConeAngle"] = Json(static_cast<double>(light->OuterConeAngle));
            l["castShadow"] = Json(light->CastShadow);
            entry["light"] = std::move(l);
        }
        entityArray.PushBack(std::move(entry));
    }
    root["entities"] = std::move(entityArray);
    output = root.Dump(2);
    return true;
}

bool SceneSerializer::LoadFromString(World& world, Resource::AssetManager* assets,
    std::string_view text, std::string& error)
{
    error.clear();
    Json root;
    if (!Json::Parse(text, root, error))
    {
        return false;
    }
    if (!root.IsObject())
    {
        error = "Scene root must be a JSON object";
        return false;
    }
    const Json* version = root.Find("version");
    if (!version || version->AsInt(-1) != 1)
    {
        error = "Unsupported scene file version";
        return false;
    }

    world.Clear();
    if (assets)
    {
        const Json* assetArray = root.Find("assets");
        if (assetArray && assetArray->IsArray())
        {
            for (const Json& item : assetArray->GetArray())
            {
                const Json* path = item.Find("path");
                const Json* type = item.Find("type");
                if (!path || !type) continue;
                const Resource::AssetType assetType = Resource::AssetTypeFromString(type->AsString());
                const Resource::AssetId id = Resource::AssetId::FromPath(assetType, path->AsString());
                if (!id.IsValid()) continue;
                if (const Json* materialNode = item.Find("material"))
                {
                    auto material = std::make_shared<Resource::MaterialResource>(
                        ReadMaterial(*materialNode));
                    assets->Register(id, path->AsString(), Resource::AssetOrigin::Runtime,
                        std::static_pointer_cast<void>(material),
                        std::type_index(typeid(Resource::MaterialResource)));
                }
                else
                {
                    assets->Register(id, path->AsString(), Resource::AssetOrigin::Source,
                        nullptr, std::type_index(typeid(void)));
                }
            }
        }
    }

    const Json* entityArray = root.Find("entities");
    if (!entityArray || !entityArray->IsArray())
    {
        error = "Scene file has no entities array";
        return false;
    }
    world.Reserve(entityArray->Size());
    std::vector<EntityId> idByIndex;
    idByIndex.reserve(entityArray->Size());

    struct PendingParent { EntityId Child; int32_t ParentIndex; };
    std::vector<PendingParent> pendingParents;

    for (const Json& item : entityArray->GetArray())
    {
        Entity entity = world.CreateEntity(item.Find("name") ? item.Find("name")->AsString() : "");
        idByIndex.push_back(entity.GetId());
        const EntityId id = entity.GetId();

        if (const Json* node = item.Find("transform"))
        {
            auto& transform = world.AddComponent<TransformComponent>(id);
            transform.Position = ReadVec3(node->Find("position"), transform.Position);
            transform.Rotation = ReadVec3(node->Find("rotation"), transform.Rotation);
            transform.Scale = ReadVec3(node->Find("scale"), transform.Scale);
            transform.UseCustomLocalMatrix = node->Find("useCustomLocalMatrix")
                ? node->Find("useCustomLocalMatrix")->AsBool() : false;
            if (transform.UseCustomLocalMatrix)
            {
                transform.CustomLocalMatrix = ReadMatrix(node->Find("customMatrix"));
            }
            const int32_t parentIndex = node->Find("parent") ? node->Find("parent")->AsInt(-1) : -1;
            if (parentIndex >= 0)
            {
                pendingParents.push_back({ id, parentIndex });
            }
            transform.RefreshLocal();
        }
        if (const Json* node = item.Find("camera"))
        {
            auto& camera = world.AddComponent<CameraComponent>(id);
            const std::string type = node->Find("type") ? node->Find("type")->AsString() : "Perspective";
            camera.Type = type == "Orthographic"
                ? CameraComponent::Projection::Orthographic : CameraComponent::Projection::Perspective;
            camera.FieldOfViewY = node->Find("fovY") ? node->Find("fovY")->AsFloat() : camera.FieldOfViewY;
            camera.NearPlane = node->Find("near") ? node->Find("near")->AsFloat() : camera.NearPlane;
            camera.FarPlane = node->Find("far") ? node->Find("far")->AsFloat() : camera.FarPlane;
            camera.AspectRatio = node->Find("aspect") ? node->Find("aspect")->AsFloat() : camera.AspectRatio;
            camera.OrthographicWidth = node->Find("orthoWidth")
                ? node->Find("orthoWidth")->AsFloat() : camera.OrthographicWidth;
            camera.Active = node->Find("active") ? node->Find("active")->AsBool() : camera.Active;
        }
        if (const Json* node = item.Find("meshRenderer"))
        {
            auto& mesh = world.AddComponent<MeshRendererComponent>(id);
            mesh.MeshAsset = ReadAssetId(node->Find("mesh"), Resource::AssetType::Mesh);
            mesh.MaterialAsset = ReadAssetId(node->Find("material"), Resource::AssetType::Material);
            mesh.Visible = node->Find("visible") ? node->Find("visible")->AsBool() : mesh.Visible;
            mesh.CastShadow = node->Find("castShadow") ? node->Find("castShadow")->AsBool() : mesh.CastShadow;
            mesh.ReceiveShadow = node->Find("receiveShadow")
                ? node->Find("receiveShadow")->AsBool() : mesh.ReceiveShadow;
            mesh.SubmeshIndex = node->Find("submeshIndex") ? node->Find("submeshIndex")->AsInt(-1) : -1;
        }
        if (const Json* node = item.Find("light"))
        {
            auto& light = world.AddComponent<LightComponent>(id);
            const std::string type = node->Find("type") ? node->Find("type")->AsString() : "Directional";
            light.LightType = type == "Point" ? LightComponent::Type::Point
                : (type == "Spot" ? LightComponent::Type::Spot : LightComponent::Type::Directional);
            light.Color = ReadVec3(node->Find("color"), light.Color);
            light.Intensity = node->Find("intensity") ? node->Find("intensity")->AsFloat() : light.Intensity;
            light.Range = node->Find("range") ? node->Find("range")->AsFloat() : light.Range;
            light.InnerConeAngle = node->Find("innerConeAngle")
                ? node->Find("innerConeAngle")->AsFloat() : light.InnerConeAngle;
            light.OuterConeAngle = node->Find("outerConeAngle")
                ? node->Find("outerConeAngle")->AsFloat() : light.OuterConeAngle;
            light.CastShadow = node->Find("castShadow") ? node->Find("castShadow")->AsBool() : light.CastShadow;
        }
    }

    for (const PendingParent& link : pendingParents)
    {
        if (link.ParentIndex >= 0 && link.ParentIndex < static_cast<int32_t>(idByIndex.size()))
        {
            world.SetParent(link.Child, idByIndex[link.ParentIndex]);
        }
    }
    world.UpdateTransforms();
    return true;
}

bool SceneSerializer::SaveToFile(const World& world, const Resource::AssetManager* assets,
    std::string_view sceneName, const std::filesystem::path& filePath, std::string& error)
{
    std::string output;
    if (!SaveToString(world, assets, sceneName, output, error))
    {
        return false;
    }
    std::ofstream file(filePath, std::ios::binary | std::ios::trunc);
    if (!file)
    {
        error = "Failed to open scene file for writing: " + filePath.string();
        return false;
    }
    file.write(output.data(), static_cast<std::streamsize>(output.size()));
    if (!file)
    {
        error = "Failed to write scene file: " + filePath.string();
        return false;
    }
    return true;
}

bool SceneSerializer::LoadFromFile(World& world, Resource::AssetManager* assets,
    const std::filesystem::path& filePath, std::string& error)
{
    std::ifstream file(filePath, std::ios::binary);
    if (!file)
    {
        error = "Failed to open scene file: " + filePath.string();
        return false;
    }
    std::ostringstream buffer;
    buffer << file.rdbuf();
    return LoadFromString(world, assets, buffer.str(), error);
}

} // namespace Aether::Scene::Serialization
