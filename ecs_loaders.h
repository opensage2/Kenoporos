#ifndef ECS_LOADERS_H
#define ECS_LOADERS_H

#include "cJSON.h"

// Core JSON Helpers
int get_json_int(cJSON* parent, const char* key, int default_val);
void get_json_string(cJSON* parent, const char* key, char* dest, size_t max_len, const char* default_val);
cJSON* get_json_array(cJSON* parent, const char* key);
int get_max_json_id(cJSON* array, const char* id_key);
char* read_file_to_buffer(const char* filename);
void get_opensage_path(char* buffer, size_t max_len, const char* game_title, const char* filename);
int collect_mod_files(const char* base_file, const char* mod_rel_path, char out_paths[][256], int max_paths);

// Blueprint Loaders
void load_graft_data(void);
void load_anomaly_data(void);
void load_location_data(void);
void load_virtue_data(void);
void load_loot_data(void);
void load_bivouac_data(void);
void load_facility_data(void);
void load_class_data(void);
void load_equity_data(void);
void load_enemy_data();
void load_event_data(void);
void load_curio_data(void);
void load_quirk_data(void);
void load_skill_data(void);
void load_mutilation_data(void);
void load_reliquary_data(void);
void load_friction_data(void);
void load_status_data(void);
void load_mandate_data(void);
void load_dynasty_data(void);
void load_political_factions(void);
void load_mod_hierarchy_and_priority(void);
void load_item_data(void);
void load_drill_data(void);
void load_string_data(void);
void load_theme_data(void);
void load_lore_data(void);
void load_encounter_data(void);
int init_game_rules(const char* filepath);
void load_window_data(void);
#endif