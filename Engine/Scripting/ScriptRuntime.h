#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <string_view>

namespace Aether::Scripting
{

// Host services exposed to Lua scripts through the global `engine` table.
// Every callback is optional; missing bindings simply return a safe default.
struct ScriptBindings
{
    std::function<void(std::string_view)> Log;
    std::function<std::string(std::string_view)> GetConfig;
    std::function<uint32_t()> GetEntityCount;
    std::function<bool(std::string_view, uint64_t&)> FindEntity;
    std::function<bool(uint64_t, float&, float&, float&)> GetPosition;
    std::function<bool(uint64_t, float, float, float)> SetPosition;
    std::function<bool(uint64_t, float&, float&, float&)> GetRotation;
    std::function<bool(uint64_t, float, float, float)> SetRotation;
    std::function<bool(uint64_t, float, float, float)> ApplyImpulse;
    std::function<bool(std::string_view)> IsActionPressed;
    // OW-016: character mode/position bindings for gameplay scripts.
    std::function<std::string()> GetCharacterMode;
    std::function<bool(std::string_view)> SetCharacterMode;
    std::function<bool(float&, float&, float&)> GetCharacterPosition;
    // OW-018: NPC behavior tree definition, assignment and runtime queries.
    std::function<bool(std::string_view, std::string_view)> DefineBehavior;
    std::function<bool(std::string_view, std::string_view)> AssignBehavior;
    std::function<bool(std::string_view, float, float, float)> SetNpcGoal;
    std::function<bool(std::string_view, float&, float&, float&)> GetNpcPosition;
    std::function<std::string(std::string_view)> GetNpcState;
    std::function<uint32_t()> GetNpcCount;
    std::function<void(float, float, float, float)> EmitSound;
    std::function<void(std::string_view, std::string_view)> EmitEvent;
};

// Lua 5.4 scripting runtime. PIMPL hides lua.h from engine headers.
// Lifecycle hooks in loaded scripts: OnStart(), OnUpdate(dt),
// OnEvent(name, payload), OnStop(), OnScriptReloaded(path).
class ScriptRuntime
{
public:
    ScriptRuntime();
    ~ScriptRuntime();
    ScriptRuntime(const ScriptRuntime&) = delete;
    ScriptRuntime& operator=(const ScriptRuntime&) = delete;

    bool Initialize(ScriptBindings bindings);
    void Shutdown();
    bool IsInitialized() const noexcept;

    bool LoadScript(const std::filesystem::path& path, std::string& error);
    // Re-executes any script whose file modification time changed.
    bool ReloadChangedScripts(std::string& error);
    std::size_t GetReloadCount() const noexcept;

    void CallOnStart();
    void CallOnStop();
    void DispatchEvent(std::string_view name, std::string_view payload);
    void Tick(float deltaTime);

    void SetElapsedTime(double seconds);
    double GetElapsedTime() const noexcept;
    std::size_t GetScriptCount() const noexcept;
    const std::string& GetLastError() const noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};

} // namespace Aether::Scripting
