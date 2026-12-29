-- OW-018: data-driven NPC behavior tree definitions and hot-reload example.
-- Run with AetherRuntime.exe --script=Content/Scripts/NpcBehavior.lua on a
-- scene containing NpcComponent entities. Editing this file while the runtime
-- is open triggers ReloadChangedScripts() and re-defines the trees by name;
-- registered NPCs pick up the new revision on the next tick.

local function quote(s)
    return '"' .. tostring(s):gsub('\\', '\\\\'):gsub('"', '\\"'):gsub('\n', '\\n') .. '"'
end

local function encode_tree(node)
    local parts = { '"type":' .. quote(node.type) }
    if node.name then
        parts[#parts + 1] = '"name":' .. quote(node.name)
    end
    if node.seconds ~= nil then
        parts[#parts + 1] = '"seconds":' .. tostring(node.seconds)
    end
    if node.requireAll ~= nil then
        parts[#parts + 1] = '"requireAll":' .. tostring(node.requireAll)
    end
    if node.children then
        local items = {}
        for _, child in ipairs(node.children) do
            items[#items + 1] = encode_tree(child)
        end
        parts[#parts + 1] = '"children":[' .. table.concat(items, ',') .. ']'
    end
    if node.child then
        parts[#parts + 1] = '"child":' .. encode_tree(node.child)
    end
    return '{' .. table.concat(parts, ',') .. '}'
end

local function define_default_behaviors()
    local villager = {
        type = 'selector',
        children = {
            { type = 'sequence', children = {
                { type = 'condition', name = 'is_dead' },
                { type = 'action', name = 'idle' },
            } },
            { type = 'sequence', children = {
                { type = 'condition', name = 'heard_sound' },
                { type = 'action', name = 'set_task_investigate' },
                { type = 'action', name = 'investigate_sound' },
            } },
            { type = 'sequence', children = {
                { type = 'condition', name = 'target_visible' },
                { type = 'action', name = 'set_task_interact' },
                { type = 'action', name = 'wait' },
            } },
            { type = 'sequence', children = {
                { type = 'action', name = 'set_task_patrol' },
                { type = 'action', name = 'patrol' },
            } },
        },
    }

    local guard = {
        type = 'selector',
        children = {
            { type = 'sequence', children = {
                { type = 'condition', name = 'is_dead' },
                { type = 'action', name = 'idle' },
            } },
            { type = 'sequence', children = {
                { type = 'condition', name = 'target_visible' },
                { type = 'condition', name = 'is_target_in_attack_range' },
                { type = 'action', name = 'set_task_combat' },
                { type = 'action', name = 'attack_target' },
            } },
            { type = 'sequence', children = {
                { type = 'condition', name = 'has_target' },
                { type = 'action', name = 'set_task_investigate' },
                { type = 'action', name = 'move_to_target' },
            } },
            { type = 'sequence', children = {
                { type = 'condition', name = 'heard_sound' },
                { type = 'action', name = 'investigate_sound' },
            } },
            { type = 'sequence', children = {
                { type = 'action', name = 'set_task_patrol' },
                { type = 'action', name = 'patrol' },
            } },
        },
    }

    local merchant = {
        type = 'selector',
        children = {
            { type = 'sequence', children = {
                { type = 'condition', name = 'has_goal_items' },
                { type = 'action', name = 'trade' },
            } },
            { type = 'sequence', children = {
                { type = 'action', name = 'set_task_interact' },
                { type = 'action', name = 'collect_item' },
            } },
            { type = 'sequence', children = {
                { type = 'action', name = 'set_task_idle' },
                { type = 'action', name = 'wait' },
            } },
        },
    }

    engine.define_behavior('villager_patrol', encode_tree(villager))
    engine.define_behavior('guard_combat', encode_tree(guard))
    engine.define_behavior('merchant_trade', encode_tree(merchant))
end

local function assign_default_behaviors()
    local count = engine.get_npc_count()
    if count <= 0 then return end
    for _, name in ipairs({ 'Guard_01', 'Villager_01', 'Merchant_01' }) do
        if engine.get_npc_state(name) then
            local tree = 'villager_patrol'
            if name:find('Guard') then tree = 'guard_combat'
            elseif name:find('Merchant') then tree = 'merchant_trade' end
            engine.assign_behavior(name, tree)
        end
    end
end

function OnStart()
    define_default_behaviors()
    assign_default_behaviors()
end

function OnEvent(name, payload)
    if name ~= 'Interact' then return end
    local x, y, z = engine.get_character_position()
    if x ~= nil then
        engine.emit_sound(x, y, z, 12.0)
    end
end

function OnScriptReloaded(path)
    define_default_behaviors()
    assign_default_behaviors()
    engine.log('NPC behaviors reloaded from ' .. tostring(path))
end
