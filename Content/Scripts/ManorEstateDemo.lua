-- Stage 10 engine validation script: demonstrates Lua lifecycle hooks,
-- game config lookup, entity bindings and C++/Lua event dispatch.

local started = false
local event_count = 0

function OnStart()
    started = true
    engine.log("Lua OnStart: " .. engine.get_config("GameTitle") ..
        " by " .. engine.get_config("Studio") ..
        ", entities=" .. tostring(engine.entity_count()))
end

function OnUpdate(dt)
    if not started then return end
    if engine.input_pressed("Interact") and event_count < 1 then
        event_count = event_count + 1
        engine.emit_event("Interact", "pressed")
    end
end

function OnEvent(name, payload)
    engine.log("Lua OnEvent: " .. name .. " (" .. payload .. ")")
end

function OnScriptReloaded(path)
    engine.log("Lua hot reload: " .. path)
end

function OnStop()
    engine.log("Lua OnStop: events=" .. tostring(event_count))
end
