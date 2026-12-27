#ifndef ESC_MENU_H
#define ESC_MENU_H

#include <stdbool.h>

#define ESC_KEY_UP -10
#define ESC_KEY_DOWN -11
#define ESC_KEY_LEFT -12
#define ESC_KEY_RIGHT -13

typedef enum {
    ESC_ACTION_NONE = 0,
    ESC_ACTION_RESUME,
    ESC_ACTION_TOGGLE_MUTE,
    ESC_ACTION_HOT_RELOAD,
    ESC_ACTION_MAIN_MENU,
    ESC_ACTION_QUIT_DESKTOP
} EscMenuAction;

typedef enum { ESC_PAGE_MAIN = 0, ESC_PAGE_PLAYLIST, ESC_PAGE_GAMEPLAY, ESC_PAGE_KEYBINDS } EscMenuPage;

typedef struct {
    bool is_open;
    int cursor;
    bool is_muted;
    EscMenuPage page;
    bool awaiting_key;
    int kb_cursor;
    int kb_scroll;
    int sub_cursor;
    int sub_scroll;
    char kb_status[64];
} EscMenu;

void esc_menu_init(EscMenu* menu);
EscMenuAction esc_menu_handle_key(EscMenu* menu, int key);
void esc_menu_render(const EscMenu* menu, int term_w, int term_h);

#endif