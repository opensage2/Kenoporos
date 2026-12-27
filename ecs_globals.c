#include "ecs_globals.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// --- DYNAMIC BLUEPRINT CAPACITIES ---
int MAX_CLASSES = 0;
int MAX_ENEMIES = 0;
int MAX_EVENTS = 0;
int MAX_POS_QUIRKS = 0;
int MAX_NEG_QUIRKS = 0;
int MAX_SKILLS = 0;
int MAX_MUTILATIONS = 0;
int MAX_RELIQUARIES = 0;
int MAX_CAMP_SKILLS = 0;
int MAX_GRAFTS = 0;
int MAX_FRICTIONS = 0;
int MAX_ANOMALIES = 0;
int MAX_LOCATIONS = 0;
int MAX_VIRTUES = 0;
int MAX_LOOT_ITEMS = 0;
int MAX_MANDATES = 0;
int MAX_EQUITIES = 0;
int MAX_FACILITIES = 0;
int MAX_FACTIONS = 0;
int MAX_DYNASTIES = 0;
int MAX_CURIOS = 0;
int MAX_ITEMS = 0;
int MAX_DRILLS = 0;

GameEvent event_queue[MAX_EVENT_QUEUE];
int current_event_count = 0;
int pending_confirm_action = 0;
int pending_target_entity = 0;
int pending_target_slot = -1;
bool roster_detail_mode = false;

void push_event(EventType type, int source, int target, int val, const char* payload) {
    if (current_event_count >= MAX_EVENT_QUEUE) {
        return;
    }

    GameEvent* e = &event_queue[current_event_count];
    e->type = type;
    e->source_id = source;
    e->target_id = target;
    e->value = val;

    if (payload != NULL) {
        snprintf(e->string_payload, 128, "%s", payload);
    } else {
        e->string_payload[0] = '\0';
    }

    current_event_count++;
}

// --- DYNAMIC BLUEPRINT POINTERS ---
char (*blueprint_names)[50] = NULL;
int (*blueprint_skills)[MAX_UNIT_SKILLS] = NULL;
int* blueprint_hp = NULL;
int* blueprint_stress = NULL;
int* blueprint_spd = NULL;
int* blueprint_acc = NULL;
int* blueprint_dodge = NULL;
int* blueprint_crit = NULL;
int* blueprint_min_dmg = NULL;
int* blueprint_max_dmg = NULL;
int* blueprint_res_breach = NULL;
int* blueprint_res_plasma = NULL;
int* blueprint_res_stun = NULL;
int* blueprint_res_move = NULL;
int* blueprint_db_resist = NULL;
int* blueprint_size_slots = NULL;
int* blueprint_res_bleed = NULL;
int* blueprint_res_blight = NULL;
int* blueprint_res_debuff = NULL;

char (*curio_name)[50] = NULL;
char (*curio_prompt)[256] = NULL;
int* curio_cleansing_item = NULL;
int* curio_reward_credits = NULL;
int* curio_reward_heal = NULL;
int* curio_risk_dmg = NULL;
int* curio_risk_stress = NULL;
int* curio_risk_status_id = NULL;
int* curio_bare_chance = NULL;
int* curio_forced_quirk_id = NULL;
int* curio_reward_quirk = NULL;       // 1 = Positive Quirk, 2 = Negative Quirk
int* curio_wrong_item_punish = NULL;  // 1 = True (Triggers Trap)
int curio_actor_slot = 0;

char (*ui_mission_types)[50] = NULL;
int ui_mission_type_count = 0;
char (*ui_rarity_tags)[50] = NULL;
char (*ui_panopticon_tags)[50] = NULL;

char (*e_bp_name)[50] = NULL;
char (*e_bp_boss_track)[128] = NULL;
int* e_bp_hp = NULL;
int* e_bp_spd = NULL;
int* e_bp_acc = NULL;
int* e_bp_dodge = NULL;
int* e_bp_crit = NULL;
int* e_bp_min_dmg = NULL;
int* e_bp_max_dmg = NULL;
int* e_bp_res_breach = NULL;
int* e_bp_res_plasma = NULL;
int* e_bp_res_stun = NULL;
int* e_bp_res_move = NULL;
int* e_bp_category = NULL;
int* e_bp_target_priority = NULL;
int* e_bp_actions = NULL;
int* e_bp_size_slots = NULL;
int* e_bp_res_bleed = NULL;
int* e_bp_res_blight = NULL;
int* e_bp_res_debuff = NULL;
int* e_bp_tier = NULL;
int* e_bp_threat_cost = NULL;
int (*e_bp_skills)[MAX_UNIT_SKILLS] = NULL;

char (*event_prompt)[256] = NULL;
int* event_fail_dmg = NULL;
int* event_bypass_id = NULL;
char (*event_bypass_prompt)[128] = NULL;
int* event_fail_stress = NULL;
int* event_fail_momentum = NULL;

char (*quirk_pos_name)[50] = NULL;
int* quirk_pos_dmg = NULL;
int* quirk_pos_hp = NULL;
int* quirk_pos_fervor = NULL;
char (*quirk_neg_name)[50] = NULL;
int* quirk_neg_stress_mult = NULL;

char (*skill_name)[50] = NULL;
char (*skill_desc)[128] = NULL;
int (*skill_launch)[MAX_COMBAT_SLOTS] = NULL;
int (*skill_target)[MAX_COMBAT_SLOTS] = NULL;
char (*skill_script_hook)[50] = NULL;
int* skill_acc_mod = NULL;
int* skill_is_aoe = NULL;
int* skill_crit_mod = NULL;
int (*skill_slot_dmg_mod)[MAX_COMBAT_SLOTS] = NULL;
int* skill_effect_type = NULL;
int* skill_effect_chance = NULL;
int* skill_effect_amount = NULL;
int* skill_effect_dur = NULL;
int* skill_is_heal = NULL;
int* skill_heal_min = NULL;
int* skill_heal_max = NULL;
int* skill_clears_dots = NULL;
int* skill_bane_target = NULL;
int* skill_bane_mult = NULL;
int* skill_move_target = NULL;
int* skill_move_chance = NULL;
int* skill_apply_vuln = NULL;
int* skill_apply_blind = NULL;
int* skill_apply_combo = NULL;
int* skill_consume_combo = NULL;
int* skill_apply_stealth = NULL;
int* skill_apply_guard = NULL;
int* skill_clears_stealth = NULL;
int* skill_apply_block = NULL;
int* skill_self_move = NULL;
int* skill_cooldown = NULL;
int* skill_is_repeatable = NULL;

char (*mut_name)[50] = NULL;
int* mut_spd_mod = NULL;
int* mut_acc_mod = NULL;
int* mut_dodge_mod = NULL;
char (*mut_canon_name)[50] = NULL;
int* mut_canon_dmg_mod = NULL;
int* mut_canon_crit_mod = NULL;
int* mut_canon_res_stun = NULL;

char (*req_name)[50] = NULL;
int* req_rarity = NULL;
int* req_acc_mod = NULL;
int* req_dmg_mod = NULL;
int* req_dodge_mod = NULL;
int* req_spd_mod = NULL;
int* req_crit_mod = NULL;
int* req_awakened_id = NULL;
int* req_corrupted_id = NULL;
int* req_on_crit_heal = NULL;
int* req_on_kill_stress = NULL;
int* req_dmg_vs_category = NULL;
int* req_target_category = NULL;
int* inventory_reliquaries = NULL;
int* inventory_reliquaries_decrypted = NULL;

char (*virtue_name)[50] = NULL;
int* virtue_dmg_mod = NULL;
int* virtue_dodge_mod = NULL;
int* virtue_spd_mod = NULL;

char (*camp_skill_name)[50] = NULL;
int* camp_skill_cost = NULL;
int* camp_skill_type = NULL;
int* camp_skill_amount = NULL;
int* camp_skill_target = NULL;

char (*mand_name)[50] = NULL;
char (*mand_desc)[128] = NULL;
int* mand_iron_mult = NULL;
int* mand_salvage_mult = NULL;
int* mand_fuel_mult = NULL;
int* mand_heal_mult = NULL;
int* mand_panopticon_lock = NULL;
int* mand_duration = NULL;
int* active_mandate_timers = NULL;
int* mand_recruit_mult = NULL;
char (*mand_lua_hook)[50] = NULL;
int (*mand_item_mult_id)[MAX_MANDATE_ITEM_MULTS] = NULL;
int (*mand_item_mult_val)[MAX_MANDATE_ITEM_MULTS] = NULL;
int* mand_item_mult_count = NULL;
int active_revenant_id = 0;

char (*eq_name)[50] = NULL;
char (*eq_ticker)[5] = NULL;
char (*eq_desc)[128] = NULL;
int* eq_price = NULL;
int* eq_yield = NULL;
int* eq_div_per_share = NULL;
int* eq_shares_owned = NULL;
int* eq_shares_shorted = NULL;
int* eq_sponsor_id = NULL;
int* eq_monopoly_source = NULL;
int* eq_monopoly_target = NULL;
char (*pol_fac_name)[50] = NULL;
char (*pol_fac_type)[50] = NULL;
int* pol_fac_tax = NULL;
char (*eq_facility_name)[50] = NULL;
int* eq_upgrade_count = NULL;
char (*eq_upg_name)[MAX_UPGRADES][50] = NULL;
int (*eq_upg_effect_type)[MAX_UPGRADES] = NULL;
int (*eq_upg_amount)[MAX_UPGRADES] = NULL;
int (*eq_upg_shares_req)[MAX_UPGRADES] = NULL;
int (*eq_upg_cost_cr)[MAX_UPGRADES] = NULL;
int (*eq_upg_cost_iron)[MAX_UPGRADES] = NULL;

char (*fac_name)[50] = NULL;
char (*fac_sponsor)[50] = NULL;
int* fac_sponsor_id = NULL;
char (*fac_desc)[128] = NULL;
int* fac_effect_type = NULL;
int* fac_max_levels = NULL;
int (*fac_cost_cr)[MAX_FACILITY_LEVELS] = NULL;
int (*fac_cost_iron)[MAX_FACILITY_LEVELS] = NULL;
int (*fac_upkeep_fuel)[MAX_FACILITY_LEVELS] = NULL;

int (*fac_effect_val)[MAX_FACILITY_LEVELS] = NULL;
int* fac_target_item = NULL;
int* fac_build_res_id = NULL;
char (*fac_lua_hook)[50] = NULL;
char path_facilities[MAX_MOD_FILES][128];
int path_facilities_count = 0;

char (*loot_name)[50] = NULL;
int* loot_drop_chance = NULL;
int* loot_value = NULL;

char (*anom_name)[50] = NULL;
char (*anom_desc)[128] = NULL;
int* anom_plasma_mult = NULL;
int* anom_dodge_mod = NULL;
int* anom_heal_mult = NULL;

char (*loc_name)[50] = NULL;
char (*loc_desc)[128] = NULL;
int (*loc_cat_pool)[10] = NULL;
int* loc_cat_count = NULL;
int* loc_hazard_type = NULL;
int* loc_base_payout = NULL;
int* loc_escalation_rate = NULL;
int* loc_escalation_type = NULL;
int* loc_owner_faction_id = NULL;
int* loc_threat = NULL;
int* loc_influence = NULL;
int selected_embark_loc = 0;

char (*drill_name)[50] = NULL;
char (*drill_desc)[128] = NULL;
int* drill_cost_cr = NULL;
int* drill_cost_intel = NULL;
int* drill_hp = NULL;
int* drill_dmg = NULL;
int* drill_acc = NULL;
int* drill_crit = NULL;
int* drill_dodge = NULL;
int* drill_spd = NULL;
int* drill_req_id = NULL;

char (*graft_name)[50] = NULL;
int* graft_type = NULL;
int* graft_target_mut = NULL;
int* graft_dmg_mod = NULL;
int* graft_acc_mod = NULL;
int* graft_dodge_mod = NULL;
int* graft_spd_mod = NULL;
int* graft_stress_pen = NULL;
int* inventory_bionics = NULL;

int* fric_class_a = NULL;
int* fric_class_b = NULL;
int* fric_pen = NULL;
char (*fric_bark)[128] = NULL;

char (*stat_name)[50] = NULL;
int* stat_dot_hp = NULL;
int* stat_dot_stress = NULL;
int* stat_spd_mod = NULL;
int* stat_dodge_mod = NULL;
int* stat_is_stun = NULL;
int* stat_armor_shred = NULL;
int* stat_is_aegis = NULL;
int* stat_is_riposte = NULL;
int* stat_is_blood_frenzy = NULL;
int* stat_is_overclocked = NULL;
int* stat_telemetry_leech = NULL;
int* stat_is_magnetized = NULL;
int* stat_is_superconductive = NULL;
int* stat_gyroscopic_lock = NULL;
int* stat_paranoia = NULL;
int* stat_excommunicated = NULL;
int* stat_is_laceration = NULL;
int* stat_resist_type = NULL;
int* stat_is_overwatch = NULL;

char (*dyn_name)[50] = NULL;
int* dyn_relation = NULL;
int* dyn_merged_with = NULL;
int* blueprint_dynasty_id = NULL;
int* eq_earnings = NULL;
int* eq_growth = NULL;
char (*eq_patent_name)[64] = NULL;
int* eq_patent_type = NULL;
int* eq_patent_shares = NULL;
int* eq_patent_val = NULL;

int* fac_power_draw = NULL;

char (*item_name)[50] = NULL;
int* item_base_price = NULL;
int* item_market_price = NULL;
int* item_is_illegal = NULL;
int* item_auto_stash = NULL;
int* item_is_critical = NULL;
int* ship_cargo = NULL;
int* hq_cargo = NULL;

int resolve_checks_this_round = 0;

// --- BLUEPRINT LOAD TRACKERS ---
int loaded_graft_count = 0;
int loaded_friction_count = 0;
int loaded_anomaly_count = 0;
int loaded_location_count = 0;
int loaded_mutilation_count = 0;
int loaded_event_count = 0;
int loaded_class_count = 0;
int loaded_enemy_count = 0;
int loaded_pos_quirk_count = 0;
int loaded_neg_quirk_count = 0;
int loaded_loot_count = 0;
int loaded_req_count = 0;
int loaded_virtue_count = 0;
int loaded_mandate_count = 0;
int loaded_equity_count = 0;
int loaded_facility_count = 0;
int loaded_status_count = 0;
int loaded_drill_count = 0;
int selected_drill_hero = 0;
int selected_vault_slot = 0;

// --- LIVE ENGINE STATE ---
unsigned int run_seed = 0;
int ship_max_power = 100;
int menu_page = 0;

char sys_log[MAX_LOG_LINES][256] = {{0}};
int active_quest_count = 3;

void add_to_log(const char* msg) {
    for (int i = 0; i < MAX_LOG_LINES - 1; i++) {
        strcpy(sys_log[i], sys_log[i + 1]);
    }
    strncpy(sys_log[MAX_LOG_LINES - 1], msg, 255);
    sys_log[MAX_LOG_LINES - 1][255] = '\0';
}

void add_momentum(int delta) {
    squad_momentum += delta;
    if (squad_momentum > gRules.max_momentum) squad_momentum = gRules.max_momentum;
    if (squad_momentum < 0) squad_momentum = 0;
}

void init_mission_momentum(void) {
    int total_affinity = 0;
    int total_friction = 0;

    int uniq[MAX_COMBAT_SLOTS];
    int ucnt = 0;
    for (int i = 0; i < gRules.combat_slots; i++) {
        int id = active_party[i];
        if (id <= 0 || c_crew_active[id] != 1) continue;
        bool dup = false;
        for (int k = 0; k < ucnt; k++) {
            if (uniq[k] == id) {
                dup = true;
                break;
            }
        }
        if (!dup) uniq[ucnt++] = id;
    }

    for (int i = 0; i < ucnt; i++) {
        int id_a = uniq[i];
        for (int j = i + 1; j < ucnt; j++) {
            int id_b = uniq[j];
            total_affinity += c_affinity[id_a][id_b];

            int class_a = c_crew_faction[id_a];
            int class_b = c_crew_faction[id_b];
            for (int f = 1; f <= loaded_friction_count; f++) {
                if ((fric_class_a[f] == class_a && fric_class_b[f] == class_b) || (fric_class_a[f] == class_b && fric_class_b[f] == class_a)) {
                    total_friction += fric_pen[f];
                    if (fric_bark[f][0] != '\0') {
                        push_event(EVENT_SYS_MSG, -1, -1, 0, fric_bark[f]);
                    }
                }
            }
        }
    }
    int start_mom = gRules.base_mission_momentum + (int)(total_affinity * gRules.affinity_momentum_scale) - total_friction;
    if (start_mom > gRules.max_momentum) start_mom = gRules.max_momentum;
    if (start_mom < gRules.min_start_momentum) start_mom = gRules.min_start_momentum;
    squad_momentum = start_mom;
}

Quest quest_board[MAX_QUEST_BOARD];
Quest active_quest;
GameState current_state = STATE_MAIN_MENU;
int global_debt_cycle = 4;
int audit_quota = 1500;
int runs_completed = 0;
int buyout_premium_active = 0;
GameRules gRules;

int ship_max_hull = 100;
int ship_max_fuel = 10;
int squad_momentum = 50;
int ship_hull = 100;
int distance_remaining = 0;
int expedition_telemetry = 0;
int boss_spawned = 0;
int market_iron_price = 15;
int next_entity_id = 1;
int ship_max_cargo = 15;

int hq_facility_sponsor_med = 0;
int hq_slots_active[MAX_HQ_SLOTS] = {0};
int hq_slots_level[MAX_HQ_SLOTS] = {0};

int grid_nodes[MAX_NODES] = {0};
int current_node = 0;
int total_nodes = 0;
int panopticon_level = 1;
int is_extraction = 0;
int grid_scouted = 0;

int session_salvage_extracted = 0;
int session_iron_spent = 0;
int sector_escalation = 0;

int active_party[MAX_COMBAT_SLOTS];

int enemy_party[MAX_COMBAT_SLOTS];

int selected_relic_id = 0;
int selected_equity_id = 0;
// --- LIVE ECS ARRAYS ---
int c_entity_active[MAX_ENTITIES] = {0};
int c_credits[MAX_ENTITIES] = {0};
int c_actions[MAX_ENTITIES] = {0};
int c_crew_active[MAX_ENTITIES] = {0};
char c_crew_name[MAX_ENTITIES][32] = {{0}};
int c_crew_faction[MAX_ENTITIES] = {0};
int c_crew_health[MAX_ENTITIES] = {0};
int c_crew_stress[MAX_ENTITIES] = {0};
int c_crew_weapon_dmg[MAX_ENTITIES] = {0};
int c_skills[MAX_ENTITIES][MAX_UNIT_SKILLS] = {{0}};
int c_token_vuln[MAX_ENTITIES] = {0};
int c_token_blind[MAX_ENTITIES] = {0};
int c_token_combo[MAX_ENTITIES] = {0};
int c_token_block[MAX_ENTITIES] = {0};
int c_stealth_dur[MAX_ENTITIES] = {0};
int c_guarded_by[MAX_ENTITIES] = {0};
int c_guard_dur[MAX_ENTITIES] = {0};
int c_target_priority[MAX_ENTITIES] = {0};
int c_crew_quirk_pos[MAX_ENTITIES] = {0};
int c_crew_quirk_neg[MAX_ENTITIES] = {0};
int c_spd[MAX_ENTITIES] = {0};
int c_acc[MAX_ENTITIES] = {0};
int c_dodge[MAX_ENTITIES] = {0};
int c_crit[MAX_ENTITIES] = {0};
int c_min_dmg[MAX_ENTITIES] = {0};
int c_max_dmg[MAX_ENTITIES] = {0};
int c_res_breach[MAX_ENTITIES] = {0};
int c_res_plasma[MAX_ENTITIES] = {0};
int c_res_stun[MAX_ENTITIES] = {0};
int c_res_move[MAX_ENTITIES] = {0};
int c_res_bleed[MAX_ENTITIES] = {0};
int c_res_blight[MAX_ENTITIES] = {0};
int c_res_debuff[MAX_ENTITIES] = {0};
int c_status_dur[MAX_ENTITIES][MAX_STATUSES] = {{0}};
int c_status_mag[MAX_ENTITIES][MAX_STATUSES] = {{0}};
int c_deaths_door[MAX_ENTITIES] = {0};
int c_db_resist[MAX_ENTITIES] = {0};
int c_mutilation[MAX_ENTITIES] = {0};
int c_is_wreckage[MAX_ENTITIES] = {0};
int c_category[MAX_ENTITIES] = {0};
int c_affliction[MAX_ENTITIES] = {0};
int c_is_sinner[MAX_ENTITIES] = {0};
int c_affinity[MAX_ENTITIES][MAX_ENTITIES] = {{0}};
int c_eq_slot1_xp[MAX_ENTITIES] = {0};
int c_eq_slot2_xp[MAX_ENTITIES] = {0};
int c_eq_slot1[MAX_ENTITIES] = {0};
int c_eq_slot2[MAX_ENTITIES] = {0};
int c_is_exalted[MAX_ENTITIES] = {0};
int c_virtue_chance[MAX_ENTITIES] = {0};
int c_graft[MAX_ENTITIES] = {0};
int c_is_canonized[MAX_ENTITIES] = {0};
int c_crew_dynasty[MAX_ENTITIES] = {0};
int c_cargo_intel[MAX_ENTITIES] = {0};
int c_overwatch_slot[MAX_ENTITIES] = {0};
int c_skill_cd[MAX_ENTITIES][MAX_UNIT_SKILLS] = {{0}};
int c_last_skill[MAX_ENTITIES] = {0};
int c_max_hp[MAX_ENTITIES] = {0};
int c_temp_acc[MAX_ENTITIES] = {0};
int c_temp_dodge[MAX_ENTITIES] = {0};
int c_perm_spd[MAX_ENTITIES] = {0};
int c_perm_acc[MAX_ENTITIES] = {0};
int c_perm_dodge[MAX_ENTITIES] = {0};
int c_perm_crit[MAX_ENTITIES] = {0};
int c_perm_hp[MAX_ENTITIES] = {0};
uint64_t c_drill_mask[MAX_ENTITIES] = {0};
int c_drill_count[MAX_ENTITIES] = {0};

int campaign_start_credits = 1000;
int campaign_start_iron = 15;
int campaign_start_fuel = 10;
int campaign_win_shares = 100;

char path_classes[MAX_MOD_FILES][128];
int path_classes_count = 0;

char path_enemies[MAX_MOD_FILES][128];
int path_enemies_count = 0;

char path_equities[MAX_MOD_FILES][128];
int path_equities_count = 0;

char path_locations[MAX_MOD_FILES][128];
int path_locations_count = 0;

char path_factions[MAX_MOD_FILES][128];
int path_factions_count = 0;

char path_statuses[MAX_MOD_FILES][128];
int path_statuses_count = 0;

char path_skills[MAX_MOD_FILES][128];
int path_skills_count = 0;

char path_scripts[MAX_MOD_FILES][128];
int path_scripts_count = 0;

char path_audio[MAX_MOD_FILES][128];
int path_audio_count = 0;

#ifdef USE_SDL
Mix_Chunk* sfx_hit = NULL;
Mix_Chunk* sfx_heal = NULL;
Mix_Music* bgm_dungeon = NULL;
#endif

int screen_shake_frames = 0;
int damage_flash_frames = 0;

ModEntry known_mods[MAX_KNOWN_MODS];
int known_mod_count = 0;
int selected_mod_idx = -1;

ModVar mod_vars[MAX_MOD_VARS];
int mod_var_count = 0;

const char* get_mod_var(const char* key) {
    if (!key || key[0] == '\0') return NULL;
    for (int i = 0; i < mod_var_count; i++) {
        if (strcmp(mod_vars[i].key, key) == 0) return mod_vars[i].value;
    }
    return NULL;
}

void set_mod_var(const char* key, const char* val) {
    if (!key || key[0] == '\0') return;
    for (int i = 0; i < mod_var_count; i++) {
        if (strcmp(mod_vars[i].key, key) == 0) {
            if (val == NULL) {
                mod_vars[i] = mod_vars[mod_var_count - 1];
                mod_var_count--;
            } else {
                snprintf(mod_vars[i].value, sizeof(mod_vars[i].value), "%s", val);
            }
            return;
        }
    }
    if (val != NULL && mod_var_count < MAX_MOD_VARS) {
        snprintf(mod_vars[mod_var_count].key, sizeof(mod_vars[mod_var_count].key), "%s", key);
        snprintf(mod_vars[mod_var_count].value, sizeof(mod_vars[mod_var_count].value), "%s", val);
        mod_var_count++;
    }
}

void clear_mod_vars(void) { mod_var_count = 0; }

int ui_menu_x = 4;
int ui_menu_y = 12;
int ui_telemetry_x = 81;
int ui_telemetry_y = 12;
int ui_log_x = 4;
int ui_log_y = 3;

UIPanel ui_panels[MAX_UI_PANELS];
int ui_panel_count = 0;
bool debrief_review_mode = false;
int get_max_hp(int entity_id) {
    if (entity_id <= 0 || entity_id >= MAX_ENTITIES) return 1;
    int max_hp = blueprint_hp[c_crew_faction[entity_id]] + c_perm_hp[entity_id] + get_patent_bonus(5);
    if (c_crew_quirk_pos[entity_id] > 0) max_hp += quirk_pos_hp[c_crew_quirk_pos[entity_id]];
    if (c_crew_dynasty[entity_id] > 0) max_hp += 5;
    return max_hp;
}

void recalc_hero_stats(int id) {
    if (id <= 0 || id >= MAX_ENTITIES || c_crew_active[id] != 1) return;
    for (int e = 0; e < gRules.combat_slots; e++) {
        if (enemy_party[e] == id) return;  // enemy stats should never be overwritten
    }
    int cls = c_crew_faction[id];
    if (cls <= 0 || cls >= MAX_CLASSES) return;

    int guild_spd = get_patent_bonus(8);
    int spd = blueprint_spd[cls] + c_perm_spd[id] + guild_spd;
    int acc = blueprint_acc[cls] + c_perm_acc[id] + c_temp_acc[id] + get_patent_bonus(6);
    int dodge = blueprint_dodge[cls] + c_perm_dodge[id] + c_temp_dodge[id] + (guild_spd * 2);
    int crit = blueprint_crit[cls] + c_perm_crit[id] + get_patent_bonus(7);

    if (c_crew_dynasty[id] > 0) acc += 5;

    int slots[2] = {c_eq_slot1[id], c_eq_slot2[id]};
    for (int s = 0; s < 2; s++) {
        int r = slots[s];
        if (r > 0 && r < MAX_RELIQUARIES) {
            acc += req_acc_mod[r];
            dodge += req_dodge_mod[r];
            spd += req_spd_mod[r];
            crit += req_crit_mod[r];
        }
    }

    if (c_mutilation[id] > 0 && c_mutilation[id] < MAX_MUTILATIONS) {
        spd += mut_spd_mod[c_mutilation[id]];
        acc += mut_acc_mod[c_mutilation[id]];
        dodge += mut_dodge_mod[c_mutilation[id]];
    }
    if (c_graft[id] > 0 && c_graft[id] < MAX_GRAFTS) {
        spd += graft_spd_mod[c_graft[id]];
        acc += graft_acc_mod[c_graft[id]];
        dodge += graft_dodge_mod[c_graft[id]];
    }

    if (c_is_exalted[id] > 0 && c_is_exalted[id] < MAX_VIRTUES) {
        spd += virtue_spd_mod[c_is_exalted[id]];
        dodge += virtue_dodge_mod[c_is_exalted[id]];
    }

    if (c_deaths_door[id] == 1 && c_crew_health[id] > 0) {
        c_deaths_door[id] = 0;
    }
    if (c_deaths_door[id] == 1) {
        spd -= 1;
        acc -= 5;
        dodge -= 5;
    }

    c_spd[id] = spd;
    c_acc[id] = acc;
    c_dodge[id] = dodge;
    c_crit[id] = crit;

    c_res_breach[id] = blueprint_res_breach[cls];
    c_res_plasma[id] = blueprint_res_plasma[cls];
    c_res_stun[id] = blueprint_res_stun[cls];
    c_res_move[id] = blueprint_res_move[cls];
    c_res_bleed[id] = blueprint_res_bleed[cls];
    c_res_blight[id] = blueprint_res_blight[cls];
    c_res_debuff[id] = blueprint_res_debuff[cls];
    if (c_virtue_chance[id] <= 0) c_virtue_chance[id] = 25;

    int m_hp = get_max_hp(id);
    if (c_crew_health[id] > m_hp) c_crew_health[id] = m_hp;
}

void recalc_all_heroes(void) {
    for (int i = 1; i < MAX_ENTITIES; i++) {
        if (c_crew_active[i] == 1) recalc_hero_stats(i);
    }
}

Candle (*eq_history)[MAX_CANDLES] = NULL;
int* eq_hist_count = NULL;
Candle (*item_history)[MAX_CANDLES] = NULL;
int* item_hist_count = NULL;

void record_candle(Candle* hist, int* count, int open_p, int close_p) {
    if (!hist || !count) return;
    if (*count >= MAX_CANDLES) {
        for (int i = 0; i < MAX_CANDLES - 1; i++) hist[i] = hist[i + 1];
        *count = MAX_CANDLES - 1;
    }
    int body_hi = (open_p > close_p) ? open_p : close_p;
    int body_lo = (open_p < close_p) ? open_p : close_p;
    int wick_span = (body_hi / 15) + 2;

    Candle c;
    c.open = open_p;
    c.close = close_p;
    c.high = body_hi + (rand() % wick_span);
    c.low = body_lo - (rand() % wick_span);
    if (c.low < 1) c.low = 1;

    hist[(*count)++] = c;
}

void seed_candle_history(Candle* hist, int* count, int base_price, int seed_bars) {
    if (!hist || !count || base_price <= 0) return;
    *count = 0;
    int p = base_price;
    for (int i = 0; i < seed_bars && i < MAX_CANDLES; i++) {
        int delta = (rand() % ((base_price / 5) + 3)) - ((base_price / 10) + 1);
        int next_p = p + delta;
        if (next_p < 5) next_p = 5;
        if (i == seed_bars - 1) next_p = base_price;  // Land on current price
        record_candle(hist, count, p, next_p);
        p = next_p;
    }
}

int get_facility_resource_id(int fac_id) {
    if (fac_id > 0 && fac_id < MAX_FACILITIES && fac_build_res_id && fac_build_res_id[fac_id] >= 0) {
        return fac_build_res_id[fac_id];
    }
    return gRules.build_resource_item_id;
}

int get_total_item_stock(int item_id) {
    if (item_id <= 0 || item_id >= MAX_ITEMS) return 0;
    int total = 0;
    if (hq_cargo) total += hq_cargo[item_id];
    if (ship_cargo) total += ship_cargo[item_id];
    return total;
}

bool has_item_stock(int item_id, int amount) {
    if (item_id <= 0 || amount <= 0) return true;
    return get_total_item_stock(item_id) >= amount;
}

bool spend_item_stock(int item_id, int amount) {
    if (item_id <= 0 || amount <= 0) return true;
    if (get_total_item_stock(item_id) < amount) return false;
    int from_hq = (hq_cargo && hq_cargo[item_id] >= amount) ? amount : (hq_cargo ? hq_cargo[item_id] : 0);
    if (hq_cargo) hq_cargo[item_id] -= from_hq;
    int rem = amount - from_hq;
    if (rem > 0 && ship_cargo) ship_cargo[item_id] -= rem;
    return true;
}

int get_total_power_draw(void) {
    int total = 0;
    if (!fac_power_draw) return 0;
    for (int i = 0; i < MAX_HQ_SLOTS; i++) {
        int fid = hq_slots_active[i];
        if (fid > 0 && fid < MAX_FACILITIES && fac_power_draw[fid] > 0) {
            total += fac_power_draw[fid];
        }
    }
    return total;
}

int get_effective_max_power(void) {
    int cap = ship_max_power;
    if (!fac_power_draw) return cap;
    for (int i = 0; i < MAX_HQ_SLOTS; i++) {
        int fid = hq_slots_active[i];
        if (fid > 0 && fid < MAX_FACILITIES && fac_power_draw[fid] < 0) {
            cap += (-fac_power_draw[fid]);
        }
    }
    return cap;
}

int get_power_acc_penalty(void) {
    if (!gRules.power_enabled) return 0;
    return (get_total_power_draw() > get_effective_max_power()) ? gRules.power_overload_acc_penalty : 0;
}

GameString game_strings[MAX_GAME_STRINGS];
int game_string_count = 0;

const char* T(const char* key, const char* fallback) {
    if (!key) return fallback ? fallback : "";
    for (int i = 0; i < game_string_count; i++) {
        if (strcmp(game_strings[i].key, key) == 0) return game_strings[i].value;
    }
    return fallback ? fallback : key;
}

void set_game_string(const char* key, const char* val) {
    if (!key || !val || key[0] == '\0') return;
    for (int i = 0; i < game_string_count; i++) {
        if (strcmp(game_strings[i].key, key) == 0) {
            snprintf(game_strings[i].value, sizeof(game_strings[i].value), "%s", val);
            return;
        }
    }
    if (game_string_count < MAX_GAME_STRINGS) {
        snprintf(game_strings[game_string_count].key, sizeof(game_strings[game_string_count].key), "%s", key);
        snprintf(game_strings[game_string_count].value, sizeof(game_strings[game_string_count].value), "%s", val);
        game_string_count++;
    }
}

void clear_game_strings(void) { game_string_count = 0; }

ModHQAction mod_hq_actions[MAX_MOD_HQ_ACTIONS];
int mod_hq_action_count = 0;

void register_mod_hq_action(const char* id, const char* label, const char* cb) {
    if (!id || !label || !cb || id[0] == '\0') return;
    for (int i = 0; i < mod_hq_action_count; i++) {
        if (strcmp(mod_hq_actions[i].id, id) == 0) {
            snprintf(mod_hq_actions[i].label, sizeof(mod_hq_actions[i].label), "%s", label);
            snprintf(mod_hq_actions[i].lua_callback, sizeof(mod_hq_actions[i].lua_callback), "%s", cb);
            return;
        }
    }
    if (mod_hq_action_count < MAX_MOD_HQ_ACTIONS) {
        snprintf(mod_hq_actions[mod_hq_action_count].id, sizeof(mod_hq_actions[mod_hq_action_count].id), "%s", id);
        snprintf(mod_hq_actions[mod_hq_action_count].label, sizeof(mod_hq_actions[mod_hq_action_count].label), "%s", label);
        snprintf(mod_hq_actions[mod_hq_action_count].lua_callback, sizeof(mod_hq_actions[mod_hq_action_count].lua_callback), "%s", cb);
        mod_hq_action_count++;
    }
}

GameTheme gTheme;
GameLore gLore;
EncounterDef encounters[MAX_ENCOUNTERS];
int loaded_encounter_count = 0;
ModModalState gModModal = {0};

ModWindow gModWindow = {0};
ModWindow data_windows[MAX_DATA_WINDOWS];
int loaded_window_count = 0;

bool open_data_window(const char* id) {
    if (!id || id[0] == '\0') return false;
    for (int i = 0; i < loaded_window_count; i++) {
        if (strcmp(data_windows[i].id, id) == 0) {
            gModWindow = data_windows[i];
            gModWindow.is_open = true;
            gModWindow.cursor = 0;
            gModWindow.scroll = 0;
            return true;
        }
    }
    return false;
}

char (*curio_lua_hook)[50] = NULL;
char (*event_lua_hook)[50] = NULL;
char (*camp_skill_lua_hook)[50] = NULL;
char (*req_lua_hook)[50] = NULL;

int* loc_w_combat = NULL;
int* loc_w_hazard = NULL;
int* loc_w_curio = NULL;
int* loc_w_empty = NULL;
int* loc_has_bivouac = NULL;
int* loc_has_boss = NULL;

void clear_mod_hq_actions(void) { mod_hq_action_count = 0; }
void clear_entity_slot(int id) {
    if (id <= 0 || id >= MAX_ENTITIES) return;
    c_entity_active[id] = 0;
    c_crew_active[id] = 0;
    c_crew_name[id][0] = '\0';
    c_is_wreckage[id] = 0;
    c_crew_health[id] = 0;
    c_crew_stress[id] = 0;
    c_crew_faction[id] = 0;
    c_crew_dynasty[id] = 0;
    c_affliction[id] = 0;
    c_is_sinner[id] = 0;
    c_is_exalted[id] = 0;
    c_mutilation[id] = 0;
    c_graft[id] = 0;
    c_is_canonized[id] = 0;
    c_crew_quirk_pos[id] = 0;
    c_crew_quirk_neg[id] = 0;
    c_eq_slot1[id] = 0;
    c_eq_slot2[id] = 0;
    c_eq_slot1_xp[id] = 0;
    c_eq_slot2_xp[id] = 0;
    c_deaths_door[id] = 0;
    c_overwatch_slot[id] = -1;
    c_last_skill[id] = 0;
    c_temp_acc[id] = 0;
    c_temp_dodge[id] = 0;
    c_perm_spd[id] = 0;
    c_perm_acc[id] = 0;
    c_perm_dodge[id] = 0;
    c_perm_crit[id] = 0;
    c_perm_hp[id] = 0;
    c_drill_mask[id] = 0;
    c_drill_count[id] = 0;
    c_token_vuln[id] = 0;
    c_token_blind[id] = 0;
    c_token_combo[id] = 0;
    c_token_block[id] = 0;
    c_stealth_dur[id] = 0;
    c_guarded_by[id] = -1;
    c_guard_dur[id] = 0;
    for (int s = 0; s < MAX_UNIT_SKILLS; s++) {
        c_skills[id][s] = 0;
        c_skill_cd[id][s] = 0;
    }
    for (int s = 0; s < MAX_STATUSES; s++) {
        c_status_dur[id][s] = 0;
        c_status_mag[id][s] = 0;
    }
    for (int j = 0; j < MAX_ENTITIES; j++) {
        c_affinity[id][j] = 0;
        c_affinity[j][id] = 0;
    }
}

void compact_party_slots(int* party_array) {
    int write = 0;
    for (int i = 0; i < gRules.combat_slots; i++) {
        if (party_array[i] != -1) {
            party_array[write++] = party_array[i];
        }
    }
    while (write < gRules.combat_slots) {
        party_array[write++] = -1;
    }
}

const char* get_hero_name(int id) {
    static char bufs[8][96];
    static int slot = 0;
    if (id <= 0 || id >= MAX_ENTITIES) return "Unknown";
    int cls = c_crew_faction[id];
    const char* cls_name = (blueprint_names && cls > 0 && cls < MAX_CLASSES && blueprint_names[cls][0] != '\0') ? blueprint_names[cls] : NULL;
    if (c_crew_name[id][0] != '\0' && cls_name) {
        char* out = bufs[slot];
        slot = (slot + 1) & 7;
        snprintf(out, 96, "%s, %s", c_crew_name[id], cls_name);
        return out;
    }
    if (c_crew_name[id][0] != '\0') return c_crew_name[id];
    if (cls_name) return cls_name;
    return "Indenture";
}

static void copy_word_safe(char* dst, size_t max_len, const char* src, size_t min_keep) {
    if (!dst || max_len == 0) return;
    if (!src) {
        dst[0] = '\0';
        return;
    }
    size_t len = strlen(src);
    if (len < max_len) {
        memcpy(dst, src, len + 1);
        return;
    }
    size_t cut = max_len - 1;
    while (cut > min_keep && src[cut] != ' ' && src[cut] != '-') cut--;
    while (cut > 0 && (src[cut - 1] == ' ' || src[cut - 1] == '-')) cut--;
    if (cut == 0) cut = max_len - 1;
    memcpy(dst, src, cut);
    dst[cut] = '\0';
}

static void format_scion_name(char* dst, size_t max_len, const char* first, const char* dynasty) {
    const char* house = dynasty ? dynasty : "";
    if (strncmp(house, "The ", 4) == 0 && house[4] != '\0') house += 4;

    const char* of_pos = strstr(house, " of ");
    if (of_pos && of_pos[4] != '\0') {
        house = of_pos + 4;
        if (strncmp(house, "the ", 4) == 0 && house[4] != '\0') house += 4;
    }

    char cand[128];
    int n = snprintf(cand, sizeof(cand), "%s of %s", first, house);
    if (n > 0 && (size_t)n < max_len) {
        snprintf(dst, max_len, "%s", cand);
        return;
    }

    size_t keep = strlen(first) + 4;
    if (keep >= max_len) keep = 0;
    copy_word_safe(dst, max_len, cand, keep);
}

void generate_indenture_name(int id) {
    if (id <= 0 || id >= MAX_ENTITIES) return;
    static const char* first_names[] = {"Kael",    "Vane",   "Soren",   "Maren", "Corvus", "Talia", "Orin",   "Lyra",
                                        "Cassian", "Vesper", "Dax",     "Alden", "Nyx",    "Ronan", "Caelum", "Isolde",
                                        "Torin",   "Sable",  "Garrick", "Freya", "Lucian", "Zara",  "Bram",   "Elara"};
    static const char* surnames[] = {"Voss",  "Korr", "Thorne", "Vance",  "Marrow", "Graves", "Harrow",  "Stahl",
                                     "Krell", "Dorn", "Vex",    "Mercer", "Kade",   "Rye",    "Ashford", "Falk"};
    const char* fn = first_names[rand() % (sizeof(first_names) / sizeof(first_names[0]))];
    int dyn_id = c_crew_dynasty[id];
    if (dyn_id > 0 && dyn_name && dyn_id < MAX_DYNASTIES && dyn_name[dyn_id][0] != '\0') {
        format_scion_name(c_crew_name[id], sizeof(c_crew_name[id]), fn, dyn_name[dyn_id]);
    } else {
        const char* sn = surnames[rand() % (sizeof(surnames) / sizeof(surnames[0]))];
        snprintf(c_crew_name[id], sizeof(c_crew_name[id]), "%s %s", fn, sn);
    }
}
