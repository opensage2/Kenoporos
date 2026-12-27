#ifndef ECS_GLOBALS_H
#define ECS_GLOBALS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#define ANSI_COLOR_RED "\x1b[31m"
#define ANSI_COLOR_GREEN "\x1b[32m"
#define ANSI_COLOR_YELLOW "\x1b[33m"
#define ANSI_COLOR_BLUE "\x1b[34m"
#define ANSI_COLOR_MAGENTA "\x1b[35m"
#define ANSI_COLOR_CYAN "\x1b[36m"
#define ANSI_COLOR_RESET "\x1b[0m"

#ifdef USE_SDL
#include <SDL_mixer.h>
extern Mix_Chunk* sfx_hit;
extern Mix_Chunk* sfx_heal;
extern Mix_Music* bgm_dungeon;
#endif

// --- STATIC ENGINE LIMITS ---
#define MAX_ENTITIES 1000
#define MAX_NODES 20
#define MAX_HQ_SLOTS 5
#define MAX_UPGRADES 5
#define MAX_FACILITY_LEVELS 3
#define MAX_COMBAT_SLOTS 8
#define MAX_UNIT_SKILLS 8
#define MAX_STATUSES 50
#define MAX_MOD_FILES 64
#define MAX_LOG_LINES 50
#define MAX_QUEST_BOARD 20
#define MAX_STATUS_EFFECTS 20
#define MAX_CANDLES 16
#define MAX_MANDATE_ITEM_MULTS 8

typedef struct {
    int open;
    int high;
    int low;
    int close;
} Candle;

extern Candle (*eq_history)[MAX_CANDLES];
extern int* eq_hist_count;
extern Candle (*item_history)[MAX_CANDLES];
extern int* item_hist_count;

void record_candle(Candle* hist, int* count, int open_p, int close_p);
void seed_candle_history(Candle* hist, int* count, int base_price, int seed_bars);

typedef struct {
    int id;
    char name[32];
    int dot_hp;
    int resist_type;  // Maps to c_res_bleed, c_res_blight, etc.
} StatusEffectDef;

extern StatusEffectDef status_dictionary[MAX_STATUS_EFFECTS];

extern char path_classes[MAX_MOD_FILES][128];
extern int path_classes_count;

extern char path_enemies[MAX_MOD_FILES][128];
extern int path_enemies_count;

extern char path_equities[MAX_MOD_FILES][128];
extern int path_equities_count;

extern char path_locations[MAX_MOD_FILES][128];
extern int path_locations_count;

extern char path_factions[MAX_MOD_FILES][128];
extern int path_factions_count;

extern char path_statuses[MAX_MOD_FILES][128];
extern int path_statuses_count;

extern char path_skills[MAX_MOD_FILES][128];
extern int path_skills_count;

extern char path_scripts[MAX_MOD_FILES][128];
extern int path_scripts_count;

typedef enum {
    STATE_MAIN_MENU,
    STATE_BRIEFING,
    STATE_HQ,
    STATE_EMBARK,
    STATE_TRANSIT,
    STATE_EXPEDITION,
    STATE_RETURN_TRANSIT,
    STATE_GAME_OVER,
    STATE_VICTORY,
} GameState;

typedef enum {
    HQ_MAIN,
    HQ_OUTPOST_MAIN,
    HQ_OUTPOST_BUILD,
    HQ_OUTPOST_UPGRADE,
    HQ_ROSTER_MAIN,
    HQ_ROSTER_SWAP,
    HQ_ROSTER_DISMISS,
    HQ_CARGO_OVERFLOW,
    HQ_DEPOT,
    HQ_VAULT,
    HQ_EXCHANGE,
    HQ_EXCHANGE_TRADE,
    HQ_DIPLOMACY,
    HQ_ROSTER_REORDER,
    HQ_CYBERNETICS,
    HQ_CONFESSIONAL,
    HQ_DEPOT_TRANSFER,
    HQ_VICTORY,
    HQ_TRADE,
    HQ_TRADE_TRANSFER,
    HQ_PRE_FLIGHT,
    HQ_DRILLS,
    HQ_MOD_MODAL,
} HQState;
typedef enum {
    EXPED_EVAL_NODE,
    EXPED_HAZARD_WAIT,
    EXPED_BIVOUAC_WAIT,
    EXPED_COMBAT_INIT,
    EXPED_COMBAT_TURN_CALC,
    EXPED_COMBAT_EVAL_ACTOR,
    EXPED_COMBAT_WAIT_SKILL,
    EXPED_COMBAT_WAIT_TARGET,
    EXPED_COMBAT_CONFIRM_TARGET,
    EXPED_INSPECT_TARGET,
    EXPED_COMBAT_WAIT_MOVE,
    EXPED_COMBAT_ENEMY_ACT,
    EXPED_COMBAT_WIN,
    EXPED_CURIO_WAIT,
    EXPED_WAIT_DECISION,
    EXPED_LOG_VIEW
} ExpedState;
extern int pending_target_slot;
extern char game_over_reason[256];

typedef struct {
    int active;
    int location_id;
    int anomaly_id;
    int mission_type;  // 1=Exterm, 2=Assassination, 3=Salvage, 4=Sabotage
    int target_equity;
    int distance;
    int difficulty_modifier;
    int reward_credits;
} Quest;

typedef struct {
    float panopticon_tithe_base_pct;
    float panopticon_tithe_max_pct;
    int stress_threshold_cascade;
    int stress_deaths_door_penalty;
    float affinity_dmg_bonus_bonded;
    float affinity_friction_mult_resentful;

    // Sound
    int master_volume;
    int bgm_volume;

    int recruit_cost;
    int roster_heal_cost;
    float terminal_speed_mult;
    int max_momentum;
    int base_mission_momentum;
    int min_start_momentum;
    float affinity_momentum_scale;
    int quirk_purge_cost;
    int quirk_roll_cost;

    // Stress & Combat
    int stress_heart_attack;       // default: 200
    int stress_post_heart_attack;  // default: 170
    int stress_fervor_min;         // default: -20
    int stress_enemy_hit;          // default: 10
    int stress_crit_received;      // default: 15
    float crit_dmg_mult;           // default: 1.5f
    int mutilation_chance_pct;     // default: 40
    int retreat_chance_pct;        // default: 60
    int impetus_momentum_cost;     // default: 30
    int affinity_bond_threshold;   // default: 25
    int affinity_rival_threshold;  // default: -25

    // HQ Services
    int cost_canonize;        // default: 500
    int cost_graft_cr;        // default: 1000
    int cost_graft_iron;      // default: 10
    int cost_absolve;         // default: 2500
    int cost_diplomacy_cr;    // default: 500
    int cost_diplomacy_iron;  // default: 5

    int default_enemy_skill_id;
    int combat_slots;
    int skills_per_unit;
    int build_resource_item_id;
    int diplomacy_resource_item_id;
    int graft_resource_item_id;

    int power_enabled;
    int power_overload_acc_penalty;
    char power_label[32];
    char power_unit[16];

    int mandate_trigger_mode;  // 0=Off, 1=On Audit, 2=Per Debrief Chance
    int mandate_chance_pct;
    int mandate_max_active;
    char mandate_label[32];

    // Total-Conversion Item IDs & Campaign Rules
    int rations_item_id;
    int salvage_item_id;
    int hazard_dmg_item_id;
    int hazard_stress_item_id;
    int audit_cycle_length;
    int starting_audit_quota;
    int win_equity_id;
    int finale_enemy_category;

    // Subsystem Toggles (1=Enabled, 0=Hidden/Disabled)
    int feature_exchange;
    int feature_diplomacy;
    int feature_cybernetics;
    int feature_drills;
    int feature_reliquaries;
    int feature_outposts;
    int feature_audit;
    int feature_buyout;

    // Campaign Settings
    int tutorial_enabled;
    int tutorial_enemy_id;
    int starter_classes[4];
    int starter_class_count;

    // Combat Tokens & Pacing Constants
    int token_vuln_pct;
    int token_block_pct;
    int token_blind_acc_pen;
    int token_combo_dmg_pct;
    int token_combo_crit_pct;
    int stall_turn_limit;
    int stall_turn_limit_boss;
    int revenant_turn_trigger;
    int revenant_return_chance_pct;
    float revenant_stat_mult;
    int camp_actions_per_bivouac;

    // Economy & Political Constants
    int trade_buy_pct;
    int trade_sell_pct;
    int tax_inf_low;
    int tax_rate_low;
    int tax_inf_high;
    int tax_rate_high;
    int tax_immunity_shares;
    int perimeter_raid_threat;
    int perimeter_raid_pct;
    int perimeter_raid_cap;
    int audit_base_quota;
    int audit_max_quota;
    int audit_growth_pct;
    int audit_default_surcharge_pct;
    int buyout_disclosure_pct;
    int buyout_cooloff_pct;
    int buyout_premium_pct;
    int margin_call_pct;
    int short_fee_pct;
    int max_drills_per_hero;
} GameRules;

typedef enum {
    EVENT_SYS_MSG,       // text logs
    EVENT_COMBAT_DMG,    // Entity took damage
    EVENT_COMBAT_HEAL,   // Entity healed
    EVENT_STATUS_APPLY,  // Status effect
    EVENT_ENTITY_DEATH   // Entity was destroyed
} EventType;

typedef struct {
    EventType type;
    int source_id;             // who initiated? (-1 if system)
    int target_id;             // affected pawn
    int value;                 // Damage/Heal amounts
    char string_payload[128];  // payload
} GameEvent;

#define MAX_KNOWN_MODS 64
typedef struct {
    char name[64];
    int active;
    char title[64];
    char author[64];
    char version[24];
    char description[160];
    char
        requires[
            64];
    int total_conversion;
} ModEntry;

extern ModEntry known_mods[MAX_KNOWN_MODS];
extern int known_mod_count;
extern int selected_mod_idx;

void save_mod_load_order(void);

#define MAX_MOD_VARS 128
typedef struct {
    char key[64];
    char value[128];
} ModVar;

extern ModVar mod_vars[MAX_MOD_VARS];
extern int mod_var_count;
const char* get_mod_var(const char* key);
void set_mod_var(const char* key, const char* val);
void clear_mod_vars(void);
void clear_entity_slot(int id);
void compact_party_slots(int* party_array);

#define MAX_GAME_STRINGS 512
typedef struct {
    char key[64];
    char value[160];
} GameString;
extern GameString game_strings[MAX_GAME_STRINGS];
extern int game_string_count;
const char* T(const char* key, const char* fallback);
void set_game_string(const char* key, const char* val);
void clear_game_strings(void);

#define MAX_MOD_HQ_ACTIONS 16
typedef struct {
    char id[32];
    char label[64];
    char lua_callback[64];
} ModHQAction;
extern ModHQAction mod_hq_actions[MAX_MOD_HQ_ACTIONS];
extern int mod_hq_action_count;
void register_mod_hq_action(const char* id, const char* label, const char* cb);
void clear_mod_hq_actions(void);

typedef struct {
    char box_tl[8], box_tr[8], box_bl[8], box_br[8], box_h[8], box_v[8];
    char crit_tl[8], crit_tr[8], crit_bl[8], crit_br[8], crit_h[8], crit_v[8];
    char shadow[8];
    char border_color[32];
    char crit_color[32];
    char accent_color[32];
    char muted_color[32];

    // Title Planet & Logo
    int planet_enabled;
    int planet_ring_enabled;
    float planet_ring_tilt;
    float planet_bands;
    int planet_rgb[6][3];
    int ring_rgb[3][3];
    int logo_grad[5][3];
} GameTheme;
extern GameTheme gTheme;

#define MAX_BRIEFING_PAGES 6
#define MAX_BRIEFING_LINES 8
#define MAX_TOME_LINES 16
typedef struct {
    char title_banner[64];
    char title_subtitle[64];
    char briefing_header[64];
    int briefing_page_count;
    int briefing_line_counts[MAX_BRIEFING_PAGES];
    char briefing_pages[MAX_BRIEFING_PAGES][MAX_BRIEFING_LINES][160];
    int tome_line_count;
    char tome_lines[MAX_TOME_LINES][160];
} GameLore;
extern GameLore gLore;

#define MAX_ENCOUNTERS 64
typedef struct {
    int id;
    char name[50];
    int tier;
    int location_id;
    int is_boss;
    int weight;
    int slot_count;
    int slots[MAX_COMBAT_SLOTS];
} EncounterDef;
extern EncounterDef encounters[MAX_ENCOUNTERS];
extern int loaded_encounter_count;

#define MAX_MOD_MODAL_OPTS 12
typedef struct {
    char title[64];
    char body[256];
    char options[MAX_MOD_MODAL_OPTS][64];
    int option_count;
    char lua_callback[64];
} ModModalState;
extern ModModalState gModModal;

#define MAX_MOD_WIN_LINES 16
#define MAX_MOD_WIN_OPTS 16
#define MAX_DATA_WINDOWS 32

typedef struct {
    char label[64];
    char next_window[32];
    char lua_callback[64];
    bool disabled;
} ModWindowOpt;

typedef struct {
    bool is_open;
    bool is_critical;
    bool closable;
    int width;
    int cursor;
    int scroll;
    char id[32];
    char title[64];
    char footer[96];
    char lines[MAX_MOD_WIN_LINES][256];
    int line_count;
    ModWindowOpt options[MAX_MOD_WIN_OPTS];
    int option_count;
    char on_select[64];
    char on_lr[64];
    char on_close[64];
} ModWindow;

extern ModWindow gModWindow;
extern ModWindow data_windows[MAX_DATA_WINDOWS];
extern int loaded_window_count;
bool open_data_window(const char* id);

int run_lua_filter(const char* hook_name, int a, int b, int c, int default_val);
void trigger_custom_victory(const char* custom_msg);

#define MAX_EVENT_QUEUE 256
extern GameEvent event_queue[MAX_EVENT_QUEUE];
extern int current_event_count;

void push_event(EventType type, int source, int target, int val, const char* payload);
void process_event_queue(void);

extern GameRules gRules;

// --- DYNAMIC BLUEPRINT CAPACITIES ---
extern int MAX_CLASSES;
extern int MAX_ENEMIES;
extern int MAX_EVENTS;
extern int MAX_POS_QUIRKS;
extern int MAX_NEG_QUIRKS;
extern int MAX_SKILLS;
extern int MAX_MUTILATIONS;
extern int MAX_RELIQUARIES;
extern int MAX_CAMP_SKILLS;
extern int MAX_GRAFTS;
extern int MAX_FRICTIONS;
extern int MAX_ANOMALIES;
extern int MAX_LOCATIONS;
extern int MAX_VIRTUES;
extern int MAX_LOOT_ITEMS;
extern int MAX_MANDATES;
extern int MAX_EQUITIES;
extern int MAX_FACILITIES;
extern int MAX_FACTIONS;
extern int MAX_DYNASTIES;
extern int MAX_CURIOS;
extern int MAX_ITEMS;
extern int MAX_DRILLS;

// --- DYNAMIC BLUEPRINT POINTERS ---
extern char (*blueprint_names)[50];
extern int (*blueprint_skills)[MAX_UNIT_SKILLS];
extern int (*e_bp_skills)[MAX_UNIT_SKILLS];
extern int* blueprint_hp;
extern int* blueprint_stress;
extern int* blueprint_spd;
extern int* blueprint_acc;
extern int* blueprint_dodge;
extern int* blueprint_crit;
extern int* blueprint_min_dmg;
extern int* blueprint_max_dmg;
extern int* blueprint_res_breach;
extern int* blueprint_res_plasma;
extern int* blueprint_res_stun;
extern int* blueprint_res_move;
extern int* blueprint_db_resist;
extern int* blueprint_size_slots;
extern int* blueprint_res_bleed;
extern int* blueprint_res_blight;
extern int* blueprint_res_debuff;

extern char (*curio_name)[50];
extern char (*curio_prompt)[256];
extern int* curio_cleansing_item;  // 1=Iron, 2=Fuel, 3=Salvage, 4=Rations, 5=Charge, 6=Jammer
extern int* curio_reward_credits;
extern int* curio_reward_heal;
extern int* curio_risk_dmg;
extern int* curio_risk_stress;
extern int* curio_risk_status_id;
extern int* curio_bare_chance;  // % chance of success if touched bare-handed
extern int* curio_forced_quirk_id;
extern int* curio_reward_quirk;
extern int* curio_wrong_item_punish;
extern int curio_actor_slot;
extern char (*curio_lua_hook)[50];

extern char (*e_bp_name)[50];
extern char (*e_bp_boss_track)[128];
extern int* e_bp_hp;
extern int* e_bp_spd;
extern int* e_bp_acc;
extern int* e_bp_dodge;
extern int* e_bp_crit;
extern int* e_bp_min_dmg;
extern int* e_bp_max_dmg;
extern int* e_bp_res_breach;
extern int* e_bp_res_plasma;
extern int* e_bp_res_stun;
extern int* e_bp_res_move;
extern int* e_bp_category;
extern int* e_bp_target_priority;
extern int* e_bp_actions;
extern int* e_bp_size_slots;
extern int* e_bp_res_bleed;
extern int* e_bp_res_blight;
extern int* e_bp_res_debuff;
extern int* e_bp_tier;
extern int* e_bp_threat_cost;

extern char (*ui_mission_types)[50];
extern int ui_mission_type_count;
extern char (*ui_rarity_tags)[50];
extern char (*ui_panopticon_tags)[50];

extern char (*event_prompt)[256];
extern int* event_fail_dmg;
extern int* event_bypass_id;
extern char (*event_bypass_prompt)[128];
extern int* event_fail_stress;
extern int* event_fail_momentum;
extern char (*event_lua_hook)[50];

extern char (*quirk_pos_name)[50];
extern int* quirk_pos_dmg;
extern int* quirk_pos_hp;
extern int* quirk_pos_fervor;
extern char (*quirk_neg_name)[50];
extern int* quirk_neg_stress_mult;

extern char (*skill_name)[50];
extern char (*skill_desc)[128];
extern char (*skill_script_hook)[50];
extern int (*skill_launch)[MAX_COMBAT_SLOTS];
extern int (*skill_target)[MAX_COMBAT_SLOTS];
extern int* skill_acc_mod;
extern int* skill_is_aoe;
extern int* skill_crit_mod;
extern int (*skill_slot_dmg_mod)[MAX_COMBAT_SLOTS];
extern int* skill_effect_type;
extern int* skill_effect_chance;
extern int* skill_effect_amount;
extern int* skill_effect_dur;
extern int* skill_is_heal;
extern int* skill_heal_min;
extern int* skill_heal_max;
extern int* skill_clears_dots;
extern int* skill_bane_target;
extern int* skill_bane_mult;
extern int* skill_move_target;
extern int* skill_move_chance;
extern int* skill_apply_vuln;
extern int* skill_apply_blind;
extern int* skill_apply_combo;
extern int* skill_consume_combo;
extern int* skill_apply_stealth;
extern int* skill_apply_guard;
extern int* skill_clears_stealth;
extern int* skill_apply_block;
extern int* skill_self_move;
extern int* skill_cooldown;
extern int* skill_is_repeatable;

extern char (*mut_name)[50];
extern int* mut_spd_mod;
extern int* mut_acc_mod;
extern int* mut_dodge_mod;
extern char (*mut_canon_name)[50];
extern int* mut_canon_dmg_mod;
extern int* mut_canon_crit_mod;
extern int* mut_canon_res_stun;

extern char (*req_name)[50];
extern int* req_rarity;
extern int* req_acc_mod;
extern int* req_dmg_mod;
extern int* req_dodge_mod;
extern int* req_spd_mod;
extern int* req_crit_mod;
extern int* req_awakened_id;
extern int* req_corrupted_id;
extern int* req_on_crit_heal;
extern int* req_on_kill_stress;
extern int* req_dmg_vs_category;
extern int* req_target_category;
extern char (*req_lua_hook)[50];
extern int* inventory_reliquaries;
extern int* inventory_reliquaries_decrypted;

extern char (*virtue_name)[50];
extern int* virtue_dmg_mod;
extern int* virtue_dodge_mod;
extern int* virtue_spd_mod;

extern char (*camp_skill_name)[50];
extern int* camp_skill_cost;
extern int* camp_skill_type;
extern int* camp_skill_amount;
extern int* camp_skill_target;  // 0=Self, 1=Party-Wide
extern char (*camp_skill_lua_hook)[50];

extern char (*mand_name)[50];
extern char (*mand_desc)[128];
extern int* mand_iron_mult;
extern int* mand_salvage_mult;
extern int* mand_fuel_mult;
extern int* mand_heal_mult;
extern int* mand_panopticon_lock;
extern int* mand_duration;
extern int* active_mandate_timers;
extern int* mand_recruit_mult;
extern char (*mand_lua_hook)[50];
extern int (*mand_item_mult_id)[MAX_MANDATE_ITEM_MULTS];
extern int (*mand_item_mult_val)[MAX_MANDATE_ITEM_MULTS];
extern int* mand_item_mult_count;

extern char (*eq_name)[50];
extern char (*eq_ticker)[5];
extern char (*eq_desc)[128];
extern int* eq_price;
extern int* eq_yield;
extern int* eq_div_per_share;
extern int* eq_shares_owned;
extern int* eq_shares_shorted;
extern int* eq_sponsor_id;
extern int* eq_monopoly_source;
extern int* eq_monopoly_target;
extern char (*pol_fac_name)[50];
extern char (*pol_fac_type)[50];
extern int* pol_fac_tax;
extern char (*eq_facility_name)[50];
extern int* eq_upgrade_count;
extern char (*eq_upg_name)[MAX_UPGRADES][50];
extern int (*eq_upg_effect_type)[MAX_UPGRADES];
extern int (*eq_upg_amount)[MAX_UPGRADES];
extern int (*eq_upg_shares_req)[MAX_UPGRADES];
extern int (*eq_upg_cost_cr)[MAX_UPGRADES];
extern int (*eq_upg_cost_iron)[MAX_UPGRADES];
extern char (*eq_patent_name)[64];
extern int *eq_patent_type, *eq_patent_shares, *eq_patent_val;

extern char (*fac_name)[50];
extern char (*fac_sponsor)[50];
extern int* fac_sponsor_id;
extern char (*fac_desc)[128];
extern int* fac_effect_type;
extern int* fac_max_levels;
extern int (*fac_cost_cr)[MAX_FACILITY_LEVELS];
extern int (*fac_cost_iron)[MAX_FACILITY_LEVELS];
extern int (*fac_upkeep_fuel)[MAX_FACILITY_LEVELS];

extern int (*fac_effect_val)[MAX_FACILITY_LEVELS];
extern int* fac_target_item;
extern int* fac_build_res_id;
extern char (*fac_lua_hook)[50];
extern char path_facilities[MAX_MOD_FILES][128];
extern int path_facilities_count;

extern char (*loot_name)[50];
extern int* loot_drop_chance;
extern int* loot_value;

extern char (*anom_name)[50];
extern char (*anom_desc)[128];
extern int* anom_plasma_mult;
extern int* anom_dodge_mod;
extern int* anom_heal_mult;

extern char (*loc_name)[50];
extern char (*loc_desc)[128];
extern int (*loc_cat_pool)[10];
extern int* loc_cat_count;
extern int* loc_hazard_type;
extern int* loc_base_payout;
extern int* loc_escalation_rate;
extern int* loc_escalation_type;
extern int* loc_owner_faction_id;
extern int* loc_threat;
extern int* loc_influence;
extern int* loc_w_combat;
extern int* loc_w_hazard;
extern int* loc_w_curio;
extern int* loc_w_empty;
extern int* loc_has_bivouac;
extern int* loc_has_boss;
extern int selected_embark_loc;

extern char (*graft_name)[50];
extern int* graft_type;
extern int* graft_target_mut;
extern int* graft_dmg_mod;
extern int* graft_acc_mod;
extern int* graft_dodge_mod;
extern int* graft_spd_mod;
extern int* graft_stress_pen;
extern int* inventory_bionics;

extern int* fric_class_a;
extern int* fric_class_b;
extern int* fric_pen;
extern char (*fric_bark)[128];

extern char (*dyn_name)[50];
extern int* dyn_relation;
extern int* dyn_merged_with;

extern int* blueprint_dynasty_id;  // 0 = Generic, >0 = Noble Scion
extern int* eq_earnings;
extern int* eq_growth;
extern int* fac_power_draw;

extern char (*item_name)[50];
extern int* item_base_price;
extern int* item_market_price;
extern int* item_is_illegal;
extern int* item_auto_stash;
extern int* item_is_critical;

extern int resolve_checks_this_round;

// --- BLUEPRINT LOAD TRACKERS ---
extern int loaded_graft_count;
extern int loaded_friction_count;
extern int loaded_anomaly_count;
extern int loaded_location_count;
extern int loaded_mutilation_count;
extern int loaded_event_count;
extern int loaded_class_count;
extern int loaded_enemy_count;
extern int loaded_pos_quirk_count;
extern int loaded_neg_quirk_count;
extern int loaded_loot_count;
extern int loaded_req_count;
extern int loaded_virtue_count;
extern int loaded_mandate_count;
extern int loaded_equity_count;
extern int loaded_facility_count;
extern int loaded_status_count;

// --- LIVE ENGINE STATE ---
extern unsigned int run_seed;
extern int ship_max_power;

extern Quest quest_board[MAX_QUEST_BOARD];
extern int active_quest_count;
extern Quest active_quest;
extern GameState current_state;

extern int global_debt_cycle;
extern int audit_quota;
extern int runs_completed;
extern int buyout_premium_active;

extern int ship_max_hull;
extern int ship_max_fuel;
extern int squad_momentum;
extern int ship_hull;
extern int distance_remaining;
extern int expedition_telemetry;
extern int boss_spawned;
extern int market_iron_price;
extern int next_entity_id;
extern int ship_max_cargo;

extern int hq_facility_sponsor_med;
extern int hq_slots_active[MAX_HQ_SLOTS];
extern int hq_slots_level[MAX_HQ_SLOTS];

extern int grid_nodes[MAX_NODES];
extern int current_node;
extern int total_nodes;
extern int panopticon_level;
extern int is_extraction;
extern int grid_scouted;

extern int session_salvage_extracted;
extern int session_iron_spent;
extern int sector_escalation;

extern int active_party[MAX_COMBAT_SLOTS];
extern int enemy_party[MAX_COMBAT_SLOTS];

// --- LIVE ECS ARRAYS ---
extern int c_entity_active[MAX_ENTITIES];
extern int c_credits[MAX_ENTITIES];
extern int c_actions[MAX_ENTITIES];
extern int c_crew_active[MAX_ENTITIES];
extern char c_crew_name[MAX_ENTITIES][32];
extern int c_crew_faction[MAX_ENTITIES];
extern int c_crew_health[MAX_ENTITIES];
extern int c_crew_stress[MAX_ENTITIES];
extern int c_crew_weapon_dmg[MAX_ENTITIES];
extern int c_skills[MAX_ENTITIES][MAX_UNIT_SKILLS];
extern int c_token_vuln[MAX_ENTITIES];
extern int c_token_blind[MAX_ENTITIES];
extern int c_token_combo[MAX_ENTITIES];
extern int c_token_block[MAX_ENTITIES];
extern int c_stealth_dur[MAX_ENTITIES];
extern int c_guarded_by[MAX_ENTITIES];
extern int c_guard_dur[MAX_ENTITIES];
extern int c_target_priority[MAX_ENTITIES];
extern int c_crew_quirk_pos[MAX_ENTITIES];
extern int c_crew_quirk_neg[MAX_ENTITIES];
extern int c_spd[MAX_ENTITIES];
extern int c_acc[MAX_ENTITIES];
extern int c_dodge[MAX_ENTITIES];
extern int c_crit[MAX_ENTITIES];
extern int c_min_dmg[MAX_ENTITIES];
extern int c_max_dmg[MAX_ENTITIES];
extern int c_res_breach[MAX_ENTITIES];
extern int c_res_plasma[MAX_ENTITIES];
extern int c_res_stun[MAX_ENTITIES];
extern int c_res_move[MAX_ENTITIES];
extern int c_res_bleed[MAX_ENTITIES];
extern int c_res_blight[MAX_ENTITIES];
extern int c_res_debuff[MAX_ENTITIES];
extern int c_skill_cd[MAX_ENTITIES][MAX_UNIT_SKILLS];
extern int c_last_skill[MAX_ENTITIES];
extern int c_max_hp[MAX_ENTITIES];
extern int c_temp_acc[MAX_ENTITIES];
extern int c_temp_dodge[MAX_ENTITIES];
extern int c_perm_spd[MAX_ENTITIES];
extern int c_perm_acc[MAX_ENTITIES];
extern int c_perm_dodge[MAX_ENTITIES];
extern int c_perm_crit[MAX_ENTITIES];
extern int c_perm_hp[MAX_ENTITIES];
extern uint64_t c_drill_mask[MAX_ENTITIES];
extern int c_drill_count[MAX_ENTITIES];
extern int c_status_dur[MAX_ENTITIES][MAX_STATUSES];
extern int c_status_mag[MAX_ENTITIES][MAX_STATUSES];

extern char (*stat_name)[50];
extern int* stat_dot_hp;
extern int* stat_dot_stress;
extern int* stat_spd_mod;
extern int* stat_dodge_mod;
extern int* stat_is_stun;
extern int* stat_armor_shred;
extern int* stat_is_aegis;
extern int* stat_is_riposte;
extern int* stat_is_blood_frenzy;
extern int* stat_is_overclocked;
extern int* stat_telemetry_leech;
extern int* stat_is_magnetized;
extern int* stat_is_superconductive;
extern int* stat_gyroscopic_lock;
extern int* stat_paranoia;
extern int* stat_excommunicated;
extern int* stat_is_laceration;
extern int* stat_resist_type;  // 0=Debuff, 1=Bleed, 2=Blight, 3=Stun, 4=Move
extern int* stat_is_overwatch;

extern int* ship_cargo;  // Size: MAX_ITEMS
extern int* hq_cargo;    // Size: MAX_ITEMS

extern int c_deaths_door[MAX_ENTITIES];
extern int c_db_resist[MAX_ENTITIES];
extern int c_mutilation[MAX_ENTITIES];
extern int c_is_wreckage[MAX_ENTITIES];
extern int c_category[MAX_ENTITIES];
extern int c_affliction[MAX_ENTITIES];
extern int c_is_sinner[MAX_ENTITIES];
extern int c_affinity[MAX_ENTITIES][MAX_ENTITIES];
extern int c_eq_slot1_xp[MAX_ENTITIES];
extern int c_eq_slot2_xp[MAX_ENTITIES];
extern int c_eq_slot1[MAX_ENTITIES];
extern int c_eq_slot2[MAX_ENTITIES];
extern int c_is_exalted[MAX_ENTITIES];
extern int c_virtue_chance[MAX_ENTITIES];
extern int c_graft[MAX_ENTITIES];
extern int c_is_canonized[MAX_ENTITIES];
extern int c_crew_dynasty[MAX_ENTITIES];
extern int c_cargo_intel[MAX_ENTITIES];
extern int c_overwatch_slot[MAX_ENTITIES];

extern int campaign_start_credits;
extern int campaign_start_iron;
extern int campaign_start_fuel;
extern int campaign_win_shares;

extern int screen_shake_frames;
extern int damage_flash_frames;

void engine_fatal_error(const char* title, const char* message);
void broadcast_lua_event(const char* event_name, int entity_id);
void shift_entity(int entity_id, int move_amount);

extern char input_buffer[16];
extern int input_len;
extern ExpedState exped_state;
extern bool roster_affinity_mode;
extern char sys_log[MAX_LOG_LINES][256];
extern int combat_turn_order[MAX_COMBAT_SLOTS * 4];
extern int combat_combatant_count;
extern int current_combatant_index;
extern int current_turn_number;
extern int active_hazard_roll;
extern float ai_decision_timer;
extern HQState current_hq_state;
extern int selected_hq_slot;
extern int selected_relic_id;
extern int selected_equity_id;
extern char active_save_file[256];
extern char save_slot_labels[3][128];
extern int current_menu_state;
extern int menu_page;
extern int active_revenant_id;

extern int pending_transfer_item;
extern int pending_skill_id;
extern int pending_confirm_action;  // 0=None, 1=Demolish, 2=Dismiss
extern int pending_target_entity;
extern bool roster_detail_mode;

void trigger_game_over(const char* reason);
int execute_script_hook(const char* hook_name, int attacker_id, int target_id);
void render_lua_panel(const char* hook_name, int x, int y, int max_h);
void add_to_log(const char* msg);
int get_max_hp(int entity_id);
const char* get_hero_name(int entity_id);
void generate_indenture_name(int id);
void recalc_hero_stats(int id);
void recalc_all_heroes(void);
int get_patent_bonus(int patent_type);
int get_mandate_item_mult(int base_val, int item_id);
int get_mandate_service_mult(int base_val, int service_type);  // 1=Heal, 2=Recruit
int get_facility_resource_id(int fac_id);
int get_total_item_stock(int item_id);
bool has_item_stock(int item_id, int amount);
bool spend_item_stock(int item_id, int amount);
int get_total_power_draw(void);
int get_effective_max_power(void);
int get_power_acc_penalty(void);

void save_game(void);
void add_momentum(int delta);
void init_mission_momentum(void);
void trigger_victory(void);

extern int ui_menu_x;
extern int ui_menu_y;
extern int ui_telemetry_x;
extern int ui_telemetry_y;
extern int ui_log_x;
extern int ui_log_y;

#define MAX_UI_PANELS 16

typedef struct {
    char id[32];
    char title[64];
    int column;
    int priority;
    int min_height;
    bool fill_remaining;
    char lua_hook[64];
    bool active;
} UIPanel;

extern UIPanel ui_panels[MAX_UI_PANELS];
extern int ui_panel_count;

extern bool debrief_review_mode;
void load_ui_schema(void);
int get_visible_length(const char* str);
void draw_overlay_box(int x, int y, int w, int h, const char* title, bool is_critical);

extern char path_audio[MAX_MOD_FILES][128];
extern int path_audio_count;

extern int loaded_drill_count;
extern int selected_drill_hero;
extern int selected_vault_slot;

extern char (*drill_name)[50];
extern char (*drill_desc)[128];
extern int *drill_cost_cr, *drill_cost_intel;
extern int *drill_hp, *drill_dmg, *drill_acc, *drill_crit, *drill_dodge, *drill_spd, *drill_req_id;

static inline bool is_hero_alive(int id) {
    return (id > 0 && id < MAX_ENTITIES && c_crew_active[id] == 1 && c_is_wreckage[id] == 0 && (c_crew_health[id] > 0 || c_deaths_door[id] == 1));
}

#endif
