#include "Scripting/ScriptRuntime.h"

#include <chrono>
#include <vector>

extern "C"
{
#include <lua.h>
#include <lauxlib.h>
#include <lualib.h>
}

#include "Core/Logging/Log.h"

namespace Aether::Scripting
{

namespace
{

constexpr const char* kImplRegistryKey = "Aether.ScriptRuntime.Impl";

struct ScriptRecord
{
    std::filesystem::path Path;
    std::chrono::file_clock::time_point LastWrite{};
};

int ProtectedCall(lua_State* L, int argCount, std::string& error)
{
    const int status = lua_pcall(L, argCount, 0, 0);
    if (status != LUA_OK)
    {
        const char* message = lua_tostring(L, -1);
        error = message ? message : "unknown Lua error";
        lua_pop(L, 1);
        return status;
    }
    return LUA_OK;
}

} // namespace

struct ScriptRuntime::Impl
{
    lua_State* L = nullptr;
    ScriptBindings Bindings;
    std::vector<ScriptRecord> Scripts;
    std::string LastError;
    double ElapsedTime = 0.0;
    std::size_t ReloadCount = 0;

    static Impl* GetFromLua(lua_State* state) noexcept
    {
        lua_getfield(state, LUA_REGISTRYINDEX, kImplRegistryKey);
        auto* impl = static_cast<Impl*>(lua_touserdata(state, -1));
        lua_pop(state, 1);
        return impl;
    }

    static int Log(lua_State* L)
    {
        const char* text = luaL_checkstring(L, 1);
        if (auto* impl = Impl::GetFromLua(L); impl && impl->Bindings.Log)
        {
            impl->Bindings.Log(text);
        }
        return 0;
    }

    static int GetConfig(lua_State* L)
    {
        const char* key = luaL_checkstring(L, 1);
        if (auto* impl = Impl::GetFromLua(L); impl && impl->Bindings.GetConfig)
        {
            lua_pushstring(L, impl->Bindings.GetConfig(key).c_str());
            return 1;
        }
        lua_pushnil(L);
        return 1;
    }

    static int GetTime(lua_State* L)
    {
        auto* impl = Impl::GetFromLua(L);
        lua_pushnumber(L, impl ? static_cast<lua_Number>(impl->ElapsedTime) : 0.0);
        return 1;
    }

    static int EntityCount(lua_State* L)
    {
        auto* impl = Impl::GetFromLua(L);
        lua_pushinteger(L, impl && impl->Bindings.GetEntityCount
            ? static_cast<lua_Integer>(impl->Bindings.GetEntityCount()) : 0);
        return 1;
    }

    static int FindEntity(lua_State* L)
    {
        const char* name = luaL_checkstring(L, 1);
        auto* impl = Impl::GetFromLua(L);
        uint64_t id = 0;
        if (impl && impl->Bindings.FindEntity && impl->Bindings.FindEntity(name, id))
        {
            lua_pushinteger(L, static_cast<lua_Integer>(id));
            return 1;
        }
        lua_pushnil(L);
        return 1;
    }

    static int GetPosition(lua_State* L)
    {
        const auto id = static_cast<uint64_t>(luaL_checkinteger(L, 1));
        auto* impl = Impl::GetFromLua(L);
        float x = 0.0f, y = 0.0f, z = 0.0f;
        if (impl && impl->Bindings.GetPosition && impl->Bindings.GetPosition(id, x, y, z))
        {
            lua_pushnumber(L, x);
            lua_pushnumber(L, y);
            lua_pushnumber(L, z);
            return 3;
        }
        lua_pushnil(L);
        return 1;
    }

    static int SetPosition(lua_State* L)
    {
        const auto id = static_cast<uint64_t>(luaL_checkinteger(L, 1));
        const float x = static_cast<float>(luaL_checknumber(L, 2));
        const float y = static_cast<float>(luaL_checknumber(L, 3));
        const float z = static_cast<float>(luaL_checknumber(L, 4));
        auto* impl = Impl::GetFromLua(L);
        const bool ok = impl && impl->Bindings.SetPosition &&
                        impl->Bindings.SetPosition(id, x, y, z);
        lua_pushboolean(L, ok ? 1 : 0);
        return 1;
    }

    static int GetRotation(lua_State* L)
    {
        const auto id = static_cast<uint64_t>(luaL_checkinteger(L, 1));
        auto* impl = Impl::GetFromLua(L);
        float pitch = 0.0f, yaw = 0.0f, roll = 0.0f;
        if (impl && impl->Bindings.GetRotation && impl->Bindings.GetRotation(id, pitch, yaw, roll))
        {
            lua_pushnumber(L, pitch);
            lua_pushnumber(L, yaw);
            lua_pushnumber(L, roll);
            return 3;
        }
        lua_pushnil(L);
        return 1;
    }

    static int SetRotation(lua_State* L)
    {
        const auto id = static_cast<uint64_t>(luaL_checkinteger(L, 1));
        const float pitch = static_cast<float>(luaL_checknumber(L, 2));
        const float yaw = static_cast<float>(luaL_checknumber(L, 3));
        const float roll = static_cast<float>(luaL_checknumber(L, 4));
        auto* impl = Impl::GetFromLua(L);
        const bool ok = impl && impl->Bindings.SetRotation &&
                        impl->Bindings.SetRotation(id, pitch, yaw, roll);
        lua_pushboolean(L, ok ? 1 : 0);
        return 1;
    }

    static int ApplyImpulse(lua_State* L)
    {
        const auto id = static_cast<uint64_t>(luaL_checkinteger(L, 1));
        const float x = static_cast<float>(luaL_checknumber(L, 2));
        const float y = static_cast<float>(luaL_checknumber(L, 3));
        const float z = static_cast<float>(luaL_checknumber(L, 4));
        auto* impl = Impl::GetFromLua(L);
        const bool ok = impl && impl->Bindings.ApplyImpulse &&
                        impl->Bindings.ApplyImpulse(id, x, y, z);
        lua_pushboolean(L, ok ? 1 : 0);
        return 1;
    }

    static int IsActionPressed(lua_State* L)
    {
        const char* action = luaL_checkstring(L, 1);
        auto* impl = Impl::GetFromLua(L);
        const bool pressed = impl && impl->Bindings.IsActionPressed &&
                             impl->Bindings.IsActionPressed(action);
        lua_pushboolean(L, pressed ? 1 : 0);
        return 1;
    }

    static int GetCharacterMode(lua_State* L)
    {
        auto* impl = Impl::GetFromLua(L);
        const std::string mode = impl && impl->Bindings.GetCharacterMode
            ? impl->Bindings.GetCharacterMode() : "FreeFly";
        lua_pushstring(L, mode.c_str());
        return 1;
    }

    static int SetCharacterMode(lua_State* L)
    {
        const char* mode = luaL_checkstring(L, 1);
        auto* impl = Impl::GetFromLua(L);
        const bool ok = impl && impl->Bindings.SetCharacterMode &&
                        impl->Bindings.SetCharacterMode(mode);
        lua_pushboolean(L, ok ? 1 : 0);
        return 1;
    }

    static int GetCharacterPosition(lua_State* L)
    {
        auto* impl = Impl::GetFromLua(L);
        float x = 0.0f, y = 0.0f, z = 0.0f;
        const bool ok = impl && impl->Bindings.GetCharacterPosition &&
                        impl->Bindings.GetCharacterPosition(x, y, z);
        if (!ok) return 0;
        lua_pushnumber(L, x);
        lua_pushnumber(L, y);
        lua_pushnumber(L, z);
        return 3;
    }

    static int DefineBehavior(lua_State* L)
    {
        const char* name = luaL_checkstring(L, 1);
        const char* spec = luaL_checkstring(L, 2);
        auto* impl = Impl::GetFromLua(L);
        const bool ok = impl && impl->Bindings.DefineBehavior &&
                        impl->Bindings.DefineBehavior(name, spec);
        lua_pushboolean(L, ok ? 1 : 0);
        return 1;
    }

    static int AssignBehavior(lua_State* L)
    {
        const char* npc = luaL_checkstring(L, 1);
        const char* tree = luaL_checkstring(L, 2);
        auto* impl = Impl::GetFromLua(L);
        const bool ok = impl && impl->Bindings.AssignBehavior &&
                        impl->Bindings.AssignBehavior(npc, tree);
        lua_pushboolean(L, ok ? 1 : 0);
        return 1;
    }

    static int SetNpcGoal(lua_State* L)
    {
        const char* npc = luaL_checkstring(L, 1);
        const float x = static_cast<float>(luaL_checknumber(L, 2));
        const float y = static_cast<float>(luaL_checknumber(L, 3));
        const float z = static_cast<float>(luaL_checknumber(L, 4));
        auto* impl = Impl::GetFromLua(L);
        const bool ok = impl && impl->Bindings.SetNpcGoal &&
                        impl->Bindings.SetNpcGoal(npc, x, y, z);
        lua_pushboolean(L, ok ? 1 : 0);
        return 1;
    }

    static int GetNpcPosition(lua_State* L)
    {
        const char* npc = luaL_checkstring(L, 1);
        float x = 0.0f, y = 0.0f, z = 0.0f;
        auto* impl = Impl::GetFromLua(L);
        const bool ok = impl && impl->Bindings.GetNpcPosition &&
                        impl->Bindings.GetNpcPosition(npc, x, y, z);
        if (!ok) return 0;
        lua_pushnumber(L, x);
        lua_pushnumber(L, y);
        lua_pushnumber(L, z);
        return 3;
    }

    static int GetNpcState(lua_State* L)
    {
        const char* npc = luaL_checkstring(L, 1);
        auto* impl = Impl::GetFromLua(L);
        const std::string state = impl && impl->Bindings.GetNpcState
            ? impl->Bindings.GetNpcState(npc) : std::string{};
        if (state.empty()) return 0;
        lua_pushstring(L, state.c_str());
        return 1;
    }

    static int GetNpcCount(lua_State* L)
    {
        auto* impl = Impl::GetFromLua(L);
        const uint32_t count = impl && impl->Bindings.GetNpcCount
            ? impl->Bindings.GetNpcCount() : 0u;
        lua_pushinteger(L, static_cast<lua_Integer>(count));
        return 1;
    }

    static int EmitSound(lua_State* L)
    {
        const float x = static_cast<float>(luaL_checknumber(L, 1));
        const float y = static_cast<float>(luaL_checknumber(L, 2));
        const float z = static_cast<float>(luaL_checknumber(L, 3));
        const float radius = static_cast<float>(luaL_checknumber(L, 4));
        if (auto* impl = Impl::GetFromLua(L); impl && impl->Bindings.EmitSound)
        {
            impl->Bindings.EmitSound(x, y, z, radius);
        }
        return 0;
    }

    static int EmitEvent(lua_State* L)
    {
        const char* name = luaL_checkstring(L, 1);
        const char* payload = luaL_optstring(L, 2, "");
        if (auto* impl = Impl::GetFromLua(L); impl && impl->Bindings.EmitEvent)
        {
            impl->Bindings.EmitEvent(name, payload);
        }
        return 0;
    }

    void RegisterBindings()
    {
        lua_pushlightuserdata(L, this);
        lua_setfield(L, LUA_REGISTRYINDEX, kImplRegistryKey);

        lua_newtable(L);
        lua_pushcfunction(L, &Log);              lua_setfield(L, -2, "log");
        lua_pushcfunction(L, &GetConfig);        lua_setfield(L, -2, "get_config");
        lua_pushcfunction(L, &GetTime);          lua_setfield(L, -2, "get_time");
        lua_pushcfunction(L, &EntityCount);      lua_setfield(L, -2, "entity_count");
        lua_pushcfunction(L, &FindEntity);       lua_setfield(L, -2, "find_entity");
        lua_pushcfunction(L, &GetPosition);      lua_setfield(L, -2, "get_position");
        lua_pushcfunction(L, &SetPosition);      lua_setfield(L, -2, "set_position");
        lua_pushcfunction(L, &GetRotation);      lua_setfield(L, -2, "get_rotation");
        lua_pushcfunction(L, &SetRotation);      lua_setfield(L, -2, "set_rotation");
        lua_pushcfunction(L, &ApplyImpulse);     lua_setfield(L, -2, "apply_impulse");
        lua_pushcfunction(L, &IsActionPressed);  lua_setfield(L, -2, "input_pressed");
        lua_pushcfunction(L, &GetCharacterMode); lua_setfield(L, -2, "get_character_mode");
        lua_pushcfunction(L, &SetCharacterMode); lua_setfield(L, -2, "set_character_mode");
        lua_pushcfunction(L, &GetCharacterPosition); lua_setfield(L, -2, "get_character_position");
        lua_pushcfunction(L, &DefineBehavior);   lua_setfield(L, -2, "define_behavior");
        lua_pushcfunction(L, &AssignBehavior);   lua_setfield(L, -2, "assign_behavior");
        lua_pushcfunction(L, &SetNpcGoal);       lua_setfield(L, -2, "set_npc_goal");
        lua_pushcfunction(L, &GetNpcPosition);   lua_setfield(L, -2, "get_npc_position");
        lua_pushcfunction(L, &GetNpcState);      lua_setfield(L, -2, "get_npc_state");
        lua_pushcfunction(L, &GetNpcCount);      lua_setfield(L, -2, "get_npc_count");
        lua_pushcfunction(L, &EmitSound);        lua_setfield(L, -2, "emit_sound");
        lua_pushcfunction(L, &EmitEvent);        lua_setfield(L, -2, "emit_event");
        lua_setglobal(L, "engine");
    }

    bool ExecuteFile(const std::filesystem::path& path, std::string& error)
    {
        if (luaL_loadfile(L, path.string().c_str()) != LUA_OK)
        {
            error = lua_tostring(L, -1) ? lua_tostring(L, -1) : "failed to load Lua script";
            lua_pop(L, 1);
            return false;
        }
        return ProtectedCall(L, 0, error) == LUA_OK;
    }

    bool CallHook(const char* name, int argCount, std::string& error)
    {
        lua_getglobal(L, name);
        if (lua_isnil(L, -1))
        {
            lua_pop(L, 1);
            return false;
        }
        if (!lua_isfunction(L, -1))
        {
            lua_pop(L, 1);
            error = std::string(name) + " is not a function";
            return false;
        }
        // Function is at top, args below it; move it below the args.
        lua_insert(L, lua_gettop(L) - argCount);
        return ProtectedCall(L, argCount, error) == LUA_OK;
    }
};

ScriptRuntime::ScriptRuntime()
    : m_impl(std::make_unique<Impl>())
{
}

ScriptRuntime::~ScriptRuntime()
{
    Shutdown();
}

bool ScriptRuntime::Initialize(ScriptBindings bindings)
{
    Shutdown();
    m_impl->L = luaL_newstate();
    if (!m_impl->L)
    {
        m_impl->LastError = "Failed to create Lua state";
        AETHER_LOG_ERROR("Scripting", m_impl->LastError);
        return false;
    }
    luaL_openlibs(m_impl->L);
    m_impl->Bindings = std::move(bindings);
    m_impl->RegisterBindings();
    m_impl->Scripts.clear();
    m_impl->LastError.clear();
    m_impl->ElapsedTime = 0.0;
    m_impl->ReloadCount = 0;
    AETHER_LOG_INFO("Scripting", "Lua 5.4 runtime initialized (", LUA_VERSION, ")");
    return true;
}

void ScriptRuntime::Shutdown()
{
    if (m_impl && m_impl->L)
    {
        std::string ignored;
        m_impl->CallHook("OnStop", 0, ignored);
        lua_close(m_impl->L);
        m_impl->L = nullptr;
    }
    if (m_impl)
    {
        m_impl->Scripts.clear();
        m_impl->Bindings = {};
    }
}

bool ScriptRuntime::IsInitialized() const noexcept
{
    return m_impl && m_impl->L != nullptr;
}

bool ScriptRuntime::LoadScript(const std::filesystem::path& path, std::string& error)
{
    if (!IsInitialized())
    {
        error = "Script runtime is not initialized";
        return false;
    }
    if (!std::filesystem::is_regular_file(path))
    {
        error = "Script file not found: " + path.string();
        return false;
    }
    for (const auto& record : m_impl->Scripts)
    {
        if (record.Path == path)
        {
            return true;
        }
    }
    if (!m_impl->ExecuteFile(path, error))
    {
        m_impl->LastError = error;
        AETHER_LOG_ERROR("Scripting", "Failed to load '", path.string(), "': ", error);
        return false;
    }
    m_impl->Scripts.push_back({ path, std::filesystem::last_write_time(path) });
    m_impl->LastError.clear();
    AETHER_LOG_INFO("Scripting", "Loaded script: ", path.generic_string());
    return true;
}

bool ScriptRuntime::ReloadChangedScripts(std::string& error)
{
    if (!IsInitialized())
    {
        error = "Script runtime is not initialized";
        return false;
    }
    error.clear();
    m_impl->LastError.clear();
    for (auto& record : m_impl->Scripts)
    {
        std::error_code ec;
        const auto stamp = std::filesystem::last_write_time(record.Path, ec);
        if (ec || stamp == record.LastWrite)
        {
            continue;
        }
        std::string scriptError;
        if (!m_impl->ExecuteFile(record.Path, scriptError))
        {
            error = record.Path.generic_string() + ": " + scriptError;
            m_impl->LastError = error;
            AETHER_LOG_ERROR("Scripting", "Hot reload failed: ", error);
            return false;
        }
        record.LastWrite = stamp;
        ++m_impl->ReloadCount;
        AETHER_LOG_INFO("Scripting", "Hot-reloaded script: ", record.Path.generic_string());
        std::string hookError;
        lua_pushstring(m_impl->L, record.Path.generic_string().c_str());
        m_impl->CallHook("OnScriptReloaded", 1, hookError);
    }
    return true;
}

std::size_t ScriptRuntime::GetReloadCount() const noexcept
{
    return m_impl->ReloadCount;
}

void ScriptRuntime::CallOnStart()
{
    if (!IsInitialized()) return;
    std::string error;
    m_impl->CallHook("OnStart", 0, error);
    if (!error.empty())
    {
        m_impl->LastError = error;
        AETHER_LOG_ERROR("Scripting", "OnStart error: ", error);
    }
}

void ScriptRuntime::CallOnStop()
{
    if (!IsInitialized()) return;
    std::string error;
    m_impl->CallHook("OnStop", 0, error);
    if (!error.empty())
    {
        m_impl->LastError = error;
        AETHER_LOG_ERROR("Scripting", "OnStop error: ", error);
    }
}

void ScriptRuntime::DispatchEvent(std::string_view name, std::string_view payload)
{
    if (!IsInitialized()) return;
    lua_pushstring(m_impl->L, std::string(name).c_str());
    lua_pushstring(m_impl->L, std::string(payload).c_str());
    std::string error;
    if (!m_impl->CallHook("OnEvent", 2, error) && !error.empty())
    {
        m_impl->LastError = error;
        AETHER_LOG_ERROR("Scripting", "OnEvent error: ", error);
    }
}

void ScriptRuntime::Tick(float deltaTime)
{
    if (!IsInitialized()) return;
    m_impl->ElapsedTime += deltaTime;
    lua_pushnumber(m_impl->L, static_cast<lua_Number>(deltaTime));
    std::string error;
    if (!m_impl->CallHook("OnUpdate", 1, error) && !error.empty())
    {
        m_impl->LastError = error;
        AETHER_LOG_ERROR("Scripting", "OnUpdate error: ", error);
    }
}

void ScriptRuntime::SetElapsedTime(double seconds)
{
    m_impl->ElapsedTime = seconds;
}

double ScriptRuntime::GetElapsedTime() const noexcept
{
    return m_impl->ElapsedTime;
}

std::size_t ScriptRuntime::GetScriptCount() const noexcept
{
    return m_impl->Scripts.size();
}

const std::string& ScriptRuntime::GetLastError() const noexcept
{
    return m_impl->LastError;
}

} // namespace Aether::Scripting
