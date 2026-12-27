#include "state_combat.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "audio_engine.h"
#include "ecs_globals.h"
#include "state_hq.h"
#include "state_nav.h"

static int impetus_surge_actor = -1;
static int retreat_fails = 0;
static bool g_last_attack_hit = false;
int camp_actions_remaining = 0;
int dragoon_charged[MAX_ENTITIES] = {0};
static int dd_checks_taken[MAX_ENTITIES] = {0};
int boss_enraged[MAX_ENTITIES] = {0};
int objective_fight_active = 0;
int objective_haul_pending = 0;
static bool g_in_aoe_followup = false;
static bool g_in_aoe_attack = false;
static bool g_aoe_self_applied = false;

static bool is_entity_stunned(int id);
static bool is_dup_in_party(const int* party, int idx, int id) {
    for (int k = 0; k < idx; k++) {
        if (party[k] == id) return true;
    }
    return false;
}
static void apply_skill_cooldown(int actor_id, int skill_id) {
    for (int s = 0; s < gRules.skills_per_unit; s++) {
        if (c_skills[actor_id][s] == skill_id) {
            if (skill_cooldown[skill_id] > 0) c_skill_cd[actor_id][s] = skill_cooldown[skill_id];
            break;
        }
    }
}

int get_dragoon_charged(int id) { return (id > 0 && id < MAX_ENTITIES) ? dragoon_charged[id] : 0; }

static bool is_boss_blueprint(int e) { return (e > 0 && e < MAX_ENEMIES && e_bp_tier[e] == 3 && e_bp_actions[e] >= 2); }

static int count_active_patents(void) {
    int cnt = 0;
    if (!eq_patent_type || !eq_patent_shares || !eq_shares_owned) return 0;
    for (int i = 1; i <= loaded_equity_count; i++) {
        if (eq_patent_type[i] > 0 && eq_patent_shares[i] > 0 && eq_shares_owned[i] >= eq_patent_shares[i]) cnt++;
    }
    return cnt;
}

static void add_telemetry(int delta) {
    if (delta <= 0) return;
    int ctrl_eq = get_sector_controlling_equity(active_quest.location_id);
    if (ctrl_eq <= 0 || expedition_telemetry >= 100) return;
    expedition_telemetry += delta;
    if (expedition_telemetry >= 100) {
        expedition_telemetry = 100;
        char bark[192];
        snprintf(bark, sizeof(bark),
                 ANSI_COLOR_GREEN ">> [ OUTLOOK READY ] 100/100 Telemetry for [%s]! Extract to unlock BUY/HOLD/SELL outlook." ANSI_COLOR_RESET,
                 eq_ticker[ctrl_eq]);
        audio_play_sfx("outlook_ready");
        push_event(EVENT_SYS_MSG, -1, -1, 0, bark);
    }
}

static void remove_enemy_from_party(int target_id) {
    for (int e = 0; e < gRules.combat_slots; e++) {
        if (enemy_party[e] == target_id) enemy_party[e] = -1;
    }
    compact_party_slots(enemy_party);
}

static void remove_hero_from_party(int target_id) {
    for (int p = 0; p < gRules.combat_slots; p++) {
        if (active_party[p] == target_id) active_party[p] = -1;
    }
    compact_party_slots(active_party);
}

void apply_damage(int target_id, int damage, const char* target_name) {
    if (target_id <= 0 || target_id >= MAX_ENTITIES || damage <= 0 || c_crew_health[target_id] < 0) return;
    if (c_crew_health[target_id] == 0 && c_deaths_door[target_id] == 1) {
        int roll = rand() % 100;
        int eff_db = c_db_resist[target_id] - (dd_checks_taken[target_id] * 15);
        if (c_crew_faction[target_id] == 11 && (c_crew_stress[target_id] >= 50 || c_is_canonized[target_id] == 1)) {
            eff_db += 15;
        }
        if (eff_db > 75) eff_db = 75;
        if (eff_db < 10) eff_db = 10;

        if (roll < eff_db) {
            dd_checks_taken[target_id]++;
            push_event(EVENT_SYS_MSG, -1, -1, 0, ANSI_COLOR_YELLOW "[ LAST STAND ] They violently refuse to fall!" ANSI_COLOR_RESET);
            roll_for_mutilation(target_id, target_name);
        } else {
            char death_bark[128];
            audio_play_sfx("combat_death");
            snprintf(death_bark, sizeof(death_bark), ANSI_COLOR_RED "[ FATAL BLOW ] %s has been slain!" ANSI_COLOR_RESET, target_name);
            push_event(EVENT_SYS_MSG, -1, -1, 0, death_bark);

            if (c_eq_slot1[target_id] != 0 || c_eq_slot2[target_id] != 0) {
                int salv = gRules.salvage_item_id;
                if (salv > 0 && salv < MAX_ITEMS) {
                    ship_cargo[salv] += 2;
                    char bark[256];
                    snprintf(bark, sizeof(bark),
                             ANSI_COLOR_YELLOW ">> Their Archotech gear shatters into %s! Extrication required to secure it." ANSI_COLOR_RESET,
                             item_name[salv]);
                    push_event(EVENT_SYS_MSG, -1, -1, 0, bark);
                }
            }

            c_eq_slot1[target_id] = 0;
            c_eq_slot2[target_id] = 0;
            c_eq_slot1_xp[target_id] = 0;
            c_eq_slot2_xp[target_id] = 0;

            bool is_excommunicated = false;
            for (int s = 1; s <= loaded_status_count; s++) {
                if (c_status_dur[target_id][s] > 0 && stat_excommunicated[s] == 1) is_excommunicated = true;
            }

            c_deaths_door[target_id] = 0;
            c_is_wreckage[target_id] = 1;
            c_crew_health[target_id] = (e_bp_hp && e_bp_hp[0] > 0) ? e_bp_hp[0] : 15;
            c_dodge[target_id] = e_bp_dodge ? e_bp_dodge[0] : -50;
            c_res_breach[target_id] = 0;
            c_res_plasma[target_id] = 0;
            c_stealth_dur[target_id] = 0;
            c_guard_dur[target_id] = 0;
            c_guarded_by[target_id] = -1;
            c_token_vuln[target_id] = 0;
            c_token_blind[target_id] = 0;
            c_token_combo[target_id] = 0;
            c_token_block[target_id] = 0;
            for (int s = 1; s < MAX_STATUSES; s++) {
                c_status_dur[target_id][s] = 0;
                c_status_mag[target_id][s] = 0;
            }

            extern void broadcast_lua_death(int entity_id, const char* killer_name, int cycle);
            broadcast_lua_death(target_id, target_name, global_debt_cycle);

            if (c_crew_dynasty[target_id] > 0) {
                if (!is_excommunicated) {
                    int d_id = c_crew_dynasty[target_id];
                    int hops = 0;
                    while (dyn_merged_with && d_id > 0 && d_id < MAX_DYNASTIES && dyn_merged_with[d_id] > 0 &&
                           dyn_merged_with[d_id] < MAX_DYNASTIES && hops++ < MAX_DYNASTIES) {
                        d_id = dyn_merged_with[d_id];
                    }
                    dyn_relation[d_id] -= 40;
                    char bark[128];
                    snprintf(bark, sizeof(bark), ANSI_COLOR_RED "[ DYNASTY FEUD ]" ANSI_COLOR_RESET " A Scion of %s has died! Relations plummet!",
                             dyn_name[d_id]);
                    push_event(EVENT_SYS_MSG, -1, -1, 0, bark);
                } else {
                    push_event(EVENT_SYS_MSG, -1, -1, 0, "[ COVER-UP ] The Scion was excommunicated. Their House disavows their death.");
                }
            }
        }
        return;
    }

    int excess = damage - c_crew_health[target_id];
    c_crew_health[target_id] -= damage;

    if (c_crew_health[target_id] <= 0) {
        c_crew_health[target_id] = 0;

        bool is_player = false;
        for (int p = 0; p < MAX_COMBAT_SLOTS; p++) {
            if (active_party[p] == target_id) is_player = true;
        }

        if (is_player) {
            if (c_is_wreckage[target_id] == 1) {
                c_crew_health[target_id] = -1;
                c_is_wreckage[target_id] = 0;
                c_crew_active[target_id] = 0;
                for (int j = 0; j < MAX_ENTITIES; j++) {
                    c_affinity[target_id][j] = 0;
                    c_affinity[j][target_id] = 0;
                }
                remove_hero_from_party(target_id);
                audio_play_sfx("wreck_shatter");
                push_event(EVENT_SYS_MSG, -1, -1, 0,
                           ANSI_COLOR_RED "[ REMAINS SHATTERED ] The corpse is pulverized — the Vanguard collapses forward!" ANSI_COLOR_RESET);
                return;
            }
            c_deaths_door[target_id] = 1;
            recalc_hero_stats(target_id);
            add_momentum(-15);

            apply_stress(target_id, gRules.stress_deaths_door_penalty);

            push_event(EVENT_SYS_MSG, -1, -1, 0,
                       ANSI_COLOR_RED "[ CRITICAL TRAUMA ] 0 HP! Entering Death-Rattle — any further blow risks instant death!" ANSI_COLOR_RESET);
        } else {
            if (c_is_wreckage[target_id] == 1) {
                c_crew_health[target_id] = -1;
                c_is_wreckage[target_id] = 0;
                c_crew_active[target_id] = 0;
                c_entity_active[target_id] = 0;
                remove_enemy_from_party(target_id);
                add_momentum(5);
                c_credits[0] += 15;
                audio_play_sfx("wreck_shatter");
                push_event(EVENT_SYS_MSG, -1, -1, 0, ANSI_COLOR_YELLOW "[ SALVAGED ] Wreckage shattered (+5 Momentum, +15 cr)!" ANSI_COLOR_RESET);
            } else {
                bool is_enemy = false;
                for (int e = 0; e < MAX_COMBAT_SLOTS; e++) {
                    if (enemy_party[e] == target_id) is_enemy = true;
                }

                if (is_enemy) {
                    add_momentum(15);
                    if (impetus_surge_actor != -1) {
                        add_momentum(15);
                        impetus_surge_actor = -1;
                        push_event(EVENT_SYS_MSG, -1, -1, 0, ANSI_COLOR_YELLOW ">> [ MOMENTUM REFUND ] Impetus kill! +15 Momentum." ANSI_COLOR_RESET);
                    }
                } else {
                    add_momentum(-25);
                }

                c_is_wreckage[target_id] = 1;
                c_crew_faction[target_id] = 0;

                c_actions[target_id] = 0;
                c_dodge[target_id] = e_bp_dodge ? e_bp_dodge[0] : 0;
                c_res_breach[target_id] = e_bp_res_breach ? e_bp_res_breach[0] : 0;
                c_res_plasma[target_id] = e_bp_res_plasma ? e_bp_res_plasma[0] : 0;
                c_stealth_dur[target_id] = 0;
                c_guard_dur[target_id] = 0;
                c_guarded_by[target_id] = -1;
                c_token_vuln[target_id] = 0;
                c_token_blind[target_id] = 0;
                c_token_combo[target_id] = 0;
                c_token_block[target_id] = 0;
                for (int s = 1; s < MAX_STATUSES; s++) {
                    c_status_dur[target_id][s] = 0;
                    c_status_mag[target_id][s] = 0;
                }
                for (int s = 0; s < MAX_UNIT_SKILLS; s++) c_skills[target_id][s] = 0;

                int remaining = e_bp_hp[0] - excess;
                if (remaining <= 0) {
                    c_crew_health[target_id] = -1;
                    c_is_wreckage[target_id] = 0;
                    c_crew_active[target_id] = 0;
                    c_entity_active[target_id] = 0;
                    remove_enemy_from_party(target_id);
                    audio_play_sfx("wreck_shatter");
                    push_event(EVENT_SYS_MSG, -1, -1, 0, ANSI_COLOR_RED "[ OBLITERATED ]" ANSI_COLOR_RESET " Reduced to mist!");
                } else {
                    c_crew_health[target_id] = remaining;
                    push_event(EVENT_SYS_MSG, -1, -1, 0, ANSI_COLOR_YELLOW "[ DESTROYED ]" ANSI_COLOR_RESET " Shattered into wreckage.");
                }
            }
        }
    }
}

void apply_stress(int id, int amount) {
    if (id <= 0 || id >= MAX_ENTITIES || c_crew_health[id] < 0) return;
    if (amount > 0 && c_crew_quirk_neg[id] > 0 && quirk_neg_stress_mult[c_crew_quirk_neg[id]] > 1) {
        amount *= quirk_neg_stress_mult[c_crew_quirk_neg[id]];
    }
    if (amount > 0 && blueprint_stress) {
        bool is_player = false;
        for (int p = 0; p < gRules.combat_slots; p++) {
            if (active_party[p] == id) {
                is_player = true;
                break;
            }
        }
        int cls = c_crew_faction[id];
        if (is_player && cls > 0 && cls < MAX_CLASSES) {
            int s_res = blueprint_stress[cls];
            if (s_res > 75) s_res = 75;
            if (s_res > 0) {
                amount = (amount * (100 - s_res)) / 100;
                if (amount < 1) amount = 1;
            }
        }
    }
    amount = run_lua_filter("on_calc_stress", id, 0, 0, amount);
    c_crew_stress[id] += amount;
}

void apply_status_effect(int target_id, int effect_id, int duration) {
    if (effect_id <= 0 || effect_id >= MAX_STATUSES) return;

    int target_resistance = 0;
    int r_type = stat_resist_type[effect_id];

    switch (r_type) {
        case 1:
            target_resistance = c_res_bleed[target_id];
            break;
        case 2:
            target_resistance = c_res_blight[target_id];
            break;
        case 3:
            target_resistance = c_res_stun[target_id];
            break;
        case 4:
            target_resistance = c_res_move[target_id];
            break;
        default:
            target_resistance = 0;
            break;
    }

    int roll = rand() % 100;

    bool is_player = false;
    for (int p = 0; p < MAX_COMBAT_SLOTS; p++)
        if (active_party[p] == target_id) is_player = true;
    const char* ent_name = is_player ? get_hero_name(target_id) : e_bp_name[c_crew_faction[target_id]];

    if (roll < target_resistance) {
        char bark[128];
        snprintf(bark, sizeof(bark), ">> %s resisted %s.", ent_name, stat_name[effect_id]);
        push_event(EVENT_SYS_MSG, -1, -1, 0, bark);
    } else {
        c_status_dur[target_id][effect_id] += duration;
        c_status_mag[target_id][effect_id] += 1;
        char bark[128];
        snprintf(bark, sizeof(bark), ANSI_COLOR_MAGENTA ">> %s suffers %s!" ANSI_COLOR_RESET, ent_name, stat_name[effect_id]);
        push_event(EVENT_SYS_MSG, -1, -1, 0, bark);
    }
}

void shift_entity(int entity_id, int move_amount) {
    if (move_amount == 0) return;

    for (int s = 1; s <= loaded_status_count; s++) {
        if (c_status_dur[entity_id][s] > 0 && stat_gyroscopic_lock[s] == 1) {
            push_event(EVENT_SYS_MSG, -1, -1, 0, ">> Gyroscopic Lock prevents displacement!");
            return;
        }
    }

    int* party_array = NULL;
    bool is_enemy = false;

    for (int i = 0; i < gRules.combat_slots; i++) {
        if (active_party[i] == entity_id) {
            party_array = active_party;
            break;
        }
        if (enemy_party[i] == entity_id) {
            party_array = enemy_party;
            is_enemy = true;
            break;
        }
    }
    if (party_array == NULL) return;

    typedef struct {
        int id;
        int size;
    } EntityBlock;
    EntityBlock blocks[MAX_COMBAT_SLOTS];
    int block_count = 0;
    int current_block_idx = -1;

    for (int i = 0; i < gRules.combat_slots; i++) {
        int id = party_array[i];
        if (id == -1) continue;
        if (block_count > 0 && blocks[block_count - 1].id == id) {
            blocks[block_count - 1].size++;
        } else {
            blocks[block_count].id = id;
            blocks[block_count].size = 1;
            if (id == entity_id) current_block_idx = block_count;
            block_count++;
        }
    }
    if (current_block_idx == -1) return;

    int dest_block_idx = current_block_idx + move_amount;
    if (dest_block_idx < 0) dest_block_idx = 0;
    if (dest_block_idx >= block_count) dest_block_idx = block_count - 1;
    if (dest_block_idx == current_block_idx) return;

    int adj_block_idx = current_block_idx + (move_amount > 0 ? 1 : -1);
    int adjacent_entity = blocks[adj_block_idx].id;

    if (adjacent_entity != -1 && adjacent_entity != entity_id) {
        bool mag_collision = false;
        int mag_status_id = 0;

        for (int s = 1; s <= loaded_status_count; s++) {
            if (stat_is_magnetized[s] == 1 && (c_status_dur[adjacent_entity][s] > 0 || c_status_dur[entity_id][s] > 0)) {
                mag_collision = true;
                mag_status_id = s;
                break;
            }
        }

        if (mag_collision) {
            c_status_dur[entity_id][mag_status_id] = 0;
            c_status_mag[entity_id][mag_status_id] = 0;
            c_status_dur[adjacent_entity][mag_status_id] = 0;
            c_status_mag[adjacent_entity][mag_status_id] = 0;
            bool hit_wreck = (c_is_wreckage[adjacent_entity] == 1 || c_is_wreckage[entity_id] == 1);

            if (hit_wreck && is_enemy) {
                int wrk_id = (c_is_wreckage[adjacent_entity] == 1) ? adjacent_entity : entity_id;
                push_event(EVENT_SYS_MSG, -1, -1, 0,
                           ANSI_COLOR_RED ">> [ SHRAPNEL BLAST ] Magnetic impact detonates Wreckage (10 AoE DMG)!" ANSI_COLOR_RESET);
                audio_play_sfx("wreck_shatter");
                c_crew_health[wrk_id] = -1;
                c_is_wreckage[wrk_id] = 0;
                c_crew_active[wrk_id] = 0;
                c_entity_active[wrk_id] = 0;
                remove_enemy_from_party(wrk_id);
                int blasted[MAX_COMBAT_SLOTS], bcnt = 0;
                for (int e = 0; e < gRules.combat_slots; e++) {
                    int eid = enemy_party[e];
                    if (eid != -1 && c_crew_health[eid] > 0 && c_is_wreckage[eid] == 0) {
                        bool dup = false;
                        for (int k = 0; k < bcnt; k++)
                            if (blasted[k] == eid) dup = true;
                        if (!dup) blasted[bcnt++] = eid;
                    }
                }
                for (int k = 0; k < bcnt; k++) {
                    int eid = blasted[k];
                    if (c_crew_health[eid] > 0 && c_is_wreckage[eid] == 0) {
                        apply_damage(eid, 10, e_bp_name[c_crew_faction[eid]]);
                    }
                }
            } else {
                push_event(EVENT_SYS_MSG, -1, -1, 0, ANSI_COLOR_RED ">> [ COLLISION ] Magnetized fields violently slam together!" ANSI_COLOR_RESET);
                apply_damage(entity_id, 15, "Magnetic Collision");
                apply_damage(adjacent_entity, 15, "Magnetic Collision");
            }
            return;
        }
    }

    EntityBlock target_block = blocks[current_block_idx];
    if (dest_block_idx > current_block_idx) {
        for (int i = current_block_idx; i < dest_block_idx; i++) {
            blocks[i] = blocks[i + 1];
        }
    } else {
        for (int i = current_block_idx; i > dest_block_idx; i--) {
            blocks[i] = blocks[i - 1];
        }
    }
    blocks[dest_block_idx] = target_block;

    int slot = 0;
    int new_start_slot = -1;

    for (int i = 0; i < block_count; i++) {
        if (blocks[i].id == entity_id && new_start_slot == -1) {
            new_start_slot = slot;
        }
        for (int s = 0; s < blocks[i].size; s++) {
            if (slot < gRules.combat_slots) {
                party_array[slot++] = blocks[i].id;
            }
        }
    }
    while (slot < gRules.combat_slots) {
        party_array[slot++] = -1;
    }

    int entity_size = target_block.size;
    if (!is_enemy && c_crew_faction[entity_id] == 4) {
        dragoon_charged[entity_id] = 1;
        char d_bark[128];
        snprintf(d_bark, sizeof(d_bark),
                 ANSI_COLOR_CYAN ">> [ SHOCK-LANCER ] %s builds momentum (+25%% DMG, +10%% CRIT next strike)!" ANSI_COLOR_RESET,
                 get_hero_name(entity_id));
        push_event(EVENT_SYS_MSG, -1, -1, 0, d_bark);
    }

    if (is_enemy && c_is_wreckage[entity_id] == 0 && c_crew_health[entity_id] > 0) {
        for (int p = 0; p < gRules.combat_slots; p++) {
            int ally_id = active_party[p];
            if (ally_id != -1 && (c_crew_health[ally_id] > 0 || c_deaths_door[ally_id] == 1) && !is_entity_stunned(ally_id)) {
                for (int s = 1; s <= loaded_status_count; s++) {
                    if (c_status_dur[ally_id][s] > 0 && stat_is_overwatch[s] == 1) {
                        if (c_overwatch_slot[ally_id] >= new_start_slot && c_overwatch_slot[ally_id] < new_start_slot + entity_size) {
                            push_event(EVENT_SYS_MSG, -1, -1, 0, ANSI_COLOR_YELLOW ">> [ KILL-ZONE ] Hostile movement intercepted!" ANSI_COLOR_RESET);

                            int overwatch_skill = c_skills[ally_id][0] != 0 ? c_skills[ally_id][0] : 1;
                            bool saved_aoe = g_in_aoe_followup;
                            bool saved_aoe_atk = g_in_aoe_attack;
                            bool saved_aoe_self = g_aoe_self_applied;
                            bool saved_hit = g_last_attack_hit;
                            g_in_aoe_followup = false;
                            g_in_aoe_attack = false;
                            g_aoe_self_applied = false;
                            execute_attack(ally_id, entity_id, overwatch_skill, e_bp_name[c_crew_faction[entity_id]]);
                            g_in_aoe_followup = saved_aoe;
                            g_in_aoe_attack = saved_aoe_atk;
                            g_aoe_self_applied = saved_aoe_self;
                            g_last_attack_hit = saved_hit;

                            c_status_mag[ally_id][s]--;
                            if (c_status_mag[ally_id][s] <= 0) c_status_dur[ally_id][s] = 0;
                            if (c_crew_health[entity_id] <= 0 || c_is_wreckage[entity_id] == 1) break;
                        }
                    }
                }
            }
            if (c_crew_health[entity_id] <= 0 || c_is_wreckage[entity_id] == 1) break;
        }
    }

    for (int s = 1; s <= loaded_status_count; s++) {
        if (c_status_dur[entity_id][s] > 0 && stat_is_laceration[s] == 1) {
            int tear_dmg = stat_dot_hp[s] * 2;
            char bark[128];

            const char* ent_name = is_enemy ? e_bp_name[c_crew_faction[entity_id]] : get_hero_name(entity_id);
            snprintf(bark, sizeof(bark), ">> Grid displacement tears %s's wounds open!", ent_name);
            push_event(EVENT_SYS_MSG, -1, -1, 0, bark);
            apply_damage(entity_id, tear_dmg, "Laceration Tear");
        }
    }
}

static bool is_entity_stunned(int id) {
    if (id <= 0 || id >= MAX_ENTITIES) return false;
    for (int s = 1; s <= loaded_status_count; s++) {
        if (c_status_dur[id][s] > 0 && stat_is_stun[s] == 1) return true;
    }
    return false;
}

static void trigger_riposte(int defender_id, int attacker_id) {
    if (defender_id <= 0 || attacker_id <= 0 || defender_id == attacker_id) return;
    if (c_is_wreckage[defender_id] == 1 || (c_crew_health[defender_id] <= 0 && c_deaths_door[defender_id] == 0)) return;
    if (c_is_wreckage[attacker_id] == 1 || c_crew_health[attacker_id] <= 0) return;
    if (is_entity_stunned(defender_id)) return;

    bool has_riposte = false;
    for (int s = 1; s <= loaded_status_count; s++) {
        if (c_status_dur[defender_id][s] > 0 && stat_is_riposte[s] == 1) {
            has_riposte = true;
            break;
        }
    }
    if (!has_riposte) return;

    bool def_is_player = false;
    for (int p = 0; p < gRules.combat_slots; p++) {
        if (active_party[p] == defender_id) {
            def_is_player = true;
            break;
        }
    }
    const char* def_name = def_is_player ? get_hero_name(defender_id) : e_bp_name[c_crew_faction[defender_id]];
    const char* atk_name = def_is_player ? e_bp_name[c_crew_faction[attacker_id]] : get_hero_name(attacker_id);

    char r_bark[128];
    audio_play_sfx("combat_riposte");
    snprintf(r_bark, sizeof(r_bark), ANSI_COLOR_YELLOW ">> [ RIPOSTE ] %s counters %s!" ANSI_COLOR_RESET, def_name, atk_name);
    push_event(EVENT_SYS_MSG, defender_id, attacker_id, 0, r_bark);

    int acc = c_acc[defender_id];
    if (def_is_player && c_crew_faction[defender_id] != 3) acc -= get_power_acc_penalty();
    if (c_token_blind[defender_id] > 0) {
        acc -= gRules.token_blind_acc_pen;
        c_token_blind[defender_id] = 0;
    }

    int atk_dodge = c_dodge[attacker_id];
    int armor_shred = 0;
    bool atk_gyro = false;
    for (int s = 1; s <= loaded_status_count; s++) {
        if (c_status_dur[attacker_id][s] > 0) {
            atk_dodge += (stat_dodge_mod[s] * c_status_mag[attacker_id][s]);
            if (stat_gyroscopic_lock[s] == 1) atk_gyro = true;
            if (stat_armor_shred[s] > 0) armor_shred += (stat_armor_shred[s] * c_status_mag[attacker_id][s]);
        }
    }
    if (atk_gyro) atk_dodge = -100;

    int hit_chance = acc - atk_dodge;
    int cap = atk_gyro ? 100 : 95;
    if (hit_chance > cap) hit_chance = cap;
    if (hit_chance < 5) hit_chance = 5;
    if ((rand() % 100) >= hit_chance) {
        audio_play_sfx("combat_miss");
        snprintf(r_bark, sizeof(r_bark), "[ MISS ] %s evades the counter-attack!", atk_name);
        push_event(EVENT_SYS_MSG, -1, -1, 0, r_bark);
        return;
    }

    int min_d = c_min_dmg[defender_id];
    int max_d = c_max_dmg[defender_id];
    if (def_is_player) {
        if (c_crew_quirk_pos[defender_id] != 0) {
            int q_id = c_crew_quirk_pos[defender_id];
            min_d += quirk_pos_dmg[q_id];
            max_d += quirk_pos_dmg[q_id];
        }
        int p_dmg = get_patent_bonus(9);
        min_d += p_dmg;
        max_d += p_dmg;
    }
    if (max_d <= min_d) {
        min_d = 1;
        max_d = 5;
    }

    int base = min_d + (rand() % (max_d - min_d + 1));
    float mult = (def_is_player && c_crew_faction[defender_id] == 5) ? 1.00f : 0.80f;

    if (c_token_vuln[attacker_id] > 0) {
        mult += (gRules.token_vuln_pct / 100.0f);
        c_token_vuln[attacker_id] = 0;
    }
    if (c_token_block[attacker_id] > 0) {
        mult -= (gRules.token_block_pct / 100.0f);
        c_token_block[attacker_id] = 0;
    }

    int eff_armor = c_res_breach[attacker_id] - armor_shred;
    if (eff_armor < 0) eff_armor = 0;
    if (eff_armor > 60) eff_armor = 60;
    mult *= ((100 - eff_armor) / 100.0f);
    if (mult < 0.1f) mult = 0.1f;

    int rip_crit = c_crit[defender_id] + ((def_is_player && c_crew_stress[defender_id] >= 50 && c_crew_stress[defender_id] < 100) ? 10 : 0);
    bool is_crit = ((rand() % 100) < rip_crit);
    int dmg = is_crit ? (int)(max_d * mult * gRules.crit_dmg_mult) : (int)(base * mult);
    if (dmg < 1) dmg = 1;

    if (is_crit) {
        audio_play_sfx("combat_crit");
        push_event(EVENT_SYS_MSG, defender_id, attacker_id, 0, "CRITICAL RIPOSTE!");
        if (def_is_player) {
            apply_stress(defender_id, -3);
            if (c_crew_stress[defender_id] < gRules.stress_fervor_min) c_crew_stress[defender_id] = gRules.stress_fervor_min;
            add_momentum(10);
        }
    }

    for (int s = 1; s <= loaded_status_count; s++) {
        if (c_status_dur[attacker_id][s] > 0 && stat_is_aegis[s] == 1 && c_status_mag[attacker_id][s] > 0) {
            dmg = 0;
            c_status_mag[attacker_id][s]--;
            if (c_status_mag[attacker_id][s] <= 0) c_status_dur[attacker_id][s] = 0;
            audio_play_sfx("combat_block");
            push_event(EVENT_SYS_MSG, -1, -1, 0, ANSI_COLOR_CYAN ">> [ AEGIS ] Counter-attack absorbed!" ANSI_COLOR_RESET);
            break;
        }
    }

    push_event(EVENT_COMBAT_DMG, defender_id, attacker_id, dmg, atk_name);
    apply_damage(attacker_id, dmg, atk_name);
}

void execute_attack(int attacker_id, int target_id, int skill_id, const char* target_name) {
    g_last_attack_hit = false;
    if (strlen(skill_script_hook[skill_id]) > 0) {
        if (execute_script_hook(skill_script_hook[skill_id], attacker_id, target_id)) {
            if (skill_is_repeatable[skill_id] == 1) c_last_skill[attacker_id] = skill_id;
            apply_skill_cooldown(attacker_id, skill_id);
            g_last_attack_hit = true;
            return;
        }
    }
    if (c_guard_dur[target_id] > 0 && c_guarded_by[target_id] != -1) {
        int protector = c_guarded_by[target_id];
        if ((c_crew_health[protector] > 0 || c_deaths_door[protector] == 1) && c_is_wreckage[protector] == 0 && !is_entity_stunned(protector)) {
            bool prot_is_player = false;
            for (int p = 0; p < gRules.combat_slots; p++) {
                if (active_party[p] == protector) prot_is_player = true;
            }
            target_id = protector;
            target_name = prot_is_player ? get_hero_name(protector) : e_bp_name[c_crew_faction[protector]];
            if (prot_is_player && c_crew_faction[protector] == 5) add_momentum(5);
            push_event(EVENT_SYS_MSG, -1, -1, 0, ANSI_COLOR_YELLOW ">> [ GUARDED ] An ally intercepts the blow!" ANSI_COLOR_RESET);
        }
    }

    int acc_mod = skill_acc_mod[skill_id];
    int target_slot_index = 0;
    for (int i = 0; i < MAX_COMBAT_SLOTS; i++) {
        if (active_party[i] == target_id || enemy_party[i] == target_id) {
            target_slot_index = i;
            break;
        }
    }
    int dmg_mod_percent = skill_slot_dmg_mod[skill_id][target_slot_index];
    int crit_mod = skill_crit_mod[skill_id];
    if (c_crew_stress[attacker_id] < 0) crit_mod += 5;

    if (c_is_canonized[attacker_id] == 1) {
        int m_id = c_mutilation[attacker_id];
        dmg_mod_percent += mut_canon_dmg_mod[m_id];
        crit_mod += mut_canon_crit_mod[m_id];
    }
    if (c_token_blind[attacker_id] > 0) {
        acc_mod -= gRules.token_blind_acc_pen;
        if (skill_is_aoe[skill_id] == 0) {
            c_token_blind[attacker_id] = 0;
        }
        if (!g_in_aoe_followup) {
            push_event(EVENT_SYS_MSG, -1, -1, 0, ">> [ BLINDED ] The attacker's aim is ruined!");
        }
    }

    int active_anom = active_quest.anomaly_id;
    int anom_ddg = (anom_dodge_mod && active_anom >= 0 && active_anom < MAX_ANOMALIES) ? anom_dodge_mod[active_anom] : 0;
    int target_dodge = c_dodge[target_id] + anom_ddg;
    for (int p = 0; p < gRules.combat_slots; p++) {
        if (active_party[p] == target_id && c_crew_stress[target_id] >= 50 && c_crew_stress[target_id] < 100) {
            target_dodge -= 8;
            break;
        }
    }

    int armor_shred_total = 0;
    int atk_frenzy = 0;
    int tgt_frenzy = 0;
    bool target_gyro = false;
    bool attacker_gyro = false;

    for (int s = 1; s <= loaded_status_count; s++) {
        if (c_status_dur[target_id][s] > 0) {
            target_dodge += (stat_dodge_mod[s] * c_status_mag[target_id][s]);
            if (stat_gyroscopic_lock[s] == 1) target_gyro = true;
            if (stat_armor_shred[s] > 0) armor_shred_total += (stat_armor_shred[s] * c_status_mag[target_id][s]);
            if (stat_is_blood_frenzy[s] == 1) tgt_frenzy += c_status_mag[target_id][s];
        }
        if (c_status_dur[attacker_id][s] > 0) {
            if (stat_gyroscopic_lock[s] == 1) attacker_gyro = true;
            if (stat_is_blood_frenzy[s] == 1) atk_frenzy += c_status_mag[attacker_id][s];
        }
    }

    if (target_gyro) target_dodge = -100;
    if (attacker_gyro) acc_mod += 100;

    bool atk_player_chk = false;
    int atk_slot_idx = -1;
    for (int p = 0; p < gRules.combat_slots; p++) {
        if (active_party[p] == attacker_id) {
            atk_player_chk = true;
            atk_slot_idx = p;
            break;
        }
    }
    int atk_cls = atk_player_chk ? c_crew_faction[attacker_id] : 0;

    if (atk_player_chk && atk_cls != 3) {
        acc_mod -= get_power_acc_penalty();
    }
    if (atk_cls == 10 && atk_slot_idx > 0) {
        acc_mod += (3 * atk_slot_idx);
    }
    if (c_token_combo[target_id] > 0) {
        acc_mod += 10;
    }

    int hit_chance = c_acc[attacker_id] + acc_mod - target_dodge;
    int max_hit = (target_gyro || attacker_gyro) ? 100 : 95;
    if (hit_chance > max_hit) hit_chance = max_hit;
    if (hit_chance < 5) hit_chance = 5;
    hit_chance = run_lua_filter("on_calc_hit", attacker_id, target_id, skill_id, hit_chance);
    if ((rand() % 100) >= hit_chance) {
        char bark[128];
        audio_play_sfx("combat_miss");
        snprintf(bark, sizeof(bark), "[ MISS ] %s evades the strike!", target_name);
        push_event(EVENT_SYS_MSG, -1, -1, 0, bark);
        if (!g_in_aoe_attack) {
            int self_move = skill_self_move[skill_id];
            if (self_move != 0 && (c_crew_health[attacker_id] > 0 || c_deaths_door[attacker_id] == 1)) {
                shift_entity(attacker_id, self_move);
            }
        }
        if (skill_is_repeatable[skill_id] == 1) c_last_skill[attacker_id] = skill_id;
        apply_skill_cooldown(attacker_id, skill_id);
        trigger_riposte(target_id, attacker_id);
        return;
    }

    bool was_combo = (c_token_combo[target_id] > 0);
    bool was_vuln = (c_token_vuln[target_id] > 0);
    bool was_wreckage = (c_is_wreckage[target_id] == 1);
    bool was_living_enemy = (!was_wreckage && c_crew_health[target_id] > 0);
    bool tgt_bleeding = false, tgt_has_dot_or_super = false;
    for (int s = 1; s <= loaded_status_count; s++) {
        if (c_status_dur[target_id][s] > 0) {
            if (stat_resist_type[s] == 1 || stat_is_laceration[s] == 1) tgt_bleeding = true;
            if (stat_dot_hp[s] > 0 || stat_is_superconductive[s] == 1) tgt_has_dot_or_super = true;
        }
    }

    if (atk_player_chk && c_crew_stress[attacker_id] >= 50 && c_crew_stress[attacker_id] < 100) {
        crit_mod += 10;
    }

    // Class Calling offensive bonuses
    if (atk_cls == 1 && (was_wreckage || c_res_breach[target_id] >= 35)) {
        dmg_mod_percent += 35;
    } else if (atk_cls == 2 && current_turn_number == 1) {
        crit_mod += 15;
    } else if (atk_cls == 4 && dragoon_charged[attacker_id] == 1) {
        dmg_mod_percent += 25;
        crit_mod += 10;
        if (skill_is_aoe[skill_id] == 0) dragoon_charged[attacker_id] = 0;
    } else if (atk_cls == 6 && !was_wreckage) {
        int ef = c_crew_faction[target_id];
        if (ef > 0 && ef < MAX_ENEMIES && (e_bp_target_priority[ef] == 4 || is_boss_blueprint(ef))) {
            dmg_mod_percent += 25;
        }
    } else if (atk_cls == 7) {
        int t_mhp = was_wreckage ? e_bp_hp[0] : (c_max_hp[target_id] > 0 ? c_max_hp[target_id] : 1);
        if (was_vuln || tgt_bleeding || (c_crew_health[target_id] * 2 < t_mhp)) crit_mod += 20;
    } else if (atk_cls == 8 && (atk_slot_idx == 1 || atk_slot_idx == 2)) {
        dmg_mod_percent += 20;
    } else if (atk_cls == 10) {
        dmg_mod_percent += (atk_slot_idx == 0) ? -15 : (10 * atk_slot_idx);
    } else if (atk_cls == 11) {
        int mhp = get_max_hp(attacker_id);
        int miss_pct = (mhp > 0) ? (((mhp - c_crew_health[attacker_id]) * 100) / mhp) : 0;
        if (miss_pct < 0) miss_pct = 0;
        dmg_mod_percent += (miss_pct / 2);
        crit_mod += (miss_pct / 4);
        if (c_crew_stress[attacker_id] >= 50 || c_is_canonized[attacker_id] == 1) dmg_mod_percent += 25;
    } else if (atk_cls == 12) {
        int pats = count_active_patents();
        dmg_mod_percent += (pats * 5);
        crit_mod += (pats * 3);
    }

    if (skill_consume_combo[skill_id] == 1 && c_token_combo[target_id] > 0) {
        dmg_mod_percent += gRules.token_combo_dmg_pct + get_patent_bonus(1);
        crit_mod += gRules.token_combo_crit_pct;
        c_token_combo[target_id] = 0;
        push_event(EVENT_SYS_MSG, -1, -1, 0, ">> [ COMBO DETONATED ] Devastating strike!");
    }

    bool is_crit = false;
    if ((rand() % 100) < (c_crit[attacker_id] + crit_mod)) is_crit = true;

    int min = c_min_dmg[attacker_id];
    int max = c_max_dmg[attacker_id];

    if (c_crew_quirk_pos[attacker_id] != 0) {
        int q_id = c_crew_quirk_pos[attacker_id];
        min += quirk_pos_dmg[q_id];
        max += quirk_pos_dmg[q_id];
    }

    bool atk_is_player = false;
    for (int p = 0; p < MAX_COMBAT_SLOTS; p++) {
        if (active_party[p] == attacker_id) {
            atk_is_player = true;
            break;
        }
    }
    if (atk_is_player) {
        int p_dmg = get_patent_bonus(9);
        min += p_dmg;
        max += p_dmg;
    }

    if (max <= min) {
        min = 1;
        max = 5;
    }
    int base_dmg = min + (rand() % (max - min + 1));
    float multiplier = 1.0f + (dmg_mod_percent / 100.0f);

    if (c_graft[attacker_id] > 0) {
        multiplier += (graft_dmg_mod[c_graft[attacker_id]] / 100.0f);
    }

    int affinity_bonus = 0;
    bool is_paranoid = false;

    for (int s = 1; s <= loaded_status_count; s++) {
        if (c_status_dur[attacker_id][s] > 0 && stat_paranoia[s] == 1) is_paranoid = true;
    }

    for (int p = 0; p < gRules.combat_slots; p++) {
        int ally_id = active_party[p];
        if (ally_id == -1 || ally_id == attacker_id || c_crew_health[ally_id] <= 0) continue;
        if (is_dup_in_party(active_party, p, ally_id)) continue;
        if (c_affinity[attacker_id][ally_id] >= gRules.affinity_bond_threshold) {
            if (is_paranoid) {
                affinity_bonus -= 25;
                apply_stress(attacker_id, 5);
                push_event(EVENT_SYS_MSG, -1, -1, 0, ANSI_COLOR_MAGENTA ">> [ PARANOIA ] Trust becomes poison!" ANSI_COLOR_RESET);
            } else {
                affinity_bonus += (int)gRules.affinity_dmg_bonus_bonded;
            }
        }
    }
    if (affinity_bonus != 0) {
        multiplier += (affinity_bonus / 100.0f);
        if (multiplier < 0.1f) multiplier = 0.1f;
    }

    if (c_is_exalted[attacker_id] > 0) {
        multiplier += (virtue_dmg_mod[c_is_exalted[attacker_id]] / 100.0f);
    }

    if (c_eq_slot1[attacker_id] != 0) multiplier += (req_dmg_mod[c_eq_slot1[attacker_id]] / 100.0f);
    if (c_eq_slot2[attacker_id] != 0) multiplier += (req_dmg_mod[c_eq_slot2[attacker_id]] / 100.0f);

    if (c_token_vuln[target_id] > 0) {
        multiplier += (gRules.token_vuln_pct / 100.0f);
        c_token_vuln[target_id] = 0;
        push_event(EVENT_SYS_MSG, -1, -1, 0, ">> [ VULNERABLE ] The target takes massive damage!");
    }
    if (c_token_block[target_id] > 0) {
        multiplier -= (gRules.token_block_pct / 100.0f);
        if (multiplier < 0.1f) multiplier = 0.1f;
        c_token_block[target_id] = 0;
        if (!atk_is_player && c_crew_faction[target_id] == 5) add_momentum(5);
        audio_play_sfx("combat_block");
        push_event(EVENT_SYS_MSG, -1, -1, 0, ">> [ BLOCKED ] Attack strikes ablative shielding!");
    }

    int target_cat =
        (atk_is_player && c_crew_faction[target_id] >= 0 && c_crew_faction[target_id] < MAX_ENEMIES) ? e_bp_category[c_crew_faction[target_id]] : 0;
    if (c_eq_slot1[attacker_id] != 0 && req_target_category[c_eq_slot1[attacker_id]] == target_cat)
        multiplier += (req_dmg_vs_category[c_eq_slot1[attacker_id]] / 100.0f);
    if (c_eq_slot2[attacker_id] != 0 && req_target_category[c_eq_slot2[attacker_id]] == target_cat)
        multiplier += (req_dmg_vs_category[c_eq_slot2[attacker_id]] / 100.0f);

    if (skill_bane_target && skill_bane_mult && skill_bane_target[skill_id] > 0 && skill_bane_target[skill_id] == target_cat &&
        skill_bane_mult[skill_id] > 0) {
        if (skill_bane_mult[skill_id] > 100)
            multiplier *= (skill_bane_mult[skill_id] / 100.0f);
        else
            multiplier += (skill_bane_mult[skill_id] / 100.0f);
    }

    if (atk_frenzy > 0) multiplier += (0.25f * atk_frenzy);
    if (tgt_frenzy > 0) multiplier += (0.25f * tgt_frenzy);

    int sk_eff = skill_effect_type[skill_id];
    bool is_plasma = (skill_consume_combo[skill_id] == 1) ||
                     (sk_eff > 0 && sk_eff <= loaded_status_count &&
                      (stat_is_superconductive[sk_eff] == 1 || stat_telemetry_leech[sk_eff] == 1 || stat_gyroscopic_lock[sk_eff] == 1));
    int eff_armor = (is_plasma ? c_res_plasma[target_id] : c_res_breach[target_id]) - armor_shred_total - (atk_cls == 3 ? 10 : 0);
    if (eff_armor < 0) eff_armor = 0;
    if (eff_armor > 60) eff_armor = 60;
    multiplier *= ((100 - eff_armor) / 100.0f);

    if (is_plasma && anom_plasma_mult && active_anom >= 0 && active_anom < MAX_ANOMALIES && anom_plasma_mult[active_anom] > 0) {
        multiplier *= (anom_plasma_mult[active_anom] / 100.0f);
    }
    if (multiplier < 0.1f) multiplier = 0.1f;

    int final_dmg = (int)(base_dmg * multiplier);

    if (is_crit) {
        int r_heal = 0;
        if (c_eq_slot1[attacker_id] != 0) r_heal += req_on_crit_heal[c_eq_slot1[attacker_id]];
        if (c_eq_slot2[attacker_id] != 0) r_heal += req_on_crit_heal[c_eq_slot2[attacker_id]];
        if (r_heal > 0) {
            c_crew_health[attacker_id] += r_heal;
            int max_hp = get_max_hp(attacker_id);
            if (c_crew_health[attacker_id] > max_hp) c_crew_health[attacker_id] = max_hp;
            if (c_deaths_door[attacker_id] == 1 && c_crew_health[attacker_id] > 0) {
                c_deaths_door[attacker_id] = 0;
                recalc_hero_stats(attacker_id);
            }
            push_event(EVENT_SYS_MSG, -1, -1, 0, ANSI_COLOR_GREEN ">> Reliquary siphons vitality from the critical strike!" ANSI_COLOR_RESET);
        }

        final_dmg = (int)(max * multiplier * gRules.crit_dmg_mult);
        audio_play_sfx("combat_crit");
        push_event(EVENT_SYS_MSG, attacker_id, target_id, 0, "CRITICAL STRIKE!");
        process_relic_xp(attacker_id, 15);
        if (atk_is_player) {
            apply_stress(attacker_id, -3);
            if (c_crew_stress[attacker_id] < gRules.stress_fervor_min) c_crew_stress[attacker_id] = gRules.stress_fervor_min;
            add_momentum(10);
            if (atk_cls == 6) {
                int worst_ally = -1, max_st = 0;
                for (int p = 0; p < gRules.combat_slots; p++) {
                    int aid = active_party[p];
                    if (aid != -1 && c_crew_health[aid] > 0 && c_crew_stress[aid] > max_st) {
                        max_st = c_crew_stress[aid];
                        worst_ally = aid;
                    }
                }
                if (worst_ally != -1) {
                    apply_stress(worst_ally, -6);
                    if (c_crew_stress[worst_ally] < 0) c_crew_stress[worst_ally] = 0;
                    char cb[128];
                    snprintf(cb, sizeof(cb), ANSI_COLOR_GREEN ">> [ ANATHEMA ] %s's zeal steadies %s (-6 Dread)." ANSI_COLOR_RESET,
                             get_hero_name(attacker_id), get_hero_name(worst_ally));
                    push_event(EVENT_SYS_MSG, -1, -1, 0, cb);
                }
            }
            char bark[128];
            snprintf(bark, sizeof(bark), "[%s] - \"To oblivion with you!\"", get_hero_name(attacker_id));
            push_event(EVENT_SYS_MSG, attacker_id, -1, 0, bark);
        }
    }

    // Aegis Intercept
    for (int s = 1; s <= loaded_status_count; s++) {
        if (c_status_dur[target_id][s] > 0 && stat_is_aegis[s] == 1 && c_status_mag[target_id][s] > 0) {
            final_dmg = 0;
            c_status_mag[target_id][s]--;
            if (c_status_mag[target_id][s] <= 0) c_status_dur[target_id][s] = 0;
            audio_play_sfx("combat_block");
            push_event(EVENT_SYS_MSG, -1, -1, 0, ANSI_COLOR_CYAN ">> [ AEGIS ] Attack absorbed by ablative shielding!" ANSI_COLOR_RESET);
            break;
        }
    }

    final_dmg = run_lua_filter("on_calc_damage", attacker_id, target_id, skill_id, final_dmg);
    if (final_dmg < 0) final_dmg = 0;
    if (is_crit && !atk_is_player && final_dmg > 0) {
        apply_stress(target_id, gRules.stress_crit_received);
    }
    int splash_left = -1, splash_right = -1;
    int* tgt_party = (active_party[target_slot_index] == target_id) ? active_party : enemy_party;
    if (target_slot_index > 0 && tgt_party[target_slot_index - 1] != target_id) {
        splash_left = tgt_party[target_slot_index - 1];
    }
    int last_slot = target_slot_index;
    while (last_slot + 1 < gRules.combat_slots && tgt_party[last_slot + 1] == target_id) {
        last_slot++;
    }
    if (last_slot + 1 < gRules.combat_slots && tgt_party[last_slot + 1] != target_id) {
        splash_right = tgt_party[last_slot + 1];
    }
    int pre_leech_total = 0;
    bool was_superconductive = false;
    bool was_magnetized = false;
    for (int s = 1; s <= loaded_status_count; s++) {
        if (c_status_dur[target_id][s] > 0) {
            if (stat_telemetry_leech[s] > 0) pre_leech_total += stat_telemetry_leech[s] * c_status_mag[target_id][s];
            if (stat_is_superconductive[s] == 1) was_superconductive = true;
            if (stat_is_magnetized[s] == 1) was_magnetized = true;
        }
    }
    push_event(EVENT_COMBAT_DMG, attacker_id, target_id, final_dmg, target_name);
    apply_damage(target_id, final_dmg, target_name);

    // Post-hit Class Calling procs
    if (atk_is_player && final_dmg > 0) {
        if (atk_cls == 2) {
            add_telemetry((is_crit || was_combo) ? 15 : 8);
        } else if (atk_cls == 3 && tgt_has_dot_or_super) {
            if (splash_left != -1 && c_crew_health[splash_left] > 0) apply_damage(splash_left, 4, "Voltaic Arc");
            if (splash_right != -1 && c_crew_health[splash_right] > 0) apply_damage(splash_right, 4, "Voltaic Arc");
        } else if (atk_cls == 8 && (was_combo || tgt_bleeding)) {
            int mhp = get_max_hp(attacker_id);
            c_crew_health[attacker_id] += 4;
            if (c_crew_health[attacker_id] > mhp) c_crew_health[attacker_id] = mhp;
            if (c_deaths_door[attacker_id] == 1 && c_crew_health[attacker_id] > 0) {
                c_deaths_door[attacker_id] = 0;
                recalc_hero_stats(attacker_id);
            }
        }
        if (atk_cls == 1 && was_wreckage && c_crew_health[target_id] < 0) {
            add_momentum(5);  // +5 on top of universal +5 wreckage salvage = +10 total
            c_token_block[attacker_id]++;
            push_event(EVENT_SYS_MSG, -1, -1, 0, ANSI_COLOR_CYAN ">> [ SIEGE-RAM ] Bonus +5 Momentum (+10 total) & +1 Block!" ANSI_COLOR_RESET);
        }
        if (atk_cls == 7 && was_living_enemy && (c_crew_health[target_id] <= 0 || c_is_wreckage[target_id] == 1)) {
            c_credits[0] += 25;
            push_event(EVENT_SYS_MSG, -1, -1, 0, ANSI_COLOR_YELLOW ">> [ VOID-REAVER ] Plundered +25 cr from the kill!" ANSI_COLOR_RESET);
        }
    }

    if (atk_is_player && final_dmg > 0 && pre_leech_total > 0) {
        add_momentum(pre_leech_total);
        int l_eq = get_sector_controlling_equity(active_quest.location_id);
        int before_t = expedition_telemetry;
        add_telemetry(pre_leech_total);
        char t_bark[160];
        if (l_eq > 0 && expedition_telemetry > before_t) {
            snprintf(t_bark, sizeof(t_bark), ANSI_COLOR_CYAN ">> [ TELEMETRY ] Siphoned +%d Momentum & [%s] Recon (%d/100)." ANSI_COLOR_RESET,
                     pre_leech_total, eq_ticker[l_eq], expedition_telemetry);
        } else {
            snprintf(t_bark, sizeof(t_bark), ANSI_COLOR_CYAN ">> [ TELEMETRY ] Siphoned +%d Momentum." ANSI_COLOR_RESET, pre_leech_total);
        }
        push_event(EVENT_SYS_MSG, -1, -1, 0, t_bark);
    }

    if (atk_is_player && was_living_enemy && (c_crew_health[target_id] <= 0 || c_is_wreckage[target_id] == 1)) {
        int r_stress = 0;
        if (c_eq_slot1[attacker_id] != 0) r_stress += req_on_kill_stress[c_eq_slot1[attacker_id]];
        if (c_eq_slot2[attacker_id] != 0) r_stress += req_on_kill_stress[c_eq_slot2[attacker_id]];
        if (r_stress > 0) {
            apply_stress(attacker_id, -r_stress);
            if (c_crew_stress[attacker_id] < 0) c_crew_stress[attacker_id] = 0;
            push_event(EVENT_SYS_MSG, -1, -1, 0, ANSI_COLOR_YELLOW ">> Reliquary purges dread upon confirming a kill!" ANSI_COLOR_RESET);
        }
    }

    if (was_superconductive && final_dmg > 0) {
        push_event(EVENT_SYS_MSG, -1, -1, 0, ANSI_COLOR_CYAN ">> [ SUPERCONDUCTIVE ] Energy arcs to adjacent slots!" ANSI_COLOR_RESET);
        int p_mult = (anom_plasma_mult && active_anom >= 0 && active_anom < MAX_ANOMALIES && anom_plasma_mult[active_anom] > 0)
                         ? anom_plasma_mult[active_anom]
                         : 100;
        int splash_dmg = ((final_dmg / 2) * p_mult) / 100;
        if (splash_dmg < 1) splash_dmg = 1;
        if (splash_left != -1 && c_crew_health[splash_left] > 0) apply_damage(splash_left, splash_dmg, "Arc Splash");
        if (splash_right != -1 && c_crew_health[splash_right] > 0) apply_damage(splash_right, splash_dmg, "Arc Splash");
    }

    int e_type = skill_effect_type[skill_id];
    if (e_type > 0 && e_type <= loaded_status_count) {
        bool is_self_buff = (stat_is_riposte[e_type] == 1 || stat_is_aegis[e_type] == 1 || stat_is_overclocked[e_type] == 1);
        if (stat_is_overwatch[e_type] == 1) {
            if ((!g_in_aoe_attack || !g_aoe_self_applied) && (c_crew_health[attacker_id] > 0 || c_deaths_door[attacker_id] == 1)) {
                c_status_dur[attacker_id][e_type] = skill_effect_dur[skill_id];
                c_status_mag[attacker_id][e_type] = (skill_effect_amount[skill_id] > 0) ? skill_effect_amount[skill_id] : 1;
                c_overwatch_slot[attacker_id] = target_slot_index;

                char bark[128];
                snprintf(bark, sizeof(bark), ANSI_COLOR_CYAN ">> [ OVERWATCH ] %s locks onto Slot %d!" ANSI_COLOR_RESET,
                         atk_is_player ? get_hero_name(attacker_id) : e_bp_name[c_crew_faction[attacker_id]], target_slot_index + 1);
                push_event(EVENT_SYS_MSG, -1, -1, 0, bark);
            }
        } else if (is_self_buff) {
            if ((!g_in_aoe_attack || !g_aoe_self_applied) && (c_crew_health[attacker_id] > 0 || c_deaths_door[attacker_id] == 1)) {
                int dur = (skill_effect_dur[skill_id] > 0) ? skill_effect_dur[skill_id] : 2;
                int amt = (skill_effect_amount[skill_id] > 0) ? skill_effect_amount[skill_id] : 1;
                c_status_dur[attacker_id][e_type] = dur;
                c_status_mag[attacker_id][e_type] = (stat_is_riposte[e_type] == 1) ? 1 : (c_status_mag[attacker_id][e_type] + amt);
                char sbark[128];
                snprintf(sbark, sizeof(sbark), ANSI_COLOR_CYAN ">> [ %s ] Activated on %s (%dt)!" ANSI_COLOR_RESET, stat_name[e_type],
                         atk_is_player ? get_hero_name(attacker_id) : e_bp_name[c_crew_faction[attacker_id]], dur);
                push_event(EVENT_SYS_MSG, -1, -1, 0, sbark);
            }
        } else if (c_crew_health[target_id] > 0 && (c_is_wreckage[target_id] == 0 || stat_is_magnetized[e_type] == 1)) {
            int base_chance = skill_effect_chance[skill_id];
            int resist = c_res_debuff[target_id];
            if (stat_resist_type[e_type] == 1)
                resist = c_res_bleed[target_id];
            else if (stat_resist_type[e_type] == 2)
                resist = c_res_blight[target_id];
            else if (stat_resist_type[e_type] == 3) {
                resist = c_res_stun[target_id];
                if (c_is_canonized[target_id] == 1) resist += mut_canon_res_stun[c_mutilation[target_id]];
            } else if (stat_resist_type[e_type] == 4)
                resist = c_res_move[target_id];

            int final_chance = base_chance - resist;
            if (final_chance < 0) final_chance = 0;
            if ((rand() % 100) < final_chance) {
                int p_dur = 0;
                for (int p = 0; p < MAX_COMBAT_SLOTS; p++) {
                    if (active_party[p] == attacker_id) {
                        p_dur = get_patent_bonus(4);
                        break;
                    }
                }
                c_status_dur[target_id][e_type] = skill_effect_dur[skill_id] + p_dur;
                c_status_mag[target_id][e_type] += skill_effect_amount[skill_id];
                if (c_status_mag[target_id][e_type] == 0) c_status_mag[target_id][e_type] = 1;
                push_event(EVENT_STATUS_APPLY, attacker_id, target_id, 0, stat_name[e_type]);
            } else {
                char bark[128];
                snprintf(bark, sizeof(bark), ">> Target RESISTED the %s effect!", stat_name[e_type]);
                push_event(EVENT_SYS_MSG, -1, -1, 0, bark);
            }
        }
    }

    int move_amt = skill_move_target[skill_id];
    if (move_amt != 0 && c_crew_health[target_id] > 0 && c_is_wreckage[target_id] == 0) {
        if ((rand() % 100) < (skill_move_chance[skill_id] - c_res_move[target_id])) {
            shift_entity(target_id, move_amt);
        } else {
            push_event(EVENT_SYS_MSG, -1, -1, 0, ">> Target RESISTED being moved!");
        }
    }

    if (c_crew_health[target_id] > 0 && c_is_wreckage[target_id] == 0) {
        char bark[128];
        if (skill_apply_vuln[skill_id] == 1) {
            c_token_vuln[target_id] = 1;
            snprintf(bark, sizeof(bark), ">> %s is VULNERABLE!", target_name);
            push_event(EVENT_SYS_MSG, -1, -1, 0, bark);
        }
        if (skill_apply_blind[skill_id] == 1) {
            c_token_blind[target_id] = 1;
            snprintf(bark, sizeof(bark), ">> %s is BLINDED!", target_name);
            push_event(EVENT_SYS_MSG, -1, -1, 0, bark);
        }
        if (skill_apply_combo[skill_id] == 1) {
            c_token_combo[target_id] = 1;
            snprintf(bark, sizeof(bark), ">> %s is TARGET-LOCKED!", target_name);
            push_event(EVENT_SYS_MSG, -1, -1, 0, bark);
        }
    }

    if (!g_in_aoe_attack) {
        int self_move = skill_self_move[skill_id];
        if (self_move != 0 && (c_crew_health[attacker_id] > 0 || c_deaths_door[attacker_id] == 1)) {
            shift_entity(attacker_id, self_move);
        }
    }
    if (!g_in_aoe_attack || !g_aoe_self_applied) {
        if (skill_apply_stealth[skill_id] > 0) {
            c_stealth_dur[attacker_id] = skill_apply_stealth[skill_id];
            push_event(EVENT_SYS_MSG, -1, -1, 0, ">> The attacker slips into the shadows!");
        }
        if (skill_apply_block[skill_id] > 0) {
            c_token_block[attacker_id] += skill_apply_block[skill_id];
            push_event(EVENT_SYS_MSG, -1, -1, 0, ">> Ablative shielding deployed!");
        }
        if (g_in_aoe_attack) g_aoe_self_applied = true;
    }
    if (skill_clears_stealth[skill_id] == 1) {
        c_stealth_dur[target_id] = 0;
        push_event(EVENT_SYS_MSG, -1, -1, 0, ">> Target's stealth is stripped!");
    }
    if (skill_apply_guard[skill_id] == 1 && attacker_id != target_id) {
        c_guarded_by[target_id] = attacker_id;
        c_guard_dur[target_id] = 2;
        push_event(EVENT_SYS_MSG, -1, -1, 0, ">> Target is now heavily guarded!");
    }
    if (skill_is_repeatable[skill_id] == 1) {
        c_last_skill[attacker_id] = skill_id;
    }

    // Riposte triggers on hit, a block, or an absorb
    trigger_riposte(target_id, attacker_id);

    // Magnetism Trigger
    if (was_magnetized && c_crew_health[target_id] > 0 && final_dmg > 0) {
        push_event(EVENT_SYS_MSG, -1, -1, 0, ">> [ MAGNETIZED ] Kinetic impact shoves the target backward!");
        shift_entity(target_id, 1);
    }

    int used_slot = -1;
    for (int s = 0; s < gRules.skills_per_unit; s++) {
        if (c_skills[attacker_id][s] == skill_id) {
            used_slot = s;
            break;
        }
    }
    if (used_slot != -1 && skill_cooldown[skill_id] > 0) {
        c_skill_cd[attacker_id][used_slot] = skill_cooldown[skill_id];
    }
    g_last_attack_hit = true;
}

void execute_heal(int healer_id, int target_id, int skill_id, const char* target_name) {
    if (strlen(skill_script_hook[skill_id]) > 0) {
        if (execute_script_hook(skill_script_hook[skill_id], healer_id, target_id)) {
            if (skill_is_repeatable[skill_id] == 1) c_last_skill[healer_id] = skill_id;
            apply_skill_cooldown(healer_id, skill_id);
            return;
        }
    }
    int h_min = skill_heal_min[skill_id];
    int h_max = skill_heal_max[skill_id];
    if (h_max > 0) {
        if (h_max < h_min) h_max = h_min;
        int anom_id = active_quest.anomaly_id;
        int h_mult = (anom_heal_mult && anom_id >= 0 && anom_id < MAX_ANOMALIES) ? anom_heal_mult[anom_id] : 100;
        int heal_amount = (h_max > h_min) ? (h_min + (rand() % (h_max - h_min + 1))) : h_min;
        heal_amount = (heal_amount * h_mult) / 100;
        if (h_mult > 0 && heal_amount < 1) heal_amount = 1;

        bool target_is_enemy = false;
        for (int e = 0; e < gRules.combat_slots; e++) {
            if (enemy_party[e] == target_id) target_is_enemy = true;
        }
        int max_hp = target_is_enemy ? (c_max_hp[target_id] > 0 ? c_max_hp[target_id] : e_bp_hp[c_crew_faction[target_id]]) : get_max_hp(target_id);
        bool low_ally = (!target_is_enemy && (c_crew_health[target_id] * 2 < max_hp || c_deaths_door[target_id] == 1));
        if (!target_is_enemy && c_crew_faction[healer_id] == 9 && low_ally) {
            heal_amount = (heal_amount * 135) / 100;
            c_token_block[target_id]++;
            push_event(EVENT_SYS_MSG, -1, -1, 0, ANSI_COLOR_GREEN ">> [ FIELD TRIAGE ] Emergency boost (+35% Heal, +1 Block)!" ANSI_COLOR_RESET);
        }

        c_crew_health[target_id] += heal_amount;
        if (c_crew_health[target_id] > max_hp) c_crew_health[target_id] = max_hp;

        push_event(EVENT_COMBAT_HEAL, healer_id, target_id, heal_amount, target_name);
    }
    if (!g_in_aoe_followup && c_crew_faction[healer_id] == 12) {
        bool h_is_pl = false;
        for (int p = 0; p < gRules.combat_slots; p++)
            if (active_party[p] == healer_id) h_is_pl = true;
        if (h_is_pl) add_momentum(5);
    }

    int e_type = skill_effect_type[skill_id];
    if (e_type > 0 && e_type <= loaded_status_count) {
        int dur = (skill_effect_dur[skill_id] > 0) ? skill_effect_dur[skill_id] : 2;
        int amt = (skill_effect_amount[skill_id] > 0) ? skill_effect_amount[skill_id] : 1;
        int status_target = (stat_is_riposte[e_type] == 1) ? healer_id : target_id;
        const char* st_tname = target_name;
        if (status_target == healer_id) {
            bool h_is_player = false;
            for (int p = 0; p < gRules.combat_slots; p++) {
                if (active_party[p] == healer_id) h_is_player = true;
            }
            st_tname = h_is_player ? get_hero_name(healer_id) : e_bp_name[c_crew_faction[healer_id]];
        }
        c_status_dur[status_target][e_type] = dur;
        c_status_mag[status_target][e_type] = (stat_is_riposte[e_type] == 1) ? 1 : (c_status_mag[status_target][e_type] + amt);
        char sbark[128];
        snprintf(sbark, sizeof(sbark), ANSI_COLOR_CYAN ">> [ %s ] Applied to %s (%dt)!" ANSI_COLOR_RESET, stat_name[e_type], st_tname, dur);
        push_event(EVENT_SYS_MSG, healer_id, status_target, 0, sbark);
    }
    int p_stress = get_patent_bonus(2);
    if (p_stress > 0) {
        apply_stress(target_id, -p_stress);
        if (c_crew_stress[target_id] < gRules.stress_fervor_min) c_crew_stress[target_id] = gRules.stress_fervor_min;
    }
    if (skill_clears_dots[skill_id] == 1) {
        bool purged_any = false;
        for (int s = 1; s <= loaded_status_count; s++) {
            if (stat_dot_hp[s] > 0 || stat_dot_stress[s] > 0) {
                if (c_status_dur[target_id][s] > 0) purged_any = true;
                c_status_dur[target_id][s] = 0;
                c_status_mag[target_id][s] = 0;
            }
        }
        if (purged_any && c_crew_faction[healer_id] == 9) {
            apply_stress(target_id, -6);
            if (c_crew_stress[target_id] < 0) c_crew_stress[target_id] = 0;
        }
        push_event(EVENT_SYS_MSG, -1, -1, 0, ">> Purged active afflictions!");
    }
    if (skill_apply_block[skill_id] > 0) {
        int blk_target = (skill_apply_guard[skill_id] == 1) ? healer_id : target_id;
        c_token_block[blk_target] += skill_apply_block[skill_id];
        push_event(EVENT_SYS_MSG, -1, -1, 0, ">> Ablative shielding deployed!");
    }
    if (skill_apply_guard[skill_id] == 1 && healer_id != target_id) {
        c_guarded_by[target_id] = healer_id;
        c_guard_dur[target_id] = 2;
        push_event(EVENT_SYS_MSG, -1, -1, 0, ">> Target is now heavily guarded!");
    }
    if (c_deaths_door[target_id] == 1 && c_crew_health[target_id] > 0) {
        c_deaths_door[target_id] = 0;
        dd_checks_taken[target_id] = 0;
        recalc_hero_stats(target_id);
        char bark[128];
        snprintf(bark, sizeof(bark), ">> %s is pulled back from Death-Rattle!", target_name);
        push_event(EVENT_SYS_MSG, -1, -1, 0, bark);
    }
    if (!g_in_aoe_followup) {
        int self_move = skill_self_move[skill_id];
        if (self_move != 0 && (c_crew_health[healer_id] > 0 || c_deaths_door[healer_id] == 1)) {
            shift_entity(healer_id, self_move);
        }
        if (skill_apply_stealth[skill_id] > 0) {
            c_stealth_dur[healer_id] = skill_apply_stealth[skill_id];
            push_event(EVENT_SYS_MSG, -1, -1, 0, ">> The unit slips into the shadows!");
        }
    }
    if (skill_is_repeatable[skill_id] == 1) {
        c_last_skill[healer_id] = skill_id;
    }
    for (int s = 0; s < gRules.skills_per_unit; s++) {
        if (c_skills[healer_id][s] == skill_id) {
            if (skill_cooldown[skill_id] > 0) c_skill_cd[healer_id][s] = skill_cooldown[skill_id];
            break;
        }
    }
}

int predict_target(int current_id) {
    int valid_targets[MAX_COMBAT_SLOTS];
    int vt_count = 0;

    for (int p = 0; p < gRules.combat_slots; p++) {
        int pid = active_party[p];
        if (is_hero_alive(pid) && c_stealth_dur[pid] == 0) {
            valid_targets[vt_count++] = pid;
        }
    }

    if (vt_count == 0) return -1;

    int priority = c_target_priority[current_id];
    if ((rand() % 100) < 10) priority = 0;

    int target_id = -1;
    int mid = gRules.combat_slots / 2;

    if (priority == 1) {
        int pool[MAX_COMBAT_SLOTS], count = 0;
        for (int p = 0; p < mid; p++) {
            int pid = active_party[p];
            if (is_hero_alive(pid) && c_stealth_dur[pid] == 0) pool[count++] = pid;
        }
        if (count > 0) target_id = pool[rand() % count];
    } else if (priority == 2) {
        int pool[MAX_COMBAT_SLOTS], count = 0;
        for (int p = gRules.combat_slots - 1; p >= mid; p--) {
            int pid = active_party[p];
            if (is_hero_alive(pid) && c_stealth_dur[pid] == 0) pool[count++] = pid;
        }
        if (count > 0) target_id = pool[rand() % count];
    } else if (priority == 3) {
        int lowest = 9999;
        for (int p = 0; p < vt_count; p++) {
            if (c_crew_health[valid_targets[p]] < lowest) {
                lowest = c_crew_health[valid_targets[p]];
                target_id = valid_targets[p];
            }
        }
    } else if (priority == 4) {
        int highest = -9999;
        for (int p = 0; p < vt_count; p++) {
            if (c_crew_stress[valid_targets[p]] > highest) {
                highest = c_crew_stress[valid_targets[p]];
                target_id = valid_targets[p];
            }
        }
    }

    if (target_id == -1) target_id = valid_targets[rand() % vt_count];
    return target_id;
}

static int predict_target_for_skill(int current_id, int skill_id) {
    int valid_targets[MAX_COMBAT_SLOTS];
    int vt_count = 0;

    for (int p = 0; p < gRules.combat_slots; p++) {
        int pid = active_party[p];
        if (is_hero_alive(pid) && c_stealth_dur[pid] == 0 && (skill_id <= 0 || skill_target[skill_id][p] == 1)) {
            valid_targets[vt_count++] = pid;
        }
    }
    if (vt_count == 0) {
        for (int p = 0; p < gRules.combat_slots; p++) {
            int pid = active_party[p];
            if (pid != -1 && c_is_wreckage[pid] == 1 && c_crew_health[pid] > 0 && (skill_id <= 0 || skill_target[skill_id][p] == 1)) {
                return pid;
            }
        }
        return -1;
    }

    int priority = c_target_priority[current_id];
    if ((rand() % 100) < 10) priority = 0;

    int target_id = -1;
    int mid = gRules.combat_slots / 2;

    if (priority == 1) {
        int pool[MAX_COMBAT_SLOTS], count = 0;
        for (int p = 0; p < mid; p++) {
            int pid = active_party[p];
            if (is_hero_alive(pid) && c_stealth_dur[pid] == 0 && (skill_id <= 0 || skill_target[skill_id][p] == 1)) {
                pool[count++] = pid;
            }
        }
        if (count > 0) target_id = pool[rand() % count];
    } else if (priority == 2) {
        int pool[MAX_COMBAT_SLOTS], count = 0;
        for (int p = gRules.combat_slots - 1; p >= mid; p--) {
            int pid = active_party[p];
            if (is_hero_alive(pid) && c_stealth_dur[pid] == 0 && (skill_id <= 0 || skill_target[skill_id][p] == 1)) {
                pool[count++] = pid;
            }
        }
        if (count > 0) target_id = pool[rand() % count];
    } else if (priority == 3) {
        int lowest = 9999;
        for (int p = 0; p < vt_count; p++) {
            if (c_crew_health[valid_targets[p]] < lowest) {
                lowest = c_crew_health[valid_targets[p]];
                target_id = valid_targets[p];
            }
        }
    } else if (priority == 4) {
        int highest = -9999;
        for (int p = 0; p < vt_count; p++) {
            if (c_crew_stress[valid_targets[p]] > highest) {
                highest = c_crew_stress[valid_targets[p]];
                target_id = valid_targets[p];
            }
        }
    }

    if (target_id == -1) target_id = valid_targets[rand() % vt_count];
    return target_id;
}

void recycle_combat_entities() {
    memset(dd_checks_taken, 0, sizeof(dd_checks_taken));
    for (int e = 0; e < MAX_COMBAT_SLOTS; e++) {
        int id = enemy_party[e];
        if (id != -1) {
            c_crew_active[id] = 0;
            c_entity_active[id] = 0;
            c_is_wreckage[id] = 0;
            c_crew_health[id] = 0;
            c_crew_faction[id] = 0;
            for (int s = 0; s < MAX_STATUSES; s++) {
                c_status_dur[id][s] = 0;
                c_status_mag[id][s] = 0;
            }
            enemy_party[e] = -1;
        }
    }

    bool cleared_corpse = false;
    for (int p = 0; p < MAX_COMBAT_SLOTS; p++) {
        int pid = active_party[p];
        if (pid > 0 && pid < MAX_ENTITIES) {
            if (c_is_wreckage[pid] == 1) {
                c_crew_health[pid] = -1;
                c_is_wreckage[pid] = 0;
                c_crew_active[pid] = 0;
                for (int j = 0; j < MAX_ENTITIES; j++) {
                    c_affinity[pid][j] = 0;
                    c_affinity[j][pid] = 0;
                }
                active_party[p] = -1;
                cleared_corpse = true;
                continue;
            }
            c_token_vuln[pid] = 0;
            c_token_blind[pid] = 0;
            c_token_combo[pid] = 0;
            c_token_block[pid] = 0;
            c_stealth_dur[pid] = 0;
            c_guard_dur[pid] = 0;
            c_guarded_by[pid] = -1;
            c_overwatch_slot[pid] = -1;
            for (int s = 1; s < MAX_STATUSES; s++) {
                if (stat_excommunicated && stat_excommunicated[s] == 1) continue;
                c_status_dur[pid][s] = 0;
                c_status_mag[pid][s] = 0;
            }
        }
    }
    if (cleared_corpse) compact_party_slots(active_party);

    for (int i = 1; i < MAX_ENTITIES; i++) {
        for (int s = 0; s < MAX_UNIT_SKILLS; s++) c_skill_cd[i][s] = 0;

        if (c_is_wreckage[i] == 1) {
            bool in_active_party = false;
            for (int p = 0; p < gRules.combat_slots; p++) {
                if (active_party[p] == i) in_active_party = true;
            }
            c_is_wreckage[i] = 0;
            if (!in_active_party) {
                c_crew_active[i] = 0;
                c_entity_active[i] = 0;
            }
        }
    }
}

void roll_for_mutilation(int target_id, const char* target_name) {
    if (c_mutilation[target_id] == 0 && loaded_mutilation_count > 0) {
        if ((rand() % 100) < gRules.mutilation_chance_pct) {
            int mut_id = 1 + (rand() % loaded_mutilation_count);
            c_mutilation[target_id] = mut_id;
            char bark[128];
            snprintf(bark, sizeof(bark), ">> [ TRAUMATIC INJURY ] %s has sustained a permanent injury: %s", target_name, mut_name[mut_id]);
            push_event(EVENT_SYS_MSG, -1, -1, 0, bark);

            if (c_eq_slot1[target_id] != 0) {
                int r_id = c_eq_slot1[target_id];
                inventory_reliquaries[r_id]++;
                c_eq_slot1[target_id] = 0;
                c_eq_slot1_xp[target_id] = 0;
                push_event(EVENT_SYS_MSG, -1, -1, 0, ANSI_COLOR_YELLOW ">> The hardware is torn loose! Their equipped gear falls!" ANSI_COLOR_RESET);
            }
            recalc_hero_stats(target_id);
        }
    }
}

void resolve_curio(int c_idx, int actor_id, int item_used) {
    if (curio_lua_hook && curio_lua_hook[c_idx][0] != '\0') {
        if (execute_script_hook(curio_lua_hook[c_idx], actor_id, item_used)) {
            return;
        }
    }
    bool success = false;
    bool triggered_trap = false;

    if (item_used != 0) {
        if (item_used == curio_cleansing_item[c_idx]) {
            success = true;
            push_event(EVENT_SYS_MSG, -1, -1, 0, ANSI_COLOR_GREEN ">> The item triggers a hidden mechanism safely!" ANSI_COLOR_RESET);
        } else {
            push_event(EVENT_SYS_MSG, -1, -1, 0, ANSI_COLOR_YELLOW ">> The item is destroyed, triggering a violent reaction!" ANSI_COLOR_RESET);
            if (curio_wrong_item_punish[c_idx] == 1) triggered_trap = true;
        }
    } else {
        push_event(EVENT_SYS_MSG, -1, -1, 0, ">> Interacting bare-handed...");
        if ((rand() % 100) < curio_bare_chance[c_idx])
            success = true;
        else
            triggered_trap = true;
    }

    if (success) {
        int cur_ctrl = get_sector_controlling_equity(active_quest.location_id);
        if (cur_ctrl > 0 && expedition_telemetry < 100) {
            add_telemetry(20);
            if (expedition_telemetry < 100) {
                char tb[128];
                snprintf(tb, sizeof(tb), ANSI_COLOR_CYAN ">> [%s] Field records recovered (+20 Telemetry: %d/100)" ANSI_COLOR_RESET,
                         eq_ticker[cur_ctrl], expedition_telemetry);
                push_event(EVENT_SYS_MSG, -1, -1, 0, tb);
            }
        }
        if (curio_reward_credits[c_idx] > 0) {
            c_credits[0] += curio_reward_credits[c_idx];
            char bark[128];
            snprintf(bark, sizeof(bark), ">> Extracted %d cr!", curio_reward_credits[c_idx]);
            push_event(EVENT_SYS_MSG, -1, -1, 0, bark);
        }
        if (curio_reward_heal[c_idx] > 0) {
            c_crew_health[actor_id] += curio_reward_heal[c_idx];
            int m_hp = get_max_hp(actor_id);
            if (c_crew_health[actor_id] > m_hp) c_crew_health[actor_id] = m_hp;
            if (c_deaths_door[actor_id] == 1 && c_crew_health[actor_id] > 0) {
                c_deaths_door[actor_id] = 0;
                recalc_hero_stats(actor_id);
            }
            push_event(EVENT_SYS_MSG, -1, -1, 0, ANSI_COLOR_GREEN ">> A soothing vapor restores vitality!" ANSI_COLOR_RESET);
        }
        if (curio_reward_quirk[c_idx] == 1 && loaded_pos_quirk_count > 0 && c_crew_quirk_pos[actor_id] == 0) {
            c_crew_quirk_pos[actor_id] = 1 + (rand() % loaded_pos_quirk_count);
            int m_hp = get_max_hp(actor_id);
            if (c_crew_health[actor_id] > m_hp) c_crew_health[actor_id] = m_hp;
            push_event(EVENT_SYS_MSG, -1, -1, 0, ANSI_COLOR_CYAN ">> The experience instills a permanent positive trait!" ANSI_COLOR_RESET);
        }
    } else if (triggered_trap) {
        char bark[128];
        snprintf(bark, sizeof(bark), ANSI_COLOR_RED ">> IT WAS A TRAP! %s suffers the consequences!" ANSI_COLOR_RESET, get_hero_name(actor_id));
        push_event(EVENT_SYS_MSG, -1, -1, 0, bark);

        if (curio_risk_dmg[c_idx] > 0) apply_damage(actor_id, curio_risk_dmg[c_idx], "Oddity Trap");
        if (curio_risk_stress[c_idx] > 0) apply_stress(actor_id, curio_risk_stress[c_idx]);

        int stat_id = curio_risk_status_id[c_idx];
        if (stat_id > 0 && stat_id < MAX_STATUSES) {
            c_status_dur[actor_id][stat_id] = 3;
            c_status_mag[actor_id][stat_id] = 1;
            push_event(EVENT_STATUS_APPLY, -1, actor_id, 0, stat_name[stat_id]);
        }
        if (curio_reward_quirk[c_idx] == 2 && loaded_neg_quirk_count > 0 && c_crew_quirk_neg[actor_id] == 0) {
            c_crew_quirk_neg[actor_id] = 1 + (rand() % loaded_neg_quirk_count);
            push_event(EVENT_SYS_MSG, -1, -1, 0, ANSI_COLOR_MAGENTA ">> The horror leaves a permanent psychological scar!" ANSI_COLOR_RESET);
        }
    }
}

static bool enemy_allowed_in_location(int e_id, int loc_id) {
    if (e_bp_category[e_id] == 0) return true;
    if (loc_id <= 0 || loc_id >= MAX_LOCATIONS || loc_cat_count[loc_id] == 0) return true;
    for (int c = 0; c < loc_cat_count[loc_id]; c++) {
        if (loc_cat_pool[loc_id][c] == e_bp_category[e_id]) return true;
    }
    return false;
}

static void handle_squad_wipe(const char* go_reason) {
    recycle_combat_entities();
    boss_spawned = 0;
    objective_fight_active = 0;
    objective_haul_pending = 0;
    expedition_telemetry = 0;
    is_extraction = 0;
    if (active_quest.mission_type == 99) {
        trigger_game_over("The Panopticon Death-Squad overwhelmed your defenders and liquidated your charter.");
        return;
    }
    expedition_debriefing(0);
    if (current_state == STATE_MAIN_MENU || current_state == STATE_GAME_OVER || current_state == STATE_VICTORY) return;
    if (current_state == STATE_EXPEDITION && active_quest.mission_type == 99) {
        save_game();
        return;
    }

    int roster_alive = 0;
    for (int i = 1; i < MAX_ENTITIES; i++) {
        if (is_hero_alive(i)) roster_alive++;
    }
    if (roster_alive > 0 || c_credits[0] >= gRules.recruit_cost) {
        current_state = STATE_HQ;
        current_hq_state = HQ_MAIN;
        push_event(EVENT_SYS_MSG, -1, -1, 0,
                   ANSI_COLOR_YELLOW ">> [ VANGUARD LOST ] Returning command to Factorium. Rebuild your squad from reserves." ANSI_COLOR_RESET);
        save_game();
    } else {
        trigger_game_over(go_reason);
    }
}

static bool check_out_of_combat_wipe(void) {
    check_roster_attrition();
    int p_alive = 0;
    for (int p = 0; p < gRules.combat_slots; p++) {
        int pid = active_party[p];
        if (is_hero_alive(pid)) p_alive++;
    }
    if (p_alive == 0) {
        push_event(EVENT_SYS_MSG, -1, -1, 0, ANSI_COLOR_RED ">> TOTAL PARTY WIPE IN THE OUTLANDS." ANSI_COLOR_RESET);
        handle_squad_wipe("Your Vanguard perished to Outland hazards. With no survivors or funds, your charter collapses.");
        return true;
    }
    return false;
}

void update_expedition_logic(float dt, int cmd) {
    switch (exped_state) {
        case EXPED_EVAL_NODE:
            if (gRules.tutorial_enabled && runs_completed == 0 && current_node == 1) {
                push_event(EVENT_SYS_MSG, -1, -1, 0, "\033[1;31m>> PROXIMITY ALERT: HOSTILES INTERCEPTED!\033[0m");
                for (int i = 0; i < MAX_COMBAT_SLOTS; i++) enemy_party[i] = -1;

                current_turn_number = 1;
                memset(dragoon_charged, 0, sizeof(dragoon_charged));
                memset(boss_enraged, 0, sizeof(boss_enraged));
                for (int p = 0; p < gRules.combat_slots; p++) {
                    int pid = active_party[p];
                    if (pid > 0 && !is_dup_in_party(active_party, p, pid) && c_crew_health[pid] > 0) {
                        if (c_crew_faction[pid] == 1) c_token_block[pid] += 1;
                        if (c_crew_faction[pid] == 12) add_momentum(10);
                    }
                }

                int te = (gRules.tutorial_enemy_id > 0 && gRules.tutorial_enemy_id < MAX_ENEMIES) ? gRules.tutorial_enemy_id : 1;
                int fb_sk = (gRules.default_enemy_skill_id > 0 && gRules.default_enemy_skill_id < MAX_SKILLS) ? gRules.default_enemy_skill_id : 1;

                for (int slot = 0; slot < 2; slot++) {
                    int drone_id = -1;
                    for (int i = 1; i < MAX_ENTITIES; i++) {
                        if (c_crew_active[i] == 0 && c_entity_active[i] == 0 && c_is_wreckage[i] == 0) {
                            drone_id = i;
                            break;
                        }
                    }
                    if (drone_id == -1) break;
                    clear_entity_slot(drone_id);
                    enemy_party[slot] = drone_id;
                    c_crew_active[drone_id] = 1;
                    c_entity_active[drone_id] = 1;
                    c_crew_faction[drone_id] = te;
                    c_crew_health[drone_id] = e_bp_hp[te];
                    c_max_hp[drone_id] = c_crew_health[drone_id];
                    c_spd[drone_id] = 1;
                    c_acc[drone_id] = 50;
                    c_dodge[drone_id] = 0;
                    c_min_dmg[drone_id] = 1;
                    c_max_dmg[drone_id] = 2;
                    c_actions[drone_id] = 1;
                    for (int s = 0; s < gRules.skills_per_unit; s++) {
                        c_skills[drone_id][s] = (e_bp_skills && e_bp_skills[te][s] > 0) ? e_bp_skills[te][s] : (s == 0 ? fb_sk : 0);
                        c_skill_cd[drone_id][s] = 0;
                    }
                }

                exped_state = EXPED_COMBAT_TURN_CALC;
                grid_nodes[current_node] = 0;
                break;
            }
            if (grid_nodes[current_node] == 1) {
                push_event(EVENT_SYS_MSG, -1, -1, 0, "BIO-SIGNATURES DETECTED. Prepare for combat!");
                exped_state = EXPED_COMBAT_INIT;
            } else if (grid_nodes[current_node] == 2 && loaded_event_count > 0) {
                active_hazard_roll = 1 + (rand() % loaded_event_count);
                push_event(EVENT_SYS_MSG, -1, -1, 0, event_prompt[active_hazard_roll]);
                exped_state = EXPED_HAZARD_WAIT;
            } else if (grid_nodes[current_node] == 5 && MAX_CURIOS > 1) {
                active_hazard_roll = 1 + (rand() % (MAX_CURIOS - 1));

                int forced_actor = -1;
                int trigger_quirk = curio_forced_quirk_id[active_hazard_roll];

                if (trigger_quirk != 0) {
                    for (int p = 0; p < MAX_COMBAT_SLOTS; p++) {
                        int id = active_party[p];
                        if (id != -1 && c_crew_health[id] > 0 && c_crew_quirk_neg[id] == trigger_quirk) {
                            forced_actor = id;
                            break;
                        }
                    }
                }

                if (forced_actor != -1) {
                    char bark[256];
                    snprintf(bark, sizeof(bark), ANSI_COLOR_RED ">> [ OBSESSION ] %s's trait forces them to seize the %s!" ANSI_COLOR_RESET,
                             get_hero_name(forced_actor), curio_name[active_hazard_roll]);
                    push_event(EVENT_SYS_MSG, -1, -1, 0, bark);

                    resolve_curio(active_hazard_roll, forced_actor, 0);  // Forced Bare-Handed
                    if (check_out_of_combat_wipe()) return;
                    exped_state = EXPED_WAIT_DECISION;
                } else {
                    menu_page = 0;
                    curio_actor_slot = 0;
                    for (int p = 0; p < MAX_COMBAT_SLOTS; p++) {
                        int pid = active_party[p];
                        if (pid != -1 && (c_crew_health[pid] > 0 || c_deaths_door[pid] == 1)) {
                            curio_actor_slot = p;
                            break;
                        }
                    }
                    exped_state = EXPED_CURIO_WAIT;
                }
            } else if (grid_nodes[current_node] == 4) {
                push_event(EVENT_SYS_MSG, -1, -1, 0, "The crew catches their breath in the dark.");
                camp_actions_remaining = gRules.camp_actions_per_bivouac;
                exped_state = EXPED_BIVOUAC_WAIT;
            } else if (grid_nodes[current_node] == 3) {
                if (active_quest.mission_type == 3) {
                    push_event(EVENT_SYS_MSG, -1, -1, 0, "SALVAGE SECURED. No boss awakened.");
                    is_extraction = 1;
                    objective_haul_pending = 1;
                    exped_state = EXPED_COMBAT_WIN;
                } else if (active_quest.mission_type == 2 || active_quest.mission_type == 99) {
                    push_event(EVENT_SYS_MSG, -1, -1, 0, ANSI_COLOR_RED ">> BOSS ENCOUNTER IMMINENT." ANSI_COLOR_RESET);
                    boss_spawned = 1;
                    objective_fight_active = 1;
                    exped_state = EXPED_COMBAT_INIT;
                } else {
                    push_event(EVENT_SYS_MSG, -1, -1, 0,
                               ANSI_COLOR_YELLOW ">> [ SECTOR OBJECTIVE ] Heavy enemy garrison blocks extraction!" ANSI_COLOR_RESET);
                    boss_spawned = 0;
                    objective_fight_active = 1;
                    exped_state = EXPED_COMBAT_INIT;
                }
            } else {
                push_event(EVENT_SYS_MSG, -1, -1, 0, "The corridor is dead and quiet.");
                exped_state = EXPED_WAIT_DECISION;
            }
            grid_nodes[current_node] = 0;
            break;

        case EXPED_HAZARD_WAIT:
            if (cmd >= 1 && cmd <= 4) {
                int h_dmg = event_fail_dmg[active_hazard_roll];
                int s_dmg = event_fail_stress[active_hazard_roll];
                int m_dmg = event_fail_momentum[active_hazard_roll];

                if (cmd == 1) {
                    push_event(EVENT_SYS_MSG, -1, -1, 0, "The Vanguard pushes straight through the hazard!");
                    for (int p = 0; p < gRules.combat_slots; p++) {
                        int pid = active_party[p];
                        if (pid != -1 && !is_dup_in_party(active_party, p, pid) && (c_crew_health[pid] > 0 || c_deaths_door[pid] == 1)) {
                            if (h_dmg > 0) apply_damage(pid, h_dmg, get_hero_name(pid));
                            if (s_dmg > 0) apply_stress(pid, s_dmg);
                        }
                    }
                    if (m_dmg > 0) add_momentum(-m_dmg);
                } else if (cmd == 2) {
                    if (squad_momentum >= 15) {
                        add_momentum(-15);
                        push_event(EVENT_SYS_MSG, -1, -1, 0, ">> The squad forces a detour around the hazard (-15 Momentum).");
                    } else {
                        push_event(EVENT_SYS_MSG, -1, -1, 0,
                                   ANSI_COLOR_RED ">> Too exhausted to detour! The squad stumbles into the hazard!" ANSI_COLOR_RESET);
                        for (int p = 0; p < gRules.combat_slots; p++) {
                            int pid = active_party[p];
                            if (pid != -1 && !is_dup_in_party(active_party, p, pid) && (c_crew_health[pid] > 0 || c_deaths_door[pid] == 1)) {
                                if (h_dmg > 0) apply_damage(pid, h_dmg, get_hero_name(pid));
                                if (s_dmg > 0) apply_stress(pid, s_dmg);
                            }
                        }
                    }
                } else if (cmd == 3) {
                    int req_class = event_bypass_id[active_hazard_roll];
                    bool has_class = false;
                    for (int p = 0; p < MAX_COMBAT_SLOTS; p++) {
                        int pid = active_party[p];
                        if (pid != -1 && (c_crew_health[pid] > 0 || c_deaths_door[pid] == 1) && c_crew_faction[pid] == req_class) {
                            has_class = true;
                            break;
                        }
                    }

                    if (req_class > 0 && has_class) {
                        push_event(EVENT_SYS_MSG, -1, -1, 0, event_bypass_prompt[active_hazard_roll]);
                    } else {
                        push_event(EVENT_SYS_MSG, -1, -1, 0,
                                   ANSI_COLOR_RED ">> [ FAILED ] No living squad member has the required training!" ANSI_COLOR_RESET);
                        for (int p = 0; p < gRules.combat_slots; p++) {
                            int pid = active_party[p];
                            if (pid != -1 && !is_dup_in_party(active_party, p, pid) && (c_crew_health[pid] > 0 || c_deaths_door[pid] == 1)) {
                                if (h_dmg > 0) apply_damage(pid, h_dmg, get_hero_name(pid));
                                if (s_dmg > 0) apply_stress(pid, s_dmg);
                            }
                        }
                    }
                } else if (cmd == 4) {
                    int wc_id = (h_dmg > 0) ? gRules.hazard_dmg_item_id : gRules.hazard_stress_item_id;  // 5=Breach Charge, 6=Signal Jammer
                    if (wc_id > 0 && wc_id < MAX_ITEMS && ship_cargo[wc_id] > 0) {
                        ship_cargo[wc_id]--;
                        char bark[128];
                        if (wc_id == gRules.hazard_dmg_item_id) {
                            snprintf(bark, sizeof(bark),
                                     ANSI_COLOR_GREEN ">> [ BREACH ] Detonated 1 %s to blast cleanly through the hazard!" ANSI_COLOR_RESET,
                                     item_name[wc_id]);
                        } else {
                            snprintf(bark, sizeof(bark),
                                     ANSI_COLOR_CYAN ">> [ JAMMED ] Expended 1 %s to scramble and neutralize the hazard!" ANSI_COLOR_RESET,
                                     item_name[wc_id]);
                        }
                        push_event(EVENT_SYS_MSG, -1, -1, 0, bark);
                    } else {
                        char bark[128];
                        snprintf(bark, sizeof(bark), ANSI_COLOR_RED ">> You have no %s in your pack!" ANSI_COLOR_RESET,
                                 (wc_id < MAX_ITEMS ? item_name[wc_id] : "Supplies"));
                        push_event(EVENT_SYS_MSG, -1, -1, 0, bark);
                        break;
                    }
                }
                if (event_lua_hook && event_lua_hook[active_hazard_roll][0] != '\0') {
                    broadcast_lua_event(event_lua_hook[active_hazard_roll], cmd);
                }
                if (check_out_of_combat_wipe()) return;
                exped_state = EXPED_WAIT_DECISION;
                save_game();
            }
            break;
        case EXPED_CURIO_WAIT:
            if (cmd == 5) {
                int cur_id = active_party[curio_actor_slot];
                for (int step = 1; step <= gRules.combat_slots; step++) {
                    int next = (curio_actor_slot + step) % gRules.combat_slots;
                    int nid = active_party[next];
                    if (nid != -1 && nid != cur_id && (c_crew_health[nid] > 0 || c_deaths_door[nid] == 1)) {
                        curio_actor_slot = next;
                        break;
                    }
                }
                break;
            } else if (cmd == 4) {
                if (c_cargo_intel[0] > 0) {
                    c_cargo_intel[0]--;
                    int req_item = curio_cleansing_item[active_hazard_roll];

                    const char* req_name = (req_item > 0 && req_item < MAX_ITEMS) ? item_name[req_item] : "Unknown Paradigm";

                    char bark[128];
                    snprintf(bark, sizeof(bark), ANSI_COLOR_CYAN ">> [ SCANNED ] The mechanism requires: %s" ANSI_COLOR_RESET, req_name);
                    push_event(EVENT_SYS_MSG, -1, -1, 0, bark);
                } else {
                    push_event(EVENT_SYS_MSG, -1, -1, 0, ">> No Intel in the cargo hold.");
                }
                break;
            } else if (cmd == 91 && menu_page > 0) {
                menu_page--;
            } else if (cmd == 92) {
                menu_page++;
            } else if (cmd == 3 || (cmd >= 11 && cmd < 10 + MAX_ITEMS) || cmd == 1) {
                int c_idx = active_hazard_roll;

                int living_heroes[MAX_COMBAT_SLOTS];
                int lh_count = 0;
                for (int p = 0; p < MAX_COMBAT_SLOTS; p++) {
                    int pid = active_party[p];
                    if (pid != -1 && (c_crew_health[pid] > 0 || c_deaths_door[pid] == 1)) living_heroes[lh_count++] = pid;
                }

                if (lh_count == 0 || cmd == 3) {
                    push_event(EVENT_SYS_MSG, -1, -1, 0, ">> You leave the object undisturbed.");
                    exped_state = EXPED_WAIT_DECISION;
                    break;
                }

                int actor_id = active_party[curio_actor_slot];
                if (actor_id == -1 || (c_crew_health[actor_id] <= 0 && c_deaths_door[actor_id] == 0)) {
                    actor_id = living_heroes[0];
                }
                int item_used = 0;

                if (cmd > 10 && cmd < 10 + MAX_ITEMS) {
                    item_used = cmd - 10;
                    if (ship_cargo[item_used] > 0) {
                        ship_cargo[item_used]--;
                    } else {
                        push_event(EVENT_SYS_MSG, -1, -1, 0, ">> You do not possess the selected item.");
                        break;
                    }
                }
                resolve_curio(c_idx, actor_id, item_used);
                if (check_out_of_combat_wipe()) return;
                exped_state = EXPED_WAIT_DECISION;
                save_game();
            }

            break;

        case EXPED_BIVOUAC_WAIT:
            if (cmd == 0) {
                push_event(EVENT_SYS_MSG, -1, -1, 0, "Packing up and moving out.");
                exped_state = EXPED_WAIT_DECISION;
                save_game();
            } else if (cmd >= 1 && cmd <= gRules.combat_slots) {
                if (camp_actions_remaining <= 0) {
                    push_event(EVENT_SYS_MSG, -1, -1, 0, ANSI_COLOR_RED ">> No time remaining. You must break camp." ANSI_COLOR_RESET);
                } else {
                    int id = active_party[cmd - 1];
                    if (id != -1 && (c_crew_health[id] > 0 || c_deaths_door[id] == 1)) {
                        int c_id = c_crew_faction[id];
                        if (c_id <= 0 || c_id >= MAX_CAMP_SKILLS || !camp_skill_name || camp_skill_name[c_id][0] == '\0') {
                            push_event(EVENT_SYS_MSG, -1, -1, 0, ">> This indenture has no field camp routine.");
                            break;
                        }
                        int cost = camp_skill_cost[c_id];
                        int rat_id = gRules.rations_item_id;
                        if (rat_id > 0 && rat_id < MAX_ITEMS && ship_cargo[rat_id] >= cost) {
                            ship_cargo[rat_id] -= cost;
                            camp_actions_remaining--;
                            int s_type = camp_skill_type[c_id];
                            int amount = camp_skill_amount[c_id];
                            int s_target = camp_skill_target[c_id];

                            for (int p = 0; p < gRules.combat_slots; p++) {
                                int t_id = active_party[p];
                                if (t_id != -1 && !is_dup_in_party(active_party, p, t_id) && (c_crew_health[t_id] > 0 || c_deaths_door[t_id] == 1)) {
                                    if (s_target == 0 && t_id != id) continue;

                                    if (s_type == 1) {
                                        c_temp_acc[t_id] += amount;
                                        c_temp_dodge[t_id] += amount;
                                        recalc_hero_stats(t_id);
                                    } else if (s_type == 2) {
                                        c_crew_health[t_id] += amount;
                                        int m_hp = get_max_hp(t_id);
                                        if (c_crew_health[t_id] > m_hp) c_crew_health[t_id] = m_hp;
                                        if (c_deaths_door[t_id] == 1 && c_crew_health[t_id] > 0) {
                                            c_deaths_door[t_id] = 0;
                                            recalc_hero_stats(t_id);
                                        }
                                    } else if (s_type == 4) {
                                        c_crew_stress[t_id] -= amount;
                                        if (c_crew_stress[t_id] < 0) c_crew_stress[t_id] = 0;
                                    }
                                }
                            }
                            if (camp_skill_lua_hook && camp_skill_lua_hook[c_id][0] != '\0') {
                                broadcast_lua_event(camp_skill_lua_hook[c_id], id);
                            }
                            save_game();
                            const char* scope = (s_target == 0) ? "Self" : "Party";
                            char eff_desc[48];
                            if (s_type == 1)
                                snprintf(eff_desc, sizeof(eff_desc), "+%d ACC/DDG", amount);
                            else if (s_type == 2)
                                snprintf(eff_desc, sizeof(eff_desc), "+%d HP", amount);
                            else if (s_type == 4)
                                snprintf(eff_desc, sizeof(eff_desc), "-%d Dread", amount);
                            else
                                snprintf(eff_desc, sizeof(eff_desc), "Camp Routine");
                            char msg[160];
                            snprintf(msg, sizeof(msg), ANSI_COLOR_GREEN ">> %s executes %s (%s: %s) [%d camp actions left]." ANSI_COLOR_RESET,
                                     get_hero_name(id), camp_skill_name[c_id], scope, eff_desc, camp_actions_remaining);
                            push_event(EVENT_SYS_MSG, -1, -1, 0, msg);
                        } else
                            push_event(EVENT_SYS_MSG, -1, -1, 0, "Insufficient Sacrament Rations!");
                    }
                }
            }

            break;

        case EXPED_COMBAT_INIT:
            impetus_surge_actor = -1;
            retreat_fails = 0;
            memset(dragoon_charged, 0, sizeof(dragoon_charged));
            memset(dd_checks_taken, 0, sizeof(dd_checks_taken));
            memset(boss_enraged, 0, sizeof(boss_enraged));
            srand((unsigned int)time(NULL) ^ (clock() << 8));
            for (int i = 0; i < MAX_COMBAT_SLOTS; i++) enemy_party[i] = -1;
            int start_seen[MAX_COMBAT_SLOTS], start_cnt = 0;
            for (int p = 0; p < gRules.combat_slots; p++) {
                int pid = active_party[p];
                if (pid > 0 && (c_crew_health[pid] > 0 || c_deaths_door[pid] == 1)) {
                    bool dup = false;
                    for (int k = 0; k < start_cnt; k++)
                        if (start_seen[k] == pid) dup = true;
                    if (!dup) {
                        start_seen[start_cnt++] = pid;
                        if (c_crew_faction[pid] == 1) c_token_block[pid] += 1;  // Breacher Siege-Ram
                        if (c_crew_faction[pid] == 12) add_momentum(10);        // Envoy Patronage
                    }
                }
            }

            if (active_quest.mission_type == 99) {
                active_quest.difficulty_modifier = 3;
                push_event(EVENT_SYS_MSG, -1, -1, 0,
                           ANSI_COLOR_RED ">> [ HOSTILE TAKEOVER ] The Panopticon Death-Squad has arrived!" ANSI_COLOR_RESET);
            }

            int tier = active_quest.difficulty_modifier;
            if (tier < 1) tier = 1;
            if (tier > 3) tier = 3;

            float hp_dmg_mult = (active_quest.mission_type == 99) ? 1.50f : (tier == 1 ? 1.0f : (tier == 2 ? 1.15f : 1.30f));
            int acc_bonus = (tier == 1) ? 0 : (tier == 2 ? 10 : 20);
            int crit_bonus = (tier == 1) ? 0 : (tier == 2 ? 5 : 10);
            int res_bonus = (tier == 1) ? 0 : (tier == 2 ? 15 : 30);

            int budget = (runs_completed == 0) ? 2 : (tier == 1 ? 4 : (tier == 2 ? 7 : 10));
            if (objective_fight_active == 1 && boss_spawned == 0) budget += 2;
            if (boss_spawned == 1) budget += 3;
            if (is_extraction == 1) budget += 2;
            if (active_quest.mission_type == 99) budget = 20;

            int effective_tier = (boss_spawned == 1) ? 3 : tier;
            bool spawned_real_boss = false;
            int slot_index = 0;

            int chosen_enc = -1;
            int enc_tier = (active_quest.mission_type == 99) ? 99 : effective_tier;
            if (!(gRules.tutorial_enabled && runs_completed == 0) && loaded_encounter_count > 0) {
                int enc_pool[MAX_ENCOUNTERS], enc_cnt = 0, total_w = 0;
                for (int k = 0; k < loaded_encounter_count; k++) {
                    EncounterDef* e = &encounters[k];
                    if (e->slot_count <= 0 || e->weight <= 0) continue;
                    if (enc_tier == 99) {
                        if (e->tier != 99) continue;
                    } else {
                        if (e->tier != 0 && e->tier != enc_tier) continue;
                    }
                    if (e->location_id != 0 && e->location_id != active_quest.location_id) continue;
                    if (e->is_boss != boss_spawned) continue;
                    enc_pool[enc_cnt++] = k;
                    total_w += e->weight;
                }
                if (enc_cnt > 0 && total_w > 0) {
                    int roll = rand() % total_w, acc_w = 0;
                    for (int k = 0; k < enc_cnt; k++) {
                        acc_w += encounters[enc_pool[k]].weight;
                        if (roll < acc_w) {
                            chosen_enc = enc_pool[k];
                            break;
                        }
                    }
                }
            }
            int enc_pos = 0;
            while (slot_index < gRules.combat_slots &&
                   (chosen_enc != -1 ? (enc_pos < encounters[chosen_enc].slot_count)
                                     : (budget > 0 || (runs_completed > 0 && slot_index == 1 && !spawned_real_boss)))) {
                int id = -1;
                for (int i = 1; i < MAX_ENTITIES; i++) {
                    if (c_crew_active[i] == 0 && c_entity_active[i] == 0 && c_is_wreckage[i] == 0) {
                        id = i;
                        break;
                    }
                }
                if (id == -1) break;

                int e_type = -1;
                float rev_buff = 1.0f;
                int rem_slots = gRules.combat_slots - slot_index;

                if (chosen_enc != -1) {
                    e_type = encounters[chosen_enc].slots[enc_pos++];
                    if (e_type <= 0 || e_type >= MAX_ENEMIES || strlen(e_bp_name[e_type]) == 0 || e_bp_size_slots[e_type] > rem_slots) {
                        continue;
                    }
                } else if (gRules.tutorial_enabled && runs_completed == 0) {
                    e_type = (gRules.tutorial_enemy_id > 0 && gRules.tutorial_enemy_id < MAX_ENEMIES) ? gRules.tutorial_enemy_id : 1;
                } else if (boss_spawned == 1 && !spawned_real_boss && active_quest.mission_type != 99) {
                    int bpool[64], bcnt = 0;
                    for (int e = 1; e < MAX_ENEMIES && bcnt < 64; e++) {
                        if (strlen(e_bp_name[e]) > 0 && is_boss_blueprint(e) && e_bp_size_slots[e] <= rem_slots &&
                            enemy_allowed_in_location(e, active_quest.location_id)) {
                            bpool[bcnt++] = e;
                        }
                    }
                    if (bcnt == 0) {
                        for (int e = 1; e < MAX_ENEMIES && bcnt < 64; e++) {
                            if (strlen(e_bp_name[e]) > 0 && is_boss_blueprint(e) && e_bp_size_slots[e] <= rem_slots) bpool[bcnt++] = e;
                        }
                    }
                    if (bcnt == 0) break;
                    e_type = bpool[rand() % bcnt];
                    spawned_real_boss = true;
                } else if (active_quest.mission_type != 99 && boss_spawned == 0 && active_revenant_id > 0 && active_revenant_id < MAX_ENEMIES &&
                           e_bp_name[active_revenant_id][0] != '\0' && e_bp_size_slots[active_revenant_id] <= rem_slots &&
                           (rand() % 100) < gRules.revenant_return_chance_pct) {
                    e_type = active_revenant_id;
                    rev_buff = gRules.revenant_stat_mult;
                    active_revenant_id = 0;
                    push_event(EVENT_SYS_MSG, -1, -1, 0,
                               ANSI_COLOR_MAGENTA ">> [ REVENANT ] A scarred survivor returns to hunt your Vanguard!" ANSI_COLOR_RESET);
                } else {
                    int pool[256];
                    int p_count = 0;
                    int max_t = (boss_spawned == 1 && active_quest.mission_type != 99) ? 2 : effective_tier;
                    for (int e = 1; e < MAX_ENEMIES && p_count < 256; e++) {
                        if (e == gRules.tutorial_enemy_id) continue;
                        if (is_boss_blueprint(e) && active_quest.mission_type != 99) continue;
                        bool cat_ok = (active_quest.mission_type == 99) ? (e_bp_category[e] == gRules.finale_enemy_category)
                                                                        : enemy_allowed_in_location(e, active_quest.location_id);
                        int eff_budget = (budget > 0) ? budget : 1;
                        if (strlen(e_bp_name[e]) > 0 && e_bp_tier[e] <= max_t && e_bp_size_slots[e] <= rem_slots &&
                            e_bp_threat_cost[e] <= eff_budget && cat_ok) {
                            pool[p_count++] = e;
                        }
                    }
                    if (p_count == 0 && slot_index <= 1) {
                        for (int e = 1; e < MAX_ENEMIES && p_count < 256; e++) {
                            if (e == gRules.tutorial_enemy_id) continue;
                            if (is_boss_blueprint(e) && active_quest.mission_type != 99) continue;
                            bool cat_ok = (active_quest.mission_type == 99) ? (e_bp_category[e] == gRules.finale_enemy_category)
                                                                            : enemy_allowed_in_location(e, active_quest.location_id);
                            if (strlen(e_bp_name[e]) > 0 && e_bp_tier[e] <= max_t && e_bp_size_slots[e] <= rem_slots && cat_ok) {
                                pool[p_count++] = e;
                            }
                        }
                    }
                    if (p_count == 0 && slot_index == 0) {
                        for (int e = 1; e < MAX_ENEMIES && p_count < 256; e++) {
                            if (e == gRules.tutorial_enemy_id || is_boss_blueprint(e)) continue;
                            if (strlen(e_bp_name[e]) > 0 && e_bp_size_slots[e] <= rem_slots) {
                                pool[p_count++] = e;
                            }
                        }
                    }
                    if (p_count == 0) break;
                    e_type = pool[rand() % p_count];
                }

                int size = (e_bp_size_slots[e_type] > 0) ? e_bp_size_slots[e_type] : 1;
                int cost = (e_bp_threat_cost[e_type] > 0) ? e_bp_threat_cost[e_type] : 1;
                budget -= cost;
                clear_entity_slot(id);
                c_crew_active[id] = 1;
                c_entity_active[id] = 1;
                c_crew_faction[id] = e_type;
                c_is_wreckage[id] = 0;

                c_crew_health[id] = (int)(e_bp_hp[e_type] * hp_dmg_mult * rev_buff);
                c_max_hp[id] = c_crew_health[id];
                c_spd[id] = (int)(e_bp_spd[e_type] * rev_buff);
                c_acc[id] = e_bp_acc[e_type] + acc_bonus;
                c_dodge[id] = e_bp_dodge[e_type];
                c_crit[id] = e_bp_crit[e_type] + crit_bonus;
                c_min_dmg[id] = (int)(e_bp_min_dmg[e_type] * hp_dmg_mult * rev_buff);
                c_max_dmg[id] = (int)(e_bp_max_dmg[e_type] * hp_dmg_mult * rev_buff);
                c_target_priority[id] = e_bp_target_priority[e_type];
                c_actions[id] = e_bp_actions[e_type];
                c_res_breach[id] = e_bp_res_breach[e_type] + res_bonus;
                c_res_plasma[id] = e_bp_res_plasma[e_type] + res_bonus;
                c_res_stun[id] = e_bp_res_stun[e_type] + res_bonus;
                c_res_move[id] = e_bp_res_move[e_type] + res_bonus;
                c_res_bleed[id] = e_bp_res_bleed[e_type] + res_bonus;
                c_res_blight[id] = e_bp_res_blight[e_type] + res_bonus;
                c_res_debuff[id] = e_bp_res_debuff[e_type] + res_bonus;
                int fb_sk = (gRules.default_enemy_skill_id > 0 && gRules.default_enemy_skill_id < MAX_SKILLS) ? gRules.default_enemy_skill_id : 1;
                bool has_any_sk = false;
                for (int s = 0; s < gRules.skills_per_unit; s++) {
                    int sk = (e_bp_skills) ? e_bp_skills[e_type][s] : 0;
                    c_skills[id][s] = sk;
                    c_skill_cd[id][s] = 0;
                    if (sk > 0 && sk < MAX_SKILLS) has_any_sk = true;
                }
                if (!has_any_sk) c_skills[id][0] = fb_sk;

                if (!is_boss_blueprint(e_type) && e_bp_spd[e_type] >= 9 && e_bp_dodge[e_type] >= 16) {
                    c_stealth_dur[id] = 2;
                }
                for (int s = 0; s < size; s++) {
                    enemy_party[slot_index + s] = id;
                }
                slot_index += size;
            }

            int avg_spd = 0, spd_count = 0;
            for (int p = 0; p < gRules.combat_slots; p++) {
                int pid = active_party[p];
                if (pid != -1 && !is_dup_in_party(active_party, p, pid) && c_crew_health[pid] > 0) {
                    avg_spd += c_spd[pid];
                    spd_count++;
                }
            }
            if (spd_count > 0) avg_spd /= spd_count;

            int ambush_chance = (sector_escalation / 2) - (avg_spd * 2);
            if (ambush_chance < 5) ambush_chance = 5;

            int augur_lvl = get_facility_bonus(2);
            if (augur_lvl >= 3) {
                ambush_chance = 0;
            } else if (augur_lvl == 2) {
                ambush_chance /= 2;
            }

            if ((rand() % 100) < ambush_chance) {
                push_event(EVENT_SYS_MSG, -1, -1, 0,
                           ANSI_COLOR_RED "[ AMBUSHED ]" ANSI_COLOR_RESET " The enemy caught you off guard! Formation scattered!");
                typedef struct {
                    int id;
                    int size;
                } AmbushBlock;
                AmbushBlock blocks[MAX_COMBAT_SLOTS];
                int bcnt = 0;
                for (int i = 0; i < gRules.combat_slots; i++) {
                    int id = active_party[i];
                    if (id == -1) continue;
                    if (bcnt > 0 && blocks[bcnt - 1].id == id) {
                        blocks[bcnt - 1].size++;
                    } else {
                        blocks[bcnt].id = id;
                        blocks[bcnt].size = 1;
                        bcnt++;
                    }
                }
                for (int i = 0; i < bcnt; i++) {
                    int r = rand() % bcnt;
                    AmbushBlock tmp = blocks[i];
                    blocks[i] = blocks[r];
                    blocks[r] = tmp;
                }
                int slot = 0;
                for (int i = 0; i < bcnt; i++) {
                    for (int s = 0; s < blocks[i].size && slot < gRules.combat_slots; s++) {
                        active_party[slot++] = blocks[i].id;
                    }
                }
                while (slot < gRules.combat_slots) active_party[slot++] = -1;
            }

            for (int p = 0; p < gRules.combat_slots; p++) {
                int id = active_party[p];
                if (id != -1 && !is_dup_in_party(active_party, p, id) && c_crew_health[id] > 0 && c_crew_quirk_pos[id] > 0) {
                    int f_val = quirk_pos_fervor[c_crew_quirk_pos[id]];
                    if (f_val > 0) {
                        c_crew_stress[id] -= f_val;
                        if (c_crew_stress[id] < gRules.stress_fervor_min) c_crew_stress[id] = gRules.stress_fervor_min;
                        char bark[128];
                        snprintf(bark, sizeof(bark), ANSI_COLOR_YELLOW ">> [ FERVOR ] %s enters the fray in full battle-fervor!" ANSI_COLOR_RESET,
                                 get_hero_name(id));
                        push_event(EVENT_SYS_MSG, -1, -1, 0, bark);
                    }
                }
            }
            current_turn_number = 1;
            exped_state = EXPED_COMBAT_TURN_CALC;
            break;

        case EXPED_COMBAT_TURN_CALC: {
            compact_party_slots(active_party);

            int p_alive = 0, e_alive = 0;
            for (int p = 0; p < gRules.combat_slots; p++) {
                int pid = active_party[p];
                if (is_hero_alive(pid)) p_alive++;
            }

            for (int e = 0; e < gRules.combat_slots; e++)
                if (enemy_party[e] != -1 && c_crew_health[enemy_party[e]] > 0 && c_is_wreckage[enemy_party[e]] == 0) e_alive++;

            if (p_alive == 0) {
                push_event(EVENT_SYS_MSG, -1, -1, 0, "TOTAL PARTY KILL.");
                handle_squad_wipe("Your entire roster was wiped out in the void. With no crew and mounting debt, your charter collapses.");
                return;
            }
            if (e_alive == 0) {
                if (boss_spawned == 1 || objective_fight_active == 1) {
                    boss_spawned = 0;
                    objective_fight_active = 0;
                    objective_haul_pending = 1;
                    is_extraction = 1;
                    push_event(EVENT_SYS_MSG, -1, -1, 0,
                               ANSI_COLOR_GREEN ">> [ OBJECTIVE COMPLETE ] Extract anytime, or press deeper for plunder." ANSI_COLOR_RESET);
                }
                exped_state = EXPED_COMBAT_WIN;
                break;
            }

            broadcast_lua_event("on_round_start", -1);
            if (req_lua_hook) {
                for (int p = 0; p < gRules.combat_slots; p++) {
                    int pid = active_party[p];
                    if (!is_hero_alive(pid) || is_dup_in_party(active_party, p, pid)) continue;
                    int r1 = c_eq_slot1[pid], r2 = c_eq_slot2[pid];
                    if (r1 > 0 && r1 < MAX_RELIQUARIES && req_lua_hook[r1][0] != '\0')
                        execute_script_hook(req_lua_hook[r1], pid, current_turn_number);
                    if (r2 > 0 && r2 < MAX_RELIQUARIES && req_lua_hook[r2][0] != '\0')
                        execute_script_hook(req_lua_hook[r2], pid, current_turn_number);
                }
            }
            resolve_checks_this_round = 0;
            for (int i = 0; i < MAX_ENTITIES; i++) {
                if ((c_crew_active[i] == 1 || c_entity_active[i] == 1) && (c_crew_health[i] > 0 || c_deaths_door[i] == 1)) {
                    for (int s = 0; s < gRules.skills_per_unit; s++) {
                        if (c_skill_cd[i][s] > 0) c_skill_cd[i][s]--;
                    }
                    if (c_stealth_dur[i] > 0) c_stealth_dur[i]--;
                    if (c_guard_dur[i] > 0) c_guard_dur[i]--;
                }
            }
            int stall_limit = (boss_spawned == 1 || active_quest.mission_type == 99) ? gRules.stall_turn_limit_boss : gRules.stall_turn_limit;
            if (current_turn_number > stall_limit) {
                add_momentum(-5);
                sector_escalation += 10;
                push_event(
                    EVENT_SYS_MSG, -1, -1, 0,
                    ANSI_COLOR_YELLOW
                    ">> The battle drags on, the din of combat drawing more and more attention... (-5 Momentum, +10 Escalation)" ANSI_COLOR_RESET);
            }

            if (current_turn_number > gRules.revenant_turn_trigger && active_revenant_id == 0 && boss_spawned == 0 && objective_fight_active == 0 &&
                active_quest.mission_type != 99) {
                bool revenant_created = false;
                for (int e = 0; e < gRules.combat_slots; e++) {
                    int id = enemy_party[e];
                    if (id != -1 && c_is_wreckage[id] == 0 && c_crew_health[id] > 0 && c_crew_faction[id] > 0) {
                        active_revenant_id = c_crew_faction[id];
                        c_crew_health[id] = -1;
                        c_crew_active[id] = 0;
                        c_entity_active[id] = 0;
                        enemy_party[e] = -1;
                        revenant_created = true;
                    }
                }
                if (revenant_created) {
                    push_event(EVENT_SYS_MSG, -1, -1, 0,
                               ANSI_COLOR_MAGENTA ">> [ REVENANT ] Wounded hostiles slip into the dark, swearing vengeance..." ANSI_COLOR_RESET);
                    exped_state = EXPED_COMBAT_WIN;
                    break;
                }
            }

            combat_combatant_count = 0;
            int turn_rolls[MAX_COMBAT_SLOTS * 4];
            for (int p = 0; p < gRules.combat_slots; p++) {
                int id = active_party[p];
                if (is_hero_alive(id)) {
                    bool already_queued = false;
                    for (int q = 0; q < combat_combatant_count; q++) {
                        if (combat_turn_order[q] == id) already_queued = true;
                    }

                    if (!already_queued) {
                        int p_actions = 1;
                        for (int s = 1; s <= loaded_status_count; s++) {
                            if (c_status_dur[id][s] > 0 && stat_is_overclocked[s] == 1) p_actions++;
                        }

                        int eff_spd = c_spd[id];
                        if (c_crew_stress[id] >= 50 && c_crew_stress[id] < 100) eff_spd += 2;  // Brinksmanship speed surge
                        for (int s = 1; s <= loaded_status_count; s++) {
                            if (c_status_dur[id][s] > 0 && stat_spd_mod[s] != 0) {
                                eff_spd += (stat_spd_mod[s] * c_status_mag[id][s]);
                            }
                        }
                        if (eff_spd < 1) eff_spd = 1;

                        for (int a = 0; a < p_actions; a++) {
                            combat_turn_order[combat_combatant_count] = id;
                            turn_rolls[combat_combatant_count] = (eff_spd * 10) + (rand() % 20) - (a * 30);
                            combat_combatant_count++;
                        }
                    }
                }
            }
            for (int e = 0; e < gRules.combat_slots; e++) {
                int id = enemy_party[e];
                if (id != -1 && c_crew_health[id] > 0 && c_is_wreckage[id] == 0) {
                    bool already_queued = false;
                    for (int q = 0; q < combat_combatant_count; q++) {
                        if (combat_turn_order[q] == id) already_queued = true;
                    }

                    if (!already_queued) {
                        int eff_spd = c_spd[id];
                        for (int s = 1; s <= loaded_status_count; s++) {
                            if (c_status_dur[id][s] > 0 && stat_spd_mod[s] != 0) {
                                eff_spd += (stat_spd_mod[s] * c_status_mag[id][s]);
                            }
                        }
                        if (eff_spd < 1) eff_spd = 1;

                        int actions = c_actions[id];
                        for (int a = 0; a < actions; a++) {
                            combat_turn_order[combat_combatant_count] = id;
                            turn_rolls[combat_combatant_count] = (eff_spd * 10) + (rand() % 20) - (a * 30);
                            combat_combatant_count++;
                        }
                    }
                }
            }
            // Sort by Initiative
            for (int i = 0; i < combat_combatant_count - 1; i++) {
                for (int j = 0; j < combat_combatant_count - i - 1; j++) {
                    if (turn_rolls[j] < turn_rolls[j + 1]) {
                        int tr = turn_rolls[j];
                        turn_rolls[j] = turn_rolls[j + 1];
                        turn_rolls[j + 1] = tr;
                        int to = combat_turn_order[j];
                        combat_turn_order[j] = combat_turn_order[j + 1];
                        combat_turn_order[j + 1] = to;
                    }
                }
            }

            current_combatant_index = 0;
            exped_state = EXPED_COMBAT_EVAL_ACTOR;
            break;
        }

        case EXPED_COMBAT_EVAL_ACTOR: {
            check_roster_attrition();

            int p_alive = 0, e_alive = 0;
            for (int p = 0; p < gRules.combat_slots; p++) {
                int pid = active_party[p];
                if (is_hero_alive(pid)) p_alive++;
            }
            for (int e = 0; e < gRules.combat_slots; e++)
                if (enemy_party[e] != -1 && c_crew_health[enemy_party[e]] > 0 && c_is_wreckage[enemy_party[e]] == 0) e_alive++;

            if (p_alive == 0 || e_alive == 0) {
                exped_state = EXPED_COMBAT_TURN_CALC;
                break;
            }

            if (current_combatant_index >= combat_combatant_count) {
                current_turn_number++;
                exped_state = EXPED_COMBAT_TURN_CALC;
                break;
            }

            int current_id = combat_turn_order[current_combatant_index];
            if (current_id <= 0 || current_id >= MAX_ENTITIES || (c_crew_health[current_id] <= 0 && c_deaths_door[current_id] == 0) ||
                c_is_wreckage[current_id] == 1) {
                current_combatant_index++;
                break;
            }
            if (impetus_surge_actor != -1 && current_id != impetus_surge_actor) {
                impetus_surge_actor = -1;
            }
            broadcast_lua_event("on_turn_start", current_id);
            bool is_stunned = is_entity_stunned(current_id);
            process_active_statuses(current_id);
            check_roster_attrition();

            if ((c_crew_health[current_id] <= 0 && c_deaths_door[current_id] == 0) || c_is_wreckage[current_id] == 1) {
                current_combatant_index++;
                break;
            }

            if (is_stunned) {
                push_event(EVENT_SYS_MSG, -1, -1, 0, ANSI_COLOR_YELLOW ">> They are staggered and lose their turn!" ANSI_COLOR_RESET);
                current_combatant_index++;
                break;
            }

            bool is_player = false;
            for (int p = 0; p < gRules.combat_slots; p++) {
                if (active_party[p] == current_id) is_player = true;
            }
            if (is_player) {
                exped_state = EXPED_COMBAT_WAIT_SKILL;
                save_game();
            } else {
                exped_state = EXPED_COMBAT_ENEMY_ACT;
            }
            break;
        }

        case EXPED_COMBAT_WAIT_SKILL:
            if (cmd == 29) {
                menu_page = 0;
                exped_state = EXPED_LOG_VIEW;
            } else if (cmd == 25) {
                int current_id = combat_turn_order[current_combatant_index];
                apply_stress(current_id, 5);
                char bark[128];
                snprintf(bark, sizeof(bark), ANSI_COLOR_YELLOW ">> %s hesitates! (+5 Dread)" ANSI_COLOR_RESET, get_hero_name(current_id));
                push_event(EVENT_SYS_MSG, -1, -1, 0, bark);

                current_combatant_index++;
                exped_state = EXPED_COMBAT_EVAL_ACTOR;
            } else if (cmd == 26) {
                exped_state = EXPED_COMBAT_WAIT_MOVE;
            } else if (cmd == 27) {
                if (active_quest.mission_type == 99) {
                    push_event(EVENT_SYS_MSG, -1, -1, 0,
                               ANSI_COLOR_RED ">> Airlocks are sealed! There is no retreat from the Panopticon!" ANSI_COLOR_RESET);
                    break;
                }
                int current_id = combat_turn_order[current_combatant_index];
                int retreat_odds = gRules.retreat_chance_pct + (retreat_fails * 10) + get_patent_bonus(3);
                if (retreat_odds > 95) retreat_odds = 95;
                if ((rand() % 100) < retreat_odds) {
                    retreat_fails = 0;
                    push_event(EVENT_SYS_MSG, -1, -1, 0, ANSI_COLOR_RED ">> [ FALL BACK ] The squad breaks and flees in terror!" ANSI_COLOR_RESET);
                    for (int p = 0; p < gRules.combat_slots; p++) {
                        int pid = active_party[p];
                        if (pid != -1 && !is_dup_in_party(active_party, p, pid) && (c_crew_health[pid] > 0 || c_deaths_door[pid] == 1))
                            apply_stress(pid, 20);
                    }
                    squad_momentum = 0;
                    recycle_combat_entities();

                    if (boss_spawned == 1 || objective_fight_active == 1) {
                        grid_nodes[current_node] = 3;
                        boss_spawned = 0;
                        objective_fight_active = 0;
                    } else {
                        grid_nodes[current_node] = 1;
                    }
                    if (current_node > 0) {
                        current_node--;
                        distance_remaining++;
                    }
                    if (check_out_of_combat_wipe()) return;

                    exped_state = EXPED_WAIT_DECISION;
                    save_game();
                } else {
                    retreat_fails++;
                    char bark[128];
                    snprintf(bark, sizeof(bark), ANSI_COLOR_YELLOW ">> Retreat failed! Next attempt: %d%%" ANSI_COLOR_RESET,
                             (retreat_odds + 10 > 95) ? 95 : retreat_odds + 10);
                    push_event(EVENT_SYS_MSG, -1, -1, 0, bark);
                    apply_stress(current_id, 5);
                    current_combatant_index++;
                    exped_state = EXPED_COMBAT_EVAL_ACTOR;
                }
            } else if (cmd == 28) {
                exped_state = EXPED_INSPECT_TARGET;
            } else if (cmd == 30) {
                int current_id = combat_turn_order[current_combatant_index];
                if (current_id != impetus_surge_actor) {
                    impetus_surge_actor = -1;
                }
                bool already_surged =
                    (current_combatant_index + 1 < combat_combatant_count && combat_turn_order[current_combatant_index + 1] == current_id);

                if (already_surged) {
                    push_event(EVENT_SYS_MSG, -1, -1, 0, ANSI_COLOR_YELLOW ">> Already overclocked for a follow-up action!" ANSI_COLOR_RESET);
                } else if (squad_momentum < gRules.impetus_momentum_cost) {
                    char bark[128];
                    snprintf(bark, sizeof(bark), ANSI_COLOR_RED ">> Insufficient Momentum (%d required)." ANSI_COLOR_RESET,
                             gRules.impetus_momentum_cost);
                    push_event(EVENT_SYS_MSG, -1, -1, 0, bark);
                } else if (combat_combatant_count < MAX_COMBAT_SLOTS * 4) {
                    add_momentum(gRules.impetus_momentum_cost * -1);
                    impetus_surge_actor = current_id;

                    for (int i = combat_combatant_count; i > current_combatant_index + 1; i--) {
                        combat_turn_order[i] = combat_turn_order[i - 1];
                    }
                    combat_turn_order[current_combatant_index + 1] = current_id;
                    combat_combatant_count++;

                    // -10 stress for the hero
                    apply_stress(current_id, -10);
                    if (c_crew_stress[current_id] < gRules.stress_fervor_min) c_crew_stress[current_id] = gRules.stress_fervor_min;

                    char bark[128];
                    snprintf(bark, sizeof(bark), ANSI_COLOR_YELLOW ">> [ IMPETUS ] %s surges! (+1 Action, -10 Dread)" ANSI_COLOR_RESET,
                             get_hero_name(current_id));
                    push_event(EVENT_SYS_MSG, -1, -1, 0, bark);
                }
            } else if (cmd >= 1 && cmd <= gRules.skills_per_unit) {
                int current_id = combat_turn_order[current_combatant_index];
                pending_skill_id = c_skills[current_id][cmd - 1];
                if (pending_skill_id <= 0 || pending_skill_id >= MAX_SKILLS) break;

                bool can_launch = false;
                for (int p = 0; p < gRules.combat_slots; p++) {
                    if (active_party[p] == current_id && skill_launch[pending_skill_id][p] == 1) {
                        can_launch = true;
                        break;
                    }
                }

                if (c_skill_cd[current_id][cmd - 1] > 0) {
                    audio_play_sfx("ui_denied");
                    push_event(EVENT_SYS_MSG, -1, -1, 0, ANSI_COLOR_RED ">> Skill is currently on cooldown!" ANSI_COLOR_RESET);
                } else if (!can_launch) {
                    audio_play_sfx("ui_denied");
                    push_event(EVENT_SYS_MSG, -1, -1, 0, ANSI_COLOR_RED ">> Cannot fire from this rank! Reposition first." ANSI_COLOR_RESET);
                } else if (pending_skill_id != 0) {
                    if (skill_is_aoe[pending_skill_id] == 1) {
                        bool is_heal = (skill_is_heal[pending_skill_id] == 1);
                        int aoe_targets[MAX_COMBAT_SLOTS];
                        int aoe_t_cnt = 0;
                        for (int i = 0; i < gRules.combat_slots; i++) {
                            if (skill_target[pending_skill_id][i] != 1) continue;
                            int t_id = is_heal ? active_party[i] : enemy_party[i];
                            bool valid_t = is_heal ? is_hero_alive(t_id) : (t_id != -1 && c_crew_health[t_id] > 0);
                            if (valid_t) {
                                bool already = false;
                                for (int k = 0; k < aoe_t_cnt; k++)
                                    if (aoe_targets[k] == t_id) already = true;
                                if (!already) aoe_targets[aoe_t_cnt++] = t_id;
                            }
                        }
                        if (aoe_t_cnt == 0) {
                            audio_play_sfx("ui_denied");
                            push_event(EVENT_SYS_MSG, -1, -1, 0, ANSI_COLOR_RED ">> No valid targets in range!" ANSI_COLOR_RESET);
                            break;
                        }
                        g_in_aoe_attack = !is_heal;
                        g_aoe_self_applied = false;
                        for (int k = 0; k < aoe_t_cnt; k++) {
                            if (c_crew_health[current_id] <= 0 && c_deaths_door[current_id] == 0) break;
                            int t_id = aoe_targets[k];
                            if (c_crew_health[t_id] <= 0 && !(is_heal && c_deaths_door[t_id] == 1)) continue;
                            g_in_aoe_followup = (k > 0);
                            if (is_heal) {
                                execute_heal(current_id, t_id, pending_skill_id, get_hero_name(t_id));
                            } else {
                                execute_attack(current_id, t_id, pending_skill_id, e_bp_name[c_crew_faction[t_id]]);
                            }
                        }
                        g_in_aoe_followup = false;
                        g_in_aoe_attack = false;
                        g_aoe_self_applied = false;
                        if (!is_heal) {
                            c_token_blind[current_id] = 0;
                            dragoon_charged[current_id] = 0;
                            if (skill_self_move[pending_skill_id] != 0 && (c_crew_health[current_id] > 0 || c_deaths_door[current_id] == 1)) {
                                shift_entity(current_id, skill_self_move[pending_skill_id]);
                            }
                        }
                        current_combatant_index++;
                        exped_state = EXPED_COMBAT_EVAL_ACTOR;
                    } else {
                        bool is_heal = (skill_is_heal[pending_skill_id] == 1);
                        int valid_count = 0, only_tid = -1;
                        int seen_tids[MAX_COMBAT_SLOTS], seen_cnt = 0;
                        for (int i = 0; i < gRules.combat_slots; i++) {
                            int tid = is_heal ? active_party[i] : enemy_party[i];
                            bool ok = is_heal ? (is_hero_alive(tid) && skill_target[pending_skill_id][i] == 1 &&
                                                 !(skill_apply_guard[pending_skill_id] == 1 && tid == current_id))
                                              : (tid != -1 && c_crew_health[tid] > 0 && skill_target[pending_skill_id][i] == 1 &&
                                                 (c_stealth_dur[tid] == 0 || skill_clears_stealth[pending_skill_id] == 1));
                            if (ok) {
                                bool dup = false;
                                for (int k = 0; k < seen_cnt; k++)
                                    if (seen_tids[k] == tid) dup = true;
                                if (!dup) {
                                    seen_tids[seen_cnt++] = tid;
                                    valid_count++;
                                    only_tid = tid;
                                }
                            }
                        }

                        if (valid_count == 0) {
                            audio_play_sfx("ui_denied");
                            push_event(EVENT_SYS_MSG, -1, -1, 0, ANSI_COLOR_RED ">> No valid targets in range!" ANSI_COLOR_RESET);
                        } else if (valid_count == 1 && !is_heal) {
                            execute_attack(current_id, only_tid, pending_skill_id, e_bp_name[c_crew_faction[only_tid]]);
                            current_combatant_index++;
                            exped_state = EXPED_COMBAT_EVAL_ACTOR;
                        } else {
                            exped_state = EXPED_COMBAT_WAIT_TARGET;
                        }
                    }
                }
            }
            break;
        case EXPED_COMBAT_WAIT_TARGET:
            if (cmd == 0)
                exped_state = EXPED_COMBAT_WAIT_SKILL;
            else if (cmd >= 1 && cmd <= gRules.combat_slots) {
                int current_id = combat_turn_order[current_combatant_index];
                bool is_heal = (skill_is_heal[pending_skill_id] == 1);
                int target_id = is_heal ? active_party[cmd - 1] : enemy_party[cmd - 1];
                bool valid = is_heal ? (is_hero_alive(target_id) && skill_target[pending_skill_id][cmd - 1] == 1 &&
                                        !(skill_apply_guard[pending_skill_id] == 1 && target_id == current_id))
                                     : (target_id != -1 && c_crew_health[target_id] > 0 && skill_target[pending_skill_id][cmd - 1] == 1 &&
                                        (c_stealth_dur[target_id] == 0 || skill_clears_stealth[pending_skill_id] == 1));

                if (valid) {
                    if (is_heal)
                        execute_heal(current_id, target_id, pending_skill_id, get_hero_name(target_id));
                    else
                        execute_attack(current_id, target_id, pending_skill_id, e_bp_name[c_crew_faction[target_id]]);
                    current_combatant_index++;
                    exped_state = EXPED_COMBAT_EVAL_ACTOR;
                }
            }
            break;
        case EXPED_COMBAT_CONFIRM_TARGET:
            if (cmd == 0)
                exped_state = EXPED_COMBAT_WAIT_TARGET;
            else if (cmd == 1) {
                int current_id = combat_turn_order[current_combatant_index];
                int target_id = (skill_is_heal[pending_skill_id] == 1) ? active_party[pending_target_slot] : enemy_party[pending_target_slot];
                bool is_heal = (skill_is_heal[pending_skill_id] == 1);
                if (target_id != -1 && (c_crew_health[target_id] > 0 || (is_heal && c_deaths_door[target_id] == 1))) {
                    if (skill_is_heal[pending_skill_id] == 1)
                        execute_heal(current_id, target_id, pending_skill_id, get_hero_name(target_id));
                    else
                        execute_attack(current_id, target_id, pending_skill_id, e_bp_name[c_crew_faction[target_id]]);

                    current_combatant_index++;
                    exped_state = EXPED_COMBAT_EVAL_ACTOR;
                }
            }
            break;

        case EXPED_INSPECT_TARGET:
            if (cmd == 0) {
                exped_state = EXPED_COMBAT_WAIT_SKILL;
            } else if (cmd >= 1 && cmd <= gRules.combat_slots * 2) {
                bool is_ally = (cmd <= gRules.combat_slots);
                int slot = is_ally ? (cmd - 1) : (cmd - 1 - gRules.combat_slots);
                int tid = is_ally ? active_party[slot] : enemy_party[slot];
                if (tid != -1 && (c_crew_health[tid] > 0 || (is_ally && c_deaths_door[tid] == 1))) {
                    const char* name = is_ally ? get_hero_name(tid) : e_bp_name[c_crew_faction[tid]];
                    int max_hp = is_ally
                                     ? get_max_hp(tid)
                                     : ((c_is_wreckage[tid] == 1) ? e_bp_hp[0] : (c_max_hp[tid] > 0 ? c_max_hp[tid] : e_bp_hp[c_crew_faction[tid]]));
                    char line1[128], line2[128];
                    snprintf(line1, sizeof(line1), ANSI_COLOR_CYAN "[ %s ] HP:%d/%d | SPD:%d ACC:%d DDG:%d CRIT:%d%% DMG:%d-%d" ANSI_COLOR_RESET,
                             name, c_crew_health[tid], max_hp, c_spd[tid], c_acc[tid], c_dodge[tid], c_crit[tid], c_min_dmg[tid], c_max_dmg[tid]);
                    snprintf(line2, sizeof(line2), "  ARM -> Breach:%d%% Plasma:%d%% | RES -> Bld:%d%% Cor:%d%% Stn:%d%% Mov:%d%%", c_res_breach[tid],
                             c_res_plasma[tid], c_res_bleed[tid], c_res_blight[tid], c_res_stun[tid], c_res_move[tid]);
                    push_event(EVENT_SYS_MSG, -1, -1, 0, line1);
                    push_event(EVENT_SYS_MSG, -1, -1, 0, line2);
                }
            }
            break;

        case EXPED_COMBAT_WAIT_MOVE:
            if (cmd == 1 || cmd == 2) {
                int cid = combat_turn_order[current_combatant_index];
                int before_slot = -1;
                for (int p = 0; p < gRules.combat_slots; p++) {
                    if (active_party[p] == cid) {
                        before_slot = p;
                        break;
                    }
                }
                shift_entity(cid, (cmd == 1) ? -1 : 1);
                int after_slot = -1;
                for (int p = 0; p < gRules.combat_slots; p++) {
                    if (active_party[p] == cid) {
                        after_slot = p;
                        break;
                    }
                }
                if (after_slot == before_slot) {
                    audio_play_sfx("ui_denied");
                    push_event(EVENT_SYS_MSG, -1, -1, 0, ANSI_COLOR_RED ">> Cannot move further in that direction!" ANSI_COLOR_RESET);
                    exped_state = EXPED_COMBAT_WAIT_SKILL;
                } else {
                    current_combatant_index++;
                    exped_state = EXPED_COMBAT_EVAL_ACTOR;
                }
            } else if (cmd == 0) {
                exped_state = EXPED_COMBAT_WAIT_SKILL;
            }
            break;
        case EXPED_LOG_VIEW:
            if (cmd == 0)
                exped_state = EXPED_COMBAT_WAIT_SKILL;
            else if (cmd == 91 && menu_page > 0)
                menu_page--;
            else if (cmd == 92)
                menu_page++;
            break;
        case EXPED_COMBAT_ENEMY_ACT:
            ai_decision_timer -= dt;
            if (ai_decision_timer <= 0.0f) {
                int current_id = combat_turn_order[current_combatant_index];

                int enemy_slot = -1;
                for (int i = 0; i < MAX_COMBAT_SLOTS; i++) {
                    if (enemy_party[i] == current_id) {
                        enemy_slot = i;
                        break;
                    }
                }

                int ef = c_crew_faction[current_id];
                if (is_boss_blueprint(ef) && boss_enraged[current_id] == 0 && c_max_hp[current_id] > 0 &&
                    c_crew_health[current_id] * 2 <= c_max_hp[current_id]) {
                    boss_enraged[current_id] = 1;
                    c_token_block[current_id] += 2;
                    for (int st = 1; st <= loaded_status_count; st++) {
                        if (stat_is_riposte[st] == 1 && (ef == 12 || ef == 33)) {
                            c_status_dur[current_id][st] = 2;
                            c_status_mag[current_id][st] = 1;
                        } else if (stat_is_blood_frenzy[st] == 1 && (ef == 8 || ef == 19 || ef == 36)) {
                            c_status_dur[current_id][st] = 3;
                            c_status_mag[current_id][st] = 1;
                        } else if (stat_is_aegis[st] == 1 && (ef == 4 || ef == 16)) {
                            c_status_dur[current_id][st] = 2;
                            c_status_mag[current_id][st] = 2;
                        }
                    }
                    char pbark[160];
                    audio_play_sfx("boss_phase");
                    snprintf(pbark, sizeof(pbark), ANSI_COLOR_RED ">> [ BOSS PHASE ] %s surges in desperation (+2 Block & Stance)!" ANSI_COLOR_RESET,
                             e_bp_name[ef]);
                    push_event(EVENT_SYS_MSG, -1, -1, 0, pbark);
                }

                bool any_enemy_injured = false;
                for (int e = 0; e < gRules.combat_slots; e++) {
                    int aid = enemy_party[e];
                    if (aid != -1 && c_is_wreckage[aid] == 0 && c_crew_health[aid] > 0 && c_max_hp[aid] > 0 &&
                        c_crew_health[aid] * 4 < c_max_hp[aid] * 3) {
                        any_enemy_injured = true;
                        break;
                    }
                }

                int ready_skills[MAX_UNIT_SKILLS], ready_cnt = 0;
                int launchable_skills[MAX_UNIT_SKILLS], launch_cnt = 0;
                int reposition_skills[MAX_UNIT_SKILLS], repo_cnt = 0;
                int launch_only[MAX_UNIT_SKILLS], launch_only_cnt = 0;
                for (int s = 0; s < gRules.skills_per_unit; s++) {
                    int sk = c_skills[current_id][s];
                    if (sk > 0 && sk < MAX_SKILLS && c_skill_cd[current_id][s] == 0) {
                        if (skill_is_heal[sk] == 1 && skill_heal_max[sk] > 0 && !any_enemy_injured) continue;
                        ready_skills[ready_cnt++] = sk;
                        bool has_tgt = (skill_is_heal[sk] == 1);
                        if (!has_tgt) {
                            for (int p = 0; p < gRules.combat_slots; p++) {
                                int pid = active_party[p];
                                if (pid != -1 && (c_crew_health[pid] > 0 || c_deaths_door[pid] == 1) &&
                                    (skill_is_aoe[sk] == 1 || c_stealth_dur[pid] == 0) && skill_target[sk][p] == 1) {
                                    has_tgt = true;
                                    break;
                                }
                            }
                        }
                        if (enemy_slot == -1 || skill_launch[sk][enemy_slot] == 1) {
                            launch_only[launch_only_cnt++] = sk;
                            if (has_tgt) launchable_skills[launch_cnt++] = sk;
                        } else if (has_tgt) {
                            reposition_skills[repo_cnt++] = sk;
                        }
                    }
                }

                int fb_sk = (gRules.default_enemy_skill_id > 0 && gRules.default_enemy_skill_id < MAX_SKILLS) ? gRules.default_enemy_skill_id : 1;
                int r_skill = (launch_cnt > 0)        ? launchable_skills[rand() % launch_cnt]
                              : (repo_cnt > 0)        ? reposition_skills[rand() % repo_cnt]
                              : (launch_only_cnt > 0) ? launch_only[rand() % launch_only_cnt]
                              : (ready_cnt > 0)       ? ready_skills[rand() % ready_cnt]
                                                      : fb_sk;

                bool did_reposition = false;
                if (enemy_slot != -1 && skill_launch[r_skill][enemy_slot] == 0) {
                    int best_slot = -1, best_dist = 99;
                    for (int s = 0; s < gRules.combat_slots; s++) {
                        if (skill_launch[r_skill][s] == 1) {
                            int d = abs(s - enemy_slot);
                            if (d < best_dist) {
                                best_dist = d;
                                best_slot = s;
                            }
                        }
                    }
                    int shift_dir = (best_slot != -1) ? ((best_slot < enemy_slot) ? -1 : 1) : ((rand() % 2 == 0) ? 1 : -1);
                    shift_entity(current_id, shift_dir);

                    int after_slot = -1;
                    for (int i = 0; i < gRules.combat_slots; i++) {
                        if (enemy_party[i] == current_id) {
                            after_slot = i;
                            break;
                        }
                    }
                    if (after_slot != enemy_slot) {
                        did_reposition = true;
                        push_event(EVENT_SYS_MSG, -1, -1, 0,
                                   ANSI_COLOR_YELLOW ">> Hostile repositions to secure a valid firing angle!" ANSI_COLOR_RESET);
                    } else {
                        r_skill = (launch_only_cnt > 0) ? launch_only[rand() % launch_only_cnt] : fb_sk;
                    }
                }
                if (!did_reposition && c_crew_health[current_id] > 0 && c_is_wreckage[current_id] == 0) {
                    if (skill_is_heal[r_skill] == 1) {
                        int heal_target = current_id;
                        int lowest_hp = 9999;
                        for (int e = 0; e < MAX_COMBAT_SLOTS; e++) {
                            int ally_id = enemy_party[e];
                            if (ally_id != -1 && c_is_wreckage[ally_id] == 0 && c_crew_health[ally_id] > 0 && c_crew_health[ally_id] < lowest_hp) {
                                lowest_hp = c_crew_health[ally_id];
                                heal_target = ally_id;
                            }
                        }
                        execute_heal(current_id, heal_target, r_skill, e_bp_name[c_crew_faction[heal_target]]);
                    } else if (skill_is_aoe[r_skill] == 1) {
                        int aoe_raw[MAX_COMBAT_SLOTS], aoe_eff[MAX_COMBAT_SLOTS];
                        int aoe_cnt = 0;
                        for (int i = 0; i < gRules.combat_slots; i++) {
                            if (skill_target[r_skill][i] != 1) continue;
                            int t_id = active_party[i];
                            if (t_id != -1 && (c_crew_health[t_id] > 0 || c_deaths_door[t_id] == 1)) {
                                int eff_id = t_id;
                                if (c_guard_dur[t_id] > 0 && c_guarded_by[t_id] != -1) {
                                    int prot = c_guarded_by[t_id];
                                    if ((c_crew_health[prot] > 0 || c_deaths_door[prot] == 1) && c_is_wreckage[prot] == 0 &&
                                        !is_entity_stunned(prot)) {
                                        eff_id = prot;
                                    }
                                }
                                bool dup = false;
                                for (int k = 0; k < aoe_cnt; k++)
                                    if (aoe_eff[k] == eff_id) dup = true;
                                if (!dup) {
                                    aoe_raw[aoe_cnt] = t_id;
                                    aoe_eff[aoe_cnt] = eff_id;
                                    aoe_cnt++;
                                }
                            }
                        }
                        if (aoe_cnt > 0) {
                            push_event(EVENT_SYS_MSG, -1, -1, 0, ANSI_COLOR_RED ">> AREA OF EFFECT ATTACK!" ANSI_COLOR_RESET);
                            g_in_aoe_attack = true;
                            g_aoe_self_applied = false;
                            for (int k = 0; k < aoe_cnt; k++) {
                                if (c_crew_health[current_id] <= 0 || c_is_wreckage[current_id] == 1) break;
                                int t_id = aoe_raw[k];
                                int eff_id = aoe_eff[k];
                                if (c_crew_health[t_id] <= 0 && c_deaths_door[t_id] == 0) continue;
                                g_in_aoe_followup = (k > 0);
                                execute_attack(current_id, t_id, r_skill, get_hero_name(t_id));
                                if (g_last_attack_hit && c_is_wreckage[eff_id] == 0) {
                                    int hit_dread =
                                        (c_target_priority[current_id] == 4) ? (gRules.stress_enemy_hit * 2) : (gRules.stress_enemy_hit / 3);
                                    if (hit_dread < 2) hit_dread = 2;
                                    apply_stress(eff_id, hit_dread);
                                }
                            }
                            g_in_aoe_followup = false;
                            g_in_aoe_attack = false;
                            g_aoe_self_applied = false;
                            if (skill_self_move[r_skill] != 0 && c_crew_health[current_id] > 0 && c_is_wreckage[current_id] == 0) {
                                shift_entity(current_id, skill_self_move[r_skill]);
                            }
                            c_token_blind[current_id] = 0;
                        } else if (enemy_slot > 0) {
                            shift_entity(current_id, -1);
                            push_event(EVENT_SYS_MSG, -1, -1, 0,
                                       ANSI_COLOR_YELLOW ">> Hostile forces its way forward through the wreckage!" ANSI_COLOR_RESET);
                        } else {
                            push_event(EVENT_SYS_MSG, -1, -1, 0, ANSI_COLOR_YELLOW ">> Hostile finds no targets in firing range!" ANSI_COLOR_RESET);
                        }
                    } else {
                        int target_id = predict_target_for_skill(current_id, r_skill);
                        if (target_id != -1) {
                            int eff_id = target_id;
                            if (c_guard_dur[target_id] > 0 && c_guarded_by[target_id] != -1) {
                                int prot = c_guarded_by[target_id];
                                if ((c_crew_health[prot] > 0 || c_deaths_door[prot] == 1) && c_is_wreckage[prot] == 0 && !is_entity_stunned(prot)) {
                                    eff_id = prot;
                                }
                            }
                            execute_attack(current_id, target_id, r_skill, get_hero_name(target_id));
                            if (g_last_attack_hit && c_is_wreckage[eff_id] == 0) {
                                int hit_dread = (c_target_priority[current_id] == 4) ? (gRules.stress_enemy_hit * 2) : (gRules.stress_enemy_hit / 3);
                                if (hit_dread < 2) hit_dread = 2;
                                apply_stress(eff_id, hit_dread);
                            }
                        } else {
                            int fallback_tid = predict_target(current_id);
                            if (enemy_slot > 0) {
                                shift_entity(current_id, -1);
                                push_event(EVENT_SYS_MSG, -1, -1, 0,
                                           ANSI_COLOR_YELLOW ">> Hostile forces its way forward through the wreckage!" ANSI_COLOR_RESET);
                            } else if (fallback_tid != -1) {
                                int eff_id = fallback_tid;
                                if (c_guard_dur[fallback_tid] > 0 && c_guarded_by[fallback_tid] != -1) {
                                    int prot = c_guarded_by[fallback_tid];
                                    if ((c_crew_health[prot] > 0 || c_deaths_door[prot] == 1) && c_is_wreckage[prot] == 0 &&
                                        !is_entity_stunned(prot)) {
                                        eff_id = prot;
                                    }
                                }
                                execute_attack(current_id, fallback_tid, r_skill, get_hero_name(fallback_tid));
                                if (g_last_attack_hit && c_is_wreckage[eff_id] == 0) {
                                    int hit_dread =
                                        (c_target_priority[current_id] == 4) ? (gRules.stress_enemy_hit * 2) : (gRules.stress_enemy_hit / 3);
                                    if (hit_dread < 2) hit_dread = 2;
                                    apply_stress(eff_id, hit_dread);
                                }
                            } else {
                                push_event(EVENT_SYS_MSG, -1, -1, 0,
                                           ANSI_COLOR_YELLOW ">> Hostile scans the shadows, unable to lock onto stealthed targets!" ANSI_COLOR_RESET);
                            }
                        }
                    }
                }

                current_combatant_index++;
                exped_state = EXPED_COMBAT_EVAL_ACTOR;
                ai_decision_timer = 0.6f;
            }
            break;

        case EXPED_COMBAT_WIN:
            if (cmd == 1) {
                recycle_combat_entities();
                if (active_quest.mission_type == 99) {
                    boss_spawned = 0;
                    objective_fight_active = 0;
                    objective_haul_pending = 0;
                    is_extraction = 0;
                    int win_eq = (gRules.win_equity_id > 0 && gRules.win_equity_id <= loaded_equity_count) ? gRules.win_equity_id : 1;
                    if (eq_shares_owned[win_eq] >= campaign_win_shares) {
                        trigger_victory();
                    } else {
                        for (int i = 1; i < MAX_ENTITIES; i++) {
                            if (c_crew_active[i] == 1 && c_crew_health[i] < 0) {
                                c_crew_active[i] = 0;
                                for (int j = 0; j < MAX_ENTITIES; j++) {
                                    c_affinity[i][j] = 0;
                                    c_affinity[j][i] = 0;
                                }
                                for (int p = 0; p < MAX_COMBAT_SLOTS; p++) {
                                    if (active_party[p] == i) active_party[p] = -1;
                                }
                            } else if (c_crew_active[i] == 1) {
                                if (c_crew_stress[i] < 0) c_crew_stress[i] = 0;
                                c_is_exalted[i] = 0;
                                c_temp_acc[i] = 0;
                                c_temp_dodge[i] = 0;
                                recalc_hero_stats(i);
                            }
                        }
                        compact_party_slots(active_party);
                        active_quest.mission_type = 1;
                        current_state = STATE_HQ;
                        current_hq_state = HQ_MAIN;
                        push_event(
                            EVENT_SYS_MSG, -1, -1, 0,
                            ANSI_COLOR_GREEN
                            ">> [ BREACH REPELLED ] The Panopticon Liquidators lie dead. Your charter survives another cycle." ANSI_COLOR_RESET);
                        save_game();
                    }
                    break;
                }

                int tier = active_quest.difficulty_modifier;
                if (tier < 1) tier = 1;
                bool is_objective_haul = (objective_haul_pending == 1);
                bool is_boss_hunt = (is_objective_haul && active_quest.mission_type == 2);
                objective_haul_pending = 0;

                int base_bounty = (35 + (rand() % 30)) * tier;
                if (is_objective_haul) base_bounty *= 2;
                c_credits[0] += base_bounty;

                int rolls = 1 + tier + (is_objective_haul ? 1 : 0);
                int total_weight = 0;
                for (int l = 1; l <= loaded_loot_count; l++) {
                    if (loot_drop_chance[l] > 0) total_weight += loot_drop_chance[l];
                }
                if (total_weight > 0) {
                    for (int r = 0; r < rolls; r++) {
                        int roll = rand() % total_weight;
                        int acc = 0;
                        for (int l = 1; l <= loaded_loot_count; l++) {
                            acc += loot_drop_chance[l];
                            if (roll < acc) {
                                int val = (loot_value[l] * (100 + (tier - 1) * 35)) / 100;
                                c_credits[0] += val;
                                char bark[128];
                                snprintf(bark, sizeof(bark), ANSI_COLOR_YELLOW ">> Looted %s (+%d cr)" ANSI_COLOR_RESET, loot_name[l], val);
                                push_event(EVENT_SYS_MSG, -1, -1, 0, bark);
                                break;
                            }
                        }
                    }
                }

                int salvage_amt = is_objective_haul ? (1 + tier) : (1 + (rand() % tier));
                int salv = gRules.salvage_item_id;
                if (salv > 0 && salv < MAX_ITEMS) {
                    ship_cargo[salv] += salvage_amt;
                    session_salvage_extracted += salvage_amt;
                }
                if ((rand() % 100) < 45) {
                    int sup_id = (rand() % 2 == 0) ? gRules.build_resource_item_id : gRules.rations_item_id;
                    if (sup_id > 0 && sup_id < MAX_ITEMS) {
                        int sup_amt = 1 + (rand() % 2);
                        ship_cargo[sup_id] += sup_amt;
                        char s_bark[128];
                        snprintf(s_bark, sizeof(s_bark), ANSI_COLOR_GREEN ">> Scavenged +%d %s" ANSI_COLOR_RESET, sup_amt, item_name[sup_id]);
                        push_event(EVENT_SYS_MSG, -1, -1, 0, s_bark);
                    }
                }

                char sum_bark[128];
                snprintf(sum_bark, sizeof(sum_bark), ANSI_COLOR_CYAN ">> Haul Secured: +%d cr bounty, +%d %s" ANSI_COLOR_RESET, base_bounty,
                         salvage_amt, (salv > 0 && salv < MAX_ITEMS ? item_name[salv] : "Salvage"));
                push_event(EVENT_SYS_MSG, -1, -1, 0, sum_bark);
                int ctrl_eq = get_sector_controlling_equity(active_quest.location_id);
                if (ctrl_eq > 0 && expedition_telemetry < 100) {
                    int tel_gain = is_boss_hunt ? 100 : (25 + (10 * tier));
                    int before = expedition_telemetry;
                    add_telemetry(tel_gain);
                    if (expedition_telemetry < 100 && expedition_telemetry > before) {
                        char tel_bark[128];
                        snprintf(tel_bark, sizeof(tel_bark), ANSI_COLOR_CYAN ">> [%s] Field Telemetry: +%d (%d/100 -> Outlook)" ANSI_COLOR_RESET,
                                 eq_ticker[ctrl_eq], tel_gain, expedition_telemetry);
                        push_event(EVENT_SYS_MSG, -1, -1, 0, tel_bark);
                    }
                }

                int rel_chance = is_objective_haul ? 100 : (tier == 1 ? 15 : (tier == 2 ? 30 : 50));
                if (loaded_req_count > 0 && (rand() % 100) < rel_chance) {
                    int valid_reqs[256];
                    int v_count = 0;
                    for (int r = 1; r < MAX_RELIQUARIES && v_count < 256; r++) {
                        if (strlen(req_name[r]) == 0) continue;
                        if (is_boss_hunt && req_rarity[r] < 4) continue;
                        if (!is_boss_hunt && req_rarity[r] >= 4) continue;
                        valid_reqs[v_count++] = r;
                    }
                    if (v_count == 0) {
                        for (int r = 1; r < MAX_RELIQUARIES && v_count < 256; r++) {
                            if (strlen(req_name[r]) > 0) valid_reqs[v_count++] = r;
                        }
                    }
                    if (v_count > 0) {
                        int r_id = valid_reqs[rand() % v_count];
                        inventory_reliquaries[r_id]++;
                        if (is_boss_hunt) inventory_reliquaries_decrypted[r_id] = 1;
                        char r_bark[128];
                        snprintf(r_bark, sizeof(r_bark),
                                 is_boss_hunt ? ANSI_COLOR_YELLOW ">> [ ARCHOTECH TROPHY ] %s secured & decrypted for the Vault!" ANSI_COLOR_RESET
                                              : ANSI_COLOR_CYAN ">> [ RELIQUARY RECOVERED ] %s secured for the Vault!" ANSI_COLOR_RESET,
                                 req_name[r_id]);
                        push_event(EVENT_SYS_MSG, -1, -1, 0, r_bark);
                    }
                }

                if (current_node + 1 >= total_nodes) is_extraction = 1;
                exped_state = EXPED_WAIT_DECISION;
                save_game();
            }
            break;

        case EXPED_WAIT_DECISION:
            if (cmd == 1 && current_node + 1 < total_nodes) {
                add_momentum(-5);

                if (distance_remaining > 0) distance_remaining--;
                current_node++;
                add_telemetry(10);

                char bark[128];
                snprintf(bark, sizeof(bark), ">> The squad marches deeper. (Node %d/%d)", current_node + 1, total_nodes);
                push_event(EVENT_SYS_MSG, -1, -1, 0, bark);

                exped_state = EXPED_EVAL_NODE;
                save_game();
            } else if (cmd == 2) {
                if (is_extraction) {
                    push_event(EVENT_SYS_MSG, -1, -1, 0,
                               ANSI_COLOR_CYAN ">> Extraction successful. The Vanguard returns to the Factorium." ANSI_COLOR_RESET);
                    audio_play_sfx("extract_dock");
                    current_state = STATE_RETURN_TRANSIT;
                    save_game();
                } else {
                    push_event(EVENT_SYS_MSG, -1, -1, 0,
                               ANSI_COLOR_YELLOW ">> The Vanguard retreats in shame, hauling only what they could grab." ANSI_COLOR_RESET);
                    current_state = STATE_RETURN_TRANSIT;
                    save_game();
                }
            }
            break;
    }
}

void check_roster_attrition() {
    for (int i = 1; i < MAX_ENTITIES; i++) {
        if (c_crew_active[i] == 1) {
            bool is_enemy = false;
            for (int e = 0; e < gRules.combat_slots; e++) {
                if (enemy_party[e] == i) {
                    is_enemy = true;
                    break;
                }
            }
            if (is_enemy) continue;
            bool in_party = false;
            for (int p = 0; p < gRules.combat_slots; p++) {
                if (active_party[p] == i) {
                    in_party = true;
                    break;
                }
            }
            if (!in_party || !is_hero_alive(i)) continue;
            int faction = c_crew_faction[i];
            (void)faction;
            if (c_crew_stress[i] >= gRules.stress_heart_attack) {
                c_crew_stress[i] = gRules.stress_post_heart_attack;
                add_momentum(-30);
                for (int p = 0; p < gRules.combat_slots; p++) {
                    int aid = active_party[p];
                    if (aid != -1 && aid != i && !is_dup_in_party(active_party, p, aid) && is_hero_alive(aid)) {
                        c_affinity[i][aid] -= 10;
                        c_affinity[aid][i] -= 10;
                        if (c_affinity[i][aid] < -50) {
                            c_affinity[i][aid] = -50;
                            c_affinity[aid][i] = -50;
                        }
                    }
                }
                int backlash = (get_max_hp(i) * 40) / 100;
                if (backlash < 1) backlash = 1;
                char ha_bark[160];
                snprintf(ha_bark, sizeof(ha_bark),
                         ANSI_COLOR_RED ">> [ CHARTER MUTINY ] %s breaks discipline! (-%d HP, -30 Momentum, -10 Affinity)" ANSI_COLOR_RESET,
                         get_hero_name(i), backlash);
                audio_play_sfx("mutiny");
                push_event(EVENT_SYS_MSG, -1, -1, 0, ha_bark);
                apply_damage(i, backlash, get_hero_name(i));
                continue;
            }

            int stress_threshold = gRules.stress_threshold_cascade;
            if (c_graft[i] > 0) {
                stress_threshold -= graft_stress_pen[c_graft[i]];
            }

            if (c_crew_stress[i] >= stress_threshold && c_affliction[i] == 0 && c_is_exalted[i] == 0) {
                if (resolve_checks_this_round >= 1) {
                    c_crew_stress[i] = stress_threshold - 1;
                    continue;
                }

                resolve_checks_this_round++;
                char bark[256];
                snprintf(bark, sizeof(bark), ANSI_COLOR_RED ">> [ RECKONING ] %s's faith is tested by the horrors of the void..." ANSI_COLOR_RESET,
                         get_hero_name(i));
                push_event(EVENT_SYS_MSG, -1, -1, 0, bark);

                int resolve_odds = 15 + (squad_momentum / 2);
                for (int p = 0; p < gRules.combat_slots; p++) {
                    int aid = active_party[p];
                    if (aid != -1 && aid != i && !is_dup_in_party(active_party, p, aid) && is_hero_alive(aid)) {
                        if (c_affinity[i][aid] >= gRules.affinity_bond_threshold)
                            resolve_odds += 20;
                        else if (c_affinity[i][aid] <= gRules.affinity_rival_threshold)
                            resolve_odds -= 20;
                    }
                }
                if (resolve_odds < 5) resolve_odds = 5;
                if (resolve_odds > 90) resolve_odds = 90;
                int roll = rand() % 100;

                if (roll < resolve_odds && loaded_virtue_count > 0) {
                    int v_id = 1 + (rand() % loaded_virtue_count);
                    c_is_exalted[i] = v_id;
                    recalc_hero_stats(i);
                    c_crew_stress[i] = 0;

                    snprintf(bark, sizeof(bark),
                             ANSI_COLOR_YELLOW ">> [ %s ] A blinding light fills their eyes! They will not break!" ANSI_COLOR_RESET,
                             virtue_name[v_id]);
                    push_event(EVENT_SYS_MSG, -1, -1, 0, bark);

                    add_momentum(25);

                    for (int p = 0; p < gRules.combat_slots; p++) {
                        int ally_id = active_party[p];
                        if (ally_id != -1 && ally_id != i && !is_dup_in_party(active_party, p, ally_id) && is_hero_alive(ally_id)) {
                            apply_stress(ally_id, -15);
                            if (c_crew_stress[ally_id] < 0) c_crew_stress[ally_id] = 0;

                            c_affinity[i][ally_id] += 10;
                            c_affinity[ally_id][i] += 10;
                            if (c_affinity[i][ally_id] > 50) {
                                c_affinity[i][ally_id] = 50;
                                c_affinity[ally_id][i] = 50;
                            }
                            snprintf(bark, sizeof(bark), ANSI_COLOR_GREEN ">> %s's dread drops by 15 from the inspiring display." ANSI_COLOR_RESET,
                                     get_hero_name(ally_id));
                            push_event(EVENT_SYS_MSG, -1, -1, 0, bark);
                        }
                    }
                } else {
                    c_affliction[i] = 1 + (rand() % 3);
                    c_is_sinner[i] = 1;

                    push_event(EVENT_SYS_MSG, -1, -1, 0,
                               ANSI_COLOR_MAGENTA ">> [ SPIRITUAL COLLAPSE ] Their faith shatters! They are branded a SINNER." ANSI_COLOR_RESET);
                    audio_play_sfx("mutiny");
                    process_relic_xp(i, -30);
                    add_momentum(-20);

                    for (int p = 0; p < gRules.combat_slots; p++) {
                        int ally_id = active_party[p];
                        if (ally_id != -1 && ally_id != i && !is_dup_in_party(active_party, p, ally_id) && is_hero_alive(ally_id)) {
                            int stress_inflicted = 8;
                            if (c_affinity[i][ally_id] <= gRules.affinity_rival_threshold)
                                stress_inflicted = 12;
                            else if (c_affinity[i][ally_id] >= gRules.affinity_bond_threshold)
                                stress_inflicted = 4;
                            int ally_thresh = gRules.stress_threshold_cascade;
                            if (c_graft[ally_id] > 0) ally_thresh -= graft_stress_pen[c_graft[ally_id]];
                            apply_stress(ally_id, stress_inflicted);
                            if (c_crew_stress[ally_id] >= ally_thresh && c_affliction[ally_id] == 0 && c_is_exalted[ally_id] == 0) {
                                c_crew_stress[ally_id] = ally_thresh - 1;
                            }
                            c_affinity[i][ally_id] -= 15;
                            c_affinity[ally_id][i] -= 15;
                            if (c_affinity[i][ally_id] < -50) {
                                c_affinity[i][ally_id] = -50;
                                c_affinity[ally_id][i] = -50;
                            }
                            snprintf(bark, sizeof(bark), ">> [ CONTAGION ] %s's despair infects %s! (+%d Dread)", get_hero_name(i),
                                     get_hero_name(ally_id), stress_inflicted);
                            push_event(EVENT_SYS_MSG, -1, -1, 0, bark);
                        }
                    }
                }
                broadcast_lua_event("on_resolve_test", i);
            }
        }
    }
}

void process_active_statuses(int entity_id) {
    if ((c_crew_health[entity_id] <= 0 && c_deaths_door[entity_id] == 0) || c_is_wreckage[entity_id] == 1) return;

    bool is_player = false;
    for (int p = 0; p < MAX_COMBAT_SLOTS; p++) {
        if (active_party[p] == entity_id) is_player = true;
    }
    const char* ent_name = is_player ? get_hero_name(entity_id) : e_bp_name[c_crew_faction[entity_id]];
    for (int s = 1; s <= loaded_status_count; s++) {
        if (c_status_dur[entity_id][s] > 0) {
            if (stat_dot_hp[s] > 0) {
                int dmg = stat_dot_hp[s] * c_status_mag[entity_id][s];
                char bark[128];
                snprintf(bark, sizeof(bark), ANSI_COLOR_RED ">> %s suffers %d damage from %s!" ANSI_COLOR_RESET, ent_name, dmg, stat_name[s]);
                push_event(EVENT_SYS_MSG, -1, -1, 0, bark);

                apply_damage(entity_id, dmg, ent_name);

                if (c_crew_health[entity_id] <= 0 && c_deaths_door[entity_id] == 0) return;
            }

            if (stat_dot_stress[s] > 0) {
                int s_dmg = stat_dot_stress[s] * c_status_mag[entity_id][s];
                apply_stress(entity_id, s_dmg);
                char bark[128];
                snprintf(bark, sizeof(bark), ANSI_COLOR_MAGENTA ">> %s suffers %d dread from %s!" ANSI_COLOR_RESET, ent_name, s_dmg, stat_name[s]);
                push_event(EVENT_SYS_MSG, -1, -1, 0, bark);
            }

            c_status_dur[entity_id][s]--;

            if (c_status_dur[entity_id][s] == 0) {
                c_status_mag[entity_id][s] = 0;
                char clear_bark[128];
                snprintf(clear_bark, sizeof(clear_bark), ANSI_COLOR_YELLOW ">> %s is no longer afflicted by %s." ANSI_COLOR_RESET, ent_name,
                         stat_name[s]);
                push_event(EVENT_SYS_MSG, -1, -1, 0, clear_bark);
            }
        }
    }
}

void process_relic_xp(int entity_id, int xp_amount) {
    int slots[2] = {c_eq_slot1[entity_id], c_eq_slot2[entity_id]};
    int* xp_trackers[2] = {&c_eq_slot1_xp[entity_id], &c_eq_slot2_xp[entity_id]};
    int* equip_slots[2] = {&c_eq_slot1[entity_id], &c_eq_slot2[entity_id]};

    for (int i = 0; i < 2; i++) {
        if (slots[i] != 0) {
            *xp_trackers[i] += xp_amount;
            int current_xp = *xp_trackers[i];

            if (current_xp >= 100) {
                int awakened = req_awakened_id[slots[i]];
                if (awakened != 0) {
                    *equip_slots[i] = awakened;
                    recalc_hero_stats(entity_id);
                    int other_idx = (i == 0) ? 1 : 0;
                    int other_id = *equip_slots[other_idx];
                    if (other_id != 0) {
                        int r_cur = req_rarity[*equip_slots[i]];
                        int r_oth = req_rarity[other_id];
                        if ((r_cur == 4 && r_oth == 5) || (r_cur == 5 && r_oth == 4)) {
                            inventory_reliquaries[other_id]++;
                            *equip_slots[other_idx] = 0;
                            *xp_trackers[other_idx] = 0;
                            recalc_hero_stats(entity_id);
                            apply_stress(entity_id, 15);
                            push_event(EVENT_SYS_MSG, -1, -1, 0,
                                       ANSI_COLOR_MAGENTA
                                       ">> [ SCHISM ] Opposing relics violently reject each other! One is torn free (+15 Dread)." ANSI_COLOR_RESET);
                        }
                    }
                    *xp_trackers[i] = 0;
                    char bark[128];
                    snprintf(bark, sizeof(bark),
                             ANSI_COLOR_CYAN
                             ">> [ AUTHENTICATED ] The Arch-Censor sanctifies the Relic! It reveals its true form: %s!" ANSI_COLOR_RESET,
                             req_name[awakened]);
                    push_event(EVENT_SYS_MSG, -1, -1, 0, bark);
                } else {
                    *xp_trackers[i] = 100;
                }
            } else if (current_xp <= -100) {
                int corrupted = req_corrupted_id[slots[i]];
                if (corrupted != 0) {
                    *equip_slots[i] = corrupted;
                    recalc_hero_stats(entity_id);
                    int other_idx = (i == 0) ? 1 : 0;
                    int other_id = *equip_slots[other_idx];
                    if (other_id != 0) {
                        int r_cur = req_rarity[*equip_slots[i]];
                        int r_oth = req_rarity[other_id];
                        if ((r_cur == 4 && r_oth == 5) || (r_cur == 5 && r_oth == 4)) {
                            inventory_reliquaries[other_id]++;
                            *equip_slots[other_idx] = 0;
                            *xp_trackers[other_idx] = 0;
                            recalc_hero_stats(entity_id);
                            apply_stress(entity_id, 15);
                            push_event(EVENT_SYS_MSG, -1, -1, 0,
                                       ANSI_COLOR_MAGENTA
                                       ">> [ SCHISM ] Opposing relics violently reject each other! One is torn free (+15 Dread)." ANSI_COLOR_RESET);
                        }
                    }
                    *xp_trackers[i] = 0;
                    char bark[128];
                    snprintf(bark, sizeof(bark), ANSI_COLOR_MAGENTA ">> [ HERESY ] The Void claims the Relic! It corrupts into: %s!" ANSI_COLOR_RESET,
                             req_name[corrupted]);
                    push_event(EVENT_SYS_MSG, -1, -1, 0, bark);
                } else {
                    *xp_trackers[i] = -100;
                }
            }
        }
    }
}
