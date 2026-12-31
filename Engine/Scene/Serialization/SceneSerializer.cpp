#include "Scene/Serialization/SceneSerializer.h"

#include <algorithm>
#include <array>
#include <fstream>
#include <sstream>
#include <unordered_map>
#include <vector>

#include "Resource/Material/MaterialResource.h"
#include "Scene/Component/AnimationComponent.h"
#include "Scene/Component/AudioListenerComponent.h"
#include "Scene/Component/AudioSourceComponent.h"
#include "Scene/Component/CameraComponent.h"
#include "Scene/Component/CharacterComponent.h"
#include "Scene/Component/CharacterStatsComponent.h"
#include "Scene/Component/GameTimeComponent.h"
#include "Scene/Component/InteractionComponent.h"
#include "Scene/Component/InventoryComponent.h"
#include "Scene/Component/LightComponent.h"
#include "Scene/Component/MeshRendererComponent.h"
#include "Scene/Component/NpcComponent.h"
#include "Scene/Component/PhysicsComponent.h"
#include "Scene/Component/TerrainComponent.h"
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

std::string Base64Encode(const std::vector<uint8_t>& bytes)
{
    static constexpr char kAlphabet[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve(((bytes.size() + 2) / 3) * 4);
    for (std::size_t i = 0; i < bytes.size(); i += 3)
    {
        const uint32_t b0 = bytes[i];
        const uint32_t b1 = i + 1 < bytes.size() ? bytes[i + 1] : 0;
        const uint32_t b2 = i + 2 < bytes.size() ? bytes[i + 2] : 0;
        const uint32_t triple = (b0 << 16) | (b1 << 8) | b2;
        out.push_back(kAlphabet[(triple >> 18) & 0x3F]);
        out.push_back(kAlphabet[(triple >> 12) & 0x3F]);
        out.push_back(i + 1 < bytes.size() ? kAlphabet[(triple >> 6) & 0x3F] : '=');
        out.push_back(i + 2 < bytes.size() ? kAlphabet[triple & 0x3F] : '=');
    }
    return out;
}

bool Base64Decode(const std::string& text, std::vector<uint8_t>& out)
{
    static const std::array<int8_t, 256> kDecode = []()
    {
        std::array<int8_t, 256> table{};
        table.fill(-1);
        for (int i = 0; i < 26; ++i)
        {
            table[static_cast<uint8_t>('A' + i)] = static_cast<int8_t>(i);
            table[static_cast<uint8_t>('a' + i)] = static_cast<int8_t>(26 + i);
        }
        for (int i = 0; i < 10; ++i)
        {
            table[static_cast<uint8_t>('0' + i)] = static_cast<int8_t>(52 + i);
        }
        table[static_cast<uint8_t>('+')] = 62;
        table[static_cast<uint8_t>('/')] = 63;
        return table;
    }();
    if (text.size() % 4 != 0) return false;
    out.clear();
    out.reserve((text.size() / 4) * 3);
    for (std::size_t i = 0; i < text.size(); i += 4)
    {
        const int8_t c0 = kDecode[static_cast<uint8_t>(text[i])];
        const int8_t c1 = kDecode[static_cast<uint8_t>(text[i + 1])];
        const bool pad2 = text[i + 2] == '=';
        const bool pad3 = text[i + 3] == '=';
        if (c0 < 0 || c1 < 0 || pad2 && !pad3) return false;
        const int8_t c2 = pad2 ? 0 : kDecode[static_cast<uint8_t>(text[i + 2])];
        const int8_t c3 = pad3 ? 0 : kDecode[static_cast<uint8_t>(text[i + 3])];
        if (c2 < 0 || c3 < 0) return false;
        const uint32_t triple = (static_cast<uint32_t>(c0) << 18) |
            (static_cast<uint32_t>(c1) << 12) |
            (static_cast<uint32_t>(c2) << 6) | static_cast<uint32_t>(c3);
        out.push_back(static_cast<uint8_t>((triple >> 16) & 0xFF));
        if (!pad2) out.push_back(static_cast<uint8_t>((triple >> 8) & 0xFF));
        if (!pad3) out.push_back(static_cast<uint8_t>(triple & 0xFF));
    }
    return true;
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
    object["emissiveIntensity"] = Json(static_cast<double>(material.EmissiveIntensity));
    object["occlusionStrength"] = Json(static_cast<double>(material.OcclusionStrength));
    object["normalScale"] = Json(static_cast<double>(material.NormalScale));
    object["doubleSided"] = Json(material.DoubleSided);
    object["alphaMode"] = Json(static_cast<double>(material.AlphaMode));
    object["alphaCutoff"] = Json(static_cast<double>(material.AlphaCutoff));
    object["uvTransform"] = Vec4Json(material.UVTransform);
    object["uvRotation"] = Json(static_cast<double>(material.UVRotation));
    object["hasUVTransform"] = Json(material.HasUVTransform);
    object["combinedORM"] = Json(material.CombinedORM);
    object["baseColorTexture"] = Json(AssetPathOrId(assets, material.BaseColorTexture));
    object["normalTexture"] = Json(AssetPathOrId(assets, material.NormalTexture));
    object["metallicRoughnessTexture"] = Json(AssetPathOrId(assets, material.MetallicRoughnessTexture));
    object["occlusionTexture"] = Json(AssetPathOrId(assets, material.OcclusionTexture));
    object["emissiveTexture"] = Json(AssetPathOrId(assets, material.EmissiveTexture));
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
    material.EmissiveIntensity = object.Find("emissiveIntensity")
        ? object.Find("emissiveIntensity")->AsFloat() : material.EmissiveIntensity;
    material.OcclusionStrength = object.Find("occlusionStrength")
        ? object.Find("occlusionStrength")->AsFloat() : material.OcclusionStrength;
    material.NormalScale = object.Find("normalScale")
        ? object.Find("normalScale")->AsFloat() : material.NormalScale;
    material.DoubleSided = object.Find("doubleSided") ? object.Find("doubleSided")->AsBool() : false;
    if (const Json* alphaMode = object.Find("alphaMode"))
    {
        material.AlphaMode = static_cast<Resource::MaterialAlphaMode>(alphaMode->AsInt());
    }
    material.AlphaCutoff = object.Find("alphaCutoff")
        ? object.Find("alphaCutoff")->AsFloat() : material.AlphaCutoff;
    material.UVTransform = ReadVec4(object.Find("uvTransform"), material.UVTransform);
    material.UVRotation = object.Find("uvRotation")
        ? object.Find("uvRotation")->AsFloat() : material.UVRotation;
    material.HasUVTransform = object.Find("hasUVTransform")
        ? object.Find("hasUVTransform")->AsBool() : material.HasUVTransform;
    material.CombinedORM = object.Find("combinedORM")
        ? object.Find("combinedORM")->AsBool() : material.CombinedORM;
    material.BaseColorTexture = ReadAssetId(object.Find("baseColorTexture"), Resource::AssetType::Texture);
    material.NormalTexture = ReadAssetId(object.Find("normalTexture"), Resource::AssetType::Texture);
    material.MetallicRoughnessTexture = ReadAssetId(
        object.Find("metallicRoughnessTexture"), Resource::AssetType::Texture);
    material.OcclusionTexture = ReadAssetId(
        object.Find("occlusionTexture"), Resource::AssetType::Texture);
    material.EmissiveTexture = ReadAssetId(
        object.Find("emissiveTexture"), Resource::AssetType::Texture);
    return material;
}

// SceneSerializer loads material assets into AssetManager, but ResolveTexture()
// requires a Texture AssetRecord to exist before it can decode either an
// embedded:// glTF image or a relative Content texture. Register the material's
// texture paths as sources so serialized scenes render with real textures.
void RegisterMaterialTextures(Resource::AssetManager* assets, const Json& materialNode)
{
    if (!assets) return;
    static constexpr const char* kTextureKeys[] = {
        "baseColorTexture", "normalTexture", "metallicRoughnessTexture",
        "occlusionTexture", "emissiveTexture"
    };
    for (const char* key : kTextureKeys)
    {
        if (const Json* texture = materialNode.Find(key))
        {
            const std::string path = texture->AsString();
            if (!path.empty())
            {
                assets->RegisterSource(Resource::AssetType::Texture, path);
            }
        }
    }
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
        if (const auto* physics = world.GetComponent<PhysicsComponent>(id))
        {
            Json p = Json::Object();
            p["shape"] = Json(physics->Shape == PhysicsComponent::ShapeType::Sphere ? "Sphere"
                : (physics->Shape == PhysicsComponent::ShapeType::Capsule ? "Capsule"
                : (physics->Shape == PhysicsComponent::ShapeType::Mesh ? "Mesh" : "Box")));
            p["motion"] = Json(physics->Motion == PhysicsComponent::MotionType::Dynamic ? "Dynamic"
                : (physics->Motion == PhysicsComponent::MotionType::Kinematic ? "Kinematic" : "Static"));
            p["halfExtents"] = Vec3Json(physics->HalfExtents);
            p["radius"] = Json(static_cast<double>(physics->Radius));
            p["halfHeight"] = Json(static_cast<double>(physics->HalfHeight));
            p["mass"] = Json(static_cast<double>(physics->Mass));
            p["friction"] = Json(static_cast<double>(physics->Friction));
            p["restitution"] = Json(static_cast<double>(physics->Restitution));
            p["isSensor"] = Json(physics->IsSensor);
            p["enabled"] = Json(physics->Enabled);
            p["layer"] = Json(static_cast<double>(physics->Layer));
            entry["physics"] = std::move(p);
        }
        if (const auto* character = world.GetComponent<CharacterComponent>(id))
        {
            Json c = Json::Object();
            c["radius"] = Json(static_cast<double>(character->Radius));
            c["halfHeight"] = Json(static_cast<double>(character->HalfHeight));
            c["maxSlopeDegrees"] = Json(static_cast<double>(character->MaxSlopeDegrees));
            c["maxStepHeight"] = Json(static_cast<double>(character->MaxStepHeight));
            c["walkSpeed"] = Json(static_cast<double>(character->WalkSpeed));
            c["runSpeed"] = Json(static_cast<double>(character->RunSpeed));
            c["jumpSpeed"] = Json(static_cast<double>(character->JumpSpeed));
            c["swimSpeed"] = Json(static_cast<double>(character->SwimSpeed));
            c["gravity"] = Json(static_cast<double>(character->Gravity));
            c["eyeHeight"] = Json(static_cast<double>(character->EyeHeight));
            c["cameraDistance"] = Json(static_cast<double>(character->CameraDistance));
            c["cameraHeight"] = Json(static_cast<double>(character->CameraHeight));
            c["cameraCollisionPadding"] =
                Json(static_cast<double>(character->CameraCollisionPadding));
            c["waterLevel"] = Json(static_cast<double>(character->WaterLevel));
            c["mode"] = Json(character->Mode == CharacterComponent::ControlMode::Character
                ? "Character" : "FreeFly");
            c["state"] = Json(static_cast<double>(
                static_cast<uint32_t>(character->State)));
            c["enabled"] = Json(character->Enabled);
            entry["character"] = std::move(c);
        }
        // Demo001 optional Gameplay nodes: absent on all existing scenes.
        if (const auto* inventory = world.GetComponent<InventoryComponent>(id))
        {
            Json inv = Json::Object();
            inv["maxCarryWeight"] = Json(static_cast<double>(inventory->MaxCarryWeight));
            inv["enabled"] = Json(inventory->Enabled);
            Json slots = Json::Array();
            for (const auto& slot : inventory->Slots)
            {
                Json s = Json::Object();
                s["id"] = Json(slot.Id);
                s["name"] = Json(slot.Name);
                s["description"] = Json(slot.Description);
                s["category"] = Json(slot.Category);
                s["iconPath"] = Json(slot.IconPath);
                s["count"] = Json(static_cast<double>(slot.Count));
                s["weight"] = Json(static_cast<double>(slot.Weight));
                slots.PushBack(std::move(s));
            }
            inv["slots"] = std::move(slots);
            entry["inventory"] = std::move(inv);
        }
        if (const auto* stats = world.GetComponent<CharacterStatsComponent>(id))
        {
            Json s = Json::Object();
            s["health"] = Json(static_cast<double>(stats->Health));
            s["maxHealth"] = Json(static_cast<double>(stats->MaxHealth));
            s["stamina"] = Json(static_cast<double>(stats->Stamina));
            s["maxStamina"] = Json(static_cast<double>(stats->MaxStamina));
            s["hunger"] = Json(static_cast<double>(stats->Hunger));
            s["maxHunger"] = Json(static_cast<double>(stats->MaxHunger));
            s["thirst"] = Json(static_cast<double>(stats->Thirst));
            s["maxThirst"] = Json(static_cast<double>(stats->MaxThirst));
            s["movementSpeed"] = Json(static_cast<double>(stats->MovementSpeed));
            s["carryWeight"] = Json(static_cast<double>(stats->CarryWeight));
            s["enabled"] = Json(stats->Enabled);
            entry["stats"] = std::move(s);
        }
        if (const auto* interaction = world.GetComponent<InteractionComponent>(id))
        {
            Json i = Json::Object();
            const char* kind = "None";
            switch (interaction->Kind)
            {
            case InteractionKind::PickupItem:        kind = "PickupItem"; break;
            case InteractionKind::ToggleDoor:        kind = "ToggleDoor"; break;
            case InteractionKind::InspectDiningTable: kind = "InspectDiningTable"; break;
            case InteractionKind::Harvest:            kind = "Harvest"; break;
            case InteractionKind::DrinkWater:         kind = "DrinkWater"; break;
            case InteractionKind::Custom:            kind = "Custom"; break;
            default: break;
            }
            i["kind"] = Json(kind);
            i["maxDistance"] = Json(static_cast<double>(interaction->MaxDistance));
            i["prompt"] = Json(interaction->Prompt);
            i["payload"] = Json(interaction->Payload);
            i["enabled"] = Json(interaction->Enabled);
            i["consumed"] = Json(interaction->Consumed);
            i["doorOpen"] = Json(interaction->DoorOpen);
            i["cooldownSeconds"] = Json(static_cast<double>(interaction->CooldownSeconds));
            i["cooldownDuration"] = Json(static_cast<double>(interaction->CooldownDuration));
            entry["interaction"] = std::move(i);
        }
        if (const auto* time = world.GetComponent<GameTimeComponent>(id))
        {
            Json t = Json::Object();
            t["year"] = Json(static_cast<double>(time->Year));
            t["month"] = Json(static_cast<double>(time->Month));
            t["day"] = Json(static_cast<double>(time->Day));
            t["hour"] = Json(static_cast<double>(time->Hour));
            t["minute"] = Json(static_cast<double>(time->Minute));
            t["second"] = Json(static_cast<double>(time->Second));
            t["gameSeconds"] = Json(time->GameSeconds);
            t["timeScale"] = Json(static_cast<double>(time->TimeScale));
            t["paused"] = Json(time->Paused);
            t["initializedFromSave"] = Json(time->InitializedFromSave);
            entry["gameTime"] = std::move(t);
        }
        if (const auto* npc = world.GetComponent<NpcComponent>(id))
        {
            Json n = Json::Object();
            n["behaviorTree"] = Json(npc->BehaviorTree);
            n["groupId"] = Json(static_cast<double>(npc->GroupId));
            n["followTargetId"] = Json(static_cast<double>(npc->FollowTargetId));
            n["role"] = Json(static_cast<double>(static_cast<uint32_t>(npc->NpcRole)));
            n["task"] = Json(static_cast<double>(static_cast<uint32_t>(npc->CurrentTask)));
            n["motion"] = Json(static_cast<double>(static_cast<uint32_t>(npc->Motion)));
            n["walkSpeed"] = Json(static_cast<double>(npc->WalkSpeed));
            n["runSpeed"] = Json(static_cast<double>(npc->RunSpeed));
            n["sightRange"] = Json(static_cast<double>(npc->SightRange));
            n["sightFovDegrees"] = Json(static_cast<double>(npc->SightFovDegrees));
            n["hearingRange"] = Json(static_cast<double>(npc->HearingRange));
            n["attackRange"] = Json(static_cast<double>(npc->AttackRange));
            n["attackDamage"] = Json(static_cast<double>(npc->AttackDamage));
            n["health"] = Json(static_cast<double>(npc->Health));
            n["maxHealth"] = Json(static_cast<double>(npc->MaxHealth));
            n["repathInterval"] = Json(static_cast<double>(npc->RepathInterval));
            n["arriveRadius"] = Json(static_cast<double>(npc->ArriveRadius));
            n["gold"] = Json(static_cast<double>(npc->Gold));
            n["inventoryCapacity"] = Json(static_cast<double>(npc->InventoryCapacity));
            n["goalItemCount"] = Json(static_cast<double>(npc->GoalItemCount));
            n["active"] = Json(npc->Active);
            n["sleeping"] = Json(npc->Sleeping);
            n["homePosition"] = Vec3Json(npc->HomePosition);
            n["goalPosition"] = Vec3Json(npc->GoalPosition);
            entry["npc"] = std::move(n);
        }
        if (const auto* terrain = world.GetComponent<TerrainComponent>(id))
        {
            std::vector<uint8_t> blob;
            if (terrain->Serialize(blob))
            {
                Json t = Json::Object();
                t["blob"] = Json(Base64Encode(blob));
                entry["terrain"] = std::move(t);
            }
        }
        if (const auto* listener = world.GetComponent<AudioListenerComponent>(id))
        {
            Json a = Json::Object();
            a["active"] = Json(listener->Active);
            entry["audioListener"] = std::move(a);
        }
        if (const auto* audio = world.GetComponent<AudioSourceComponent>(id))
        {
            Json a = Json::Object();
            a["audioPath"] = Json(audio->AudioPath);
            a["volume"] = Json(static_cast<double>(audio->Volume));
            a["minDistance"] = Json(static_cast<double>(audio->MinDistance));
            a["maxDistance"] = Json(static_cast<double>(audio->MaxDistance));
            a["rolloff"] = Json(static_cast<double>(audio->Rolloff));
            a["loop"] = Json(audio->Loop);
            a["autoPlay"] = Json(audio->AutoPlay);
            a["spatialization"] = Json(audio->Spatialization);
            a["attenuationModel"] = Json(static_cast<double>(audio->AttenuationModel));
            a["localOffset"] = Vec3Json(audio->LocalOffset);
            a["direction"] = Vec3Json(audio->Direction);
            a["innerConeAngle"] = Json(static_cast<double>(audio->InnerConeAngle));
            a["outerConeAngle"] = Json(static_cast<double>(audio->OuterConeAngle));
            a["enabled"] = Json(audio->Enabled);
            entry["audioSource"] = std::move(a);
        }
        if (const auto* animation = world.GetComponent<AnimationComponent>(id))
        {
            Json a = Json::Object();
            a["skeletonPath"] = Json(animation->SkeletonPath);
            Json clips = Json::Array();
            for (const auto& clip : animation->ClipPaths)
            {
                clips.PushBack(Json(clip));
            }
            a["clips"] = std::move(clips);
            a["initialClip"] = Json(static_cast<double>(animation->InitialClip));
            a["speed"] = Json(static_cast<double>(animation->Speed));
            a["loop"] = Json(animation->Loop);
            a["autoPlay"] = Json(animation->AutoPlay);
            a["enabled"] = Json(animation->Enabled);
            entry["animation"] = std::move(a);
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
                    RegisterMaterialTextures(assets, *materialNode);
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
        if (const Json* node = item.Find("physics"))
        {
            auto& physics = world.AddComponent<PhysicsComponent>(id);
            const std::string shape = node->Find("shape") ? node->Find("shape")->AsString() : "Box";
            physics.Shape = shape == "Sphere" ? PhysicsComponent::ShapeType::Sphere
                : (shape == "Capsule" ? PhysicsComponent::ShapeType::Capsule
                : (shape == "Mesh" ? PhysicsComponent::ShapeType::Mesh
                : PhysicsComponent::ShapeType::Box));
            const std::string motion = node->Find("motion") ? node->Find("motion")->AsString() : "Static";
            physics.Motion = motion == "Dynamic" ? PhysicsComponent::MotionType::Dynamic
                : (motion == "Kinematic" ? PhysicsComponent::MotionType::Kinematic
                : PhysicsComponent::MotionType::Static);
            physics.HalfExtents = ReadVec3(node->Find("halfExtents"), physics.HalfExtents);
            physics.Radius = node->Find("radius") ? node->Find("radius")->AsFloat() : physics.Radius;
            physics.HalfHeight = node->Find("halfHeight") ? node->Find("halfHeight")->AsFloat() : physics.HalfHeight;
            physics.Mass = node->Find("mass") ? node->Find("mass")->AsFloat() : physics.Mass;
            physics.Friction = node->Find("friction") ? node->Find("friction")->AsFloat() : physics.Friction;
            physics.Restitution = node->Find("restitution") ? node->Find("restitution")->AsFloat() : physics.Restitution;
            physics.IsSensor = node->Find("isSensor") ? node->Find("isSensor")->AsBool() : physics.IsSensor;
            physics.Enabled = node->Find("enabled") ? node->Find("enabled")->AsBool() : physics.Enabled;
            physics.Layer = node->Find("layer") ? static_cast<uint32_t>(node->Find("layer")->AsInt(0)) : physics.Layer;
        }
        if (const Json* node = item.Find("character"))
        {
            auto& character = world.AddComponent<CharacterComponent>(id);
            character.Radius = node->Find("radius") ? node->Find("radius")->AsFloat() : character.Radius;
            character.HalfHeight = node->Find("halfHeight") ? node->Find("halfHeight")->AsFloat() : character.HalfHeight;
            character.MaxSlopeDegrees = node->Find("maxSlopeDegrees")
                ? node->Find("maxSlopeDegrees")->AsFloat() : character.MaxSlopeDegrees;
            character.MaxStepHeight = node->Find("maxStepHeight")
                ? node->Find("maxStepHeight")->AsFloat() : character.MaxStepHeight;
            character.WalkSpeed = node->Find("walkSpeed") ? node->Find("walkSpeed")->AsFloat() : character.WalkSpeed;
            character.RunSpeed = node->Find("runSpeed") ? node->Find("runSpeed")->AsFloat() : character.RunSpeed;
            character.JumpSpeed = node->Find("jumpSpeed") ? node->Find("jumpSpeed")->AsFloat() : character.JumpSpeed;
            character.SwimSpeed = node->Find("swimSpeed") ? node->Find("swimSpeed")->AsFloat() : character.SwimSpeed;
            character.Gravity = node->Find("gravity") ? node->Find("gravity")->AsFloat() : character.Gravity;
            character.EyeHeight = node->Find("eyeHeight") ? node->Find("eyeHeight")->AsFloat() : character.EyeHeight;
            character.CameraDistance = node->Find("cameraDistance")
                ? node->Find("cameraDistance")->AsFloat() : character.CameraDistance;
            character.CameraHeight = node->Find("cameraHeight")
                ? node->Find("cameraHeight")->AsFloat() : character.CameraHeight;
            character.CameraCollisionPadding = node->Find("cameraCollisionPadding")
                ? node->Find("cameraCollisionPadding")->AsFloat() : character.CameraCollisionPadding;
            character.WaterLevel = node->Find("waterLevel")
                ? node->Find("waterLevel")->AsFloat() : character.WaterLevel;
            const std::string mode = node->Find("mode") ? node->Find("mode")->AsString() : "FreeFly";
            character.Mode = mode == "Character"
                ? CharacterComponent::ControlMode::Character
                : CharacterComponent::ControlMode::FreeFly;
            if (const Json* state = node->Find("state"))
            {
                const int32_t value = state->AsInt(0);
                if (value >= 0 && value <= 5)
                {
                    character.State = static_cast<CharacterComponent::MovementState>(value);
                }
            }
            character.Enabled = node->Find("enabled") ? node->Find("enabled")->AsBool() : character.Enabled;
        }
        // Demo001 optional Gameplay nodes.
        if (const Json* node = item.Find("inventory"))
        {
            auto& inventory = world.AddComponent<InventoryComponent>(id);
            inventory.MaxCarryWeight = node->Find("maxCarryWeight")
                ? node->Find("maxCarryWeight")->AsFloat() : inventory.MaxCarryWeight;
            inventory.Enabled = node->Find("enabled")
                ? node->Find("enabled")->AsBool() : inventory.Enabled;
            const Json* slots = node->Find("slots");
            if (slots && slots->IsArray())
            {
                const auto& array = slots->GetArray();
                for (std::size_t i = 0; i < array.size() && i < inventory.Slots.size(); ++i)
                {
                    const Json& s = array[i];
                    auto& slot = inventory.Slots[i];
                    slot.Id = s.Find("id") ? s.Find("id")->AsString() : "";
                    slot.Name = s.Find("name") ? s.Find("name")->AsString() : "";
                    slot.Description = s.Find("description") ? s.Find("description")->AsString() : "";
                    slot.Category = s.Find("category") ? s.Find("category")->AsString() : "";
                    slot.IconPath = s.Find("iconPath") ? s.Find("iconPath")->AsString() : "";
                    slot.Count = s.Find("count")
                        ? static_cast<uint32_t>(s.Find("count")->AsInt(0)) : 0;
                    slot.Weight = s.Find("weight") ? s.Find("weight")->AsFloat() : 0.0f;
                }
            }
        }
        if (const Json* node = item.Find("stats"))
        {
            auto& stats = world.AddComponent<CharacterStatsComponent>(id);
            stats.Health = node->Find("health") ? node->Find("health")->AsFloat() : stats.Health;
            stats.MaxHealth = node->Find("maxHealth") ? node->Find("maxHealth")->AsFloat() : stats.MaxHealth;
            stats.Stamina = node->Find("stamina") ? node->Find("stamina")->AsFloat() : stats.Stamina;
            stats.MaxStamina = node->Find("maxStamina") ? node->Find("maxStamina")->AsFloat() : stats.MaxStamina;
            stats.Hunger = node->Find("hunger") ? node->Find("hunger")->AsFloat() : stats.Hunger;
            stats.MaxHunger = node->Find("maxHunger") ? node->Find("maxHunger")->AsFloat() : stats.MaxHunger;
            stats.Thirst = node->Find("thirst") ? node->Find("thirst")->AsFloat() : stats.Thirst;
            stats.MaxThirst = node->Find("maxThirst") ? node->Find("maxThirst")->AsFloat() : stats.MaxThirst;
            stats.MovementSpeed = node->Find("movementSpeed")
                ? node->Find("movementSpeed")->AsFloat() : stats.MovementSpeed;
            stats.CarryWeight = node->Find("carryWeight")
                ? node->Find("carryWeight")->AsFloat() : stats.CarryWeight;
            stats.Enabled = node->Find("enabled") ? node->Find("enabled")->AsBool() : stats.Enabled;
        }
        if (const Json* node = item.Find("interaction"))
        {
            auto& interaction = world.AddComponent<InteractionComponent>(id);
            const std::string kind = node->Find("kind") ? node->Find("kind")->AsString() : "None";
            interaction.Kind = kind == "PickupItem" ? InteractionKind::PickupItem
                : (kind == "ToggleDoor" ? InteractionKind::ToggleDoor
                : (kind == "InspectDiningTable" ? InteractionKind::InspectDiningTable
                : (kind == "Harvest" ? InteractionKind::Harvest
                : (kind == "DrinkWater" ? InteractionKind::DrinkWater
                : (kind == "Custom" ? InteractionKind::Custom : InteractionKind::None)))));
            interaction.MaxDistance = node->Find("maxDistance")
                ? node->Find("maxDistance")->AsFloat() : interaction.MaxDistance;
            interaction.Prompt = node->Find("prompt") ? node->Find("prompt")->AsString() : "";
            interaction.Payload = node->Find("payload") ? node->Find("payload")->AsString() : "";
            interaction.Enabled = node->Find("enabled") ? node->Find("enabled")->AsBool() : interaction.Enabled;
            interaction.Consumed = node->Find("consumed") ? node->Find("consumed")->AsBool() : interaction.Consumed;
            interaction.DoorOpen = node->Find("doorOpen") ? node->Find("doorOpen")->AsBool() : interaction.DoorOpen;
            interaction.CooldownSeconds = node->Find("cooldownSeconds")
                ? node->Find("cooldownSeconds")->AsFloat() : interaction.CooldownSeconds;
            interaction.CooldownDuration = node->Find("cooldownDuration")
                ? node->Find("cooldownDuration")->AsFloat() : interaction.CooldownDuration;
        }
        if (const Json* node = item.Find("gameTime"))
        {
            auto& time = world.AddComponent<GameTimeComponent>(id);
            time.Year = node->Find("year") ? node->Find("year")->AsInt(time.Year) : time.Year;
            time.Month = node->Find("month") ? node->Find("month")->AsInt(time.Month) : time.Month;
            time.Day = node->Find("day") ? node->Find("day")->AsInt(time.Day) : time.Day;
            time.Hour = node->Find("hour") ? node->Find("hour")->AsInt(time.Hour) : time.Hour;
            time.Minute = node->Find("minute") ? node->Find("minute")->AsInt(time.Minute) : time.Minute;
            time.Second = node->Find("second") ? node->Find("second")->AsInt(time.Second) : time.Second;
            time.GameSeconds = node->Find("gameSeconds") ? node->Find("gameSeconds")->AsDouble() : time.GameSeconds;
            time.TimeScale = node->Find("timeScale") ? node->Find("timeScale")->AsFloat() : time.TimeScale;
            time.Paused = node->Find("paused") ? node->Find("paused")->AsBool() : time.Paused;
            time.InitializedFromSave = node->Find("initializedFromSave")
                ? node->Find("initializedFromSave")->AsBool() : time.InitializedFromSave;
        }
        if (const Json* node = item.Find("npc"))
        {
            auto& npc = world.AddComponent<NpcComponent>(id);
            const auto readFloat = [node](const char* key, float fallback)
            {
                return node->Find(key) ? node->Find(key)->AsFloat() : fallback;
            };
            const auto readInt = [node](const char* key, int32_t fallback)
            {
                return node->Find(key) ? node->Find(key)->AsInt(fallback) : fallback;
            };
            const auto readEnum = [node](const char* key, uint32_t fallback, uint32_t maxValue)
            {
                const uint32_t value = node->Find(key)
                    ? static_cast<uint32_t>(std::max(0, node->Find(key)->AsInt(0))) : fallback;
                return value <= maxValue ? value : fallback;
            };
            npc.BehaviorTree = node->Find("behaviorTree") ? node->Find("behaviorTree")->AsString() : "";
            npc.GroupId = static_cast<uint32_t>(std::max(0, readInt("groupId", 0)));
            npc.FollowTargetId = static_cast<uint32_t>(std::max(0, readInt("followTargetId", 0)));
            npc.NpcRole = static_cast<NpcComponent::Role>(readEnum("role", 0, 3));
            npc.CurrentTask = static_cast<NpcComponent::Task>(readEnum("task", 0, 5));
            npc.Motion = static_cast<NpcComponent::MotionState>(readEnum("motion", 0, 3));
            npc.WalkSpeed = readFloat("walkSpeed", npc.WalkSpeed);
            npc.RunSpeed = readFloat("runSpeed", npc.RunSpeed);
            npc.SightRange = readFloat("sightRange", npc.SightRange);
            npc.SightFovDegrees = readFloat("sightFovDegrees", npc.SightFovDegrees);
            npc.HearingRange = readFloat("hearingRange", npc.HearingRange);
            npc.AttackRange = readFloat("attackRange", npc.AttackRange);
            npc.AttackDamage = readFloat("attackDamage", npc.AttackDamage);
            npc.Health = readFloat("health", npc.Health);
            npc.MaxHealth = readFloat("maxHealth", npc.MaxHealth);
            npc.RepathInterval = readFloat("repathInterval", npc.RepathInterval);
            npc.ArriveRadius = readFloat("arriveRadius", npc.ArriveRadius);
            npc.Gold = readInt("gold", npc.Gold);
            npc.InventoryCapacity = readInt("inventoryCapacity", npc.InventoryCapacity);
            npc.GoalItemCount = readInt("goalItemCount", npc.GoalItemCount);
            npc.Active = node->Find("active") ? node->Find("active")->AsBool() : npc.Active;
            npc.Sleeping = node->Find("sleeping") ? node->Find("sleeping")->AsBool() : npc.Sleeping;
            npc.HomePosition = ReadVec3(node->Find("homePosition"), npc.HomePosition);
            npc.GoalPosition = ReadVec3(node->Find("goalPosition"), npc.GoalPosition);
        }
        if (const Json* node = item.Find("terrain"))
        {
            if (const Json* blobNode = node->Find("blob"); blobNode && blobNode->IsString())
            {
                std::vector<uint8_t> blob;
                if (Base64Decode(blobNode->AsString(), blob))
                {
                    TerrainComponent terrain;
                    if (terrain.Deserialize(blob.data(), blob.size()))
                    {
                        world.AddComponent<TerrainComponent>(id) = std::move(terrain);
                    }
                }
            }
        }
        if (const Json* node = item.Find("audioListener"))
        {
            auto& listener = world.AddComponent<AudioListenerComponent>(id);
            listener.Active = node->Find("active") ? node->Find("active")->AsBool() : listener.Active;
        }
        if (const Json* node = item.Find("audioSource"))
        {
            auto& audio = world.AddComponent<AudioSourceComponent>(id);
            audio.AudioPath = node->Find("audioPath") ? node->Find("audioPath")->AsString() : "";
            audio.Volume = node->Find("volume") ? node->Find("volume")->AsFloat() : audio.Volume;
            audio.MinDistance = node->Find("minDistance") ? node->Find("minDistance")->AsFloat() : audio.MinDistance;
            audio.MaxDistance = node->Find("maxDistance") ? node->Find("maxDistance")->AsFloat() : audio.MaxDistance;
            audio.Rolloff = node->Find("rolloff") ? node->Find("rolloff")->AsFloat() : audio.Rolloff;
            audio.Loop = node->Find("loop") ? node->Find("loop")->AsBool() : audio.Loop;
            audio.AutoPlay = node->Find("autoPlay") ? node->Find("autoPlay")->AsBool() : audio.AutoPlay;
            audio.Spatialization = node->Find("spatialization") ? node->Find("spatialization")->AsBool() : audio.Spatialization;
            audio.AttenuationModel = node->Find("attenuationModel")
                ? node->Find("attenuationModel")->AsInt(1) : audio.AttenuationModel;
            audio.LocalOffset = ReadVec3(node->Find("localOffset"), audio.LocalOffset);
            audio.Direction = ReadVec3(node->Find("direction"), audio.Direction);
            audio.InnerConeAngle = node->Find("innerConeAngle") ? node->Find("innerConeAngle")->AsFloat() : audio.InnerConeAngle;
            audio.OuterConeAngle = node->Find("outerConeAngle") ? node->Find("outerConeAngle")->AsFloat() : audio.OuterConeAngle;
            audio.Enabled = node->Find("enabled") ? node->Find("enabled")->AsBool() : audio.Enabled;
        }
        if (const Json* node = item.Find("animation"))
        {
            auto& animation = world.AddComponent<AnimationComponent>(id);
            animation.SkeletonPath = node->Find("skeletonPath") ? node->Find("skeletonPath")->AsString() : "";
            if (const Json* clips = node->Find("clips"))
            {
                if (clips->IsArray())
                {
                    for (const Json& clip : clips->GetArray())
                    {
                        if (clip.IsString()) animation.ClipPaths.push_back(clip.AsString());
                    }
                }
            }
            animation.InitialClip = node->Find("initialClip")
                ? static_cast<uint32_t>(node->Find("initialClip")->AsInt(0)) : animation.InitialClip;
            animation.Speed = node->Find("speed") ? node->Find("speed")->AsFloat() : animation.Speed;
            animation.Loop = node->Find("loop") ? node->Find("loop")->AsBool() : animation.Loop;
            animation.AutoPlay = node->Find("autoPlay") ? node->Find("autoPlay")->AsBool() : animation.AutoPlay;
            animation.Enabled = node->Find("enabled") ? node->Find("enabled")->AsBool() : animation.Enabled;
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
