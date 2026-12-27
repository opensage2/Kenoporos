#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef USE_SDL
#include <SDL2/SDL.h>
#endif

#include "cJSON.h"
#include "ecs_globals.h"
#include "ecs_loaders.h"

#ifdef _WIN32
#include <windows.h>
#else
#include <dirent.h>
#include <sys/stat.h>
#endif

#define MOD_ERROR_ABORT(file_name, err_type, err_desc, json_ptr)                      \
    do {                                                                              \
        FILE* err_log = fopen("errors.log", "a");                                     \
        if (err_log) {                                                                \
            fprintf(err_log, "[ERROR] %s: %s Module skipped.\n", err_type, err_desc); \
            fclose(err_log);                                                          \
        }                                                                             \
        printf(">> ERROR: %s in '%s'. Check errors.log.\n", err_type, file_name);     \
        if (json_ptr) {                                                               \
            cJSON_Delete(json_ptr);                                                   \
        }                                                                             \
        return;                                                                       \
    } while (0)

#define MOD_ERROR_CONTINUE(file_name, err_type, err_desc, json_ptr)                   \
    do {                                                                              \
        FILE* err_log = fopen("errors.log", "a");                                     \
        if (err_log) {                                                                \
            fprintf(err_log, "[ERROR] %s: %s Module skipped.\n", err_type, err_desc); \
            fclose(err_log);                                                          \
        }                                                                             \
        printf(">> WARNING: %s in '%s'. Skipped.\n", err_type, file_name);            \
        if (json_ptr) {                                                               \
            cJSON_Delete(json_ptr);                                                   \
        }                                                                             \
        continue;                                                                     \
    } while (0)

#define EXPAND_INT_ARRAY(arr, old_max, new_max)                                                \
    do {                                                                                       \
        void* temp = realloc(arr, (new_max) * sizeof(int));                                    \
        if (!temp) {                                                                           \
            printf(">> ERROR: Memory allocation failed for %s. Halting module load.\n", #arr); \
            return;                                                                            \
        }                                                                                      \
        arr = temp;                                                                            \
        memset(arr + (old_max), 0, ((new_max) - (old_max)) * sizeof(int));                     \
    } while (0)

#define EXPAND_STR_ARRAY(arr, old_max, new_max, str_len)                                       \
    do {                                                                                       \
        void* temp = realloc(arr, (new_max) * sizeof(char[str_len]));                          \
        if (!temp) {                                                                           \
            printf(">> ERROR: Memory allocation failed for %s. Halting module load.\n", #arr); \
            return;                                                                            \
        }                                                                                      \
        arr = temp;                                                                            \
        memset(arr + (old_max), 0, ((new_max) - (old_max)) * sizeof(char[str_len]));           \
    } while (0)

#define EXPAND_2D_INT_ARRAY(arr, old_max, new_max, second_dim)                                 \
    do {                                                                                       \
        void* temp = realloc(arr, (new_max) * sizeof(int[second_dim]));                        \
        if (!temp) {                                                                           \
            printf(">> ERROR: Memory allocation failed for %s. Halting module load.\n", #arr); \
            return;                                                                            \
        }                                                                                      \
        arr = temp;                                                                            \
        memset(arr + (old_max), 0, ((new_max) - (old_max)) * sizeof(int[second_dim]));         \
    } while (0)

#define EXPAND_3D_STR_ARRAY(arr, old_max, new_max, dim2, dim3)                                 \
    do {                                                                                       \
        void* temp = realloc(arr, (new_max) * sizeof(char[dim2][dim3]));                       \
        if (!temp) {                                                                           \
            printf(">> ERROR: Memory allocation failed for %s. Halting module load.\n", #arr); \
            return;                                                                            \
        }                                                                                      \
        arr = temp;                                                                            \
        memset(arr + (old_max), 0, ((new_max) - (old_max)) * sizeof(char[dim2][dim3]));        \
    } while (0)

static bool file_exists(const char* path) {
    FILE* fp = fopen(path, "r");
    if (fp) {
        fclose(fp);
        return true;
    }
    return false;
}

static void get_mod_base_path(const char* m_name, char* out, size_t out_len) {
    if ((m_name[0] != '\0' && m_name[1] == ':') || m_name[0] == '/' || m_name[0] == '\\') {
        snprintf(out, out_len, "%.*s", (int)(out_len - 1), m_name);
    } else {
        snprintf(out, out_len, "mods/%.*s", (int)(out_len > 6 ? out_len - 6 : 0), m_name);
    }
}

static void append_mod_path_if_exists(char paths[][128], int* count, const char* candidate) {
    if (*count >= MAX_MOD_FILES) return;
    if (file_exists(candidate)) {
        snprintf(paths[*count], 128, "%.127s", candidate);
        (*count)++;
    }
}

int collect_mod_files(const char* base_file, const char* mod_rel_path, char out_paths[][256], int max_paths) {
    int count = 0;
    int start_mod = 0;
    bool wipe_base = false;

    if (strcmp(mod_rel_path, "config.json") != 0 && strcmp(mod_rel_path, "strings.json") != 0 && strcmp(mod_rel_path, "keybinds.json") != 0 &&
        strcmp(mod_rel_path, "theme.json") != 0 && strcmp(mod_rel_path, "lore.json") != 0) {
        for (int i = 0; i < known_mod_count; i++) {
            if (known_mods[i].active == 1 && known_mods[i].total_conversion == 1) {
                char base[192], full[256];
                get_mod_base_path(known_mods[i].name, base, sizeof(base));
                snprintf(full, sizeof(full), "%s/%s", base, mod_rel_path);
                if (file_exists(full)) {
                    wipe_base = true;
                    start_mod = i;
                }
            }
        }
    }

    if (!wipe_base && base_file && file_exists(base_file) && count < max_paths) {
        snprintf(out_paths[count++], 256, "%s", base_file);
    }
    for (int i = start_mod; i < known_mod_count && count < max_paths; i++) {
        if (known_mods[i].active != 1) continue;
        char base[192], full[256];
        get_mod_base_path(known_mods[i].name, base, sizeof(base));
        snprintf(full, sizeof(full), "%s/%s", base, mod_rel_path);
        if (file_exists(full)) {
            snprintf(out_paths[count++], 256, "%s", full);
        }
    }
    return count;
}

int get_json_int(cJSON* parent, const char* key, int default_val) {
    if (!parent) return default_val;
    cJSON* item = cJSON_GetObjectItemCaseSensitive(parent, key);
    if (item && cJSON_IsNumber(item)) {
        return item->valueint;
    }
    return default_val;
}

void get_json_string(cJSON* parent, const char* key, char* dest, size_t max_len, const char* default_val) {
    if (!parent || !dest || max_len == 0) return;
    cJSON* item = cJSON_GetObjectItemCaseSensitive(parent, key);
    if (item && cJSON_IsString(item) && item->valuestring != NULL) {
        snprintf(dest, max_len, "%s", item->valuestring);
    } else if (default_val != dest) {
        snprintf(dest, max_len, "%s", default_val);
    }
}

cJSON* get_json_array(cJSON* parent, const char* key) {
    if (!parent) return NULL;
    cJSON* item = cJSON_GetObjectItemCaseSensitive(parent, key);
    if (item && cJSON_IsArray(item)) {
        return item;
    }
    return NULL;
}

#ifdef _WIN32
#include <direct.h>
#include <shlobj.h>
#define OS_MKDIR(p) _mkdir(p)
#define PATH_SEP "\\"
#else
#include <stdlib.h>
#include <sys/stat.h>
#define OS_MKDIR(p) mkdir(p, 0777)
#define PATH_SEP "/"
#endif

void get_opensage_path(char* out, size_t max_len, const char* game_name, const char* filename) {
    char base[512] = "";

#ifdef _WIN32
    if (SHGetFolderPathA(NULL, CSIDL_PERSONAL, NULL, SHGFP_TYPE_CURRENT, base) != S_OK) {
        const char* user = getenv("USERPROFILE");
        if (user && user[0] != '\0') {
            snprintf(base, sizeof(base), "%s\\Documents", user);
        } else {
            snprintf(base, sizeof(base), ".");
        }
    }
#else
    const char* home = getenv("HOME");
    if (home && home[0] != '\0') {
        snprintf(base, sizeof(base), "%s/Documents", home);
    } else {
        snprintf(base, sizeof(base), ".");
    }
#endif

    char dir1[512], dir2[512];
    snprintf(dir1, sizeof(dir1), "%s%sOpensage", base, PATH_SEP);
    OS_MKDIR(dir1);

    snprintf(dir2, sizeof(dir2), "%s%s%s", dir1, PATH_SEP, game_name);
    OS_MKDIR(dir2);

    if (filename && filename[0] != '\0') {
        snprintf(out, max_len, "%s%s%s", dir2, PATH_SEP, filename);
    } else {
        snprintf(out, max_len, "%s", dir2);
    }
}

#define ABSOLUTE_MAX_ID 2000  // safety hard cap

int get_max_json_id(cJSON* array, const char* id_key) {
    int max_id = 0;
    cJSON* item;
    cJSON_ArrayForEach(item, array) {
        int id = get_json_int(item, id_key, -1);
        if (id > ABSOLUTE_MAX_ID) {
            printf(">> WARNING: Mod ID %d exceeds engine hard-cap of %d. Ignoring.\n", id, ABSOLUTE_MAX_ID);
            continue;
        }
        if (id > max_id) max_id = id;
    }
    return max_id;
}

char* read_file_to_buffer(const char* filename) {
    FILE* fp = fopen(filename, "r");
    if (!fp) {
        return NULL;
    }
    fseek(fp, 0, SEEK_END);
    long filesize = ftell(fp);
    if (filesize < 0) {
        fclose(fp);
        return NULL;
    }
    fseek(fp, 0, SEEK_SET);
    char* buffer = malloc((size_t)filesize + 1);
    if (buffer) {
        size_t n = fread(buffer, 1, (size_t)filesize, fp);
        buffer[n] = '\0';
    }
    fclose(fp);
    return buffer;
}

void load_graft_data(void) {
    printf(">> Preparing: Forging Arms and Armor...\n");
    MAX_GRAFTS = 0;
    loaded_graft_count = 0;
    char files[MAX_MOD_FILES][256];
    int fcount = collect_mod_files("data/grafts.json", "grafts.json", files, MAX_MOD_FILES);

    for (int f = 0; f < fcount; f++) {
        char* buffer = read_file_to_buffer(files[f]);
        if (!buffer) {
            MOD_ERROR_CONTINUE(files[f], "File Load Error", "Could not read file.", NULL);
        }
        cJSON* json = cJSON_Parse(buffer);
        free(buffer);
        if (!json) {
            MOD_ERROR_CONTINUE(files[f], "Syntax Error", "JSON syntax is invalid.", NULL);
        }
        cJSON* grafts = get_json_array(json, "grafts");
        if (!grafts) {
            MOD_ERROR_CONTINUE(files[f], "Array Error", "Missing 'grafts' array.", json);
        }

        int max_id = get_max_json_id(grafts, "id");
        if (max_id >= MAX_GRAFTS) {
            int new_max = max_id + 1;
            EXPAND_STR_ARRAY(graft_name, MAX_GRAFTS, new_max, 50);
            EXPAND_INT_ARRAY(graft_type, MAX_GRAFTS, new_max);
            EXPAND_INT_ARRAY(graft_target_mut, MAX_GRAFTS, new_max);
            EXPAND_INT_ARRAY(graft_dmg_mod, MAX_GRAFTS, new_max);
            EXPAND_INT_ARRAY(graft_acc_mod, MAX_GRAFTS, new_max);
            EXPAND_INT_ARRAY(graft_dodge_mod, MAX_GRAFTS, new_max);
            EXPAND_INT_ARRAY(graft_spd_mod, MAX_GRAFTS, new_max);
            EXPAND_INT_ARRAY(graft_stress_pen, MAX_GRAFTS, new_max);
            EXPAND_INT_ARRAY(inventory_bionics, MAX_GRAFTS, new_max);
            MAX_GRAFTS = new_max;
        }
        cJSON* item;
        cJSON_ArrayForEach(item, grafts) {
            int idx = get_json_int(item, "id", -1);
            if (idx < 0 || idx >= MAX_GRAFTS) continue;
            bool ov = (graft_name[idx][0] != '\0');
            get_json_string(item, "name", graft_name[idx], 50, ov ? graft_name[idx] : "Unknown Graft");
            graft_type[idx] = get_json_int(item, "type", ov ? graft_type[idx] : 1);
            graft_target_mut[idx] = get_json_int(item, "target_mut", ov ? graft_target_mut[idx] : 0);
            graft_dmg_mod[idx] = get_json_int(item, "dmg_mod_percent", ov ? graft_dmg_mod[idx] : 0);
            graft_acc_mod[idx] = get_json_int(item, "acc_mod", ov ? graft_acc_mod[idx] : 0);
            graft_dodge_mod[idx] = get_json_int(item, "dodge_mod", ov ? graft_dodge_mod[idx] : 0);
            graft_spd_mod[idx] = get_json_int(item, "spd_mod", ov ? graft_spd_mod[idx] : 0);
            graft_stress_pen[idx] = get_json_int(item, "stress_penalty", ov ? graft_stress_pen[idx] : 0);
            if (!ov) loaded_graft_count++;
        }
        cJSON_Delete(json);
    }
}

void load_anomaly_data(void) {
    printf(">> Preparing: Tracking Border Anomalies...\n");
    MAX_ANOMALIES = 0;
    loaded_anomaly_count = 0;
    char files[MAX_MOD_FILES][256];
    int fcount = collect_mod_files("data/anomalies.json", "anomalies.json", files, MAX_MOD_FILES);

    for (int f = 0; f < fcount; f++) {
        char* buffer = read_file_to_buffer(files[f]);
        if (!buffer) {
            MOD_ERROR_CONTINUE(files[f], "File Load Error", "Could not read file.", NULL);
        }
        cJSON* json = cJSON_Parse(buffer);
        free(buffer);
        if (!json) {
            MOD_ERROR_CONTINUE(files[f], "Syntax Error", "JSON syntax is invalid.", NULL);
        }
        cJSON* anomalies = get_json_array(json, "anomalies");
        if (!anomalies) {
            MOD_ERROR_CONTINUE(files[f], "Array Error", "Missing 'anomalies' array.", json);
        }

        int max_id = get_max_json_id(anomalies, "id");
        if (max_id >= MAX_ANOMALIES) {
            int new_max = max_id + 1;
            EXPAND_STR_ARRAY(anom_name, MAX_ANOMALIES, new_max, 50);
            EXPAND_STR_ARRAY(anom_desc, MAX_ANOMALIES, new_max, 128);
            EXPAND_INT_ARRAY(anom_plasma_mult, MAX_ANOMALIES, new_max);
            EXPAND_INT_ARRAY(anom_dodge_mod, MAX_ANOMALIES, new_max);
            EXPAND_INT_ARRAY(anom_heal_mult, MAX_ANOMALIES, new_max);
            MAX_ANOMALIES = new_max;
        }
        if (MAX_ANOMALIES > 0 && anom_plasma_mult[0] == 0) {
            anom_plasma_mult[0] = 100;
            anom_heal_mult[0] = 100;
        }
        cJSON* item;
        cJSON_ArrayForEach(item, anomalies) {
            int idx = get_json_int(item, "id", -1);
            if (idx < 0 || idx >= MAX_ANOMALIES) continue;
            bool ov = (anom_name[idx][0] != '\0');
            get_json_string(item, "name", anom_name[idx], 50, ov ? anom_name[idx] : "Unknown Anomaly");
            get_json_string(item, "desc", anom_desc[idx], 128, ov ? anom_desc[idx] : "");
            anom_plasma_mult[idx] = get_json_int(item, "plasma_mult", ov ? anom_plasma_mult[idx] : 100);
            anom_dodge_mod[idx] = get_json_int(item, "dodge_mod", ov ? anom_dodge_mod[idx] : 0);
            anom_heal_mult[idx] = get_json_int(item, "heal_mult", ov ? anom_heal_mult[idx] : 100);
            if (!ov) loaded_anomaly_count++;
        }
        cJSON_Delete(json);
    }
}

void load_location_data(void) {
    printf(">> Preparing: Drawing Sector Cartography...\n");
    loaded_location_count = 0;
    MAX_LOCATIONS = 0;

    for (int f = 0; f < path_locations_count; f++) {
        char* buffer = read_file_to_buffer(path_locations[f]);
        if (!buffer) {
            MOD_ERROR_CONTINUE(path_locations[f], "File Load Error", "Could not read file.", NULL);
        }

        cJSON* json = cJSON_Parse(buffer);
        free(buffer);
        if (!json) {
            MOD_ERROR_CONTINUE(path_locations[f], "Syntax Error", "JSON syntax is invalid.", NULL);
        }

        cJSON* locations = get_json_array(json, "locations");
        if (!locations) {
            MOD_ERROR_CONTINUE(path_locations[f], "Array Error", "Missing 'locations' array.", json);
        }
        int file_max_id = get_max_json_id(locations, "id");

        if (file_max_id >= MAX_LOCATIONS) {
            int new_max = file_max_id + 1;

            EXPAND_STR_ARRAY(loc_name, MAX_LOCATIONS, new_max, 50);
            EXPAND_STR_ARRAY(loc_desc, MAX_LOCATIONS, new_max, 128);

            EXPAND_2D_INT_ARRAY(loc_cat_pool, MAX_LOCATIONS, new_max, 10);

            EXPAND_INT_ARRAY(loc_cat_count, MAX_LOCATIONS, new_max);
            EXPAND_INT_ARRAY(loc_hazard_type, MAX_LOCATIONS, new_max);
            EXPAND_INT_ARRAY(loc_base_payout, MAX_LOCATIONS, new_max);
            EXPAND_INT_ARRAY(loc_escalation_rate, MAX_LOCATIONS, new_max);
            EXPAND_INT_ARRAY(loc_escalation_type, MAX_LOCATIONS, new_max);
            EXPAND_INT_ARRAY(loc_owner_faction_id, MAX_LOCATIONS, new_max);
            EXPAND_INT_ARRAY(loc_threat, MAX_LOCATIONS, new_max);
            EXPAND_INT_ARRAY(loc_influence, MAX_LOCATIONS, new_max);
            EXPAND_INT_ARRAY(loc_w_combat, MAX_LOCATIONS, new_max);
            EXPAND_INT_ARRAY(loc_w_hazard, MAX_LOCATIONS, new_max);
            EXPAND_INT_ARRAY(loc_w_curio, MAX_LOCATIONS, new_max);
            EXPAND_INT_ARRAY(loc_w_empty, MAX_LOCATIONS, new_max);
            EXPAND_INT_ARRAY(loc_has_bivouac, MAX_LOCATIONS, new_max);
            EXPAND_INT_ARRAY(loc_has_boss, MAX_LOCATIONS, new_max);
            MAX_LOCATIONS = new_max;
        }

        cJSON* item;
        cJSON_ArrayForEach(item, locations) {
            int idx = get_json_int(item, "id", -1);
            if (idx <= 0 || idx >= MAX_LOCATIONS) continue;
            bool is_override = (loc_name[idx][0] != '\0');

            get_json_string(item, "name", loc_name[idx], 50, is_override ? loc_name[idx] : "Unknown Sector");
            get_json_string(item, "description", loc_desc[idx], 128, is_override ? loc_desc[idx] : "");

            cJSON* pool = get_json_array(item, "category_pool");
            if (pool) {
                int count = 0;
                cJSON* cat;
                cJSON_ArrayForEach(cat, pool) {
                    if (count < 10 && cJSON_IsNumber(cat)) loc_cat_pool[idx][count++] = cat->valueint;
                }
                loc_cat_count[idx] = count;
            }

            cJSON* st = cJSON_GetObjectItemCaseSensitive(item, "starting_threat");
            if (st && cJSON_IsNumber(st))
                loc_threat[idx] = st->valueint;
            else if (!is_override)
                loc_threat[idx] = 0;

            loc_hazard_type[idx] = get_json_int(item, "hazard_type", is_override ? loc_hazard_type[idx] : 1);
            loc_base_payout[idx] = get_json_int(item, "base_payout", is_override ? loc_base_payout[idx] : 100);
            loc_escalation_rate[idx] = get_json_int(item, "escalation_rate", is_override ? loc_escalation_rate[idx] : 0);
            loc_escalation_type[idx] = get_json_int(item, "escalation_type", is_override ? loc_escalation_type[idx] : 0);
            loc_owner_faction_id[idx] = get_json_int(item, "owner_faction_id", is_override ? loc_owner_faction_id[idx] : 0);

            cJSON* si = cJSON_GetObjectItemCaseSensitive(item, "starting_influence");
            if (si && cJSON_IsNumber(si)) {
                loc_influence[idx] = si->valueint;
            } else if (!is_override) {
                loc_influence[idx] = (loc_owner_faction_id[idx] == 0) ? 0 : (35 + ((idx * 17) % 45));
            }
            cJSON* rw = cJSON_GetObjectItemCaseSensitive(item, "room_weights");
            loc_w_combat[idx] = get_json_int(rw, "combat", is_override ? loc_w_combat[idx] : 50);
            loc_w_hazard[idx] = get_json_int(rw, "hazard", is_override ? loc_w_hazard[idx] : 30);
            loc_w_curio[idx] = get_json_int(rw, "curio", is_override ? loc_w_curio[idx] : 10);
            loc_w_empty[idx] = get_json_int(rw, "empty", is_override ? loc_w_empty[idx] : 10);
            loc_has_bivouac[idx] = get_json_int(item, "has_bivouac", is_override ? loc_has_bivouac[idx] : 1);
            loc_has_boss[idx] = get_json_int(item, "has_boss", is_override ? loc_has_boss[idx] : 1);
            if (!is_override) loaded_location_count++;
        }
        cJSON_Delete(json);
    }
}

void load_virtue_data(void) {
    printf(">> Preparing: Loading Divine Resolves...\n");
    MAX_VIRTUES = 0;
    loaded_virtue_count = 0;
    char files[MAX_MOD_FILES][256];
    int fcount = collect_mod_files("data/virtues.json", "virtues.json", files, MAX_MOD_FILES);

    for (int f = 0; f < fcount; f++) {
        char* buffer = read_file_to_buffer(files[f]);
        if (!buffer) {
            MOD_ERROR_CONTINUE(files[f], "File Load Error", "Could not read file.", NULL);
        }
        cJSON* json = cJSON_Parse(buffer);
        free(buffer);
        if (!json) {
            MOD_ERROR_CONTINUE(files[f], "Syntax Error", "JSON syntax is invalid.", NULL);
        }
        cJSON* virtues = get_json_array(json, "virtues");
        if (!virtues) {
            MOD_ERROR_CONTINUE(files[f], "Array Error", "Missing 'virtues' array.", json);
        }

        int max_id = get_max_json_id(virtues, "id");
        if (max_id >= MAX_VIRTUES) {
            int new_max = max_id + 1;
            EXPAND_STR_ARRAY(virtue_name, MAX_VIRTUES, new_max, 50);
            EXPAND_INT_ARRAY(virtue_dmg_mod, MAX_VIRTUES, new_max);
            EXPAND_INT_ARRAY(virtue_dodge_mod, MAX_VIRTUES, new_max);
            EXPAND_INT_ARRAY(virtue_spd_mod, MAX_VIRTUES, new_max);
            MAX_VIRTUES = new_max;
        }
        cJSON* item;
        cJSON_ArrayForEach(item, virtues) {
            int idx = get_json_int(item, "id", -1);
            if (idx < 0 || idx >= MAX_VIRTUES) continue;
            bool ov = (virtue_name[idx][0] != '\0');
            get_json_string(item, "name", virtue_name[idx], 50, ov ? virtue_name[idx] : "Unknown Virtue");
            virtue_dmg_mod[idx] = get_json_int(item, "dmg_mod_percent", ov ? virtue_dmg_mod[idx] : 0);
            virtue_dodge_mod[idx] = get_json_int(item, "dodge_mod", ov ? virtue_dodge_mod[idx] : 0);
            virtue_spd_mod[idx] = get_json_int(item, "spd_mod", ov ? virtue_spd_mod[idx] : 0);
            if (!ov) loaded_virtue_count++;
        }
        cJSON_Delete(json);
    }
}

void load_loot_data(void) {
    printf(">> Preparing: Loading loot tables...\n");
    MAX_LOOT_ITEMS = 0;
    loaded_loot_count = 0;
    char files[MAX_MOD_FILES][256];
    int fcount = collect_mod_files("data/loot.json", "loot.json", files, MAX_MOD_FILES);

    for (int f = 0; f < fcount; f++) {
        char* buffer = read_file_to_buffer(files[f]);
        if (!buffer) {
            MOD_ERROR_CONTINUE(files[f], "File Load Error", "Could not read file.", NULL);
        }
        cJSON* json = cJSON_Parse(buffer);
        free(buffer);
        if (!json) {
            MOD_ERROR_CONTINUE(files[f], "Syntax Error", "JSON syntax is invalid.", NULL);
        }
        cJSON* loot_table = get_json_array(json, "loot_table");
        if (!loot_table) {
            MOD_ERROR_CONTINUE(files[f], "Array Error", "Missing 'loot_table' array.", json);
        }

        int max_id = get_max_json_id(loot_table, "id");
        if (max_id >= MAX_LOOT_ITEMS) {
            int new_max = max_id + 1;
            EXPAND_STR_ARRAY(loot_name, MAX_LOOT_ITEMS, new_max, 50);
            EXPAND_INT_ARRAY(loot_drop_chance, MAX_LOOT_ITEMS, new_max);
            EXPAND_INT_ARRAY(loot_value, MAX_LOOT_ITEMS, new_max);
            MAX_LOOT_ITEMS = new_max;
        }
        cJSON* item;
        cJSON_ArrayForEach(item, loot_table) {
            int idx = get_json_int(item, "id", -1);
            if (idx < 0 || idx >= MAX_LOOT_ITEMS) continue;
            bool ov = (loot_name[idx][0] != '\0');
            get_json_string(item, "name", loot_name[idx], 50, ov ? loot_name[idx] : "Corrupted Scrap");
            loot_drop_chance[idx] = get_json_int(item, "drop_chance", ov ? loot_drop_chance[idx] : 10);
            loot_value[idx] = get_json_int(item, "value", ov ? loot_value[idx] : 5);
            if (!ov) loaded_loot_count++;
        }
        cJSON_Delete(json);
    }
    printf(">> Successfully loaded %d loot items into memory.\n", loaded_loot_count);
}

void load_bivouac_data(void) {
    printf(">> Preparing: Loading Camp Routines...\n");
    MAX_CAMP_SKILLS = 0;
    char files[MAX_MOD_FILES][256];
    int fcount = collect_mod_files("data/bivouac_skills.json", "bivouac_skills.json", files, MAX_MOD_FILES);

    for (int f = 0; f < fcount; f++) {
        char* buffer = read_file_to_buffer(files[f]);
        if (!buffer) {
            MOD_ERROR_CONTINUE(files[f], "File Load Error", "Could not read file.", NULL);
        }
        cJSON* json = cJSON_Parse(buffer);
        free(buffer);
        if (!json) {
            MOD_ERROR_CONTINUE(files[f], "Syntax Error", "JSON syntax is invalid.", NULL);
        }
        cJSON* skills = get_json_array(json, "camp_skills");
        if (!skills) {
            MOD_ERROR_CONTINUE(files[f], "Array Error", "Missing 'camp_skills' array.", json);
        }

        int max_id = get_max_json_id(skills, "class_id");
        if (max_id >= MAX_CAMP_SKILLS) {
            int new_max = max_id + 1;
            EXPAND_STR_ARRAY(camp_skill_name, MAX_CAMP_SKILLS, new_max, 50);
            EXPAND_STR_ARRAY(camp_skill_lua_hook, MAX_CAMP_SKILLS, new_max, 50);
            EXPAND_INT_ARRAY(camp_skill_cost, MAX_CAMP_SKILLS, new_max);
            EXPAND_INT_ARRAY(camp_skill_type, MAX_CAMP_SKILLS, new_max);
            EXPAND_INT_ARRAY(camp_skill_amount, MAX_CAMP_SKILLS, new_max);
            EXPAND_INT_ARRAY(camp_skill_target, MAX_CAMP_SKILLS, new_max);
            MAX_CAMP_SKILLS = new_max;
        }
        cJSON* item;
        cJSON_ArrayForEach(item, skills) {
            int idx = get_json_int(item, "class_id", -1);
            if (idx < 0 || idx >= MAX_CAMP_SKILLS) continue;
            bool ov = (camp_skill_name[idx][0] != '\0');
            get_json_string(item, "name", camp_skill_name[idx], 50, ov ? camp_skill_name[idx] : "Rest");
            get_json_string(item, "lua_hook", camp_skill_lua_hook[idx], 50, ov ? camp_skill_lua_hook[idx] : "");
            camp_skill_cost[idx] = get_json_int(item, "cost", ov ? camp_skill_cost[idx] : 0);
            camp_skill_type[idx] = get_json_int(item, "type", ov ? camp_skill_type[idx] : 0);
            camp_skill_amount[idx] = get_json_int(item, "amount", ov ? camp_skill_amount[idx] : 0);
            camp_skill_target[idx] = get_json_int(item, "target", ov ? camp_skill_target[idx] : 0);
        }
        cJSON_Delete(json);
    }
}

void load_facility_data(void) {
    printf(">> Preparing: Processing Operating Leases...\n");
    loaded_facility_count = 0;
    MAX_FACILITIES = 0;

    for (int f = 0; f < path_facilities_count; f++) {
        char* buffer = read_file_to_buffer(path_facilities[f]);
        if (!buffer) {
            MOD_ERROR_CONTINUE(path_facilities[f], "File Load Error", "Could not read file.", NULL);
        }
        cJSON* json = cJSON_Parse(buffer);
        free(buffer);
        if (!json) {
            MOD_ERROR_CONTINUE(path_facilities[f], "Syntax Error", "JSON syntax is invalid.", NULL);
        }
        cJSON* facilities = get_json_array(json, "facilities");
        if (!facilities) {
            MOD_ERROR_CONTINUE(path_facilities[f], "Array Error", "Missing 'facilities' array.", json);
        }

        int file_max_id = get_max_json_id(facilities, "id");
        if (file_max_id >= MAX_FACILITIES) {
            int new_max = file_max_id + 1;
            EXPAND_STR_ARRAY(fac_name, MAX_FACILITIES, new_max, 50);
            EXPAND_STR_ARRAY(fac_sponsor, MAX_FACILITIES, new_max, 50);
            EXPAND_INT_ARRAY(fac_sponsor_id, MAX_FACILITIES, new_max);
            EXPAND_STR_ARRAY(fac_desc, MAX_FACILITIES, new_max, 128);
            EXPAND_INT_ARRAY(fac_effect_type, MAX_FACILITIES, new_max);
            EXPAND_INT_ARRAY(fac_max_levels, MAX_FACILITIES, new_max);
            EXPAND_INT_ARRAY(fac_power_draw, MAX_FACILITIES, new_max);
            EXPAND_2D_INT_ARRAY(fac_cost_cr, MAX_FACILITIES, new_max, MAX_FACILITY_LEVELS);
            EXPAND_2D_INT_ARRAY(fac_cost_iron, MAX_FACILITIES, new_max, MAX_FACILITY_LEVELS);
            EXPAND_2D_INT_ARRAY(fac_upkeep_fuel, MAX_FACILITIES, new_max, MAX_FACILITY_LEVELS);
            EXPAND_2D_INT_ARRAY(fac_effect_val, MAX_FACILITIES, new_max, MAX_FACILITY_LEVELS);
            EXPAND_INT_ARRAY(fac_target_item, MAX_FACILITIES, new_max);
            EXPAND_INT_ARRAY(fac_build_res_id, MAX_FACILITIES, new_max);
            EXPAND_STR_ARRAY(fac_lua_hook, MAX_FACILITIES, new_max, 50);
            MAX_FACILITIES = new_max;
        }

        cJSON* item;
        cJSON_ArrayForEach(item, facilities) {
            int idx = get_json_int(item, "id", -1);
            if (idx <= 0 || idx >= MAX_FACILITIES) continue;
            bool is_override = (strlen(fac_name[idx]) > 0);

            get_json_string(item, "name", fac_name[idx], 50, is_override ? fac_name[idx] : "Unknown Facility");
            get_json_string(item, "description", fac_desc[idx], 128, is_override ? fac_desc[idx] : "");
            get_json_string(item, "faction_sponsor", fac_sponsor[idx], 50, is_override ? fac_sponsor[idx] : "Independent");
            fac_effect_type[idx] = get_json_int(item, "effect_type", is_override ? fac_effect_type[idx] : 0);
            fac_sponsor_id[idx] = get_json_int(item, "faction_sponsor_id", is_override ? fac_sponsor_id[idx] : 0);
            fac_power_draw[idx] = get_json_int(item, "power_draw_mw", is_override ? fac_power_draw[idx] : 0);
            fac_target_item[idx] = get_json_int(item, "target_item_id", is_override ? fac_target_item[idx] : 0);
            fac_build_res_id[idx] = get_json_int(item, "build_resource_id", is_override ? fac_build_res_id[idx] : -1);
            get_json_string(item, "lua_hook", fac_lua_hook[idx], 50, is_override ? fac_lua_hook[idx] : "");

            int max_lvls = get_json_int(item, "max_levels", is_override ? fac_max_levels[idx] : 1);
            if (max_lvls > MAX_FACILITY_LEVELS) max_lvls = MAX_FACILITY_LEVELS;
            fac_max_levels[idx] = max_lvls;

            cJSON* arr_cr = get_json_array(item, "build_cost_cr");
            cJSON* arr_iron = get_json_array(item, "build_cost_iron");
            cJSON* arr_fuel = get_json_array(item, "upkeep_fuel");
            cJSON* arr_val = get_json_array(item, "effect_values");
            for (int i = 0; i < max_lvls; i++) {
                if (arr_cr) {
                    cJSON* v = cJSON_GetArrayItem(arr_cr, i);
                    if (v && cJSON_IsNumber(v)) fac_cost_cr[idx][i] = v->valueint;
                }
                if (arr_iron) {
                    cJSON* v = cJSON_GetArrayItem(arr_iron, i);
                    if (v && cJSON_IsNumber(v)) fac_cost_iron[idx][i] = v->valueint;
                }
                if (arr_fuel) {
                    cJSON* v = cJSON_GetArrayItem(arr_fuel, i);
                    if (v && cJSON_IsNumber(v)) fac_upkeep_fuel[idx][i] = v->valueint;
                }
                if (arr_val) {
                    cJSON* v = cJSON_GetArrayItem(arr_val, i);
                    if (v && cJSON_IsNumber(v)) fac_effect_val[idx][i] = v->valueint;
                }
            }
            if (!is_override) loaded_facility_count++;
        }
        cJSON_Delete(json);
    }
}

void load_class_data(void) {
    printf(">> Preparing: Stitching Mercenary Manifests...\n");
    loaded_class_count = 0;
    MAX_CLASSES = 0;

    for (int f = 0; f < path_classes_count; f++) {
        char* buffer = read_file_to_buffer(path_classes[f]);
        if (!buffer) {
            MOD_ERROR_CONTINUE(path_classes[f], "File Load Error", "Could not read file.", NULL);
        }
        cJSON* json = cJSON_Parse(buffer);
        free(buffer);
        if (!json) {
            MOD_ERROR_CONTINUE(path_classes[f], "Syntax Error", "JSON syntax is invalid.", NULL);
        }
        cJSON* classes = get_json_array(json, "classes");
        if (!classes) {
            MOD_ERROR_CONTINUE(path_classes[f], "Array Error", "Missing 'classes' array.", json);
        }

        int file_max_id = get_max_json_id(classes, "id");

        if (file_max_id >= MAX_CLASSES) {
            int new_max = file_max_id + 1;

            EXPAND_STR_ARRAY(blueprint_names, MAX_CLASSES, new_max, 50);
            EXPAND_2D_INT_ARRAY(blueprint_skills, MAX_CLASSES, new_max, MAX_UNIT_SKILLS);
            EXPAND_INT_ARRAY(blueprint_hp, MAX_CLASSES, new_max);
            EXPAND_INT_ARRAY(blueprint_stress, MAX_CLASSES, new_max);
            EXPAND_INT_ARRAY(blueprint_spd, MAX_CLASSES, new_max);
            EXPAND_INT_ARRAY(blueprint_acc, MAX_CLASSES, new_max);
            EXPAND_INT_ARRAY(blueprint_dodge, MAX_CLASSES, new_max);
            EXPAND_INT_ARRAY(blueprint_crit, MAX_CLASSES, new_max);
            EXPAND_INT_ARRAY(blueprint_min_dmg, MAX_CLASSES, new_max);
            EXPAND_INT_ARRAY(blueprint_max_dmg, MAX_CLASSES, new_max);
            EXPAND_INT_ARRAY(blueprint_res_breach, MAX_CLASSES, new_max);
            EXPAND_INT_ARRAY(blueprint_res_plasma, MAX_CLASSES, new_max);
            EXPAND_INT_ARRAY(blueprint_res_stun, MAX_CLASSES, new_max);
            EXPAND_INT_ARRAY(blueprint_res_move, MAX_CLASSES, new_max);
            EXPAND_INT_ARRAY(blueprint_db_resist, MAX_CLASSES, new_max);
            EXPAND_INT_ARRAY(blueprint_size_slots, MAX_CLASSES, new_max);
            EXPAND_INT_ARRAY(blueprint_res_bleed, MAX_CLASSES, new_max);
            EXPAND_INT_ARRAY(blueprint_res_blight, MAX_CLASSES, new_max);
            EXPAND_INT_ARRAY(blueprint_res_debuff, MAX_CLASSES, new_max);

            MAX_CLASSES = new_max;
        }

        cJSON* item;
        cJSON_ArrayForEach(item, classes) {
            int idx = get_json_int(item, "id", -1);
            if (idx <= 0 || idx >= MAX_CLASSES) continue;

            bool is_override = (strlen(blueprint_names[idx]) > 0);

            char def_name[50];
            strcpy(def_name, is_override ? blueprint_names[idx] : "Unknown Class");
            get_json_string(item, "name", blueprint_names[idx], 50, def_name);

            // Only overwrite skills if the mod explicitly provides a "skills" array
            cJSON* skills_arr = get_json_array(item, "skills");
            if (skills_arr) {
                for (int i = 0; i < MAX_UNIT_SKILLS; i++) {
                    blueprint_skills[idx][i] = 0;
                    cJSON* skill_node = cJSON_GetArrayItem(skills_arr, i);
                    if (skill_node && cJSON_IsNumber(skill_node)) blueprint_skills[idx][i] = skill_node->valueint;
                }
            }

            blueprint_hp[idx] = get_json_int(item, "base_health", is_override ? blueprint_hp[idx] : 20);
            blueprint_stress[idx] = get_json_int(item, "base_stress_resist", is_override ? blueprint_stress[idx] : 10);
            blueprint_spd[idx] = get_json_int(item, "spd", is_override ? blueprint_spd[idx] : 5);
            blueprint_acc[idx] = get_json_int(item, "acc", is_override ? blueprint_acc[idx] : 80);
            blueprint_dodge[idx] = get_json_int(item, "dodge", is_override ? blueprint_dodge[idx] : 0);
            blueprint_crit[idx] = get_json_int(item, "crit", is_override ? blueprint_crit[idx] : 5);
            blueprint_min_dmg[idx] = get_json_int(item, "min_dmg", is_override ? blueprint_min_dmg[idx] : 1);
            blueprint_max_dmg[idx] = get_json_int(item, "max_dmg", is_override ? blueprint_max_dmg[idx] : 2);
            blueprint_res_breach[idx] = get_json_int(item, "res_breach", is_override ? blueprint_res_breach[idx] : 10);
            blueprint_res_plasma[idx] = get_json_int(item, "res_plasma", is_override ? blueprint_res_plasma[idx] : 10);
            blueprint_res_stun[idx] = get_json_int(item, "res_stun", is_override ? blueprint_res_stun[idx] : 10);
            blueprint_res_move[idx] = get_json_int(item, "res_move", is_override ? blueprint_res_move[idx] : 10);
            blueprint_db_resist[idx] = get_json_int(item, "db_resist", is_override ? blueprint_db_resist[idx] : 0);
            blueprint_size_slots[idx] = get_json_int(item, "size_slots", is_override ? blueprint_size_slots[idx] : 1);
            blueprint_res_bleed[idx] = get_json_int(item, "res_bleed", is_override ? blueprint_res_bleed[idx] : 10);
            blueprint_res_blight[idx] = get_json_int(item, "res_blight", is_override ? blueprint_res_blight[idx] : 10);
            blueprint_res_debuff[idx] = get_json_int(item, "res_debuff", is_override ? blueprint_res_debuff[idx] : 10);

            if (!is_override) loaded_class_count++;
        }
        cJSON_Delete(json);
    }
}

void load_dynasty_data(void) {
    printf(">> Preparing: Formalizing Dynastic Treaties...\n");
    MAX_DYNASTIES = 0;
    char files[MAX_MOD_FILES][256];
    int fcount = collect_mod_files("data/dynasties.json", "dynasties.json", files, MAX_MOD_FILES);

    for (int f = 0; f < fcount; f++) {
        char* buffer = read_file_to_buffer(files[f]);
        if (!buffer) {
            MOD_ERROR_CONTINUE(files[f], "File Load Error", "Could not read file.", NULL);
        }
        cJSON* json = cJSON_Parse(buffer);
        free(buffer);
        if (!json) {
            MOD_ERROR_CONTINUE(files[f], "Syntax Error", "JSON syntax is invalid.", NULL);
        }
        cJSON* dyns = get_json_array(json, "dynasties");
        if (!dyns) {
            MOD_ERROR_CONTINUE(files[f], "Array Error", "Missing 'dynasties' array.", json);
        }

        int max_id = get_max_json_id(dyns, "id");
        if (max_id >= MAX_DYNASTIES) {
            int new_max = max_id + 1;
            EXPAND_STR_ARRAY(dyn_name, MAX_DYNASTIES, new_max, 50);
            EXPAND_INT_ARRAY(dyn_relation, MAX_DYNASTIES, new_max);
            EXPAND_INT_ARRAY(dyn_merged_with, MAX_DYNASTIES, new_max);
            MAX_DYNASTIES = new_max;
        }
        cJSON* item;
        cJSON_ArrayForEach(item, dyns) {
            int idx = get_json_int(item, "id", -1);
            if (idx < 0 || idx >= MAX_DYNASTIES) continue;
            bool ov = (dyn_name[idx][0] != '\0');
            get_json_string(item, "name", dyn_name[idx], 50, ov ? dyn_name[idx] : "Unknown House");
            dyn_relation[idx] = get_json_int(item, "starting_relation", ov ? dyn_relation[idx] : 0);
            dyn_merged_with[idx] = get_json_int(item, "merged_with", ov ? dyn_merged_with[idx] : 0);
        }
        cJSON_Delete(json);
    }
}

void load_equity_data(void) {
    printf(">> Preparing: Tallying Corporate Ledgers...\n");
    loaded_equity_count = 0;
    MAX_EQUITIES = 0;

    for (int f = 0; f < path_equities_count; f++) {
        char* buffer = read_file_to_buffer(path_equities[f]);
        if (!buffer) {
            MOD_ERROR_CONTINUE(path_equities[f], "File Load Error", "Could not read file.", NULL);
        }

        cJSON* json = cJSON_Parse(buffer);
        free(buffer);
        if (!json) {
            MOD_ERROR_CONTINUE(path_equities[f], "Syntax Error", "JSON syntax is invalid.", NULL);
        }

        cJSON* equities = get_json_array(json, "equities");
        if (!equities) {
            MOD_ERROR_CONTINUE(path_equities[f], "Array Error", "Missing 'equities' array.", json);
        }

        int file_max_id = get_max_json_id(equities, "id");
        if (file_max_id >= MAX_EQUITIES) {
            int new_max = file_max_id + 1;

            EXPAND_STR_ARRAY(eq_name, MAX_EQUITIES, new_max, 50);
            EXPAND_STR_ARRAY(eq_ticker, MAX_EQUITIES, new_max, 5);
            EXPAND_STR_ARRAY(eq_desc, MAX_EQUITIES, new_max, 128);
            EXPAND_STR_ARRAY(eq_facility_name, MAX_EQUITIES, new_max, 50);

            EXPAND_INT_ARRAY(eq_price, MAX_EQUITIES, new_max);
            EXPAND_INT_ARRAY(eq_yield, MAX_EQUITIES, new_max);
            EXPAND_INT_ARRAY(eq_div_per_share, MAX_EQUITIES, new_max);
            EXPAND_STR_ARRAY(eq_patent_name, MAX_EQUITIES, new_max, 64);
            EXPAND_INT_ARRAY(eq_patent_type, MAX_EQUITIES, new_max);
            EXPAND_INT_ARRAY(eq_patent_shares, MAX_EQUITIES, new_max);
            EXPAND_INT_ARRAY(eq_patent_val, MAX_EQUITIES, new_max);

            EXPAND_INT_ARRAY(eq_shares_owned, MAX_EQUITIES, new_max);
            EXPAND_INT_ARRAY(eq_shares_shorted, MAX_EQUITIES, new_max);
            EXPAND_INT_ARRAY(eq_upgrade_count, MAX_EQUITIES, new_max);
            EXPAND_INT_ARRAY(eq_sponsor_id, MAX_EQUITIES, new_max);
            EXPAND_INT_ARRAY(eq_monopoly_source, MAX_EQUITIES, new_max);
            EXPAND_INT_ARRAY(eq_monopoly_target, MAX_EQUITIES, new_max);
            EXPAND_INT_ARRAY(eq_earnings, MAX_EQUITIES, new_max);
            EXPAND_INT_ARRAY(eq_growth, MAX_EQUITIES, new_max);
            void* tmp_h = realloc(eq_history, new_max * sizeof(Candle[MAX_CANDLES]));
            if (tmp_h) {
                eq_history = tmp_h;
                memset(eq_history + MAX_EQUITIES, 0, (new_max - MAX_EQUITIES) * sizeof(Candle[MAX_CANDLES]));
            }
            EXPAND_INT_ARRAY(eq_hist_count, MAX_EQUITIES, new_max);

            EXPAND_3D_STR_ARRAY(eq_upg_name, MAX_EQUITIES, new_max, MAX_UPGRADES, 50);
            EXPAND_2D_INT_ARRAY(eq_upg_effect_type, MAX_EQUITIES, new_max, MAX_UPGRADES);
            EXPAND_2D_INT_ARRAY(eq_upg_amount, MAX_EQUITIES, new_max, MAX_UPGRADES);
            EXPAND_2D_INT_ARRAY(eq_upg_shares_req, MAX_EQUITIES, new_max, MAX_UPGRADES);
            EXPAND_2D_INT_ARRAY(eq_upg_cost_cr, MAX_EQUITIES, new_max, MAX_UPGRADES);
            EXPAND_2D_INT_ARRAY(eq_upg_cost_iron, MAX_EQUITIES, new_max, MAX_UPGRADES);
            MAX_EQUITIES = new_max;
        }
        cJSON* item;
        cJSON_ArrayForEach(item, equities) {
            int idx = get_json_int(item, "id", -1);
            if (idx <= 0 || idx >= MAX_EQUITIES) continue;

            bool is_override = (strlen(eq_name[idx]) > 0);

            char def_name[50], def_tick[5], def_desc[128], def_fac[50];
            strcpy(def_name, is_override ? eq_name[idx] : "Unknown Corp");
            strcpy(def_tick, is_override ? eq_ticker[idx] : "UNK");
            strcpy(def_desc, is_override ? eq_desc[idx] : "");
            strcpy(def_fac, is_override ? eq_facility_name[idx] : "");

            get_json_string(item, "name", eq_name[idx], 50, def_name);
            get_json_string(item, "ticker", eq_ticker[idx], 5, def_tick);
            get_json_string(item, "description", eq_desc[idx], 128, def_desc);
            get_json_string(item, "facility_name", eq_facility_name[idx], 50, def_fac);

            eq_price[idx] = get_json_int(item, "base_price", is_override ? eq_price[idx] : 100);
            if (!is_override && eq_hist_count[idx] == 0) {
                seed_candle_history(eq_history[idx], &eq_hist_count[idx], eq_price[idx], 8);
            }
            eq_yield[idx] = get_json_int(item, "dividend_yield_percent", is_override ? eq_yield[idx] : 0);
            int base_div = (eq_price[idx] * eq_yield[idx]) / 100;
            if (base_div < 1 && eq_yield[idx] > 0) base_div = 1;
            eq_div_per_share[idx] = base_div;
            eq_sponsor_id[idx] = get_json_int(item, "sponsor_id", is_override ? eq_sponsor_id[idx] : 0);
            eq_monopoly_source[idx] = get_json_int(item, "monopoly_source", is_override ? eq_monopoly_source[idx] : 0);
            eq_monopoly_target[idx] = get_json_int(item, "monopoly_target", is_override ? eq_monopoly_target[idx] : 0);
            eq_earnings[idx] = get_json_int(item, "projected_earnings", is_override ? eq_earnings[idx] : 10);
            eq_growth[idx] = get_json_int(item, "projected_growth", is_override ? eq_growth[idx] : 2);

            get_json_string(item, "patent_name", eq_patent_name[idx], 64, is_override ? eq_patent_name[idx] : "");
            eq_patent_type[idx] = get_json_int(item, "patent_type", is_override ? eq_patent_type[idx] : 0);
            eq_patent_shares[idx] = get_json_int(item, "patent_shares", is_override ? eq_patent_shares[idx] : 15);
            eq_patent_val[idx] = get_json_int(item, "patent_val", is_override ? eq_patent_val[idx] : 0);

            cJSON* catalog = get_json_array(item, "catalog");
            if (catalog) {
                int u_idx = 0;
                cJSON* upg;
                cJSON_ArrayForEach(upg, catalog) {
                    if (u_idx >= MAX_UPGRADES) break;
                    get_json_string(upg, "name", eq_upg_name[idx][u_idx], 50, "Unknown Upg");
                    eq_upg_effect_type[idx][u_idx] = get_json_int(upg, "effect_type", 0);
                    eq_upg_amount[idx][u_idx] = get_json_int(upg, "amount", 0);
                    eq_upg_shares_req[idx][u_idx] = get_json_int(upg, "shares_required", 0);
                    eq_upg_cost_cr[idx][u_idx] = get_json_int(upg, "cost_cr", 0);
                    eq_upg_cost_iron[idx][u_idx] = get_json_int(upg, "cost_iron", 0);
                    u_idx++;
                }
                eq_upgrade_count[idx] = u_idx;
            }

            if (!is_override) loaded_equity_count++;
        }
        cJSON_Delete(json);
    }
}

void load_enemy_data(void) {
    printf(">> Preparing: Scouting Enemy Warbands...\n");
    loaded_enemy_count = 0;
    MAX_ENEMIES = 0;

    for (int f = 0; f < path_enemies_count; f++) {
        char* buffer = read_file_to_buffer(path_enemies[f]);
        if (!buffer) {
            MOD_ERROR_CONTINUE(path_enemies[f], "File Load Error", "Could not read file.", NULL);
        }

        cJSON* json = cJSON_Parse(buffer);
        free(buffer);
        if (!json) {
            MOD_ERROR_CONTINUE(path_enemies[f], "Syntax Error", "JSON syntax is invalid.", NULL);
        }

        cJSON* enemies = get_json_array(json, "enemies");
        if (!enemies) {
            MOD_ERROR_CONTINUE(path_enemies[f], "Array Error", "Missing 'enemies' array.", json);
        }

        int file_max_id = get_max_json_id(enemies, "id");

        if (file_max_id >= MAX_ENEMIES) {
            int new_max = file_max_id + 1;

            EXPAND_STR_ARRAY(e_bp_name, MAX_ENEMIES, new_max, 50);
            EXPAND_STR_ARRAY(e_bp_boss_track, MAX_ENEMIES, new_max, 128);
            EXPAND_INT_ARRAY(e_bp_hp, MAX_ENEMIES, new_max);
            EXPAND_INT_ARRAY(e_bp_spd, MAX_ENEMIES, new_max);
            EXPAND_INT_ARRAY(e_bp_acc, MAX_ENEMIES, new_max);
            EXPAND_INT_ARRAY(e_bp_dodge, MAX_ENEMIES, new_max);
            EXPAND_INT_ARRAY(e_bp_crit, MAX_ENEMIES, new_max);
            EXPAND_INT_ARRAY(e_bp_min_dmg, MAX_ENEMIES, new_max);
            EXPAND_INT_ARRAY(e_bp_max_dmg, MAX_ENEMIES, new_max);
            EXPAND_INT_ARRAY(e_bp_res_breach, MAX_ENEMIES, new_max);
            EXPAND_INT_ARRAY(e_bp_res_plasma, MAX_ENEMIES, new_max);
            EXPAND_INT_ARRAY(e_bp_res_stun, MAX_ENEMIES, new_max);
            EXPAND_INT_ARRAY(e_bp_res_move, MAX_ENEMIES, new_max);
            EXPAND_INT_ARRAY(e_bp_category, MAX_ENEMIES, new_max);
            EXPAND_INT_ARRAY(e_bp_target_priority, MAX_ENEMIES, new_max);
            EXPAND_INT_ARRAY(e_bp_actions, MAX_ENEMIES, new_max);
            EXPAND_INT_ARRAY(e_bp_size_slots, MAX_ENEMIES, new_max);
            EXPAND_INT_ARRAY(e_bp_res_bleed, MAX_ENEMIES, new_max);
            EXPAND_INT_ARRAY(e_bp_res_blight, MAX_ENEMIES, new_max);
            EXPAND_INT_ARRAY(e_bp_res_debuff, MAX_ENEMIES, new_max);
            EXPAND_INT_ARRAY(e_bp_tier, MAX_ENEMIES, new_max);
            EXPAND_INT_ARRAY(e_bp_threat_cost, MAX_ENEMIES, new_max);
            EXPAND_2D_INT_ARRAY(e_bp_skills, MAX_ENEMIES, new_max, MAX_UNIT_SKILLS);
            MAX_ENEMIES = new_max;
        }

        if (f == 0 && MAX_ENEMIES > 0) {
            snprintf(e_bp_name[0], 50, "Smoldering Wreckage");
            e_bp_hp[0] = 15;
            e_bp_dodge[0] = -50;
        }

        cJSON* item;
        cJSON_ArrayForEach(item, enemies) {
            int idx = get_json_int(item, "id", -1);
            if (idx <= 0 || idx >= MAX_ENEMIES) continue;

            bool is_override = (strlen(e_bp_name[idx]) > 0);

            char def_name[50];
            strcpy(def_name, is_override ? e_bp_name[idx] : "Unknown Entity");
            get_json_string(item, "name", e_bp_name[idx], 50, def_name);
            get_json_string(item, "boss_track", e_bp_boss_track[idx], 128, is_override ? e_bp_boss_track[idx] : "");

            e_bp_category[idx] = get_json_int(item, "category", is_override ? e_bp_category[idx] : 0);

            cJSON* c_stats = cJSON_GetObjectItemCaseSensitive(item, "combat_stats");
            cJSON* parent = c_stats ? c_stats : item;

            e_bp_hp[idx] = get_json_int(parent, "hp", is_override ? e_bp_hp[idx] : 20);
            e_bp_spd[idx] = get_json_int(parent, "spd", is_override ? e_bp_spd[idx] : 5);
            e_bp_acc[idx] = get_json_int(parent, "acc", is_override ? e_bp_acc[idx] : 80);
            e_bp_dodge[idx] = get_json_int(parent, "dodge", is_override ? e_bp_dodge[idx] : 0);
            e_bp_crit[idx] = get_json_int(parent, "crit", is_override ? e_bp_crit[idx] : 5);
            e_bp_min_dmg[idx] = get_json_int(parent, "min_dmg", is_override ? e_bp_min_dmg[idx] : 3);
            e_bp_max_dmg[idx] = get_json_int(parent, "max_dmg", is_override ? e_bp_max_dmg[idx] : 6);
            e_bp_actions[idx] = get_json_int(parent, "actions_per_turn", is_override ? e_bp_actions[idx] : 1);

            cJSON* mech_node = cJSON_GetObjectItemCaseSensitive(item, "mechanics");
            cJSON* m_parent = mech_node ? mech_node : item;

            e_bp_size_slots[idx] = get_json_int(m_parent, "size_slots", is_override ? e_bp_size_slots[idx] : 1);

            cJSON* t_node = cJSON_GetObjectItemCaseSensitive(m_parent, "tier");
            if (!t_node) t_node = cJSON_GetObjectItemCaseSensitive(item, "tier");
            if (t_node && cJSON_IsNumber(t_node)) {
                e_bp_tier[idx] = t_node->valueint;
            } else if (!is_override) {
                e_bp_tier[idx] = (e_bp_hp[idx] <= 35 && e_bp_size_slots[idx] == 1) ? 1 : (e_bp_hp[idx] <= 80 ? 2 : 3);
            }

            cJSON* tc_node = cJSON_GetObjectItemCaseSensitive(m_parent, "threat_cost");
            if (!tc_node) tc_node = cJSON_GetObjectItemCaseSensitive(item, "threat_cost");
            if (tc_node && cJSON_IsNumber(tc_node)) {
                e_bp_threat_cost[idx] = tc_node->valueint;
            } else if (!is_override) {
                e_bp_threat_cost[idx] = (e_bp_size_slots[idx] > 1) ? 4 : (e_bp_hp[idx] <= 35 ? 1 : (e_bp_hp[idx] <= 80 ? 2 : 4));
            }

            cJSON* res_node = cJSON_GetObjectItemCaseSensitive(item, "resistances");
            cJSON* r_parent = res_node ? res_node : item;

            e_bp_res_breach[idx] = get_json_int(r_parent, "breach", is_override ? e_bp_res_breach[idx] : 10);
            e_bp_res_plasma[idx] = get_json_int(r_parent, "plasma", is_override ? e_bp_res_plasma[idx] : 10);
            e_bp_res_stun[idx] = get_json_int(r_parent, "stun", is_override ? e_bp_res_stun[idx] : 10);
            e_bp_res_move[idx] = get_json_int(r_parent, "move", is_override ? e_bp_res_move[idx] : 10);
            e_bp_res_bleed[idx] = get_json_int(r_parent, "bleed", is_override ? e_bp_res_bleed[idx] : 10);
            e_bp_res_blight[idx] = get_json_int(r_parent, "blight", is_override ? e_bp_res_blight[idx] : 10);
            e_bp_res_debuff[idx] = get_json_int(r_parent, "debuff", is_override ? e_bp_res_debuff[idx] : 10);

            cJSON* ai_node = cJSON_GetObjectItemCaseSensitive(item, "ai_behavior");
            if (ai_node) {
                char target_str[50];
                get_json_string(ai_node, "target_priority", target_str, 50, "random");
                if (strcmp(target_str, "frontline") == 0)
                    e_bp_target_priority[idx] = 1;
                else if (strcmp(target_str, "backline") == 0)
                    e_bp_target_priority[idx] = 2;
                else if (strcmp(target_str, "lowest_hp") == 0)
                    e_bp_target_priority[idx] = 3;
                else if (strcmp(target_str, "highest_stress") == 0)
                    e_bp_target_priority[idx] = 4;
            } else if (!is_override) {
                e_bp_target_priority[idx] = 0;
            }
            cJSON* skills_arr = get_json_array(item, "skills");
            if (skills_arr) {
                for (int i = 0; i < MAX_UNIT_SKILLS; i++) {
                    e_bp_skills[idx][i] = 0;
                    cJSON* sk_node = cJSON_GetArrayItem(skills_arr, i);
                    if (sk_node && cJSON_IsNumber(sk_node)) e_bp_skills[idx][i] = sk_node->valueint;
                }
            }
            if (!is_override) loaded_enemy_count++;
        }
        cJSON_Delete(json);
    }
}

void load_event_data(void) {
    printf(">> Preparing: Loading void hazards...\n");
    MAX_EVENTS = 0;
    loaded_event_count = 0;
    char files[MAX_MOD_FILES][256];
    int fcount = collect_mod_files("data/events.json", "events.json", files, MAX_MOD_FILES);

    for (int f = 0; f < fcount; f++) {
        char* buffer = read_file_to_buffer(files[f]);
        if (!buffer) {
            MOD_ERROR_CONTINUE(files[f], "File Load Error", "Could not read file.", NULL);
        }
        cJSON* json = cJSON_Parse(buffer);
        free(buffer);
        if (!json) {
            MOD_ERROR_CONTINUE(files[f], "Syntax Error", "JSON syntax is invalid.", NULL);
        }
        cJSON* events = get_json_array(json, "events");
        if (!events) {
            MOD_ERROR_CONTINUE(files[f], "Array Error", "Missing 'events' array.", json);
        }

        int max_id = get_max_json_id(events, "id");
        if (max_id >= MAX_EVENTS) {
            int new_max = max_id + 1;
            EXPAND_STR_ARRAY(event_lua_hook, MAX_EVENTS, new_max, 50);
            EXPAND_STR_ARRAY(event_prompt, MAX_EVENTS, new_max, 256);
            EXPAND_INT_ARRAY(event_fail_dmg, MAX_EVENTS, new_max);
            EXPAND_INT_ARRAY(event_fail_stress, MAX_EVENTS, new_max);
            EXPAND_INT_ARRAY(event_fail_momentum, MAX_EVENTS, new_max);
            EXPAND_INT_ARRAY(event_bypass_id, MAX_EVENTS, new_max);
            EXPAND_STR_ARRAY(event_bypass_prompt, MAX_EVENTS, new_max, 128);
            MAX_EVENTS = new_max;
        }
        cJSON* event;
        cJSON_ArrayForEach(event, events) {
            int idx = get_json_int(event, "id", -1);
            if (idx < 0 || idx >= MAX_EVENTS) continue;
            bool ov = (event_prompt[idx][0] != '\0');
            get_json_string(event, "prompt", event_prompt[idx], 256, ov ? event_prompt[idx] : "Unknown Hazard");
            get_json_string(event, "lua_hook", event_lua_hook[idx], 50, ov ? event_lua_hook[idx] : "");
            event_fail_dmg[idx] = get_json_int(event, "fail_hull_damage", ov ? event_fail_dmg[idx] : 0);
            event_bypass_id[idx] = get_json_int(event, "bypass_faction_id", ov ? event_bypass_id[idx] : 0);
            event_fail_stress[idx] = get_json_int(event, "fail_stress", ov ? event_fail_stress[idx] : 0);
            event_fail_momentum[idx] = get_json_int(event, "fail_momentum", ov ? event_fail_momentum[idx] : 0);
            get_json_string(event, "bypass_prompt", event_bypass_prompt[idx], 128, ov ? event_bypass_prompt[idx] : "No Bypass");
            if (!ov) loaded_event_count++;
        }
        cJSON_Delete(json);
    }
}

void load_quirk_data(void) {
    printf(">> Preparing: Loading persistent traits...\n");
    MAX_POS_QUIRKS = 0;
    MAX_NEG_QUIRKS = 0;
    loaded_pos_quirk_count = 0;
    loaded_neg_quirk_count = 0;
    char files[MAX_MOD_FILES][256];
    int fcount = collect_mod_files("data/quirks.json", "quirks.json", files, MAX_MOD_FILES);

    for (int f = 0; f < fcount; f++) {
        char* buffer = read_file_to_buffer(files[f]);
        if (!buffer) {
            MOD_ERROR_CONTINUE(files[f], "File Load Error", "Could not read file.", NULL);
        }
        cJSON* json = cJSON_Parse(buffer);
        free(buffer);
        if (!json) {
            MOD_ERROR_CONTINUE(files[f], "Syntax Error", "JSON syntax is invalid.", NULL);
        }

        cJSON* pos_quirks = get_json_array(json, "positive_quirks");
        cJSON* neg_quirks = get_json_array(json, "negative_quirks");

        if (pos_quirks) {
            int max_pos = get_max_json_id(pos_quirks, "id");
            if (max_pos >= MAX_POS_QUIRKS) {
                int new_max = max_pos + 1;
                EXPAND_STR_ARRAY(quirk_pos_name, MAX_POS_QUIRKS, new_max, 50);
                EXPAND_INT_ARRAY(quirk_pos_dmg, MAX_POS_QUIRKS, new_max);
                EXPAND_INT_ARRAY(quirk_pos_hp, MAX_POS_QUIRKS, new_max);
                EXPAND_INT_ARRAY(quirk_pos_fervor, MAX_POS_QUIRKS, new_max);
                MAX_POS_QUIRKS = new_max;
            }
            cJSON* item;
            cJSON_ArrayForEach(item, pos_quirks) {
                int idx = get_json_int(item, "id", -1);
                if (idx < 0 || idx >= MAX_POS_QUIRKS) continue;
                bool ov = (quirk_pos_name[idx][0] != '\0');
                get_json_string(item, "name", quirk_pos_name[idx], 50, ov ? quirk_pos_name[idx] : "Unknown Trait");
                quirk_pos_dmg[idx] = get_json_int(item, "bonus_damage", ov ? quirk_pos_dmg[idx] : 0);
                quirk_pos_hp[idx] = get_json_int(item, "bonus_hp", ov ? quirk_pos_hp[idx] : 0);
                quirk_pos_fervor[idx] = get_json_int(item, "starting_fervor", ov ? quirk_pos_fervor[idx] : 0);
                if (!ov) loaded_pos_quirk_count++;
            }
        }
        if (neg_quirks) {
            int max_neg = get_max_json_id(neg_quirks, "id");
            if (max_neg >= MAX_NEG_QUIRKS) {
                int new_max = max_neg + 1;
                EXPAND_STR_ARRAY(quirk_neg_name, MAX_NEG_QUIRKS, new_max, 50);
                EXPAND_INT_ARRAY(quirk_neg_stress_mult, MAX_NEG_QUIRKS, new_max);
                MAX_NEG_QUIRKS = new_max;
            }
            cJSON* item;
            cJSON_ArrayForEach(item, neg_quirks) {
                int idx = get_json_int(item, "id", -1);
                if (idx < 0 || idx >= MAX_NEG_QUIRKS) continue;
                bool ov = (quirk_neg_name[idx][0] != '\0');
                get_json_string(item, "name", quirk_neg_name[idx], 50, ov ? quirk_neg_name[idx] : "Unknown Trait");
                quirk_neg_stress_mult[idx] = get_json_int(item, "stress_multiplier", ov ? quirk_neg_stress_mult[idx] : 1);
                if (!ov) loaded_neg_quirk_count++;
            }
        }
        cJSON_Delete(json);
    }
}

void load_skill_data(void) {
    printf(">> Preparing: Stitching Modded Skills...\n");
    MAX_SKILLS = 0;

    for (int f = 0; f < path_skills_count; f++) {
        char* buffer = read_file_to_buffer(path_skills[f]);
        if (!buffer) {
            MOD_ERROR_CONTINUE(path_skills[f], "File Load Error", "Could not read file.", NULL);
        }

        cJSON* json = cJSON_Parse(buffer);
        free(buffer);
        if (!json) {
            MOD_ERROR_CONTINUE(path_skills[f], "Syntax Error", "JSON syntax is invalid.", NULL);
        }

        cJSON* skills = get_json_array(json, "skills");
        if (!skills) {
            MOD_ERROR_CONTINUE(path_skills[f], "Array Error", "Missing 'skills' array.", json);
        }

        int file_max_id = get_max_json_id(skills, "id");
        if (file_max_id >= MAX_SKILLS) {
            int new_max = file_max_id + 1;

            EXPAND_STR_ARRAY(skill_name, MAX_SKILLS, new_max, 50);
            EXPAND_STR_ARRAY(skill_desc, MAX_SKILLS, new_max, 128);
            EXPAND_2D_INT_ARRAY(skill_launch, MAX_SKILLS, new_max, MAX_COMBAT_SLOTS);
            EXPAND_2D_INT_ARRAY(skill_target, MAX_SKILLS, new_max, MAX_COMBAT_SLOTS);
            EXPAND_INT_ARRAY(skill_acc_mod, MAX_SKILLS, new_max);
            EXPAND_2D_INT_ARRAY(skill_slot_dmg_mod, MAX_SKILLS, new_max, MAX_COMBAT_SLOTS);
            EXPAND_INT_ARRAY(skill_is_aoe, MAX_SKILLS, new_max);
            EXPAND_INT_ARRAY(skill_crit_mod, MAX_SKILLS, new_max);
            EXPAND_STR_ARRAY(skill_script_hook, MAX_SKILLS, new_max, 50);
            EXPAND_INT_ARRAY(skill_effect_type, MAX_SKILLS, new_max);
            EXPAND_INT_ARRAY(skill_effect_chance, MAX_SKILLS, new_max);
            EXPAND_INT_ARRAY(skill_effect_amount, MAX_SKILLS, new_max);
            EXPAND_INT_ARRAY(skill_effect_dur, MAX_SKILLS, new_max);
            EXPAND_INT_ARRAY(skill_is_heal, MAX_SKILLS, new_max);
            EXPAND_INT_ARRAY(skill_heal_min, MAX_SKILLS, new_max);
            EXPAND_INT_ARRAY(skill_heal_max, MAX_SKILLS, new_max);
            EXPAND_INT_ARRAY(skill_clears_dots, MAX_SKILLS, new_max);
            EXPAND_INT_ARRAY(skill_bane_target, MAX_SKILLS, new_max);
            EXPAND_INT_ARRAY(skill_bane_mult, MAX_SKILLS, new_max);
            EXPAND_INT_ARRAY(skill_move_target, MAX_SKILLS, new_max);
            EXPAND_INT_ARRAY(skill_move_chance, MAX_SKILLS, new_max);
            EXPAND_INT_ARRAY(skill_apply_vuln, MAX_SKILLS, new_max);
            EXPAND_INT_ARRAY(skill_apply_blind, MAX_SKILLS, new_max);
            EXPAND_INT_ARRAY(skill_apply_combo, MAX_SKILLS, new_max);
            EXPAND_INT_ARRAY(skill_consume_combo, MAX_SKILLS, new_max);
            EXPAND_INT_ARRAY(skill_apply_stealth, MAX_SKILLS, new_max);
            EXPAND_INT_ARRAY(skill_apply_guard, MAX_SKILLS, new_max);
            EXPAND_INT_ARRAY(skill_clears_stealth, MAX_SKILLS, new_max);
            EXPAND_INT_ARRAY(skill_apply_block, MAX_SKILLS, new_max);
            EXPAND_INT_ARRAY(skill_self_move, MAX_SKILLS, new_max);
            EXPAND_INT_ARRAY(skill_cooldown, MAX_SKILLS, new_max);
            EXPAND_INT_ARRAY(skill_is_repeatable, MAX_SKILLS, new_max);

            MAX_SKILLS = new_max;
        }

        cJSON* item;
        cJSON_ArrayForEach(item, skills) {
            int idx = get_json_int(item, "id", -1);
            if (idx < 0 || idx >= MAX_SKILLS) continue;
            bool is_override = (skill_name[idx][0] != '\0');

            get_json_string(item, "name", skill_name[idx], 50, is_override ? skill_name[idx] : "Unknown Skill");
            skill_acc_mod[idx] = get_json_int(item, "acc_mod", is_override ? skill_acc_mod[idx] : 0);
            skill_is_aoe[idx] = get_json_int(item, "is_aoe", is_override ? skill_is_aoe[idx] : 0);
            skill_crit_mod[idx] = get_json_int(item, "crit_mod", is_override ? skill_crit_mod[idx] : 0);
            get_json_string(item, "description", skill_desc[idx], 128, is_override ? skill_desc[idx] : "");
            get_json_string(item, "script_hook", skill_script_hook[idx], 50, is_override ? skill_script_hook[idx] : "");

            cJSON* dmg_arr = get_json_array(item, "slot_dmg_mod");
            if (dmg_arr) {
                for (int i = 0; i < MAX_COMBAT_SLOTS; i++) {
                    cJSON* d_item = cJSON_GetArrayItem(dmg_arr, i);
                    skill_slot_dmg_mod[idx][i] = (d_item && cJSON_IsNumber(d_item)) ? d_item->valueint : 0;
                }
            }
            cJSON* launch_arr = get_json_array(item, "valid_launch");
            if (launch_arr) {
                for (int i = 0; i < MAX_COMBAT_SLOTS; i++) {
                    cJSON* l_item = cJSON_GetArrayItem(launch_arr, i);
                    skill_launch[idx][i] = (l_item && cJSON_IsNumber(l_item)) ? l_item->valueint : 0;
                }
            }
            cJSON* target_arr = get_json_array(item, "valid_target");
            if (target_arr) {
                for (int i = 0; i < MAX_COMBAT_SLOTS; i++) {
                    cJSON* t_item = cJSON_GetArrayItem(target_arr, i);
                    skill_target[idx][i] = (t_item && cJSON_IsNumber(t_item)) ? t_item->valueint : 0;
                }
            }

            skill_effect_type[idx] = get_json_int(item, "effect_type", is_override ? skill_effect_type[idx] : 0);
            skill_effect_chance[idx] = get_json_int(item, "effect_chance", is_override ? skill_effect_chance[idx] : 0);
            skill_effect_amount[idx] = get_json_int(item, "effect_amount", is_override ? skill_effect_amount[idx] : 0);
            skill_effect_dur[idx] = get_json_int(item, "effect_dur", is_override ? skill_effect_dur[idx] : 0);
            skill_bane_target[idx] = get_json_int(item, "bane_target", is_override ? skill_bane_target[idx] : 0);
            skill_bane_mult[idx] = get_json_int(item, "bane_mult", is_override ? skill_bane_mult[idx] : 0);
            skill_is_heal[idx] = get_json_int(item, "is_heal", is_override ? skill_is_heal[idx] : 0);
            skill_heal_min[idx] = get_json_int(item, "heal_min", is_override ? skill_heal_min[idx] : 0);
            skill_heal_max[idx] = get_json_int(item, "heal_max", is_override ? skill_heal_max[idx] : 0);
            skill_clears_dots[idx] = get_json_int(item, "clears_dots", is_override ? skill_clears_dots[idx] : 0);
            skill_move_target[idx] = get_json_int(item, "move_target", is_override ? skill_move_target[idx] : 0);
            skill_move_chance[idx] = get_json_int(item, "move_chance", is_override ? skill_move_chance[idx] : 0);
            skill_apply_vuln[idx] = get_json_int(item, "apply_vuln", is_override ? skill_apply_vuln[idx] : 0);
            skill_apply_blind[idx] = get_json_int(item, "apply_blind", is_override ? skill_apply_blind[idx] : 0);
            skill_apply_combo[idx] = get_json_int(item, "apply_combo", is_override ? skill_apply_combo[idx] : 0);
            skill_consume_combo[idx] = get_json_int(item, "consume_combo", is_override ? skill_consume_combo[idx] : 0);
            skill_apply_stealth[idx] = get_json_int(item, "apply_stealth", is_override ? skill_apply_stealth[idx] : 0);
            skill_apply_guard[idx] = get_json_int(item, "apply_guard", is_override ? skill_apply_guard[idx] : 0);
            skill_clears_stealth[idx] = get_json_int(item, "clears_stealth", is_override ? skill_clears_stealth[idx] : 0);
            skill_apply_block[idx] = get_json_int(item, "apply_block", is_override ? skill_apply_block[idx] : 0);
            skill_self_move[idx] = get_json_int(item, "self_move", is_override ? skill_self_move[idx] : 0);
            skill_cooldown[idx] = get_json_int(item, "cooldown", is_override ? skill_cooldown[idx] : 0);
            skill_is_repeatable[idx] = get_json_int(item, "is_repeatable", is_override ? skill_is_repeatable[idx] : 1);
        }
        cJSON_Delete(json);
    }
}

void load_mutilation_data(void) {
    printf(">> Preparing: Loading mutilations...\n");
    MAX_MUTILATIONS = 0;
    loaded_mutilation_count = 0;
    char files[MAX_MOD_FILES][256];
    int fcount = collect_mod_files("data/mutilations.json", "mutilations.json", files, MAX_MOD_FILES);

    for (int f = 0; f < fcount; f++) {
        char* buffer = read_file_to_buffer(files[f]);
        if (!buffer) {
            MOD_ERROR_CONTINUE(files[f], "File Load Error", "Could not read file.", NULL);
        }
        cJSON* json = cJSON_Parse(buffer);
        free(buffer);
        if (!json) {
            MOD_ERROR_CONTINUE(files[f], "Syntax Error", "JSON syntax is invalid.", NULL);
        }
        cJSON* mutilations = get_json_array(json, "mutilations");
        if (!mutilations) {
            MOD_ERROR_CONTINUE(files[f], "Array Error", "Missing 'mutilations' array.", json);
        }

        int max_id = get_max_json_id(mutilations, "id");
        if (max_id >= MAX_MUTILATIONS) {
            int new_max = max_id + 1;
            EXPAND_STR_ARRAY(mut_name, MAX_MUTILATIONS, new_max, 50);
            EXPAND_INT_ARRAY(mut_spd_mod, MAX_MUTILATIONS, new_max);
            EXPAND_INT_ARRAY(mut_acc_mod, MAX_MUTILATIONS, new_max);
            EXPAND_INT_ARRAY(mut_dodge_mod, MAX_MUTILATIONS, new_max);
            EXPAND_STR_ARRAY(mut_canon_name, MAX_MUTILATIONS, new_max, 50);
            EXPAND_INT_ARRAY(mut_canon_dmg_mod, MAX_MUTILATIONS, new_max);
            EXPAND_INT_ARRAY(mut_canon_crit_mod, MAX_MUTILATIONS, new_max);
            EXPAND_INT_ARRAY(mut_canon_res_stun, MAX_MUTILATIONS, new_max);
            MAX_MUTILATIONS = new_max;
        }
        cJSON* item;
        cJSON_ArrayForEach(item, mutilations) {
            int idx = get_json_int(item, "id", -1);
            if (idx < 0 || idx >= MAX_MUTILATIONS) continue;
            bool ov = (mut_name[idx][0] != '\0');
            get_json_string(item, "name", mut_name[idx], 50, ov ? mut_name[idx] : "Unknown Trauma");
            mut_spd_mod[idx] = get_json_int(item, "spd_mod", ov ? mut_spd_mod[idx] : 0);
            mut_acc_mod[idx] = get_json_int(item, "acc_mod", ov ? mut_acc_mod[idx] : 0);
            mut_dodge_mod[idx] = get_json_int(item, "dodge_mod", ov ? mut_dodge_mod[idx] : 0);
            get_json_string(item, "canonized_name", mut_canon_name[idx], 50, ov ? mut_canon_name[idx] : "Unknown Martyr");
            mut_canon_dmg_mod[idx] = get_json_int(item, "canon_dmg_mod", ov ? mut_canon_dmg_mod[idx] : 0);
            mut_canon_crit_mod[idx] = get_json_int(item, "canon_crit_mod", ov ? mut_canon_crit_mod[idx] : 0);
            mut_canon_res_stun[idx] = get_json_int(item, "canon_res_stun", ov ? mut_canon_res_stun[idx] : 0);
            if (!ov) loaded_mutilation_count++;
        }
        cJSON_Delete(json);
    }
}

void load_reliquary_data(void) {
    printf(">> Preparing: Loading Sacred Relics...\n");
    MAX_RELIQUARIES = 0;
    loaded_req_count = 0;
    char files[MAX_MOD_FILES][256];
    int fcount = collect_mod_files("data/reliquaries.json", "reliquaries.json", files, MAX_MOD_FILES);

    for (int f = 0; f < fcount; f++) {
        char* buffer = read_file_to_buffer(files[f]);
        if (!buffer) {
            MOD_ERROR_CONTINUE(files[f], "File Load Error", "Could not read file.", NULL);
        }
        cJSON* json = cJSON_Parse(buffer);
        free(buffer);
        if (!json) {
            MOD_ERROR_CONTINUE(files[f], "Syntax Error", "JSON syntax is invalid.", NULL);
        }
        cJSON* relics = get_json_array(json, "reliquaries");
        if (!relics) {
            MOD_ERROR_CONTINUE(files[f], "Array Error", "Missing 'reliquaries' array.", json);
        }

        int max_id = get_max_json_id(relics, "id");
        if (max_id >= MAX_RELIQUARIES) {
            int new_max = max_id + 1;
            EXPAND_STR_ARRAY(req_name, MAX_RELIQUARIES, new_max, 50);
            EXPAND_STR_ARRAY(req_lua_hook, MAX_RELIQUARIES, new_max, 50);
            EXPAND_INT_ARRAY(req_rarity, MAX_RELIQUARIES, new_max);
            EXPAND_INT_ARRAY(req_acc_mod, MAX_RELIQUARIES, new_max);
            EXPAND_INT_ARRAY(req_dmg_mod, MAX_RELIQUARIES, new_max);
            EXPAND_INT_ARRAY(req_dodge_mod, MAX_RELIQUARIES, new_max);
            EXPAND_INT_ARRAY(req_spd_mod, MAX_RELIQUARIES, new_max);
            EXPAND_INT_ARRAY(req_crit_mod, MAX_RELIQUARIES, new_max);
            EXPAND_INT_ARRAY(req_awakened_id, MAX_RELIQUARIES, new_max);
            EXPAND_INT_ARRAY(req_corrupted_id, MAX_RELIQUARIES, new_max);
            EXPAND_INT_ARRAY(inventory_reliquaries, MAX_RELIQUARIES, new_max);
            EXPAND_INT_ARRAY(inventory_reliquaries_decrypted, MAX_RELIQUARIES, new_max);
            EXPAND_INT_ARRAY(req_on_crit_heal, MAX_RELIQUARIES, new_max);
            EXPAND_INT_ARRAY(req_on_kill_stress, MAX_RELIQUARIES, new_max);
            EXPAND_INT_ARRAY(req_dmg_vs_category, MAX_RELIQUARIES, new_max);
            EXPAND_INT_ARRAY(req_target_category, MAX_RELIQUARIES, new_max);
            MAX_RELIQUARIES = new_max;
        }
        cJSON* item;
        cJSON_ArrayForEach(item, relics) {
            int idx = get_json_int(item, "id", -1);
            if (idx < 0 || idx >= MAX_RELIQUARIES) continue;
            bool ov = (req_name[idx][0] != '\0');
            get_json_string(item, "name", req_name[idx], 50, ov ? req_name[idx] : "Unknown Relic");
            get_json_string(item, "lua_hook", req_lua_hook[idx], 50, ov ? req_lua_hook[idx] : "");
            req_rarity[idx] = get_json_int(item, "rarity", ov ? req_rarity[idx] : 0);
            req_acc_mod[idx] = get_json_int(item, "acc_mod", ov ? req_acc_mod[idx] : 0);
            req_dmg_mod[idx] = get_json_int(item, "dmg_mod_percent", ov ? req_dmg_mod[idx] : 0);
            req_dodge_mod[idx] = get_json_int(item, "dodge_mod", ov ? req_dodge_mod[idx] : 0);
            req_spd_mod[idx] = get_json_int(item, "spd_mod", ov ? req_spd_mod[idx] : 0);
            req_crit_mod[idx] = get_json_int(item, "crit_mod", ov ? req_crit_mod[idx] : 0);
            int awk_id = get_json_int(item, "awakened_id", ov ? req_awakened_id[idx] : 0);
            req_awakened_id[idx] = (awk_id < MAX_RELIQUARIES) ? awk_id : 0;
            int cor_id = get_json_int(item, "corrupted_id", ov ? req_corrupted_id[idx] : 0);
            req_corrupted_id[idx] = (cor_id < MAX_RELIQUARIES) ? cor_id : 0;
            req_on_crit_heal[idx] = get_json_int(item, "on_crit_heal", ov ? req_on_crit_heal[idx] : 0);
            req_on_kill_stress[idx] = get_json_int(item, "on_kill_stress_relief", ov ? req_on_kill_stress[idx] : 0);
            req_dmg_vs_category[idx] = get_json_int(item, "dmg_vs_category_mod", ov ? req_dmg_vs_category[idx] : 0);
            req_target_category[idx] = get_json_int(item, "target_category", ov ? req_target_category[idx] : 0);
            if (!ov) loaded_req_count++;
        }
        cJSON_Delete(json);
    }
}

void load_curio_data(void) {
    printf(">> Preparing: Cataloging Void Oddities...\n");
    MAX_CURIOS = 0;
    char files[MAX_MOD_FILES][256];
    int fcount = collect_mod_files("data/curios.json", "curios.json", files, MAX_MOD_FILES);

    for (int f = 0; f < fcount; f++) {
        char* buffer = read_file_to_buffer(files[f]);
        if (!buffer) {
            MOD_ERROR_CONTINUE(files[f], "File Load Error", "Could not read file.", NULL);
        }
        cJSON* json = cJSON_Parse(buffer);
        free(buffer);
        if (!json) {
            MOD_ERROR_CONTINUE(files[f], "Syntax Error", "JSON syntax is invalid.", NULL);
        }
        cJSON* curios = get_json_array(json, "curios");
        if (!curios) {
            MOD_ERROR_CONTINUE(files[f], "Array Error", "Missing 'curios' array.", json);
        }

        int max_id = get_max_json_id(curios, "id");
        if (max_id >= MAX_CURIOS) {
            int new_max = max_id + 1;
            EXPAND_STR_ARRAY(curio_name, MAX_CURIOS, new_max, 50);
            EXPAND_STR_ARRAY(curio_lua_hook, MAX_CURIOS, new_max, 50);
            EXPAND_STR_ARRAY(curio_prompt, MAX_CURIOS, new_max, 256);
            EXPAND_INT_ARRAY(curio_cleansing_item, MAX_CURIOS, new_max);
            EXPAND_INT_ARRAY(curio_reward_credits, MAX_CURIOS, new_max);
            EXPAND_INT_ARRAY(curio_reward_heal, MAX_CURIOS, new_max);
            EXPAND_INT_ARRAY(curio_risk_dmg, MAX_CURIOS, new_max);
            EXPAND_INT_ARRAY(curio_risk_stress, MAX_CURIOS, new_max);
            EXPAND_INT_ARRAY(curio_risk_status_id, MAX_CURIOS, new_max);
            EXPAND_INT_ARRAY(curio_bare_chance, MAX_CURIOS, new_max);
            EXPAND_INT_ARRAY(curio_forced_quirk_id, MAX_CURIOS, new_max);
            EXPAND_INT_ARRAY(curio_reward_quirk, MAX_CURIOS, new_max);
            EXPAND_INT_ARRAY(curio_wrong_item_punish, MAX_CURIOS, new_max);
            MAX_CURIOS = new_max;
        }
        cJSON* item;
        cJSON_ArrayForEach(item, curios) {
            int idx = get_json_int(item, "id", -1);
            if (idx < 0 || idx >= MAX_CURIOS) continue;
            bool ov = (curio_name[idx][0] != '\0');
            get_json_string(item, "name", curio_name[idx], 50, ov ? curio_name[idx] : "Unknown Oddity");
            get_json_string(item, "prompt", curio_prompt[idx], 256, ov ? curio_prompt[idx] : "An indescribable object rests here.");
            get_json_string(item, "lua_hook", curio_lua_hook[idx], 50, ov ? curio_lua_hook[idx] : "");
            curio_cleansing_item[idx] = get_json_int(item, "cleansing_item", ov ? curio_cleansing_item[idx] : 0);
            curio_reward_credits[idx] = get_json_int(item, "reward_credits", ov ? curio_reward_credits[idx] : 0);
            curio_reward_heal[idx] = get_json_int(item, "reward_heal", ov ? curio_reward_heal[idx] : 0);
            curio_risk_dmg[idx] = get_json_int(item, "risk_dmg", ov ? curio_risk_dmg[idx] : 0);
            curio_risk_stress[idx] = get_json_int(item, "risk_stress", ov ? curio_risk_stress[idx] : 0);
            curio_risk_status_id[idx] = get_json_int(item, "risk_status_id", ov ? curio_risk_status_id[idx] : 0);
            curio_bare_chance[idx] = get_json_int(item, "bare_hand_success_chance", ov ? curio_bare_chance[idx] : 25);
            curio_forced_quirk_id[idx] = get_json_int(item, "forced_quirk_id", ov ? curio_forced_quirk_id[idx] : 0);
            curio_reward_quirk[idx] = get_json_int(item, "reward_quirk", ov ? curio_reward_quirk[idx] : 0);
            curio_wrong_item_punish[idx] = get_json_int(item, "wrong_item_punish", ov ? curio_wrong_item_punish[idx] : 0);
        }
        cJSON_Delete(json);
    }
}

void load_friction_data(void) {
    printf(">> Preparing: Analyzing Roster Friction Matrices...\n");
    MAX_FRICTIONS = 0;
    loaded_friction_count = 0;
    char files[MAX_MOD_FILES][256];
    int fcount = collect_mod_files("data/friction.json", "friction.json", files, MAX_MOD_FILES);

    for (int f = 0; f < fcount; f++) {
        char* buffer = read_file_to_buffer(files[f]);
        if (!buffer) {
            MOD_ERROR_CONTINUE(files[f], "File Load Error", "Could not read file.", NULL);
        }
        cJSON* json = cJSON_Parse(buffer);
        free(buffer);
        if (!json) {
            MOD_ERROR_CONTINUE(files[f], "Syntax Error", "JSON syntax is invalid.", NULL);
        }
        cJSON* frictions = get_json_array(json, "friction");
        if (!frictions) {
            MOD_ERROR_CONTINUE(files[f], "Array Error", "Missing 'friction' array.", json);
        }

        int add_cnt = cJSON_GetArraySize(frictions);
        if (add_cnt > 0) {
            int new_max = (MAX_FRICTIONS == 0 ? 1 : MAX_FRICTIONS) + add_cnt;
            EXPAND_INT_ARRAY(fric_class_a, MAX_FRICTIONS, new_max);
            EXPAND_INT_ARRAY(fric_class_b, MAX_FRICTIONS, new_max);
            EXPAND_INT_ARRAY(fric_pen, MAX_FRICTIONS, new_max);
            EXPAND_STR_ARRAY(fric_bark, MAX_FRICTIONS, new_max, 128);
            MAX_FRICTIONS = new_max;
        }
        cJSON* item;
        cJSON_ArrayForEach(item, frictions) {
            int idx = loaded_friction_count + 1;
            if (idx >= MAX_FRICTIONS) break;
            fric_class_a[idx] = get_json_int(item, "class_a", 0);
            fric_class_b[idx] = get_json_int(item, "class_b", 0);
            fric_pen[idx] = get_json_int(item, "momentum_pen", 0);
            get_json_string(item, "bark", fric_bark[idx], 128, "Tension rises.");
            loaded_friction_count++;
        }
        cJSON_Delete(json);
    }
}

void load_mandate_data(void) {
    printf(">> Preparing: Retrieving Royal Decrees...\n");
    MAX_MANDATES = 0;
    loaded_mandate_count = 0;
    char files[MAX_MOD_FILES][256];
    int fcount = collect_mod_files("data/mandates.json", "mandates.json", files, MAX_MOD_FILES);

    for (int f = 0; f < fcount; f++) {
        char* buffer = read_file_to_buffer(files[f]);
        if (!buffer) {
            MOD_ERROR_CONTINUE(files[f], "File Load Error", "Could not read file.", NULL);
        }
        cJSON* json = cJSON_Parse(buffer);
        free(buffer);
        if (!json) {
            MOD_ERROR_CONTINUE(files[f], "Syntax Error", "JSON syntax is invalid.", NULL);
        }
        cJSON* mandates = get_json_array(json, "mandates");
        if (!mandates) {
            MOD_ERROR_CONTINUE(files[f], "Array Error", "Missing 'mandates' array.", json);
        }

        int max_id = get_max_json_id(mandates, "id");
        if (max_id >= MAX_MANDATES) {
            int new_max = max_id + 1;
            EXPAND_STR_ARRAY(mand_name, MAX_MANDATES, new_max, 50);
            EXPAND_STR_ARRAY(mand_desc, MAX_MANDATES, new_max, 128);
            EXPAND_INT_ARRAY(mand_iron_mult, MAX_MANDATES, new_max);
            EXPAND_INT_ARRAY(mand_salvage_mult, MAX_MANDATES, new_max);
            EXPAND_INT_ARRAY(mand_fuel_mult, MAX_MANDATES, new_max);
            EXPAND_INT_ARRAY(mand_heal_mult, MAX_MANDATES, new_max);
            EXPAND_INT_ARRAY(mand_panopticon_lock, MAX_MANDATES, new_max);
            EXPAND_INT_ARRAY(mand_duration, MAX_MANDATES, new_max);
            EXPAND_INT_ARRAY(active_mandate_timers, MAX_MANDATES, new_max);
            EXPAND_INT_ARRAY(mand_recruit_mult, MAX_MANDATES, new_max);
            EXPAND_STR_ARRAY(mand_lua_hook, MAX_MANDATES, new_max, 50);
            EXPAND_2D_INT_ARRAY(mand_item_mult_id, MAX_MANDATES, new_max, MAX_MANDATE_ITEM_MULTS);
            EXPAND_2D_INT_ARRAY(mand_item_mult_val, MAX_MANDATES, new_max, MAX_MANDATE_ITEM_MULTS);
            EXPAND_INT_ARRAY(mand_item_mult_count, MAX_MANDATES, new_max);
            MAX_MANDATES = new_max;
        }
        cJSON* item;
        cJSON_ArrayForEach(item, mandates) {
            int idx = get_json_int(item, "id", -1);
            if (idx < 0 || idx >= MAX_MANDATES) continue;
            bool ov = (mand_name[idx][0] != '\0');
            get_json_string(item, "name", mand_name[idx], 50, ov ? mand_name[idx] : "Unknown Mandate");
            get_json_string(item, "description", mand_desc[idx], 128, ov ? mand_desc[idx] : "Unknown");
            mand_iron_mult[idx] = get_json_int(item, "iron_mult", ov ? mand_iron_mult[idx] : 100);
            mand_salvage_mult[idx] = get_json_int(item, "salvage_mult", ov ? mand_salvage_mult[idx] : 100);
            mand_fuel_mult[idx] = get_json_int(item, "fuel_mult", ov ? mand_fuel_mult[idx] : 100);
            mand_heal_mult[idx] = get_json_int(item, "heal_mult", ov ? mand_heal_mult[idx] : 100);
            mand_panopticon_lock[idx] = get_json_int(item, "panopticon_lock", ov ? mand_panopticon_lock[idx] : -1);
            mand_duration[idx] = get_json_int(item, "duration", ov ? mand_duration[idx] : 1);

            mand_recruit_mult[idx] = get_json_int(item, "recruit_mult", ov ? mand_recruit_mult[idx] : 100);
            get_json_string(item, "lua_hook", mand_lua_hook[idx], 50, ov ? mand_lua_hook[idx] : "");
            cJSON* im_arr = get_json_array(item, "item_mults");
            if (im_arr) {
                int k = 0;
                cJSON* im;
                cJSON_ArrayForEach(im, im_arr) {
                    if (k >= MAX_MANDATE_ITEM_MULTS) break;
                    mand_item_mult_id[idx][k] = get_json_int(im, "item_id", 0);
                    mand_item_mult_val[idx][k] = get_json_int(im, "mult", 100);
                    k++;
                }
                mand_item_mult_count[idx] = k;
            }
            if (!ov) loaded_mandate_count++;
        }
        cJSON_Delete(json);
    }
}

void load_status_data(void) {
    printf(">> Preparing: Stitching Status Protocols...\n");
    loaded_status_count = 0;

    if (!stat_name) {
        stat_name = calloc(MAX_STATUSES, sizeof(char[50]));
        stat_dot_hp = calloc(MAX_STATUSES, sizeof(int));
        stat_dot_stress = calloc(MAX_STATUSES, sizeof(int));
        stat_spd_mod = calloc(MAX_STATUSES, sizeof(int));
        stat_dodge_mod = calloc(MAX_STATUSES, sizeof(int));
        stat_is_stun = calloc(MAX_STATUSES, sizeof(int));
        stat_resist_type = calloc(MAX_STATUSES, sizeof(int));
        stat_armor_shred = calloc(MAX_STATUSES, sizeof(int));
        stat_is_aegis = calloc(MAX_STATUSES, sizeof(int));
        stat_is_riposte = calloc(MAX_STATUSES, sizeof(int));
        stat_is_blood_frenzy = calloc(MAX_STATUSES, sizeof(int));
        stat_is_overclocked = calloc(MAX_STATUSES, sizeof(int));
        stat_telemetry_leech = calloc(MAX_STATUSES, sizeof(int));
        stat_is_magnetized = calloc(MAX_STATUSES, sizeof(int));
        stat_is_superconductive = calloc(MAX_STATUSES, sizeof(int));
        stat_gyroscopic_lock = calloc(MAX_STATUSES, sizeof(int));
        stat_paranoia = calloc(MAX_STATUSES, sizeof(int));
        stat_excommunicated = calloc(MAX_STATUSES, sizeof(int));
        stat_is_laceration = calloc(MAX_STATUSES, sizeof(int));
        stat_is_overwatch = calloc(MAX_STATUSES, sizeof(int));
    }

    for (int f = 0; f < path_statuses_count; f++) {
        char* buffer = read_file_to_buffer(path_statuses[f]);
        if (!buffer) {
            MOD_ERROR_CONTINUE(path_statuses[f], "File Load Error", "Could not read file.", NULL);
        }

        cJSON* json = cJSON_Parse(buffer);
        free(buffer);
        if (!json) {
            MOD_ERROR_CONTINUE(path_statuses[f], "Syntax Error", "JSON syntax is invalid.", NULL);
        }

        cJSON* statuses = get_json_array(json, "status_effects");
        if (!statuses) {
            MOD_ERROR_CONTINUE(path_statuses[f], "Array Error", "Missing 'status_effects' array.", json);
        }

        cJSON* item;
        cJSON_ArrayForEach(item, statuses) {
            int idx = get_json_int(item, "id", -1);
            if (idx < 0 || idx >= MAX_STATUSES) continue;
            bool is_override = (stat_name[idx][0] != '\0');

            get_json_string(item, "name", stat_name[idx], 50, is_override ? stat_name[idx] : "Unknown Status");
            stat_dot_hp[idx] = get_json_int(item, "dot_hp", is_override ? stat_dot_hp[idx] : 0);
            stat_dot_stress[idx] = get_json_int(item, "dot_stress", is_override ? stat_dot_stress[idx] : 0);
            stat_spd_mod[idx] = get_json_int(item, "spd_mod", is_override ? stat_spd_mod[idx] : 0);
            stat_dodge_mod[idx] = get_json_int(item, "dodge_mod", is_override ? stat_dodge_mod[idx] : 0);
            stat_is_stun[idx] = get_json_int(item, "is_stun", is_override ? stat_is_stun[idx] : 0);
            stat_resist_type[idx] = get_json_int(item, "resist_type", is_override ? stat_resist_type[idx] : 0);
            stat_armor_shred[idx] = get_json_int(item, "armor_shred", is_override ? stat_armor_shred[idx] : 0);
            stat_is_aegis[idx] = get_json_int(item, "is_aegis", is_override ? stat_is_aegis[idx] : 0);
            stat_is_riposte[idx] = get_json_int(item, "is_riposte", is_override ? stat_is_riposte[idx] : 0);
            stat_is_blood_frenzy[idx] = get_json_int(item, "is_blood_frenzy", is_override ? stat_is_blood_frenzy[idx] : 0);
            stat_is_overclocked[idx] = get_json_int(item, "is_overclocked", is_override ? stat_is_overclocked[idx] : 0);
            stat_telemetry_leech[idx] = get_json_int(item, "telemetry_leech", is_override ? stat_telemetry_leech[idx] : 0);
            stat_is_magnetized[idx] = get_json_int(item, "is_magnetized", is_override ? stat_is_magnetized[idx] : 0);
            stat_is_superconductive[idx] = get_json_int(item, "is_superconductive", is_override ? stat_is_superconductive[idx] : 0);
            stat_gyroscopic_lock[idx] = get_json_int(item, "gyroscopic_lock", is_override ? stat_gyroscopic_lock[idx] : 0);
            stat_paranoia[idx] = get_json_int(item, "paranoia", is_override ? stat_paranoia[idx] : 0);
            stat_excommunicated[idx] = get_json_int(item, "excommunicated", is_override ? stat_excommunicated[idx] : 0);
            stat_is_laceration[idx] = get_json_int(item, "is_laceration", is_override ? stat_is_laceration[idx] : 0);
            stat_is_overwatch[idx] = get_json_int(item, "is_overwatch", is_override ? stat_is_overwatch[idx] : 0);

            if (idx > loaded_status_count) loaded_status_count = idx;
        }
        cJSON_Delete(json);
    }
}

void load_political_factions(void) {
    printf(">> Preparing: Stitching Political Borders...\n");
    MAX_FACTIONS = 0;

    for (int f = 0; f < path_factions_count; f++) {
        char* buffer = read_file_to_buffer(path_factions[f]);
        if (!buffer) {
            MOD_ERROR_CONTINUE(path_factions[f], "File Load Error", "Could not read file.", NULL);
        }

        cJSON* json = cJSON_Parse(buffer);
        free(buffer);
        if (!json) {
            MOD_ERROR_CONTINUE(path_factions[f], "Syntax Error", "JSON syntax is invalid.", NULL);
        }

        cJSON* factions = get_json_array(json, "factions");
        if (!factions) {
            MOD_ERROR_CONTINUE(path_factions[f], "Array Error", "Missing 'factions' array.", json);
        }

        int file_max_id = get_max_json_id(factions, "id");
        if (file_max_id >= MAX_FACTIONS) {
            int new_max = file_max_id + 1;

            EXPAND_STR_ARRAY(pol_fac_name, MAX_FACTIONS, new_max, 50);
            EXPAND_STR_ARRAY(pol_fac_type, MAX_FACTIONS, new_max, 50);
            EXPAND_INT_ARRAY(pol_fac_tax, MAX_FACTIONS, new_max);

            MAX_FACTIONS = new_max;
        }

        cJSON* item;
        cJSON_ArrayForEach(item, factions) {
            int idx = get_json_int(item, "id", -1);
            if (idx < 0 || idx >= MAX_FACTIONS) continue;
            bool is_override = (pol_fac_name[idx][0] != '\0');

            get_json_string(item, "name", pol_fac_name[idx], 50, is_override ? pol_fac_name[idx] : "Unknown Faction");
            get_json_string(item, "type", pol_fac_type[idx], 50, is_override ? pol_fac_type[idx] : "Independent");
            pol_fac_tax[idx] = get_json_int(item, "tax_rate", is_override ? pol_fac_tax[idx] : 0);
        }
        cJSON_Delete(json);
    }
}

void load_manifest_array(cJSON* parent, const char* key, char paths[][128], int* count) {
    cJSON* arr = get_json_array(parent, key);
    *count = 0;
    if (arr) {
        cJSON* item;
        cJSON_ArrayForEach(item, arr) {
            if (*count < MAX_MOD_FILES && cJSON_IsString(item)) {
                snprintf(paths[*count], 128, "%s", item->valuestring);
                (*count)++;
            }
        }
    }
}

void load_campaign_manifest() {
    printf(">> Preparing: Reading Campaign Manifest...\n");
    char* buffer = read_file_to_buffer("data/campaign.json");
    if (!buffer) {
        printf(">> No 'campaign.json' found. Proceeding with default core ledgers.\n");
        return;
    }

    cJSON* json = cJSON_Parse(buffer);
    free(buffer);
    if (!json) return;

    campaign_start_credits = get_json_int(json, "starting_credits", 1000);
    campaign_start_iron = get_json_int(json, "starting_iron", 15);
    campaign_start_fuel = get_json_int(json, "starting_fuel", 10);
    campaign_win_shares = get_json_int(json, "win_condition_shares", 100);

    cJSON* ledgers = cJSON_GetObjectItemCaseSensitive(json, "ledgers");
    if (ledgers) {
        load_manifest_array(ledgers, "classes", path_classes, &path_classes_count);
        load_manifest_array(ledgers, "skills", path_skills, &path_skills_count);
        load_manifest_array(ledgers, "scripts", path_scripts, &path_scripts_count);
        load_manifest_array(ledgers, "enemies", path_enemies, &path_enemies_count);
        load_manifest_array(ledgers, "equities", path_equities, &path_equities_count);
        load_manifest_array(ledgers, "locations", path_locations, &path_locations_count);
        load_manifest_array(ledgers, "factions", path_factions, &path_factions_count);
        load_manifest_array(ledgers, "statuses", path_statuses, &path_statuses_count);
    }

    cJSON_Delete(json);
}

int init_game_rules(const char* filename) {
    gRules.master_volume = 128;
    gRules.bgm_volume = 64;
    gRules.panopticon_tithe_base_pct = 0.2f;
    gRules.panopticon_tithe_max_pct = 0.5f;
    gRules.recruit_cost = 100;
    gRules.roster_heal_cost = 150;
    gRules.quirk_purge_cost = 350;
    gRules.quirk_roll_cost = 600;
    gRules.cost_canonize = 500;
    gRules.cost_graft_cr = 1000;
    gRules.cost_graft_iron = 10;
    gRules.cost_absolve = 2500;
    gRules.cost_diplomacy_cr = 500;
    gRules.cost_diplomacy_iron = 5;
    gRules.build_resource_item_id = 1;
    gRules.diplomacy_resource_item_id = 1;
    gRules.graft_resource_item_id = 1;
    gRules.rations_item_id = 4;
    gRules.salvage_item_id = 3;
    gRules.hazard_dmg_item_id = 5;
    gRules.hazard_stress_item_id = 6;
    gRules.combat_slots = 4;
    gRules.skills_per_unit = 4;

    gRules.stress_threshold_cascade = 100;
    gRules.stress_deaths_door_penalty = 15;
    gRules.stress_heart_attack = 200;
    gRules.stress_post_heart_attack = 170;
    gRules.stress_fervor_min = -20;
    gRules.stress_enemy_hit = 10;
    gRules.stress_crit_received = 15;

    gRules.affinity_dmg_bonus_bonded = 15.0f;
    gRules.affinity_friction_mult_resentful = 2.0f;
    gRules.affinity_bond_threshold = 25;
    gRules.affinity_rival_threshold = -25;

    gRules.max_momentum = 100;
    gRules.base_mission_momentum = 50;
    gRules.min_start_momentum = 20;
    gRules.affinity_momentum_scale = 0.5f;

    gRules.crit_dmg_mult = 1.5f;
    gRules.mutilation_chance_pct = 40;
    gRules.retreat_chance_pct = 60;
    gRules.impetus_momentum_cost = 30;
    gRules.default_enemy_skill_id = 1;

    gRules.power_enabled = 1;
    ship_max_power = 100;
    gRules.power_overload_acc_penalty = 40;
    snprintf(gRules.power_label, sizeof(gRules.power_label), "Reactor Load");
    snprintf(gRules.power_unit, sizeof(gRules.power_unit), "MW");

    gRules.mandate_trigger_mode = 1;
    gRules.mandate_chance_pct = 100;
    gRules.mandate_max_active = 1;
    snprintf(gRules.mandate_label, sizeof(gRules.mandate_label), "DECREE");

    campaign_start_credits = 1000;
    campaign_start_iron = 15;
    campaign_start_fuel = 10;
    campaign_win_shares = 100;
    gRules.audit_cycle_length = 4;
    gRules.starting_audit_quota = 1500;
    gRules.win_equity_id = 1;
    gRules.finale_enemy_category = 4;

    gRules.feature_exchange = 1;
    gRules.feature_diplomacy = 1;
    gRules.feature_cybernetics = 1;
    gRules.feature_drills = 1;
    gRules.feature_reliquaries = 1;
    gRules.feature_outposts = 1;
    gRules.feature_audit = 1;
    gRules.feature_buyout = 1;
    gRules.terminal_speed_mult = 1.0f;

    gRules.tutorial_enabled = 1;
    gRules.tutorial_enemy_id = 1;
    gRules.starter_classes[0] = 5;
    gRules.starter_classes[1] = 10;
    gRules.starter_classes[2] = 0;
    gRules.starter_classes[3] = 0;
    gRules.starter_class_count = 2;

    gRules.token_vuln_pct = 50;
    gRules.token_block_pct = 50;
    gRules.token_blind_acc_pen = 50;
    gRules.token_combo_dmg_pct = 50;
    gRules.token_combo_crit_pct = 25;
    gRules.stall_turn_limit = 5;
    gRules.stall_turn_limit_boss = 8;
    gRules.revenant_turn_trigger = 6;
    gRules.revenant_return_chance_pct = 25;
    gRules.revenant_stat_mult = 2.0f;
    gRules.camp_actions_per_bivouac = 4;

    gRules.trade_buy_pct = 115;
    gRules.trade_sell_pct = 85;
    gRules.tax_inf_low = 50;
    gRules.tax_rate_low = 25;
    gRules.tax_inf_high = 80;
    gRules.tax_rate_high = 40;
    gRules.tax_immunity_shares = 15;
    gRules.perimeter_raid_threat = 75;
    gRules.perimeter_raid_pct = 10;
    gRules.perimeter_raid_cap = 250;
    gRules.audit_base_quota = 1000;
    gRules.audit_max_quota = 15000;
    gRules.audit_growth_pct = 25;
    gRules.audit_default_surcharge_pct = 20;
    gRules.buyout_disclosure_pct = 30;
    gRules.buyout_cooloff_pct = 20;
    gRules.buyout_premium_pct = 25;
    gRules.margin_call_pct = 150;
    gRules.short_fee_pct = 2;
    gRules.max_drills_per_hero = 3;
    char files[MAX_MOD_FILES][256];
    int fcount = collect_mod_files(filename, "config.json", files, MAX_MOD_FILES);
    if (fcount == 0) {
        fprintf(stderr, "FATAL: Could not locate %s\n", filename);
        return 0;
    }

    for (int f = 0; f < fcount; f++) {
        char* data = read_file_to_buffer(files[f]);
        if (!data) continue;
        cJSON* json = cJSON_Parse(data);
        free(data);
        if (!json) continue;

        cJSON* audio = cJSON_GetObjectItemCaseSensitive(json, "audio");
        if (audio) {
            gRules.master_volume = get_json_int(audio, "master_volume", gRules.master_volume);
            gRules.bgm_volume = get_json_int(audio, "bgm_volume", gRules.bgm_volume);
        }

        cJSON* economy = cJSON_GetObjectItemCaseSensitive(json, "economy");
        if (economy) {
            cJSON* base_pct = cJSON_GetObjectItemCaseSensitive(economy, "panopticon_tithe_base_pct");
            cJSON* max_pct = cJSON_GetObjectItemCaseSensitive(economy, "panopticon_tithe_max_pct");
            if (base_pct && cJSON_IsNumber(base_pct)) gRules.panopticon_tithe_base_pct = (float)base_pct->valuedouble;
            if (max_pct && cJSON_IsNumber(max_pct)) gRules.panopticon_tithe_max_pct = (float)max_pct->valuedouble;
            gRules.recruit_cost = get_json_int(economy, "recruit_cost", gRules.recruit_cost);
            gRules.roster_heal_cost = get_json_int(economy, "roster_heal_cost", gRules.roster_heal_cost);
            gRules.quirk_purge_cost = get_json_int(economy, "quirk_purge_cost", gRules.quirk_purge_cost);
            gRules.quirk_roll_cost = get_json_int(economy, "quirk_roll_cost", gRules.quirk_roll_cost);
            gRules.cost_canonize = get_json_int(economy, "cost_canonize", gRules.cost_canonize);
            gRules.cost_graft_cr = get_json_int(economy, "cost_graft_cr", gRules.cost_graft_cr);
            gRules.cost_graft_iron = get_json_int(economy, "cost_graft_iron", gRules.cost_graft_iron);
            gRules.cost_absolve = get_json_int(economy, "cost_absolve", gRules.cost_absolve);
            gRules.cost_diplomacy_cr = get_json_int(economy, "cost_diplomacy_cr", gRules.cost_diplomacy_cr);
            gRules.cost_diplomacy_iron = get_json_int(economy, "cost_diplomacy_iron", gRules.cost_diplomacy_iron);
            gRules.build_resource_item_id = get_json_int(economy, "build_resource_item_id", gRules.build_resource_item_id);
            gRules.diplomacy_resource_item_id = get_json_int(economy, "diplomacy_resource_item_id", gRules.diplomacy_resource_item_id);
            gRules.graft_resource_item_id = get_json_int(economy, "graft_resource_item_id", gRules.graft_resource_item_id);
            gRules.rations_item_id = get_json_int(economy, "rations_item_id", gRules.rations_item_id);
            gRules.salvage_item_id = get_json_int(economy, "salvage_item_id", gRules.salvage_item_id);
            gRules.hazard_dmg_item_id = get_json_int(economy, "hazard_dmg_item_id", gRules.hazard_dmg_item_id);
            gRules.hazard_stress_item_id = get_json_int(economy, "hazard_stress_item_id", gRules.hazard_stress_item_id);
            gRules.trade_buy_pct = get_json_int(economy, "trade_buy_pct", gRules.trade_buy_pct);
            gRules.trade_sell_pct = get_json_int(economy, "trade_sell_pct", gRules.trade_sell_pct);
            gRules.tax_inf_low = get_json_int(economy, "tax_inf_low", gRules.tax_inf_low);
            gRules.tax_rate_low = get_json_int(economy, "tax_rate_low", gRules.tax_rate_low);
            gRules.tax_inf_high = get_json_int(economy, "tax_inf_high", gRules.tax_inf_high);
            gRules.tax_rate_high = get_json_int(economy, "tax_rate_high", gRules.tax_rate_high);
            gRules.tax_immunity_shares = get_json_int(economy, "tax_immunity_shares", gRules.tax_immunity_shares);
            gRules.perimeter_raid_threat = get_json_int(economy, "perimeter_raid_threat", gRules.perimeter_raid_threat);
            gRules.perimeter_raid_pct = get_json_int(economy, "perimeter_raid_pct", gRules.perimeter_raid_pct);
            gRules.perimeter_raid_cap = get_json_int(economy, "perimeter_raid_cap", gRules.perimeter_raid_cap);
            gRules.audit_base_quota = get_json_int(economy, "audit_base_quota", gRules.audit_base_quota);
            gRules.audit_max_quota = get_json_int(economy, "audit_max_quota", gRules.audit_max_quota);
            gRules.buyout_disclosure_pct = get_json_int(economy, "buyout_disclosure_pct", gRules.buyout_disclosure_pct);
            gRules.buyout_cooloff_pct = get_json_int(economy, "buyout_cooloff_pct", gRules.buyout_cooloff_pct);
            gRules.buyout_premium_pct = get_json_int(economy, "buyout_premium_pct", gRules.buyout_premium_pct);
            gRules.margin_call_pct = get_json_int(economy, "margin_call_pct", gRules.margin_call_pct);
            gRules.short_fee_pct = get_json_int(economy, "short_fee_pct", gRules.short_fee_pct);
            gRules.max_drills_per_hero = get_json_int(economy, "max_drills_per_hero", gRules.max_drills_per_hero);
        }

        cJSON* stress = cJSON_GetObjectItemCaseSensitive(json, "stress");
        if (stress) {
            gRules.stress_threshold_cascade = get_json_int(stress, "threshold_cascade", gRules.stress_threshold_cascade);
            gRules.stress_deaths_door_penalty = get_json_int(stress, "deaths_door_penalty", gRules.stress_deaths_door_penalty);
            gRules.stress_heart_attack = get_json_int(stress, "heart_attack_threshold", gRules.stress_heart_attack);
            gRules.stress_post_heart_attack = get_json_int(stress, "post_heart_attack_stress", gRules.stress_post_heart_attack);
            gRules.stress_fervor_min = get_json_int(stress, "fervor_min", gRules.stress_fervor_min);
            gRules.stress_enemy_hit = get_json_int(stress, "enemy_hit_stress", gRules.stress_enemy_hit);
            gRules.stress_crit_received = get_json_int(stress, "crit_received_stress", gRules.stress_crit_received);
        }

        cJSON* affinity = cJSON_GetObjectItemCaseSensitive(json, "affinity");
        if (affinity) {
            gRules.affinity_dmg_bonus_bonded = (float)get_json_int(affinity, "damage_bonus_bonded_pct", (int)gRules.affinity_dmg_bonus_bonded);
            gRules.affinity_friction_mult_resentful =
                (float)get_json_int(affinity, "friction_multiplier_resentful", (int)gRules.affinity_friction_mult_resentful);
            gRules.affinity_bond_threshold = get_json_int(affinity, "bond_threshold", gRules.affinity_bond_threshold);
            gRules.affinity_rival_threshold = get_json_int(affinity, "rival_threshold", gRules.affinity_rival_threshold);
        }

        cJSON* momentum = cJSON_GetObjectItemCaseSensitive(json, "momentum");
        if (momentum) {
            gRules.max_momentum = get_json_int(momentum, "max_momentum", gRules.max_momentum);
            gRules.base_mission_momentum = get_json_int(momentum, "base_mission_momentum", gRules.base_mission_momentum);
            gRules.min_start_momentum = get_json_int(momentum, "min_start_momentum", gRules.min_start_momentum);
            cJSON* scale = cJSON_GetObjectItemCaseSensitive(momentum, "affinity_momentum_scale");
            if (scale && cJSON_IsNumber(scale)) gRules.affinity_momentum_scale = (float)scale->valuedouble;
        }

        cJSON* combat = cJSON_GetObjectItemCaseSensitive(json, "combat");
        if (combat) {
            gRules.combat_slots = get_json_int(combat, "combat_slots", gRules.combat_slots);
            if (gRules.combat_slots < 1) gRules.combat_slots = 1;
            if (gRules.combat_slots > MAX_COMBAT_SLOTS) gRules.combat_slots = MAX_COMBAT_SLOTS;

            gRules.skills_per_unit = get_json_int(combat, "skills_per_unit", gRules.skills_per_unit);
            if (gRules.skills_per_unit < 1) gRules.skills_per_unit = 1;
            if (gRules.skills_per_unit > MAX_UNIT_SKILLS) gRules.skills_per_unit = MAX_UNIT_SKILLS;
            gRules.mutilation_chance_pct = get_json_int(combat, "mutilation_chance_pct", gRules.mutilation_chance_pct);
            gRules.retreat_chance_pct = get_json_int(combat, "retreat_chance_pct", gRules.retreat_chance_pct);
            gRules.impetus_momentum_cost = get_json_int(combat, "impetus_momentum_cost", gRules.impetus_momentum_cost);
            gRules.default_enemy_skill_id = get_json_int(combat, "default_enemy_skill_id", gRules.default_enemy_skill_id);
            cJSON* cm = cJSON_GetObjectItemCaseSensitive(combat, "crit_dmg_mult");
            if (cm && cJSON_IsNumber(cm)) gRules.crit_dmg_mult = (float)cm->valuedouble;
            gRules.token_vuln_pct = get_json_int(combat, "token_vuln_pct", gRules.token_vuln_pct);
            gRules.token_block_pct = get_json_int(combat, "token_block_pct", gRules.token_block_pct);
            gRules.token_blind_acc_pen = get_json_int(combat, "token_blind_acc_pen", gRules.token_blind_acc_pen);
            gRules.token_combo_dmg_pct = get_json_int(combat, "token_combo_dmg_pct", gRules.token_combo_dmg_pct);
            gRules.token_combo_crit_pct = get_json_int(combat, "token_combo_crit_pct", gRules.token_combo_crit_pct);
            gRules.stall_turn_limit = get_json_int(combat, "stall_turn_limit", gRules.stall_turn_limit);
            gRules.stall_turn_limit_boss = get_json_int(combat, "stall_turn_limit_boss", gRules.stall_turn_limit_boss);
            gRules.revenant_turn_trigger = get_json_int(combat, "revenant_turn_trigger", gRules.revenant_turn_trigger);
            gRules.revenant_return_chance_pct = get_json_int(combat, "revenant_return_chance_pct", gRules.revenant_return_chance_pct);
            cJSON* nm = cJSON_GetObjectItemCaseSensitive(combat, "revenant_stat_mult");
            if (nm && cJSON_IsNumber(nm)) gRules.revenant_stat_mult = (float)nm->valuedouble;
            gRules.camp_actions_per_bivouac = get_json_int(combat, "camp_actions_per_bivouac", gRules.camp_actions_per_bivouac);
        }

        cJSON* power = cJSON_GetObjectItemCaseSensitive(json, "power");
        if (power) {
            gRules.power_enabled = get_json_int(power, "enabled", gRules.power_enabled);
            ship_max_power = get_json_int(power, "max_power", ship_max_power);
            gRules.power_overload_acc_penalty = get_json_int(power, "overload_acc_penalty", gRules.power_overload_acc_penalty);
            get_json_string(power, "label", gRules.power_label, sizeof(gRules.power_label), gRules.power_label);
            get_json_string(power, "unit", gRules.power_unit, sizeof(gRules.power_unit), gRules.power_unit);
        }

        cJSON* mandates_cfg = cJSON_GetObjectItemCaseSensitive(json, "mandates");
        if (mandates_cfg) {
            gRules.mandate_trigger_mode = get_json_int(mandates_cfg, "trigger_mode", gRules.mandate_trigger_mode);
            gRules.mandate_chance_pct = get_json_int(mandates_cfg, "chance_pct", gRules.mandate_chance_pct);
            gRules.mandate_max_active = get_json_int(mandates_cfg, "max_active", gRules.mandate_max_active);
            get_json_string(mandates_cfg, "label", gRules.mandate_label, sizeof(gRules.mandate_label), gRules.mandate_label);
        }

        cJSON* camp = cJSON_GetObjectItemCaseSensitive(json, "campaign");
        if (camp) {
            campaign_start_credits = get_json_int(camp, "starting_credits", campaign_start_credits);
            campaign_start_iron = get_json_int(camp, "starting_iron", campaign_start_iron);
            campaign_start_fuel = get_json_int(camp, "starting_fuel", campaign_start_fuel);
            campaign_win_shares = get_json_int(camp, "win_condition_shares", campaign_win_shares);
            gRules.audit_cycle_length = get_json_int(camp, "audit_cycle_length", gRules.audit_cycle_length);
            gRules.starting_audit_quota = get_json_int(camp, "starting_audit_quota", gRules.starting_audit_quota);
            gRules.audit_growth_pct = get_json_int(camp, "audit_growth_pct", gRules.audit_growth_pct);
            gRules.audit_default_surcharge_pct = get_json_int(camp, "audit_default_surcharge_pct", gRules.audit_default_surcharge_pct);
            gRules.win_equity_id = get_json_int(camp, "win_equity_id", gRules.win_equity_id);
            gRules.finale_enemy_category = get_json_int(camp, "finale_enemy_category", gRules.finale_enemy_category);
            gRules.tutorial_enabled = get_json_int(camp, "tutorial_enabled", gRules.tutorial_enabled);
            gRules.tutorial_enemy_id = get_json_int(camp, "tutorial_enemy_id", gRules.tutorial_enemy_id);
            cJSON* sc = get_json_array(camp, "starter_classes");
            if (sc) {
                int cnt = 0;
                cJSON* s_item;
                cJSON_ArrayForEach(s_item, sc) {
                    if (cnt < 4 && cJSON_IsNumber(s_item)) gRules.starter_classes[cnt++] = s_item->valueint;
                }
                gRules.starter_class_count = cnt;
            }
        }

        cJSON* feat = cJSON_GetObjectItemCaseSensitive(json, "features");
        if (feat) {
            gRules.feature_exchange = get_json_int(feat, "exchange", gRules.feature_exchange);
            gRules.feature_diplomacy = get_json_int(feat, "diplomacy", gRules.feature_diplomacy);
            gRules.feature_cybernetics = get_json_int(feat, "cybernetics", gRules.feature_cybernetics);
            gRules.feature_drills = get_json_int(feat, "drills", gRules.feature_drills);
            gRules.feature_reliquaries = get_json_int(feat, "reliquaries", gRules.feature_reliquaries);
            gRules.feature_outposts = get_json_int(feat, "outposts", gRules.feature_outposts);
            gRules.feature_audit = get_json_int(feat, "audit", gRules.feature_audit);
            gRules.feature_buyout = get_json_int(feat, "buyout", gRules.feature_buyout);
        }

        cJSON* ui = cJSON_GetObjectItemCaseSensitive(json, "ui");
        if (ui) {
            cJSON* ts = cJSON_GetObjectItemCaseSensitive(ui, "terminal_speed");
            if (ts && cJSON_IsNumber(ts)) gRules.terminal_speed_mult = (float)ts->valuedouble;

            cJSON* m_types = get_json_array(ui, "mission_types");
            if (m_types) {
                if (ui_mission_types) free(ui_mission_types);
                ui_mission_type_count = cJSON_GetArraySize(m_types);
                ui_mission_types = calloc(ui_mission_type_count, sizeof(char[50]));
                for (int i = 0; i < ui_mission_type_count; i++) {
                    snprintf(ui_mission_types[i], 50, "%s", cJSON_GetArrayItem(m_types, i)->valuestring);
                }
            }
            cJSON* r_tags = get_json_array(ui, "rarity_tags");
            if (r_tags) {
                if (ui_rarity_tags) free(ui_rarity_tags);
                int count = cJSON_GetArraySize(r_tags);
                ui_rarity_tags = calloc(count, sizeof(char[50]));
                for (int i = 0; i < count; i++) {
                    snprintf(ui_rarity_tags[i], 50, "%s", cJSON_GetArrayItem(r_tags, i)->valuestring);
                }
            }
            cJSON* p_tags = get_json_array(ui, "panopticon_tags");
            if (p_tags) {
                if (ui_panopticon_tags) free(ui_panopticon_tags);
                int count = cJSON_GetArraySize(p_tags);
                ui_panopticon_tags = calloc(count, sizeof(char[50]));
                for (int i = 0; i < count; i++) {
                    snprintf(ui_panopticon_tags[i], 50, "%s", cJSON_GetArrayItem(p_tags, i)->valuestring);
                }
            }
        }
        cJSON_Delete(json);
    }
    return 1;
}

void save_mod_load_order(void) {
    cJSON* root = cJSON_CreateObject();
    cJSON* mods_array = cJSON_AddArrayToObject(root, "mods");

    for (int i = 0; i < known_mod_count; i++) {
        cJSON* m = cJSON_CreateObject();
        cJSON_AddStringToObject(m, "name", known_mods[i].name);
        cJSON_AddNumberToObject(m, "active", known_mods[i].active);
        cJSON_AddItemToArray(mods_array, m);
    }

    char* json_string = cJSON_Print(root);
    FILE* fp = fopen("user_load_order.json", "w");
    if (fp) {
        fputs(json_string, fp);
        fclose(fp);
    }
    free(json_string);
    cJSON_Delete(root);
}

static void enqueue_mod_file(char paths[][128], int* count, const char* candidate, int is_tc) {
    if (!file_exists(candidate)) return;
    if (is_tc) *count = 0;
    append_mod_path_if_exists(paths, count, candidate);
}

void load_mod_hierarchy_and_priority(void) {
    printf(">> Preparing: Establishing Mod Priority and Hierarchy...\n");
    FILE* err_log = fopen("mod_errors.log", "w");
    if (err_log) {
        fprintf(err_log, "--- KENOPOROS MODDING ERROR LOG ---\n");
        fclose(err_log);
    }
    snprintf(path_classes[0], 128, "data/classes.json");
    snprintf(path_enemies[0], 128, "data/enemies.json");
    snprintf(path_equities[0], 128, "data/equities.json");
    snprintf(path_locations[0], 128, "data/locations.json");
    snprintf(path_factions[0], 128, "data/factions.json");
    snprintf(path_statuses[0], 128, "data/status_effects.json");
    snprintf(path_skills[0], 128, "data/skills.json");
    snprintf(path_audio[0], 128, "data/audio.json");
    snprintf(path_facilities[0], 128, "data/facilities.json");

    path_classes_count = 1;
    path_enemies_count = 1;
    path_equities_count = 1;
    path_locations_count = 1;
    path_factions_count = 1;
    path_statuses_count = 1;
    path_skills_count = 1;
    path_facilities_count = 1;
    path_scripts_count = 0;
    path_audio_count = 1;
    known_mod_count = 0;

    char* buffer = read_file_to_buffer("user_load_order.json");
    if (buffer) {
        cJSON* json = cJSON_Parse(buffer);
        if (json) {
            cJSON* mods = cJSON_GetObjectItemCaseSensitive(json, "mods");
            cJSON* old_order = cJSON_GetObjectItemCaseSensitive(json, "load_order");

            if (mods && cJSON_IsArray(mods)) {
                cJSON* item;
                cJSON_ArrayForEach(item, mods) {
                    if (known_mod_count >= MAX_KNOWN_MODS) break;
                    get_json_string(item, "name", known_mods[known_mod_count].name, 64, "");
                    known_mods[known_mod_count].active = get_json_int(item, "active", 0);
                    known_mod_count++;
                }
            } else if (old_order && cJSON_IsArray(old_order)) {
                cJSON* mod_id;
                cJSON_ArrayForEach(mod_id, old_order) {
                    if (!cJSON_IsString(mod_id)) continue;
                    if (known_mod_count >= MAX_KNOWN_MODS) break;
                    snprintf(known_mods[known_mod_count].name, 64, "%.63s", mod_id->valuestring);
                    known_mods[known_mod_count].active = 1;
                    known_mod_count++;
                }
            }
            cJSON_Delete(json);
        }
        free(buffer);
    }

#ifdef _WIN32
    WIN32_FIND_DATAA findFileData;
    HANDLE hFind = FindFirstFileA("mods\\*", &findFileData);
    if (hFind != INVALID_HANDLE_VALUE) {
        do {
            if (findFileData.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                const char* folder_name = findFileData.cFileName;
                if (strcmp(folder_name, ".") != 0 && strcmp(folder_name, "..") != 0) {
                    bool found = false;
                    for (int i = 0; i < known_mod_count; i++) {
                        if (strcmp(known_mods[i].name, folder_name) == 0) {
                            found = true;
                            break;
                        }
                    }
                    if (!found && known_mod_count < MAX_KNOWN_MODS) {
                        snprintf(known_mods[known_mod_count].name, 64, "%.63s", folder_name);
                        known_mods[known_mod_count].active = 0;
                        known_mod_count++;
                    }
                }
            }
        } while (FindNextFileA(hFind, &findFileData) != 0);
        FindClose(hFind);
    }
#else
    DIR* dir = opendir("mods");
    if (dir) {
        struct dirent* ent;
        while ((ent = readdir(dir)) != NULL) {
            if (strcmp(ent->d_name, ".") != 0 && strcmp(ent->d_name, "..") != 0) {
                char path[300];
                snprintf(path, sizeof(path), "mods/%s", ent->d_name);

                struct stat stbuf;
                if (stat(path, &stbuf) == 0 && S_ISDIR(stbuf.st_mode)) {
                    bool found = false;
                    for (int i = 0; i < known_mod_count; i++) {
                        if (strcmp(known_mods[i].name, ent->d_name) == 0) {
                            found = true;
                            break;
                        }
                    }
                    if (!found && known_mod_count < MAX_KNOWN_MODS) {
                        snprintf(known_mods[known_mod_count].name, 64, "%.63s", ent->d_name);
                        known_mods[known_mod_count].active = 0;
                        known_mod_count++;
                    }
                }
            }
        }
        closedir(dir);
    }
#endif

    save_mod_load_order();
    for (int i = 0; i < known_mod_count; i++) {
        snprintf(known_mods[i].title, sizeof(known_mods[i].title), "%s", known_mods[i].name);
        snprintf(known_mods[i].author, sizeof(known_mods[i].author), "Unknown");
        snprintf(known_mods[i].version, sizeof(known_mods[i].version), "1.0");
        known_mods[i].description[0] = '\0';
        known_mods[i].requires[0] = '\0';
        known_mods[i].total_conversion = 0;

        char base_mod_path[192], meta_path[256];
        get_mod_base_path(known_mods[i].name, base_mod_path, sizeof(base_mod_path));
        snprintf(meta_path, sizeof(meta_path), "%s/mod.json", base_mod_path);
        char* mbuf = read_file_to_buffer(meta_path);
        if (mbuf) {
            cJSON* mjson = cJSON_Parse(mbuf);
            free(mbuf);
            if (mjson) {
                get_json_string(mjson, "title", known_mods[i].title, sizeof(known_mods[i].title), known_mods[i].name);
                get_json_string(mjson, "author", known_mods[i].author, sizeof(known_mods[i].author), "Unknown");
                get_json_string(mjson, "version", known_mods[i].version, sizeof(known_mods[i].version), "1.0");
                get_json_string(mjson, "description", known_mods[i].description, sizeof(known_mods[i].description), "");
                get_json_string(mjson, "requires", known_mods[i].requires, sizeof(known_mods[i].requires), "");
                cJSON* tc = cJSON_GetObjectItemCaseSensitive(mjson, "total_conversion");
                if (tc && (cJSON_IsTrue(tc) || (cJSON_IsNumber(tc) && tc->valueint != 0))) {
                    known_mods[i].total_conversion = 1;
                }
                cJSON_Delete(mjson);
            }
        }
    }

    // Only enqueue files that each active mod actually ships
    for (int i = 0; i < known_mod_count; i++) {
        if (known_mods[i].active != 1) continue;
        int tc = known_mods[i].total_conversion;
        char base[192], cand[256];
        get_mod_base_path(known_mods[i].name, base, sizeof(base));

        snprintf(cand, sizeof(cand), "%s/classes.json", base);
        enqueue_mod_file(path_classes, &path_classes_count, cand, tc);
        snprintf(cand, sizeof(cand), "%s/enemies.json", base);
        enqueue_mod_file(path_enemies, &path_enemies_count, cand, tc);
        snprintf(cand, sizeof(cand), "%s/equities.json", base);
        enqueue_mod_file(path_equities, &path_equities_count, cand, tc);
        snprintf(cand, sizeof(cand), "%s/locations.json", base);
        enqueue_mod_file(path_locations, &path_locations_count, cand, tc);
        snprintf(cand, sizeof(cand), "%s/factions.json", base);
        enqueue_mod_file(path_factions, &path_factions_count, cand, tc);
        snprintf(cand, sizeof(cand), "%s/status_effects.json", base);
        enqueue_mod_file(path_statuses, &path_statuses_count, cand, tc);
        snprintf(cand, sizeof(cand), "%s/skills.json", base);
        enqueue_mod_file(path_skills, &path_skills_count, cand, tc);
        snprintf(cand, sizeof(cand), "%s/audio.json", base);
        enqueue_mod_file(path_audio, &path_audio_count, cand, tc);
        snprintf(cand, sizeof(cand), "%s/facilities.json", base);
        enqueue_mod_file(path_facilities, &path_facilities_count, cand, tc);

        bool loaded_script_list = false;
        char meta_p[256];
        snprintf(meta_p, sizeof(meta_p), "%s/mod.json", base);
        char* mb = read_file_to_buffer(meta_p);
        if (mb) {
            cJSON* mj = cJSON_Parse(mb);
            free(mb);
            if (mj) {
                cJSON* sc_arr = get_json_array(mj, "scripts");
                if (sc_arr) {
                    cJSON* sc;
                    cJSON_ArrayForEach(sc, sc_arr) {
                        if (cJSON_IsString(sc) && sc->valuestring) {
                            snprintf(cand, sizeof(cand), "%s/%s", base, sc->valuestring);
                            append_mod_path_if_exists(path_scripts, &path_scripts_count, cand);
                            loaded_script_list = true;
                        }
                    }
                }
                cJSON_Delete(mj);
            }
        }
        if (!loaded_script_list) {
            snprintf(cand, sizeof(cand), "%s/scripts/mod_logic.lua", base);
            append_mod_path_if_exists(path_scripts, &path_scripts_count, cand);
        }
    }
}

void load_item_data(void) {
    printf(">> Preparing: Registering Commodity Manifests...\n");
    MAX_ITEMS = 0;
    char files[MAX_MOD_FILES][256];
    int fcount = collect_mod_files("data/items.json", "items.json", files, MAX_MOD_FILES);

    for (int f = 0; f < fcount; f++) {
        char* buffer = read_file_to_buffer(files[f]);
        if (!buffer) {
            MOD_ERROR_CONTINUE(files[f], "File Load Error", "Could not read file.", NULL);
        }
        cJSON* json = cJSON_Parse(buffer);
        free(buffer);
        if (!json) {
            MOD_ERROR_CONTINUE(files[f], "Syntax Error", "JSON syntax is invalid.", NULL);
        }
        cJSON* items = get_json_array(json, "items");
        if (!items) {
            MOD_ERROR_CONTINUE(files[f], "Array Error", "Missing 'items' array.", json);
        }

        int max_id = get_max_json_id(items, "id");
        if (max_id >= MAX_ITEMS) {
            int new_max = max_id + 1;
            EXPAND_STR_ARRAY(item_name, MAX_ITEMS, new_max, 50);
            EXPAND_INT_ARRAY(item_base_price, MAX_ITEMS, new_max);
            EXPAND_INT_ARRAY(item_market_price, MAX_ITEMS, new_max);
            EXPAND_INT_ARRAY(item_is_illegal, MAX_ITEMS, new_max);
            EXPAND_INT_ARRAY(item_auto_stash, MAX_ITEMS, new_max);
            EXPAND_INT_ARRAY(item_is_critical, MAX_ITEMS, new_max);
            EXPAND_INT_ARRAY(ship_cargo, MAX_ITEMS, new_max);
            EXPAND_INT_ARRAY(hq_cargo, MAX_ITEMS, new_max);
            void* tmp_h = realloc(item_history, new_max * sizeof(Candle[MAX_CANDLES]));
            if (tmp_h) {
                item_history = tmp_h;
                memset(item_history + MAX_ITEMS, 0, (new_max - MAX_ITEMS) * sizeof(Candle[MAX_CANDLES]));
            }
            EXPAND_INT_ARRAY(item_hist_count, MAX_ITEMS, new_max);
            MAX_ITEMS = new_max;
        }
        cJSON* item;
        cJSON_ArrayForEach(item, items) {
            int idx = get_json_int(item, "id", -1);
            if (idx < 0 || idx >= MAX_ITEMS) continue;
            bool ov = (item_name[idx][0] != '\0');
            get_json_string(item, "name", item_name[idx], 50, ov ? item_name[idx] : "Unknown Cargo");
            item_base_price[idx] = get_json_int(item, "base_price", ov ? item_base_price[idx] : 0);
            item_market_price[idx] = item_base_price[idx];
            item_is_illegal[idx] = get_json_int(item, "is_illegal", ov ? item_is_illegal[idx] : 0);
            item_auto_stash[idx] = get_json_int(item, "auto_stash_on_return", ov ? item_auto_stash[idx] : 0);
            item_is_critical[idx] = get_json_int(item, "is_flight_critical", ov ? item_is_critical[idx] : 0);
            if (item_hist_count[idx] == 0 && item_base_price[idx] > 0) {
                seed_candle_history(item_history[idx], &item_hist_count[idx], item_base_price[idx], 8);
            }
        }
        cJSON_Delete(json);
    }
}

void load_drill_data(void) {
    MAX_DRILLS = 0;
    loaded_drill_count = 0;
    char files[MAX_MOD_FILES][256];
    int fcount = collect_mod_files("data/drills.json", "drills.json", files, MAX_MOD_FILES);

    for (int f = 0; f < fcount; f++) {
        char* buffer = read_file_to_buffer(files[f]);
        if (!buffer) continue;
        cJSON* json = cJSON_Parse(buffer);
        free(buffer);
        if (!json) continue;
        cJSON* drills = get_json_array(json, "drills");
        if (!drills) {
            cJSON_Delete(json);
            continue;
        }

        int max_id = get_max_json_id(drills, "id");
        if (max_id >= MAX_DRILLS) {
            int new_max = max_id + 1;
            EXPAND_STR_ARRAY(drill_name, MAX_DRILLS, new_max, 50);
            EXPAND_STR_ARRAY(drill_desc, MAX_DRILLS, new_max, 128);
            EXPAND_INT_ARRAY(drill_cost_cr, MAX_DRILLS, new_max);
            EXPAND_INT_ARRAY(drill_cost_intel, MAX_DRILLS, new_max);
            EXPAND_INT_ARRAY(drill_hp, MAX_DRILLS, new_max);
            EXPAND_INT_ARRAY(drill_dmg, MAX_DRILLS, new_max);
            EXPAND_INT_ARRAY(drill_acc, MAX_DRILLS, new_max);
            EXPAND_INT_ARRAY(drill_crit, MAX_DRILLS, new_max);
            EXPAND_INT_ARRAY(drill_dodge, MAX_DRILLS, new_max);
            EXPAND_INT_ARRAY(drill_spd, MAX_DRILLS, new_max);
            EXPAND_INT_ARRAY(drill_req_id, MAX_DRILLS, new_max);
            MAX_DRILLS = new_max;
        }
        cJSON* item;
        cJSON_ArrayForEach(item, drills) {
            int idx = get_json_int(item, "id", -1);
            if (idx <= 0 || idx >= MAX_DRILLS) continue;
            bool ov = (drill_name[idx][0] != '\0');
            get_json_string(item, "name", drill_name[idx], 50, ov ? drill_name[idx] : "Unknown Drill");
            get_json_string(item, "description", drill_desc[idx], 128, ov ? drill_desc[idx] : "");
            drill_cost_cr[idx] = get_json_int(item, "cost_cr", ov ? drill_cost_cr[idx] : 300);
            drill_cost_intel[idx] = get_json_int(item, "cost_intel", ov ? drill_cost_intel[idx] : 1);
            drill_hp[idx] = get_json_int(item, "hp_mod", ov ? drill_hp[idx] : 0);
            drill_dmg[idx] = get_json_int(item, "dmg_mod", ov ? drill_dmg[idx] : 0);
            drill_acc[idx] = get_json_int(item, "acc_mod", ov ? drill_acc[idx] : 0);
            drill_crit[idx] = get_json_int(item, "crit_mod", ov ? drill_crit[idx] : 0);
            drill_dodge[idx] = get_json_int(item, "dodge_mod", ov ? drill_dodge[idx] : 0);
            drill_spd[idx] = get_json_int(item, "spd_mod", ov ? drill_spd[idx] : 0);
            cJSON* req_node = cJSON_GetObjectItemCaseSensitive(item, "requires_drill_id");
            if (req_node && cJSON_IsNumber(req_node)) {
                drill_req_id[idx] = req_node->valueint;
            } else if (!ov) {
                drill_req_id[idx] = (idx % 3 != 1) ? (idx - 1) : 0;
            }
            if (!ov) loaded_drill_count++;
        }
        cJSON_Delete(json);
    }
}

void load_ui_schema(void) {
    printf(">> Preparing: Synchronizing UI Geometry...\n");
    ui_panel_count = 0;
    char files[MAX_MOD_FILES][256];
    int fcount = collect_mod_files("data/ui_layout.json", "ui_layout.json", files, MAX_MOD_FILES);

    for (int f = 0; f < fcount; f++) {
        char* buffer = read_file_to_buffer(files[f]);
        if (!buffer) continue;
        cJSON* json = cJSON_Parse(buffer);
        free(buffer);
        if (!json) continue;

        cJSON* panels = get_json_array(json, "panels");
        if (panels) {
            cJSON* p;
            cJSON_ArrayForEach(p, panels) {
                char pid[32];
                get_json_string(p, "id", pid, sizeof(pid), "custom");
                int target_idx = -1;
                for (int k = 0; k < ui_panel_count; k++) {
                    if (strcmp(ui_panels[k].id, pid) == 0) {
                        target_idx = k;
                        break;
                    }
                }
                if (target_idx == -1) {
                    if (ui_panel_count >= MAX_UI_PANELS) continue;
                    target_idx = ui_panel_count++;
                }
                UIPanel* up = &ui_panels[target_idx];
                snprintf(up->id, sizeof(up->id), "%s", pid);
                get_json_string(p, "title", up->title, 64, "PANEL");
                up->column = get_json_int(p, "column", 1);
                up->priority = get_json_int(p, "priority", 99);
                up->min_height = get_json_int(p, "min_height", 6);
                cJSON* fill = cJSON_GetObjectItemCaseSensitive(p, "fill_remaining");
                up->fill_remaining = (fill && cJSON_IsTrue(fill));
                get_json_string(p, "lua_hook", up->lua_hook, 64, "");
                up->active = true;
            }
        }
        cJSON_Delete(json);
    }

    for (int i = 0; i < ui_panel_count - 1; i++) {
        for (int j = i + 1; j < ui_panel_count; j++) {
            if (ui_panels[j].priority < ui_panels[i].priority) {
                UIPanel tmp = ui_panels[i];
                ui_panels[i] = ui_panels[j];
                ui_panels[j] = tmp;
            }
        }
    }
}

void load_window_data(void) {
    loaded_window_count = 0;
    char files[MAX_MOD_FILES][256];
    int fcount = collect_mod_files("data/windows.json", "windows.json", files, MAX_MOD_FILES);

    for (int f = 0; f < fcount; f++) {
        char* buf = read_file_to_buffer(files[f]);
        if (!buf) continue;
        cJSON* json = cJSON_Parse(buf);
        free(buf);
        if (!json) continue;

        cJSON* arr = get_json_array(json, "windows");
        if (!arr) {
            cJSON_Delete(json);
            continue;
        }

        cJSON* item;
        cJSON_ArrayForEach(item, arr) {
            char wid[32] = "";
            get_json_string(item, "id", wid, sizeof(wid), "");
            if (wid[0] == '\0') continue;

            int target = -1;
            for (int k = 0; k < loaded_window_count; k++) {
                if (strcmp(data_windows[k].id, wid) == 0) {
                    target = k;
                    break;
                }
            }
            if (target == -1) {
                if (loaded_window_count >= MAX_DATA_WINDOWS) continue;
                target = loaded_window_count++;
            }

            ModWindow* w = &data_windows[target];
            memset(w, 0, sizeof(*w));
            snprintf(w->id, sizeof(w->id), "%s", wid);
            get_json_string(item, "title", w->title, sizeof(w->title), wid);
            get_json_string(item, "footer", w->footer, sizeof(w->footer), "");
            get_json_string(item, "on_select", w->on_select, sizeof(w->on_select), "");
            get_json_string(item, "on_lr", w->on_lr, sizeof(w->on_lr), "");
            get_json_string(item, "on_close", w->on_close, sizeof(w->on_close), "");

            w->width = get_json_int(item, "width", 60);
            cJSON* crit = cJSON_GetObjectItemCaseSensitive(item, "critical");
            w->is_critical = (crit && (cJSON_IsTrue(crit) || (cJSON_IsNumber(crit) && crit->valueint != 0)));
            cJSON* clos = cJSON_GetObjectItemCaseSensitive(item, "closable");
            w->closable = !(clos && (cJSON_IsFalse(clos) || (cJSON_IsNumber(clos) && clos->valueint == 0)));

            cJSON* lines = get_json_array(item, "lines");
            if (lines) {
                cJSON* ln;
                cJSON_ArrayForEach(ln, lines) {
                    if (w->line_count >= MAX_MOD_WIN_LINES) break;
                    if (cJSON_IsString(ln) && ln->valuestring) {
                        snprintf(w->lines[w->line_count++], 256, "%s", ln->valuestring);
                    }
                }
            }

            cJSON* opts = get_json_array(item, "options");
            if (opts) {
                cJSON* op;
                cJSON_ArrayForEach(op, opts) {
                    if (w->option_count >= MAX_MOD_WIN_OPTS) break;
                    ModWindowOpt* dst = &w->options[w->option_count];
                    if (cJSON_IsString(op) && op->valuestring) {
                        snprintf(dst->label, sizeof(dst->label), "%s", op->valuestring);
                        w->option_count++;
                    } else if (cJSON_IsObject(op)) {
                        get_json_string(op, "label", dst->label, sizeof(dst->label), "Option");
                        get_json_string(op, "next_window", dst->next_window, sizeof(dst->next_window), "");
                        get_json_string(op, "lua_callback", dst->lua_callback, sizeof(dst->lua_callback), "");
                        cJSON* dis = cJSON_GetObjectItemCaseSensitive(op, "disabled");
                        dst->disabled = (dis && (cJSON_IsTrue(dis) || (cJSON_IsNumber(dis) && dis->valueint != 0)));
                        w->option_count++;
                    }
                }
            }
        }
        cJSON_Delete(json);
    }
}

void load_string_data(void) {
    clear_game_strings();
    char files[MAX_MOD_FILES][256];
    int fcount = collect_mod_files("data/strings.json", "strings.json", files, MAX_MOD_FILES);
    for (int f = 0; f < fcount; f++) {
        char* buffer = read_file_to_buffer(files[f]);
        if (!buffer) continue;
        cJSON* json = cJSON_Parse(buffer);
        free(buffer);
        if (!json) continue;
        cJSON* item = NULL;
        cJSON_ArrayForEach(item, json) {
            if (item->string && cJSON_IsString(item) && item->valuestring) {
                set_game_string(item->string, item->valuestring);
            }
        }
        cJSON_Delete(json);
    }
}

static void load_rgb_list(cJSON* parent, const char* key, int dst[][3], int count) {
    cJSON* arr = get_json_array(parent, key);
    if (!arr) return;
    for (int i = 0; i < count; i++) {
        cJSON* rgb = cJSON_GetArrayItem(arr, i);
        if (!rgb || !cJSON_IsArray(rgb) || cJSON_GetArraySize(rgb) < 3) continue;
        cJSON* r = cJSON_GetArrayItem(rgb, 0);
        cJSON* g = cJSON_GetArrayItem(rgb, 1);
        cJSON* b = cJSON_GetArrayItem(rgb, 2);
        if (cJSON_IsNumber(r) && cJSON_IsNumber(g) && cJSON_IsNumber(b)) {
            dst[i][0] = r->valueint;
            dst[i][1] = g->valueint;
            dst[i][2] = b->valueint;
        }
    }
}

void load_theme_data(void) {
    snprintf(gTheme.box_tl, sizeof(gTheme.box_tl), "┌");
    snprintf(gTheme.box_tr, sizeof(gTheme.box_tr), "┐");
    snprintf(gTheme.box_bl, sizeof(gTheme.box_bl), "└");
    snprintf(gTheme.box_br, sizeof(gTheme.box_br), "┘");
    snprintf(gTheme.box_h, sizeof(gTheme.box_h), "─");
    snprintf(gTheme.box_v, sizeof(gTheme.box_v), "│");
    snprintf(gTheme.crit_tl, sizeof(gTheme.crit_tl), "╔");
    snprintf(gTheme.crit_tr, sizeof(gTheme.crit_tr), "╗");
    snprintf(gTheme.crit_bl, sizeof(gTheme.crit_bl), "╚");
    snprintf(gTheme.crit_br, sizeof(gTheme.crit_br), "╝");
    snprintf(gTheme.crit_h, sizeof(gTheme.crit_h), "═");
    snprintf(gTheme.crit_v, sizeof(gTheme.crit_v), "║");
    snprintf(gTheme.shadow, sizeof(gTheme.shadow), "▓");

    // 24-bit defaults
    snprintf(gTheme.border_color, sizeof(gTheme.border_color), "\033[38;2;105;95;80m");
    snprintf(gTheme.crit_color, sizeof(gTheme.crit_color), "\033[38;2;215;65;55m");
    snprintf(gTheme.accent_color, sizeof(gTheme.accent_color), "\033[38;2;245;205;110m");
    snprintf(gTheme.muted_color, sizeof(gTheme.muted_color), "\033[38;2;130;125;118m");

    gTheme.planet_enabled = 1;
    gTheme.planet_ring_enabled = 1;
    gTheme.planet_ring_tilt = 0.28f;
    gTheme.planet_bands = 6.0f;

    const int def_planet[6][3] = {{255, 222, 125}, {235, 170, 72}, {185, 95, 42}, {112, 38, 36}, {48, 24, 46}, {18, 20, 34}};
    const int def_ring[3][3] = {{245, 215, 145}, {165, 140, 100}, {110, 95, 78}};
    const int def_logo[5][3] = {{245, 215, 130}, {232, 185, 100}, {215, 155, 75}, {190, 125, 60}, {155, 95, 55}};
    memcpy(gTheme.planet_rgb, def_planet, sizeof(def_planet));
    memcpy(gTheme.ring_rgb, def_ring, sizeof(def_ring));
    memcpy(gTheme.logo_grad, def_logo, sizeof(def_logo));

    char files[MAX_MOD_FILES][256];
    int fcount = collect_mod_files("data/theme.json", "theme.json", files, MAX_MOD_FILES);
    for (int f = 0; f < fcount; f++) {
        char* buf = read_file_to_buffer(files[f]);
        if (!buf) continue;
        cJSON* json = cJSON_Parse(buf);
        free(buf);
        if (!json) continue;

        get_json_string(json, "box_tl", gTheme.box_tl, sizeof(gTheme.box_tl), gTheme.box_tl);
        get_json_string(json, "box_tr", gTheme.box_tr, sizeof(gTheme.box_tr), gTheme.box_tr);
        get_json_string(json, "box_bl", gTheme.box_bl, sizeof(gTheme.box_bl), gTheme.box_bl);
        get_json_string(json, "box_br", gTheme.box_br, sizeof(gTheme.box_br), gTheme.box_br);
        get_json_string(json, "box_h", gTheme.box_h, sizeof(gTheme.box_h), gTheme.box_h);
        get_json_string(json, "box_v", gTheme.box_v, sizeof(gTheme.box_v), gTheme.box_v);
        get_json_string(json, "crit_tl", gTheme.crit_tl, sizeof(gTheme.crit_tl), gTheme.crit_tl);
        get_json_string(json, "crit_tr", gTheme.crit_tr, sizeof(gTheme.crit_tr), gTheme.crit_tr);
        get_json_string(json, "crit_bl", gTheme.crit_bl, sizeof(gTheme.crit_bl), gTheme.crit_bl);
        get_json_string(json, "crit_br", gTheme.crit_br, sizeof(gTheme.crit_br), gTheme.crit_br);
        get_json_string(json, "crit_h", gTheme.crit_h, sizeof(gTheme.crit_h), gTheme.crit_h);
        get_json_string(json, "crit_v", gTheme.crit_v, sizeof(gTheme.crit_v), gTheme.crit_v);
        get_json_string(json, "shadow", gTheme.shadow, sizeof(gTheme.shadow), gTheme.shadow);
        get_json_string(json, "border_color", gTheme.border_color, sizeof(gTheme.border_color), gTheme.border_color);
        get_json_string(json, "crit_color", gTheme.crit_color, sizeof(gTheme.crit_color), gTheme.crit_color);
        get_json_string(json, "accent_color", gTheme.accent_color, sizeof(gTheme.accent_color), gTheme.accent_color);
        get_json_string(json, "muted_color", gTheme.muted_color, sizeof(gTheme.muted_color), gTheme.muted_color);

        load_rgb_list(json, "logo_grad", gTheme.logo_grad, 5);

        cJSON* pl = cJSON_GetObjectItemCaseSensitive(json, "planet");
        if (pl && cJSON_IsObject(pl)) {
            gTheme.planet_enabled = get_json_int(pl, "enabled", gTheme.planet_enabled);
            gTheme.planet_ring_enabled = get_json_int(pl, "ring_enabled", gTheme.planet_ring_enabled);
            cJSON* tilt = cJSON_GetObjectItemCaseSensitive(pl, "ring_tilt");
            if (tilt && cJSON_IsNumber(tilt)) gTheme.planet_ring_tilt = (float)tilt->valuedouble;
            cJSON* bands = cJSON_GetObjectItemCaseSensitive(pl, "bands");
            if (bands && cJSON_IsNumber(bands)) gTheme.planet_bands = (float)bands->valuedouble;
            load_rgb_list(pl, "palette", gTheme.planet_rgb, 6);
            load_rgb_list(pl, "ring_palette", gTheme.ring_rgb, 3);
        }
        cJSON_Delete(json);
    }
}

void load_lore_data(void) {
    memset(&gLore, 0, sizeof(gLore));
    snprintf(gLore.title_banner, sizeof(gLore.title_banner), "K E N O P O R O S");
    snprintf(gLore.title_subtitle, sizeof(gLore.title_subtitle), "CHARTER COMMAND");
    snprintf(gLore.briefing_header, sizeof(gLore.briefing_header), "I N I T I A L I Z I N G   C H A R T E R");

    gLore.briefing_page_count = 5;
    gLore.briefing_line_counts[0] = 5;
    snprintf(gLore.briefing_pages[0][0], 160, "THE CHARTER & THE AUDIT");
    snprintf(gLore.briefing_pages[0][1], 160, "- You command an independent frontier charter operating out of an encampment on the planet.");
    snprintf(gLore.briefing_pages[0][2], 160, "- Draft indentures, equip them, and sweep Outland sectors for salvage and credits.");
    snprintf(gLore.briefing_pages[0][3], 160, "- Every four runs, the Panopticon collects your Audit Quota in credits.");
    snprintf(gLore.briefing_pages[0][4], 160, "- Defaulting triggers hostile liquidation, while buying out the sector wins sovereignty.");

    gLore.briefing_line_counts[1] = 5;
    snprintf(gLore.briefing_pages[1][0], 160, "COMBAT, RANKS & MOMENTUM");
    snprintf(gLore.briefing_pages[1][1], 160, "- Unit Speed determines turn order, and every skill requires valid launch and target ranks.");
    snprintf(gLore.briefing_pages[1][2], 160, "- Highlight any skill in combat to inspect its live range, hit chance, and damage.");
    snprintf(gLore.briefing_pages[1][3], 160, "- Spend squad Momentum on an Overclock Surge to gain an extra action and remove 10 Dread.");
    snprintf(gLore.briefing_pages[1][4], 160, "- Scoring a kill during an Overclocked turn refunds Momentum to keep your assault rolling.");

    gLore.briefing_line_counts[2] = 5;
    snprintf(gLore.briefing_pages[2][0], 160, "DREAD, DEATH-RATTLE & BONDS");
    snprintf(gLore.briefing_pages[2][1], 160,
             "- At 100 Dread, an indenture faces a Reckoning and either becomes Exalted or faces Spiritual Collapse.");
    snprintf(gLore.briefing_pages[2][2], 160, "- Reaching 200 Dread causes a fatal Soul Break, while negative Dread grants crit-boosting Fervor.");
    snprintf(gLore.briefing_pages[2][3], 160, "- Dropping to 0 HP puts a hero on Death-Rattle, where surviving blows can leave permanent injuries.");
    snprintf(gLore.briefing_pages[2][4], 160, "- Replace scars with Grafts or Canonize them for power, and pair Bonded allies for +15% damage.");

    gLore.briefing_line_counts[3] = 5;
    snprintf(gLore.briefing_pages[3][0], 160, "OUTLANDS, INTEL & RELICS");
    snprintf(gLore.briefing_pages[3][1], 160, "- Expeditions move node by node through Combat, Hazards, Oddities, and Camp sites.");
    snprintf(gLore.briefing_pages[3][2], 160, "- Combat victories and Telemetry-leeching strikes compile into Classified Intel at 100/100.");
    snprintf(gLore.briefing_pages[3][3], 160, "- Spend Intel on Monastic Guild Drills, safe Oddity scans, Relic decryption, and Bourse scandals.");
    snprintf(gLore.briefing_pages[3][4], 160, "- Equipped Reliquaries Awaken or Corrupt over time, but Holy and Unholy relics repel each other.");

    gLore.briefing_line_counts[4] = 5;
    snprintf(gLore.briefing_pages[4][0], 160, "THE BOURSE, OUTPOSTS & PERIMETER");
    snprintf(gLore.briefing_pages[4][1], 160, "- Buy Merchant Guild shares for steady dividends, tariff immunity, and roster-wide Patents.");
    snprintf(gLore.briefing_pages[4][2], 160, "- Short rival houses with Wind-Sales, then crash their stock through Sabotage contracts.");
    snprintf(gLore.briefing_pages[4][3], 160,
             "- Fortify your encampment with Outposts, but stay within your Reactor MW capacity or suffer accuracy penalties.");
    snprintf(gLore.briefing_pages[4][4], 160, "- Sweep the Factorium Perimeter regularly, because unchecked Threat triggers costly depot raids.");

    gLore.tome_line_count = 8;
    snprintf(gLore.tome_lines[0], 160, "- SPEED & RANKS: Speed sets turn order; skills require valid launch/target ranks.");
    snprintf(gLore.tome_lines[1], 160, "- MOMENTUM & OVERCLOCK: Spend Momentum in combat for +1 Action and -10 Dread.");
    snprintf(
        gLore.tome_lines[2], 160,
        "- DREAD & RECKONING: At 100 Dread, indentures face a Reckoning and become Exalted or face Spiritual Collapse; 200 triggers a Soul Break.");
    snprintf(gLore.tome_lines[3], 160, "- GUILD DRILLS: Train permanent doctrines per hero (Apprentice -> Journeyman -> Master).");
    snprintf(gLore.tome_lines[4], 160, "- BOURSE & PATENTS: Shares pay fixed dividends and unlock roster-wide Guild Patents.");
    snprintf(gLore.tome_lines[5], 160,
             "- WIND-SALES & INTEL: Short stocks with Wind-Sales and spend Intel for doctrines, scans of oddities, and more.");
    snprintf(gLore.tome_lines[6], 160, "- PERIMETER DEFENSE: Sweep the Factorium Perimeter regularly; high Threat triggers depot raids.");
    snprintf(gLore.tome_lines[7], 160, "- PANOPTICON AUDIT: Pay the quota each cycle, or buy out the sector to seize sovereignty.");

    char files[MAX_MOD_FILES][256];
    int fcount = collect_mod_files("data/lore.json", "lore.json", files, MAX_MOD_FILES);
    for (int f = 0; f < fcount; f++) {
        char* buf = read_file_to_buffer(files[f]);
        if (!buf) continue;
        cJSON* json = cJSON_Parse(buf);
        free(buf);
        if (!json) continue;

        get_json_string(json, "title_banner", gLore.title_banner, sizeof(gLore.title_banner), gLore.title_banner);
        get_json_string(json, "title_subtitle", gLore.title_subtitle, sizeof(gLore.title_subtitle), gLore.title_subtitle);
        get_json_string(json, "briefing_header", gLore.briefing_header, sizeof(gLore.briefing_header), gLore.briefing_header);

        cJSON* bp = get_json_array(json, "briefing_pages");
        if (bp) {
            int pc = 0;
            cJSON* page;
            cJSON_ArrayForEach(page, bp) {
                if (pc >= MAX_BRIEFING_PAGES || !cJSON_IsArray(page)) break;
                int lc = 0;
                cJSON* line;
                cJSON_ArrayForEach(line, page) {
                    if (lc >= MAX_BRIEFING_LINES) break;
                    if (cJSON_IsString(line) && line->valuestring) {
                        snprintf(gLore.briefing_pages[pc][lc++], 160, "%s", line->valuestring);
                    }
                }
                gLore.briefing_line_counts[pc++] = lc;
            }
            if (pc > 0) gLore.briefing_page_count = pc;
        }

        cJSON* tl = get_json_array(json, "tome_lines");
        if (tl) {
            int tc = 0;
            cJSON* line;
            cJSON_ArrayForEach(line, tl) {
                if (tc >= MAX_TOME_LINES) break;
                if (cJSON_IsString(line) && line->valuestring) {
                    snprintf(gLore.tome_lines[tc++], 160, "%s", line->valuestring);
                }
            }
            if (tc > 0) gLore.tome_line_count = tc;
        }
        cJSON_Delete(json);
    }
}

void load_encounter_data(void) {
    loaded_encounter_count = 0;
    char files[MAX_MOD_FILES][256];
    int fcount = collect_mod_files("data/encounters.json", "encounters.json", files, MAX_MOD_FILES);
    for (int f = 0; f < fcount; f++) {
        char* buf = read_file_to_buffer(files[f]);
        if (!buf) continue;
        cJSON* json = cJSON_Parse(buf);
        free(buf);
        if (!json) continue;
        cJSON* arr = get_json_array(json, "encounters");
        if (!arr) {
            cJSON_Delete(json);
            continue;
        }
        cJSON* item;
        cJSON_ArrayForEach(item, arr) {
            int id = get_json_int(item, "id", -1);
            if (id <= 0) continue;
            int target = -1;
            for (int k = 0; k < loaded_encounter_count; k++) {
                if (encounters[k].id == id) {
                    target = k;
                    break;
                }
            }
            if (target == -1) {
                if (loaded_encounter_count >= MAX_ENCOUNTERS) continue;
                target = loaded_encounter_count++;
            }
            EncounterDef* e = &encounters[target];
            e->id = id;
            get_json_string(item, "name", e->name, sizeof(e->name), "Authored Squad");
            e->tier = get_json_int(item, "tier", 0);
            e->location_id = get_json_int(item, "location_id", 0);
            e->is_boss = get_json_int(item, "is_boss", 0);
            e->weight = get_json_int(item, "weight", 10);
            e->slot_count = 0;
            cJSON* sl = get_json_array(item, "slots");
            if (sl) {
                cJSON* s_node;
                cJSON_ArrayForEach(s_node, sl) {
                    if (e->slot_count < MAX_COMBAT_SLOTS && cJSON_IsNumber(s_node)) {
                        e->slots[e->slot_count++] = s_node->valueint;
                    }
                }
            }
        }
        cJSON_Delete(json);
    }
}