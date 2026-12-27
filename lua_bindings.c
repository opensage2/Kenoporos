#include <lauxlib.h>
#include <lua.h>
#include <lualib.h>
#include <stdio.h>
#include <string.h>

#include "ecs_globals.h"
#include "ecs_loaders.h"
#include "state_combat.h"

void get_opensage_path(char*, size_t, const char*, const char*);

lua_State* engine_L = NULL;
static int g_lua_call_depth = 0;

void lua_timeout_hook(lua_State* L, lua_Debug* ar);

static void log_lua_err(const char* tag, const char* err) {
    FILE* ef = fopen("errors.log", "a");
    if (ef) {
        fprintf(ef, "[LUA %s] %s\n", tag, err ? err : "unknown error");
        fclose(ef);
    }
}

static int safe_lua_pcall(lua_State* L, int nargs, int nresults) {
    if (g_lua_call_depth == 0) {
        lua_sethook(L, lua_timeout_hook, LUA_MASKCOUNT, 10000);
    }
    g_lua_call_depth++;
    int status = lua_pcall(L, nargs, nresults, 0);
    g_lua_call_depth--;
    if (g_lua_call_depth <= 0) {
        g_lua_call_depth = 0;
        lua_sethook(L, NULL, 0, 0);
    }
    return status;
}

// API WRAPPERS
static int lua_api_log(lua_State* L) {
    const char* msg = luaL_checkstring(L, 1);
    push_event(EVENT_SYS_MSG, -1, -1, 0, msg);
    return 0;
}

void get_lua_stat_delta(int base_val, int mod_val, char* out_buffer, size_t max_len) {
    if (!engine_L) {
        snprintf(out_buffer, max_len, "%d -> %d", base_val, base_val + mod_val);
        return;
    }

    lua_getglobal(engine_L, "format_stat_delta");
    if (lua_isfunction(engine_L, -1)) {
        lua_pushinteger(engine_L, base_val);
        lua_pushinteger(engine_L, mod_val);

        if (safe_lua_pcall(engine_L, 2, 1) == LUA_OK) {
            const char* res = lua_tostring(engine_L, -1);
            if (res) {
                snprintf(out_buffer, max_len, "%s", res);
                lua_pop(engine_L, 1);
                return;
            }
            lua_pop(engine_L, 1);
        } else {
            lua_pop(engine_L, 1);
        }
    } else {
        lua_pop(engine_L, 1);
    }
    snprintf(out_buffer, max_len, "%d -> %d", base_val, base_val + mod_val);
}

static int lua_api_apply_status(lua_State* L) {
    int target_id = luaL_checkinteger(L, 1);
    int status_id = luaL_checkinteger(L, 2);
    int duration = luaL_checkinteger(L, 3);
    int amount = luaL_checkinteger(L, 4);

    if (target_id <= 0 || target_id >= MAX_ENTITIES || status_id <= 0 || status_id >= MAX_STATUSES) return 0;

    c_status_dur[target_id][status_id] = duration;
    c_status_mag[target_id][status_id] += amount;
    return 0;
}

static int lua_api_apply_damage(lua_State* L) {
    int target_id = luaL_checkinteger(L, 1);
    int damage = luaL_checkinteger(L, 2);
    const char* target_name = luaL_checkstring(L, 3);

    if (target_id <= 0 || target_id >= MAX_ENTITIES) return 0;

    apply_damage(target_id, damage, target_name);
    return 0;
}

static int lua_api_has_status(lua_State* L) {
    int entity_id = luaL_checkinteger(L, 1);
    int status_id = luaL_checkinteger(L, 2);

    if (entity_id <= 0 || entity_id >= MAX_ENTITIES || status_id <= 0 || status_id >= MAX_STATUSES) {
        lua_pushboolean(L, 0);
        return 1;
    }

    int has_status = (c_status_dur[entity_id][status_id] > 0) ? 1 : 0;
    lua_pushboolean(L, has_status);
    return 1;
}

void lua_timeout_hook(lua_State* L, lua_Debug* ar) {
    (void)ar;
    luaL_error(L, "Script execution exceeded 10,000 instructions (Infinite loop prevention).");
}

void broadcast_lua_event(const char* event_name, int entity_id) {
    if (!engine_L || !event_name) return;

    // Legacy single-global hook (backwards compatibility)
    lua_getglobal(engine_L, event_name);
    if (lua_isfunction(engine_L, -1)) {
        lua_pushinteger(engine_L, entity_id);
        if (safe_lua_pcall(engine_L, 1, 0) != LUA_OK) {
            log_lua_err(event_name, lua_tostring(engine_L, -1));
            lua_pop(engine_L, 1);
        }
    } else {
        lua_pop(engine_L, 1);
    }

    // Multi-mod listener registry (engine_on)
    lua_getfield(engine_L, LUA_REGISTRYINDEX, "__kenoporos_listeners");
    if (lua_istable(engine_L, -1)) {
        lua_getfield(engine_L, -1, event_name);
        if (lua_istable(engine_L, -1)) {
            int len = (int)lua_rawlen(engine_L, -1);
            for (int i = 1; i <= len; i++) {
                lua_rawgeti(engine_L, -1, i);
                if (lua_isfunction(engine_L, -1)) {
                    lua_pushinteger(engine_L, entity_id);
                    if (safe_lua_pcall(engine_L, 1, 0) != LUA_OK) {
                        log_lua_err(event_name, lua_tostring(engine_L, -1));
                        lua_pop(engine_L, 1);
                    }
                } else {
                    lua_pop(engine_L, 1);
                }
            }
        }
        lua_pop(engine_L, 1);
    }
    lua_pop(engine_L, 1);
}

void broadcast_lua_death(int entity_id, const char* killer_name, int cycle) {
    if (!engine_L) return;

    lua_getglobal(engine_L, "on_entity_death");
    if (lua_isfunction(engine_L, -1)) {
        lua_pushinteger(engine_L, entity_id);
        lua_pushstring(engine_L, killer_name);
        lua_pushinteger(engine_L, cycle);
        if (safe_lua_pcall(engine_L, 3, 0) != LUA_OK) {
            log_lua_err("on_entity_death", lua_tostring(engine_L, -1));
            lua_pop(engine_L, 1);
        }
    } else {
        lua_pop(engine_L, 1);
    }

    lua_getfield(engine_L, LUA_REGISTRYINDEX, "__kenoporos_listeners");
    if (lua_istable(engine_L, -1)) {
        lua_getfield(engine_L, -1, "on_entity_death");
        if (lua_istable(engine_L, -1)) {
            int len = (int)lua_rawlen(engine_L, -1);
            for (int i = 1; i <= len; i++) {
                lua_rawgeti(engine_L, -1, i);
                if (lua_isfunction(engine_L, -1)) {
                    lua_pushinteger(engine_L, entity_id);
                    lua_pushstring(engine_L, killer_name);
                    lua_pushinteger(engine_L, cycle);
                    if (safe_lua_pcall(engine_L, 3, 0) != LUA_OK) {
                        log_lua_err("on_entity_death", lua_tostring(engine_L, -1));
                        lua_pop(engine_L, 1);
                    }
                } else {
                    lua_pop(engine_L, 1);
                }
            }
        }
        lua_pop(engine_L, 1);
    }
    lua_pop(engine_L, 1);
}

int run_lua_filter(const char* hook_name, int a, int b, int c, int default_val) {
    if (!engine_L || !hook_name) return default_val;
    int val = default_val;

    lua_getglobal(engine_L, hook_name);
    if (lua_isfunction(engine_L, -1)) {
        lua_pushinteger(engine_L, a);
        lua_pushinteger(engine_L, b);
        lua_pushinteger(engine_L, c);
        lua_pushinteger(engine_L, val);
        if (safe_lua_pcall(engine_L, 4, 1) == LUA_OK) {
            if (lua_isnumber(engine_L, -1)) val = (int)lua_tointeger(engine_L, -1);
            lua_pop(engine_L, 1);
        } else {
            log_lua_err(hook_name, lua_tostring(engine_L, -1));
            lua_pop(engine_L, 1);
        }
    } else {
        lua_pop(engine_L, 1);
    }

    lua_getfield(engine_L, LUA_REGISTRYINDEX, "__kenoporos_listeners");
    if (lua_istable(engine_L, -1)) {
        lua_getfield(engine_L, -1, hook_name);
        if (lua_istable(engine_L, -1)) {
            int len = (int)lua_rawlen(engine_L, -1);
            for (int i = 1; i <= len; i++) {
                lua_rawgeti(engine_L, -1, i);
                if (lua_isfunction(engine_L, -1)) {
                    lua_pushinteger(engine_L, a);
                    lua_pushinteger(engine_L, b);
                    lua_pushinteger(engine_L, c);
                    lua_pushinteger(engine_L, val);
                    if (safe_lua_pcall(engine_L, 4, 1) == LUA_OK) {
                        if (lua_isnumber(engine_L, -1)) val = (int)lua_tointeger(engine_L, -1);
                        lua_pop(engine_L, 1);
                    } else {
                        log_lua_err(hook_name, lua_tostring(engine_L, -1));
                        lua_pop(engine_L, 1);
                    }
                } else {
                    lua_pop(engine_L, 1);
                }
            }
        }
        lua_pop(engine_L, 1);
    }
    lua_pop(engine_L, 1);
    return val;
}

static int lua_api_add_stress(lua_State* L) {
    int target_id = luaL_checkinteger(L, 1);
    int amount = luaL_checkinteger(L, 2);
    if (target_id <= 0 || target_id >= MAX_ENTITIES) return 0;

    apply_stress(target_id, amount);
    if (c_crew_stress[target_id] < gRules.stress_fervor_min) {
        c_crew_stress[target_id] = gRules.stress_fervor_min;
    }

    char bark[128];
    snprintf(bark, sizeof(bark), ">> Dread altered by %d", amount);
    push_event(EVENT_SYS_MSG, -1, -1, 0, bark);
    return 0;
}

static int lua_api_shift_entity(lua_State* L) {
    int target_id = luaL_checkinteger(L, 1);
    int amount = luaL_checkinteger(L, 2);
    if (target_id > 0 && target_id < MAX_ENTITIES) {
        shift_entity(target_id, amount);
    }
    return 0;
}

static int lua_api_get_hp(lua_State* L) {
    int target_id = luaL_checkinteger(L, 1);
    if (target_id <= 0 || target_id >= MAX_ENTITIES) {
        lua_pushinteger(L, 0);
        return 1;
    }
    lua_pushinteger(L, c_crew_health[target_id]);
    return 1;
}

static int lua_api_append_graveyard(lua_State* L) {
    const char* msg = luaL_checkstring(L, 1);
    char log_path[256];
    get_opensage_path(log_path, sizeof(log_path), "Kenoporos", "graveyard.txt");

    FILE* fp = fopen(log_path, "a");
    if (fp) {
        fprintf(fp, "%s\n", msg);
        fclose(fp);
    }
    return 0;
}

static int lua_api_get_credits(lua_State* L) {
    lua_pushinteger(L, c_credits[0]);
    return 1;
}

static int lua_api_add_credits(lua_State* L) {
    int delta = (int)luaL_checkinteger(L, 1);
    c_credits[0] += delta;
    if (c_credits[0] < 0) c_credits[0] = 0;
    return 0;
}

static int lua_api_get_cargo(lua_State* L) {
    int item_id = (int)luaL_checkinteger(L, 1);
    int is_hq = lua_toboolean(L, 2);
    if (item_id <= 0 || item_id >= MAX_ITEMS) {
        lua_pushinteger(L, 0);
        return 1;
    }
    lua_pushinteger(L, is_hq ? hq_cargo[item_id] : ship_cargo[item_id]);
    return 1;
}

static int lua_api_add_cargo(lua_State* L) {
    int item_id = (int)luaL_checkinteger(L, 1);
    int delta = (int)luaL_checkinteger(L, 2);
    int is_hq = lua_toboolean(L, 3);
    if (item_id <= 0 || item_id >= MAX_ITEMS) return 0;
    int* target = is_hq ? &hq_cargo[item_id] : &ship_cargo[item_id];
    *target += delta;
    if (*target < 0) *target = 0;
    return 0;
}

static int lua_api_get_stock_price(lua_State* L) {
    int eq_id = (int)luaL_checkinteger(L, 1);
    if (eq_id <= 0 || eq_id > loaded_equity_count) {
        lua_pushinteger(L, 0);
        return 1;
    }
    lua_pushinteger(L, eq_price[eq_id]);
    return 1;
}

static int lua_api_shift_stock(lua_State* L) {
    int eq_id = (int)luaL_checkinteger(L, 1);
    int delta = (int)luaL_checkinteger(L, 2);
    if (eq_id <= 0 || eq_id > loaded_equity_count) return 0;
    int prev = eq_price[eq_id];
    eq_price[eq_id] += delta;
    if (eq_price[eq_id] < 5) eq_price[eq_id] = 5;
    if (eq_history) record_candle(eq_history[eq_id], &eq_hist_count[eq_id], prev, eq_price[eq_id]);
    int live_div = (eq_price[eq_id] * eq_yield[eq_id]) / 100;
    if (live_div < 1 && eq_yield[eq_id] > 0) live_div = 1;
    eq_div_per_share[eq_id] = live_div;
    return 0;
}

static int lua_api_get_influence(lua_State* L) {
    int loc_id = (int)luaL_checkinteger(L, 1);
    if (!loc_influence || loc_id <= 0 || loc_id >= MAX_LOCATIONS) {
        lua_pushinteger(L, 0);
        return 1;
    }
    lua_pushinteger(L, loc_influence[loc_id]);
    return 1;
}

static int lua_api_shift_influence(lua_State* L) {
    int loc_id = (int)luaL_checkinteger(L, 1);
    int delta = (int)luaL_checkinteger(L, 2);
    if (!loc_influence || loc_id <= 0 || loc_id >= MAX_LOCATIONS) return 0;
    loc_influence[loc_id] += delta;
    if (loc_influence[loc_id] > 100) loc_influence[loc_id] = 100;
    if (loc_influence[loc_id] < 0) loc_influence[loc_id] = 0;
    return 0;
}

static int lua_api_get_momentum(lua_State* L) {
    lua_pushinteger(L, squad_momentum);
    return 1;
}

static int lua_api_add_momentum(lua_State* L) {
    int delta = (int)luaL_checkinteger(L, 1);
    add_momentum(delta);
    return 0;
}

static int lua_api_get_party(lua_State* L) {
    lua_newtable(L);
    int seen[MAX_COMBAT_SLOTS] = {0};
    int seen_cnt = 0, idx = 1;
    for (int i = 0; i < gRules.combat_slots; i++) {
        int pid = active_party[i];
        if (pid <= 0 || c_crew_active[pid] != 1) continue;
        bool dup = false;
        for (int k = 0; k < seen_cnt; k++) {
            if (seen[k] == pid) {
                dup = true;
                break;
            }
        }
        if (!dup) {
            seen[seen_cnt++] = pid;
            lua_pushinteger(L, pid);
            lua_rawseti(L, -2, idx++);
        }
    }
    return 1;
}

static int lua_api_get_stat(lua_State* L) {
    int id = (int)luaL_checkinteger(L, 1);
    const char* stat = luaL_checkstring(L, 2);
    if (id <= 0 || id >= MAX_ENTITIES) {
        lua_pushinteger(L, 0);
        return 1;
    }

    int val = 0;
    if (strcmp(stat, "hp") == 0)
        val = c_crew_health[id];
    else if (strcmp(stat, "stress") == 0)
        val = c_crew_stress[id];
    else if (strcmp(stat, "spd") == 0)
        val = c_spd[id];
    else if (strcmp(stat, "acc") == 0)
        val = c_acc[id];
    else if (strcmp(stat, "dodge") == 0)
        val = c_dodge[id];
    else if (strcmp(stat, "crit") == 0)
        val = c_crit[id];
    lua_pushinteger(L, val);
    return 1;
}

static int lua_api_mod_stat(lua_State* L) {
    int id = (int)luaL_checkinteger(L, 1);
    const char* stat = luaL_checkstring(L, 2);
    int delta = (int)luaL_checkinteger(L, 3);
    if (id <= 0 || id >= MAX_ENTITIES) return 0;

    bool is_enemy = false;
    for (int e = 0; e < MAX_COMBAT_SLOTS; e++) {
        if (enemy_party[e] == id) is_enemy = true;
    }

    if (strcmp(stat, "hp") == 0) {
        c_crew_health[id] += delta;
        if (c_crew_health[id] < 0) c_crew_health[id] = 0;
        if (!is_enemy) {
            if (c_deaths_door[id] == 1 && c_crew_health[id] > 0) c_deaths_door[id] = 0;
            recalc_hero_stats(id);
            int mhp = get_max_hp(id);
            if (c_crew_health[id] > mhp) c_crew_health[id] = mhp;
        } else if (c_max_hp[id] > 0 && c_crew_health[id] > c_max_hp[id]) {
            c_crew_health[id] = c_max_hp[id];
        }
    } else if (strcmp(stat, "stress") == 0) {
        c_crew_stress[id] += delta;
        if (c_crew_stress[id] < gRules.stress_fervor_min) c_crew_stress[id] = gRules.stress_fervor_min;
    } else if (is_enemy) {
        if (strcmp(stat, "spd") == 0)
            c_spd[id] += delta;
        else if (strcmp(stat, "acc") == 0)
            c_acc[id] += delta;
        else if (strcmp(stat, "dodge") == 0)
            c_dodge[id] += delta;
        else if (strcmp(stat, "crit") == 0)
            c_crit[id] += delta;
    } else {
        if (strcmp(stat, "spd") == 0)
            c_perm_spd[id] += delta;
        else if (strcmp(stat, "acc") == 0)
            c_perm_acc[id] += delta;
        else if (strcmp(stat, "dodge") == 0)
            c_perm_dodge[id] += delta;
        else if (strcmp(stat, "crit") == 0)
            c_perm_crit[id] += delta;
        recalc_hero_stats(id);
    }
    return 0;
}

static int lua_api_set_quirk(lua_State* L) {
    int id = (int)luaL_checkinteger(L, 1);
    int is_pos = lua_toboolean(L, 2);
    int quirk_id = (int)luaL_checkinteger(L, 3);
    if (id <= 0 || id >= MAX_ENTITIES) return 0;

    if (is_pos) {
        if (quirk_id >= 0 && quirk_id < MAX_POS_QUIRKS) c_crew_quirk_pos[id] = quirk_id;
    } else {
        if (quirk_id >= 0 && quirk_id < MAX_NEG_QUIRKS) c_crew_quirk_neg[id] = quirk_id;
    }
    bool is_en = false;
    for (int e = 0; e < MAX_COMBAT_SLOTS; e++)
        if (enemy_party[e] == id) is_en = true;
    if (!is_en) recalc_hero_stats(id);
    return 0;
}

static int lua_api_get_rule(lua_State* L) {
    const char* key = luaL_checkstring(L, 1);
    if (strcmp(key, "heart_attack") == 0)
        lua_pushinteger(L, gRules.stress_heart_attack);
    else if (strcmp(key, "resolve_thresh") == 0)
        lua_pushinteger(L, gRules.stress_threshold_cascade);
    else if (strcmp(key, "fervor_min") == 0)
        lua_pushinteger(L, gRules.stress_fervor_min);
    else if (strcmp(key, "impetus_cost") == 0)
        lua_pushinteger(L, gRules.impetus_momentum_cost);
    else if (strcmp(key, "crit_mult") == 0)
        lua_pushnumber(L, gRules.crit_dmg_mult);
    else if (strcmp(key, "mutilation_pct") == 0)
        lua_pushinteger(L, gRules.mutilation_chance_pct);
    else if (strcmp(key, "retreat_pct") == 0)
        lua_pushinteger(L, gRules.retreat_chance_pct);
    else if (strcmp(key, "recruit_cost") == 0)
        lua_pushinteger(L, gRules.recruit_cost);
    else if (strcmp(key, "heal_cost") == 0)
        lua_pushinteger(L, gRules.roster_heal_cost);
    else
        lua_pushnil(L);
    return 1;
}

static int lua_api_set_rule(lua_State* L) {
    const char* key = luaL_checkstring(L, 1);
    if (strcmp(key, "heart_attack") == 0)
        gRules.stress_heart_attack = (int)luaL_checkinteger(L, 2);
    else if (strcmp(key, "resolve_thresh") == 0)
        gRules.stress_threshold_cascade = (int)luaL_checkinteger(L, 2);
    else if (strcmp(key, "fervor_min") == 0)
        gRules.stress_fervor_min = (int)luaL_checkinteger(L, 2);
    else if (strcmp(key, "impetus_cost") == 0)
        gRules.impetus_momentum_cost = (int)luaL_checkinteger(L, 2);
    else if (strcmp(key, "crit_mult") == 0)
        gRules.crit_dmg_mult = (float)luaL_checknumber(L, 2);
    else if (strcmp(key, "mutilation_pct") == 0)
        gRules.mutilation_chance_pct = (int)luaL_checkinteger(L, 2);
    else if (strcmp(key, "retreat_pct") == 0)
        gRules.retreat_chance_pct = (int)luaL_checkinteger(L, 2);
    else if (strcmp(key, "recruit_cost") == 0)
        gRules.recruit_cost = (int)luaL_checkinteger(L, 2);
    else if (strcmp(key, "heal_cost") == 0)
        gRules.roster_heal_cost = (int)luaL_checkinteger(L, 2);
    return 0;
}

static int lua_api_on(lua_State* L) {
    const char* event_name = luaL_checkstring(L, 1);
    luaL_checktype(L, 2, LUA_TFUNCTION);

    lua_getfield(L, LUA_REGISTRYINDEX, "__kenoporos_listeners");
    if (!lua_istable(L, -1)) {
        lua_pop(L, 1);
        lua_newtable(L);
        lua_pushvalue(L, -1);
        lua_setfield(L, LUA_REGISTRYINDEX, "__kenoporos_listeners");
    }

    lua_getfield(L, -1, event_name);
    if (!lua_istable(L, -1)) {
        lua_pop(L, 1);
        lua_newtable(L);
        lua_pushvalue(L, -1);
        lua_setfield(L, -3, event_name);
    }

    int len = (int)lua_rawlen(L, -1);
    lua_pushvalue(L, 2);
    lua_rawseti(L, -2, len + 1);
    lua_pop(L, 2);
    return 0;
}

static int lua_api_get_enemies(lua_State* L) {
    lua_newtable(L);
    int seen[MAX_COMBAT_SLOTS] = {0};
    int seen_cnt = 0, idx = 1;
    for (int i = 0; i < gRules.combat_slots; i++) {
        int eid = enemy_party[i];
        if (eid <= 0 || c_crew_health[eid] <= 0 || c_is_wreckage[eid] == 1) continue;
        bool dup = false;
        for (int k = 0; k < seen_cnt; k++)
            if (seen[k] == eid) dup = true;
        if (!dup) {
            seen[seen_cnt++] = eid;
            lua_pushinteger(L, eid);
            lua_rawseti(L, -2, idx++);
        }
    }
    return 1;
}

static int lua_api_get_shares(lua_State* L) {
    int eq_id = (int)luaL_checkinteger(L, 1);
    if (eq_id <= 0 || eq_id > loaded_equity_count) {
        lua_pushinteger(L, 0);
        return 1;
    }
    lua_pushinteger(L, eq_shares_owned[eq_id]);
    return 1;
}

static int lua_api_get_class(lua_State* L) {
    int id = (int)luaL_checkinteger(L, 1);
    if (id <= 0 || id >= MAX_ENTITIES) {
        lua_pushinteger(L, 0);
        return 1;
    }
    lua_pushinteger(L, c_crew_faction[id]);
    return 1;
}

static int lua_api_get_location(lua_State* L) {
    lua_pushinteger(L, active_quest.location_id);
    return 1;
}

static int lua_api_get_turn(lua_State* L) {
    lua_pushinteger(L, current_turn_number);
    return 1;
}

static int lua_api_get_var(lua_State* L) {
    const char* key = luaL_checkstring(L, 1);
    const char* val = get_mod_var(key);
    if (val)
        lua_pushstring(L, val);
    else
        lua_pushnil(L);
    return 1;
}

static int lua_api_set_var(lua_State* L) {
    const char* key = luaL_checkstring(L, 1);
    if (lua_isnoneornil(L, 2)) {
        set_mod_var(key, NULL);
    } else if (lua_isboolean(L, 2)) {
        set_mod_var(key, lua_toboolean(L, 2) ? "1" : "0");
    } else {
        const char* val = lua_tostring(L, 2);
        if (val) set_mod_var(key, val);
    }
    return 0;
}

static int lua_api_register_hq_action(lua_State* L) {
    const char* id = luaL_checkstring(L, 1);
    const char* label = luaL_checkstring(L, 2);
    const char* cb = luaL_checkstring(L, 3);
    register_mod_hq_action(id, label, cb);
    return 0;
}

static int lua_api_spawn_hero(lua_State* L) {
    int class_id = (int)luaL_checkinteger(L, 1);
    if (class_id <= 0 || class_id >= MAX_CLASSES || blueprint_names[class_id][0] == '\0') {
        lua_pushinteger(L, -1);
        return 1;
    }
    int id = -1;
    for (int i = 1; i < MAX_ENTITIES; i++) {
        if (c_crew_active[i] == 0 && c_entity_active[i] == 0 && c_is_wreckage[i] == 0) {
            id = i;
            break;
        }
    }
    if (id == -1) {
        lua_pushinteger(L, -1);
        return 1;
    }
    clear_entity_slot(id);
    for (int j = 0; j < MAX_ENTITIES; j++) {
        c_affinity[id][j] = 0;
        c_affinity[j][id] = 0;
    }
    for (int p = 0; p < MAX_COMBAT_SLOTS; p++) {
        if (active_party[p] == id) active_party[p] = -1;
    }
    c_crew_active[id] = 1;
    c_crew_faction[id] = class_id;
    generate_indenture_name(id);
    c_crew_stress[id] = 0;
    c_min_dmg[id] = blueprint_min_dmg[class_id];
    c_max_dmg[id] = blueprint_max_dmg[class_id];
    c_db_resist[id] = blueprint_db_resist[class_id];
    c_res_breach[id] = blueprint_res_breach[class_id];
    c_res_plasma[id] = blueprint_res_plasma[class_id];
    c_res_stun[id] = blueprint_res_stun[class_id];
    c_res_move[id] = blueprint_res_move[class_id];
    c_res_bleed[id] = blueprint_res_bleed[class_id];
    c_res_blight[id] = blueprint_res_blight[class_id];
    c_res_debuff[id] = blueprint_res_debuff[class_id];
    c_deaths_door[id] = 0;
    c_virtue_chance[id] = 25;
    for (int s = 0; s < gRules.skills_per_unit; s++) c_skills[id][s] = blueprint_skills[class_id][s];
    recalc_hero_stats(id);
    c_crew_health[id] = get_max_hp(id);
    int req_sz = (blueprint_size_slots && blueprint_size_slots[class_id] > 0) ? blueprint_size_slots[class_id] : 1;
    for (int p = 0; p <= gRules.combat_slots - req_sz; p++) {
        bool free_ok = true;
        for (int k = 0; k < req_sz; k++)
            if (active_party[p + k] != -1) free_ok = false;
        if (free_ok) {
            for (int k = 0; k < req_sz; k++) active_party[p + k] = id;
            break;
        }
    }
    lua_pushinteger(L, id);
    return 1;
}

static int lua_api_set_skill(lua_State* L) {
    int id = (int)luaL_checkinteger(L, 1);
    int slot = (int)luaL_checkinteger(L, 2);
    int sk = (int)luaL_checkinteger(L, 3);
    if (id > 0 && id < MAX_ENTITIES && slot >= 0 && slot < MAX_UNIT_SKILLS && sk >= 0 && sk < MAX_SKILLS) {
        c_skills[id][slot] = sk;
    }
    return 0;
}

static int lua_api_give_relic(lua_State* L) {
    int rid = (int)luaL_checkinteger(L, 1);
    int qty = (int)luaL_optinteger(L, 2, 1);
    if (inventory_reliquaries && rid > 0 && rid < MAX_RELIQUARIES) {
        inventory_reliquaries[rid] += qty;
        if (inventory_reliquaries[rid] < 0) inventory_reliquaries[rid] = 0;
    }
    return 0;
}

static int lua_api_trigger_mandate(lua_State* L) {
    int mid = (int)luaL_checkinteger(L, 1);
    int dur = (int)luaL_optinteger(L, 2, 4);
    if (active_mandate_timers && mid >= 0 && mid < MAX_MANDATES) {
        active_mandate_timers[mid] = dur;
    }
    return 0;
}

static int lua_api_trigger_victory(lua_State* L) {
    const char* msg = luaL_checkstring(L, 1);
    trigger_custom_victory(msg);
    return 0;
}

static int lua_api_trigger_game_over(lua_State* L) {
    const char* msg = luaL_checkstring(L, 1);
    trigger_game_over(msg);
    return 0;
}

static int lua_api_get_string(lua_State* L) {
    const char* key = luaL_checkstring(L, 1);
    const char* fb = luaL_optstring(L, 2, key);
    lua_pushstring(L, T(key, fb));
    return 1;
}

static int lua_api_open_menu(lua_State* L) {
    const char* title = luaL_checkstring(L, 1);
    const char* body = luaL_optstring(L, 2, "");
    luaL_checktype(L, 3, LUA_TTABLE);
    const char* cb = luaL_checkstring(L, 4);

    snprintf(gModModal.title, sizeof(gModModal.title), "%s", title);
    snprintf(gModModal.body, sizeof(gModModal.body), "%s", body);
    snprintf(gModModal.lua_callback, sizeof(gModModal.lua_callback), "%s", cb);

    int len = (int)lua_rawlen(L, 3);
    gModModal.option_count = 0;
    for (int i = 1; i <= len && gModModal.option_count < MAX_MOD_MODAL_OPTS; i++) {
        lua_rawgeti(L, 3, i);
        if (lua_isstring(L, -1)) {
            snprintf(gModModal.options[gModModal.option_count++], 64, "%s", lua_tostring(L, -1));
        }
        lua_pop(L, 1);
    }
    current_hq_state = HQ_MOD_MODAL;
    return 0;
}

static void lua_get_str_field(lua_State* L, int tbl_idx, const char* key, char* dest, size_t max_len, const char* def) {
    lua_getfield(L, tbl_idx, key);
    if (lua_isstring(L, -1)) {
        snprintf(dest, max_len, "%s", lua_tostring(L, -1));
    } else if (def) {
        snprintf(dest, max_len, "%s", def);
    } else {
        dest[0] = '\0';
    }
    lua_pop(L, 1);
}

static int lua_api_open_window(lua_State* L) {
    if (lua_isstring(L, 1)) {
        lua_pushboolean(L, open_data_window(lua_tostring(L, 1)) ? 1 : 0);
        return 1;
    }
    luaL_checktype(L, 1, LUA_TTABLE);

    bool was_open = gModWindow.is_open;
    char prev_title[64];
    snprintf(prev_title, sizeof(prev_title), "%s", gModWindow.title);
    int prev_cursor = gModWindow.cursor;
    int prev_scroll = gModWindow.scroll;

    memset(&gModWindow, 0, sizeof(gModWindow));
    gModWindow.width = 60;
    gModWindow.closable = true;

    lua_get_str_field(L, 1, "title", gModWindow.title, sizeof(gModWindow.title), "WINDOW");
    lua_get_str_field(L, 1, "footer", gModWindow.footer, sizeof(gModWindow.footer), "");
    lua_get_str_field(L, 1, "on_select", gModWindow.on_select, sizeof(gModWindow.on_select), "");
    lua_get_str_field(L, 1, "on_lr", gModWindow.on_lr, sizeof(gModWindow.on_lr), "");
    lua_get_str_field(L, 1, "on_close", gModWindow.on_close, sizeof(gModWindow.on_close), "");

    lua_getfield(L, 1, "width");
    if (lua_isnumber(L, -1)) gModWindow.width = (int)lua_tointeger(L, -1);
    lua_pop(L, 1);

    lua_getfield(L, 1, "critical");
    if (!lua_isnil(L, -1)) gModWindow.is_critical = lua_toboolean(L, -1) != 0;
    lua_pop(L, 1);

    lua_getfield(L, 1, "closable");
    if (!lua_isnil(L, -1)) gModWindow.closable = lua_toboolean(L, -1) != 0;
    lua_pop(L, 1);

    lua_getfield(L, 1, "lines");
    if (lua_istable(L, -1)) {
        int len = (int)lua_rawlen(L, -1);
        for (int i = 1; i <= len && gModWindow.line_count < MAX_MOD_WIN_LINES; i++) {
            lua_rawgeti(L, -1, i);
            if (lua_isstring(L, -1)) {
                snprintf(gModWindow.lines[gModWindow.line_count++], 256, "%s", lua_tostring(L, -1));
            }
            lua_pop(L, 1);
        }
    }
    lua_pop(L, 1);

    lua_getfield(L, 1, "options");
    if (lua_istable(L, -1)) {
        int len = (int)lua_rawlen(L, -1);
        for (int i = 1; i <= len && gModWindow.option_count < MAX_MOD_WIN_OPTS; i++) {
            lua_rawgeti(L, -1, i);
            ModWindowOpt* dst = &gModWindow.options[gModWindow.option_count];
            if (lua_isstring(L, -1)) {
                snprintf(dst->label, sizeof(dst->label), "%s", lua_tostring(L, -1));
                gModWindow.option_count++;
            } else if (lua_istable(L, -1)) {
                int opt_idx = lua_gettop(L);
                lua_get_str_field(L, opt_idx, "label", dst->label, sizeof(dst->label), "Option");
                lua_get_str_field(L, opt_idx, "next_window", dst->next_window, sizeof(dst->next_window), "");
                lua_get_str_field(L, opt_idx, "lua_callback", dst->lua_callback, sizeof(dst->lua_callback), "");
                lua_getfield(L, opt_idx, "disabled");
                dst->disabled = lua_toboolean(L, -1) != 0;
                lua_pop(L, 1);
                gModWindow.option_count++;
            }
            lua_pop(L, 1);
        }
    }
    lua_pop(L, 1);

    if (was_open && strcmp(prev_title, gModWindow.title) == 0 && gModWindow.option_count > 0) {
        gModWindow.cursor = (prev_cursor < gModWindow.option_count) ? prev_cursor : (gModWindow.option_count - 1);
        gModWindow.scroll = (prev_scroll <= gModWindow.cursor) ? prev_scroll : gModWindow.cursor;
    }

    gModWindow.is_open = true;
    lua_pushboolean(L, 1);
    return 1;
}

static int lua_api_close_window(lua_State* L) {
    (void)L;
    gModWindow.is_open = false;
    return 0;
}

// ENGINE INITIALIZATION
void init_scripting_engine() {
    clear_mod_hq_actions();
    engine_L = luaL_newstate();

    g_lua_call_depth = 0;

    luaL_requiref(engine_L, "_G", luaopen_base, 1);
    lua_pop(engine_L, 1);

    const char* unsafe_funcs[] = {"dofile", "load", "loadfile", "os", "io", "package", NULL};
    for (int i = 0; unsafe_funcs[i] != NULL; i++) {
        lua_pushnil(engine_L);
        lua_setglobal(engine_L, unsafe_funcs[i]);
    }

    luaL_requiref(engine_L, "math", luaopen_math, 1);
    lua_pop(engine_L, 1);

    luaL_requiref(engine_L, "string", luaopen_string, 1);
    lua_pop(engine_L, 1);

    luaL_requiref(engine_L, "table", luaopen_table, 1);
    lua_pop(engine_L, 1);

    lua_register(engine_L, "engine_log", lua_api_log);
    lua_register(engine_L, "engine_apply_damage", lua_api_apply_damage);
    lua_register(engine_L, "engine_has_status", lua_api_has_status);
    lua_register(engine_L, "engine_apply_status", lua_api_apply_status);
    lua_register(engine_L, "engine_add_stress", lua_api_add_stress);
    lua_register(engine_L, "engine_shift_entity", lua_api_shift_entity);
    lua_register(engine_L, "engine_get_hp", lua_api_get_hp);
    lua_register(engine_L, "engine_append_graveyard", lua_api_append_graveyard);
    lua_register(engine_L, "engine_get_credits", lua_api_get_credits);
    lua_register(engine_L, "engine_add_credits", lua_api_add_credits);
    lua_register(engine_L, "engine_get_cargo", lua_api_get_cargo);
    lua_register(engine_L, "engine_add_cargo", lua_api_add_cargo);
    lua_register(engine_L, "engine_get_stock_price", lua_api_get_stock_price);
    lua_register(engine_L, "engine_shift_stock", lua_api_shift_stock);
    lua_register(engine_L, "engine_get_influence", lua_api_get_influence);
    lua_register(engine_L, "engine_shift_influence", lua_api_shift_influence);
    lua_register(engine_L, "engine_get_momentum", lua_api_get_momentum);
    lua_register(engine_L, "engine_add_momentum", lua_api_add_momentum);
    lua_register(engine_L, "engine_get_party", lua_api_get_party);
    lua_register(engine_L, "engine_get_stat", lua_api_get_stat);
    lua_register(engine_L, "engine_mod_stat", lua_api_mod_stat);
    lua_register(engine_L, "engine_set_quirk", lua_api_set_quirk);
    lua_register(engine_L, "engine_get_rule", lua_api_get_rule);
    lua_register(engine_L, "engine_set_rule", lua_api_set_rule);
    lua_register(engine_L, "engine_on", lua_api_on);
    lua_register(engine_L, "engine_get_enemies", lua_api_get_enemies);
    lua_register(engine_L, "engine_get_shares", lua_api_get_shares);
    lua_register(engine_L, "engine_get_class", lua_api_get_class);
    lua_register(engine_L, "engine_get_location", lua_api_get_location);
    lua_register(engine_L, "engine_get_turn", lua_api_get_turn);
    lua_register(engine_L, "engine_get_var", lua_api_get_var);
    lua_register(engine_L, "engine_set_var", lua_api_set_var);
    lua_register(engine_L, "engine_register_hq_action", lua_api_register_hq_action);
    lua_register(engine_L, "engine_spawn_hero", lua_api_spawn_hero);
    lua_register(engine_L, "engine_set_skill", lua_api_set_skill);
    lua_register(engine_L, "engine_give_relic", lua_api_give_relic);
    lua_register(engine_L, "engine_trigger_mandate", lua_api_trigger_mandate);
    lua_register(engine_L, "engine_trigger_victory", lua_api_trigger_victory);
    lua_register(engine_L, "engine_trigger_game_over", lua_api_trigger_game_over);
    lua_register(engine_L, "engine_get_string", lua_api_get_string);
    lua_register(engine_L, "engine_open_menu", lua_api_open_menu);
    lua_register(engine_L, "engine_open_window", lua_api_open_window);
    lua_register(engine_L, "engine_close_window", lua_api_close_window);

    for (int i = 0; i < path_scripts_count; i++) {
        lua_sethook(engine_L, lua_timeout_hook, LUA_MASKCOUNT, 50000);
        int status = luaL_dofile(engine_L, path_scripts[i]);
        lua_sethook(engine_L, NULL, 0, 0);
        if (status != LUA_OK) {
            log_lua_err(path_scripts[i], lua_tostring(engine_L, -1));
            lua_pop(engine_L, 1);
        }
    }
}

int execute_script_hook(const char* hook_name, int attacker_id, int target_id) {
    if (!engine_L || strlen(hook_name) == 0) return 0;

    lua_getglobal(engine_L, hook_name);
    if (lua_isfunction(engine_L, -1)) {
        lua_pushinteger(engine_L, attacker_id);
        lua_pushinteger(engine_L, target_id);
        if (safe_lua_pcall(engine_L, 2, 0) != LUA_OK) {
            log_lua_err(hook_name, lua_tostring(engine_L, -1));
            lua_pop(engine_L, 1);
        }
        return 1;
    }

    lua_pop(engine_L, 1);
    return 0;
}

void render_lua_panel(const char* hook_name, int x, int y, int max_h) {
    if (!engine_L || !hook_name || hook_name[0] == '\0') return;

    lua_getglobal(engine_L, hook_name);
    if (lua_isfunction(engine_L, -1)) {
        if (safe_lua_pcall(engine_L, 0, 1) == LUA_OK) {
            if (lua_istable(engine_L, -1)) {
                int len = (int)lua_rawlen(engine_L, -1);
                for (int i = 1; i <= len && (i - 1) < max_h; i++) {
                    lua_rawgeti(engine_L, -1, i);
                    if (lua_isstring(engine_L, -1)) {
                        printf("\033[%d;%dH%s\033[0m", y + (i - 1), x, lua_tostring(engine_L, -1));
                    }
                    lua_pop(engine_L, 1);
                }
            }
            lua_pop(engine_L, 1);
        } else {
            printf("\033[%d;%dH\033[31m[LUA ERR]\033[0m", y, x);
            lua_pop(engine_L, 1);
        }
    } else {
        lua_pop(engine_L, 1);
    }
}

void shutdown_scripting_engine() {
    if (engine_L) {
        lua_close(engine_L);
        engine_L = NULL;
    }
}