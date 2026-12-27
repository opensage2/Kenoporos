-- Kenoporos: Lua Injection Layer
-- Available API: engine_log(msg), engine_apply_damage(id, amt, name), engine_has_status(id, status_id), engine_apply_status(id, status_id, dur, amt), engine_add_stress(id, amt), engine_shift_entity(id, amt), engine_get_hp(id)

function on_round_start(entity_id)
    -- Triggered by the FSM at the start of every combat round
end

function on_entity_death(entity_id)
    -- Triggered when an entity's health drops below 0
end

-- Define custom skill hooks here.
-- Ensure the function name perfectly matches the "script_hook" field in your custom skills.json.
function custom_skill_hook_example(attacker_id, target_id)
    engine_log(">> [ LUA INJECTION ] Custom skill executed.")
end