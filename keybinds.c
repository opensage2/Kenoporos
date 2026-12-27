#include "keybinds.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"
#include "ecs_globals.h"
#include "ecs_loaders.h"

KeybindEntry gKeybinds[KB_COUNT] = {[KB_UP] = {"up", "GLOBAL", "Move Up", SCOPE_GLOBAL, 'w', 'w'},
                                    [KB_DOWN] = {"down", "GLOBAL", "Move Down", SCOPE_GLOBAL, 's', 's'},
                                    [KB_LEFT] = {"left", "GLOBAL", "Move Left / -1", SCOPE_GLOBAL, 'a', 'a'},
                                    [KB_RIGHT] = {"right", "GLOBAL", "Move Right / +1", SCOPE_GLOBAL, 'd', 'd'},
                                    [KB_STEP_LEFT] = {"step_left", "GLOBAL", "Step Left (-10)", SCOPE_DEPOT | SCOPE_TRANSFER, 'q', 'q'},
                                    [KB_STEP_RIGHT] = {"step_right", "GLOBAL", "Step Right (+10)", SCOPE_DEPOT | SCOPE_TRANSFER, 'e', 'e'},
                                    [KB_BIG_LEFT] = {"big_left", "GLOBAL", "Bulk Left (-100)", SCOPE_TRANSFER, 'z', 'z'},
                                    [KB_BIG_RIGHT] = {"big_right", "GLOBAL", "Bulk Right (+100)", SCOPE_TRANSFER, 'c', 'c'},
                                    [KB_MAX_LEFT] = {"max_left", "GLOBAL", "Transfer Max Left", SCOPE_TRANSFER, 'v', 'v'},
                                    [KB_MAX_RIGHT] = {"max_right", "GLOBAL", "Transfer Max Right", SCOPE_TRANSFER, 'f', 'f'},
                                    [KB_VIEW_CYCLE] = {"view_cycle", "GLOBAL", "Cycle View / Hero", SCOPE_ROSTER | SCOPE_VAULT, '\t', '\t'},
                                    [KB_HOT_RELOAD] = {"hot_reload", "GLOBAL", "Hot-Reload Engine", SCOPE_GLOBAL, 'r', 'r'},
                                    [KB_HQ_TRADE] = {"hq_trade", "HQ", "HQ: Trade", SCOPE_HQ_MAIN, 't', 't'},
                                    [KB_HQ_HEAL] = {"hq_heal", "HQ", "HQ: Medicae Heal", SCOPE_HQ_MAIN, 'h', 'h'},
                                    [KB_HQ_EMBARK] = {"hq_embark", "HQ", "HQ: Embark", SCOPE_HQ_MAIN, 'e', 'e'},
                                    [KB_ROSTER_CLEAR] = {"roster_clear", "HQ", "Roster: Clear Squad", SCOPE_ROSTER, 'c', 'c'},
                                    [KB_DISMISS_BURN] = {"dismiss_burn", "HQ", "Dismiss / Burn Save", SCOPE_ROSTER | SCOPE_SAVE_SLOTS, 'x', 'x'},
                                    [KB_RENAME] = {"rename", "HQ", "Save: Rename", SCOPE_SAVE_SLOTS, 'n', 'n'},
                                    [KB_UNEQUIP_ALL] = {"unequip_all", "HQ", "Vault: Unequip All", SCOPE_VAULT, 'u', 'u'},
                                    [KB_MANIFEST_SAVE] = {"manifest_save", "HQ", "Depot: Save Manifest", SCOPE_DEPOT, 'm', 'm'},
                                    [KB_MANIFEST_LOAD] = {"manifest_load", "HQ", "Depot: Load Manifest", SCOPE_DEPOT, 'l', 'l'},
                                    [KB_COMBAT_PASS] = {"combat_pass", "COMBAT", "Combat: Pass Turn", SCOPE_COMBAT, 'p', 'p'},
                                    [KB_COMBAT_MOVE] = {"combat_move", "COMBAT", "Combat: Reposition", SCOPE_COMBAT, 'm', 'm'},
                                    [KB_COMBAT_INSPECT] = {"combat_inspect", "COMBAT", "Combat: Inspect", SCOPE_COMBAT, 'i', 'i'},
                                    [KB_COMBAT_LOG] = {"combat_log", "COMBAT", "Combat: Log", SCOPE_COMBAT, 'l', 'l'},
                                    [KB_COMBAT_OVERCLOCK] = {"combat_overclock", "COMBAT", "Combat: Overclock", SCOPE_COMBAT, 'o', 'o'}};

static char parse_key_string(const char* s) {
    if (!s || s[0] == '\0') return 0;
    if (strcmp(s, "tab") == 0 || strcmp(s, "TAB") == 0) return '\t';
    if (s[1] == '\0' && (unsigned char)s[0] >= 33 && (unsigned char)s[0] <= 126) {
        return (char)tolower((unsigned char)s[0]);
    }
    return 0;
}

static void format_key_json(char k, char* out, size_t max_len) {
    if (k == '\t') {
        snprintf(out, max_len, "tab");
    } else {
        snprintf(out, max_len, "%c", (char)tolower((unsigned char)k));
    }
}

static void apply_keybind_file(const char* path) {
    char* buf = read_file_to_buffer(path);
    if (!buf) return;
    cJSON* root = cJSON_Parse(buf);
    free(buf);
    if (!root) return;

    for (int i = 0; i < KB_COUNT; i++) {
        cJSON* node = cJSON_GetObjectItemCaseSensitive(root, gKeybinds[i].json_key);
        if (node && cJSON_IsString(node) && node->valuestring) {
            char parsed = parse_key_string(node->valuestring);
            if (parsed != 0 && !(parsed >= '0' && parsed <= '9')) {
                gKeybinds[i].current_key = parsed;
            }
        }
    }
    cJSON_Delete(root);
}

void kb_reset_all(void) {
    for (int i = 0; i < KB_COUNT; i++) {
        gKeybinds[i].current_key = gKeybinds[i].default_key;
    }
}

void kb_reset_action(KeyAction act) {
    if (act < 0 || act >= KB_COUNT) return;
    gKeybinds[act].current_key = gKeybinds[act].default_key;
}

void load_keybinds(void) {
    kb_reset_all();

    char files[MAX_MOD_FILES][256];
    int fcount = collect_mod_files("data/keybinds.json", "keybinds.json", files, MAX_MOD_FILES);
    for (int f = 0; f < fcount; f++) {
        apply_keybind_file(files[f]);
    }

    char user_path[256];
    get_opensage_path(user_path, sizeof(user_path), "Kenoporos", "keybinds.json");
    apply_keybind_file(user_path);
}

void save_user_keybinds(void) {
    cJSON* root = cJSON_CreateObject();
    if (!root) return;

    for (int i = 0; i < KB_COUNT; i++) {
        char val[8];
        format_key_json(gKeybinds[i].current_key, val, sizeof(val));
        cJSON_AddStringToObject(root, gKeybinds[i].json_key, val);
    }

    char* out = cJSON_Print(root);
    char user_path[256];
    get_opensage_path(user_path, sizeof(user_path), "Kenoporos", "keybinds.json");
    FILE* fp = fopen(user_path, "w");
    if (fp) {
        fputs(out, fp);
        fclose(fp);
    }
    free(out);
    cJSON_Delete(root);
}

bool kb_matches(int raw_key, KeyAction act) {
    if (act < 0 || act >= KB_COUNT) return false;
    char target = gKeybinds[act].current_key;
    if (target == '\t') return raw_key == '\t';
    if (raw_key < 32 || raw_key > 126) return false;
    return tolower((unsigned char)raw_key) == tolower((unsigned char)target);
}

const char* kb_label(KeyAction act) {
    static char ring[16][8];
    static int ring_idx = 0;
    char* slot = ring[ring_idx];
    ring_idx = (ring_idx + 1) % 16;

    if (act < 0 || act >= KB_COUNT) {
        snprintf(slot, 8, "?");
        return slot;
    }
    char k = gKeybinds[act].current_key;
    if (k == '\t') {
        snprintf(slot, 8, "Tab");
    } else {
        snprintf(slot, 8, "%c", (char)toupper((unsigned char)k));
    }
    return slot;
}

static bool scopes_collide(unsigned int a, unsigned int b) {
    if ((a & SCOPE_GLOBAL) || (b & SCOPE_GLOBAL)) return true;
    return (a & b) != 0;
}

int kb_set_binding(KeyAction act, char new_key) {
    if (act < 0 || act >= KB_COUNT) return -1;
    char norm = (new_key == '\t') ? '\t' : (char)tolower((unsigned char)new_key);
    char old_key = gKeybinds[act].current_key;
    if (old_key == norm) return -1;

    int swapped_with = -1;
    for (int i = 0; i < KB_COUNT; i++) {
        if (i == (int)act) continue;
        if (gKeybinds[i].current_key == norm && scopes_collide(gKeybinds[i].scope, gKeybinds[act].scope)) {
            gKeybinds[i].current_key = old_key;
            swapped_with = i;
            break;
        }
    }
    gKeybinds[act].current_key = norm;
    return swapped_with;
}