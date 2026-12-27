#ifndef UI_ENGINE_H
#define UI_ENGINE_H

#define CLEAR_SCREEN "\033[2J\033[H"
#define CURSOR_POS "\033[%d;%dH"
#define RESET_COLOR "\033[0m"

typedef struct {
    void (*init_ui)(const char* layout_filepath);
    void (*draw_hq_dashboard)(void);
    int (*prompt_hq_menu)(void);

    void (*log_event)(const char* format, ...);
    void (*draw_combat_grid)(void);
} UIEngine;

extern UIEngine UI;

#endif