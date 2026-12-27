#include "esc_menu.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

#include "audio_engine.h"
#include "ecs_globals.h"
#include "keybinds.h"

#define ESC_OPTION_COUNT 7
#define KB_VISIBLE_ROWS 10
#define PL_VISIBLE_TRACKS 8
#define GP_OPTION_COUNT 8

void esc_menu_init(EscMenu* menu) {
    menu->is_open = false;
    menu->cursor = 0;
    menu->is_muted = false;
    menu->page = ESC_PAGE_MAIN;
    menu->awaiting_key = false;
    menu->kb_cursor = 0;
    menu->kb_scroll = 0;
    menu->sub_cursor = 0;
    menu->sub_scroll = 0;
    menu->kb_status[0] = '\0';
}

static void sync_scroll(int cursor, int* scroll, int vis_rows) {
    if (cursor < *scroll)
        *scroll = cursor;
    else if (cursor >= *scroll + vis_rows)
        *scroll = cursor - vis_rows + 1;
}

static void adjust_gameplay_rule(int row, int dir) {
    static const float speeds[5] = {0.25f, 0.5f, 1.0f, 1.5f, 2.0f};
    switch (row) {
        case 0: {
            int cur = 2;
            for (int i = 0; i < 5; i++) {
                if (gRules.terminal_speed_mult <= speeds[i] + 0.05f) {
                    cur = i;
                    break;
                }
            }
            cur = (cur + dir + 5) % 5;
            gRules.terminal_speed_mult = speeds[cur];
            break;
        }
        case 1:
            gRules.stress_enemy_hit += dir;
            if (gRules.stress_enemy_hit < 0) gRules.stress_enemy_hit = 0;
            if (gRules.stress_enemy_hit > 25) gRules.stress_enemy_hit = 25;
            break;
        case 2:
            gRules.stress_crit_received += dir;
            if (gRules.stress_crit_received < 0) gRules.stress_crit_received = 0;
            if (gRules.stress_crit_received > 30) gRules.stress_crit_received = 30;
            break;
        case 3:
            gRules.mutilation_chance_pct += dir * 5;
            if (gRules.mutilation_chance_pct < 0) gRules.mutilation_chance_pct = 0;
            if (gRules.mutilation_chance_pct > 100) gRules.mutilation_chance_pct = 100;
            break;
        case 4:
            gRules.retreat_chance_pct += dir * 5;
            if (gRules.retreat_chance_pct < 20) gRules.retreat_chance_pct = 20;
            if (gRules.retreat_chance_pct > 100) gRules.retreat_chance_pct = 100;
            break;
        case 5:
            gRules.feature_audit = !gRules.feature_audit;
            break;
        case 6:
            gRules.audit_growth_pct += dir * 5;
            if (gRules.audit_growth_pct < 0) gRules.audit_growth_pct = 0;
            if (gRules.audit_growth_pct > 100) gRules.audit_growth_pct = 100;
            break;
        case 7:
            gRules.power_enabled = !gRules.power_enabled;
            break;
    }
}

static EscMenuAction esc_menu_handle_key_inner(EscMenu* menu, int key) {
    if (!menu->is_open) {
        if (key == 27) {
            menu->is_open = true;
            menu->cursor = 0;
            menu->page = ESC_PAGE_MAIN;
            menu->awaiting_key = false;
            menu->kb_status[0] = '\0';
        }
        return ESC_ACTION_NONE;
    }

    if (menu->page == ESC_PAGE_KEYBINDS) {
        int total_rows = KB_COUNT + 1;
        if (menu->awaiting_key) {
            if (key == 27) {
                menu->awaiting_key = false;
                snprintf(menu->kb_status, sizeof(menu->kb_status), "Rebind cancelled.");
                return ESC_ACTION_NONE;
            }
            bool valid = (key == '\t') || (key >= 33 && key <= 126 && !(key >= '0' && key <= '9'));
            if (!valid) {
                snprintf(menu->kb_status, sizeof(menu->kb_status), "Reserved key (arrows/0-9/Enter/Space).");
                return ESC_ACTION_NONE;
            }
            int swapped = kb_set_binding((KeyAction)menu->kb_cursor, (char)key);
            save_user_keybinds();
            menu->awaiting_key = false;
            if (swapped >= 0)
                snprintf(menu->kb_status, sizeof(menu->kb_status), "Swapped with %s.", gKeybinds[swapped].display_name);
            else
                snprintf(menu->kb_status, sizeof(menu->kb_status), "Saved to keybinds.json.");
            return ESC_ACTION_NONE;
        }
        if (key == 27) {
            menu->page = ESC_PAGE_MAIN;
            menu->kb_status[0] = '\0';
            return ESC_ACTION_NONE;
        }
        if (key == ESC_KEY_UP || kb_matches(key, KB_UP)) {
            menu->kb_cursor = (menu->kb_cursor + total_rows - 1) % total_rows;
            sync_scroll(menu->kb_cursor, &menu->kb_scroll, KB_VISIBLE_ROWS);
            menu->kb_status[0] = '\0';
        } else if (key == ESC_KEY_DOWN || kb_matches(key, KB_DOWN)) {
            menu->kb_cursor = (menu->kb_cursor + 1) % total_rows;
            sync_scroll(menu->kb_cursor, &menu->kb_scroll, KB_VISIBLE_ROWS);
            menu->kb_status[0] = '\0';
        } else if ((key == 8 || key == 127) && menu->kb_cursor < KB_COUNT) {
            kb_reset_action((KeyAction)menu->kb_cursor);
            save_user_keybinds();
            snprintf(menu->kb_status, sizeof(menu->kb_status), "Reset to default [%s].", kb_label((KeyAction)menu->kb_cursor));
        } else if (key == '\n' || key == '\r' || key == ' ') {
            if (menu->kb_cursor == KB_COUNT) {
                kb_reset_all();
                save_user_keybinds();
                snprintf(menu->kb_status, sizeof(menu->kb_status), "All bindings reset to defaults.");
            } else {
                menu->awaiting_key = true;
                snprintf(menu->kb_status, sizeof(menu->kb_status), "Press new key (Esc to cancel)...");
            }
        }
        return ESC_ACTION_NONE;
    }

    if (menu->page == ESC_PAGE_PLAYLIST) {
        int tcount = audio_get_track_count();
        int total_rows = 2 + tcount;
        if (key == 27) {
            menu->page = ESC_PAGE_MAIN;
            return ESC_ACTION_NONE;
        }
        if (key == ESC_KEY_UP || kb_matches(key, KB_UP)) {
            menu->sub_cursor = (menu->sub_cursor + total_rows - 1) % total_rows;
            if (menu->sub_cursor >= 2) sync_scroll(menu->sub_cursor - 2, &menu->sub_scroll, PL_VISIBLE_TRACKS);
        } else if (key == ESC_KEY_DOWN || kb_matches(key, KB_DOWN)) {
            menu->sub_cursor = (menu->sub_cursor + 1) % total_rows;
            if (menu->sub_cursor >= 2) sync_scroll(menu->sub_cursor - 2, &menu->sub_scroll, PL_VISIBLE_TRACKS);
        } else if (key == ESC_KEY_LEFT || kb_matches(key, KB_LEFT)) {
            if (menu->sub_cursor == 0) {
                menu->is_muted = !menu->is_muted;
                return ESC_ACTION_TOGGLE_MUTE;
            } else if (menu->sub_cursor == 1) {
                gRules.bgm_volume = (gRules.bgm_volume >= 8) ? (gRules.bgm_volume - 8) : 0;
                audio_apply_volume();
            }
        } else if (key == ESC_KEY_RIGHT || kb_matches(key, KB_RIGHT)) {
            if (menu->sub_cursor == 0) {
                menu->is_muted = !menu->is_muted;
                return ESC_ACTION_TOGGLE_MUTE;
            } else if (menu->sub_cursor == 1) {
                gRules.bgm_volume = (gRules.bgm_volume <= 120) ? (gRules.bgm_volume + 8) : 128;
                audio_apply_volume();
            }
        } else if (key == 'p' || key == 'P') {
            if (menu->sub_cursor >= 2) audio_play_track(menu->sub_cursor - 2);
        } else if (key == 'n' || key == 'N') {
            audio_next_track();
        } else if (key == '\n' || key == '\r') {
            if (menu->sub_cursor == 0) {
                menu->is_muted = !menu->is_muted;
                return ESC_ACTION_TOGGLE_MUTE;
            } else if (menu->sub_cursor >= 2) {
                audio_play_track(menu->sub_cursor - 2);
            }
        } else if (key == ' ') {
            if (menu->sub_cursor == 0) {
                menu->is_muted = !menu->is_muted;
                return ESC_ACTION_TOGGLE_MUTE;
            } else if (menu->sub_cursor >= 2) {
                audio_toggle_track(menu->sub_cursor - 2);
            }
        }
        return ESC_ACTION_NONE;
    }

    if (menu->page == ESC_PAGE_GAMEPLAY) {
        if (key == 27) {
            menu->page = ESC_PAGE_MAIN;
            return ESC_ACTION_NONE;
        }
        if (key == ESC_KEY_UP || kb_matches(key, KB_UP)) {
            menu->sub_cursor = (menu->sub_cursor + GP_OPTION_COUNT - 1) % GP_OPTION_COUNT;
        } else if (key == ESC_KEY_DOWN || kb_matches(key, KB_DOWN)) {
            menu->sub_cursor = (menu->sub_cursor + 1) % GP_OPTION_COUNT;
        } else if (key == ESC_KEY_LEFT || kb_matches(key, KB_LEFT)) {
            adjust_gameplay_rule(menu->sub_cursor, -1);
        } else if (key == ESC_KEY_RIGHT || kb_matches(key, KB_RIGHT) || key == '\n' || key == '\r' || key == ' ') {
            adjust_gameplay_rule(menu->sub_cursor, 1);
        }
        return ESC_ACTION_NONE;
    }
    if (key == 27) {
        menu->is_open = false;
        menu->cursor = 0;
        return ESC_ACTION_RESUME;
    }
    if (key == ESC_KEY_UP || kb_matches(key, KB_UP)) {
        menu->cursor = (menu->cursor + ESC_OPTION_COUNT - 1) % ESC_OPTION_COUNT;
    } else if (key == ESC_KEY_DOWN || kb_matches(key, KB_DOWN)) {
        menu->cursor = (menu->cursor + 1) % ESC_OPTION_COUNT;
    } else if (key == '\n' || key == '\r' || key == ' ') {
        switch (menu->cursor) {
            case 0:
                menu->is_open = false;
                return ESC_ACTION_RESUME;
            case 1:
                menu->page = ESC_PAGE_PLAYLIST;
                menu->sub_cursor = 0;
                menu->sub_scroll = 0;
                return ESC_ACTION_NONE;
            case 2:
                menu->page = ESC_PAGE_GAMEPLAY;
                menu->sub_cursor = 0;
                return ESC_ACTION_NONE;
            case 3:
                menu->page = ESC_PAGE_KEYBINDS;
                menu->awaiting_key = false;
                menu->kb_cursor = 0;
                menu->kb_scroll = 0;
                menu->kb_status[0] = '\0';
                return ESC_ACTION_NONE;
            case 4:
                menu->is_open = false;
                return ESC_ACTION_HOT_RELOAD;
            case 5:
                menu->is_open = false;
                return ESC_ACTION_MAIN_MENU;
            case 6:
                menu->is_open = false;
                return ESC_ACTION_QUIT_DESKTOP;
        }
    }
    return ESC_ACTION_NONE;
}

EscMenuAction esc_menu_handle_key(EscMenu* menu, int key) {
    bool was_open = menu->is_open;
    int prev_c = menu->cursor, prev_sub = menu->sub_cursor, prev_kb = menu->kb_cursor;
    EscMenuPage prev_page = menu->page;

    EscMenuAction act = esc_menu_handle_key_inner(menu, key);

    if (key == 27 && was_open) {
        audio_play_sfx("ui_cancel");
    } else if (menu->cursor != prev_c || menu->sub_cursor != prev_sub || menu->kb_cursor != prev_kb) {
        audio_play_sfx("ui_move");
    } else if (menu->is_open != was_open || menu->page != prev_page || key == '\n' || key == '\r' || key == ' ' || key == ESC_KEY_LEFT ||
               key == ESC_KEY_RIGHT || kb_matches(key, KB_LEFT) || kb_matches(key, KB_RIGHT)) {
        audio_play_sfx("ui_confirm");
    }
    return act;
}

void esc_menu_render(const EscMenu* menu, int term_w, int term_h) {
    if (!menu->is_open) return;

    const char* hi_gold = "\033[48;2;45;36;22m\033[38;2;255;215;115m";
    const char* hi_red = "\033[48;2;55;20;20m\033[38;2;255;120;110m";
    const char* fg_norm = "\033[38;2;215;210;200m";
    const char* fg_red = "\033[38;2;185;115;110m";

    if (menu->page == ESC_PAGE_KEYBINDS) {
        int total_rows = KB_COUNT + 1;
        int box_w = 54, box_h = KB_VISIBLE_ROWS + 5;
        int start_x = (term_w - box_w) / 2, start_y = (term_h - box_h) / 2;
        if (start_x < 1) start_x = 1;
        if (start_y < 1) start_y = 1;

        draw_overlay_box(start_x, start_y, box_w, box_h, T("esc_keybinds_title", "KEYBINDINGS"), false);
        const char* status = menu->kb_status[0] ? menu->kb_status : T("esc_kb_prompt", "Select an action and press Enter to rebind.");
        printf("\033[%d;%dH%s%-50.50s\033[0m", start_y + 1, start_x + 2, menu->kb_status[0] ? gTheme.accent_color : gTheme.muted_color, status);

        for (int row = 0; row < KB_VISIBLE_ROWS; row++) {
            int idx = menu->kb_scroll + row;
            if (idx >= total_rows) continue;
            printf("\033[%d;%dH", start_y + 2 + row, start_x + 2);
            if (idx == KB_COUNT) {
                const char* reset_lbl = T("esc_kb_reset_all", "Reset All to Defaults");
                printf("%s %s %-46.46s \033[0m", (idx == menu->kb_cursor) ? hi_red : fg_red, (idx == menu->kb_cursor) ? "▸" : " ", reset_lbl);
            } else {
                const char* key_txt = (idx == menu->kb_cursor && menu->awaiting_key) ? T("esc_kb_press", "PRESS KEY") : kb_label((KeyAction)idx);
                char line[64];
                snprintf(line, sizeof(line), "[%-6s] %-25.25s [%9s]", gKeybinds[idx].category, gKeybinds[idx].display_name, key_txt);
                printf("%s %s %-46.46s \033[0m", (idx == menu->kb_cursor) ? hi_gold : fg_norm, (idx == menu->kb_cursor) ? "▸" : " ", line);
            }
        }
        printf("\033[%d;%dH%s%-50.50s\033[0m", start_y + 3 + KB_VISIBLE_ROWS, start_x + 2, gTheme.muted_color,
               T("esc_kb_footer", "[Enter] Rebind  [Bksp] Reset   [Esc] Back"));
        return;
    }

    if (menu->page == ESC_PAGE_PLAYLIST) {
        int tcount = audio_get_track_count();
        int vis = (tcount < PL_VISIBLE_TRACKS) ? tcount : PL_VISIBLE_TRACKS;
        int box_w = 70, box_h = 8 + vis;
        int start_x = (term_w - box_w) / 2, start_y = (term_h - box_h) / 2;
        if (start_x < 1) start_x = 1;
        if (start_y < 1) start_y = 1;

        draw_overlay_box(start_x, start_y, box_w, box_h, "MUSIC & PLAYLIST", false);
        printf("\033[%d;%dH%sNow Playing: %s%-53.53s\033[0m", start_y + 1, start_x + 2, gTheme.muted_color, gTheme.accent_color,
               menu->is_muted ? "[MUTED]" : audio_get_now_playing());

        char line[96];
        snprintf(line, sizeof(line), "Master Audio                                   %s", menu->is_muted ? "[ MUTED ]" : "[  ON   ]");
        printf("\033[%d;%dH%s %s %-56.56s \033[0m", start_y + 3, start_x + 2, (menu->sub_cursor == 0) ? hi_gold : fg_norm,
               (menu->sub_cursor == 0) ? "▸" : " ", line);

        int pct = (gRules.bgm_volume * 100) / 128;
        int bars = (gRules.bgm_volume * 10) / 128;
        char bar_str[16];
        for (int b = 0; b < 10; b++) bar_str[b] = (b < bars) ? '#' : '-';
        bar_str[10] = '\0';
        snprintf(line, sizeof(line), "Music Volume                       ◄ [%s] %3d%% ►", bar_str, pct);
        printf("\033[%d;%dH%s %s %-60.60s \033[0m", start_y + 4, start_x + 2, (menu->sub_cursor == 1) ? hi_gold : fg_norm,
               (menu->sub_cursor == 1) ? "▸" : " ", line);

        printf("\033[%d;%dH%s", start_y + 5, start_x + 2, gTheme.muted_color);
        for (int d = 0; d < box_w - 4; d++) printf("─");
        printf("\033[0m");

        const char* cur_title = audio_get_now_playing();
        for (int r = 0; r < vis; r++) {
            int tidx = menu->sub_scroll + r;
            const AudioTrack* tr = audio_get_track(tidx);
            if (!tr) continue;
            bool is_cur = (strcmp(cur_title, tr->title) == 0);
            bool sel = (menu->sub_cursor == 2 + tidx);
            snprintf(line, sizeof(line), "[%c] %-36.36s [%-7.7s] %s", tr->enabled ? 'X' : ' ', tr->title, tr->context, is_cur ? "<<" : "  ");
            printf("\033[%d;%dH%s %s %-56.56s \033[0m", start_y + 6 + r, start_x + 2, sel ? hi_gold : (tr->enabled ? fg_norm : gTheme.muted_color),
                   sel ? "▸" : " ", line);
        }

        printf("\033[%d;%dH%s%-66.66s\033[0m", start_y + box_h - 2, start_x + 2, gTheme.muted_color,
               "[Enter] Play  [Space] Toggle  [N] Next  [<-/->] Vol  [Esc] Back");
        return;
    }

    if (menu->page == ESC_PAGE_GAMEPLAY) {
        int box_w = 52, box_h = GP_OPTION_COUNT + 5;
        int start_x = (term_w - box_w) / 2, start_y = (term_h - box_h) / 2;
        if (start_x < 1) start_x = 1;
        if (start_y < 1) start_y = 1;

        draw_overlay_box(start_x, start_y, box_w, box_h, T("esc_gameplay_title", "GAMEPLAY"), false);
        printf("\033[%d;%dH%sLive campaign rules (takes effect immediately):\033[0m", start_y + 1, start_x + 2, gTheme.muted_color);

        char rows[GP_OPTION_COUNT][64];
        snprintf(rows[0], 64, "Combat Log Speed          ◄ %4.2fx ►", gRules.terminal_speed_mult);
        snprintf(rows[1], 64, "Enemy Hit Dread           ◄  %3d  ►", gRules.stress_enemy_hit);
        snprintf(rows[2], 64, "Enemy Crit Dread          ◄  %3d  ►", gRules.stress_crit_received);
        snprintf(rows[3], 64, "Mutilation Chance         ◄ %3d%%  ►", gRules.mutilation_chance_pct);
        snprintf(rows[4], 64, "Retreat Success Odds      ◄ %3d%%  ►", gRules.retreat_chance_pct);
        snprintf(rows[5], 64, "Panopticon Audits         ◄  %s  ►", gRules.feature_audit ? "ON " : "OFF");
        snprintf(rows[6], 64, "Audit Escalation          ◄ +%3d%% ►", gRules.audit_growth_pct);
        snprintf(rows[7], 64, "Reactor Overload Penalty  ◄  %s  ►", gRules.power_enabled ? "ON " : "OFF");

        for (int i = 0; i < GP_OPTION_COUNT; i++) {
            bool sel = (i == menu->sub_cursor);
            printf("\033[%d;%dH%s %s %-48.48s \033[0m", start_y + 2 + i, start_x + 2, sel ? hi_gold : fg_norm, sel ? "▸" : " ", rows[i]);
        }
        printf("\033[%d;%dH%s%-48.48s\033[0m", start_y + box_h - 2, start_x + 2, gTheme.muted_color, "[<-/->] Adjust   [Enter] Toggle   [Esc] Back");
        return;
    }

    const char* labels[ESC_OPTION_COUNT] = {
        T("esc_resume", "Resume"),        T("esc_playlist", "Music & Playlist"),        T("esc_gameplay", "Gameplay"),
        T("esc_keybinds", "Keybindings"), T("esc_hotreload", "Hot-Reload Data & Mods"), T("esc_main_menu", "Return to Main Menu"),
        T("esc_quit", "Exit to Desktop"),
    };

    int box_w = 40, box_h = 13;
    int start_x = (term_w - box_w) / 2, start_y = (term_h - box_h) / 2;
    if (start_x < 1) start_x = 1;
    if (start_y < 1) start_y = 1;

    draw_overlay_box(start_x, start_y, box_w, box_h, T("esc_paused", "CHARTER PAUSED"), false);

    for (int i = 0; i < ESC_OPTION_COUNT; i++) {
        int y = start_y + 2 + i + (i >= 5 ? 1 : 0);
        if (i == 5) {
            printf("\033[%d;%dH%s", start_y + 7, start_x + 2, gTheme.muted_color);
            for (int d = 0; d < box_w - 4; d++) printf("─");
            printf("\033[0m");
        }
        printf("\033[%d;%dH", y, start_x + 3);
        bool sel = (i == menu->cursor);
        printf("%s %s %-30.30s \033[0m", sel ? ((i >= 5) ? hi_red : hi_gold) : ((i >= 5) ? fg_red : fg_norm), sel ? "▸" : " ", labels[i]);
    }

    char hint[48];
    snprintf(hint, sizeof(hint), "[%s/%s] Move  [Enter] Pick  [Esc] Back", kb_label(KB_UP), kb_label(KB_DOWN));
    printf("\033[%d;%dH%s%-36.36s\033[0m", start_y + box_h - 2, start_x + 2, gTheme.muted_color, hint);
}