#include "Gameplay/Save/SaveGameSystem.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <system_error>
#include <vector>

#include "Core/FileSystem/FileSystem.h"
#include "Core/Logging/Log.h"
#include "Core/Math/MathUtils.h"
#include "Scene/Component/InteractionComponent.h"
#include "Scene/Component/TransformComponent.h"
#include "Scene/Serialization/Json.h"
#include "Scene/World.h"

namespace Aether::Gameplay
{

namespace
{

using Json = Scene::Serialization::JsonValue;

constexpr float kCurrentVersion = 1.2f;
constexpr float kMinSupportedVersion = 1.0f;

Json TimeToJson(const Scene::GameTimeComponent& time)
{
    Json value = Json::Object();
    value["year"] = Json(static_cast<double>(time.Year));
    value["month"] = Json(static_cast<double>(time.Month));
    value["day"] = Json(static_cast<double>(time.Day));
    value["hour"] = Json(static_cast<double>(time.Hour));
    value["minute"] = Json(static_cast<double>(time.Minute));
    value["second"] = Json(static_cast<double>(time.Second));
    value["gameSeconds"] = Json(time.GameSeconds);
    value["timeScale"] = Json(static_cast<double>(time.TimeScale));
    value["paused"] = Json(time.Paused);
    value["initializedFromSave"] = Json(time.InitializedFromSave);
    return value;
}

bool TimeFromJson(const Json& value, Scene::GameTimeComponent& out)
{
    if (!value.IsObject())
    {
        return false;
    }
    const Json* year = value.Find("year");
    const Json* month = value.Find("month");
    const Json* day = value.Find("day");
    const Json* hour = value.Find("hour");
    const Json* minute = value.Find("minute");
    const Json* second = value.Find("second");
    if (!year || !month || !day || !hour || !minute || !second)
    {
        return false;
    }
    out.Year = year->AsInt(out.Year);
    out.Month = month->AsInt(out.Month);
    out.Day = day->AsInt(out.Day);
    out.Hour = hour->AsInt(out.Hour);
    out.Minute = minute->AsInt(out.Minute);
    out.Second = second->AsInt(out.Second);
    out.GameSeconds = value.Find("gameSeconds")
        ? value.Find("gameSeconds")->AsDouble(out.GameSeconds)
        : out.GameSeconds;
    out.TimeScale = value.Find("timeScale")
        ? value.Find("timeScale")->AsFloat(out.TimeScale)
        : out.TimeScale;
    out.Paused = value.Find("paused")
        ? value.Find("paused")->AsBool(out.Paused)
        : out.Paused;
    out.InitializedFromSave = true;
    return true;
}

Json StatsToJson(const Scene::CharacterStatsComponent& stats)
{
    Json value = Json::Object();
    value["health"] = Json(static_cast<double>(stats.Health));
    value["maxHealth"] = Json(static_cast<double>(stats.MaxHealth));
    value["stamina"] = Json(static_cast<double>(stats.Stamina));
    value["maxStamina"] = Json(static_cast<double>(stats.MaxStamina));
    value["hunger"] = Json(static_cast<double>(stats.Hunger));
    value["maxHunger"] = Json(static_cast<double>(stats.MaxHunger));
    value["thirst"] = Json(static_cast<double>(stats.Thirst));
    value["maxThirst"] = Json(static_cast<double>(stats.MaxThirst));
    value["movementSpeed"] = Json(static_cast<double>(stats.MovementSpeed));
    value["carryWeight"] = Json(static_cast<double>(stats.CarryWeight));
    value["sprintExhausted"] = Json(stats.SprintExhausted);
    value["enabled"] = Json(stats.Enabled);
    return value;
}

void StatsFromJson(const Json& value, Scene::CharacterStatsComponent& out)
{
    if (!value.IsObject())
    {
        return;
    }
    if (const Json* p = value.Find("health")) out.Health = p->AsFloat(out.Health);
    if (const Json* p = value.Find("maxHealth")) out.MaxHealth = p->AsFloat(out.MaxHealth);
    if (const Json* p = value.Find("stamina")) out.Stamina = p->AsFloat(out.Stamina);
    if (const Json* p = value.Find("maxStamina")) out.MaxStamina = p->AsFloat(out.MaxStamina);
    if (const Json* p = value.Find("hunger")) out.Hunger = p->AsFloat(out.Hunger);
    if (const Json* p = value.Find("maxHunger")) out.MaxHunger = p->AsFloat(out.MaxHunger);
    if (const Json* p = value.Find("thirst")) out.Thirst = p->AsFloat(out.Thirst);
    if (const Json* p = value.Find("maxThirst")) out.MaxThirst = p->AsFloat(out.MaxThirst);
    if (const Json* p = value.Find("movementSpeed")) out.MovementSpeed = p->AsFloat(out.MovementSpeed);
    if (const Json* p = value.Find("carryWeight")) out.CarryWeight = p->AsFloat(out.CarryWeight);
    if (const Json* p = value.Find("sprintExhausted")) out.SprintExhausted = p->AsBool(out.SprintExhausted);
    if (const Json* p = value.Find("enabled")) out.Enabled = p->AsBool(out.Enabled);
}

Json InventoryToJson(const Scene::InventoryComponent& inventory)
{
    Json value = Json::Object();
    value["maxCarryWeight"] = Json(static_cast<double>(inventory.MaxCarryWeight));
    value["enabled"] = Json(inventory.Enabled);
    Json slots = Json::Array();
    for (const Scene::InventoryItem& item : inventory.Slots)
    {
        Json slot = Json::Object();
        slot["id"] = Json(item.Id);
        slot["name"] = Json(item.Name);
        slot["description"] = Json(item.Description);
        slot["category"] = Json(item.Category);
        slot["iconPath"] = Json(item.IconPath);
        slot["count"] = Json(static_cast<double>(item.Count));
        slot["weight"] = Json(static_cast<double>(item.Weight));
        slots.PushBack(std::move(slot));
    }
    value["slots"] = std::move(slots);
    return value;
}

void InventoryFromJson(const Json& value, Scene::InventoryComponent& out)
{
    if (!value.IsObject())
    {
        return;
    }
    if (const Json* p = value.Find("maxCarryWeight"))
    {
        out.MaxCarryWeight = p->AsFloat(out.MaxCarryWeight);
    }
    if (const Json* p = value.Find("enabled"))
    {
        out.Enabled = p->AsBool(out.Enabled);
    }
    const Json* slots = value.Find("slots");
    if (!slots || !slots->IsArray())
    {
        return;
    }
    const auto& array = slots->GetArray();
    const std::size_t count = std::min(array.size(),
        static_cast<std::size_t>(Scene::InventoryComponent::kSlotCount));
    for (std::size_t i = 0; i < count; ++i)
    {
        const Json& entry = array[i];
        if (!entry.IsObject())
        {
            continue;
        }
        Scene::InventoryItem& item = out.Slots[i];
        if (const Json* p = entry.Find("id")) item.Id = p->AsString();
        if (const Json* p = entry.Find("name")) item.Name = p->AsString();
        if (const Json* p = entry.Find("description")) item.Description = p->AsString();
        if (const Json* p = entry.Find("category")) item.Category = p->AsString();
        if (const Json* p = entry.Find("iconPath")) item.IconPath = p->AsString();
        if (const Json* p = entry.Find("count")) item.Count = p->AsUInt(item.Count);
        if (const Json* p = entry.Find("weight")) item.Weight = p->AsFloat(item.Weight);
    }
}

Json InteractionsToJson(const std::vector<InteractionState>& states)
{
    Json array = Json::Array();
    for (const InteractionState& state : states)
    {
        Json entry = Json::Object();
        entry["entityName"] = Json(state.EntityName);
        entry["consumed"] = Json(state.Consumed);
        entry["doorOpen"] = Json(state.DoorOpen);
        entry["cooldownSeconds"] = Json(static_cast<double>(state.CooldownSeconds));
        array.PushBack(std::move(entry));
    }
    return array;
}

void InteractionsFromJson(const Json& value, std::vector<InteractionState>& out)
{
    if (!value.IsArray())
    {
        return;
    }
    out.clear();
    for (const Json& entry : value.GetArray())
    {
        if (!entry.IsObject())
        {
            continue;
        }
        InteractionState state;
        if (const Json* p = entry.Find("entityName")) state.EntityName = p->AsString();
        if (state.EntityName.empty())
        {
            continue;
        }
        if (const Json* p = entry.Find("consumed")) state.Consumed = p->AsBool(false);
        if (const Json* p = entry.Find("doorOpen")) state.DoorOpen = p->AsBool(false);
        if (const Json* p = entry.Find("cooldownSeconds"))
        {
            state.CooldownSeconds = Math::Clamp(p->AsFloat(0.0f), 0.0f, 3600.0f);
        }
        out.push_back(std::move(state));
    }
}

bool IsSafeSlotChar(char c) noexcept
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
           (c >= '0' && c <= '9') || c == '_' || c == '-';
}

} // namespace

SaveGameSystem::SaveGameSystem(std::filesystem::path saveDirectory)
    : m_saveDirectory(std::move(saveDirectory))
{
}

std::filesystem::path SaveGameSystem::SlotPath(const std::string& slotName) const
{
    if (slotName.empty())
    {
        return {};
    }
    std::string safe;
    safe.reserve(slotName.size() + 5);
    for (char c : slotName)
    {
        safe.push_back(IsSafeSlotChar(c) ? c : '_');
    }
    safe += ".json";
    return m_saveDirectory / safe;
}

bool SaveGameSystem::Save(const std::string& slotName, const SaveGameData& data)
{
    const std::filesystem::path path = SlotPath(slotName);
    if (path.empty() || !FileSystem::EnsureDirectory(m_saveDirectory))
    {
        AETHER_LOG_ERROR("SaveGameSystem", "Cannot create save directory: ",
            m_saveDirectory.generic_string());
        return false;
    }

    Json root = Json::Object();
    root["version"] = Json(static_cast<double>(data.Version));
    root["time"] = TimeToJson(data.Time);
    root["stats"] = StatsToJson(data.Stats);
    root["inventory"] = InventoryToJson(data.Inventory);
    Json feet = Json::Array();
    feet.PushBack(Json(static_cast<double>(data.PlayerFeetPosition.X)));
    feet.PushBack(Json(static_cast<double>(data.PlayerFeetPosition.Y)));
    feet.PushBack(Json(static_cast<double>(data.PlayerFeetPosition.Z)));
    root["playerFeetPosition"] = std::move(feet);
    root["hasPlayer"] = Json(data.HasPlayer);
    root["interactions"] = InteractionsToJson(data.Interactions);

    const std::string text = root.Dump(2) + '\n';
    const std::vector<uint8_t> bytes(text.begin(), text.end());
    if (!FileSystem::WriteAllBytes(path, bytes))
    {
        AETHER_LOG_ERROR("SaveGameSystem", "Failed to write save slot '", slotName,
            "' to ", path.generic_string());
        return false;
    }
    AETHER_LOG_INFO("SaveGameSystem", "Saved slot '", slotName, "' (",
        data.Time.Year, '-', data.Time.Month, '-', data.Time.Day, ' ',
        data.Time.Hour, ':', data.Time.Minute, ':', data.Time.Second, ')');
    return true;
}

bool SaveGameSystem::Load(const std::string& slotName, SaveGameData& out) const
{
    const std::filesystem::path path = SlotPath(slotName);
    if (path.empty() || !FileSystem::IsRegularFile(path))
    {
        return false;
    }
    const std::vector<uint8_t> bytes = FileSystem::ReadAllBytes(path);
    if (bytes.empty())
    {
        AETHER_LOG_WARNING("SaveGameSystem", "Empty save slot '", slotName, "'");
        return false;
    }
    const std::string text(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    Json root;
    std::string error;
    if (!Json::Parse(text, root, error) || !root.IsObject())
    {
        AETHER_LOG_WARNING("SaveGameSystem", "Corrupted save slot '", slotName,
            "': ", error);
        return false;
    }
    const Json* version = root.Find("version");
    const float versionValue = version ? version->AsFloat(0.0f) : 0.0f;
    // Schema 1.1 added interactions; 1.2 added sprintExhausted. Older 1.0/1.1
    // saves remain readable with their default false exhaustion latch.
    if (versionValue < kMinSupportedVersion || versionValue >= 2.0f)
    {
        AETHER_LOG_WARNING("SaveGameSystem", "Unsupported save version ",
            versionValue, " in slot '", slotName, "'");
        return false;
    }
    const Json* time = root.Find("time");
    if (!time || !time->IsObject())
    {
        AETHER_LOG_WARNING("SaveGameSystem", "Save slot '", slotName,
            "' is missing the time section");
        return false;
    }
    SaveGameData parsed;
    parsed.Version = versionValue;
    if (!TimeFromJson(*time, parsed.Time))
    {
        AETHER_LOG_WARNING("SaveGameSystem", "Invalid time data in slot '", slotName, "'");
        return false;
    }
    if (const Json* stats = root.Find("stats"))
    {
        StatsFromJson(*stats, parsed.Stats);
    }
    if (const Json* inventory = root.Find("inventory"))
    {
        InventoryFromJson(*inventory, parsed.Inventory);
    }
    if (const Json* feet = root.Find("playerFeetPosition");
        feet && feet->IsArray() && feet->Size() >= 3)
    {
        parsed.PlayerFeetPosition = {
            feet->GetArray()[0].AsFloat(0.0f),
            feet->GetArray()[1].AsFloat(0.0f),
            feet->GetArray()[2].AsFloat(0.0f)
        };
    }
    if (const Json* hasPlayer = root.Find("hasPlayer"))
    {
        parsed.HasPlayer = hasPlayer->AsBool(false);
    }
    if (const Json* interactions = root.Find("interactions"))
    {
        InteractionsFromJson(*interactions, parsed.Interactions);
    }
    out = std::move(parsed);
    AETHER_LOG_INFO("SaveGameSystem", "Loaded slot '", slotName, "' (",
        out.Time.Year, '-', out.Time.Month, '-', out.Time.Day, ' ',
        out.Time.Hour, ':', out.Time.Minute, ':', out.Time.Second, ')');
    return true;
}

bool SaveGameSystem::Exists(const std::string& slotName) const
{
    const std::filesystem::path path = SlotPath(slotName);
    return !path.empty() && FileSystem::IsRegularFile(path);
}

bool SaveGameSystem::Delete(const std::string& slotName) const
{
    const std::filesystem::path path = SlotPath(slotName);
    if (path.empty() || !FileSystem::IsRegularFile(path))
    {
        return false;
    }
    std::error_code ec;
    std::filesystem::remove(path, ec);
    return !ec;
}

void SaveGameSystem::ApplyToWorld(Scene::World& world, Scene::EntityId player,
                                  const SaveGameData& data)
{
    if (!world.IsAlive(player))
    {
        return;
    }
    Scene::GameTimeComponent* time = world.GetComponent<Scene::GameTimeComponent>(player);
    if (!time)
    {
        time = &world.AddComponent<Scene::GameTimeComponent>(player);
    }
    *time = data.Time;
    // Contract 1.4 / 2.4: a restored clock must never be overwritten by
    // ReadWindowsLocalTime() during the process lifetime.
    time->InitializedFromSave = true;

    Scene::CharacterStatsComponent* stats =
        world.GetComponent<Scene::CharacterStatsComponent>(player);
    if (!stats)
    {
        stats = &world.AddComponent<Scene::CharacterStatsComponent>(player);
    }
    *stats = data.Stats;

    Scene::InventoryComponent* inventory =
        world.GetComponent<Scene::InventoryComponent>(player);
    if (!inventory)
    {
        inventory = &world.AddComponent<Scene::InventoryComponent>(player);
    }
    *inventory = data.Inventory;

    if (data.HasPlayer)
    {
        if (Scene::TransformComponent* transform =
                world.GetComponent<Scene::TransformComponent>(player))
        {
            transform->UseCustomLocalMatrix = false;
            transform->Position = data.PlayerFeetPosition;
            transform->RefreshLocal();
            world.UpdateTransforms();
        }
    }

    bool doorRotationChanged = false;
    for (const InteractionState& state : data.Interactions)
    {
        const auto entity = world.FindEntityByName(state.EntityName);
        if (!entity || !world.IsAlive(entity.GetId()))
        {
            continue;
        }
        auto* interaction = world.GetComponent<Scene::InteractionComponent>(entity.GetId());
        if (!interaction)
        {
            continue;
        }
        interaction->Consumed = state.Consumed;
        interaction->DoorOpen = state.DoorOpen;
        interaction->CooldownSeconds = state.CooldownSeconds;
        if (interaction->Kind == Scene::InteractionKind::ToggleDoor)
        {
            if (auto* transform =
                    world.GetComponent<Scene::TransformComponent>(entity.GetId()))
            {
                transform->Rotation.Y = state.DoorOpen ? Math::kHalfPi : 0.0f;
                transform->RefreshLocal();
                doorRotationChanged = true;
            }
        }
    }
    if (doorRotationChanged)
    {
        world.UpdateTransforms();
    }
}

SaveGameData SaveGameSystem::CaptureFromWorld(const Scene::World& world,
                                              Scene::EntityId player)
{
    SaveGameData data;
    data.Version = kCurrentVersion;
    if (!world.IsAlive(player))
    {
        return data;
    }
    data.HasPlayer = true;
    if (const auto* time = world.GetComponent<Scene::GameTimeComponent>(player))
    {
        data.Time = *time;
    }
    if (const auto* stats = world.GetComponent<Scene::CharacterStatsComponent>(player))
    {
        data.Stats = *stats;
    }
    if (const auto* inventory = world.GetComponent<Scene::InventoryComponent>(player))
    {
        data.Inventory = *inventory;
    }
    if (const auto* transform = world.GetComponent<Scene::TransformComponent>(player))
    {
        data.PlayerFeetPosition = transform->Position;
    }
    world.ForEachComponent<Scene::InteractionComponent>(
        [&](Scene::EntityId id, const Scene::InteractionComponent& interaction)
    {
        if (interaction.Consumed || interaction.DoorOpen || interaction.CooldownSeconds > 0.0f)
        {
            InteractionState state;
            state.EntityName = world.GetEntityName(id);
            state.Consumed = interaction.Consumed;
            state.DoorOpen = interaction.DoorOpen;
            state.CooldownSeconds = interaction.CooldownSeconds;
            data.Interactions.push_back(std::move(state));
        }
    });
    return data;
}

} // namespace Aether::Gameplay
