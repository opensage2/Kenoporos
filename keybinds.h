#ifndef KEYBINDS_H
#define KEYBINDS_H

#include <stdbool.h>

typedef enum {
    SCOPE_GLOBAL     = 1 << 0,
    SCOPE_SAVE_SLOTS = 1 << 1,
    SCOPE_HQ_MAIN    = 1 << 2,
    SCOPE_ROSTER     = 1 << 3,
    SCOPE_DEPOT      = 1 << 4,
    SCOPE_TRANSFER   = 1 << 5,
    SCOPE_VAULT      = 1 << 6,
    SCOPE_COMBAT     = 1 << 7
} KeyScope;

typedef enum {
    KB_UP = 0,
    KB_DOWN,
    KB_LEFT,
    KB_RIGHT,
    KB_STEP_LEFT,
    KB_STEP_RIGHT,
    KB_BIG_LEFT,
    KB_BIG_RIGHT,
    KB_MAX_LEFT,
    KB_MAX_RIGHT,
    KB_VIEW_CYCLE,
    KB_HOT_RELOAD,
    KB_HQ_TRADE,
    KB_HQ_HEAL,
    KB_HQ_EMBARK,
    KB_ROSTER_CLEAR,
    KB_DISMISS_BURN,
    KB_RENAME,
    KB_UNEQUIP_ALL,
    KB_MANIFEST_SAVE,
    KB_MANIFEST_LOAD,
    KB_COMBAT_PASS,
    KB_COMBAT_MOVE,
    KB_COMBAT_INSPECT,
    KB_COMBAT_LOG,
    KB_COMBAT_OVERCLOCK,
    KB_COUNT
} KeyAction;

typedef struct {
    const char* json_key;
    const char* category;
    const char* display_name;
    unsigned int scope;
    char default_key;
    char current_key;
} KeybindEntry;

extern KeybindEntry gKeybinds[KB_COUNT];

void kb_reset_all(void);
void kb_reset_action(KeyAction act);
void load_keybinds(void);
void save_user_keybinds(void);

bool kb_matches(int raw_key, KeyAction act);
const char* kb_label(KeyAction act);

// Returns conflicting KeyAction index if a same-scope key was swapped, or -1 if no conflict.
int kb_set_binding(KeyAction act, char new_key);

#endif