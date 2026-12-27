#include <gtest/gtest.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "Scripting/ScriptRuntime.h"

namespace
{

using namespace Aether::Scripting;

std::filesystem::path TempDir()
{
    const std::filesystem::path dir = std::filesystem::path(AETHER_TEST_TEMP_DIR) / "Stage10";
    std::filesystem::create_directories(dir);
    return dir;
}

void WriteScript(const std::filesystem::path& path, const std::string& content)
{
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    file << content;
}

} // namespace

TEST(Stage10Scripting, LifecycleHooksConfigAndEvents)
{
    const std::filesystem::path script = TempDir() / "lifecycle.lua";
    WriteScript(script, R"(
local start_calls = 0
local events = {}
function OnStart()
    start_calls = start_calls + 1
    engine.log("started:" .. engine.get_config("GameTitle"))
end
function OnUpdate(dt)
    engine.log("update:" .. tostring(dt))
end
function OnEvent(name, payload)
    events[#events + 1] = name .. "=" .. payload
    engine.log("event:" .. name .. ":" .. payload)
end
function OnStop()
    engine.log("stopped:" .. tostring(start_calls) .. ":" .. tostring(#events))
end
)");

    std::vector<std::string> logs;
    ScriptBindings bindings;
    bindings.Log = [&logs](std::string_view text) { logs.emplace_back(text); };
    bindings.GetConfig = [](std::string_view key) -> std::string
    {
        return key == "GameTitle" ? "TestGame" : std::string{};
    };

    ScriptRuntime runtime;
    ASSERT_TRUE(runtime.Initialize(bindings));
    std::string error;
    ASSERT_TRUE(runtime.LoadScript(script, error)) << error;
    EXPECT_EQ(runtime.GetScriptCount(), 1u);

    runtime.CallOnStart();
    runtime.Tick(0.016f);
    runtime.DispatchEvent("Interact", "pressed");
    runtime.CallOnStop();

    EXPECT_TRUE(runtime.GetLastError().empty()) << runtime.GetLastError();
    ASSERT_GE(logs.size(), 4u);
    EXPECT_EQ(logs[0], "started:TestGame");
    EXPECT_EQ(logs[1].rfind("update:0.016", 0), 0u);
    EXPECT_EQ(logs[2], "event:Interact:pressed");
    EXPECT_EQ(logs[3], "stopped:1:1");
}

TEST(Stage10Scripting, EntityBindingsAndHotReload)
{
    const std::filesystem::path script = TempDir() / "bindings.lua";
    WriteScript(script, R"(
function OnStart()
    local id = engine.find_entity("Hero")
    if id ~= nil then
        local x, y, z = engine.get_position(id)
        engine.set_position(id, x + 1.0, y, z)
        engine.log("pos:" .. tostring(x) .. "," .. tostring(y) .. "," .. tostring(z))
        engine.log("count:" .. tostring(engine.entity_count()))
        engine.log("time:" .. tostring(engine.get_time()))
        engine.log("pressed:" .. tostring(engine.input_pressed("Interact")))
        engine.log("impulse:" .. tostring(engine.apply_impulse(id, 0.0, 1.0, 0.0)))
    end
end
function OnScriptReloaded(path)
    engine.log("reloaded")
end
)");

    uint64_t heroId = 0x0000000200000003ull; // generation 2, index 3
    float px = 1.0f, py = 2.0f, pz = 3.0f;
    bool impulseApplied = false;
    std::vector<std::string> logs;

    ScriptBindings bindings;
    bindings.Log = [&logs](std::string_view text) { logs.emplace_back(text); };
    bindings.GetEntityCount = []() -> uint32_t { return 42; };
    bindings.FindEntity = [heroId](std::string_view name, uint64_t& out) -> bool
    {
        if (name != "Hero") return false;
        out = heroId;
        return true;
    };
    bindings.GetPosition = [heroId, &px, &py, &pz](
        uint64_t id, float& x, float& y, float& z) -> bool
    {
        if (id != heroId) return false;
        x = px; y = py; z = pz;
        return true;
    };
    bindings.SetPosition = [heroId, &px, &py, &pz](
        uint64_t id, float x, float y, float z) -> bool
    {
        if (id != heroId) return false;
        px = x; py = y; pz = z;
        return true;
    };
    bindings.ApplyImpulse = [&impulseApplied](
        uint64_t, float, float, float) -> bool
    {
        impulseApplied = true;
        return true;
    };
    bindings.IsActionPressed = [](std::string_view action) -> bool
    {
        return action == "Interact";
    };

    ScriptRuntime runtime;
    ASSERT_TRUE(runtime.Initialize(bindings));
    std::string error;
    ASSERT_TRUE(runtime.LoadScript(script, error)) << error;
    runtime.SetElapsedTime(12.5);
    runtime.CallOnStart();

    EXPECT_FLOAT_EQ(px, 2.0f);
    EXPECT_TRUE(impulseApplied);
    EXPECT_TRUE(runtime.GetLastError().empty()) << runtime.GetLastError();
    ASSERT_GE(logs.size(), 5u);
    EXPECT_EQ(logs[0], "pos:1.0,2.0,3.0");
    EXPECT_EQ(logs[1], "count:42");
    EXPECT_EQ(logs[2], "time:12.5");
    EXPECT_EQ(logs[3], "pressed:true");
    EXPECT_EQ(logs[4], "impulse:true");

    // Force a newer timestamp so hot reload detection is deterministic.
    const auto stamp = std::filesystem::last_write_time(script);
    WriteScript(script, "function OnScriptReloaded(path) engine.log('reloaded') end\n");
    std::filesystem::last_write_time(script, stamp + std::chrono::seconds(2));

    ASSERT_TRUE(runtime.ReloadChangedScripts(error)) << error;
    EXPECT_EQ(runtime.GetReloadCount(), 1u);
    EXPECT_EQ(logs.back(), "reloaded");
    EXPECT_TRUE(runtime.ReloadChangedScripts(error)) << error;
    EXPECT_EQ(runtime.GetReloadCount(), 1u);
}

TEST(Stage10Scripting, InvalidScriptReportsErrorWithoutBreakingRuntime)
{
    const std::filesystem::path script = TempDir() / "broken.lua";
    WriteScript(script, "function OnStart( this is not valid lua\n");

    ScriptRuntime runtime;
    ASSERT_TRUE(runtime.Initialize({}));
    std::string error;
    EXPECT_FALSE(runtime.LoadScript(script, error));
    EXPECT_FALSE(error.empty());
    EXPECT_FALSE(runtime.GetLastError().empty());
    EXPECT_EQ(runtime.GetScriptCount(), 0u);

    const std::filesystem::path good = TempDir() / "good.lua";
    WriteScript(good, "function OnStart() end\n");
    EXPECT_TRUE(runtime.LoadScript(good, error)) << error;
    runtime.CallOnStart();
    EXPECT_TRUE(runtime.GetLastError().empty());
}
