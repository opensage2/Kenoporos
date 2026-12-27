#include <ctype.h>
#include <math.h>
#include <signal.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "audio_engine.h"
#include "cJSON.h"
#include "ecs_globals.h"
#include "ecs_loaders.h"
#include "esc_menu.h"
#include "keybinds.h"
#include "state_combat.h"
#include "state_hq.h"
#include "state_nav.h"

static volatile bool g_force_quit = false;
void handle_sigint(int sig) {
    (void)sig;
    g_force_quit = true;
}

#ifdef USE_SDL
#include <SDL2/SDL.h>
#include <SDL2/SDL_image.h>
#include <SDL2/SDL_ttf.h>
#include <SDL_mixer.h>

#include "ui_sdl2.h"
#endif

#ifndef USE_SDL
#ifdef _WIN32
#include <conio.h>
#include <windows.h>
#endif
#endif

#ifdef _WIN32
#include <direct.h>
#define chdir _chdir

#else
#include <fcntl.h>
#include <sys/ioctl.h>
#include <sys/select.h>
#include <termios.h>
#include <unistd.h>

static struct termios orig_termios;
static bool term_init = false;

void reset_terminal_mode() {
    if (term_init) {
        tcsetattr(STDIN_FILENO, TCSANOW, &orig_termios);
        printf("\033[?25h\033[?1049l");
        fflush(stdout);
    }
}

void set_terminal_mode() {
    if (!term_init) {
        tcgetattr(STDIN_FILENO, &orig_termios);
        struct termios raw = orig_termios;
        raw.c_lflag &= ~(ICANON | ECHO);
        tcsetattr(STDIN_FILENO, TCSANOW, &raw);
        atexit(reset_terminal_mode);
        term_init = true;
    }
}

int _kbhit(void) {
    set_terminal_mode();
    struct timeval tv = {0L, 0L};
    fd_set fds;
    FD_ZERO(&fds);
    FD_SET(STDIN_FILENO, &fds);
    return select(STDIN_FILENO + 1, &fds, NULL, NULL, &tv) > 0;
}

int _getch(void) {
    char ch = 0;
    if (read(STDIN_FILENO, &ch, 1) < 0) return 0;
    return ch;
}
#endif

#ifdef _WIN32
#include <direct.h>
#define MAKE_DIR(path) _mkdir(path)
#else
#include <stdlib.h>
#include <sys/stat.h>
#define MAKE_DIR(path) mkdir(path, 0777)
#endif

char input_buffer[16] = {0};
int input_len = 0;
int active_selection_index = 1;
int max_selection_index = 5;
int menu_command_map[256] = {0};

ExpedState exped_state = EXPED_EVAL_NODE;
bool roster_affinity_mode = false;

int combat_turn_order[MAX_COMBAT_SLOTS * 4];
int combat_combatant_count = 0;
int current_combatant_index = 0;
int current_turn_number = 1;

int pending_skill_id = 0;
int active_hazard_roll = 0;
float ai_decision_timer = 0.0f;

HQState current_hq_state = HQ_MAIN;
int selected_hq_slot = -1;
int pending_transfer_item = 0;

int get_stacked_mult(int base_val, int mult_type);
int get_panopticon_lock(void);
void process_relic_xp(int entity_id, int xp_amount);

void roll_for_mutilation(int target_id, const char* target_name);
int get_active_facility_level(int effect_type);

void init_scripting_engine(void);
int execute_script_hook(const char* hook_name, int attacker_id, int target_id);
void trigger_game_over(const char* reason);
void recycle_combat_entities(void);
void execute_attack(int attacker_id, int target_id, int skill_id, const char* target_name);

void play_sfx_safe(void* chunk) {
    (void)chunk;
#ifdef USE_SDL
    if (chunk != NULL) Mix_PlayChannel(-1, (Mix_Chunk*)chunk, 0);
#endif
}

void play_bgm_safe(void* music) {
    (void)music;
#ifdef USE_SDL
    if (music != NULL) Mix_PlayMusic((Mix_Music*)music, -1);
#endif
}

#ifndef USE_SDL
static void sleep_ms(int ms) {
#ifdef _WIN32
    Sleep((DWORD)ms);
#else
    usleep((useconds_t)ms * 1000);
#endif
}
#endif

#define MAX_PANEL_LINES 20
#define MAX_LINE_LEN 256

static int ui_matrix_right = 64;
static int ui_matrix_bottom = 28;
static int ui_uplink_x = 4;
static int ui_uplink_y = 3;
static int ui_uplink_w = 58;
static int ui_uplink_h = 8;
#define MAX_MATRIX_BUF 128
static bool g_matrix_buf_active = false;
static int ui_matrix_top = 14;
static char g_matrix_buf[MAX_MATRIX_BUF][512];
static int g_matrix_buf_max_row = 0;
static int g_active_row_start = -1;
static int g_active_row_end = -1;
static int g_matrix_scroll = 0;

static void matrix_buf_set(int virt_row, const char* s) {
    int idx = virt_row - ui_matrix_top;
    if (idx < 0 || idx >= MAX_MATRIX_BUF) return;
    snprintf(g_matrix_buf[idx], sizeof(g_matrix_buf[idx]), "%s", s ? s : "");
    if (idx + 1 > g_matrix_buf_max_row) g_matrix_buf_max_row = idx + 1;
}

static int print_clipped_ansi(const char* s, int max_cols) {
    if (!s || max_cols <= 0) return 0;
    int vis = 0;
    bool in_ansi = false;
    for (const char* p = s; *p != '\0'; p++) {
        unsigned char ch = (unsigned char)*p;
        if (ch == '\033') {
            in_ansi = true;
            putchar(*p);
            continue;
        }
        if (in_ansi) {
            putchar(*p);
            if ((ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z')) in_ansi = false;
            continue;
        }
        if (ch == '\r' || ch == '\n') continue;
        if ((ch & 0xC0) == 0x80) {
            putchar(*p);
            continue;
        }
        if (vis >= max_cols) break;
        putchar(ch == '\t' ? ' ' : *p);
        vis++;
    }
    return vis;
}

static void flush_matrix_viewport(void) {
    if (!g_matrix_buf_active) return;
    int view_h = ui_matrix_bottom - ui_matrix_top + 1;
    int view_w = ui_matrix_right - ui_menu_x + 1;
    if (view_h <= 0 || view_w <= 0) {
        g_matrix_buf_active = false;
        return;
    }

    if (g_active_row_start != -1) {
        if (g_active_row_start < g_matrix_scroll) g_matrix_scroll = g_active_row_start;
        if (g_active_row_end >= g_matrix_scroll + view_h) g_matrix_scroll = g_active_row_end - view_h + 1;
    }
    if (g_matrix_scroll > g_matrix_buf_max_row - view_h) g_matrix_scroll = g_matrix_buf_max_row - view_h;
    if (g_matrix_scroll < 0) g_matrix_scroll = 0;

    for (int r = 0; r < view_h; r++) {
        int src = g_matrix_scroll + r;
        printf("\033[%d;%dH", ui_matrix_top + r, ui_menu_x);
        int vis = 0;
        if (src < g_matrix_buf_max_row && g_matrix_buf[src][0] != '\0') {
            vis = print_clipped_ansi(g_matrix_buf[src], view_w);
        }
        printf("\033[0m");
        if (vis < view_w) printf("%*s", view_w - vis, "");
    }

    int ind_x = ui_matrix_right - 3;
    if (ind_x > ui_menu_x) {
        if (g_matrix_scroll > 0) {
            printf("\033[%d;%dH\033[1;33m ▲ \033[0m", ui_matrix_top - 1, ind_x);
        } else {
            printf("\033[%d;%dH%s%s%s%s\033[0m", ui_matrix_top - 1, ind_x, gTheme.border_color, gTheme.box_h, gTheme.box_h, gTheme.box_h);
        }
        if (g_matrix_scroll + view_h < g_matrix_buf_max_row) {
            printf("\033[%d;%dH\033[1;33m ▼ \033[0m", ui_matrix_bottom + 1, ind_x);
        } else {
            printf("\033[%d;%dH%s%s%s%s\033[0m", ui_matrix_bottom + 1, ind_x, gTheme.border_color, gTheme.box_h, gTheme.box_h, gTheme.box_h);
        }
    }

    g_matrix_buf_active = false;
}

static int print_clipped_ansi(const char* s, int max_cols);

static int wrap_text_to_panel_max(const char* input, int max_line_width, char output[][MAX_LINE_LEN], int max_lines) {
    if (!input || max_lines <= 0) return 0;
    if (max_line_width < 8) max_line_width = 8;
    int line_idx = 0;
    int out_pos = 0;
    int vis_col = 0;
    int i = 0;
    output[0][0] = '\0';

    while (input[i] != '\0' && line_idx < max_lines) {
        if (input[i] == '\r') {
            i++;
            continue;
        }
        if (input[i] == '\n') {
            output[line_idx][out_pos] = '\0';
            if (line_idx + 1 >= max_lines) return line_idx + 1;
            line_idx++;
            out_pos = 0;
            vis_col = 0;
            output[line_idx][0] = '\0';
            i++;
            continue;
        }

        int word_bytes = 0;
        int word_vis = 0;
        bool in_ansi = false;
        while (input[i + word_bytes] != '\0' && input[i + word_bytes] != ' ' && input[i + word_bytes] != '\n' && input[i + word_bytes] != '\r') {
            unsigned char ch = (unsigned char)input[i + word_bytes];
            if (ch == '\033') {
                in_ansi = true;
            } else if (in_ansi) {
                if ((ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z')) in_ansi = false;
            } else if ((ch & 0xC0) != 0x80) {
                word_vis++;
            }
            word_bytes++;
        }

        if (vis_col + word_vis > max_line_width && vis_col > 0) {
            while (out_pos > 0 && output[line_idx][out_pos - 1] == ' ') out_pos--;
            output[line_idx][out_pos] = '\0';
            if (line_idx + 1 >= max_lines) return line_idx + 1;
            line_idx++;
            out_pos = 0;
            vis_col = 0;
            output[line_idx][0] = '\0';
        }

        bool copy_ansi = false;
        for (int b = 0; b < word_bytes; b++) {
            unsigned char ch = (unsigned char)input[i++];
            if (ch == '\033') {
                copy_ansi = true;
            } else if (copy_ansi) {
                if ((ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z')) copy_ansi = false;
            } else if ((ch & 0xC0) != 0x80) {
                if (vis_col >= max_line_width && vis_col > 0) {
                    output[line_idx][out_pos] = '\0';
                    if (line_idx + 1 >= max_lines) return line_idx + 1;
                    line_idx++;
                    out_pos = 0;
                    vis_col = 0;
                    output[line_idx][0] = '\0';
                }
                vis_col++;
            }
            if (out_pos < MAX_LINE_LEN - 1) output[line_idx][out_pos++] = (char)ch;
        }

        if (input[i] == ' ') {
            if (vis_col > 0 && vis_col < max_line_width && out_pos < MAX_LINE_LEN - 1) {
                output[line_idx][out_pos++] = ' ';
                vis_col++;
            }
            i++;
        }
    }
    output[line_idx][out_pos] = '\0';
    return line_idx + 1;
}

static void render_uplink_log(int x, int y, int max_w, int max_h) {
    if (max_w < 10 || max_h <= 0) return;
    char flat[64][256];
    int flat_cnt = 0;

    for (int i = 0; i < MAX_LOG_LINES; i++) {
        if (sys_log[i][0] == '\0') continue;
        char wrapped[8][256] = {{0}};
        int wc = wrap_text_to_panel_max(sys_log[i], max_w, wrapped, 8);
        for (int w = 0; w < wc; w++) {
            if (flat_cnt >= 64) {
                memmove(flat[0], flat[1], 63 * 256);
                flat_cnt = 63;
            }
            snprintf(flat[flat_cnt++], 256, "%s", wrapped[w]);
        }
    }

    int start = (flat_cnt > max_h) ? (flat_cnt - max_h) : 0;
    int r = y;
    for (int i = start; i < flat_cnt && r < y + max_h; i++) {
        printf("\033[%d;%dH", r++, x);
        int vis = print_clipped_ansi(flat[i], max_w);
        printf("\033[0m");
        if (vis < max_w) printf("%*s", max_w - vis, "");
    }
    while (r < y + max_h) {
        printf("\033[%d;%dH%*s", r++, x, max_w, "");
    }
}

void process_event_queue() {
    for (int i = 0; i < current_event_count; i++) {
        GameEvent e = event_queue[i];
        char buf[256];
        bool requires_pause = false;

        switch (e.type) {
            case EVENT_SYS_MSG:
                add_to_log(e.string_payload);
                requires_pause = true;
                break;
            case EVENT_COMBAT_DMG: {
                const char* atk_name = NULL;
                int aid = e.source_id;
                if (aid > 0 && aid < MAX_ENTITIES) {
                    bool atk_is_player = false;
                    for (int p = 0; p < gRules.combat_slots; p++) {
                        if (active_party[p] == aid) atk_is_player = true;
                    }
                    atk_name = atk_is_player ? get_hero_name(aid) : e_bp_name[c_crew_faction[aid]];
                }

                if (atk_name && atk_name[0] != '\0') {
                    snprintf(buf, sizeof(buf), "[ DMG ] %s hits %s for " ANSI_COLOR_RED "%d damage" ANSI_COLOR_RESET "!", atk_name, e.string_payload,
                             e.value);
                } else {
                    snprintf(buf, sizeof(buf), "[ DMG ] " ANSI_COLOR_RED "%d damage" ANSI_COLOR_RESET " to %s!", e.value, e.string_payload);
                }
                add_to_log(buf);
#ifdef USE_SDL
                play_sfx_safe(sfx_hit);
#endif
                audio_play_sfx("combat_hit");
                screen_shake_frames = 15;
                damage_flash_frames = 5;
                requires_pause = true;
                break;
            }
            case EVENT_COMBAT_HEAL: {
                const char* healer = "Medicae";
                if (e.source_id > 0 && e.source_id < MAX_ENTITIES) {
                    bool src_is_player = false;
                    for (int p = 0; p < gRules.combat_slots; p++) {
                        if (active_party[p] == e.source_id) src_is_player = true;
                    }
                    healer = src_is_player ? get_hero_name(e.source_id) : e_bp_name[c_crew_faction[e.source_id]];
                }
                snprintf(buf, sizeof(buf), "[ HEAL ] %s heals %s for " ANSI_COLOR_GREEN "%d HP" ANSI_COLOR_RESET "!", healer, e.string_payload,
                         e.value);
                add_to_log(buf);
#ifdef USE_SDL
                play_sfx_safe(sfx_heal);
#endif
                audio_play_sfx("combat_heal");
                requires_pause = true;
                break;
            }
            case EVENT_ENTITY_DEATH: {
                break;
            }
            case EVENT_STATUS_APPLY: {
                bool is_player = false;
                for (int p = 0; p < MAX_COMBAT_SLOTS; p++) {
                    if (active_party[p] == e.target_id) is_player = true;
                }
                const char* target_name = is_player ? get_hero_name(e.target_id) : e_bp_name[c_crew_faction[e.target_id]];
                snprintf(buf, sizeof(buf), ANSI_COLOR_MAGENTA "[ %s ]" ANSI_COLOR_RESET " Afflicted %s!", e.string_payload, target_name);
                add_to_log(buf);
                audio_play_sfx("status_apply");
                requires_pause = true;
                break;
            }
        }

#ifndef USE_SDL
        if (requires_pause && current_state != STATE_MAIN_MENU && current_state != STATE_RETURN_TRANSIT) {
            int log_w = (ui_uplink_w > 0) ? ui_uplink_w : (ui_matrix_right - 3);
            int log_h = (ui_uplink_h > 0 && ui_uplink_h < 8) ? ui_uplink_h : 8;
            if (log_w < 10) log_w = 10;
            render_uplink_log(ui_uplink_x, ui_uplink_y, log_w, log_h);
            fflush(stdout);

            int total_ms = (int)(400 * gRules.terminal_speed_mult);
            for (int elapsed = 0; elapsed < total_ms; elapsed += 25) {
                if (_kbhit()) {
                    _getch();
                    break;
                }
#ifdef _WIN32
                Sleep(25);
#else
                sleep_ms(25);
#endif
            }
        }
#endif
    }

    current_event_count = 0;
}

#define FREE_AND_NULL(ptr) \
    do {                   \
        if (ptr) {         \
            free(ptr);     \
            (ptr) = NULL;  \
        }                  \
    } while (0)

void shutdown_engine() {
    extern void shutdown_scripting_engine();
    shutdown_scripting_engine();

    FREE_AND_NULL(blueprint_names);
    FREE_AND_NULL(blueprint_skills);
    FREE_AND_NULL(blueprint_hp);
    FREE_AND_NULL(blueprint_stress);
    FREE_AND_NULL(blueprint_spd);
    FREE_AND_NULL(blueprint_acc);
    FREE_AND_NULL(blueprint_dodge);
    FREE_AND_NULL(blueprint_crit);
    FREE_AND_NULL(blueprint_min_dmg);
    FREE_AND_NULL(blueprint_max_dmg);
    FREE_AND_NULL(blueprint_res_breach);
    FREE_AND_NULL(blueprint_res_plasma);
    FREE_AND_NULL(blueprint_res_stun);
    FREE_AND_NULL(blueprint_res_move);
    FREE_AND_NULL(blueprint_db_resist);
    FREE_AND_NULL(blueprint_size_slots);
    FREE_AND_NULL(blueprint_res_bleed);
    FREE_AND_NULL(blueprint_res_blight);
    FREE_AND_NULL(blueprint_res_debuff);
    FREE_AND_NULL(curio_name);
    FREE_AND_NULL(curio_prompt);
    FREE_AND_NULL(curio_cleansing_item);
    FREE_AND_NULL(curio_reward_credits);
    FREE_AND_NULL(curio_reward_heal);
    FREE_AND_NULL(curio_risk_dmg);
    FREE_AND_NULL(curio_risk_stress);
    FREE_AND_NULL(curio_risk_status_id);
    FREE_AND_NULL(curio_bare_chance);
    FREE_AND_NULL(curio_forced_quirk_id);
    FREE_AND_NULL(curio_reward_quirk);
    FREE_AND_NULL(curio_wrong_item_punish);
    FREE_AND_NULL(curio_lua_hook);
    FREE_AND_NULL(e_bp_name);
    FREE_AND_NULL(e_bp_boss_track);
    FREE_AND_NULL(e_bp_hp);
    FREE_AND_NULL(e_bp_spd);
    FREE_AND_NULL(e_bp_acc);
    FREE_AND_NULL(e_bp_dodge);
    FREE_AND_NULL(e_bp_crit);
    FREE_AND_NULL(e_bp_min_dmg);
    FREE_AND_NULL(e_bp_max_dmg);
    FREE_AND_NULL(e_bp_res_breach);
    FREE_AND_NULL(e_bp_res_plasma);
    FREE_AND_NULL(e_bp_res_stun);
    FREE_AND_NULL(e_bp_res_move);
    FREE_AND_NULL(e_bp_category);
    FREE_AND_NULL(e_bp_target_priority);
    FREE_AND_NULL(e_bp_actions);
    FREE_AND_NULL(e_bp_size_slots);
    FREE_AND_NULL(e_bp_res_bleed);
    FREE_AND_NULL(e_bp_res_blight);
    FREE_AND_NULL(e_bp_res_debuff);
    FREE_AND_NULL(e_bp_tier);
    FREE_AND_NULL(e_bp_threat_cost);
    FREE_AND_NULL(event_prompt);
    FREE_AND_NULL(event_fail_dmg);
    FREE_AND_NULL(event_bypass_id);
    FREE_AND_NULL(event_bypass_prompt);
    FREE_AND_NULL(event_fail_stress);
    FREE_AND_NULL(event_fail_momentum);
    FREE_AND_NULL(event_lua_hook);
    FREE_AND_NULL(quirk_pos_name);
    FREE_AND_NULL(quirk_pos_dmg);
    FREE_AND_NULL(quirk_pos_hp);
    FREE_AND_NULL(quirk_pos_fervor);
    FREE_AND_NULL(quirk_neg_name);
    FREE_AND_NULL(quirk_neg_stress_mult);
    FREE_AND_NULL(skill_name);
    FREE_AND_NULL(skill_desc);
    FREE_AND_NULL(skill_launch);
    FREE_AND_NULL(skill_target);
    FREE_AND_NULL(skill_acc_mod);
    FREE_AND_NULL(skill_slot_dmg_mod);
    FREE_AND_NULL(skill_is_aoe);
    FREE_AND_NULL(skill_crit_mod);
    FREE_AND_NULL(skill_effect_type);
    FREE_AND_NULL(skill_effect_chance);
    FREE_AND_NULL(skill_effect_amount);
    FREE_AND_NULL(skill_effect_dur);
    FREE_AND_NULL(skill_is_heal);
    FREE_AND_NULL(skill_heal_min);
    FREE_AND_NULL(skill_heal_max);
    FREE_AND_NULL(skill_clears_dots);
    FREE_AND_NULL(skill_bane_target);
    FREE_AND_NULL(skill_bane_mult);
    FREE_AND_NULL(skill_move_target);
    FREE_AND_NULL(skill_move_chance);
    FREE_AND_NULL(skill_apply_vuln);
    FREE_AND_NULL(skill_apply_blind);
    FREE_AND_NULL(skill_apply_combo);
    FREE_AND_NULL(skill_consume_combo);
    FREE_AND_NULL(skill_apply_stealth);
    FREE_AND_NULL(skill_apply_guard);
    FREE_AND_NULL(skill_clears_stealth);
    FREE_AND_NULL(skill_apply_block);
    FREE_AND_NULL(skill_self_move);
    FREE_AND_NULL(skill_cooldown);
    FREE_AND_NULL(mut_name);
    FREE_AND_NULL(mut_spd_mod);
    FREE_AND_NULL(mut_acc_mod);
    FREE_AND_NULL(mut_dodge_mod);
    FREE_AND_NULL(mut_canon_name);
    FREE_AND_NULL(mut_canon_dmg_mod);
    FREE_AND_NULL(mut_canon_crit_mod);
    FREE_AND_NULL(mut_canon_res_stun);
    FREE_AND_NULL(req_name);
    FREE_AND_NULL(req_rarity);
    FREE_AND_NULL(req_acc_mod);
    FREE_AND_NULL(req_dmg_mod);
    FREE_AND_NULL(req_dodge_mod);
    FREE_AND_NULL(req_spd_mod);
    FREE_AND_NULL(req_crit_mod);
    FREE_AND_NULL(req_awakened_id);
    FREE_AND_NULL(req_corrupted_id);
    FREE_AND_NULL(inventory_reliquaries);
    FREE_AND_NULL(inventory_reliquaries_decrypted);
    FREE_AND_NULL(camp_skill_name);
    FREE_AND_NULL(camp_skill_cost);
    FREE_AND_NULL(camp_skill_type);
    FREE_AND_NULL(camp_skill_amount);
    FREE_AND_NULL(camp_skill_lua_hook);
    FREE_AND_NULL(anom_name);
    FREE_AND_NULL(anom_desc);
    FREE_AND_NULL(anom_plasma_mult);
    FREE_AND_NULL(anom_dodge_mod);
    FREE_AND_NULL(anom_heal_mult);
    FREE_AND_NULL(loc_name);
    FREE_AND_NULL(loc_desc);
    FREE_AND_NULL(loc_cat_pool);
    FREE_AND_NULL(loc_cat_count);
    FREE_AND_NULL(loc_hazard_type);
    FREE_AND_NULL(loc_base_payout);
    FREE_AND_NULL(loc_escalation_rate);
    FREE_AND_NULL(loc_escalation_type);
    FREE_AND_NULL(loc_influence);
    FREE_AND_NULL(loc_threat);
    FREE_AND_NULL(loc_w_combat);
    FREE_AND_NULL(loc_w_hazard);
    FREE_AND_NULL(loc_w_curio);
    FREE_AND_NULL(loc_w_empty);
    FREE_AND_NULL(loc_has_bivouac);
    FREE_AND_NULL(loc_has_boss);
    FREE_AND_NULL(virtue_name);
    FREE_AND_NULL(virtue_dmg_mod);
    FREE_AND_NULL(virtue_dodge_mod);
    FREE_AND_NULL(virtue_spd_mod);
    FREE_AND_NULL(loot_name);
    FREE_AND_NULL(loot_drop_chance);
    FREE_AND_NULL(loot_value);
    FREE_AND_NULL(graft_name);
    FREE_AND_NULL(graft_type);
    FREE_AND_NULL(graft_target_mut);
    FREE_AND_NULL(graft_dmg_mod);
    FREE_AND_NULL(graft_acc_mod);
    FREE_AND_NULL(graft_dodge_mod);
    FREE_AND_NULL(graft_spd_mod);
    FREE_AND_NULL(graft_stress_pen);
    FREE_AND_NULL(inventory_bionics);
    FREE_AND_NULL(fric_class_a);
    FREE_AND_NULL(fric_class_b);
    FREE_AND_NULL(fric_pen);
    FREE_AND_NULL(fric_bark);
    FREE_AND_NULL(mand_name);
    FREE_AND_NULL(mand_desc);
    FREE_AND_NULL(mand_iron_mult);
    FREE_AND_NULL(mand_salvage_mult);
    FREE_AND_NULL(mand_fuel_mult);
    FREE_AND_NULL(mand_heal_mult);
    FREE_AND_NULL(mand_panopticon_lock);
    FREE_AND_NULL(mand_duration);
    FREE_AND_NULL(active_mandate_timers);
    FREE_AND_NULL(e_bp_skills);
    FREE_AND_NULL(fac_build_res_id);
    FREE_AND_NULL(mand_recruit_mult);
    FREE_AND_NULL(mand_lua_hook);
    FREE_AND_NULL(mand_item_mult_id);
    FREE_AND_NULL(mand_item_mult_val);
    FREE_AND_NULL(mand_item_mult_count);
    FREE_AND_NULL(eq_name);
    FREE_AND_NULL(eq_ticker);
    FREE_AND_NULL(eq_desc);
    FREE_AND_NULL(eq_price);
    FREE_AND_NULL(eq_yield);
    FREE_AND_NULL(eq_div_per_share);
    FREE_AND_NULL(eq_shares_owned);
    FREE_AND_NULL(eq_shares_shorted);
    FREE_AND_NULL(eq_facility_name);
    FREE_AND_NULL(eq_history);
    FREE_AND_NULL(eq_hist_count);
    FREE_AND_NULL(item_market_price);
    FREE_AND_NULL(item_history);
    FREE_AND_NULL(item_hist_count);
    FREE_AND_NULL(eq_upgrade_count);
    FREE_AND_NULL(eq_upg_name);
    FREE_AND_NULL(eq_upg_effect_type);
    FREE_AND_NULL(eq_upg_amount);
    FREE_AND_NULL(eq_upg_shares_req);
    FREE_AND_NULL(eq_upg_cost_cr);
    FREE_AND_NULL(eq_upg_cost_iron);
    FREE_AND_NULL(fac_name);
    FREE_AND_NULL(fac_sponsor);
    FREE_AND_NULL(fac_sponsor_id);
    FREE_AND_NULL(fac_desc);
    FREE_AND_NULL(fac_effect_type);
    FREE_AND_NULL(fac_max_levels);
    FREE_AND_NULL(fac_cost_cr);
    FREE_AND_NULL(fac_cost_iron);
    FREE_AND_NULL(fac_upkeep_fuel);
    FREE_AND_NULL(fac_effect_val);
    FREE_AND_NULL(fac_target_item);
    FREE_AND_NULL(fac_lua_hook);

    FREE_AND_NULL(ui_mission_types);
    FREE_AND_NULL(ui_rarity_tags);
    FREE_AND_NULL(ui_panopticon_tags);
    FREE_AND_NULL(loc_owner_faction_id);
    FREE_AND_NULL(pol_fac_name);
    FREE_AND_NULL(pol_fac_type);
    FREE_AND_NULL(pol_fac_tax);
    FREE_AND_NULL(eq_sponsor_id);
    FREE_AND_NULL(eq_monopoly_source);
    FREE_AND_NULL(eq_monopoly_target);
    FREE_AND_NULL(stat_name);
    FREE_AND_NULL(stat_dot_hp);
    FREE_AND_NULL(stat_dot_stress);
    FREE_AND_NULL(stat_spd_mod);
    FREE_AND_NULL(stat_dodge_mod);
    FREE_AND_NULL(stat_is_stun);
    FREE_AND_NULL(stat_armor_shred);
    FREE_AND_NULL(stat_is_aegis);
    FREE_AND_NULL(stat_is_riposte);
    FREE_AND_NULL(stat_is_blood_frenzy);
    FREE_AND_NULL(stat_is_overclocked);
    FREE_AND_NULL(stat_telemetry_leech);
    FREE_AND_NULL(stat_is_magnetized);
    FREE_AND_NULL(stat_is_superconductive);
    FREE_AND_NULL(stat_gyroscopic_lock);
    FREE_AND_NULL(stat_paranoia);
    FREE_AND_NULL(stat_excommunicated);
    FREE_AND_NULL(stat_is_laceration);
    FREE_AND_NULL(stat_resist_type);
    FREE_AND_NULL(stat_is_overwatch);
    FREE_AND_NULL(dyn_name);
    FREE_AND_NULL(dyn_relation);
    FREE_AND_NULL(dyn_merged_with);
    FREE_AND_NULL(blueprint_dynasty_id);
    FREE_AND_NULL(eq_earnings);
    FREE_AND_NULL(eq_growth);
    FREE_AND_NULL(fac_power_draw);
    FREE_AND_NULL(item_name);
    FREE_AND_NULL(item_base_price);
    FREE_AND_NULL(item_is_illegal);
    FREE_AND_NULL(ship_cargo);
    FREE_AND_NULL(hq_cargo);
    FREE_AND_NULL(drill_name);
    FREE_AND_NULL(drill_desc);
    FREE_AND_NULL(drill_cost_cr);
    FREE_AND_NULL(drill_cost_intel);
    FREE_AND_NULL(drill_hp);
    FREE_AND_NULL(drill_dmg);
    FREE_AND_NULL(drill_acc);
    FREE_AND_NULL(drill_crit);
    FREE_AND_NULL(drill_dodge);
    FREE_AND_NULL(drill_spd);
    FREE_AND_NULL(drill_req_id);
    FREE_AND_NULL(eq_patent_name);
    FREE_AND_NULL(eq_patent_type);
    FREE_AND_NULL(eq_patent_shares);
    FREE_AND_NULL(eq_patent_val);
    FREE_AND_NULL(skill_script_hook);
    FREE_AND_NULL(skill_is_repeatable);
    FREE_AND_NULL(camp_skill_target);
    FREE_AND_NULL(req_on_crit_heal);
    FREE_AND_NULL(req_on_kill_stress);
    FREE_AND_NULL(req_dmg_vs_category);
    FREE_AND_NULL(req_target_category);
    FREE_AND_NULL(req_lua_hook);
    FREE_AND_NULL(item_auto_stash);
    FREE_AND_NULL(item_is_critical);

    MAX_CLASSES = 0;
    MAX_ENEMIES = 0;
    MAX_EQUITIES = 0;
    MAX_LOCATIONS = 0;
    MAX_FACTIONS = 0;
    MAX_SKILLS = 0;
    MAX_GRAFTS = 0;
    MAX_MUTILATIONS = 0;
    MAX_RELIQUARIES = 0;
    MAX_CURIOS = 0;
    MAX_ITEMS = 0;
    MAX_DRILLS = 0;
    gModWindow.is_open = false;
    loaded_window_count = 0;
    clear_game_strings();
    clear_mod_hq_actions();
}

char active_save_file[256] = "save_slot_1.json";
char active_charter_name[64] = "Unknown Charter";
bool naming_new_charter = false;

char save_slot_labels[3][128];
int current_menu_state = 0;  // 0 = Title, 1 = Save Slots
static int last_played_slot = 0;
static int pending_new_slot = 0;
static GameState rename_saved_state = STATE_HQ;
static char continue_label[128] = "";

static void save_last_played_slot(int slot) {
    last_played_slot = slot;
    char meta_path[256];
    get_opensage_path(meta_path, sizeof(meta_path), "Kenoporos", "global_meta.json");

    cJSON* root = NULL;
    char* buffer = read_file_to_buffer(meta_path);
    if (buffer) {
        root = cJSON_Parse(buffer);
        free(buffer);
    }
    if (!root) root = cJSON_CreateObject();

    cJSON_DeleteItemFromObjectCaseSensitive(root, "last_played_slot");
    cJSON_AddNumberToObject(root, "last_played_slot", slot);

    char* out = cJSON_Print(root);
    FILE* fp = fopen(meta_path, "w");
    if (fp) {
        fputs(out, fp);
        fclose(fp);
    }
    free(out);
    cJSON_Delete(root);
}

static void refresh_continue_slot(void) {
    last_played_slot = 0;
    continue_label[0] = '\0';

    char meta_path[256];
    get_opensage_path(meta_path, sizeof(meta_path), "Kenoporos", "global_meta.json");
    char* mbuf = read_file_to_buffer(meta_path);
    int cand = 0;
    if (mbuf) {
        cJSON* mroot = cJSON_Parse(mbuf);
        if (mroot) {
            cand = get_json_int(mroot, "last_played_slot", 0);
            cJSON_Delete(mroot);
        }
        free(mbuf);
    }
    if (cand < 1 || cand > 3) return;

    char filename[32], full_path[256];
    snprintf(filename, sizeof(filename), "save_slot_%d.json", cand);
    get_opensage_path(full_path, sizeof(full_path), "Kenoporos", filename);
    char* sbuf = read_file_to_buffer(full_path);
    if (!sbuf) return;

    cJSON* sroot = cJSON_Parse(sbuf);
    free(sbuf);
    if (!sroot) return;

    cJSON* name_node = cJSON_GetObjectItemCaseSensitive(sroot, "charter_name");
    const char* cname = (name_node && cJSON_IsString(name_node)) ? name_node->valuestring : "Nameless Vanguard";
    int creds = get_json_int(sroot, "c_credits", 0);
    last_played_slot = cand;
    snprintf(continue_label, sizeof(continue_label), "Continue: %s (Slot %d | %d cr)", cname, cand, creds);
    cJSON_Delete(sroot);
}

void set_active_save_slot(int slot_number) {
    char filename[32];
    snprintf(filename, sizeof(filename), "save_slot_%d.json", slot_number);
    get_opensage_path(active_save_file, sizeof(active_save_file), "Kenoporos", filename);
}

void fetch_save_slot_metadata() {
#ifdef USE_SDL
    char* pref_path = SDL_GetPrefPath("Opensage", "Kenoporos");
#endif

    for (int i = 0; i < 3; i++) {
        char filename[256];
        char full_path[256];
        snprintf(filename, sizeof(filename), "save_slot_%d.json", i + 1);
        get_opensage_path(full_path, sizeof(full_path), "Kenoporos", filename);

        char* buffer = read_file_to_buffer(full_path);

        if (buffer) {
            cJSON* root = cJSON_Parse(buffer);
            if (root) {
                cJSON* name_node = cJSON_GetObjectItemCaseSensitive(root, "charter_name");
                const char* custom_name = (name_node && cJSON_IsString(name_node)) ? name_node->valuestring : "Nameless Vanguard";

                cJSON* time_node = cJSON_GetObjectItemCaseSensitive(root, "last_audit_time");
                const char* audit_time = (time_node && cJSON_IsString(time_node)) ? time_node->valuestring : "Unknown Date";

                int creds = get_json_int(root, "c_credits", 0);
                int cycle = get_json_int(root, "global_debt_cycle", 0);

                snprintf(save_slot_labels[i], 128, "Slot %d: %s | %d cr | Cycle %d | [%s]", i + 1, custom_name, creds, cycle, audit_time);
                cJSON_Delete(root);
            } else {
                snprintf(save_slot_labels[i], 128, "Slot %d: [ CORRUPTED ]", i + 1);
            }
            free(buffer);
        } else {
            snprintf(save_slot_labels[i], 128, "Slot %d: [ EMPTY ]", i + 1);
        }
    }
#ifdef USE_SDL
    if (pref_path) SDL_free(pref_path);
#endif
}

void save_audio_config() {
#ifdef USE_SDL
    char* pref_path = SDL_GetPrefPath("Opensage", "Kenoporos");
    if (!pref_path) return;
    char filepath[256];
    get_opensage_path(filepath, sizeof(filepath), "Kenoporos", "config.json");

    char* buffer = read_file_to_buffer(filepath);
    if (!buffer) buffer = read_file_to_buffer("config.json");

    if (buffer) {
        cJSON* root = cJSON_Parse(buffer);
        if (root) {
            cJSON* audio = cJSON_GetObjectItemCaseSensitive(root, "audio");
            if (audio) {
                cJSON_ReplaceItemInObject(audio, "master_volume", cJSON_CreateNumber(gRules.master_volume));
                cJSON_ReplaceItemInObject(audio, "bgm_volume", cJSON_CreateNumber(gRules.bgm_volume));
            }
            char* out = cJSON_Print(root);
            FILE* fp = fopen(filepath, "w");
            if (fp) {
                fputs(out, fp);
                fclose(fp);
            }
            free(out);
            cJSON_Delete(root);
        }
        free(buffer);
    }
    SDL_free(pref_path);
#endif
}

extern int camp_actions_remaining;
extern int objective_fight_active;
extern int objective_haul_pending;
extern int dragoon_charged[MAX_ENTITIES];
extern int boss_enraged[MAX_ENTITIES];

void save_game() {
    broadcast_lua_event("on_save_game", 0);

    cJSON* root = cJSON_CreateObject();
    cJSON_AddStringToObject(root, "charter_name", active_charter_name);

    time_t now = time(NULL);
    struct tm* t = localtime(&now);
    char time_str[64];
    strftime(time_str, sizeof(time_str), "%b %d, %H:%M", t);
    cJSON_AddStringToObject(root, "last_audit_time", time_str);

    cJSON_AddNumberToObject(root, "c_credits", c_credits[0]);
    cJSON_AddItemToObject(root, "ship_cargo", cJSON_CreateIntArray(ship_cargo, MAX_ITEMS));
    cJSON_AddItemToObject(root, "hq_cargo", cJSON_CreateIntArray(hq_cargo, MAX_ITEMS));

    cJSON_AddNumberToObject(root, "squad_momentum", squad_momentum);
    cJSON_AddNumberToObject(root, "global_debt_cycle", global_debt_cycle);
    cJSON_AddNumberToObject(root, "runs_completed", runs_completed);
    cJSON_AddNumberToObject(root, "buyout_premium_active", buyout_premium_active);
    cJSON_AddNumberToObject(root, "active_revenant_id", active_revenant_id);
    cJSON_AddNumberToObject(root, "audit_quota", audit_quota);
    cJSON_AddNumberToObject(root, "next_entity_id", next_entity_id);
    cJSON_AddNumberToObject(root, "run_seed", run_seed);

    cJSON_AddItemToObject(root, "hq_slots_active", cJSON_CreateIntArray(hq_slots_active, MAX_HQ_SLOTS));
    cJSON_AddItemToObject(root, "hq_slots_level", cJSON_CreateIntArray(hq_slots_level, MAX_HQ_SLOTS));
    cJSON_AddItemToObject(root, "active_party", cJSON_CreateIntArray(active_party, MAX_COMBAT_SLOTS));
    cJSON_AddItemToObject(root, "inventory_reliquaries_decrypted", cJSON_CreateIntArray(inventory_reliquaries_decrypted, MAX_RELIQUARIES));
    cJSON_AddItemToObject(root, "item_market_price", cJSON_CreateIntArray(item_market_price, MAX_ITEMS));

    cJSON_AddNumberToObject(root, "c_cargo_intel", c_cargo_intel[0]);
    cJSON_AddItemToObject(root, "inventory_reliquaries", cJSON_CreateIntArray(inventory_reliquaries, MAX_RELIQUARIES));
    cJSON_AddItemToObject(root, "eq_shares_owned", cJSON_CreateIntArray(eq_shares_owned, MAX_EQUITIES));
    cJSON_AddItemToObject(root, "eq_shares_shorted", cJSON_CreateIntArray(eq_shares_shorted, MAX_EQUITIES));
    cJSON_AddItemToObject(root, "eq_price", cJSON_CreateIntArray(eq_price, MAX_EQUITIES));
    cJSON_AddItemToObject(root, "eq_div_per_share", cJSON_CreateIntArray(eq_div_per_share, MAX_EQUITIES));
    cJSON_AddItemToObject(root, "dyn_relation", cJSON_CreateIntArray(dyn_relation, MAX_DYNASTIES));
    cJSON_AddItemToObject(root, "dyn_merged_with", cJSON_CreateIntArray(dyn_merged_with, MAX_DYNASTIES));
    cJSON_AddItemToObject(root, "loc_threat", cJSON_CreateIntArray(loc_threat, MAX_LOCATIONS));
    cJSON_AddItemToObject(root, "loc_influence", cJSON_CreateIntArray(loc_influence, MAX_LOCATIONS));
    if (active_mandate_timers && MAX_MANDATES > 0) {
        cJSON_AddItemToObject(root, "active_mandate_timers", cJSON_CreateIntArray(active_mandate_timers, MAX_MANDATES));
    }
    cJSON_AddNumberToObject(root, "engine_version", 101);

    cJSON_AddNumberToObject(root, "current_state", (int)current_state);
    cJSON_AddNumberToObject(root, "exped_state", (int)exped_state);
    cJSON_AddItemToObject(root, "enemy_party", cJSON_CreateIntArray(enemy_party, MAX_COMBAT_SLOTS));

    // Active Quest & Grid
    cJSON_AddNumberToObject(root, "aq_loc", active_quest.location_id);
    cJSON_AddNumberToObject(root, "aq_anom", active_quest.anomaly_id);
    cJSON_AddNumberToObject(root, "aq_type", active_quest.mission_type);
    cJSON_AddNumberToObject(root, "aq_eq", active_quest.target_equity);
    cJSON_AddNumberToObject(root, "aq_dist", active_quest.distance);
    cJSON_AddNumberToObject(root, "aq_diff", active_quest.difficulty_modifier);
    cJSON_AddNumberToObject(root, "aq_pay", active_quest.reward_credits);

    cJSON_AddItemToObject(root, "grid_nodes", cJSON_CreateIntArray(grid_nodes, MAX_NODES));
    cJSON_AddNumberToObject(root, "current_node", current_node);
    cJSON_AddNumberToObject(root, "total_nodes", total_nodes);
    cJSON_AddNumberToObject(root, "distance_remaining", distance_remaining);
    cJSON_AddNumberToObject(root, "is_extraction", is_extraction);
    cJSON_AddNumberToObject(root, "grid_scouted", grid_scouted);
    cJSON_AddNumberToObject(root, "boss_spawned", boss_spawned);
    cJSON_AddNumberToObject(root, "objective_fight_active", objective_fight_active);
    cJSON_AddNumberToObject(root, "objective_haul_pending", objective_haul_pending);
    cJSON_AddNumberToObject(root, "sector_escalation", sector_escalation);
    cJSON_AddNumberToObject(root, "active_hazard_roll", active_hazard_roll);
    cJSON_AddNumberToObject(root, "session_salvage_extracted", session_salvage_extracted);
    cJSON_AddNumberToObject(root, "expedition_telemetry", expedition_telemetry);
    int eq_save_n = (loaded_equity_count + 1 < 256) ? (loaded_equity_count + 1) : 256;
    if (eq_save_n > 0) {
        cJSON_AddItemToObject(root, "eq_next_drift", cJSON_CreateIntArray(eq_next_drift, eq_save_n));
        cJSON_AddItemToObject(root, "eq_outlook_known", cJSON_CreateIntArray(eq_outlook_known, eq_save_n));
    }
    cJSON_AddNumberToObject(root, "camp_actions_remaining", camp_actions_remaining);

    if (eq_history && eq_hist_count) {
        cJSON* eq_h = cJSON_AddArrayToObject(root, "eq_history");
        for (int i = 1; i <= loaded_equity_count; i++) {
            if (eq_hist_count[i] > 0) {
                cJSON* entry = cJSON_CreateObject();
                cJSON_AddNumberToObject(entry, "id", i);
                cJSON* arr = cJSON_AddArrayToObject(entry, "candles");
                for (int j = 0; j < eq_hist_count[i]; j++) {
                    int vals[4] = {eq_history[i][j].open, eq_history[i][j].high, eq_history[i][j].low, eq_history[i][j].close};
                    cJSON_AddItemToArray(arr, cJSON_CreateIntArray(vals, 4));
                }
                cJSON_AddItemToArray(eq_h, entry);
            }
        }
    }
    if (item_history && item_hist_count) {
        cJSON* it_h = cJSON_AddArrayToObject(root, "item_history");
        for (int i = 1; i < MAX_ITEMS; i++) {
            if (item_hist_count[i] > 0) {
                cJSON* entry = cJSON_CreateObject();
                cJSON_AddNumberToObject(entry, "id", i);
                cJSON* arr = cJSON_AddArrayToObject(entry, "candles");
                for (int j = 0; j < item_hist_count[i]; j++) {
                    int vals[4] = {item_history[i][j].open, item_history[i][j].high, item_history[i][j].low, item_history[i][j].close};
                    cJSON_AddItemToArray(arr, cJSON_CreateIntArray(vals, 4));
                }
                cJSON_AddItemToArray(it_h, entry);
            }
        }
    }

    // Combat Turn Order
    cJSON_AddNumberToObject(root, "current_turn_number", current_turn_number);
    cJSON_AddNumberToObject(root, "combat_combatant_count", combat_combatant_count);
    cJSON_AddNumberToObject(root, "current_combatant_index", current_combatant_index);
    cJSON_AddItemToObject(root, "combat_turn_order", cJSON_CreateIntArray(combat_turn_order, MAX_COMBAT_SLOTS * 4));

    cJSON* entities = cJSON_AddArrayToObject(root, "entities");
    for (int i = 1; i < MAX_ENTITIES; i++) {
        if (c_crew_active[i] == 1 || c_entity_active[i] == 1) {
            cJSON* ent = cJSON_CreateObject();
            cJSON_AddNumberToObject(ent, "id", i);
            cJSON_AddNumberToObject(ent, "c_crew_active", c_crew_active[i]);
            cJSON_AddNumberToObject(ent, "c_crew_faction", c_crew_faction[i]);
            cJSON_AddStringToObject(ent, "c_crew_name", c_crew_name[i]);
            cJSON_AddNumberToObject(ent, "c_crew_health", c_crew_health[i]);
            cJSON_AddNumberToObject(ent, "c_crew_stress", c_crew_stress[i]);
            cJSON_AddNumberToObject(ent, "c_crew_dynasty", c_crew_dynasty[i]);
            cJSON_AddNumberToObject(ent, "c_perm_spd", c_perm_spd[i]);
            cJSON_AddNumberToObject(ent, "c_perm_acc", c_perm_acc[i]);
            cJSON_AddNumberToObject(ent, "c_perm_dodge", c_perm_dodge[i]);
            cJSON_AddNumberToObject(ent, "c_perm_crit", c_perm_crit[i]);
            cJSON_AddNumberToObject(ent, "c_perm_hp", c_perm_hp[i]);
            cJSON_AddNumberToObject(ent, "c_drill_mask", (double)c_drill_mask[i]);
            cJSON_AddNumberToObject(ent, "c_drill_count", c_drill_count[i]);
            cJSON_AddNumberToObject(ent, "c_min_dmg", c_min_dmg[i]);
            cJSON_AddNumberToObject(ent, "c_max_dmg", c_max_dmg[i]);
            cJSON_AddNumberToObject(ent, "c_db_resist", c_db_resist[i]);
            cJSON_AddNumberToObject(ent, "c_res_breach", c_res_breach[i]);
            cJSON_AddNumberToObject(ent, "c_res_plasma", c_res_plasma[i]);
            cJSON_AddNumberToObject(ent, "c_res_stun", c_res_stun[i]);
            cJSON_AddNumberToObject(ent, "c_res_move", c_res_move[i]);
            cJSON_AddNumberToObject(ent, "c_res_bleed", c_res_bleed[i]);
            cJSON_AddNumberToObject(ent, "c_res_blight", c_res_blight[i]);
            cJSON_AddNumberToObject(ent, "c_res_debuff", c_res_debuff[i]);
            cJSON_AddNumberToObject(ent, "c_affliction", c_affliction[i]);
            cJSON_AddNumberToObject(ent, "c_crew_quirk_pos", c_crew_quirk_pos[i]);
            cJSON_AddNumberToObject(ent, "c_crew_quirk_neg", c_crew_quirk_neg[i]);
            cJSON_AddNumberToObject(ent, "c_mutilation", c_mutilation[i]);
            cJSON_AddNumberToObject(ent, "c_graft", c_graft[i]);
            cJSON_AddNumberToObject(ent, "c_is_canonized", c_is_canonized[i]);
            cJSON_AddNumberToObject(ent, "c_is_sinner", c_is_sinner[i]);
            cJSON_AddNumberToObject(ent, "c_is_exalted", c_is_exalted[i]);
            cJSON_AddNumberToObject(ent, "c_overwatch_slot", c_overwatch_slot[i]);
            cJSON_AddNumberToObject(ent, "c_deaths_door", c_deaths_door[i]);

            cJSON_AddNumberToObject(ent, "c_eq_slot1", c_eq_slot1[i]);
            cJSON_AddNumberToObject(ent, "c_eq_slot2", c_eq_slot2[i]);
            cJSON_AddNumberToObject(ent, "c_eq_slot1_xp", c_eq_slot1_xp[i]);
            cJSON_AddNumberToObject(ent, "c_eq_slot2_xp", c_eq_slot2_xp[i]);
            cJSON_AddItemToObject(ent, "c_skills", cJSON_CreateIntArray(c_skills[i], MAX_UNIT_SKILLS));
            cJSON_AddItemToObject(ent, "c_skill_cd", cJSON_CreateIntArray(c_skill_cd[i], MAX_UNIT_SKILLS));

            cJSON_AddNumberToObject(ent, "c_spd", c_spd[i]);
            cJSON_AddNumberToObject(ent, "c_acc", c_acc[i]);
            cJSON_AddNumberToObject(ent, "c_dodge", c_dodge[i]);
            cJSON_AddNumberToObject(ent, "c_crit", c_crit[i]);
            cJSON_AddNumberToObject(ent, "c_max_hp", c_max_hp[i]);
            cJSON_AddNumberToObject(ent, "c_temp_acc", c_temp_acc[i]);
            cJSON_AddNumberToObject(ent, "c_temp_dodge", c_temp_dodge[i]);
            cJSON_AddNumberToObject(ent, "c_is_wreckage", c_is_wreckage[i]);
            cJSON_AddNumberToObject(ent, "c_actions", c_actions[i]);
            cJSON_AddNumberToObject(ent, "c_target_priority", c_target_priority[i]);
            cJSON_AddNumberToObject(ent, "c_token_vuln", c_token_vuln[i]);
            cJSON_AddNumberToObject(ent, "c_token_blind", c_token_blind[i]);
            cJSON_AddNumberToObject(ent, "c_token_combo", c_token_combo[i]);
            cJSON_AddNumberToObject(ent, "c_token_block", c_token_block[i]);
            cJSON_AddNumberToObject(ent, "c_stealth_dur", c_stealth_dur[i]);
            cJSON_AddNumberToObject(ent, "c_guarded_by", c_guarded_by[i]);
            cJSON_AddNumberToObject(ent, "c_guard_dur", c_guard_dur[i]);
            cJSON_AddNumberToObject(ent, "dragoon_charged", dragoon_charged[i]);
            cJSON_AddNumberToObject(ent, "boss_enraged", boss_enraged[i]);

            cJSON* st_arr = cJSON_AddArrayToObject(ent, "statuses");
            for (int s = 1; s < MAX_STATUSES; s++) {
                if (c_status_dur[i][s] > 0) {
                    cJSON* st = cJSON_CreateObject();
                    cJSON_AddNumberToObject(st, "id", s);
                    cJSON_AddNumberToObject(st, "dur", c_status_dur[i][s]);
                    cJSON_AddNumberToObject(st, "mag", c_status_mag[i][s]);
                    cJSON_AddItemToArray(st_arr, st);
                }
            }
            cJSON_AddItemToArray(entities, ent);
        }
    }

    cJSON* aff_list = cJSON_AddArrayToObject(root, "affinities");
    for (int i = 1; i < MAX_ENTITIES; i++) {
        if (c_crew_active[i] == 1) {
            for (int j = i + 1; j < MAX_ENTITIES; j++) {
                if (c_crew_active[j] == 1 && c_affinity[i][j] != 0) {
                    cJSON* pair = cJSON_CreateObject();
                    cJSON_AddNumberToObject(pair, "a", i);
                    cJSON_AddNumberToObject(pair, "b", j);
                    cJSON_AddNumberToObject(pair, "val", c_affinity[i][j]);
                    cJSON_AddItemToArray(aff_list, pair);
                }
            }
        }
    }

    cJSON* mod_data = cJSON_AddObjectToObject(root, "mod_data");
    for (int i = 0; i < mod_var_count; i++) {
        cJSON_AddStringToObject(mod_data, mod_vars[i].key, mod_vars[i].value);
    }
    char* json_string = cJSON_Print(root);
    char temp_file[272];
    snprintf(temp_file, sizeof(temp_file), "%s.tmp", active_save_file);
    FILE* fp = fopen(temp_file, "w");
    if (fp) {
        fputs(json_string, fp);
        fclose(fp);
        remove(active_save_file);
        rename(temp_file, active_save_file);
    } else {
        FILE* ef = fopen("errors.log", "a");
        if (ef) {
            fprintf(ef, "[SAVE] Could not write to %s\n", active_save_file);
            fclose(ef);
        }
    }

    free(json_string);
    cJSON_Delete(root);
}

char game_over_reason[256] = "";

void reset_engine_state() {
    gModWindow.is_open = false;
    for (int i = 0; i < MAX_ENTITIES; i++) {
        c_entity_active[i] = 0;
        c_crew_active[i] = 0;
        c_is_wreckage[i] = 0;
        c_crew_health[i] = 0;
        c_crew_stress[i] = 0;
        c_crew_faction[i] = 0;
        c_crew_name[i][0] = '\0';
        c_crew_dynasty[i] = 0;
        c_affliction[i] = 0;
        c_is_sinner[i] = 0;
        c_is_exalted[i] = 0;
        c_mutilation[i] = 0;
        c_graft[i] = 0;
        c_is_canonized[i] = 0;
        c_crew_quirk_pos[i] = 0;
        c_crew_quirk_neg[i] = 0;
        c_eq_slot1[i] = 0;
        c_eq_slot2[i] = 0;
        c_eq_slot1_xp[i] = 0;
        c_eq_slot2_xp[i] = 0;
        c_deaths_door[i] = 0;
        c_overwatch_slot[i] = -1;
        c_last_skill[i] = 0;
        c_temp_acc[i] = 0;
        c_temp_dodge[i] = 0;
        c_perm_spd[i] = 0;
        c_perm_acc[i] = 0;
        c_perm_dodge[i] = 0;
        c_perm_crit[i] = 0;
        c_perm_hp[i] = 0;
        c_drill_mask[i] = 0;
        c_drill_count[i] = 0;
        c_token_vuln[i] = 0;
        c_token_blind[i] = 0;
        c_token_combo[i] = 0;
        c_token_block[i] = 0;
        c_stealth_dur[i] = 0;
        c_guarded_by[i] = -1;
        c_guard_dur[i] = 0;
        for (int s = 0; s < MAX_UNIT_SKILLS; s++) {
            c_skills[i][s] = 0;
            c_skill_cd[i][s] = 0;
        }
        for (int s = 0; s < MAX_STATUSES; s++) {
            c_status_dur[i][s] = 0;
            c_status_mag[i][s] = 0;
        }
    }
    memset(c_affinity, 0, sizeof(c_affinity));

    for (int i = 0; i < MAX_COMBAT_SLOTS; i++) {
        active_party[i] = -1;
        enemy_party[i] = -1;
    }
    for (int i = 0; i < MAX_ENTITIES; i++) {
        c_overwatch_slot[i] = -1;
    }
    for (int i = 0; i < MAX_HQ_SLOTS; i++) {
        hq_slots_active[i] = 0;
        hq_slots_level[i] = 0;
    }
    for (int i = 0; i < MAX_ITEMS; i++) {
        if (ship_cargo) ship_cargo[i] = 0;
        if (hq_cargo) hq_cargo[i] = 0;
    }
    for (int i = 0; i < MAX_EQUITIES; i++) {
        if (eq_shares_owned) eq_shares_owned[i] = 0;
        if (eq_shares_shorted) eq_shares_shorted[i] = 0;
    }
    for (int i = 0; i < MAX_RELIQUARIES; i++) {
        if (inventory_reliquaries) inventory_reliquaries[i] = 0;
        if (inventory_reliquaries_decrypted) inventory_reliquaries_decrypted[i] = 0;
    }
    for (int i = 0; i < MAX_MANDATES; i++) {
        if (active_mandate_timers) active_mandate_timers[i] = 0;
    }

    load_dynasty_data();
    load_equity_data();
    load_location_data();
    load_item_data();

    market_iron_price = (MAX_ITEMS > 1 && item_base_price && item_base_price[1] > 0) ? item_base_price[1] : 15;
    c_credits[0] = 0;
    c_cargo_intel[0] = 0;
    next_entity_id = 1;
    squad_momentum = 50;
    expedition_telemetry = 0;
    init_equity_outlooks();
    global_debt_cycle = (gRules.audit_cycle_length > 0) ? gRules.audit_cycle_length : 4;
    audit_quota = (gRules.starting_audit_quota > 0) ? gRules.starting_audit_quota : 1500;
    runs_completed = 0;
    buyout_premium_active = 0;
    active_revenant_id = 0;
    selected_embark_loc = 0;
    debrief_review_mode = false;
    current_hq_state = HQ_MAIN;
    exped_state = EXPED_EVAL_NODE;
    menu_page = 0;
    pending_confirm_action = 0;
    pending_target_entity = 0;
    selected_equity_id = 0;
    selected_vault_slot = 0;
    selected_drill_hero = 0;
    pending_transfer_item = 0;
    roster_detail_mode = false;
    roster_affinity_mode = false;
    camp_actions_remaining = 0;
    is_extraction = 0;
    boss_spawned = 0;
    objective_fight_active = 0;
    objective_haul_pending = 0;
    memset(dragoon_charged, 0, sizeof(dragoon_charged));
    memset(boss_enraged, 0, sizeof(boss_enraged));
    clear_mod_vars();
}

void trigger_game_over(const char* reason) {
    save_game();
    char archive_file[64], archive_path[256];
    snprintf(archive_file, sizeof(archive_file), "legacy_archive_%u.json", run_seed);
    get_opensage_path(archive_path, sizeof(archive_path), "Kenoporos", archive_file);
    rename(active_save_file, archive_path);

    snprintf(game_over_reason, 256, "%s", reason);

    char meta_path[256];
    get_opensage_path(meta_path, sizeof(meta_path), "Kenoporos", "global_meta.json");

    cJSON* meta_root = NULL;
    char* buffer = read_file_to_buffer(meta_path);
    if (buffer) {
        meta_root = cJSON_Parse(buffer);
        free(buffer);
    }
    if (!meta_root) meta_root = cJSON_CreateObject();

    int past_tithes = get_json_int(meta_root, "total_tithes_paid", 0);
    cJSON_DeleteItemFromObjectCaseSensitive(meta_root, "total_tithes_paid");
    cJSON_DeleteItemFromObjectCaseSensitive(meta_root, "last_cycle_reached");
    cJSON_AddNumberToObject(meta_root, "total_tithes_paid", past_tithes + session_iron_spent);
    cJSON_AddNumberToObject(meta_root, "last_cycle_reached", global_debt_cycle);

    char* out = cJSON_Print(meta_root);
    FILE* fp = fopen(meta_path, "w");
    if (fp) {
        fputs(out, fp);
        fclose(fp);
    }
    free(out);
    cJSON_Delete(meta_root);

    reset_engine_state();
    current_state = STATE_GAME_OVER;
}
char victory_summary[512] = "";

void trigger_victory(void) {
    int total_equity = 0;
    for (int i = 1; i <= loaded_equity_count; i++) {
        total_equity += eq_price[i] * eq_shares_owned[i];
    }
    int survivors = 0;
    for (int i = 1; i < MAX_ENTITIES; i++) {
        if (c_crew_active[i] == 1 && c_crew_health[i] >= 0) survivors++;
    }

    snprintf(victory_summary, sizeof(victory_summary),
             "The Panopticon Death-Squad lies broken. %s has seized sovereign control of the sector. "
             "Final Net Worth: %d cr (Treasury: %d cr | Holdings: %d cr). Surviving Retinue: %d. Seed: %u.",
             active_charter_name, c_credits[0] + total_equity, c_credits[0], total_equity, survivors, run_seed);

    save_game();
    char archive_file[64], archive_path[256];
    snprintf(archive_file, sizeof(archive_file), "victory_archive_%u.json", run_seed);
    get_opensage_path(archive_path, sizeof(archive_path), "Kenoporos", archive_file);
    rename(active_save_file, archive_path);

    reset_engine_state();
    current_state = STATE_VICTORY;
}

void trigger_custom_victory(const char* custom_msg) {
    snprintf(victory_summary, sizeof(victory_summary), "%s", custom_msg ? custom_msg : "Victory achieved.");
    save_game();
    char archive_file[64], archive_path[256];
    snprintf(archive_file, sizeof(archive_file), "victory_archive_%u.json", run_seed);
    get_opensage_path(archive_path, sizeof(archive_path), "Kenoporos", archive_file);
    rename(active_save_file, archive_path);
    reset_engine_state();
    current_state = STATE_VICTORY;
}

void delete_save_game() {
    (void)remove(active_save_file);
    current_state = STATE_GAME_OVER;
    current_menu_state = 0;
}

bool load_game() {
    FILE* fp = fopen(active_save_file, "r");
    if (!fp) return false;
    fclose(fp);
    char* buffer = read_file_to_buffer(active_save_file);
    if (!buffer) return false;

    cJSON* root = cJSON_Parse(buffer);
    free(buffer);

    if (!root) {
        FILE* ef = fopen("errors.log", "a");
        if (ef) {
            fprintf(ef, "[LOAD] Corrupted save file: %s\n", active_save_file);
            fclose(ef);
        }
        return false;
    }
    reset_engine_state();

    int save_version = get_json_int(root, "engine_version", 100);
    (void)save_version;

    run_seed = (unsigned int)get_json_int(root, "run_seed", (int)time(NULL));
    srand(run_seed);

    c_credits[0] = get_json_int(root, "c_credits", 500);
    cJSON* s_cargo = get_json_array(root, "ship_cargo");
    cJSON* h_cargo = get_json_array(root, "hq_cargo");
    cJSON* name_node = cJSON_GetObjectItemCaseSensitive(root, "charter_name");
    if (name_node && cJSON_IsString(name_node)) {
        strncpy(active_charter_name, name_node->valuestring, 63);
        active_charter_name[63] = '\0';
    } else {
        strcpy(active_charter_name, "Nameless Vanguard");
    }
    for (int i = 0; i < MAX_ITEMS; i++) {
        ship_cargo[i] = (s_cargo && cJSON_GetArrayItem(s_cargo, i)) ? cJSON_GetArrayItem(s_cargo, i)->valueint : 0;
        hq_cargo[i] = (h_cargo && cJSON_GetArrayItem(h_cargo, i)) ? cJSON_GetArrayItem(h_cargo, i)->valueint : 0;
    }

    squad_momentum = get_json_int(root, "squad_momentum", 50);
    global_debt_cycle = get_json_int(root, "global_debt_cycle", 4);
    audit_quota = get_json_int(root, "audit_quota", 1500);
    int default_runs = (global_debt_cycle == 4 && audit_quota == 1500) ? 0 : 1;
    runs_completed = get_json_int(root, "runs_completed", default_runs);
    buyout_premium_active = get_json_int(root, "buyout_premium_active", 0);
    active_revenant_id = get_json_int(root, "active_revenant_id", get_json_int(root, "active_nemesis_id", 0));
    next_entity_id = get_json_int(root, "next_entity_id", 1);

    cJSON* hq_act = get_json_array(root, "hq_slots_active");
    cJSON* hq_lvl = get_json_array(root, "hq_slots_level");
    cJSON* party = get_json_array(root, "active_party");

    for (int i = 0; i < MAX_HQ_SLOTS; i++) {
        hq_slots_active[i] = (hq_act && cJSON_GetArrayItem(hq_act, i)) ? cJSON_GetArrayItem(hq_act, i)->valueint : 0;
        hq_slots_level[i] = (hq_lvl && cJSON_GetArrayItem(hq_lvl, i)) ? cJSON_GetArrayItem(hq_lvl, i)->valueint : 0;
    }
    for (int i = 0; i < MAX_COMBAT_SLOTS; i++) {
        active_party[i] = (party && cJSON_GetArrayItem(party, i)) ? cJSON_GetArrayItem(party, i)->valueint : -1;
    }

    cJSON* e_party = get_json_array(root, "enemy_party");
    for (int i = 0; i < MAX_COMBAT_SLOTS; i++) {
        enemy_party[i] = (e_party && cJSON_GetArrayItem(e_party, i)) ? cJSON_GetArrayItem(e_party, i)->valueint : -1;
    }

    cJSON* entities = get_json_array(root, "entities");
    cJSON* ent;
    cJSON_ArrayForEach(ent, entities) {
        int id = get_json_int(ent, "id", -1);
        if (id > 0 && id < MAX_ENTITIES) {
            bool is_enemy_ent = false;
            for (int ep = 0; ep < MAX_COMBAT_SLOTS; ep++) {
                if (enemy_party[ep] == id) {
                    is_enemy_ent = true;
                    break;
                }
            }
            c_crew_active[id] = get_json_int(ent, "c_crew_active", 0);
            if (is_enemy_ent) c_entity_active[id] = 1;
            c_crew_faction[id] = get_json_int(ent, "c_crew_faction", 0);
            get_json_string(ent, "c_crew_name", c_crew_name[id], sizeof(c_crew_name[id]), "");
            if (!is_enemy_ent && c_crew_active[id] == 1 && c_crew_name[id][0] == '\0') {
                generate_indenture_name(id);
            }
            c_crew_health[id] = get_json_int(ent, "c_crew_health", 0);
            c_crew_stress[id] = get_json_int(ent, "c_crew_stress", 0);
            c_crew_dynasty[id] = get_json_int(ent, "c_crew_dynasty", 0);
            c_spd[id] = get_json_int(ent, "c_spd", 0);
            c_acc[id] = get_json_int(ent, "c_acc", 0);
            c_dodge[id] = get_json_int(ent, "c_dodge", 0);
            c_crit[id] = get_json_int(ent, "c_crit", 0);
            c_min_dmg[id] = get_json_int(ent, "c_min_dmg", 0);
            c_max_dmg[id] = get_json_int(ent, "c_max_dmg", 0);
            c_db_resist[id] = get_json_int(ent, "c_db_resist", 0);
            c_res_breach[id] = get_json_int(ent, "c_res_breach", 0);
            c_res_plasma[id] = get_json_int(ent, "c_res_plasma", 0);
            c_res_stun[id] = get_json_int(ent, "c_res_stun", 0);
            c_res_move[id] = get_json_int(ent, "c_res_move", 0);
            c_res_bleed[id] = get_json_int(ent, "c_res_bleed", 0);
            c_res_blight[id] = get_json_int(ent, "c_res_blight", 0);
            c_res_debuff[id] = get_json_int(ent, "c_res_debuff", 0);
            c_affliction[id] = get_json_int(ent, "c_affliction", 0);
            c_crew_quirk_pos[id] = get_json_int(ent, "c_crew_quirk_pos", 0);
            c_crew_quirk_neg[id] = get_json_int(ent, "c_crew_quirk_neg", 0);
            c_mutilation[id] = get_json_int(ent, "c_mutilation", 0);
            c_graft[id] = get_json_int(ent, "c_graft", 0);
            c_is_canonized[id] = get_json_int(ent, "c_is_canonized", 0);
            c_is_sinner[id] = get_json_int(ent, "c_is_sinner", 0);
            c_is_exalted[id] = get_json_int(ent, "c_is_exalted", 0);
            c_overwatch_slot[id] = get_json_int(ent, "c_overwatch_slot", -1);
            c_deaths_door[id] = get_json_int(ent, "c_deaths_door", 0);

            c_eq_slot1[id] = get_json_int(ent, "c_eq_slot1", 0);
            c_eq_slot2[id] = get_json_int(ent, "c_eq_slot2", 0);
            c_eq_slot1_xp[id] = get_json_int(ent, "c_eq_slot1_xp", 0);
            c_eq_slot2_xp[id] = get_json_int(ent, "c_eq_slot2_xp", 0);
            c_perm_spd[id] = get_json_int(ent, "c_perm_spd", 0);
            c_perm_acc[id] = get_json_int(ent, "c_perm_acc", 0);
            c_perm_dodge[id] = get_json_int(ent, "c_perm_dodge", 0);
            c_perm_crit[id] = get_json_int(ent, "c_perm_crit", 0);
            c_perm_hp[id] = get_json_int(ent, "c_perm_hp", 0);
            cJSON* dm_node = cJSON_GetObjectItemCaseSensitive(ent, "c_drill_mask");
            c_drill_mask[id] = (dm_node && cJSON_IsNumber(dm_node) && dm_node->valuedouble >= 0) ? (uint64_t)dm_node->valuedouble : 0;
            c_drill_count[id] = get_json_int(ent, "c_drill_count", 0);
            c_temp_acc[id] = 0;
            c_temp_dodge[id] = 0;
            c_max_hp[id] = get_json_int(ent, "c_max_hp", 0);
            c_temp_acc[id] = get_json_int(ent, "c_temp_acc", 0);
            c_temp_dodge[id] = get_json_int(ent, "c_temp_dodge", 0);
            c_is_wreckage[id] = get_json_int(ent, "c_is_wreckage", 0);
            c_actions[id] = get_json_int(ent, "c_actions", 1);
            c_target_priority[id] = get_json_int(ent, "c_target_priority", 0);
            c_token_vuln[id] = get_json_int(ent, "c_token_vuln", 0);
            c_token_blind[id] = get_json_int(ent, "c_token_blind", 0);
            c_token_combo[id] = get_json_int(ent, "c_token_combo", 0);
            c_token_block[id] = get_json_int(ent, "c_token_block", 0);
            c_stealth_dur[id] = get_json_int(ent, "c_stealth_dur", 0);
            c_guarded_by[id] = get_json_int(ent, "c_guarded_by", -1);
            c_guard_dur[id] = get_json_int(ent, "c_guard_dur", 0);
            dragoon_charged[id] = get_json_int(ent, "dragoon_charged", 0);
            boss_enraged[id] = get_json_int(ent, "boss_enraged", 0);

            for (int s = 0; s < MAX_STATUSES; s++) {
                c_status_dur[id][s] = 0;
                c_status_mag[id][s] = 0;
            }
            cJSON* st_arr = get_json_array(ent, "statuses");
            if (st_arr) {
                cJSON* st;
                cJSON_ArrayForEach(st, st_arr) {
                    int sid = get_json_int(st, "id", 0);
                    if (sid > 0 && sid < MAX_STATUSES) {
                        c_status_dur[id][sid] = get_json_int(st, "dur", 0);
                        c_status_mag[id][sid] = get_json_int(st, "mag", 0);
                    }
                }
            }

            cJSON* skills = get_json_array(ent, "c_skills");
            cJSON* sk_cd = get_json_array(ent, "c_skill_cd");
            for (int s = 0; s < MAX_UNIT_SKILLS; s++) {
                c_skills[id][s] = (skills && cJSON_GetArrayItem(skills, s)) ? cJSON_GetArrayItem(skills, s)->valueint : 0;
                c_skill_cd[id][s] = (sk_cd && cJSON_GetArrayItem(sk_cd, s)) ? cJSON_GetArrayItem(sk_cd, s)->valueint : 0;
            }
        }
    }

    cJSON* aff_list = get_json_array(root, "affinities");
    cJSON* pair;
    cJSON_ArrayForEach(pair, aff_list) {
        int a = get_json_int(pair, "a", 0);
        int b = get_json_int(pair, "b", 0);
        int val = get_json_int(pair, "val", 0);
        if (a > 0 && b > 0) {
            c_affinity[a][b] = val;
            c_affinity[b][a] = val;
        }
    }

    cJSON* req_dec = get_json_array(root, "inventory_reliquaries_decrypted");
    for (int i = 0; i < MAX_RELIQUARIES; i++) {
        inventory_reliquaries_decrypted[i] = (req_dec && cJSON_GetArrayItem(req_dec, i)) ? cJSON_GetArrayItem(req_dec, i)->valueint : 0;
    }
    c_cargo_intel[0] = get_json_int(root, "c_cargo_intel", 0);
    cJSON* req_inv = get_json_array(root, "inventory_reliquaries");
    for (int i = 0; i < MAX_RELIQUARIES; i++) {
        inventory_reliquaries[i] = (req_inv && cJSON_GetArrayItem(req_inv, i)) ? cJSON_GetArrayItem(req_inv, i)->valueint : 0;
    }
    cJSON* eq_own = get_json_array(root, "eq_shares_owned");
    cJSON* eq_sht = get_json_array(root, "eq_shares_shorted");
    cJSON* eq_prc = get_json_array(root, "eq_price");
    cJSON* eq_div = get_json_array(root, "eq_div_per_share");
    for (int i = 0; i < MAX_EQUITIES; i++) {
        if (eq_own && cJSON_GetArrayItem(eq_own, i)) eq_shares_owned[i] = cJSON_GetArrayItem(eq_own, i)->valueint;
        if (eq_sht && cJSON_GetArrayItem(eq_sht, i)) eq_shares_shorted[i] = cJSON_GetArrayItem(eq_sht, i)->valueint;
        if (eq_prc && cJSON_GetArrayItem(eq_prc, i)) eq_price[i] = cJSON_GetArrayItem(eq_prc, i)->valueint;
        if (eq_div && cJSON_GetArrayItem(eq_div, i)) eq_div_per_share[i] = cJSON_GetArrayItem(eq_div, i)->valueint;
    }
    for (int i = 1; i < MAX_ENTITIES; i++) {
        if (c_crew_active[i] == 1) {
            bool is_en = false;
            for (int ep = 0; ep < MAX_COMBAT_SLOTS; ep++) {
                if (enemy_party[ep] == i) {
                    is_en = true;
                    break;
                }
            }
            if (!is_en) recalc_hero_stats(i);
        }
    }
    cJSON* it_prc = get_json_array(root, "item_market_price");
    for (int i = 0; i < MAX_ITEMS; i++) {
        if (it_prc && cJSON_GetArrayItem(it_prc, i)) item_market_price[i] = cJSON_GetArrayItem(it_prc, i)->valueint;
    }
    if (MAX_ITEMS > 1 && item_market_price[1] > 0) market_iron_price = item_market_price[1];

    cJSON* dyn_rel = get_json_array(root, "dyn_relation");
    for (int i = 0; i < MAX_DYNASTIES; i++) {
        if (dyn_rel && cJSON_GetArrayItem(dyn_rel, i)) dyn_relation[i] = cJSON_GetArrayItem(dyn_rel, i)->valueint;
    }

    cJSON* dyn_mrg = get_json_array(root, "dyn_merged_with");
    for (int i = 0; i < MAX_DYNASTIES; i++) {
        if (dyn_mrg && cJSON_GetArrayItem(dyn_mrg, i)) dyn_merged_with[i] = cJSON_GetArrayItem(dyn_mrg, i)->valueint;
    }
    for (int l = 1; l < MAX_LOCATIONS; l++) {
        int ow = loc_owner_faction_id[l];
        int hops = 0;
        while (ow > 0 && ow < MAX_DYNASTIES && dyn_merged_with[ow] > 0 && dyn_merged_with[ow] < MAX_DYNASTIES && hops++ < MAX_DYNASTIES) {
            ow = dyn_merged_with[ow];
        }
        loc_owner_faction_id[l] = ow;
    }

    cJSON* l_thr = get_json_array(root, "loc_threat");
    for (int i = 0; i < MAX_LOCATIONS; i++) {
        if (l_thr && cJSON_GetArrayItem(l_thr, i)) loc_threat[i] = cJSON_GetArrayItem(l_thr, i)->valueint;
    }

    cJSON* l_inf = get_json_array(root, "loc_influence");
    for (int i = 0; i < MAX_LOCATIONS; i++) {
        if (l_inf && cJSON_GetArrayItem(l_inf, i)) loc_influence[i] = cJSON_GetArrayItem(l_inf, i)->valueint;
    }

    cJSON* m_tmr = get_json_array(root, "active_mandate_timers");
    for (int i = 0; i < MAX_MANDATES; i++) {
        if (active_mandate_timers && m_tmr && cJSON_GetArrayItem(m_tmr, i)) {
            active_mandate_timers[i] = cJSON_GetArrayItem(m_tmr, i)->valueint;
        }
    }

    current_state = (GameState)get_json_int(root, "current_state", (int)STATE_HQ);
    exped_state = (ExpedState)get_json_int(root, "exped_state", (int)EXPED_EVAL_NODE);

    if (exped_state == EXPED_COMBAT_WAIT_TARGET || exped_state == EXPED_COMBAT_CONFIRM_TARGET || exped_state == EXPED_COMBAT_WAIT_MOVE ||
        exped_state == EXPED_INSPECT_TARGET || exped_state == EXPED_LOG_VIEW) {
        exped_state = EXPED_COMBAT_WAIT_SKILL;
    }

    active_quest.location_id = get_json_int(root, "aq_loc", 1);
    active_quest.anomaly_id = get_json_int(root, "aq_anom", 0);
    active_quest.mission_type = get_json_int(root, "aq_type", 1);
    active_quest.target_equity = get_json_int(root, "aq_eq", 1);
    active_quest.distance = get_json_int(root, "aq_dist", 2);
    active_quest.difficulty_modifier = get_json_int(root, "aq_diff", 1);
    active_quest.reward_credits = get_json_int(root, "aq_pay", 250);

    cJSON* g_nodes = get_json_array(root, "grid_nodes");
    for (int i = 0; i < MAX_NODES; i++) {
        grid_nodes[i] = (g_nodes && cJSON_GetArrayItem(g_nodes, i)) ? cJSON_GetArrayItem(g_nodes, i)->valueint : 0;
    }
    current_node = get_json_int(root, "current_node", 0);
    total_nodes = get_json_int(root, "total_nodes", 0);
    distance_remaining = get_json_int(root, "distance_remaining", 0);
    is_extraction = get_json_int(root, "is_extraction", 0);
    grid_scouted = get_json_int(root, "grid_scouted", 0);
    boss_spawned = get_json_int(root, "boss_spawned", 0);
    objective_fight_active = get_json_int(root, "objective_fight_active", 0);
    objective_haul_pending = get_json_int(root, "objective_haul_pending", 0);
    sector_escalation = get_json_int(root, "sector_escalation", 0);
    active_hazard_roll = get_json_int(root, "active_hazard_roll", 0);
    session_salvage_extracted = get_json_int(root, "session_salvage_extracted", 0);
    expedition_telemetry = get_json_int(root, "expedition_telemetry", 0);
    cJSON* eq_nd = get_json_array(root, "eq_next_drift");
    cJSON* eq_ok = get_json_array(root, "eq_outlook_known");
    for (int i = 0; i < 256; i++) {
        if (eq_nd && cJSON_GetArrayItem(eq_nd, i)) eq_next_drift[i] = cJSON_GetArrayItem(eq_nd, i)->valueint;
        if (eq_ok && cJSON_GetArrayItem(eq_ok, i)) eq_outlook_known[i] = cJSON_GetArrayItem(eq_ok, i)->valueint;
        if (i >= 1 && i <= loaded_equity_count && eq_price && eq_price[i] <= 0) eq_outlook_known[i] = 0;
    }
    camp_actions_remaining = get_json_int(root, "camp_actions_remaining", gRules.camp_actions_per_bivouac);

    if (eq_history && eq_hist_count) {
        cJSON* eq_h = get_json_array(root, "eq_history");
        cJSON* entry;
        cJSON_ArrayForEach(entry, eq_h) {
            int eid = get_json_int(entry, "id", 0);
            cJSON* arr = get_json_array(entry, "candles");
            if (eid >= 1 && eid <= loaded_equity_count && arr) {
                int cnt = 0;
                cJSON* c_arr;
                cJSON_ArrayForEach(c_arr, arr) {
                    if (cnt >= 16) break;
                    if (cJSON_IsArray(c_arr) && cJSON_GetArraySize(c_arr) >= 4) {
                        eq_history[eid][cnt].open = cJSON_GetArrayItem(c_arr, 0)->valueint;
                        eq_history[eid][cnt].high = cJSON_GetArrayItem(c_arr, 1)->valueint;
                        eq_history[eid][cnt].low = cJSON_GetArrayItem(c_arr, 2)->valueint;
                        eq_history[eid][cnt].close = cJSON_GetArrayItem(c_arr, 3)->valueint;
                        cnt++;
                    }
                }
                if (cnt > 0) eq_hist_count[eid] = cnt;
            }
        }
    }
    if (item_history && item_hist_count) {
        cJSON* it_h = get_json_array(root, "item_history");
        cJSON* entry;
        cJSON_ArrayForEach(entry, it_h) {
            int iid = get_json_int(entry, "id", 0);
            cJSON* arr = get_json_array(entry, "candles");
            if (iid >= 1 && iid < MAX_ITEMS && arr) {
                int cnt = 0;
                cJSON* c_arr;
                cJSON_ArrayForEach(c_arr, arr) {
                    if (cnt >= 16) break;
                    if (cJSON_IsArray(c_arr) && cJSON_GetArraySize(c_arr) >= 4) {
                        item_history[iid][cnt].open = cJSON_GetArrayItem(c_arr, 0)->valueint;
                        item_history[iid][cnt].high = cJSON_GetArrayItem(c_arr, 1)->valueint;
                        item_history[iid][cnt].low = cJSON_GetArrayItem(c_arr, 2)->valueint;
                        item_history[iid][cnt].close = cJSON_GetArrayItem(c_arr, 3)->valueint;
                        cnt++;
                    }
                }
                if (cnt > 0) item_hist_count[iid] = cnt;
            }
        }
    }

    current_turn_number = get_json_int(root, "current_turn_number", 1);
    combat_combatant_count = get_json_int(root, "combat_combatant_count", 0);
    current_combatant_index = get_json_int(root, "current_combatant_index", 0);
    cJSON* cto = get_json_array(root, "combat_turn_order");
    for (int i = 0; i < MAX_COMBAT_SLOTS * 4; i++) {
        combat_turn_order[i] = (cto && cJSON_GetArrayItem(cto, i)) ? cJSON_GetArrayItem(cto, i)->valueint : -1;
    }

    clear_mod_vars();
    cJSON* mod_data = cJSON_GetObjectItemCaseSensitive(root, "mod_data");
    if (mod_data && cJSON_IsObject(mod_data)) {
        cJSON* mv = NULL;
        cJSON_ArrayForEach(mv, mod_data) {
            if (mv->string && cJSON_IsString(mv) && mv->valuestring) {
                set_mod_var(mv->string, mv->valuestring);
            }
        }
    }

    cJSON_Delete(root);
    generate_quest_board();
    return true;
}

void print_bar(int current, int max, int width, int is_stress, int row, int col) {
    float pct = (max > 0) ? ((float)current / max) : 0.0f;
    if (pct > 1.0f) pct = 1.0f;
    if (pct < 0.0f) pct = 0.0f;
    int filled = (int)(pct * width);

    const char* color = ANSI_COLOR_GREEN;
    if (is_stress) {
        color = (pct >= 0.7f) ? ANSI_COLOR_RED : ((pct >= 0.4f) ? ANSI_COLOR_YELLOW : ANSI_COLOR_RESET);
    } else {
        color = (pct <= 0.3f) ? ANSI_COLOR_RED : ((pct <= 0.6f) ? ANSI_COLOR_YELLOW : ANSI_COLOR_GREEN);
    }

    printf("\033[%d;%dH[", row, col);
    for (int i = 0; i < width; i++) {
        if (i < filled)
            printf("%s#" ANSI_COLOR_RESET, color);
        else
            printf(ANSI_COLOR_RESET "-");
    }
    printf("]");
}

void engine_fatal_error(const char* title, const char* message) {
    FILE* fp = fopen("crash.log", "a");
    if (fp) {
        fprintf(fp, "[FATAL] %s: %s\n", title, message);
        fclose(fp);
    }
#ifdef USE_SDL
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, title, message, NULL);
#else
    fprintf(stderr, ">> FATAL [%s]: %s\n", title, message);
#endif
    exit(EXIT_FAILURE);
}

static void print_matrix_line(int row, int col, const char* fmt, ...) {
    char buf[1024];
    va_list args;
    va_start(args, fmt);
    vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);

    if (g_matrix_buf_active) {
        char padded[512];
        int indent = (col > ui_menu_x) ? (col - ui_menu_x) : 0;
        if (indent > 32) indent = 32;
        snprintf(padded, sizeof(padded), "%*s%s", indent, "", buf);
        matrix_buf_set(row, padded);
        return;
    }

    if (row > ui_matrix_bottom || col > ui_matrix_right) return;
    int max_w = ui_matrix_right - col + 1;
    printf("\033[%d;%dH", row, col);
    int vis = print_clipped_ansi(buf, max_w);
    printf("\033[0m");
    if (current_state != STATE_MAIN_MENU && vis < max_w) printf("%*s", max_w - vis, "");
}

static void clear_matrix_tail(int from_row) {
    if (g_matrix_buf_active) return;
    int w = ui_matrix_right - ui_menu_x + 1;
    if (w <= 0) return;
    for (int r = from_row; r <= ui_matrix_bottom; r++) {
        printf("\033[%d;%dH%*s", r, ui_menu_x, w, "");
    }
}

static void print_panel_line(int row, int col, int max_w, int max_y, const char* fmt, ...) {
    if (row >= max_y || max_w <= 0) return;
    char buf[512];
    va_list args;
    va_start(args, fmt);
    vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);
    printf("\033[%d;%dH", row, col);
    int vis = print_clipped_ansi(buf, max_w);
    printf("\033[0m");
    if (vis < max_w) printf("%*s", max_w - vis, "");
}

void print_ui_option(int item_index, int active_index, const char* text, int* row) {
    if (!row) return;
    if (!g_matrix_buf_active && *row > ui_matrix_bottom) return;

    char num_tag[8] = "   ";
    if (item_index >= 1 && item_index <= 9) {
        snprintf(num_tag, sizeof(num_tag), "[%d]", item_index);
    }

    int max_text = ui_matrix_right - ui_menu_x - 7;
    if (max_text < 8) max_text = 8;

    char wrapped[4][MAX_LINE_LEN] = {{0}};
    int wc = wrap_text_to_panel_max(text, max_text, wrapped, 4);
    if (wc < 1) wc = 1;

    bool is_active = (item_index == active_index);
    if (g_matrix_buf_active && is_active) g_active_row_start = *row - ui_matrix_top;

    for (int w = 0; w < wc; w++) {
        if (!g_matrix_buf_active && *row > ui_matrix_bottom) break;

        if (g_matrix_buf_active) {
            char line_buf[512];
            if (w == 0) {
                if (is_active)
                    snprintf(line_buf, sizeof(line_buf), "\033[7m>> %s %s", num_tag, wrapped[w]);
                else
                    snprintf(line_buf, sizeof(line_buf), "   \033[90m%s\033[0m %s", num_tag, wrapped[w]);
            } else {
                if (is_active)
                    snprintf(line_buf, sizeof(line_buf), "\033[7m       %s", wrapped[w]);
                else
                    snprintf(line_buf, sizeof(line_buf), "       %s", wrapped[w]);
            }
            if (is_active) {
                int cur_vis = get_visible_length(line_buf);
                int full_w = ui_matrix_right - ui_menu_x + 1;
                int pad = full_w - cur_vis;
                size_t len = strlen(line_buf);
                while (pad-- > 0 && len + 5 < sizeof(line_buf)) line_buf[len++] = ' ';
                snprintf(line_buf + len, sizeof(line_buf) - len, "\033[0m");
            }
            matrix_buf_set(*row, line_buf);
            (*row)++;
        } else {
            int vis = 0;
            if (w == 0) {
                if (is_active)
                    printf("\033[%d;%dH\033[7m>> %s ", *row, ui_menu_x, num_tag);
                else
                    printf("\033[%d;%dH   \033[90m%s\033[0m ", *row, ui_menu_x, num_tag);
            } else {
                if (is_active)
                    printf("\033[%d;%dH\033[7m       ", *row, ui_menu_x);
                else
                    printf("\033[%d;%dH       ", *row, ui_menu_x);
            }
            vis = print_clipped_ansi(wrapped[w], max_text);
            printf("\033[0m");
            if (current_state != STATE_MAIN_MENU && vis < max_text) printf("%*s", max_text - vis, "");
            (*row)++;
        }
    }

    if (g_matrix_buf_active && is_active) g_active_row_end = (*row - 1) - ui_matrix_top;
}

int get_visible_length(const char* str) {
    int len = 0;
    bool in_ansi = false;
    for (int i = 0; str[i] != '\0'; i++) {
        unsigned char ch = (unsigned char)str[i];
        if (ch == '\033') {
            in_ansi = true;
            continue;
        }
        if (in_ansi) {
            if ((ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z')) {
                in_ansi = false;
            }
            continue;
        }
        if (ch == '\r' || ch == '\n') continue;
        if ((ch & 0xC0) != 0x80) {
            len++;
        }
    }
    return len;
}

void draw_box(int x, int y, int w, int h, const char* title, bool highlight) {
    const char* col = highlight ? gTheme.accent_color : gTheme.border_color;
    printf("\033[%d;%dH%s%s", y, x, col, gTheme.box_tl);
    int used = 2;
    if (title && title[0] != '\0' && w > 6) {
        printf("%s ", gTheme.box_h);
        int tvis = print_clipped_ansi(title, w - 6);
        printf("%s ", col);
        used += 3 + tvis;
    }
    for (int i = 0; i < w - used; i++) printf("%s", gTheme.box_h);
    printf("%s\033[0m", gTheme.box_tr);
    for (int r = 1; r < h - 1; r++) {
        printf("\033[%d;%dH%s%s\033[0m", y + r, x, col, gTheme.box_v);
        printf("\033[%d;%dH%s%s\033[0m", y + r, x + w - 1, col, gTheme.box_v);
    }
    printf("\033[%d;%dH%s%s", y + h - 1, x, col, gTheme.box_bl);
    for (int i = 0; i < w - 2; i++) printf("%s", gTheme.box_h);
    printf("%s\033[0m", gTheme.box_br);
}

void render_panel_content(UIPanel* p, int x, int y, int max_w, int max_h) {
    int r = y;

    if (strcmp(p->id, "uplink") == 0) {
        render_uplink_log(x, y, max_w, max_h);
        return;
    } else if (strcmp(p->id, "ledger") == 0) {
        if (current_state == STATE_HQ || current_state == STATE_BRIEFING || current_state == STATE_EMBARK) {
            print_panel_line(r++, x, max_w, y + max_h, "\033[36mTreasury:\033[0m %d cr", c_credits[0]);
            if (gRules.feature_audit) {
                const char* cyc_col = (global_debt_cycle <= 1) ? ANSI_COLOR_RED : (global_debt_cycle == 2) ? ANSI_COLOR_YELLOW : "\033[35m";
                print_panel_line(r++, x, max_w, y + max_h, "%sAudit In:\033[0m %d %s", cyc_col, global_debt_cycle,
                                 (global_debt_cycle == 1) ? "run" : "runs");
                print_panel_line(r++, x, max_w, y + max_h, "\033[31mAudit Quota:\033[0m %d cr", audit_quota);
            }
            print_panel_line(r++, x, max_w, y + max_h, "\033[36mIntel:\033[0m %d", c_cargo_intel[0]);
            print_panel_line(r++, x, max_w, y + max_h, "");
            int current_cargo = 0;
            for (int i = 1; i < MAX_ITEMS; i++) current_cargo += ship_cargo[i];
            print_panel_line(r++, x, max_w, y + max_h, "\033[90mHold Capacity:\033[0m %d/%d", current_cargo, ship_max_cargo);
            for (int i = 1; i < MAX_ITEMS && r < y + max_h; i++) {
                if (item_name[i][0] != '\0') {
                    print_panel_line(r++, x, max_w, y + max_h, "\033[90m%s:\033[0m %d", item_name[i], ship_cargo[i]);
                }
            }
        } else {
            print_panel_line(r++, x, max_w, y + max_h, "\033[90mMomentum:\033[0m %d/%d", squad_momentum, gRules.max_momentum);
            print_panel_line(r++, x, max_w, y + max_h, "\033[90mSector Esc.:\033[0m %d", sector_escalation);
            print_panel_line(r++, x, max_w, y + max_h, "\033[90mGrid Node:\033[0m %d/%d", current_node + 1, total_nodes);
            if (active_quest.anomaly_id > 0 && active_quest.anomaly_id < MAX_ANOMALIES && r < y + max_h) {
                print_panel_line(r++, x, max_w, y + max_h, "\033[35mAnomaly:\033[0m %s", anom_name[active_quest.anomaly_id]);
            }

            if (r < y + max_h) print_panel_line(r++, x, max_w, y + max_h, "\033[36mIntel:\033[0m %d", c_cargo_intel[0]);
            if (r < y + max_h) {
                int t_eq = get_sector_controlling_equity(active_quest.location_id);
                if (t_eq > 0) {
                    if (expedition_telemetry >= 100) {
                        print_panel_line(r++, x, max_w, y + max_h, "\033[1;32mTelemetry [%s]:\033[0m 100/100 \033[32m[OUTLOOK READY]\033[0m",
                                         eq_ticker[t_eq]);
                    } else {
                        print_panel_line(r++, x, max_w, y + max_h, "\033[36mTelemetry [%s]:\033[0m %d/100 \033[90m(-> Outlook)\033[0m",
                                         eq_ticker[t_eq], expedition_telemetry);
                    }
                } else {
                    print_panel_line(r++, x, max_w, y + max_h, "\033[90mTelemetry: N/A (No Corp)\033[0m");
                }
            }
            if (r < y + max_h) {
                char grid_buf[512] = "";
                for (int n = 0; n < total_nodes; n++) {
                    const char* tok = "\033[90m[.]\033[0m";
                    if (n == current_node)
                        tok = "\033[1;36m[@]\033[0m";
                    else if (n < current_node)
                        tok = "\033[90m[x]\033[0m";
                    else if (grid_scouted == 0)
                        tok = "\033[90m[?]\033[0m";
                    else {
                        int nt = grid_nodes[n];
                        if (nt == 1)
                            tok = "\033[31m[!]\033[0m";
                        else if (nt == 2)
                            tok = "\033[33m[~]\033[0m";
                        else if (nt == 3)
                            tok = "\033[1;31m[B]\033[0m";
                        else if (nt == 4)
                            tok = "\033[32m[C]\033[0m";
                        else if (nt == 5)
                            tok = "\033[35m[*]\033[0m";
                    }
                    strncat(grid_buf, tok, sizeof(grid_buf) - strlen(grid_buf) - 1);
                }
                print_panel_line(r++, x, max_w, y + max_h, "%s", grid_buf);
            }
            if (is_extraction && r < y + max_h) {
                print_panel_line(r++, x, max_w, y + max_h, "\033[1;32m[ EXTRACTION READY ]\033[0m");
            }
            print_panel_line(r++, x, max_w, y + max_h, "");
            int current_cargo = 0;
            for (int i = 1; i < MAX_ITEMS; i++) current_cargo += ship_cargo[i];
            if (r < y + max_h) print_panel_line(r++, x, max_w, y + max_h, "\033[90mSecured Cargo:\033[0m %d/%d", current_cargo, ship_max_cargo);
            for (int i = 1; i < MAX_ITEMS && r < y + max_h; i++) {
                if (item_name[i][0] != '\0' && ship_cargo[i] > 0) {
                    print_panel_line(r++, x, max_w, y + max_h, "\033[90m%s:\033[0m %d", item_name[i], ship_cargo[i]);
                }
            }
        }
    } else if (strcmp(p->id, "vanguard") == 0) {
        static int last_id[MAX_COMBAT_SLOTS] = {0};
        static int last_hp[MAX_COMBAT_SLOTS] = {0};
        static int last_st[MAX_COMBAT_SLOTS] = {0};

        int active_count = 0;
        for (int s = 0; s < MAX_COMBAT_SLOTS; s++) {
            int id = active_party[s];
            if (id > 0 && c_crew_active[id] == 1) active_count++;
        }

        if (active_count == 0) {
            if (r < y + max_h) print_panel_line(r++, x, max_w, y + max_h, "\033[90mNo indentures assigned.\033[0m");
            while (r < y + max_h) print_panel_line(r++, x, max_w, y + max_h, "");
            return;
        }

        int lines_per_unit = (active_count * 4 <= max_h) ? 4 : (active_count * 2 <= max_h) ? 2 : 1;

        for (int s = 0; s < MAX_COMBAT_SLOTS && r < y + max_h; s++) {
            int id = active_party[s];
            if (id > 0 && c_crew_active[id] == 1) {
                if (c_crew_health[id] < 0 || c_is_wreckage[id] == 1) {
                    if (c_is_wreckage[id] == 1) {
                        print_panel_line(r++, x, max_w, y + max_h, "\033[90m[%d] Corpse of %s (HP:%d)\033[0m", s + 1, get_hero_name(id),
                                         c_crew_health[id]);
                    } else {
                        print_panel_line(r++, x, max_w, y + max_h, "\033[90m[%d] Corpse of %s\033[0m", s + 1, get_hero_name(id));
                    }
                    int blanks = (lines_per_unit == 4) ? 3 : (lines_per_unit == 2 ? 1 : 0);
                    for (int k = 0; k < blanks; k++) print_panel_line(r++, x, max_w, y + max_h, "");
                    continue;
                }
                int d_hp = (last_id[s] == id) ? (c_crew_health[id] - last_hp[s]) : 0;
                int d_st = (last_id[s] == id) ? (c_crew_stress[id] - last_st[s]) : 0;

                char hp_delta[24] = "", st_delta[24] = "";
                if (d_hp != 0) snprintf(hp_delta, sizeof(hp_delta), " %s(%+d)\033[0m", (d_hp > 0) ? ANSI_COLOR_GREEN : ANSI_COLOR_RED, d_hp);
                if (d_st != 0) snprintf(st_delta, sizeof(st_delta), " %s(%+d)\033[0m", (d_st > 0) ? ANSI_COLOR_RED : ANSI_COLOR_GREEN, d_st);

                char tags[160] = "";
                if (c_deaths_door[id] == 1)
                    snprintf(tags + strlen(tags), sizeof(tags) - strlen(tags), ANSI_COLOR_RED "[DEATH-RATTLE]" ANSI_COLOR_RESET " ");
                if (c_token_block[id] > 0) snprintf(tags + strlen(tags), sizeof(tags) - strlen(tags), "\033[36m[BLK:%d]\033[0m ", c_token_block[id]);
                if (c_token_vuln[id] > 0) snprintf(tags + strlen(tags), sizeof(tags) - strlen(tags), "\033[31m[VULN]\033[0m ");
                if (c_token_blind[id] > 0) snprintf(tags + strlen(tags), sizeof(tags) - strlen(tags), "\033[33m[BLND]\033[0m ");
                if (c_stealth_dur[id] > 0) snprintf(tags + strlen(tags), sizeof(tags) - strlen(tags), "\033[90m[STLH]\033[0m ");
                if (c_guard_dur[id] > 0) snprintf(tags + strlen(tags), sizeof(tags) - strlen(tags), "\033[32m[GRD]\033[0m ");
                for (int st = 1; st <= loaded_status_count; st++) {
                    if (c_status_dur[id][st] > 0) {
                        snprintf(tags + strlen(tags), sizeof(tags) - strlen(tags), "\033[35m[%.3s:%d]\033[0m ", stat_name[st], c_status_dur[id][st]);
                    }
                }
                if (lines_per_unit == 4 && r + 2 < y + max_h) {
                    print_panel_line(r++, x, max_w, y + max_h, "\033[1;37m[%d] %s\033[0m", s + 1, get_hero_name(id));
                    print_panel_line(r++, x, max_w, y + max_h, "\033[36mHP:\033[0m %d/%d%s", c_crew_health[id], get_max_hp(id), hp_delta);
                    if (c_crew_stress[id] < 0) {
                        print_panel_line(r++, x, max_w, y + max_h, "\033[33mFervor:\033[0m +%d%s", -c_crew_stress[id], st_delta);
                    } else {
                        print_panel_line(r++, x, max_w, y + max_h, "\033[31mDread:\033[0m %d/100%s", c_crew_stress[id], st_delta);
                    }
                    if (tags[0] != '\0' && r < y + max_h) {
                        print_panel_line(r++, x, max_w, y + max_h, "%s", tags);
                    } else {
                        print_panel_line(r++, x, max_w, y + max_h, "");
                    }
                } else if (lines_per_unit == 2 && r + 1 < y + max_h) {
                    print_panel_line(r++, x, max_w, y + max_h, "\033[1;37m[%d] %s\033[0m", s + 1, get_hero_name(id));
                    print_panel_line(r++, x, max_w, y + max_h, "\033[36mHP:\033[0m%d/%d%s \033[31mDR:\033[0m%d%s", c_crew_health[id], get_max_hp(id),
                                     hp_delta, c_crew_stress[id], st_delta);
                } else {
                    int nw = max_w - 18;
                    if (nw < 10) nw = 10;
                    print_panel_line(r++, x, max_w, y + max_h, "\033[1;37m[%d] %-*.*s\033[0m \033[36m%d/%d\033[0m \033[31mD:%d\033[0m", s + 1, nw, nw,
                                     get_hero_name(id), c_crew_health[id], get_max_hp(id), c_crew_stress[id]);
                }

                last_id[s] = id;
                last_hp[s] = c_crew_health[id];
                last_st[s] = c_crew_stress[id];
            } else {
                last_id[s] = 0;
            }
        }
    } else if (p->lua_hook[0] != '\0') {
        for (int row = 0; row < max_h; row++) print_panel_line(y + row, x, max_w, y + max_h, "");
        render_lua_panel(p->lua_hook, x, y, max_h);
        return;
    }
    while (r < y + max_h) {
        print_panel_line(r++, x, max_w, y + max_h, "");
    }
}

void draw_overlay_box(int x, int y, int w, int h, const char* title, bool is_critical) {
    if (w < 4 || h < 3) return;
    const char* tl = is_critical ? gTheme.crit_tl : gTheme.box_tl;
    const char* tr = is_critical ? gTheme.crit_tr : gTheme.box_tr;
    const char* bl = is_critical ? gTheme.crit_bl : gTheme.box_bl;
    const char* br = is_critical ? gTheme.crit_br : gTheme.box_br;
    const char* hz = is_critical ? gTheme.crit_h : gTheme.box_h;
    const char* vt = is_critical ? gTheme.crit_v : gTheme.box_v;
    const char* col = is_critical ? gTheme.crit_color : gTheme.border_color;
    const char* bg = "\033[48;2;12;12;16m";

    printf("\033[%d;%dH%s%s%s", y, x, bg, col, tl);
    int used = 2;
    if (title && title[0] != '\0' && w > 6) {
        printf("%s %s", hz, gTheme.accent_color);
        int tvis = print_clipped_ansi(title, w - 6);
        printf("%s%s ", bg, col);
        used += 3 + tvis;
    }
    for (int i = 0; i < w - used; i++) printf("%s", hz);
    printf("%s\033[0m", tr);

    for (int r = 1; r < h - 1; r++) {
        printf("\033[%d;%dH%s%s%s%*s%s%s\033[0m", y + r, x, bg, col, vt, w - 2, "", col, vt);
    }

    printf("\033[%d;%dH%s%s%s", y + h - 1, x, bg, col, bl);
    for (int i = 0; i < w - 2; i++) printf("%s", hz);
    printf("%s\033[0m", br);
}

#define MOD_WIN_VIS_OPTS 10

static void mod_window_render(const ModWindow* win, int term_w, int term_h) {
    if (!win->is_open) return;

    int box_w = (win->width > 0) ? win->width : 60;
    if (box_w < 30) box_w = 30;
    if (box_w > term_w - 4) box_w = term_w - 4;
    int inner_w = box_w - 4;

    int vis_opts = (win->option_count > MOD_WIN_VIS_OPTS) ? MOD_WIN_VIS_OPTS : win->option_count;
    int gap = (win->line_count > 0 && vis_opts > 0) ? 1 : 0;
    int box_h = 2 + win->line_count + gap + vis_opts + 2;  // +2 for blank row + footer
    if (box_h > term_h - 2) box_h = term_h - 2;

    int start_x = (term_w - box_w) / 2;
    int start_y = (term_h - box_h) / 2;
    if (start_x < 1) start_x = 1;
    if (start_y < 1) start_y = 1;

    draw_overlay_box(start_x, start_y, box_w, box_h, win->title, win->is_critical);

    int r = start_y + 1;
    int max_r = start_y + box_h - 3;

    for (int i = 0; i < win->line_count && r <= max_r; i++) {
        printf("\033[%d;%dH", r++, start_x + 2);
        print_clipped_ansi(win->lines[i], inner_w);
        printf("\033[0m");
    }
    if (gap && r <= max_r) r++;

    for (int row = 0; row < vis_opts && r <= max_r; row++) {
        int idx = win->scroll + row;
        if (idx >= win->option_count) break;
        const ModWindowOpt* opt = &win->options[idx];
        int ow = (inner_w > 2) ? (inner_w - 2) : 1;
        printf("\033[%d;%dH", r++, start_x + 2);
        int vis = 0;
        if (opt->disabled) {
            printf("%s  ", gTheme.muted_color);
            vis = print_clipped_ansi(opt->label, ow);
            if (vis < ow) printf("%*s", ow - vis, "");
            printf("\033[0m");
        } else if (idx == win->cursor) {
            printf("\033[7m> ");
            vis = print_clipped_ansi(opt->label, ow);
            if (vis < ow) printf("%*s", ow - vis, "");
            printf("\033[0m");
        } else {
            printf("  ");
            vis = print_clipped_ansi(opt->label, ow);
            if (vis < ow) printf("%*s", ow - vis, "");
            printf("\033[0m");
        }
    }

    char def_foot[96];
    const char* foot = win->footer;
    if (foot[0] == '\0') {
        snprintf(def_foot, sizeof(def_foot), "[%s/%s] Move  [Enter] Pick%s", kb_label(KB_UP), kb_label(KB_DOWN),
                 win->closable ? "  [Esc] Close" : "");
        foot = def_foot;
    }
    printf("\033[%d;%dH%s%-*.*s\033[0m", start_y + box_h - 2, start_x + 2, gTheme.muted_color, inner_w, inner_w, foot);
}

void draw_gothic_panel(int start_x, int start_y, const char lines[][MAX_LINE_LEN], int line_count, bool is_critical) {
    if (g_matrix_buf_active) {
        if (line_count <= 0) return;
        int avail_w = ui_matrix_right - start_x - 4;
        if (avail_w < 8) return;
        int max_width = 0;
        for (int i = 0; i < line_count; i++) {
            int len = get_visible_length(lines[i]);
            if (len > max_width) max_width = len;
        }
        if (max_width > avail_w) max_width = avail_w;

        const char* tl = is_critical ? gTheme.crit_tl : gTheme.box_tl;
        const char* tr = is_critical ? gTheme.crit_tr : gTheme.box_tr;
        const char* bl = is_critical ? gTheme.crit_bl : gTheme.box_bl;
        const char* br = is_critical ? gTheme.crit_br : gTheme.box_br;
        const char* h = is_critical ? gTheme.crit_h : gTheme.box_h;
        const char* v = is_critical ? gTheme.crit_v : gTheme.box_v;
        const char* fc = is_critical ? gTheme.crit_color : gTheme.border_color;

        char row_buf[512];
        int p = snprintf(row_buf, sizeof(row_buf), "%s%s", fc, tl);
        for (int i = 0; i < max_width + 2 && p < 490; i++) p += snprintf(row_buf + p, sizeof(row_buf) - p, "%s", h);
        snprintf(row_buf + p, sizeof(row_buf) - p, "%s\033[0m", tr);
        matrix_buf_set(start_y, row_buf);

        for (int i = 0; i < line_count; i++) {
            int vis = get_visible_length(lines[i]);
            int pad = (vis < max_width) ? (max_width - vis) : 0;
            snprintf(row_buf, sizeof(row_buf), "%s%s \033[0m%s\033[0m%*s %s%s\033[0m", fc, v, lines[i], pad, "", fc, v);
            matrix_buf_set(start_y + 1 + i, row_buf);
        }

        p = snprintf(row_buf, sizeof(row_buf), "%s%s", fc, bl);
        for (int i = 0; i < max_width + 2 && p < 490; i++) p += snprintf(row_buf + p, sizeof(row_buf) - p, "%s", h);
        snprintf(row_buf + p, sizeof(row_buf) - p, "%s\033[0m", br);
        matrix_buf_set(start_y + 1 + line_count, row_buf);
        return;
    }

    if (start_y > ui_matrix_bottom || line_count <= 0) return;

    int avail_w = ui_matrix_right - start_x - 4;
    if (avail_w < 8) return;

    int vis_lines = line_count;
    if (start_y + 1 + vis_lines > ui_matrix_bottom) {
        vis_lines = ui_matrix_bottom - start_y - 1;
    }
    if (vis_lines < 1) return;

    int max_width = 0;
    for (int i = 0; i < vis_lines; i++) {
        int len = get_visible_length(lines[i]);
        if (len > max_width) max_width = len;
    }
    if (max_width > avail_w) max_width = avail_w;

    const char* tl = is_critical ? gTheme.crit_tl : gTheme.box_tl;
    const char* tr = is_critical ? gTheme.crit_tr : gTheme.box_tr;
    const char* bl = is_critical ? gTheme.crit_bl : gTheme.box_bl;
    const char* br = is_critical ? gTheme.crit_br : gTheme.box_br;
    const char* h = is_critical ? gTheme.crit_h : gTheme.box_h;
    const char* v = is_critical ? gTheme.crit_v : gTheme.box_v;
    const char* frame_col = is_critical ? gTheme.crit_color : gTheme.border_color;

    bool draw_shadow = (start_y + 2 + vis_lines <= ui_matrix_bottom);

    int right_pad_top = ui_matrix_right - (start_x + max_width + 3);
    int right_pad_sh = ui_matrix_right - (start_x + max_width + 4);
    printf("\033[%d;%dH%s%s", start_y, start_x, frame_col, tl);
    for (int i = 0; i < max_width + 2; i++) printf("%s", h);
    printf("%s" ANSI_COLOR_RESET, tr);
    if (right_pad_top > 0) printf("%*s", right_pad_top, "");

    for (int i = 0; i < vis_lines; i++) {
        int current_y = start_y + 1 + i;

        printf("\033[%d;%dH%s%s " ANSI_COLOR_RESET, current_y, start_x, frame_col, v);
        int printed = print_clipped_ansi(lines[i], max_width);
        printf(ANSI_COLOR_RESET);

        for (int p = printed; p < max_width; p++) printf(" ");
        printf(" %s%s" ANSI_COLOR_RESET, frame_col, v);

        if (draw_shadow && i > 0) {
            printf("\033[90m%s\033[0m", gTheme.shadow);
            if (right_pad_sh > 0) printf("%*s", right_pad_sh, "");
        } else if (right_pad_top > 0) {
            printf("%*s", right_pad_top, "");
        }
    }

    printf("\033[%d;%dH%s%s", start_y + 1 + vis_lines, start_x, frame_col, bl);
    for (int i = 0; i < max_width + 2; i++) printf("%s", h);
    printf("%s" ANSI_COLOR_RESET, br);
    if (draw_shadow) {
        printf("\033[90m%s\033[0m", gTheme.shadow);
        if (right_pad_sh > 0) printf("%*s", right_pad_sh, "");
        printf("\033[%d;%dH \033[90m", start_y + 2 + vis_lines, start_x);
        for (int i = 0; i < max_width + 4; i++) printf("%s", gTheme.shadow);
        printf("\033[0m");
        if (right_pad_sh > 0) printf("%*s", right_pad_sh, "");
    } else if (right_pad_top > 0) {
        printf("%*s", right_pad_top, "");
    }
}

int wrap_text_to_panel(const char* input, int max_line_width, char output[][MAX_LINE_LEN]) {
    return wrap_text_to_panel_max(input, max_line_width, output, MAX_PANEL_LINES);
}

extern int get_dragoon_charged(int id);

static void format_pos_quirk(int pq_id, char* out, size_t max_len) {
    if (!out || max_len == 0) return;
    if (pq_id <= 0 || pq_id >= MAX_POS_QUIRKS || !quirk_pos_name || quirk_pos_name[pq_id][0] == '\0') {
        snprintf(out, max_len, "None");
        return;
    }
    char fx[64] = "";
    int pos = 0;
    if (quirk_pos_dmg && quirk_pos_dmg[pq_id] != 0 && pos < (int)sizeof(fx) - 1) {
        int n = snprintf(fx + pos, sizeof(fx) - (size_t)pos, "%s%+d Dmg", pos ? ", " : "", quirk_pos_dmg[pq_id]);
        if (n > 0) pos += (n < (int)sizeof(fx) - pos) ? n : ((int)sizeof(fx) - 1 - pos);
    }
    if (quirk_pos_hp && quirk_pos_hp[pq_id] != 0 && pos < (int)sizeof(fx) - 1) {
        int n = snprintf(fx + pos, sizeof(fx) - (size_t)pos, "%s%+d HP", pos ? ", " : "", quirk_pos_hp[pq_id]);
        if (n > 0) pos += (n < (int)sizeof(fx) - pos) ? n : ((int)sizeof(fx) - 1 - pos);
    }
    if (quirk_pos_fervor && quirk_pos_fervor[pq_id] != 0 && pos < (int)sizeof(fx) - 1) {
        int n = snprintf(fx + pos, sizeof(fx) - (size_t)pos, "%s+%d Ferv", pos ? ", " : "", quirk_pos_fervor[pq_id]);
        if (n > 0) pos += (n < (int)sizeof(fx) - pos) ? n : ((int)sizeof(fx) - 1 - pos);
    }

    if (fx[0] != '\0')
        snprintf(out, max_len, "%s (%s)", quirk_pos_name[pq_id], fx);
    else
        snprintf(out, max_len, "%s", quirk_pos_name[pq_id]);
}

static void format_neg_quirk(int nq_id, char* out, size_t max_len) {
    if (!out || max_len == 0) return;
    if (nq_id <= 0 || nq_id >= MAX_NEG_QUIRKS || !quirk_neg_name || quirk_neg_name[nq_id][0] == '\0') {
        snprintf(out, max_len, "None");
        return;
    }
    int mult = (quirk_neg_stress_mult) ? quirk_neg_stress_mult[nq_id] : 1;
    if (mult > 1)
        snprintf(out, max_len, "%s (%dx Dread)", quirk_neg_name[nq_id], mult);
    else
        snprintf(out, max_len, "%s", quirk_neg_name[nq_id]);
}

static const char* get_calling_summary(int cls_id) {
    switch (cls_id) {
        case 1:
            return "Siege-Ram: +1 Start Block, +35% DMG vs Armor/Wreckage, Wreck kills +10 Mom/+1 Blk";
        case 2:
            return "Field Recon: Hits +8 Telemetry (+15 Crit/Lock -> Corp Outlook), R1 +15% Crit";
        case 3:
            return "Voltaic Conduit: Ignores MW Overload, -10% Plasma Armor, +4 Arc vs DoT foes";
        case 4:
            return "Shock-Lancer: Moving ranks charges +25% DMG & +10% Crit on next strike";
        case 5:
            return "Shield-Bearer: Blocked/Guarded hits grant +5 Mom; Riposte deals 100% DMG";
        case 6:
            return "Anathema: +25% DMG vs Dread-casters & Bosses; Crits relieve -6 ally Dread";
        case 7:
            return "Void-Reaver: +20% Crit vs Bleed/Vuln/<50% HP; kills plunder +25 cr";
        case 8:
            return "Pack-Hunter: +20% DMG in Ranks 2-3; hitting Bleed/Locked foes heals +4 HP";
        case 9:
            return "Chirurgeon: Heals on <50% HP allies gain +35% & +1 Block; DoT purge -6 Dread";
        case 10:
            return "Ballistic Zero: +3 ACC/+10% DMG per rank back from R1 (R1: -15% DMG)";
        case 11:
            return "Martyr's Ledger: Scales DMG/Crit with missing HP; 50+ Dread or Scar: +25% DMG";
        case 12:
            return "Charter Factor: +10 Start Mom, buffs +5 Mom, +5% DMG/+3% Crit per Patent";
        default:
            return "Frontier Indenture";
    }
}

static int main_count_active_patents(void) {
    int cnt = 0;
    if (!eq_patent_type || !eq_patent_shares || !eq_shares_owned) return 0;
    for (int i = 1; i <= loaded_equity_count; i++) {
        if (eq_patent_type[i] > 0 && eq_patent_shares[i] > 0 && eq_shares_owned[i] >= eq_patent_shares[i]) cnt++;
    }
    return cnt;
}

static void calc_attack_preview(int attacker_id, int target_id, int target_slot, int skill_id, int* out_hit, int* out_min_dmg, int* out_max_dmg,
                                int* out_crit, int* out_crit_dmg) {
    int acc_mod = skill_acc_mod[skill_id];
    int dmg_mod_percent = skill_slot_dmg_mod[skill_id][target_slot];
    int crit_mod = skill_crit_mod[skill_id];

    if (c_crew_stress[attacker_id] < 0) crit_mod += 5;
    if (c_is_canonized[attacker_id] == 1 && c_mutilation[attacker_id] > 0 && c_mutilation[attacker_id] < MAX_MUTILATIONS) {
        int m_id = c_mutilation[attacker_id];
        dmg_mod_percent += mut_canon_dmg_mod[m_id];
        crit_mod += mut_canon_crit_mod[m_id];
    }
    if (c_token_blind[attacker_id] > 0) acc_mod -= gRules.token_blind_acc_pen;

    int aid = active_quest.anomaly_id;
    int anom_ddg = (anom_dodge_mod && aid >= 0 && aid < MAX_ANOMALIES) ? anom_dodge_mod[aid] : 0;
    int target_dodge = c_dodge[target_id] + anom_ddg;

    int armor_shred_total = 0, atk_frenzy = 0, tgt_frenzy = 0;
    bool target_gyro = false, attacker_gyro = false, is_paranoid = false;
    for (int s = 1; s <= loaded_status_count; s++) {
        if (c_status_dur[target_id][s] > 0) {
            target_dodge += (stat_dodge_mod[s] * c_status_mag[target_id][s]);
            if (stat_gyroscopic_lock[s] == 1) target_gyro = true;
            if (stat_armor_shred[s] > 0) armor_shred_total += (stat_armor_shred[s] * c_status_mag[target_id][s]);
            if (stat_is_blood_frenzy[s] == 1) tgt_frenzy += c_status_mag[target_id][s];
        }
        if (c_status_dur[attacker_id][s] > 0) {
            if (stat_gyroscopic_lock[s] == 1) attacker_gyro = true;
            if (stat_paranoia[s] == 1) is_paranoid = true;
            if (stat_is_blood_frenzy[s] == 1) atk_frenzy += c_status_mag[attacker_id][s];
        }
    }
    if (target_gyro) target_dodge = -100;
    if (attacker_gyro) acc_mod += 100;

    int atk_slot = -1;
    for (int p = 0; p < gRules.combat_slots; p++) {
        if (active_party[p] == attacker_id) {
            atk_slot = p;
            break;
        }
    }
    int atk_cls = (atk_slot != -1) ? c_crew_faction[attacker_id] : 0;

    if (atk_cls != 3) acc_mod -= get_power_acc_penalty();
    if (atk_cls == 10 && atk_slot > 0) acc_mod += (3 * atk_slot);
    if (c_token_combo[target_id] > 0) acc_mod += 10;

    int hit_chance = c_acc[attacker_id] + acc_mod - target_dodge;
    int max_hit = (target_gyro || attacker_gyro) ? 100 : 95;
    if (hit_chance > max_hit) hit_chance = max_hit;
    if (hit_chance < 5) hit_chance = 5;

    bool tgt_bleed = false;
    for (int s = 1; s <= loaded_status_count; s++) {
        if (c_status_dur[target_id][s] > 0 && (stat_resist_type[s] == 1 || stat_is_laceration[s] == 1)) tgt_bleed = true;
    }
    if (atk_slot != -1 && c_crew_stress[attacker_id] >= 50 && c_crew_stress[attacker_id] < 100) {
        crit_mod += 10;
    }
    if (atk_cls == 1 && (c_is_wreckage[target_id] == 1 || c_res_breach[target_id] >= 35)) {
        dmg_mod_percent += 35;
    } else if (atk_cls == 2 && current_turn_number == 1) {
        crit_mod += 15;
    } else if (atk_cls == 4 && get_dragoon_charged(attacker_id) == 1) {
        dmg_mod_percent += 25;
        crit_mod += 10;
    } else if (atk_cls == 6 && c_is_wreckage[target_id] == 0) {
        int ef = c_crew_faction[target_id];
        if (ef > 0 && ef < MAX_ENEMIES && (e_bp_target_priority[ef] == 4 || (e_bp_tier[ef] == 3 && e_bp_actions[ef] >= 2))) {
            dmg_mod_percent += 25;
        }
    } else if (atk_cls == 7) {
        int t_mhp = (c_is_wreckage[target_id] == 1) ? e_bp_hp[0] : (c_max_hp[target_id] > 0 ? c_max_hp[target_id] : 1);
        if (c_token_vuln[target_id] > 0 || tgt_bleed || (c_crew_health[target_id] * 2 < t_mhp)) crit_mod += 20;
    } else if (atk_cls == 8 && (atk_slot == 1 || atk_slot == 2)) {
        dmg_mod_percent += 20;
    } else if (atk_cls == 10) {
        dmg_mod_percent += (atk_slot == 0) ? -15 : (10 * atk_slot);
    } else if (atk_cls == 11) {
        int mhp = get_max_hp(attacker_id);
        int miss_pct = (mhp > 0) ? (((mhp - c_crew_health[attacker_id]) * 100) / mhp) : 0;
        if (miss_pct < 0) miss_pct = 0;
        dmg_mod_percent += (miss_pct / 2);
        crit_mod += (miss_pct / 4);
        if (c_crew_stress[attacker_id] >= 50 || c_is_canonized[attacker_id] == 1) dmg_mod_percent += 25;
    } else if (atk_cls == 12) {
        int pats = main_count_active_patents();
        dmg_mod_percent += (pats * 5);
        crit_mod += (pats * 3);
    }

    if (skill_consume_combo[skill_id] == 1 && c_token_combo[target_id] > 0) {
        dmg_mod_percent += gRules.token_combo_dmg_pct + get_patent_bonus(1);
        crit_mod += gRules.token_combo_crit_pct;
    }

    int min_base = c_min_dmg[attacker_id];
    int max_base = c_max_dmg[attacker_id];
    if (c_crew_quirk_pos[attacker_id] > 0 && c_crew_quirk_pos[attacker_id] < MAX_POS_QUIRKS) {
        int q_dmg = quirk_pos_dmg[c_crew_quirk_pos[attacker_id]];
        min_base += q_dmg;
        max_base += q_dmg;
    }
    int p_dmg = get_patent_bonus(9);
    min_base += p_dmg;
    max_base += p_dmg;
    if (max_base <= min_base) {
        min_base = 1;
        max_base = 5;
    }

    float mult = 1.0f + (dmg_mod_percent / 100.0f);
    if (c_graft[attacker_id] > 0 && c_graft[attacker_id] < MAX_GRAFTS) {
        mult += (graft_dmg_mod[c_graft[attacker_id]] / 100.0f);
    }

    int affinity_bonus = 0;
    for (int p = 0; p < gRules.combat_slots; p++) {
        int ally_id = active_party[p];
        if (!is_hero_alive(ally_id) || ally_id == attacker_id) continue;
        bool dup = false;
        for (int k = 0; k < p; k++) {
            if (active_party[k] == ally_id) dup = true;
        }
        if (dup) continue;
        if (c_affinity[attacker_id][ally_id] >= gRules.affinity_bond_threshold) {
            affinity_bonus += is_paranoid ? -25 : (int)gRules.affinity_dmg_bonus_bonded;
        }
    }
    if (affinity_bonus != 0) {
        mult += (affinity_bonus / 100.0f);
        if (mult < 0.1f) mult = 0.1f;
    }

    if (c_is_exalted[attacker_id] > 0 && c_is_exalted[attacker_id] < MAX_VIRTUES) {
        mult += (virtue_dmg_mod[c_is_exalted[attacker_id]] / 100.0f);
    }
    if (c_eq_slot1[attacker_id] > 0 && c_eq_slot1[attacker_id] < MAX_RELIQUARIES) {
        mult += (req_dmg_mod[c_eq_slot1[attacker_id]] / 100.0f);
    }
    if (c_eq_slot2[attacker_id] > 0 && c_eq_slot2[attacker_id] < MAX_RELIQUARIES) {
        mult += (req_dmg_mod[c_eq_slot2[attacker_id]] / 100.0f);
    }
    if (c_token_vuln[target_id] > 0) mult += (gRules.token_vuln_pct / 100.0f);
    if (c_token_block[target_id] > 0) {
        mult -= (gRules.token_block_pct / 100.0f);
        if (mult < 0.1f) mult = 0.1f;
    }

    int target_cat = (c_crew_faction[target_id] >= 0 && c_crew_faction[target_id] < MAX_ENEMIES) ? e_bp_category[c_crew_faction[target_id]] : 0;
    if (c_eq_slot1[attacker_id] > 0 && c_eq_slot1[attacker_id] < MAX_RELIQUARIES && req_target_category[c_eq_slot1[attacker_id]] == target_cat) {
        mult += (req_dmg_vs_category[c_eq_slot1[attacker_id]] / 100.0f);
    }
    if (c_eq_slot2[attacker_id] > 0 && c_eq_slot2[attacker_id] < MAX_RELIQUARIES && req_target_category[c_eq_slot2[attacker_id]] == target_cat) {
        mult += (req_dmg_vs_category[c_eq_slot2[attacker_id]] / 100.0f);
    }
    if (skill_bane_target && skill_bane_mult && skill_bane_target[skill_id] > 0 && skill_bane_target[skill_id] == target_cat &&
        skill_bane_mult[skill_id] > 0) {
        if (skill_bane_mult[skill_id] > 100)
            mult *= (skill_bane_mult[skill_id] / 100.0f);
        else
            mult += (skill_bane_mult[skill_id] / 100.0f);
    }
    if (atk_frenzy > 0) mult += (0.25f * atk_frenzy);
    if (tgt_frenzy > 0) mult += (0.25f * tgt_frenzy);

    int sk_eff = skill_effect_type[skill_id];
    bool is_plasma = (skill_consume_combo[skill_id] == 1) ||
                     (sk_eff > 0 && sk_eff <= loaded_status_count &&
                      (stat_is_superconductive[sk_eff] == 1 || stat_telemetry_leech[sk_eff] == 1 || stat_gyroscopic_lock[sk_eff] == 1));
    int eff_armor = (is_plasma ? c_res_plasma[target_id] : c_res_breach[target_id]) - armor_shred_total - (atk_cls == 3 ? 10 : 0);
    if (eff_armor < 0) eff_armor = 0;
    if (eff_armor > 60) eff_armor = 60;
    mult *= ((100 - eff_armor) / 100.0f);

    if (is_plasma && anom_plasma_mult && aid >= 0 && aid < MAX_ANOMALIES && anom_plasma_mult[aid] > 0) {
        mult *= (anom_plasma_mult[aid] / 100.0f);
    }
    if (mult < 0.1f) mult = 0.1f;

    hit_chance = run_lua_filter("on_calc_hit", attacker_id, target_id, skill_id, hit_chance);
    int dmin = run_lua_filter("on_calc_damage", attacker_id, target_id, skill_id, (int)(min_base * mult));
    int dmax = run_lua_filter("on_calc_damage", attacker_id, target_id, skill_id, (int)(max_base * mult));
    int dcrit = run_lua_filter("on_calc_damage", attacker_id, target_id, skill_id, (int)(max_base * mult * gRules.crit_dmg_mult));
    if (dmin < 0) dmin = 0;
    if (dmax < 0) dmax = 0;
    if (dcrit < 0) dcrit = 0;

    if (out_hit) *out_hit = hit_chance;
    if (out_min_dmg) *out_min_dmg = dmin;
    if (out_max_dmg) *out_max_dmg = dmax;
    if (out_crit) *out_crit = c_crit[attacker_id] + crit_mod;
    if (out_crit_dmg) *out_crit_dmg = dcrit;
}

static void render_ordnance_readout(int cid, int my_slot, int sk_id, int start_x, int start_y) {
    if (sk_id <= 0 || sk_id >= MAX_SKILLS) return;

    char lines[MAX_PANEL_LINES][MAX_LINE_LEN] = {{0}};
    int lc = 0;
    bool is_heal = (skill_is_heal[sk_id] == 1);

    int hdr_idx = lc++;
    lines[hdr_idx][0] = '\0';

    // Live Reactor, Fervor, Blind, and Bond checks
    int power_pen = get_power_acc_penalty();
    int blind_pen = (c_token_blind[cid] > 0) ? gRules.token_blind_acc_pen : 0;
    int fervor_crit = (c_crew_stress[cid] < 0) ? 5 : 0;

    bool has_bond = false;
    for (int p = 0; p < gRules.combat_slots; p++) {
        int aid = active_party[p];
        if (aid != -1 && aid != cid && c_crew_health[aid] > 0 && c_affinity[cid][aid] >= gRules.affinity_bond_threshold) {
            has_bond = true;
            break;
        }
    }

    // Launch Ranks ==> Live Target Rangefinder
    char launch_buf[128] = "";
    for (int i = gRules.combat_slots - 1; i >= 0; i--) {
        char slot_str[32];
        if (i == my_slot) {
            snprintf(slot_str, sizeof(slot_str), "%s[%d*]\033[0m", skill_launch[sk_id][i] ? "\033[1;33m" : "\033[1;31m", i + 1);
        } else if (skill_launch[sk_id][i]) {
            snprintf(slot_str, sizeof(slot_str), "\033[33m[%d]\033[0m", i + 1);
        } else {
            snprintf(slot_str, sizeof(slot_str), "\033[90m[·]\033[0m");
        }
        strncat(launch_buf, slot_str, sizeof(launch_buf) - strlen(launch_buf) - 1);
    }

    int min_hit = 101, max_hit = -1;
    char target_buf[256] = "";
    for (int step = 0; step < gRules.combat_slots; step++) {
        int i = is_heal ? (gRules.combat_slots - 1 - step) : step;
        if (!skill_target[sk_id][i]) continue;
        char slot_str[48];

        if (is_heal) {
            int aid = active_party[i];
            if (is_hero_alive(aid) && !(skill_apply_guard[sk_id] == 1 && aid == cid)) {
                snprintf(slot_str, sizeof(slot_str), "\033[32m[A%d]\033[0m ", i + 1);
            } else {
                snprintf(slot_str, sizeof(slot_str), "\033[90m[A%d]\033[0m ", i + 1);
            }
        } else {
            int eid = enemy_party[i];
            if (eid != -1 && c_crew_health[eid] > 0) {
                if (!skill_is_aoe[sk_id] && c_stealth_dur[eid] > 0 && !skill_clears_stealth[sk_id]) {
                    snprintf(slot_str, sizeof(slot_str), "\033[90m[E%d:STLH]\033[0m ", i + 1);
                } else {
                    int h_pct = 0, dmin = 0, dmax = 0, dcrit = 0;
                    calc_attack_preview(cid, eid, i, sk_id, &h_pct, &dmin, &dmax, NULL, &dcrit);
                    if (h_pct < min_hit) min_hit = h_pct;
                    if (h_pct > max_hit) max_hit = h_pct;
                    snprintf(slot_str, sizeof(slot_str), "\033[31m[E%d:%d%%|%d-%d]\033[0m ", i + 1, h_pct, dmin, dmax);
                }
            } else {
                snprintf(slot_str, sizeof(slot_str), "\033[90m[E%d]\033[0m ", i + 1);
            }
        }
        strncat(target_buf, slot_str, sizeof(target_buf) - strlen(target_buf) - 1);
    }
    snprintf(lines[lc++], MAX_LINE_LEN, "\033[90mVECTOR  :\033[0m %s \033[90m==>\033[0m %s", launch_buf, target_buf);

    // Live Telemetry + Active Modifiers
    char stats[MAX_LINE_LEN] = "";
    if (is_heal) {
        if (skill_heal_max[sk_id] > 0) {
            int aid = active_quest.anomaly_id;
            int h_mult = (anom_heal_mult && aid >= 0 && aid < MAX_ANOMALIES) ? anom_heal_mult[aid] : 100;
            int hmin = (skill_heal_min[sk_id] * h_mult) / 100;
            int hmax = (skill_heal_max[sk_id] * h_mult) / 100;
            if (h_mult > 0) {
                if (hmin < 1) hmin = 1;
                if (hmax < 1) hmax = 1;
            }
            snprintf(stats, sizeof(stats), "\033[32mHEAL %d-%d\033[0m", hmin, hmax);
            if (h_mult != 100 && aid > 0 && aid < MAX_ANOMALIES) {
                char a_tag[64];
                snprintf(a_tag, sizeof(a_tag), " %s(%d%% %s)\033[0m", h_mult < 100 ? "\033[31m" : "\033[32m", h_mult, anom_name[aid]);
                strncat(stats, a_tag, sizeof(stats) - strlen(stats) - 1);
            }
        } else {
            snprintf(stats, sizeof(stats), "\033[36mTACTICAL PROTOCOL\033[0m");
        }
    } else {
        int cls_id = c_crew_faction[cid];
        int eff_pwr_pen = (cls_id == 3) ? 0 : power_pen;
        int rank_acc = (cls_id == 10 && my_slot > 0) ? (3 * my_slot) : 0;
        int live_acc = c_acc[cid] + skill_acc_mod[sk_id] + rank_acc - eff_pwr_pen - blind_pen;
        int canon_crit =
            (c_is_canonized[cid] == 1 && c_mutilation[cid] > 0 && c_mutilation[cid] < MAX_MUTILATIONS) ? mut_canon_crit_mod[c_mutilation[cid]] : 0;
        int martyr_crit = 0;
        if (cls_id == 11) {
            int mhp = get_max_hp(cid);
            int miss_pct = (mhp > 0) ? (((mhp - c_crew_health[cid]) * 100) / mhp) : 0;
            if (miss_pct > 0) martyr_crit = miss_pct / 4;
        }
        int live_crit = c_crit[cid] + skill_crit_mod[sk_id] + fervor_crit + canon_crit + martyr_crit +
                        ((cls_id == 2 && current_turn_number == 1) ? 15 : 0) + ((c_crew_stress[cid] >= 50 && c_crew_stress[cid] < 100) ? 10 : 0) +
                        ((cls_id == 4 && get_dragoon_charged(cid) == 1) ? 10 : 0) + ((cls_id == 12) ? (main_count_active_patents() * 3) : 0);
        if (max_hit >= 0) {
            if (min_hit == max_hit)
                snprintf(stats, sizeof(stats), "HIT %d%% | CRIT %d%%", min_hit, live_crit);
            else
                snprintf(stats, sizeof(stats), "HIT %d-%d%% | CRIT %d%%", min_hit, max_hit, live_crit);
        } else {
            snprintf(stats, sizeof(stats), "ACC %d | CRIT %d%%", live_acc, live_crit);
        }

        if (fervor_crit > 0) strncat(stats, " \033[33m(+5 FERVOR)\033[0m", sizeof(stats) - strlen(stats) - 1);
        if (c_crew_stress[cid] >= 50 && c_crew_stress[cid] < 100) strncat(stats, " \033[35m(BRINK +10C)\033[0m", sizeof(stats) - strlen(stats) - 1);
        if (cls_id == 4 && get_dragoon_charged(cid) == 1) strncat(stats, " \033[36m(LANCE +25%D)\033[0m", sizeof(stats) - strlen(stats) - 1);
        if (has_bond) strncat(stats, " \033[32m(+15% BOND)\033[0m", sizeof(stats) - strlen(stats) - 1);
        if (eff_pwr_pen > 0) {
            char p_tag[48];
            snprintf(p_tag, sizeof(p_tag), " \033[31m(-%d %s)\033[0m", power_pen, gRules.power_unit);
            strncat(stats, p_tag, sizeof(stats) - strlen(stats) - 1);
        }
        if (blind_pen > 0) {
            char b_tag[48];
            snprintf(b_tag, sizeof(b_tag), " \033[31m(-%d BLIND)\033[0m", blind_pen);
            strncat(stats, b_tag, sizeof(stats) - strlen(stats) - 1);
        }
    }
    if (skill_cooldown[sk_id] > 0) {
        char cd[24];
        snprintf(cd, sizeof(cd), " | CD %dT", skill_cooldown[sk_id]);
        strncat(stats, cd, sizeof(stats) - strlen(stats) - 1);
    }
    snprintf(lines[hdr_idx], MAX_LINE_LEN, "\033[1;36m%s // %s\033[0m%s \033[90m|\033[0m %s", is_heal ? "MEDICAE" : "ORDNANCE", skill_name[sk_id],
             skill_is_aoe[sk_id] ? " \033[33m[AOE]\033[0m" : "", stats);

    // Auto-Generated Statuses, Tokens, and Displacement
    char fx[MAX_LINE_LEN] = "";
    int e_type = skill_effect_type[sk_id];
    if (e_type > 0 && e_type <= loaded_status_count) {
        char tmp[64];
        snprintf(tmp, sizeof(tmp), "%s (%d%%, %dt) | ", stat_name[e_type], skill_effect_chance[sk_id], skill_effect_dur[sk_id]);
        strncat(fx, tmp, sizeof(fx) - strlen(fx) - 1);
    }
    if (skill_clears_dots[sk_id]) strncat(fx, "Purge DoTs | ", sizeof(fx) - strlen(fx) - 1);
    if (skill_apply_vuln[sk_id]) strncat(fx, "+Vuln | ", sizeof(fx) - strlen(fx) - 1);
    if (skill_apply_blind[sk_id]) strncat(fx, "+Blind | ", sizeof(fx) - strlen(fx) - 1);
    if (skill_apply_combo[sk_id]) strncat(fx, "+Lock | ", sizeof(fx) - strlen(fx) - 1);
    if (skill_consume_combo[sk_id]) strncat(fx, "Detonate Lock | ", sizeof(fx) - strlen(fx) - 1);
    if (skill_apply_block[sk_id]) strncat(fx, "+Block | ", sizeof(fx) - strlen(fx) - 1);
    if (skill_apply_guard[sk_id]) strncat(fx, "Guard Ally | ", sizeof(fx) - strlen(fx) - 1);
    if (skill_apply_stealth[sk_id]) strncat(fx, "Stealth | ", sizeof(fx) - strlen(fx) - 1);
    if (skill_clears_stealth[sk_id]) strncat(fx, "Strip Stealth | ", sizeof(fx) - strlen(fx) - 1);
    if (skill_move_target[sk_id] != 0) {
        char mv[32];
        snprintf(mv, sizeof(mv), "%s %d | ", skill_move_target[sk_id] > 0 ? "Push" : "Pull", abs(skill_move_target[sk_id]));
        strncat(fx, mv, sizeof(fx) - strlen(fx) - 1);
    }
    if (skill_self_move[sk_id] != 0) {
        char smv[32];
        snprintf(smv, sizeof(smv), "Self %s %d | ", skill_self_move[sk_id] < 0 ? "Fwd" : "Back", abs(skill_self_move[sk_id]));
        strncat(fx, smv, sizeof(fx) - strlen(fx) - 1);
    }
    if (fx[0] != '\0') {
        size_t flen = strlen(fx);
        if (flen >= 3 && strcmp(fx + flen - 3, " | ") == 0) fx[flen - 3] = '\0';
        snprintf(lines[lc++], MAX_LINE_LEN, "\033[90mPAYLOAD :\033[0m \033[36m%s\033[0m", fx);
    }

    // Modder / Lua Description
    if (skill_desc[sk_id][0] != '\0' && lc < MAX_PANEL_LINES) {
        int nwrap = ui_matrix_right - start_x - 4;
        if (nwrap > 62) nwrap = 62;
        if (nwrap < 20) nwrap = 20;
        char note_buf[MAX_LINE_LEN];
        snprintf(note_buf, sizeof(note_buf), "\033[90mNOTES   :\033[0m %s", skill_desc[sk_id]);
        lc += wrap_text_to_panel_max(note_buf, nwrap, &lines[lc], MAX_PANEL_LINES - lc);
    }

    draw_gothic_panel(start_x, start_y, lines, lc, false);
}

static void render_affinity_panel(int focus_id, const int* ordered_ids, int ordered_count, int start_x, int start_y) {
    if (focus_id <= 0 || focus_id >= MAX_ENTITIES || ordered_count <= 1) return;

    char lines[MAX_PANEL_LINES][MAX_LINE_LEN] = {{0}};
    int lc = 0;

    snprintf(lines[lc++], MAX_LINE_LEN, "\033[1;36mOPINIONS // %s\033[0m", get_hero_name(focus_id));
    snprintf(lines[lc++], MAX_LINE_LEN, "\033[90mBond >= +%d (+15%% DMG together) | Rival <= %d (+Dread contagion)\033[0m",
             gRules.affinity_bond_threshold, gRules.affinity_rival_threshold);

    for (int idx = 0; idx < ordered_count && lc < MAX_PANEL_LINES; idx++) {
        int other = ordered_ids[idx];
        if (other == focus_id) continue;

        int val = c_affinity[focus_id][other];
        int neg_bars = (val < 0) ? ((-val + 9) / 10) : 0;
        int pos_bars = (val > 0) ? ((val + 9) / 10) : 0;
        if (neg_bars > 5) neg_bars = 5;
        if (pos_bars > 5) pos_bars = 5;

        char left_bar[64] = "", right_bar[64] = "";
        for (int b = 0; b < 5 - neg_bars; b++) strcat(left_bar, " ");
        if (neg_bars > 0) {
            strcat(left_bar, ANSI_COLOR_RED);
            for (int b = 0; b < neg_bars; b++) strcat(left_bar, "█");
            strcat(left_bar, ANSI_COLOR_RESET);
        }
        if (pos_bars > 0) {
            strcat(right_bar, ANSI_COLOR_GREEN);
            for (int b = 0; b < pos_bars; b++) strcat(right_bar, "█");
            strcat(right_bar, ANSI_COLOR_RESET);
        }
        for (int b = 0; b < 5 - pos_bars; b++) strcat(right_bar, " ");

        const char* tag = "\033[90m[NEUT] \033[0m";
        const char* vcol = "\033[90m";
        if (val >= gRules.affinity_bond_threshold) {
            tag = "\033[1;32m[BOND] \033[0m";
            vcol = "\033[1;32m";
        } else if (val > 0) {
            tag = "\033[32m[WARM] \033[0m";
            vcol = "\033[32m";
        } else if (val <= gRules.affinity_rival_threshold) {
            tag = "\033[1;31m[RIVAL]\033[0m";
            vcol = "\033[1;31m";
        } else if (val < 0) {
            tag = "\033[33m[TENSE]\033[0m";
            vcol = "\033[33m";
        }

        snprintf(lines[lc++], MAX_LINE_LEN, "%-22.22s [%s\033[90m│\033[0m%s] %s%+3d\033[0m %s", get_hero_name(other), left_bar, right_bar, vcol, val,
                 tag);
    }

    draw_gothic_panel(start_x, start_y, lines, lc, false);
}

static void render_candlestick_chart(const char* title, Candle* hist, int count, int buy_p, int sell_p, int start_x, int start_y) {
    if (!hist || count <= 0) return;

    int min_p = hist[0].low, max_p = hist[0].high;
    for (int i = 1; i < count; i++) {
        if (hist[i].low < min_p) min_p = hist[i].low;
        if (hist[i].high > max_p) max_p = hist[i].high;
    }
    if (max_p == min_p) {
        max_p += 5;
        min_p = (min_p > 5) ? min_p - 5 : 0;
    }

    const int CHART_H = 6;
    char lines[MAX_PANEL_LINES][MAX_LINE_LEN] = {{0}};
    int lc = 0;

    Candle last = hist[count - 1];
    int delta = last.close - last.open;
    const char* d_col = (delta >= 0) ? ANSI_COLOR_GREEN : ANSI_COLOR_RED;

    if (sell_p > 0) {
        snprintf(lines[lc++], MAX_LINE_LEN, "\033[1;36m%s\033[0m | Buy: \033[37m%dcr\033[0m  Sell: \033[37m%dcr\033[0m  (%s%+d\033[0m)", title, buy_p,
                 sell_p, d_col, delta);
    } else {
        snprintf(lines[lc++], MAX_LINE_LEN, "\033[1;36m%s\033[0m | Price: \033[37m%dcr\033[0m (%s%+d\033[0m) | Range: %d-%d", title, buy_p, d_col,
                 delta, min_p, max_p);
    }

    for (int row = CHART_H - 1; row >= 0; row--) {
        float row_hi = min_p + ((float)(row + 1) / CHART_H) * (max_p - min_p);
        float row_lo = min_p + ((float)row / CHART_H) * (max_p - min_p);
        int label_val = (int)((row_hi + row_lo) / 2.0f);

        char row_buf[MAX_LINE_LEN];
        snprintf(row_buf, sizeof(row_buf), "\033[90m%4d │\033[0m ", label_val);

        for (int i = 0; i < count; i++) {
            Candle c = hist[i];
            int b_top = (c.open > c.close) ? c.open : c.close;
            int b_bot = (c.open < c.close) ? c.open : c.close;
            const char* col = (c.close >= c.open) ? ANSI_COLOR_GREEN : ANSI_COLOR_RED;

            bool is_flat = (c.open == c.close);
            bool in_body = is_flat ? (c.close >= row_lo && (c.close < row_hi || row == CHART_H - 1)) : (b_top > row_lo && b_bot <= row_hi);
            bool in_wick = (c.high >= row_lo && c.low <= row_hi);

            if (in_body) {
                strncat(row_buf, col, sizeof(row_buf) - strlen(row_buf) - 1);
                strncat(row_buf, is_flat ? "─ " : "█ ", sizeof(row_buf) - strlen(row_buf) - 1);
                strncat(row_buf, ANSI_COLOR_RESET, sizeof(row_buf) - strlen(row_buf) - 1);
            } else if (in_wick) {
                strncat(row_buf, col, sizeof(row_buf) - strlen(row_buf) - 1);
                strncat(row_buf, "│ ", sizeof(row_buf) - strlen(row_buf) - 1);
                strncat(row_buf, ANSI_COLOR_RESET, sizeof(row_buf) - strlen(row_buf) - 1);
            } else {
                strncat(row_buf, "  ", sizeof(row_buf) - strlen(row_buf) - 1);
            }
        }
        snprintf(lines[lc++], MAX_LINE_LEN, "%s", row_buf);
    }

    snprintf(lines[lc++], MAX_LINE_LEN, "\033[90m\033[32m█\033[90m Up  \033[31m█\033[90m Down  ─ Flat  │ High/Low\033[0m");
    draw_gothic_panel(start_x, start_y, lines, lc, false);
}

static int handle_roster_shift_lr(int dir) {
    int hov = menu_command_map[active_selection_index];
    if (hov < 1001 || hov >= 1000 + MAX_ENTITIES) return -999;

    int hid = hov - 1000;
    int first_p = -1, last_p = -1;
    for (int p = 0; p < gRules.combat_slots; p++) {
        if (active_party[p] == hid) {
            if (first_p == -1) first_p = p;
            last_p = p;
        }
    }

    bool can_shift = false;
    if (dir > 0 && last_p != -1) {
        for (int q = last_p + 1; q < gRules.combat_slots; q++) {
            if (active_party[q] != -1 && active_party[q] != hid) {
                can_shift = true;
                break;
            }
        }
    } else if (dir < 0 && first_p != -1) {
        for (int q = first_p - 1; q >= 0; q--) {
            if (active_party[q] != -1 && active_party[q] != hid) {
                can_shift = true;
                break;
            }
        }
    }

    if (can_shift) {
        int per_page = roster_detail_mode ? 4 : (roster_affinity_mode ? 5 : 10);
        if (dir > 0) {
            if (active_selection_index < per_page) {
                active_selection_index++;
            } else {
                menu_page++;
                active_selection_index = 1;
            }
        } else {
            if (active_selection_index > 1) {
                active_selection_index--;
            } else if (menu_page > 0) {
                menu_page--;
                active_selection_index = per_page;
            }
        }
    }

    return (dir > 0 ? 3000 : 2000) + hid;
}

static int handle_inline_lr(int dir, bool big_step) {
    // dir: +1 = Right/D/E, -1 = Left/A/Q
    if (current_state == STATE_EXPEDITION || current_state == STATE_TRANSIT) {
        if (exped_state == EXPED_COMBAT_WAIT_MOVE) return (dir < 0) ? 1 : 2;
        return -999;
    }
    if (current_state != STATE_HQ) return -999;

    if (current_hq_state == HQ_VAULT || current_hq_state == HQ_DRILLS) {
        return (dir > 0) ? 501 : 502;
    }
    if (current_hq_state == HQ_DEPOT || current_hq_state == HQ_CARGO_OVERFLOW || current_hq_state == HQ_TRADE || current_hq_state == HQ_EXCHANGE) {
        int hov = menu_command_map[active_selection_index];
        if (hov >= 1 && hov < 90) {
            int base = (dir > 0) ? (big_step ? 2000 : 1000) : (big_step ? 4000 : 3000);
            return base + hov;
        }
    }
    if (current_hq_state == HQ_DEPOT_TRANSFER || current_hq_state == HQ_TRADE_TRANSFER) {
        return dir * (big_step ? 10 : 1);
    }
    return -999;
}

static void render_control_footer(int cols, int rows) {
    char bar[256];
    snprintf(bar, sizeof(bar), "[%s/%s] Move  [1-9] Select  [Enter] Confirm  [Esc] Back/Menu", kb_label(KB_UP), kb_label(KB_DOWN));

    if (current_state == STATE_MAIN_MENU) {
        if (current_menu_state == 1)
            snprintf(bar, sizeof(bar), "[%s/%s] Select  [Enter] Load  [%s] Rename  [%s] Burn  [Esc] Back", kb_label(KB_UP), kb_label(KB_DOWN),
                     kb_label(KB_RENAME), kb_label(KB_DISMISS_BURN));
        else if (current_menu_state == 5)
            snprintf(bar, sizeof(bar), "[Type] Charter Name  [Enter] Confirm  [Esc] Cancel");
        else
            snprintf(bar, sizeof(bar), "[%s/%s] Move  [1-9] Select  [Enter] Confirm  [Esc] Back", kb_label(KB_UP), kb_label(KB_DOWN));
    } else if (current_state == STATE_HQ) {
        switch (current_hq_state) {
            case HQ_MAIN:
                snprintf(bar, sizeof(bar), "[%s/%s] Move  [%s] Trade  [%s] Heal  [%s] Embark  [%s] Hot-Reload  [Esc] Menu", kb_label(KB_UP),
                         kb_label(KB_DOWN), kb_label(KB_HQ_TRADE), kb_label(KB_HQ_HEAL), kb_label(KB_HQ_EMBARK), kb_label(KB_HOT_RELOAD));
                break;
            case HQ_ROSTER_MAIN:
                snprintf(bar, sizeof(bar),
                         "[%s/%s] Hero  [Enter] Active/Reserve  [%s/%s] Shift Slot  [%s] View  [%s] Dismiss  [%s] Clear  [Esc] Back", kb_label(KB_UP),
                         kb_label(KB_DOWN), kb_label(KB_LEFT), kb_label(KB_RIGHT), kb_label(KB_VIEW_CYCLE), kb_label(KB_DISMISS_BURN),
                         kb_label(KB_ROSTER_CLEAR));
                break;
            case HQ_DEPOT:
            case HQ_CARGO_OVERFLOW:
                snprintf(bar, sizeof(bar), "[%s/%s] Item  [%s/%s] +/-1  [%s/%s] +/-10  [%s/%s] Save/Load Manifest  [Enter] Bulk  [Esc] Back",
                         kb_label(KB_UP), kb_label(KB_DOWN), kb_label(KB_LEFT), kb_label(KB_RIGHT), kb_label(KB_STEP_LEFT), kb_label(KB_STEP_RIGHT),
                         kb_label(KB_MANIFEST_SAVE), kb_label(KB_MANIFEST_LOAD));
                break;
            case HQ_TRADE:
                snprintf(bar, sizeof(bar), "[%s/%s] Item  [%s/%s] Sell/Buy 1  [%s/%s] Sell/Buy 10  [Enter] Bulk  [Esc] Back", kb_label(KB_UP),
                         kb_label(KB_DOWN), kb_label(KB_LEFT), kb_label(KB_RIGHT), kb_label(KB_STEP_LEFT), kb_label(KB_STEP_RIGHT));
                break;
            case HQ_EXCHANGE:
                snprintf(bar, sizeof(bar), "[%s/%s] House  [%s/%s] Sell/Buy 1  [%s/%s] Sell/Buy 5  [Enter] Ledger/Shorts  [Esc] Back",
                         kb_label(KB_UP), kb_label(KB_DOWN), kb_label(KB_LEFT), kb_label(KB_RIGHT), kb_label(KB_STEP_LEFT), kb_label(KB_STEP_RIGHT));
                break;
            case HQ_VAULT:
                snprintf(bar, sizeof(bar), "[%s/%s] Relic  [%s/%s/%s] Switch Hero  [Enter] Equip  [%s] Unequip All  [Esc] Back", kb_label(KB_UP),
                         kb_label(KB_DOWN), kb_label(KB_LEFT), kb_label(KB_RIGHT), kb_label(KB_VIEW_CYCLE), kb_label(KB_UNEQUIP_ALL));
                break;
            case HQ_DRILLS:
                snprintf(bar, sizeof(bar), "[%s/%s] Drill  [%s/%s/%s] Switch Hero  [Enter] Master Drill  [Esc] Back", kb_label(KB_UP),
                         kb_label(KB_DOWN), kb_label(KB_LEFT), kb_label(KB_RIGHT), kb_label(KB_VIEW_CYCLE));
                break;
            case HQ_DEPOT_TRANSFER:
            case HQ_TRADE_TRANSFER:
                snprintf(bar, sizeof(bar), "[%s/%s] +/-1  [%s/%s] +/-10  [%s/%s] +/-100  [%s/%s] Max  [Enter/Esc] Done", kb_label(KB_LEFT),
                         kb_label(KB_RIGHT), kb_label(KB_STEP_LEFT), kb_label(KB_STEP_RIGHT), kb_label(KB_BIG_LEFT), kb_label(KB_BIG_RIGHT),
                         kb_label(KB_MAX_RIGHT), kb_label(KB_MAX_LEFT));
                break;
            default:
                snprintf(bar, sizeof(bar), "[%s/%s] Move  [1-9] Select  [Enter] Confirm  [Esc] Back", kb_label(KB_UP), kb_label(KB_DOWN));
                break;
        }
    } else if (current_state == STATE_EXPEDITION || current_state == STATE_TRANSIT) {
        if (exped_state == EXPED_COMBAT_WAIT_SKILL)
            snprintf(bar, sizeof(bar), "[1-%d] Skill  [%s] Move  [%s] Overclock  [%s] Inspect  [%s] Pass  [%s] Log  [Esc] Menu",
                     gRules.skills_per_unit, kb_label(KB_COMBAT_MOVE), kb_label(KB_COMBAT_OVERCLOCK), kb_label(KB_COMBAT_INSPECT),
                     kb_label(KB_COMBAT_PASS), kb_label(KB_COMBAT_LOG));
        else if (exped_state == EXPED_COMBAT_WAIT_MOVE)
            snprintf(bar, sizeof(bar), "[%s/Left] Move Forward  [%s/Right] Move Backward  [Esc] Cancel", kb_label(KB_LEFT), kb_label(KB_RIGHT));
        else if (exped_state == EXPED_COMBAT_WAIT_TARGET)
            snprintf(bar, sizeof(bar), "[%s/%s or 1-%d] Target  [Enter] Execute  [Esc] Cancel", kb_label(KB_UP), kb_label(KB_DOWN),
                     gRules.combat_slots);
        else
            snprintf(bar, sizeof(bar), "[%s/%s] Move  [1-9] Select  [Enter] Confirm  [Esc] Menu", kb_label(KB_UP), kb_label(KB_DOWN));
    }

    int max_chars = (cols > 3) ? (cols - 2) : 1;
    printf("\033[%d;1H\033[2K\033[%d;2H\033[90m%.*s\033[0m", rows, rows, max_chars, bar);
}

static bool sample_celestial(int px, int py, float dx, float dy, float radius, int* r, int* g, int* b) {
    static const float bayer2x2[2][2] = {{-0.045f, 0.045f}, {0.015f, -0.015f}};
    float dither = bayer2x2[py & 1][px & 1];

    float dist2 = dx * dx + dy * dy;
    float r2 = radius * radius;

    bool on_ring = false;
    bool ring_front = false;
    if (gTheme.planet_ring_enabled) {
        float ring_y = dy + dx * gTheme.planet_ring_tilt;
        float ring_d = sqrtf(dx * dx * 0.36f + ring_y * ring_y * 4.5f);
        on_ring = (ring_d > radius * 0.93f && ring_d < radius * 1.05f);
        ring_front = (ring_y > 0.0f);
    }

    if (on_ring && ring_front) {
        int idx = (dx < radius * 0.25f) ? 0 : 1;
        *r = gTheme.ring_rgb[idx][0];
        *g = gTheme.ring_rgb[idx][1];
        *b = gTheme.ring_rgb[idx][2];
        return true;
    }

    if (dist2 <= r2) {
        float nz = sqrtf(r2 - dist2) / radius;
        float nx = dx / radius;
        float ny = dy / radius;

        float l = nx * -0.62f + ny * -0.52f + nz * 0.58f;
        if (gTheme.planet_bands > 0.0f) {
            int band = (int)((ny + 1.0f) * gTheme.planet_bands);
            if ((band & 1) == 0) l += 0.045f;
        }

        float v = l + dither;
        int stop = (v > 0.78f) ? 0 : (v > 0.58f) ? 1 : (v > 0.38f) ? 2 : (v > 0.20f) ? 3 : (v > 0.06f) ? 4 : 5;
        *r = gTheme.planet_rgb[stop][0];
        *g = gTheme.planet_rgb[stop][1];
        *b = gTheme.planet_rgb[stop][2];
        return true;
    }

    if (on_ring) {
        *r = gTheme.ring_rgb[2][0];
        *g = gTheme.ring_rgb[2][1];
        *b = gTheme.ring_rgb[2][2];
        return true;
    }

    return false;
}

static void render_title_backdrop(int cols, int rows) {
    // Starfield
    for (int y = 2; y < rows; y++) {
        for (int x = 2; x < cols; x++) {
            unsigned int h = (unsigned int)(x * 374761393u + y * 668265263u);
            h = (h ^ (h >> 13)) * 1274126177u;
            int r = (int)(h % 220);
            if (r == 0) {
                printf("\033[%d;%dH\033[38;2;220;230;255m*\033[0m", y, x);
            } else if (r == 1 || r == 2) {
                printf("\033[%d;%dH\033[38;2;95;110;140m·\033[0m", y, x);
            } else if (r == 3) {
                printf("\033[%d;%dH\033[38;2;60;70;95m.\033[0m", y, x);
            }
        }
    }

    // Data-driven Planet
    if (gTheme.planet_enabled) {
        int cx = (cols * 72) / 100;
        int cy = rows / 2;
        float radius = (rows < 34) ? 18.0f : 23.0f;

        for (int y = 2; y < rows; y++) {
            for (int x = 2; x < cols; x++) {
                float dx = (float)(x - cx);
                float dy_top = (float)((y - cy) * 2);
                float dy_bot = dy_top + 1.0f;

                int tr, tg, tb, br, bg, bb;
                bool hit_top = sample_celestial(x, y * 2, dx, dy_top, radius, &tr, &tg, &tb);
                bool hit_bot = sample_celestial(x, y * 2 + 1, dx, dy_bot, radius, &br, &bg, &bb);

                if (hit_top && hit_bot) {
                    printf("\033[%d;%dH\033[38;2;%d;%d;%dm\033[48;2;%d;%d;%dm▀\033[0m", y, x, tr, tg, tb, br, bg, bb);
                } else if (hit_top) {
                    printf("\033[%d;%dH\033[38;2;%d;%d;%dm▀\033[0m", y, x, tr, tg, tb);
                } else if (hit_bot) {
                    printf("\033[%d;%dH\033[38;2;%d;%d;%dm▄\033[0m", y, x, br, bg, bb);
                }
            }
        }
    }

    // KENOPOROS header
    const char* logo[5] = {"██╗  ██╗███████╗███╗   ██╗ ██████╗ ██████╗  ██████╗ ██████╗  ██████╗ ███████╗",
                           "██║ ██╔╝██╔════╝████╗  ██║██╔═══██╗██╔══██╗██╔═══██╗██╔══██╗██╔═══██╗██╔════╝",
                           "█████╔╝ █████╗  ██╔██╗ ██║██║   ██║██████╔╝██║   ██║██████╔╝██║   ██║███████╗",
                           "██╔═██╗ ██╔══╝  ██║╚██╗██║██║   ██║██╔═══╝ ██║   ██║██╔══██╗██║   ██║╚════██║",
                           "██║  ██╗███████╗██║ ╚████║╚██████╔╝██║     ╚██████╔╝██║  ██║╚██████╔╝███████║"};

    for (int i = 0; i < 5; i++) {
        printf("\033[%d;4H\033[38;2;%d;%d;%dm%s\033[0m", 3 + i, gTheme.logo_grad[i][0], gTheme.logo_grad[i][1], gTheme.logo_grad[i][2], logo[i]);
    }
    printf("\033[9;4H%s══╡ \033[38;2;235;230;215m%s %s╞══\033[0m", gTheme.muted_color, gLore.title_subtitle, gTheme.muted_color);
}

static void save_user_settings(bool is_muted) {
    char path[256];
    get_opensage_path(path, sizeof(path), "Kenoporos", "user_settings.json");
    cJSON* root = cJSON_CreateObject();
    cJSON_AddNumberToObject(root, "bgm_volume", gRules.bgm_volume);
    cJSON_AddBoolToObject(root, "is_muted", is_muted);
    cJSON_AddNumberToObject(root, "terminal_speed_mult", gRules.terminal_speed_mult);
    cJSON_AddNumberToObject(root, "recruit_cost", gRules.recruit_cost);
    cJSON_AddNumberToObject(root, "roster_heal_cost", gRules.roster_heal_cost);
    cJSON_AddNumberToObject(root, "stress_enemy_hit", gRules.stress_enemy_hit);
    cJSON_AddNumberToObject(root, "stress_crit_received", gRules.stress_crit_received);
    cJSON_AddNumberToObject(root, "mutilation_chance_pct", gRules.mutilation_chance_pct);
    cJSON_AddNumberToObject(root, "retreat_chance_pct", gRules.retreat_chance_pct);
    cJSON_AddBoolToObject(root, "feature_audit", gRules.feature_audit);
    cJSON_AddNumberToObject(root, "audit_growth_pct", gRules.audit_growth_pct);
    cJSON_AddBoolToObject(root, "power_enabled", gRules.power_enabled);
    cJSON_AddNumberToObject(root, "crit_dmg_mult", gRules.crit_dmg_mult);
    char* out = cJSON_Print(root);
    FILE* fp = fopen(path, "w");
    if (fp) {
        fputs(out, fp);
        fclose(fp);
    }
    free(out);
    cJSON_Delete(root);
}

static void load_user_settings(bool* out_muted) {
    char path[256];
    get_opensage_path(path, sizeof(path), "Kenoporos", "user_settings.json");
    char* buf = read_file_to_buffer(path);
    if (!buf) return;
    cJSON* root = cJSON_Parse(buf);
    free(buf);
    if (!root) return;

    gRules.bgm_volume = get_json_int(root, "bgm_volume", gRules.bgm_volume);
    gRules.recruit_cost = get_json_int(root, "recruit_cost", gRules.recruit_cost);
    gRules.roster_heal_cost = get_json_int(root, "roster_heal_cost", gRules.roster_heal_cost);
    gRules.stress_enemy_hit = get_json_int(root, "stress_enemy_hit", gRules.stress_enemy_hit);
    gRules.stress_crit_received = get_json_int(root, "stress_crit_received", gRules.stress_crit_received);
    gRules.mutilation_chance_pct = get_json_int(root, "mutilation_chance_pct", gRules.mutilation_chance_pct);
    gRules.retreat_chance_pct = get_json_int(root, "retreat_chance_pct", gRules.retreat_chance_pct);
    cJSON* fa = cJSON_GetObjectItemCaseSensitive(root, "feature_audit");
    if (fa) gRules.feature_audit = cJSON_IsTrue(fa) ? 1 : 0;
    gRules.audit_growth_pct = get_json_int(root, "audit_growth_pct", gRules.audit_growth_pct);
    cJSON* pe = cJSON_GetObjectItemCaseSensitive(root, "power_enabled");
    if (pe) gRules.power_enabled = cJSON_IsTrue(pe) ? 1 : 0;
    cJSON* ts = cJSON_GetObjectItemCaseSensitive(root, "terminal_speed_mult");
    if (ts && cJSON_IsNumber(ts)) gRules.terminal_speed_mult = (float)ts->valuedouble;
    cJSON* cm = cJSON_GetObjectItemCaseSensitive(root, "crit_dmg_mult");
    if (cm && cJSON_IsNumber(cm)) gRules.crit_dmg_mult = (float)cm->valuedouble;
    cJSON* m = cJSON_GetObjectItemCaseSensitive(root, "is_muted");
    if (out_muted && m) *out_muted = cJSON_IsTrue(m);
    cJSON_Delete(root);
}

static void hot_reload_all(bool in_run, bool* out_muted) {
    if (in_run && current_state == STATE_RETURN_TRANSIT && debrief_review_mode) {
        debrief_review_mode = false;
        current_state = STATE_HQ;
        current_hq_state = HQ_MAIN;
    }
    HQState saved_hq_state = current_hq_state;
    if (in_run) save_game();
    shutdown_engine();
    load_mod_hierarchy_and_priority();
    load_class_data();
    load_drill_data();
    load_enemy_data();
    load_equity_data();
    load_location_data();
    load_political_factions();
    load_event_data();
    load_curio_data();
    load_loot_data();
    load_skill_data();
    load_quirk_data();
    load_mutilation_data();
    load_reliquary_data();
    load_virtue_data();
    load_facility_data();
    load_bivouac_data();
    load_anomaly_data();
    load_graft_data();
    load_friction_data();
    load_mandate_data();
    load_status_data();
    load_dynasty_data();
    load_item_data();
    load_audio_data();
    init_game_rules("config.json");
    load_string_data();
    load_ui_schema();
    load_keybinds();
    load_theme_data();
    load_lore_data();
    load_encounter_data();
    load_window_data();
    init_scripting_engine();
    load_user_settings(out_muted);
    if (out_muted) set_term_audio_mute(*out_muted);
    audio_apply_volume();
    if (in_run) {
        load_game();
        current_hq_state = saved_hq_state;
    }
}

#ifdef _WIN32
static BOOL WINAPI win_ctrl_handler(DWORD ctrl_type) {
    if (ctrl_type == CTRL_C_EVENT || ctrl_type == CTRL_BREAK_EVENT || ctrl_type == CTRL_CLOSE_EVENT) {
        g_force_quit = true;
        return TRUE;
    }
    return FALSE;
}
#endif

static void render_tutorial_banner(int* m_row) {
    if (!gRules.tutorial_enabled || runs_completed > 1) return;

    const char* msg = NULL;
    char buf[256];

    if (runs_completed == 0) {
        if (current_state == STATE_HQ) {
            int living = 0;
            for (int p = 0; p < gRules.combat_slots; p++) {
                int pid = active_party[p];
                if (pid > 0 && c_crew_active[pid] == 1 && c_crew_health[pid] > 0) living++;
            }
            if (current_hq_state == HQ_MAIN) {
                if (living < gRules.starter_class_count) {
                    snprintf(
                        buf, sizeof(buf),
                        "[ STEP 1/5 ] Select 'Draft Bannerless Voidmen' (%d/%d). Your active squad (Vanguard) appears in the bottom-right panel ->",
                        living, gRules.starter_class_count);
                } else {
                    snprintf(buf, sizeof(buf),
                             "[ STEP 2/5 ] Squad ready! Check Credits & Audit countdown in the top-right Ledger, then press [%s] to Embark.",
                             kb_label(KB_HQ_EMBARK));
                }
                msg = buf;
            } else if (current_hq_state == HQ_PRE_FLIGHT) {
                msg = "[ STEP 2/5 ] Review squad HP, Dread, and cargo, then select 'CONFIRM LAUNCH'.";
            } else {
                msg = "[ TUTORIAL ] Press [Esc] to return to HQ when ready to Embark.";
            }
        } else if (current_state == STATE_EMBARK) {
            msg = (selected_embark_loc == 0) ? "[ STEP 3/5 ] Select the Perimeter sector to view your first contract."
                                             : "[ STEP 3/5 ] Accept the Tier [I] contract (750 cr) to deploy your Vanguard.";
        } else if (current_state == STATE_EXPEDITION || current_state == STATE_TRANSIT) {
            if (exped_state == EXPED_WAIT_DECISION) {
                msg = is_extraction ? "[ STEP 5/5 ] Sector cleared! Select 'Board Lander & Extract to Factorium' to claim your payout."
                                    : "[ STEP 4/5 ] Watch your position [@] on the top-right Grid Map. Select 'Press Forward' to advance.";
            } else if (exped_state == EXPED_COMBAT_WAIT_SKILL) {
                msg =
                    "[ STEP 4/5 ] Top-left Uplink logs every hit. Bottom-right Vanguard tracks your HP & Dread. Highlight [1-4] to preview "
                    "range/damage below.";
            } else if (exped_state == EXPED_COMBAT_WAIT_TARGET) {
                msg = "[ STEP 4/5 ] Select a hostile in range and press Enter to execute your attack.";
            } else if (exped_state == EXPED_COMBAT_WIN) {
                msg = "[ STEP 4/5 ] Hostile neutralized! Collect your spoils to continue.";
            }
        } else if (current_state == STATE_RETURN_TRANSIT) {
            msg = "[ STEP 5/5 ] Dock and review your Debriefing. Every 4 runs, the Panopticon collects your Audit Quota.";
        }
    } else if (runs_completed == 1 && current_state == STATE_HQ && current_hq_state == HQ_MAIN) {
        snprintf(buf, sizeof(buf), "[ TRAINING COMPLETE ] Heal with [%s], trade on the Bourse, or build Outposts. Remember to pay the Audit Quota!",
                 kb_label(KB_HQ_HEAL));
        msg = buf;
    }

    if (msg && *m_row <= ui_matrix_bottom) {
        int wrap_w = ui_matrix_right - ui_menu_x + 1;
        if (wrap_w < 20) wrap_w = 20;
        char t_lines[MAX_PANEL_LINES][MAX_LINE_LEN] = {{0}};
        int tlc = wrap_text_to_panel(msg, wrap_w, t_lines);
        for (int i = 0; i < tlc && *m_row <= ui_matrix_bottom; i++) {
            print_matrix_line((*m_row)++, ui_menu_x, "\033[1;36m%s\033[0m", t_lines[i]);
        }
        if (!((current_state == STATE_EXPEDITION || current_state == STATE_TRANSIT) && exped_state == EXPED_COMBAT_WAIT_SKILL)) {
            (*m_row)++;
        }
    }
}

static const char* get_tutorial_focus_panel(void) {
    if (!gRules.tutorial_enabled || runs_completed > 0) return NULL;

    if (current_state == STATE_HQ && current_hq_state == HQ_MAIN) {
        int living = 0;
        for (int p = 0; p < gRules.combat_slots; p++) {
            int pid = active_party[p];
            if (pid > 0 && c_crew_active[pid] == 1 && c_crew_health[pid] > 0) living++;
        }
        if (living < gRules.starter_class_count) return "vanguard";
        return "ledger";
    }
    if (current_state == STATE_EXPEDITION || current_state == STATE_TRANSIT) {
        if (exped_state == EXPED_WAIT_DECISION) return "ledger";
        if (exped_state == EXPED_COMBAT_WAIT_SKILL) return "uplink";
    }
    return NULL;
}

int main(int argc, char* argv[]) {
    (void)argc;
    (void)argv;
    setvbuf(stdout, NULL, _IOFBF, 524288);
    signal(SIGINT, handle_sigint);
#ifdef _WIN32
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCP(CP_UTF8);
    SetConsoleTitleA("KENOPOROS");
    HANDLE hOut = GetStdHandle(STD_OUTPUT_HANDLE);
    if (hOut != INVALID_HANDLE_VALUE) {
        DWORD dwMode = 0;
        if (GetConsoleMode(hOut, &dwMode)) {
            dwMode |= 0x0004;
            SetConsoleMode(hOut, dwMode);
        }
    }
    HANDLE hIn = GetStdHandle(STD_INPUT_HANDLE);
    DWORD orig_inMode = 0;
    bool has_orig_inMode = false;
    SetConsoleCtrlHandler(win_ctrl_handler, TRUE);
    if (hIn != INVALID_HANDLE_VALUE && GetConsoleMode(hIn, &orig_inMode)) {
        has_orig_inMode = true;
        DWORD inMode = orig_inMode;
        inMode &= ~(ENABLE_QUICK_EDIT_MODE | ENABLE_MOUSE_INPUT | ENABLE_ECHO_INPUT | ENABLE_LINE_INPUT);
        inMode |= ENABLE_EXTENDED_FLAGS;
        SetConsoleMode(hIn, inMode);
    }
#endif
#ifdef USE_TERMINAL
    printf("\033[?1049h\033[?25l\033]0;KENOPOROS\007");
    fflush(stdout);
#endif
#ifdef USE_SDL
    char* base_path = SDL_GetBasePath();
    if (base_path) {
        (void)chdir(base_path);
        SDL_free(base_path);
    }
#endif

    srand((unsigned int)time(NULL));
    for (int i = 0; i < MAX_COMBAT_SLOTS; i++) {
        active_party[i] = -1;
        enemy_party[i] = -1;
    }
    for (int i = 0; i < MAX_ENTITIES; i++) {
        c_overwatch_slot[i] = -1;
    }

    load_mod_hierarchy_and_priority();
    load_class_data();
    load_drill_data();
    load_enemy_data();
    load_equity_data();
    load_location_data();
    load_political_factions();
    load_event_data();
    load_curio_data();
    load_loot_data();
    load_skill_data();
    load_quirk_data();
    load_mutilation_data();
    load_reliquary_data();
    load_virtue_data();
    load_facility_data();
    load_bivouac_data();
    load_anomaly_data();
    load_graft_data();
    load_friction_data();
    load_mandate_data();
    load_status_data();
    load_dynasty_data();
    load_item_data();
    load_audio_data();

    init_game_rules("config.json");
    load_string_data();
    load_ui_schema();
    load_keybinds();
    load_theme_data();
    load_lore_data();
    load_encounter_data();
    load_window_data();
    init_term_audio();

    init_scripting_engine();
    refresh_continue_slot();
    push_event(EVENT_SYS_MSG, -1, -1, 0, "Terminal Engine hot-reloaded.");

#ifdef USE_SDL
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_TIMER | SDL_INIT_EVENTS | SDL_INIT_AUDIO) < 0) return 1;
    if (Mix_OpenAudio(44100, MIX_DEFAULT_FORMAT, 2, 2048) < 0) return 1;

    Mix_Volume(-1, gRules.master_volume);
    Mix_VolumeMusic(gRules.bgm_volume);
    sfx_hit = Mix_LoadWAV("data/audio/kinetic_strike.wav");
    sfx_heal = Mix_LoadWAV("data/audio/bio_stim.wav");
    bgm_dungeon = Mix_LoadMUS("data/audio/ambient_void.ogg");
    if (bgm_dungeon) Mix_PlayMusic(bgm_dungeon, -1);

    SDL_Window* window =
        SDL_CreateWindow("Kenoporos", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, 1280, 720, SDL_WINDOW_SHOWN | SDL_WINDOW_RESIZABLE);
    if (!window) return 1;
    SDL_Renderer* renderer = SDL_CreateRenderer(window, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    if (!renderer) return 1;
    SDL_RenderSetLogicalSize(renderer, 1280, 720);

    if (TTF_Init() == -1) return 1;
    if (!(IMG_Init(IMG_INIT_PNG) & IMG_INIT_PNG)) return 1;
    TTF_Font* global_font = TTF_OpenFont("font.ttf", 24);

    SDL_Texture* tex_bg = load_texture(renderer, "background.png");
    SDL_Texture* tex_btn = load_texture(renderer, "button.png");

    SDL_Surface* icon_surf = IMG_Load("data/icon.png");
    if (icon_surf) {
        SDL_SetWindowIcon(window, icon_surf);
        SDL_FreeSurface(icon_surf);
    }

    Uint64 last_time = SDL_GetPerformanceCounter();
#endif

    const float FIXED_TIME_STEP = 1.0f / 60.0f;
#ifdef USE_SDL
    const float MAX_DELTA_TIME = 0.25f;
#endif
    float accumulator = 0.0f;

    bool running = true;
    EscMenu esc_menu;
    esc_menu_init(&esc_menu);
    load_user_settings(&esc_menu.is_muted);
    set_term_audio_mute(esc_menu.is_muted);
    audio_apply_volume();

    while (running && !g_force_quit) {
        float delta_time = 0.0f;
        int player_input_key = -999;
#ifdef USE_SDL
        bool mouse_clicked = false;
#endif
        bool input_processed_this_frame = false;
        bool pending_full_clear = false;

#ifdef USE_SDL
        Uint64 current_time = SDL_GetPerformanceCounter();
        delta_time = (current_time - last_time) / (float)SDL_GetPerformanceFrequency();
        last_time = current_time;
        if (delta_time > MAX_DELTA_TIME) delta_time = MAX_DELTA_TIME;

        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            if (event.type == SDL_QUIT)
                running = false;
            else if (event.type == SDL_KEYDOWN) {
                SDL_Keycode key = event.key.keysym.sym;
                if (key == SDLK_F5) {
                    shutdown_engine();
                    load_mod_hierarchy_and_priority();
                    load_class_data();
                    load_drill_data();
                    load_enemy_data();
                    load_equity_data();
                    load_location_data();
                    load_political_factions();
                    load_event_data();
                    load_curio_data();
                    load_loot_data();
                    load_skill_data();
                    load_quirk_data();
                    load_mutilation_data();
                    load_reliquary_data();
                    load_virtue_data();
                    load_facility_data();
                    load_bivouac_data();
                    load_anomaly_data();
                    load_graft_data();
                    load_friction_data();
                    load_mandate_data();
                    load_status_data();
                    load_dynasty_data();
                    load_item_data();

                    init_game_rules("config.json");
                    load_string_data();
                    load_ui_schema();
                    load_keybinds();
                    load_theme_data();
                    load_lore_data();
                    load_encounter_data();
                    load_window_data();

                    init_scripting_engine();
                    for (int i = 1; i < MAX_ENTITIES; i++) {
                        if (c_crew_active[i] == 1) {
                            bool is_en = false;
                            for (int ep = 0; ep < MAX_COMBAT_SLOTS; ep++)
                                if (enemy_party[ep] == i) is_en = true;
                            if (!is_en) recalc_hero_stats(i);
                        }
                    }
                    push_event(EVENT_SYS_MSG, -1, -1, 0, "Terminal Engine hot-reloaded.");
                } else if (key == SDLK_EQUALS || key == SDLK_PLUS) {
                    gRules.master_volume += 10;
                    if (gRules.master_volume > 128) gRules.master_volume = 128;
                    Mix_Volume(-1, gRules.master_volume);
                    Mix_VolumeMusic(gRules.master_volume);
                    save_audio_config();

                    char bark[128];
                    snprintf(bark, sizeof(bark), ">> Audio Output: %d%%", (gRules.master_volume * 100) / 128);
                    push_event(EVENT_SYS_MSG, -1, -1, 0, bark);
                } else if (key == SDLK_MINUS) {
                    gRules.master_volume -= 10;
                    if (gRules.master_volume < 0) gRules.master_volume = 0;
                    Mix_Volume(-1, gRules.master_volume);
                    Mix_VolumeMusic(gRules.master_volume);
                    save_audio_config();
                } else if (key == SDLK_UP || key == SDLK_w) {
                    active_selection_index--;
                    if (active_selection_index < 1) active_selection_index = max_selection_index;
                } else if (key == SDLK_DOWN || key == SDLK_s) {
                    active_selection_index++;
                    if (active_selection_index > max_selection_index) {
                        active_selection_index = 1;
                        g_matrix_scroll = 0;
                    }
                } else if (key == SDLK_x) {
                    player_input_key = 88;
                } else if (key == SDLK_RETURN || key == SDLK_KP_ENTER || key == SDLK_SPACE) {
                    player_input_key = menu_command_map[active_selection_index];
                }
            } else if (event.type == SDL_MOUSEBUTTONDOWN && event.button.button == SDL_BUTTON_LEFT) {
                mouse_clicked = true;
            }
        }
#else
        delta_time = FIXED_TIME_STEP;

#ifdef _WIN32
        Sleep(16);
#else
        sleep_ms(16);
#endif

        if (_kbhit()) {
            int key = _getch();
            if (key == 3) {
                running = false;
                break;
            }
            if (esc_menu.is_open) {
                if (esc_menu.awaiting_key) {
                    if (key == 224 || key == 0) {
                        (void)_getch();
                        key = -1;
                    } else if (key == 27) {
                        for (int w = 0; w < 10 && !_kbhit(); w++) sleep_ms(1);
                        if (_kbhit()) {
                            int c2 = _getch();
                            if (c2 == '[') {
                                for (int s = 0; s < 8; s++) {
                                    for (int w = 0; w < 5 && !_kbhit(); w++) sleep_ms(1);
                                    if (_kbhit()) {
                                        int ch = _getch();
                                        if ((ch >= 'A' && ch <= 'Z') || ch == '~') break;
                                    } else {
                                        break;
                                    }
                                }
                            }
                            key = -1;
                        }
                    }
                } else {
                    if (key == 224 || key == 0) {
                        int scan = _getch();
                        if (scan == 72)
                            key = ESC_KEY_UP;
                        else if (scan == 80)
                            key = ESC_KEY_DOWN;
                        else if (scan == 75)
                            key = ESC_KEY_LEFT;
                        else if (scan == 77)
                            key = ESC_KEY_RIGHT;
                    } else if (key == 27) {
                        for (int w = 0; w < 10 && !_kbhit(); w++) sleep_ms(1);
                        if (_kbhit() && _getch() == '[') {
                            int dir = _getch();
                            if (dir == 'A')
                                key = ESC_KEY_UP;
                            else if (dir == 'B')
                                key = ESC_KEY_DOWN;
                            else if (dir == 'D')
                                key = ESC_KEY_LEFT;
                            else if (dir == 'C')
                                key = ESC_KEY_RIGHT;
                            else
                                key = -1;
                        }
                    }
                }
                EscMenuAction action = esc_menu_handle_key(&esc_menu, key);
                bool is_nav = (key == ESC_KEY_UP || key == ESC_KEY_DOWN || kb_matches(key, KB_UP) || kb_matches(key, KB_DOWN));
                if (!is_nav) {
                    save_user_settings(esc_menu.is_muted);
                } else {
#ifdef _WIN32
                    if (hIn != INVALID_HANDLE_VALUE) FlushConsoleInputBuffer(hIn);
#else
                    while (_kbhit()) (void)_getch();
#endif
                }
                if (action == ESC_ACTION_TOGGLE_MUTE) {
                    set_term_audio_mute(esc_menu.is_muted);
                } else if (action == ESC_ACTION_HOT_RELOAD) {
                    bool in_run = (current_state != STATE_MAIN_MENU && current_state != STATE_BRIEFING && current_state != STATE_GAME_OVER &&
                                   current_state != STATE_VICTORY);
                    hot_reload_all(in_run, &esc_menu.is_muted);
                    pending_full_clear = true;
                    push_event(EVENT_SYS_MSG, -1, -1, 0, ANSI_COLOR_CYAN ">> Terminal Engine hot-reloaded." ANSI_COLOR_RESET);
                } else if (action == ESC_ACTION_MAIN_MENU) {
                    reset_engine_state();
                    refresh_continue_slot();
                    current_state = STATE_MAIN_MENU;
                    current_menu_state = 0;
                    active_selection_index = 1;
                    g_matrix_scroll = 0;
                } else if (action == ESC_ACTION_QUIT_DESKTOP) {
                    running = false;
                }
                input_processed_this_frame = true;
            } else if (gModWindow.is_open) {
                int nav_v = 0, nav_h = 0;
                bool is_esc = false;

                if (key == 224 || key == 0) {
                    int scan = _getch();
                    if (scan == 72)
                        nav_v = -1;
                    else if (scan == 80)
                        nav_v = 1;
                    else if (scan == 75)
                        nav_h = -1;
                    else if (scan == 77)
                        nav_h = 1;
                } else if (key == 27) {
                    for (int w = 0; w < 10 && !_kbhit(); w++) sleep_ms(1);
                    if (_kbhit() && _getch() == '[') {
                        int dir = _getch();
                        if (dir == 'A')
                            nav_v = -1;
                        else if (dir == 'B')
                            nav_v = 1;
                        else if (dir == 'D')
                            nav_h = -1;
                        else if (dir == 'C')
                            nav_h = 1;
                    } else {
                        is_esc = true;
                    }
                } else if (kb_matches(key, KB_UP)) {
                    nav_v = -1;
                } else if (kb_matches(key, KB_DOWN)) {
                    nav_v = 1;
                } else if (kb_matches(key, KB_LEFT)) {
                    nav_h = -1;
                } else if (kb_matches(key, KB_RIGHT)) {
                    nav_h = 1;
                }

                if (is_esc) {
                    if (gModWindow.closable) {
                        char close_cb[64];
                        snprintf(close_cb, sizeof(close_cb), "%s", gModWindow.on_close);
                        gModWindow.is_open = false;
                        if (close_cb[0] != '\0') broadcast_lua_event(close_cb, 0);
                    }
                } else if (nav_v != 0 && gModWindow.option_count > 0) {
                    gModWindow.cursor = (gModWindow.cursor + nav_v + gModWindow.option_count) % gModWindow.option_count;
                    if (gModWindow.cursor < gModWindow.scroll) gModWindow.scroll = gModWindow.cursor;
                    if (gModWindow.cursor >= gModWindow.scroll + MOD_WIN_VIS_OPTS) {
                        gModWindow.scroll = gModWindow.cursor - MOD_WIN_VIS_OPTS + 1;
                    }
                } else if (nav_h != 0 && gModWindow.on_lr[0] != '\0' && gModWindow.option_count > 0) {
                    char lr_cb[64];
                    snprintf(lr_cb, sizeof(lr_cb), "%s", gModWindow.on_lr);
                    execute_script_hook(lr_cb, gModWindow.cursor + 1, nav_h);
                } else if (key == '\r' || key == '\n' || key == ' ' || (key >= '1' && key <= '9')) {
                    int pick = (key >= '1' && key <= '9') ? (key - '1') : gModWindow.cursor;
                    if (gModWindow.option_count == 0) {
                        if (gModWindow.closable) gModWindow.is_open = false;
                    } else if (pick >= 0 && pick < gModWindow.option_count && !gModWindow.options[pick].disabled) {
                        char next_win[32], opt_cb[64], sel_cb[64];
                        snprintf(next_win, sizeof(next_win), "%s", gModWindow.options[pick].next_window);
                        snprintf(opt_cb, sizeof(opt_cb), "%s", gModWindow.options[pick].lua_callback);
                        snprintf(sel_cb, sizeof(sel_cb), "%s", gModWindow.on_select);

                        if (next_win[0] != '\0') {
                            if (!open_data_window(next_win)) gModWindow.is_open = false;
                        } else if (opt_cb[0] != '\0') {
                            gModWindow.is_open = false;
                            broadcast_lua_event(opt_cb, pick + 1);
                        } else if (sel_cb[0] != '\0') {
                            gModWindow.is_open = false;
                            broadcast_lua_event(sel_cb, pick + 1);
                        } else {
                            gModWindow.is_open = false;
                        }
                    }
                }
                input_processed_this_frame = true;
            } else if (current_state == STATE_MAIN_MENU && current_menu_state == 5) {
                if (key == '\r' || key == '\n') {
                    if (strlen(active_charter_name) == 0) {
                        strcpy(active_charter_name, "Nameless Vanguard");
                    }
                    if (naming_new_charter) {
                        naming_new_charter = false;
                        current_state = STATE_BRIEFING;
                        current_menu_state = 0;
                        active_selection_index = 1;
                        g_matrix_scroll = 0;
                        player_input_key = -999;
                    } else {
                        current_state = rename_saved_state;
                        save_game();
                        reset_engine_state();
                        current_state = STATE_MAIN_MENU;
                        current_menu_state = 1;
                        fetch_save_slot_metadata();
                        refresh_continue_slot();
                    }
                } else if (key == 27) {
                    bool was_new = naming_new_charter;
                    naming_new_charter = false;
                    pending_new_slot = 0;
                    if (!was_new) reset_engine_state();
                    current_state = STATE_MAIN_MENU;
                    active_selection_index = 1;
                    g_matrix_scroll = 0;
                    player_input_key = -999;
                    current_menu_state = 1;
                } else if (key == 8 || key == 127) {
                    int len = strlen(active_charter_name);
                    if (len > 0) active_charter_name[len - 1] = '\0';
                } else if (key >= 32 && key <= 126) {
                    int len = strlen(active_charter_name);
                    if (len < 62) {
                        active_charter_name[len] = (char)key;
                        active_charter_name[len + 1] = '\0';
                    }
                }
                input_processed_this_frame = true;
            } else if (key == 224 || key == 0) {
                int scan_code = _getch();
                if (scan_code == 72)
                    active_selection_index--;
                else if (scan_code == 80)
                    active_selection_index++;
                else if (scan_code == 77) {
                    if (current_state == STATE_HQ && current_hq_state == HQ_ROSTER_MAIN) {
                        player_input_key = handle_roster_shift_lr(1);
                    } else {
                        player_input_key = handle_inline_lr(1, false);
                    }
                } else if (scan_code == 75) {
                    if (current_state == STATE_HQ && current_hq_state == HQ_ROSTER_MAIN) {
                        player_input_key = handle_roster_shift_lr(-1);
                    } else {
                        player_input_key = handle_inline_lr(-1, false);
                    }
                }
            } else if (key == 27) {
                for (int w = 0; w < 10 && !_kbhit(); w++) sleep_ms(1);
                if (_kbhit()) {
                    int c2 = _getch();
                    if (c2 == '[') {
                        int seq[8] = {0};
                        int seq_len = 0;
                        int dir = 0;
                        int amt_mod = 1;

                        while (seq_len < 8) {
                            for (int w = 0; w < 5 && !_kbhit(); w++) sleep_ms(1);
                            if (_kbhit()) {
                                int ch = _getch();
                                seq[seq_len++] = ch;
                                if (ch >= 'A' && ch <= 'Z') {
                                    dir = ch;
                                    break;
                                }
                            } else {
                                break;
                            }
                        }

                        if (seq_len >= 3 && seq[0] == '1' && seq[1] == ';') {
                            if (seq[2] == '2')
                                amt_mod = 10;
                            else if (seq[2] == '5')
                                amt_mod = 100;
                        }

                        if (dir == 'A')
                            active_selection_index--;
                        else if (dir == 'B')
                            active_selection_index++;
                        else if (dir == 'C') {
                            if (current_state == STATE_HQ && current_hq_state == HQ_ROSTER_MAIN) {
                                player_input_key = handle_roster_shift_lr(1);
                            } else {
                                player_input_key = handle_inline_lr(1, amt_mod >= 10);
                            }
                        } else if (dir == 'D') {
                            if (current_state == STATE_HQ && current_hq_state == HQ_ROSTER_MAIN) {
                                player_input_key = handle_roster_shift_lr(-1);
                            } else {
                                player_input_key = handle_inline_lr(-1, amt_mod >= 10);
                            }
                        }
                    }
                } else {
                    bool found_back = false;
                    for (int i = 1; i <= max_selection_index; i++) {
                        if (menu_command_map[i] == 0 || (current_state == STATE_MAIN_MENU && current_menu_state == 1 && menu_command_map[i] == 99)) {
                            player_input_key = menu_command_map[i];
                            found_back = true;
                            break;
                        }
                    }
                    if (!found_back && current_state != STATE_MAIN_MENU) {
                        esc_menu_handle_key(&esc_menu, 27);
                        input_processed_this_frame = true;
                    }
                }
            } else if (kb_matches(key, KB_UP)) {
                active_selection_index--;
            } else if (kb_matches(key, KB_DOWN)) {
                active_selection_index++;
            } else if (kb_matches(key, KB_RIGHT)) {
                if (current_state == STATE_HQ && current_hq_state == HQ_ROSTER_MAIN) {
                    player_input_key = handle_roster_shift_lr(1);
                } else {
                    player_input_key = handle_inline_lr(1, isupper((unsigned char)key) != 0);
                }
            } else if (kb_matches(key, KB_LEFT)) {
                if (current_state == STATE_HQ && current_hq_state == HQ_ROSTER_MAIN) {
                    player_input_key = handle_roster_shift_lr(-1);
                } else {
                    player_input_key = handle_inline_lr(-1, isupper((unsigned char)key) != 0);
                }
            } else if (current_state == STATE_HQ && current_hq_state == HQ_MAIN && kb_matches(key, KB_HQ_EMBARK)) {
                player_input_key = 15;
            } else if (current_state == STATE_HQ && current_hq_state == HQ_MAIN && kb_matches(key, KB_HQ_HEAL)) {
                player_input_key = 6;
            } else if (current_state == STATE_HQ && current_hq_state == HQ_MAIN && kb_matches(key, KB_HQ_TRADE)) {
                player_input_key = 1;
            } else if (current_state == STATE_HQ && current_hq_state == HQ_ROSTER_MAIN && kb_matches(key, KB_VIEW_CYCLE)) {
                player_input_key = 9;
            } else if (current_state == STATE_HQ && (current_hq_state == HQ_VAULT || current_hq_state == HQ_DRILLS) &&
                       kb_matches(key, KB_VIEW_CYCLE)) {
                player_input_key = 501;
            } else if (current_state == STATE_HQ && current_hq_state == HQ_ROSTER_MAIN && kb_matches(key, KB_ROSTER_CLEAR)) {
                player_input_key = 67;
            } else if (current_state == STATE_HQ && current_hq_state == HQ_ROSTER_MAIN && kb_matches(key, KB_DISMISS_BURN)) {
                int hov = menu_command_map[active_selection_index];
                if (hov >= 1001 && hov < 1000 + MAX_ENTITIES) player_input_key = 4000 + (hov - 1000);
            } else if (current_state == STATE_MAIN_MENU && current_menu_state == 1 && kb_matches(key, KB_DISMISS_BURN)) {
                player_input_key = 88;
            } else if (current_state == STATE_MAIN_MENU && current_menu_state == 1 && kb_matches(key, KB_RENAME)) {
                player_input_key = 78;
            } else if (current_state == STATE_HQ && current_hq_state == HQ_VAULT && kb_matches(key, KB_UNEQUIP_ALL)) {
                player_input_key = 503;
            } else if (current_state == STATE_HQ && (current_hq_state == HQ_DEPOT || current_hq_state == HQ_CARGO_OVERFLOW) &&
                       kb_matches(key, KB_MANIFEST_LOAD)) {
                player_input_key = 76;
            } else if (current_state == STATE_HQ && (current_hq_state == HQ_DEPOT || current_hq_state == HQ_CARGO_OVERFLOW) &&
                       kb_matches(key, KB_MANIFEST_SAVE)) {
                player_input_key = 77;
            } else if (current_state == STATE_HQ && (current_hq_state == HQ_DEPOT_TRANSFER || current_hq_state == HQ_TRADE_TRANSFER) &&
                       kb_matches(key, KB_BIG_RIGHT)) {
                player_input_key = 100;
            } else if (current_state == STATE_HQ && (current_hq_state == HQ_DEPOT_TRANSFER || current_hq_state == HQ_TRADE_TRANSFER) &&
                       kb_matches(key, KB_BIG_LEFT)) {
                player_input_key = -100;
            } else if (current_state == STATE_HQ && (current_hq_state == HQ_DEPOT_TRANSFER || current_hq_state == HQ_TRADE_TRANSFER) &&
                       kb_matches(key, KB_MAX_RIGHT)) {
                player_input_key = 10000;
            } else if (current_state == STATE_HQ && (current_hq_state == HQ_DEPOT_TRANSFER || current_hq_state == HQ_TRADE_TRANSFER) &&
                       kb_matches(key, KB_MAX_LEFT)) {
                player_input_key = -10000;
            } else if ((current_state == STATE_EXPEDITION || current_state == STATE_TRANSIT) && exped_state == EXPED_COMBAT_WAIT_SKILL &&
                       kb_matches(key, KB_COMBAT_PASS)) {
                player_input_key = 25;
            } else if ((current_state == STATE_EXPEDITION || current_state == STATE_TRANSIT) && exped_state == EXPED_COMBAT_WAIT_SKILL &&
                       kb_matches(key, KB_COMBAT_MOVE)) {
                player_input_key = 26;
            } else if ((current_state == STATE_EXPEDITION || current_state == STATE_TRANSIT) && exped_state == EXPED_COMBAT_WAIT_SKILL &&
                       kb_matches(key, KB_COMBAT_INSPECT)) {
                player_input_key = 28;
            } else if ((current_state == STATE_EXPEDITION || current_state == STATE_TRANSIT) && exped_state == EXPED_COMBAT_WAIT_SKILL &&
                       kb_matches(key, KB_COMBAT_LOG)) {
                player_input_key = 29;
            } else if ((current_state == STATE_EXPEDITION || current_state == STATE_TRANSIT) && exped_state == EXPED_COMBAT_WAIT_SKILL &&
                       kb_matches(key, KB_COMBAT_OVERCLOCK)) {
                player_input_key = 30;
            } else if (kb_matches(key, KB_STEP_RIGHT)) {
                player_input_key = handle_inline_lr(1, true);
            } else if (kb_matches(key, KB_STEP_LEFT)) {
                player_input_key = handle_inline_lr(-1, true);
            } else if (key == '\r' || key == '\n' || key == ' ') {
                player_input_key = menu_command_map[active_selection_index];
            } else if (kb_matches(key, KB_HOT_RELOAD)) {
                bool in_run = (current_state != STATE_MAIN_MENU && current_state != STATE_BRIEFING && current_state != STATE_GAME_OVER &&
                               current_state != STATE_VICTORY);
                hot_reload_all(in_run, &esc_menu.is_muted);
                pending_full_clear = true;
                push_event(EVENT_SYS_MSG, -1, -1, 0, ANSI_COLOR_CYAN ">> Terminal Engine hot-reloaded." ANSI_COLOR_RESET);
                input_processed_this_frame = true;
            } else if (key >= '1' && key <= '9') {
                int index = key - '0';
                if (index <= max_selection_index) {
                    active_selection_index = index;
                    player_input_key = menu_command_map[active_selection_index];
                }
            } else if (key == '0') {
                if (max_selection_index >= 10) {
                    active_selection_index = 10;
                    player_input_key = menu_command_map[10];
                }
            }

            if (player_input_key != -999) {
                input_processed_this_frame = true;
                if (player_input_key == 0 || player_input_key == 99) {
                    audio_play_sfx("ui_cancel");
                } else {
                    audio_play_sfx("ui_confirm");
                }
            }

            if (active_selection_index < 1) active_selection_index = max_selection_index;
            if (active_selection_index > max_selection_index) {
                active_selection_index = 1;
                g_matrix_scroll = 0;
            }
        }
#endif

        accumulator += delta_time;
        bool in_exped = (current_state == STATE_EXPEDITION || current_state == STATE_TRANSIT);
        bool in_combat = in_exped && (exped_state >= EXPED_COMBAT_INIT && exped_state <= EXPED_COMBAT_ENEMY_ACT);
        update_term_audio(delta_time, in_exped, in_combat, boss_spawned == 1);
        if (player_input_key != -999 && accumulator < FIXED_TIME_STEP) {
            accumulator = FIXED_TIME_STEP;
        }
        while (accumulator >= FIXED_TIME_STEP) {
            if (current_state == STATE_MAIN_MENU && player_input_key != -999) {
                if (current_menu_state == 0) {
                    if (player_input_key == 5 && last_played_slot >= 1 && last_played_slot <= 3) {
                        set_active_save_slot(last_played_slot);
                        if (load_game()) {
                            if (current_state == STATE_MAIN_MENU || current_state == STATE_GAME_OVER) current_state = STATE_HQ;
                            if (current_state == STATE_HQ) current_hq_state = HQ_MAIN;
                            active_selection_index = 1;
                            g_matrix_scroll = 0;
                            player_input_key = -999;
                        }
                    } else if (player_input_key == 1) {
                        current_menu_state = 1;
                        fetch_save_slot_metadata();
                    } else if (player_input_key == 2)
                        running = false;
                    else if (player_input_key == 3) {
                        current_menu_state = 2;
                    } else if (player_input_key == 4) {
                        current_menu_state = 3;
                        menu_page = 0;
                    }
                } else if (current_menu_state == 2) {
                    if (player_input_key == 0) current_menu_state = 0;
                } else if (current_menu_state == 1) {
                    if (player_input_key == 88) {
                        if (active_selection_index >= 1 && active_selection_index <= 3) {
                            char filename[64];
                            char full_path[256];
                            snprintf(filename, sizeof(filename), "save_slot_%d.json", active_selection_index);
                            get_opensage_path(full_path, sizeof(full_path), "Kenoporos", filename);

                            remove(full_path);
                            fetch_save_slot_metadata();
                            refresh_continue_slot();
                            pending_full_clear = true;
                        }
                    } else if (player_input_key == 78) {
                        if (active_selection_index >= 1 && active_selection_index <= 3) {
                            set_active_save_slot(active_selection_index);
                            if (load_game()) {
                                rename_saved_state = current_state;
                                current_state = STATE_MAIN_MENU;
                                naming_new_charter = false;
                                current_menu_state = 5;
                            }
                        }
                    } else if (player_input_key >= 10 && player_input_key <= 12) {
                        int slot = player_input_key - 10 + 1;
                        set_active_save_slot(slot);
                        if (!load_game()) {
                            pending_new_slot = slot;
                            reset_engine_state();
                            c_credits[0] = campaign_start_credits;
                            if (MAX_ITEMS > 1) hq_cargo[1] = campaign_start_iron;
                            if (MAX_ITEMS > 2) hq_cargo[2] = campaign_start_fuel;
                            global_debt_cycle = (gRules.audit_cycle_length > 0) ? gRules.audit_cycle_length : 4;
                            audit_quota = (gRules.starting_audit_quota > 0) ? gRules.starting_audit_quota : 1500;
                            run_seed = (unsigned int)time(NULL) ^ (clock() << 16);
                            srand(run_seed);
                            active_charter_name[0] = '\0';
                            naming_new_charter = true;
                            current_menu_state = 5;
                        } else {
                            save_last_played_slot(slot);
                            if (current_state == STATE_MAIN_MENU || current_state == STATE_GAME_OVER) {
                                current_state = STATE_HQ;
                            }
                            if (current_state == STATE_HQ) current_hq_state = HQ_MAIN;
                            active_selection_index = 1;
                            g_matrix_scroll = 0;
                            player_input_key = -999;
                        }
                    } else if (player_input_key == 99) {
                        refresh_continue_slot();
                        current_menu_state = 0;
                    }
                } else if (current_menu_state == 3) {
                    if (player_input_key == 0) {
                        current_menu_state = 0;
                        save_mod_load_order();
                        hot_reload_all(false, &esc_menu.is_muted);
                    } else if (player_input_key == 91 && menu_page > 0)
                        menu_page--;
                    else if (player_input_key == 92)
                        menu_page++;
                    else if (player_input_key >= 100) {
                        selected_mod_idx = player_input_key - 100;
                        current_menu_state = 4;
                    }
                } else if (current_menu_state == 4) {
                    if (player_input_key == 0)
                        current_menu_state = 3;
                    else if (player_input_key == 1) {
                        known_mods[selected_mod_idx].active = !known_mods[selected_mod_idx].active;
                    } else if (player_input_key == 2) {
                        if (selected_mod_idx > 0) {
                            ModEntry temp = known_mods[selected_mod_idx];
                            known_mods[selected_mod_idx] = known_mods[selected_mod_idx - 1];
                            known_mods[selected_mod_idx - 1] = temp;
                            selected_mod_idx--;
                        }
                    } else if (player_input_key == 3) {
                        if (selected_mod_idx < known_mod_count - 1) {
                            ModEntry temp = known_mods[selected_mod_idx];
                            known_mods[selected_mod_idx] = known_mods[selected_mod_idx + 1];
                            known_mods[selected_mod_idx + 1] = temp;
                            selected_mod_idx++;
                        }
                    }
                }
            } else if (current_state == STATE_BRIEFING && player_input_key != -999) {
                if (player_input_key == 2 && current_menu_state > 0) {
                    current_menu_state--;
                } else if (player_input_key == 1 && current_menu_state + 1 < gLore.briefing_page_count) {
                    current_menu_state++;
                } else if (player_input_key == 1 || player_input_key == 3) {
                    generate_quest_board();
                    current_state = STATE_HQ;
                    current_hq_state = HQ_MAIN;
                    if (pending_new_slot >= 1 && pending_new_slot <= 3) {
                        save_last_played_slot(pending_new_slot);
                        pending_new_slot = 0;
                    }
                    save_game();
                    refresh_continue_slot();

                    current_menu_state = 0;
                    active_selection_index = 1;
                    g_matrix_scroll = 0;
                    player_input_key = -999;
                    push_event(EVENT_SYS_MSG, -1, -1, 0, ANSI_COLOR_CYAN ">> WELCOME TO THE FACTORIUM. SURVIVE." ANSI_COLOR_RESET);
                }
            } else if (current_state == STATE_VICTORY && player_input_key == 99) {
                refresh_continue_slot();
                current_state = STATE_MAIN_MENU;
                current_menu_state = 0;
            } else if (current_state == STATE_GAME_OVER && player_input_key == 99) {
                refresh_continue_slot();
                current_state = STATE_MAIN_MENU;
                current_menu_state = 0;
            }

            else if (current_state == STATE_HQ) {
                update_hq_logic(FIXED_TIME_STEP, player_input_key);
            } else if (current_state == STATE_EMBARK) {
                update_embark_logic(FIXED_TIME_STEP, player_input_key);
            } else if (current_state == STATE_EXPEDITION || current_state == STATE_TRANSIT) {
                update_expedition_logic(FIXED_TIME_STEP, player_input_key);

                if (current_state == STATE_RETURN_TRANSIT) {
                    int stashed_total = 0;
                    for (int i = 1; i < MAX_ITEMS; i++) {
                        if (item_auto_stash[i] == 1 && ship_cargo[i] > 0) {
                            hq_cargo[i] += ship_cargo[i];
                            stashed_total += ship_cargo[i];
                            ship_cargo[i] = 0;
                        }
                    }
                    if (stashed_total > 0) {
                        char st_msg[128];
                        snprintf(st_msg, sizeof(st_msg), ANSI_COLOR_GREEN ">> Unloaded %d unit(s) of salvage/cargo into the Depot." ANSI_COLOR_RESET,
                                 stashed_total);
                        push_event(EVENT_SYS_MSG, -1, -1, 0, st_msg);
                    }
                    for (int i = 1; i < MAX_ENTITIES; i++) {
                        if (c_crew_active[i] == 1 && c_crew_stress[i] < 0) {
                            c_crew_stress[i] = 0;
                        }
                    }
                    save_game();
                }

            } else if (current_state == STATE_RETURN_TRANSIT) {
                update_return_transit_logic(FIXED_TIME_STEP, player_input_key);
            }

            process_event_queue();
            accumulator -= FIXED_TIME_STEP;
            player_input_key = -999;
        }

        // RENDER PIPELINE
#ifdef USE_SDL
        int win_x = 0, win_y = 0;
        SDL_GetMouseState(&win_x, &win_y);
        float logical_x = 0, logical_y = 0;
        SDL_RenderWindowToLogical(renderer, win_x, win_y, &logical_x, &logical_y);
        int mouse_x = (int)logical_x;
        int mouse_y = (int)logical_y;

        SDL_SetRenderDrawColor(renderer, 10, 10, 15, 255);
        SDL_RenderClear(renderer);

        int clicked_cmd = -1;
        if (current_state == STATE_MAIN_MENU) {
            clicked_cmd =
                render_sdl_main_menu(renderer, global_font, tex_bg, tex_btn, current_menu_state, save_slot_labels, mouse_x, mouse_y, mouse_clicked);
        } else if (current_state == STATE_BRIEFING) {
            clicked_cmd = render_sdl_briefing(renderer, global_font, tex_bg, tex_btn, mouse_x, mouse_y, mouse_clicked);
        } else if (current_state == STATE_GAME_OVER) {
            clicked_cmd = render_sdl_game_over(renderer, global_font, tex_bg, tex_btn, mouse_x, mouse_y, mouse_clicked);
        } else if (current_state == STATE_HQ) {
            clicked_cmd = render_sdl_hq(renderer, global_font, tex_bg, tex_btn, current_hq_state, mouse_x, mouse_y, mouse_clicked);
        } else if (current_state == STATE_EMBARK) {
            clicked_cmd = render_sdl_embark(renderer, global_font, tex_bg, tex_btn, mouse_x, mouse_y, mouse_clicked);
        } else if (current_state == STATE_EXPEDITION || current_state == STATE_TRANSIT) {
            clicked_cmd = render_sdl_expedition(renderer, global_font, tex_bg, tex_btn, exped_state, mouse_x, mouse_y, mouse_clicked);
        }

        if (clicked_cmd != -1) {
            char cmdbuf[16];
            snprintf(cmdbuf, sizeof(cmdbuf), "%d", clicked_cmd);
            strcpy(input_buffer, cmdbuf);
            input_len = strlen(input_buffer);

            SDL_Event fake_event;
            fake_event.type = SDL_KEYDOWN;
            fake_event.key.keysym.sym = SDLK_RETURN;
            SDL_PushEvent(&fake_event);
        }

        SDL_RenderPresent(renderer);
#else
#ifdef USE_TERMINAL
        static int last_main_state = -1;
        static int last_menu_state = -1;
        static int last_term_input_len = -1;
        static int last_selection_index = -1;
        static int last_hq_render_state = -1;
        static int last_exped_state = -1;
        static int last_node = -1;
        static int last_embark_loc = -1;
        static bool last_mod_win_open = false;
        static char last_mod_win_title[64] = "";
        static bool last_esc_open = false;
        static EscMenuPage last_esc_page = ESC_PAGE_MAIN;
        static char last_now_playing[128] = "";
        static int last_menu_page = -1;
        static bool last_roster_detail = false;
        static bool last_roster_aff = false;
        static int last_vault_slot = -1;
        static int last_drill_hero = -1;
        static bool last_debrief_mode = false;
        bool force_term_render = false;
        bool needs_full_clear = pending_full_clear;
        bool only_cursor_moved = false;

        if (input_processed_this_frame || pending_full_clear) {
            force_term_render = true;
        }
        if (esc_menu.is_open != last_esc_open || esc_menu.page != last_esc_page) {
            last_esc_open = esc_menu.is_open;
            last_esc_page = esc_menu.page;
            force_term_render = true;
            needs_full_clear = true;
        }
        if (esc_menu.is_open && esc_menu.page == ESC_PAGE_PLAYLIST) {
            const char* np = audio_get_now_playing();
            if (strcmp(np, last_now_playing) != 0) {
                snprintf(last_now_playing, sizeof(last_now_playing), "%s", np);
                force_term_render = true;
            }
        }
        if (menu_page != last_menu_page) {
            last_menu_page = menu_page;
            force_term_render = true;
        }
        if (roster_detail_mode != last_roster_detail || roster_affinity_mode != last_roster_aff) {
            last_roster_detail = roster_detail_mode;
            last_roster_aff = roster_affinity_mode;
            force_term_render = true;
        }
        if (selected_vault_slot != last_vault_slot || selected_drill_hero != last_drill_hero) {
            last_vault_slot = selected_vault_slot;
            last_drill_hero = selected_drill_hero;
            force_term_render = true;
        }
        if (debrief_review_mode != last_debrief_mode) {
            last_debrief_mode = debrief_review_mode;
            force_term_render = true;
        }

        if ((int)current_hq_state != last_hq_render_state) {
            for (int i = 0; i < MAX_LOG_LINES; i++) sys_log[i][0] = '\0';
            last_hq_render_state = current_hq_state;
            active_selection_index = 1;
            g_matrix_scroll = 0;
            force_term_render = true;
        }
        if ((int)current_state != last_main_state) {
            if (current_state == STATE_MAIN_MENU || last_main_state == STATE_MAIN_MENU || current_state == STATE_GAME_OVER ||
                current_state == STATE_VICTORY) {
                needs_full_clear = true;
            }
            for (int i = 0; i < MAX_LOG_LINES; i++) sys_log[i][0] = '\0';
            last_main_state = current_state;
            active_selection_index = 1;
            g_matrix_scroll = 0;
            force_term_render = true;
        }
        if ((int)current_menu_state != last_menu_state) {
            last_menu_state = current_menu_state;
            active_selection_index = 1;
            g_matrix_scroll = 0;
            force_term_render = true;
            if (current_state == STATE_MAIN_MENU) {
                needs_full_clear = true;
            }
        }
        if ((int)exped_state != last_exped_state) {
            last_exped_state = exped_state;
            active_selection_index = 1;
            g_matrix_scroll = 0;
            force_term_render = true;
        }

        if (selected_embark_loc != last_embark_loc) {
            last_embark_loc = selected_embark_loc;
            active_selection_index = 1;
            g_matrix_scroll = 0;
            force_term_render = true;
        }
        if (gModWindow.is_open != last_mod_win_open || strcmp(gModWindow.title, last_mod_win_title) != 0) {
            last_mod_win_open = gModWindow.is_open;
            snprintf(last_mod_win_title, sizeof(last_mod_win_title), "%s", gModWindow.title);
            force_term_render = true;
            needs_full_clear = true;
        }
        if (current_node != last_node) {
            last_node = current_node;
            force_term_render = true;
        }
        if (input_len != last_term_input_len) {
            force_term_render = true;
            last_term_input_len = input_len;
        }
        if (active_selection_index != last_selection_index) {
            if (last_selection_index != -1) {
                audio_play_sfx("ui_move");
            }
            if (!force_term_render && !needs_full_clear) {
                only_cursor_moved = true;
            }
            force_term_render = true;
            last_selection_index = active_selection_index;
        }

        int cols = 100, rows = 30;
#ifdef _WIN32
        CONSOLE_SCREEN_BUFFER_INFO csbi;
        if (GetConsoleScreenBufferInfo(GetStdHandle(STD_OUTPUT_HANDLE), &csbi)) {
            cols = csbi.srWindow.Right - csbi.srWindow.Left + 1;
            rows = csbi.srWindow.Bottom - csbi.srWindow.Top + 1;
        }
#else
        struct winsize w;
        if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &w) != -1) {
            cols = w.ws_col;
            rows = w.ws_row;
        }
#endif

        static int last_cols = 0;
        static int last_rows = 0;

        if (cols != last_cols || rows != last_rows) {
            force_term_render = true;
            needs_full_clear = true;
            last_cols = cols;
            last_rows = rows;
        }

        if (force_term_render) {
            if (needs_full_clear) {
                printf("\033[?2026h\033[0m\033[2J\033[3J\033[H\033[?25l");
            } else {
                printf("\033[?2026h\033[H\033[?25l");
            }

            if (cols < 100 || rows < 30) {
                printf("\033[2;2H\033[1;31m[ SYSTEM HALTED ]\033[0m\n");
                printf("\033[4;2HTerminal window is too small: %dx%d\n", cols, rows);
                printf("\033[5;2HPlease resize to at least 100x30 to prevent UI tearing.\n");
                printf("\033[?2026l");
                fflush(stdout);
                continue;
            }
            if (esc_menu.is_open && !needs_full_clear) {
                esc_menu_render(&esc_menu, cols, rows);
                printf("\033[?2026l");
                fflush(stdout);
                continue;
            }
            if (gModWindow.is_open && !needs_full_clear) {
                mod_window_render(&gModWindow, cols, rows);
                printf("\033[?2026l");
                fflush(stdout);
                continue;
            }

            int opt_idx = 1;
            int m_row = 14;

            if (current_state != STATE_MAIN_MENU) {
                int left_w = (cols * 2) / 3 - 2;
                int right_x = left_w + 4;
                int right_w = cols - right_x - 1;
                int cur_y[2] = {2, 2};
                if (!only_cursor_moved && right_x > left_w + 2) {
                    int gw = right_x - (left_w + 2);
                    for (int gy = 2; gy < rows; gy++) {
                        printf("\033[%d;%dH%*s", gy, left_w + 2, gw, "");
                    }
                }

                for (int i = 0; i < ui_panel_count; i++) {
                    if (!ui_panels[i].active) continue;
                    int col = ui_panels[i].column;
                    int x = (col == 0) ? 2 : right_x;
                    int w = (col == 0) ? left_w : right_w;
                    int y = cur_y[col];

                    int h = ui_panels[i].fill_remaining ? (rows - y) : ui_panels[i].min_height;
                    if (y + h > rows) h = rows - y;
                    if (h < 3) continue;

                    if (!only_cursor_moved) {
                        char panel_title[96];
                        const char* focus_id = get_tutorial_focus_panel();
                        bool is_focused = (focus_id && strcmp(ui_panels[i].id, focus_id) == 0);

                        if (gRules.tutorial_enabled && runs_completed == 0) {
                            const char* hint = "";
                            if (strcmp(ui_panels[i].id, "vanguard") == 0)
                                hint = " - Your Active Squad";
                            else if (strcmp(ui_panels[i].id, "ledger") == 0)
                                hint = (current_state == STATE_HQ || current_state == STATE_EMBARK) ? " - Credits & Audit" : " - Map & Cargo";
                            else if (strcmp(ui_panels[i].id, "uplink") == 0)
                                hint = " - Event Log";
                            else if (strcmp(ui_panels[i].id, "matrix") == 0)
                                hint = " - Actions";

                            snprintf(panel_title, sizeof(panel_title), "%s%s%s", ui_panels[i].title, hint, is_focused ? " [LOOK HERE]" : "");
                        } else {
                            snprintf(panel_title, sizeof(panel_title), "%s", ui_panels[i].title);
                        }

                        draw_box(x, y, w, h, panel_title, is_focused);
                    }

                    if (strcmp(ui_panels[i].id, "uplink") == 0) {
                        ui_uplink_x = x + 2;
                        ui_uplink_y = y + 1;
                        ui_uplink_w = w - 4;
                        ui_uplink_h = h - 2;
                    }
                    if (strcmp(ui_panels[i].id, "matrix") == 0) {
                        if (!only_cursor_moved) {
                            for (int row = 0; row < h - 2; row++) {
                                printf("\033[%d;%dH%*s", y + 1 + row, x + 2, w - 4, "");
                            }
                        }
                        ui_menu_x = x + 2;
                        ui_matrix_top = y + 1;
                        ui_matrix_right = x + w - 3;
                        ui_matrix_bottom = y + h - 2;
                        m_row = y + 1;
                        g_matrix_buf_active = true;
                        g_matrix_buf_max_row = 0;
                        g_active_row_start = -1;
                        g_active_row_end = -1;
                        memset(g_matrix_buf, 0, sizeof(g_matrix_buf));
                    } else if (!only_cursor_moved) {
                        render_panel_content(&ui_panels[i], x + 2, y + 1, w - 4, h - 2);
                    }

                    cur_y[col] += h + 1;
                }
            } else {
                ui_menu_x = 4;
                ui_matrix_right = cols - 3;
                ui_matrix_bottom = rows - 2;
                m_row = 12;
                if (needs_full_clear) {
                    render_title_backdrop(cols, rows);
                }
            }

            char buffer[512];
            if (current_state != STATE_MAIN_MENU && current_state != STATE_BRIEFING && current_state != STATE_GAME_OVER &&
                current_state != STATE_VICTORY) {
                render_tutorial_banner(&m_row);
            }
            if (current_state == STATE_MAIN_MENU) {
                if (current_menu_state == 0) {
                    if (last_played_slot >= 1 && last_played_slot <= 3 && continue_label[0] != '\0') {
                        print_ui_option(opt_idx, active_selection_index, continue_label, &m_row);
                        menu_command_map[opt_idx++] = 5;
                    }
                    print_ui_option(opt_idx, active_selection_index, T("menu_play", "Swear/Load Fealty Oath"), &m_row);
                    menu_command_map[opt_idx++] = 1;
                    print_ui_option(opt_idx, active_selection_index, T("menu_tome", "Tome of Warfare"), &m_row);
                    menu_command_map[opt_idx++] = 3;
                    print_ui_option(opt_idx, active_selection_index, T("menu_mods", "The Grand Archives (Mods)"), &m_row);
                    menu_command_map[opt_idx++] = 4;
                    print_ui_option(opt_idx, active_selection_index, T("menu_quit", "Abandon Campaign"), &m_row);
                    menu_command_map[opt_idx++] = 2;
                } else if (current_menu_state == 1) {
                    for (int i = 0; i < 3; i++) {
                        print_ui_option(opt_idx, active_selection_index, save_slot_labels[i], &m_row);
                        menu_command_map[opt_idx++] = 10 + i;
                    }
                    m_row++;
                    print_matrix_line(m_row++, ui_menu_x, "\033[90m[ Press '%s' to Burn | '%s' to Rename ]\033[0m", kb_label(KB_DISMISS_BURN),
                                      kb_label(KB_RENAME));
                    print_ui_option(opt_idx, active_selection_index, "Back", &m_row);
                    menu_command_map[opt_idx++] = 99;
                } else if (current_menu_state == 2) {
                    for (int i = 0; i < gLore.tome_line_count; i++) {
                        print_matrix_line(m_row++, ui_menu_x, "%s", gLore.tome_lines[i]);
                    }
                    m_row++;
                    print_ui_option(opt_idx, active_selection_index, "Back to Menu", &m_row);
                    menu_command_map[opt_idx++] = 0;
                } else if (current_menu_state == 3) {
                    print_matrix_line(m_row++, ui_menu_x, "\033[90m══╡ \033[37mTHE GRAND ARCHIVES \033[90m╞══\033[0m");
                    m_row++;
                    int start_idx = menu_page * 10;
                    int displayed = 0;
                    for (int i = start_idx; i < known_mod_count && displayed < 10; i++) {
                        const char* status =
                            known_mods[i].active ? ANSI_COLOR_GREEN "[ ACTIVE ]  " ANSI_COLOR_RESET : ANSI_COLOR_RED "[ INACTIVE ]" ANSI_COLOR_RESET;
                        bool dep_missing = false;
                        if (known_mods[i].active && known_mods[i].requires[0] != '\0') {
                            dep_missing = true;
                            for (int d = 0; d < i; d++) {
                                if (known_mods[d].active && strcmp(known_mods[d].name, known_mods[i].requires) == 0) {
                                    dep_missing = false;
                                    break;
                                }
                            }
                        }
                        const char* dep_warn = dep_missing ? ANSI_COLOR_RED " [!REQ]" ANSI_COLOR_RESET : "";
                        snprintf(buffer, sizeof(buffer), "%s %s \033[90mv%s\033[0m%s", status, known_mods[i].title, known_mods[i].version, dep_warn);
                        print_ui_option(opt_idx, active_selection_index, buffer, &m_row);
                        menu_command_map[opt_idx++] = 100 + i;
                        displayed++;
                    }
                    m_row++;
                    if (menu_page > 0) {
                        print_ui_option(opt_idx, active_selection_index, "Previous Page", &m_row);
                        menu_command_map[opt_idx++] = 91;
                    }
                    if (start_idx + displayed < known_mod_count) {
                        print_ui_option(opt_idx, active_selection_index, "Next Page", &m_row);
                        menu_command_map[opt_idx++] = 92;
                    }
                    print_ui_option(opt_idx, active_selection_index, "Save & Apply Mods", &m_row);
                    menu_command_map[opt_idx++] = 0;
                } else if (current_menu_state == 4) {
                    ModEntry* m = &known_mods[selected_mod_idx];
                    print_matrix_line(m_row++, ui_menu_x, "\033[90m══╡ \033[37mMOD CONFIGURE: %s (v%s) \033[90m╞══\033[0m", m->title, m->version);
                    print_matrix_line(m_row++, ui_menu_x, "\033[90mAuthor: %s | Folder: %s\033[0m", m->author, m->name);
                    if (m->description[0] != '\0') {
                        print_matrix_line(m_row++, ui_menu_x, "%s", m->description);
                    }
                    if (m->requires[0] != '\0') {
                        print_matrix_line(m_row++, ui_menu_x, "\033[33mRequires (loaded above): %s\033[0m", m->requires);
                    }
                    m_row++;
                    const char* toggle_text = known_mods[selected_mod_idx].active ? "Disable Module" : "Enable Module";
                    print_ui_option(opt_idx, active_selection_index, toggle_text, &m_row);
                    menu_command_map[opt_idx++] = 1;

                    if (selected_mod_idx > 0) {
                        print_ui_option(opt_idx, active_selection_index, "Shift UP (Higher Priority)", &m_row);
                        menu_command_map[opt_idx++] = 2;
                    } else {
                        print_matrix_line(m_row++, ui_menu_x, "\033[90m   Shift UP (Max Priority Reached)\033[0m");
                    }

                    if (selected_mod_idx < known_mod_count - 1) {
                        print_ui_option(opt_idx, active_selection_index, "Shift DOWN (Lower Priority)", &m_row);
                        menu_command_map[opt_idx++] = 3;
                    } else {
                        print_matrix_line(m_row++, ui_menu_x, "\033[90m   Shift DOWN (Lowest Priority Reached)\033[0m");
                    }

                    m_row++;
                    print_ui_option(opt_idx, active_selection_index, "Back to Registry", &m_row);
                    menu_command_map[opt_idx++] = 0;
                } else if (current_menu_state == 5) {
                    print_matrix_line(m_row++, ui_menu_x, "\033[1;36m>> Enter New Charter Name: \033[0m");
                    print_matrix_line(m_row++, ui_menu_x, "%s_ ", active_charter_name);
                    m_row++;
                    print_matrix_line(m_row++, ui_menu_x, "\033[90m[ Press ENTER to Confirm ]\033[0m");
                }
            } else if (current_state == STATE_BRIEFING) {
                int p_idx = (current_menu_state < gLore.briefing_page_count) ? current_menu_state : 0;
                print_matrix_line(m_row++, ui_menu_x, "%s══╡ \033[37m%s [%d/%d] %s╞══\033[0m", gTheme.muted_color, gLore.briefing_header, p_idx + 1,
                                  gLore.briefing_page_count, gTheme.muted_color);
                m_row++;
                char b_lines[MAX_PANEL_LINES][MAX_LINE_LEN] = {{0}};
                int blc = 0;
                int b_wrap = ui_matrix_right - ui_menu_x - 4;
                if (b_wrap < 24) b_wrap = 24;
                if (b_wrap > 66) b_wrap = 66;
                for (int i = 0; i < gLore.briefing_line_counts[p_idx] && blc < MAX_PANEL_LINES; i++) {
                    if (i == 0) {
                        snprintf(b_lines[blc++], MAX_LINE_LEN, "\033[1;36m%s\033[0m", gLore.briefing_pages[p_idx][i]);
                    } else {
                        char wrapped[MAX_PANEL_LINES][MAX_LINE_LEN] = {{0}};
                        int wc = wrap_text_to_panel(gLore.briefing_pages[p_idx][i], b_wrap, wrapped);
                        for (int w = 0; w < wc && blc < MAX_PANEL_LINES; w++) {
                            snprintf(b_lines[blc++], MAX_LINE_LEN, "%s", wrapped[w]);
                        }
                    }
                }
                if (blc > 0) {
                    draw_gothic_panel(ui_menu_x, m_row, b_lines, blc, false);
                    m_row += blc + 3;
                }

                if (current_menu_state + 1 < gLore.briefing_page_count) {
                    print_ui_option(opt_idx, active_selection_index, T("briefing_next", "Next Slide"), &m_row);
                    menu_command_map[opt_idx++] = 1;
                } else {
                    print_ui_option(opt_idx, active_selection_index, T("briefing_start", "Sign Charter & Take Command"), &m_row);
                    menu_command_map[opt_idx++] = 1;
                }
                if (current_menu_state > 0) {
                    print_ui_option(opt_idx, active_selection_index, "Previous Slide", &m_row);
                    menu_command_map[opt_idx++] = 2;
                }
                if (current_menu_state + 1 < gLore.briefing_page_count) {
                    print_ui_option(opt_idx, active_selection_index, "Skip Briefing & Take Command", &m_row);
                    menu_command_map[opt_idx++] = 3;
                }
            } else if (current_state == STATE_GAME_OVER) {
                char go_lines[MAX_PANEL_LINES][MAX_LINE_LEN] = {{0}};
                int lc = 0;
                int gwrap = ui_matrix_right - ui_menu_x - 4;
                if (gwrap > 60) gwrap = 60;
                if (gwrap < 20) gwrap = 20;
                snprintf(go_lines[lc++], MAX_LINE_LEN, ANSI_COLOR_RED "%s" ANSI_COLOR_RESET, T("gameover_header", ">>> CHARTER LIQUIDATED <<<"));
                lc += wrap_text_to_panel_max(game_over_reason, gwrap, &go_lines[lc], MAX_PANEL_LINES - lc);
                draw_gothic_panel(ui_menu_x, m_row, go_lines, lc, true);
                m_row += lc + 3;
                print_ui_option(opt_idx, active_selection_index, T("gameover_btn", "Accept Fate"), &m_row);
                menu_command_map[opt_idx++] = 99;
            } else if (current_state == STATE_VICTORY) {
                char v_lines[MAX_PANEL_LINES][MAX_LINE_LEN] = {{0}};
                int lc = 0;
                int vwrap = ui_matrix_right - ui_menu_x - 4;
                if (vwrap > 60) vwrap = 60;
                if (vwrap < 20) vwrap = 20;
                snprintf(v_lines[lc++], MAX_LINE_LEN, ANSI_COLOR_YELLOW "%s" ANSI_COLOR_RESET,
                         T("victory_header", ">>> CHARTER SOVEREIGNTY ACHIEVED <<<"));
                lc += wrap_text_to_panel_max(victory_summary, vwrap, &v_lines[lc], MAX_PANEL_LINES - lc);
                draw_gothic_panel(ui_menu_x, m_row, v_lines, lc, false);
                m_row += lc + 3;
                print_ui_option(opt_idx, active_selection_index, T("victory_btn", "Retire to the Grand Ledger (Main Menu)"), &m_row);
                menu_command_map[opt_idx++] = 99;
            } else if (current_state == STATE_HQ) {
                if (current_hq_state == HQ_MAIN) {
                    if (gRules.feature_audit) {
                        print_matrix_line(m_row++, ui_menu_x, "\033[1;36m%s  %s: %d\033[0m", T("hq_title", "[ C H A R T E R   H Q ]"),
                                          T("hq_cycle", "Tithe Cycle"), global_debt_cycle);
                    } else {
                        print_matrix_line(m_row++, ui_menu_x, "\033[1;36m%s\033[0m", T("hq_title", "[ C H A R T E R   H Q ]"));
                    }
                    if (active_mandate_timers && mand_name) {
                        for (int i = 0; i < MAX_MANDATES; i++) {
                            if (active_mandate_timers[i] > 0 && mand_name[i][0] != '\0') {
                                print_matrix_line(m_row++, ui_menu_x, "\033[33m[%s: %s (%dr)] %s\033[0m", gRules.mandate_label, mand_name[i],
                                                  active_mandate_timers[i], mand_desc[i]);
                            }
                        }
                    }
                    m_row++;

                    print_matrix_line(m_row++, ui_menu_x, "\033[90m══╡ \033[37m%s \033[90m╞══\033[0m", T("hq_sec_logistics", "LOGISTICS & TRADE"));
                    snprintf(buffer, sizeof(buffer), "%s [%s]", T("hq_trade", "Trade Commodities"), kb_label(KB_HQ_TRADE));
                    print_ui_option(opt_idx, active_selection_index, buffer, &m_row);
                    menu_command_map[opt_idx++] = 1;
                    if (gRules.feature_exchange) {
                        print_ui_option(opt_idx, active_selection_index, T("hq_exchange", "The Merchant Guilds"), &m_row);
                        menu_command_map[opt_idx++] = 11;
                    }
                    if (gRules.feature_diplomacy) {
                        print_ui_option(opt_idx, active_selection_index, T("hq_diplomacy", "The Sovereign Remnants"), &m_row);
                        menu_command_map[opt_idx++] = 13;
                    }
                    print_ui_option(opt_idx, active_selection_index, T("hq_depot", "Access Crypt-Holds"), &m_row);
                    menu_command_map[opt_idx++] = 7;
                    m_row++;

                    print_matrix_line(m_row++, ui_menu_x, "\033[90m══╡ \033[37m%s \033[90m╞══\033[0m", T("hq_sec_crew", "CREW & ASSETS"));
                    print_ui_option(opt_idx, active_selection_index, T("hq_roster", "Inspect the Retinue"), &m_row);
                    menu_command_map[opt_idx++] = 14;

                    int rec_disc = get_facility_bonus(9);
                    int rec_cost = get_mandate_service_mult(get_discounted_cost(gRules.recruit_cost, 9), 2);
                    if (rec_disc > 0) {
                        snprintf(buffer, sizeof(buffer), "%s (%s%d cr [-%d%%]\033[0m)", T("hq_recruit", "Draft Bannerless Voidmen"), ANSI_COLOR_GREEN,
                                 rec_cost, rec_disc > 75 ? 75 : rec_disc);
                    } else {
                        snprintf(buffer, sizeof(buffer), "%s (%d cr)", T("hq_recruit", "Draft Bannerless Voidmen"), rec_cost);
                    }
                    print_ui_option(opt_idx, active_selection_index, buffer, &m_row);
                    menu_command_map[opt_idx++] = 5;

                    int heal_disc = get_facility_bonus(4);
                    int heal_cost = get_mandate_service_mult(get_discounted_cost(gRules.roster_heal_cost, 4), 1);
                    if (heal_disc > 0) {
                        snprintf(buffer, sizeof(buffer), "%s [%s] (%s%d cr [-%d%%]\033[0m)", T("hq_medicae", "Administer Medicae Sacrament"),
                                 kb_label(KB_HQ_HEAL), ANSI_COLOR_GREEN, heal_cost, heal_disc > 75 ? 75 : heal_disc);
                    } else {
                        snprintf(buffer, sizeof(buffer), "%s [%s] (%d cr)", T("hq_medicae", "Administer Medicae Sacrament"), kb_label(KB_HQ_HEAL),
                                 heal_cost);
                    }
                    print_ui_option(opt_idx, active_selection_index, buffer, &m_row);
                    menu_command_map[opt_idx++] = 6;

                    if (gRules.feature_cybernetics) {
                        print_ui_option(opt_idx, active_selection_index, T("hq_cybernetics", "The Flesh-Smith's Altar"), &m_row);
                        menu_command_map[opt_idx++] = 9;
                    }
                    if (gRules.feature_drills) {
                        print_ui_option(opt_idx, active_selection_index, T("hq_drills", "Monastic Guild Drills"), &m_row);
                        menu_command_map[opt_idx++] = 16;
                    }
                    if (get_facility_bonus(8) > 0) {
                        const char* conf_name = T("hq_confessional", "Chancery Confessional");
                        for (int s = 0; s < MAX_HQ_SLOTS; s++) {
                            int fid = hq_slots_active[s];
                            if (fid > 0 && fac_effect_type[fid] == 8 && fac_name[fid][0] != '\0') {
                                conf_name = fac_name[fid];
                                break;
                            }
                        }
                        snprintf(buffer, sizeof(buffer), "%s (Lvl %d)", conf_name, get_facility_bonus(8));
                        print_ui_option(opt_idx, active_selection_index, buffer, &m_row);
                        menu_command_map[opt_idx++] = 10;
                    }
                    if (gRules.feature_reliquaries) {
                        print_ui_option(opt_idx, active_selection_index, T("hq_vault", "Archotech Reliquary"), &m_row);
                        menu_command_map[opt_idx++] = 12;
                    }
                    if (gRules.feature_outposts) {
                        print_ui_option(opt_idx, active_selection_index, T("hq_outposts", "Fortify Ancillary Outposts"), &m_row);
                        menu_command_map[opt_idx++] = 8;
                    }

                    for (int ma = 0; ma < mod_hq_action_count; ma++) {
                        print_ui_option(opt_idx, active_selection_index, mod_hq_actions[ma].label, &m_row);
                        menu_command_map[opt_idx++] = 500 + ma;
                    }
                    m_row++;

                    snprintf(buffer, sizeof(buffer), "%s [%s]", T("hq_embark", "E M B A R K"), kb_label(KB_HQ_EMBARK));
                    print_ui_option(opt_idx, active_selection_index, buffer, &m_row);
                    menu_command_map[opt_idx++] = 15;

                    if (gRules.feature_buyout) {
                        m_row++;
                        int win_eq = (gRules.win_equity_id > 0 && gRules.win_equity_id <= loaded_equity_count) ? gRules.win_equity_id : 1;
                        int ctrl_req = (campaign_win_shares / 2) + 1;
                        int own1 = (loaded_equity_count >= win_eq) ? eq_shares_owned[win_eq] : 0;
                        if (own1 >= campaign_win_shares) {
                            snprintf(buffer, sizeof(buffer), ANSI_COLOR_YELLOW "Force Charter Buyout (READY — Finale)" ANSI_COLOR_RESET);
                        } else if (own1 >= ctrl_req && loaded_equity_count >= win_eq) {
                            int rem = campaign_win_shares - own1;
                            int t_cost = rem * ((eq_price[win_eq] * 120) / 100);
                            const char* col = (c_credits[0] >= t_cost) ? ANSI_COLOR_GREEN : ANSI_COLOR_RED;
                            snprintf(buffer, sizeof(buffer), "Tender Offer Buyout (%s%d cr for %d sh\033[0m)", col, t_cost, rem);
                        } else {
                            snprintf(buffer, sizeof(buffer), "Force Charter Buyout (%d/%d sh for Tender Offer)", own1, ctrl_req);
                        }
                        print_ui_option(opt_idx, active_selection_index, buffer, &m_row);
                        menu_command_map[opt_idx++] = 99;
                    }
                } else if (current_hq_state == HQ_PRE_FLIGHT) {
                    print_matrix_line(m_row++, ui_menu_x, "\033[1;33m--- PRE-FLIGHT MANIFEST ---\033[0m");
                    int empty_slots = 0, wounded_cnt = 0, stressed_cnt = 0;
                    for (int p = 0; p < gRules.combat_slots; p++) {
                        int pid = active_party[p];
                        if (pid != -1 && c_crew_active[pid] == 1) {
                            int mhp = get_max_hp(pid);
                            if (c_crew_health[pid] * 4 < mhp * 3 || c_deaths_door[pid] == 1) wounded_cnt++;
                            if (c_crew_stress[pid] >= 50) stressed_cnt++;
                            print_matrix_line(m_row++, ui_menu_x, "Slot %d: %-24.24s | HP: %d/%d | Dread: %d", p + 1, get_hero_name(pid),
                                              c_crew_health[pid], mhp, c_crew_stress[pid]);
                        } else {
                            empty_slots++;
                        }
                    }
                    int healthy_reserves = 0;
                    for (int i = 1; i < MAX_ENTITIES; i++) {
                        if (c_crew_active[i] == 1 && c_crew_health[i] > 0) {
                            bool in_party = false;
                            for (int p = 0; p < gRules.combat_slots; p++)
                                if (active_party[p] == i) in_party = true;
                            if (!in_party) healthy_reserves++;
                        }
                    }
                    m_row++;
                    for (int i = 1; i < MAX_ITEMS; i++) {
                        if (item_is_critical[i] == 1) {
                            print_matrix_line(m_row++, ui_menu_x, "%s: %d", item_name[i], ship_cargo[i]);
                        }
                    }
                    int pwr_pen = get_power_acc_penalty();
                    int rat_id = gRules.rations_item_id;
                    if (wounded_cnt > 0 || stressed_cnt > 0 || pwr_pen > 0 || (empty_slots > 0 && healthy_reserves > 0) ||
                        (rat_id > 0 && rat_id < MAX_ITEMS && ship_cargo[rat_id] == 0)) {
                        m_row++;
                        if (pwr_pen > 0)
                            print_matrix_line(m_row++, ui_menu_x, "\033[1;31m[!] %s OVERLOAD (%d/%d %s) — Vanguard suffers -%d ACC in combat!\033[0m",
                                              gRules.power_label, get_total_power_draw(), get_effective_max_power(), gRules.power_unit, pwr_pen);
                        if (wounded_cnt > 0)
                            print_matrix_line(m_row++, ui_menu_x, "\033[1;33m[!] %d active hero(es) below 75%% HP — consider Medicae [%s].\033[0m",
                                              wounded_cnt, kb_label(KB_HQ_HEAL));
                        if (stressed_cnt > 0)
                            print_matrix_line(m_row++, ui_menu_x, "\033[1;33m[!] %d active hero(es) at 50+ Dread.\033[0m", stressed_cnt);
                        if (empty_slots > 0 && healthy_reserves > 0)
                            print_matrix_line(m_row++, ui_menu_x, "\033[1;33m[!] %d empty combat slot(s) while %d reserve(s) sit in barracks.\033[0m",
                                              empty_slots, healthy_reserves);
                        if (rat_id > 0 && rat_id < MAX_ITEMS && ship_cargo[rat_id] == 0)
                            print_matrix_line(m_row++, ui_menu_x, "\033[1;33m[!] Launching with 0 %s (Field Camp skills unavailable).\033[0m",
                                              item_name[rat_id]);
                    }
                    m_row++;
                    print_ui_option(opt_idx, active_selection_index, "CONFIRM LAUNCH", &m_row);
                    menu_command_map[opt_idx++] = 1;
                    print_ui_option(opt_idx, active_selection_index, "ABORT", &m_row);
                    menu_command_map[opt_idx++] = 0;
                } else if (current_hq_state == HQ_OUTPOST_MAIN) {
                    if (gRules.power_enabled) {
                        int cur_pwr = get_total_power_draw();
                        int max_pwr = get_effective_max_power();
                        int pen = get_power_acc_penalty();
                        const char* pwr_col = (pen > 0) ? ANSI_COLOR_RED : ((cur_pwr * 10 >= max_pwr * 8) ? ANSI_COLOR_YELLOW : ANSI_COLOR_GREEN);
                        if (pen > 0) {
                            print_matrix_line(m_row++, ui_menu_x, "\033[90m%s:\033[0m %s%d / %d %s\033[0m \033[31m[OVERLOAD: -%d ACC]\033[0m",
                                              gRules.power_label, pwr_col, cur_pwr, max_pwr, gRules.power_unit, pen);
                        } else {
                            print_matrix_line(m_row++, ui_menu_x, "\033[90m%s:\033[0m %s%d / %d %s\033[0m", gRules.power_label, pwr_col, cur_pwr,
                                              max_pwr, gRules.power_unit);
                        }
                        m_row++;
                    }
                    for (int i = 0; i < MAX_HQ_SLOTS; i++) {
                        int f_id = hq_slots_active[i];
                        if (f_id != 0) {
                            const char* sp_name =
                                (fac_sponsor_id[f_id] > 0 && fac_sponsor_id[f_id] < MAX_FACTIONS && strlen(pol_fac_name[fac_sponsor_id[f_id]]) > 0)
                                    ? pol_fac_name[fac_sponsor_id[f_id]]
                                    : "Independent";
                            if (gRules.power_enabled && fac_power_draw[f_id] != 0) {
                                int pd = fac_power_draw[f_id];
                                if (pd < 0) {
                                    snprintf(buffer, sizeof(buffer), "[%s] %s (Lvl %d/%d | \033[32m+%d %s\033[0m)", sp_name, fac_name[f_id],
                                             hq_slots_level[i] + 1, fac_max_levels[f_id], -pd, gRules.power_unit);
                                } else {
                                    snprintf(buffer, sizeof(buffer), "[%s] %s (Lvl %d/%d | %d %s)", sp_name, fac_name[f_id], hq_slots_level[i] + 1,
                                             fac_max_levels[f_id], pd, gRules.power_unit);
                                }
                            } else {
                                snprintf(buffer, sizeof(buffer), "[%s] %s (Lvl %d/%d)", sp_name, fac_name[f_id], hq_slots_level[i] + 1,
                                         fac_max_levels[f_id]);
                            }
                        } else {
                            snprintf(buffer, sizeof(buffer), "[ EMPTY DECK SPACE ]");
                        }
                        print_ui_option(opt_idx, active_selection_index, buffer, &m_row);
                        menu_command_map[opt_idx++] = i + 1;
                    }
                    m_row++;
                    print_ui_option(opt_idx, active_selection_index, "Back", &m_row);
                    menu_command_map[opt_idx++] = 0;
                } else if (current_hq_state == HQ_OUTPOST_BUILD) {
                    int cur_pwr = get_total_power_draw();
                    int max_pwr = get_effective_max_power();
                    int def_res = gRules.build_resource_item_id;
                    if (gRules.power_enabled && def_res > 0 && def_res < MAX_ITEMS) {
                        print_matrix_line(m_row++, ui_menu_x, "\033[90m%s:\033[0m %d/%d %s | \033[90mTotal %s (Ship+Depot):\033[0m %d",
                                          gRules.power_label, cur_pwr, max_pwr, gRules.power_unit, item_name[def_res], get_total_item_stock(def_res));
                        m_row++;
                    } else if (gRules.power_enabled) {
                        print_matrix_line(m_row++, ui_menu_x, "\033[90m%s:\033[0m %d/%d %s", gRules.power_label, cur_pwr, max_pwr, gRules.power_unit);
                        m_row++;
                    } else if (def_res > 0 && def_res < MAX_ITEMS) {
                        print_matrix_line(m_row++, ui_menu_x, "\033[90mTotal %s (Ship+Depot):\033[0m %d", item_name[def_res],
                                          get_total_item_stock(def_res));
                        m_row++;
                    }
                    int f_start = menu_page * 3;
                    int f_valid = 0, f_shown = 0;
                    for (int f = 1; f <= loaded_facility_count; f++) {
                        if (fac_name[f][0] == '\0') continue;
                        if (f_valid >= f_start && f_shown < 3) {
                            int cr_cost = fac_cost_cr[f][0];
                            int fe_cost = fac_cost_iron[f][0];
                            int res_id = get_facility_resource_id(f);
                            int p_draw = fac_power_draw[f];
                            const char* cr_col = (c_credits[0] >= cr_cost) ? ANSI_COLOR_GREEN : ANSI_COLOR_RED;
                            const char* fe_col = has_item_stock(res_id, fe_cost) ? ANSI_COLOR_GREEN : ANSI_COLOR_RED;
                            const char* sp_name =
                                (fac_sponsor_id[f] > 0 && fac_sponsor_id[f] < MAX_FACTIONS && strlen(pol_fac_name[fac_sponsor_id[f]]) > 0)
                                    ? pol_fac_name[fac_sponsor_id[f]]
                                    : "Independent";

                            char res_str[64] = "";
                            if (res_id > 0 && res_id < MAX_ITEMS && fe_cost > 0) {
                                snprintf(res_str, sizeof(res_str), ", %s%d %s\033[0m", fe_col, fe_cost, item_name[res_id]);
                            }
                            char pwr_str[64] = "";
                            if (gRules.power_enabled && p_draw != 0) {
                                if (p_draw < 0) {
                                    snprintf(pwr_str, sizeof(pwr_str), " | \033[32m+%d %s\033[0m", -p_draw, gRules.power_unit);
                                } else {
                                    const char* pw_col = (cur_pwr + p_draw > max_pwr) ? ANSI_COLOR_RED : "\033[36m";
                                    snprintf(pwr_str, sizeof(pwr_str), " | %s%d %s\033[0m", pw_col, p_draw, gRules.power_unit);
                                }
                            }

                            snprintf(buffer, sizeof(buffer), "[%s] %s", sp_name, fac_name[f]);
                            print_ui_option(opt_idx, active_selection_index, buffer, &m_row);
                            menu_command_map[opt_idx++] = f;
                            print_matrix_line(m_row++, ui_menu_x, "       \033[90mCost:\033[0m %s%d cr\033[0m%s%s", cr_col, cr_cost, res_str,
                                              pwr_str);
                            int d_wrap = ui_matrix_right - ui_menu_x - 6;
                            if (d_wrap < 20) d_wrap = 20;
                            char d_lines[MAX_PANEL_LINES][MAX_LINE_LEN] = {{0}};
                            int dlc = wrap_text_to_panel(fac_desc[f], d_wrap, d_lines);
                            for (int dl = 0; dl < dlc; dl++) {
                                print_matrix_line(m_row++, ui_menu_x, "      \033[90m%s\033[0m", d_lines[dl]);
                            }
                            f_shown++;
                        }
                        f_valid++;
                    }
                    m_row++;
                    if (menu_page > 0) {
                        print_ui_option(opt_idx, active_selection_index, "Previous Page", &m_row);
                        menu_command_map[opt_idx++] = 91;
                    }
                    if (f_valid > f_start + f_shown) {
                        print_ui_option(opt_idx, active_selection_index, "Next Page", &m_row);
                        menu_command_map[opt_idx++] = 92;
                    }
                    print_ui_option(opt_idx, active_selection_index, "Cancel", &m_row);
                    menu_command_map[opt_idx++] = 0;
                } else if (current_hq_state == HQ_OUTPOST_UPGRADE) {
                    int f_id = hq_slots_active[selected_hq_slot];
                    int lvl = hq_slots_level[selected_hq_slot];

                    if (lvl + 1 < fac_max_levels[f_id]) {
                        int res_id = get_facility_resource_id(f_id);
                        int fe_cost = fac_cost_iron[f_id][lvl + 1];
                        const char* col =
                            (c_credits[0] >= fac_cost_cr[f_id][lvl + 1] && has_item_stock(res_id, fe_cost)) ? ANSI_COLOR_GREEN : ANSI_COLOR_RED;
                        if (res_id > 0 && res_id < MAX_ITEMS && fe_cost > 0) {
                            snprintf(buffer, sizeof(buffer), "Upgrade Facility %s(%d cr, %d %s)%s", col, fac_cost_cr[f_id][lvl + 1], fe_cost,
                                     item_name[res_id], ANSI_COLOR_RESET);
                        } else {
                            snprintf(buffer, sizeof(buffer), "Upgrade Facility %s(%d cr)%s", col, fac_cost_cr[f_id][lvl + 1], ANSI_COLOR_RESET);
                        }
                        print_ui_option(opt_idx, active_selection_index, buffer, &m_row);
                        menu_command_map[opt_idx++] = 1;
                    } else {
                        print_matrix_line(m_row++, ui_menu_x, "       \033[90m[ Facility at Max Level ]\033[0m");
                    }

                    if (pending_confirm_action == 1) {
                        print_ui_option(opt_idx, active_selection_index, ANSI_COLOR_RED "CONFIRM DEMOLISH? (Irreversible)" ANSI_COLOR_RESET, &m_row);
                        menu_command_map[opt_idx++] = 2;
                    } else {
                        print_ui_option(opt_idx, active_selection_index, "Demolish Facility", &m_row);
                        menu_command_map[opt_idx++] = 20;
                    }
                    print_ui_option(opt_idx, active_selection_index, "Cancel", &m_row);
                    menu_command_map[opt_idx++] = 0;

                } else if (current_hq_state == HQ_ROSTER_MAIN) {
                    const char* view_label = roster_detail_mode ? "DETAILED STATS" : (roster_affinity_mode ? "AFFINITY" : "STATUS");
                    print_matrix_line(m_row++, ui_menu_x, "\033[90m══╡ \033[36mR E T I N U E   [%s] \033[90m╞══\033[0m", view_label);
                    print_matrix_line(
                        m_row++, ui_menu_x, "\033[90m[Enter] Active/Reserve | [%s/%s] Shift Slot | [%s] View | [%s] Dismiss | [%s] Clear\033[0m",
                        kb_label(KB_LEFT), kb_label(KB_RIGHT), kb_label(KB_VIEW_CYCLE), kb_label(KB_DISMISS_BURN), kb_label(KB_ROSTER_CLEAR));
                    m_row++;

                    // Build ordered list: Active Slots 1..4 first, then Reserves
                    int ordered_ids[MAX_ENTITIES];
                    int ordered_count = 0;
                    for (int p = 0; p < gRules.combat_slots; p++) {
                        int pid = active_party[p];
                        if (pid > 0 && c_crew_active[pid] == 1) {
                            bool dup = false;
                            for (int k = 0; k < ordered_count; k++)
                                if (ordered_ids[k] == pid) dup = true;
                            if (!dup) ordered_ids[ordered_count++] = pid;
                        }
                    }
                    for (int i = 1; i < MAX_ENTITIES; i++) {
                        if (c_crew_active[i] == 1) {
                            bool in_list = false;
                            for (int k = 0; k < ordered_count; k++)
                                if (ordered_ids[k] == i) in_list = true;
                            if (!in_list) ordered_ids[ordered_count++] = i;
                        }
                    }

                    int per_page = roster_detail_mode ? 4 : (roster_affinity_mode ? 5 : 10);
                    if (menu_page * per_page >= ordered_count && menu_page > 0) menu_page = 0;
                    int r_start = menu_page * per_page;
                    int r_end = r_start + per_page;
                    if (r_end > ordered_count) r_end = ordered_count;
                    for (int idx = r_start; idx < r_end; idx++) {
                        int i = ordered_ids[idx];
                        char role_char[4] = "R";
                        const char* role_color = "\033[90m";
                        for (int p = 0; p < gRules.combat_slots; p++) {
                            if (active_party[p] == i) {
                                snprintf(role_char, sizeof(role_char), "%d", p + 1);
                                role_color = ANSI_COLOR_CYAN;
                                break;
                            }
                        }

                        char confirm_tag[64] = "";
                        if (pending_confirm_action == 2 && pending_target_entity == i) {
                            snprintf(confirm_tag, sizeof(confirm_tag), ANSI_COLOR_RED " [PRESS %s TO DISMISS]" ANSI_COLOR_RESET,
                                     kb_label(KB_DISMISS_BURN));
                        }

                        if (roster_detail_mode) {
                            snprintf(buffer, sizeof(buffer), "%s[%s]\033[0m %-24.24s | HP:%2d Dmg:%d-%d Spd:%2d Ddg:%2d Acc:%2d%s", role_color,
                                     role_char, get_hero_name(i), get_max_hp(i), c_min_dmg[i] + get_patent_bonus(9),
                                     c_max_dmg[i] + get_patent_bonus(9), c_spd[i], c_dodge[i], c_acc[i], confirm_tag);
                            print_ui_option(opt_idx, active_selection_index, buffer, &m_row);
                            menu_command_map[opt_idx++] = 1000 + i;

                            char pq_buf[128], nq_buf[128];
                            format_pos_quirk(c_crew_quirk_pos[i], pq_buf, sizeof(pq_buf));
                            format_neg_quirk(c_crew_quirk_neg[i], nq_buf, sizeof(nq_buf));
                            print_matrix_line(m_row++, ui_menu_x, "    \033[32m+ %s\033[0m | \033[31m- %s\033[0m", pq_buf, nq_buf);
                            print_matrix_line(m_row++, ui_menu_x, "         \033[36m%s\033[0m", get_calling_summary(c_crew_faction[i]));
                        } else if (roster_affinity_mode) {
                            int best = 0, best_id = -1, worst = 0, worst_id = -1;
                            for (int j = 1; j < MAX_ENTITIES; j++) {
                                if (j != i && c_crew_active[j] == 1) {
                                    if (c_affinity[i][j] > best) {
                                        best = c_affinity[i][j];
                                        best_id = j;
                                    }
                                    if (c_affinity[i][j] < worst) {
                                        worst = c_affinity[i][j];
                                        worst_id = j;
                                    }
                                }
                            }
                            char bond_str[64] = "None", fric_str[64] = "None";
                            if (best_id != -1) snprintf(bond_str, sizeof(bond_str), "%-16.16s %+3d", get_hero_name(best_id), best);
                            if (worst_id != -1) snprintf(fric_str, sizeof(fric_str), "%-16.16s %+3d", get_hero_name(worst_id), worst);

                            snprintf(buffer, sizeof(buffer),
                                     "%s[%s]\033[0m %-22.22s | Best: \033[32m%-20.20s\033[0m | Worst: \033[31m%-20.20s\033[0m%s", role_color,
                                     role_char, get_hero_name(i), bond_str, fric_str, confirm_tag);
                            print_ui_option(opt_idx, active_selection_index, buffer, &m_row);
                            menu_command_map[opt_idx++] = 1000 + i;
                        } else {
                            int mhp = get_max_hp(i);
                            const char* hp_col = (c_crew_health[i] * 10 <= mhp * 3)
                                                     ? ANSI_COLOR_RED
                                                     : ((c_crew_health[i] * 10 <= mhp * 6) ? ANSI_COLOR_YELLOW : ANSI_COLOR_GREEN);
                            const char* st_col =
                                (c_crew_stress[i] >= 70) ? ANSI_COLOR_RED : ((c_crew_stress[i] >= 40) ? ANSI_COLOR_YELLOW : ANSI_COLOR_RESET);
                            snprintf(buffer, sizeof(buffer),
                                     "%s[%s]\033[0m %-24.24s | HP: %s%2d/%2d\033[0m | Dread: %s%3d/100\033[0m | Drills:%d/%d%s", role_color,
                                     role_char, get_hero_name(i), hp_col, c_crew_health[i], mhp, st_col, c_crew_stress[i], c_drill_count[i],
                                     gRules.max_drills_per_hero, confirm_tag);
                            print_ui_option(opt_idx, active_selection_index, buffer, &m_row);
                            menu_command_map[opt_idx++] = 1000 + i;
                        }
                    }

                    m_row++;
                    if (menu_page > 0) {
                        print_ui_option(opt_idx, active_selection_index, "Previous Page", &m_row);
                        menu_command_map[opt_idx++] = 91;
                    }
                    if (r_end < ordered_count) {
                        print_ui_option(opt_idx, active_selection_index, "Next Page", &m_row);
                        menu_command_map[opt_idx++] = 92;
                    }
                    print_ui_option(opt_idx, active_selection_index, "Back to Factorium", &m_row);
                    menu_command_map[opt_idx++] = 0;

                    if (roster_affinity_mode && ordered_count > 1) {
                        int hov = (active_selection_index >= 1 && active_selection_index < opt_idx) ? menu_command_map[active_selection_index] : 0;
                        int focus_id = (hov >= 1001 && hov < 1000 + MAX_ENTITIES) ? (hov - 1000) : ordered_ids[0];
                        m_row++;
                        clear_matrix_tail(m_row);
                        render_affinity_panel(focus_id, ordered_ids, ordered_count, ui_menu_x, m_row);
                    }
                } else if (current_hq_state == HQ_ROSTER_SWAP) {
                    for (int i = 1; i < MAX_ENTITIES; i++) {
                        if (c_crew_active[i] == 1) {
                            char role[16] = "Reserve";
                            int net_affinity = 0;
                            for (int p = 0; p < MAX_COMBAT_SLOTS; p++) {
                                if (active_party[p] == i) {
                                    snprintf(role, sizeof(role), "Slot %d ", p + 1);
                                } else if (active_party[p] != -1) {
                                    net_affinity += c_affinity[i][active_party[p]];
                                }
                            }
                            const char* aff_col = net_affinity > 0 ? ANSI_COLOR_GREEN : (net_affinity < 0 ? ANSI_COLOR_RED : ANSI_COLOR_RESET);
                            snprintf(buffer, sizeof(buffer), "[%s] %-24.24s | HP:%2d/%2d | DR:%3d | Affinity: %s%+d%s", role, get_hero_name(i),
                                     c_crew_health[i], get_max_hp(i), c_crew_stress[i], aff_col, net_affinity, ANSI_COLOR_RESET);
                            print_ui_option(opt_idx, active_selection_index, buffer, &m_row);
                            menu_command_map[opt_idx++] = i;
                        }
                    }
                    m_row++;
                    print_ui_option(opt_idx, active_selection_index, "Cancel", &m_row);
                    menu_command_map[opt_idx++] = 0;
                } else if (current_hq_state == HQ_ROSTER_DISMISS) {
                    if (pending_confirm_action == 2 && pending_target_entity != 0) {
                        int id = pending_target_entity;
                        snprintf(buffer, sizeof(buffer), ANSI_COLOR_RED "TERMINATE CONTRACT: %s?" ANSI_COLOR_RESET, get_hero_name(id));
                        print_matrix_line(m_row++, ui_menu_x, "%s", buffer);

                        print_ui_option(opt_idx, active_selection_index, ANSI_COLOR_RED "CONFIRM TERMINATION (Irreversible)" ANSI_COLOR_RESET,
                                        &m_row);
                        menu_command_map[opt_idx++] = 999;
                        print_ui_option(opt_idx, active_selection_index, "Cancel", &m_row);
                        menu_command_map[opt_idx++] = 0;
                        m_row++;
                    } else {
                        for (int i = 1; i < MAX_ENTITIES; i++) {
                            if (c_crew_active[i] == 1) {
                                const char* role = "Reserve";
                                for (int p = 0; p < MAX_COMBAT_SLOTS; p++)
                                    if (active_party[p] == i) role = "Active ";
                                snprintf(buffer, sizeof(buffer), "[%s] %-24.24s | HP: %d/%d | Dread: %d", role, get_hero_name(i), c_crew_health[i],
                                         get_max_hp(i), c_crew_stress[i]);
                                print_ui_option(opt_idx, active_selection_index, buffer, &m_row);
                                menu_command_map[opt_idx++] = i;
                            }
                        }
                        m_row++;
                        print_ui_option(opt_idx, active_selection_index, "Cancel", &m_row);
                        menu_command_map[opt_idx++] = 0;
                    }
                } else if (current_hq_state == HQ_ROSTER_REORDER) {
                    for (int i = 0; i < gRules.combat_slots - 1; i++) {
                        const char* n1 = active_party[i] != -1 ? get_hero_name(active_party[i]) : "Empty";
                        const char* n2 = active_party[i + 1] != -1 ? get_hero_name(active_party[i + 1]) : "Empty";

                        snprintf(buffer, sizeof(buffer), "Swap: %s <-> %s", n1, n2);
                        print_ui_option(opt_idx, active_selection_index, buffer, &m_row);
                        menu_command_map[opt_idx++] = i + 1;
                    }
                    m_row++;
                    print_ui_option(opt_idx, active_selection_index, "Cancel", &m_row);
                    menu_command_map[opt_idx++] = 0;
                } else if (current_hq_state == HQ_EXCHANGE) {
                    int start_idx = menu_page * 10;
                    int valid_items = 0;
                    int displayed = 0;
                    for (int i = 1; i <= loaded_equity_count; i++) {
                        if (eq_price[i] <= 0) continue;
                        if (valid_items >= start_idx && displayed < 10) {
                            float yield_pct = ((float)eq_div_per_share[i] * 100.0f / eq_price[i]);
                            const char* pat_tag = "";
                            if (eq_patent_type && eq_patent_type[i] > 0 && eq_patent_shares[i] > 0) {
                                pat_tag = (eq_shares_owned[i] >= eq_patent_shares[i]) ? ANSI_COLOR_GREEN " [PAT]" ANSI_COLOR_RESET
                                                                                      : "\033[90m [---]\033[0m";
                            }
                            int sig = get_equity_outlook_signal(i);
                            const char* out_tag = (sig == OUTLOOK_BUY)    ? ANSI_COLOR_GREEN " [BUY]" ANSI_COLOR_RESET
                                                  : (sig == OUTLOOK_SELL) ? ANSI_COLOR_RED " [SELL]" ANSI_COLOR_RESET
                                                  : (sig == OUTLOOK_HOLD) ? ANSI_COLOR_YELLOW " [HOLD]" ANSI_COLOR_RESET
                                                                          : "";
                            int eq_w = ui_matrix_right - ui_menu_x - 46;
                            if (eq_w < 13) eq_w = 13;
                            if (eq_w > 32) eq_w = 32;
                            snprintf(buffer, sizeof(buffer), "%-*.*s|%-3s|%3dcr|%4.1f%%|O:%2d W:%2d%s%s", eq_w, eq_w, eq_name[i], eq_ticker[i],
                                     eq_price[i], yield_pct, eq_shares_owned[i], eq_shares_shorted[i], pat_tag, out_tag);
                            print_ui_option(opt_idx, active_selection_index, buffer, &m_row);
                            menu_command_map[opt_idx++] = i;
                            displayed++;
                        }
                        valid_items++;
                    }
                    m_row++;
                    if (menu_page > 0) {
                        print_ui_option(opt_idx, active_selection_index, "Previous Page", &m_row);
                        menu_command_map[opt_idx++] = 91;
                    }
                    if (valid_items > start_idx + displayed) {
                        print_ui_option(opt_idx, active_selection_index, "Next Page", &m_row);
                        menu_command_map[opt_idx++] = 92;
                    }
                    print_ui_option(opt_idx, active_selection_index, "Leave the Exchange", &m_row);
                    menu_command_map[opt_idx++] = 0;
                    int hov = (active_selection_index >= 1 && active_selection_index < opt_idx) ? menu_command_map[active_selection_index] : 0;
                    m_row++;
                    clear_matrix_tail(m_row);
                    if (hov >= 1 && hov <= loaded_equity_count && eq_history) {
                        if (eq_patent_name && eq_patent_name[hov][0] != '\0') {
                            bool unlocked = (eq_shares_owned[hov] >= eq_patent_shares[hov]);
                            print_matrix_line(m_row++, ui_menu_x, "Patent (%d+ sh): %s%s %s\033[0m", eq_patent_shares[hov],
                                              unlocked ? ANSI_COLOR_GREEN : "\033[90m", eq_patent_name[hov], unlocked ? "[ACTIVE]" : "[LOCKED]");
                        }
                        int hsig = get_equity_outlook_signal(hov);
                        if (hsig == OUTLOOK_BUY) {
                            print_matrix_line(m_row++, ui_menu_x,
                                              "Field Outlook: " ANSI_COLOR_GREEN "[BUY]" ANSI_COLOR_RESET
                                              " — Ground output surging; projected UP next cycle.");
                        } else if (hsig == OUTLOOK_SELL) {
                            print_matrix_line(m_row++, ui_menu_x,
                                              "Field Outlook: " ANSI_COLOR_RED "[SELL]" ANSI_COLOR_RESET
                                              " — Ground supply strained; projected DOWN (Sell/Short).");
                        } else if (hsig == OUTLOOK_HOLD) {
                            print_matrix_line(m_row++, ui_menu_x,
                                              "Field Outlook: " ANSI_COLOR_YELLOW "[HOLD]" ANSI_COLOR_RESET
                                              " — Ground operations steady; projected FLAT next cycle.");
                        }
                        render_candlestick_chart(eq_ticker[hov], eq_history[hov], eq_hist_count[hov], eq_price[hov], 0, ui_menu_x, m_row);
                    }
                } else if (current_hq_state == HQ_EXCHANGE_TRADE) {
                    int eq = selected_equity_id;
                    int price = eq_price[eq];
                    int div_per_share = eq_div_per_share[eq];

                    print_matrix_line(m_row++, ui_menu_x, "\033[90m══╡ \033[36m%s [%s] — BOURSE LEDGER \033[90m╞══\033[0m", eq_name[eq],
                                      eq_ticker[eq]);
                    int win_eq = (gRules.win_equity_id > 0 && gRules.win_equity_id <= loaded_equity_count) ? gRules.win_equity_id : 1;
                    int eq_cap = (eq == win_eq) ? campaign_win_shares : ((eq_patent_shares && eq_patent_shares[eq] > 25) ? eq_patent_shares[eq] : 25);
                    print_matrix_line(
                        m_row++, ui_menu_x,
                        "Price: \033[1;37m%d cr\033[0m | Div: \033[32m+%d cr/sh\033[0m | Owned: \033[36m%d/%d\033[0m | Short: \033[35m%d\033[0m",
                        price, div_per_share, eq_shares_owned[eq], eq_cap, eq_shares_shorted[eq]);
                    if (eq_patent_name && eq_patent_name[eq][0] != '\0') {
                        bool unlocked = (eq_shares_owned[eq] >= eq_patent_shares[eq]);
                        print_matrix_line(m_row++, ui_menu_x, "Patent (%d+ sh): %s%s %s\033[0m", eq_patent_shares[eq],
                                          unlocked ? ANSI_COLOR_GREEN : "\033[90m", eq_patent_name[eq], unlocked ? "[ACTIVE]" : "[LOCKED]");
                    }
                    int tsig = get_equity_outlook_signal(eq);
                    if (tsig == OUTLOOK_BUY) {
                        print_matrix_line(m_row++, ui_menu_x,
                                          "Field Outlook: " ANSI_COLOR_GREEN "[BUY]" ANSI_COLOR_RESET
                                          " — Ground output surging; projected UP next cycle.");
                    } else if (tsig == OUTLOOK_SELL) {
                        print_matrix_line(m_row++, ui_menu_x,
                                          "Field Outlook: " ANSI_COLOR_RED "[SELL]" ANSI_COLOR_RESET
                                          " — Ground supply strained; projected DOWN (Sell/Short).");
                    } else if (tsig == OUTLOOK_HOLD) {
                        print_matrix_line(m_row++, ui_menu_x,
                                          "Field Outlook: " ANSI_COLOR_YELLOW "[HOLD]" ANSI_COLOR_RESET
                                          " — Ground operations steady; projected FLAT next cycle.");
                    }

                    m_row++;

                    snprintf(buffer, sizeof(buffer), "Buy 1 Share  (-%d cr)", price);
                    print_ui_option(opt_idx, active_selection_index, buffer, &m_row);
                    menu_command_map[opt_idx++] = 1;
                    snprintf(buffer, sizeof(buffer), "Buy 5 Shares (-%d cr)", price * 5);
                    print_ui_option(opt_idx, active_selection_index, buffer, &m_row);
                    menu_command_map[opt_idx++] = 2;

                    snprintf(buffer, sizeof(buffer), "Sell 1 Share  (+%d cr)", price);
                    print_ui_option(opt_idx, active_selection_index, buffer, &m_row);
                    menu_command_map[opt_idx++] = 3;
                    snprintf(buffer, sizeof(buffer), "Sell 5 Shares (+%d cr)", price * 5);
                    print_ui_option(opt_idx, active_selection_index, buffer, &m_row);
                    menu_command_map[opt_idx++] = 4;

                    m_row++;
                    snprintf(buffer, sizeof(buffer), ANSI_COLOR_MAGENTA "Wind-Sale 1 Share  (Short: +%d cr now, 2%% fee/cycle)" ANSI_COLOR_RESET,
                             price);
                    print_ui_option(opt_idx, active_selection_index, buffer, &m_row);
                    menu_command_map[opt_idx++] = 5;
                    snprintf(buffer, sizeof(buffer), ANSI_COLOR_MAGENTA "Wind-Sale 5 Shares (Short: +%d cr now, 2%% fee/cycle)" ANSI_COLOR_RESET,
                             price * 5);
                    print_ui_option(opt_idx, active_selection_index, buffer, &m_row);
                    menu_command_map[opt_idx++] = 6;

                    if (eq_shares_shorted[eq] > 0) {
                        snprintf(buffer, sizeof(buffer), ANSI_COLOR_CYAN "Settle 1 Wind-Sale   (Cover: -%d cr)" ANSI_COLOR_RESET, price);
                        print_ui_option(opt_idx, active_selection_index, buffer, &m_row);
                        menu_command_map[opt_idx++] = 7;
                        snprintf(buffer, sizeof(buffer), ANSI_COLOR_CYAN "Settle All %d Wind-Sales (Cover: -%d cr)" ANSI_COLOR_RESET,
                                 eq_shares_shorted[eq], price * eq_shares_shorted[eq]);
                        print_ui_option(opt_idx, active_selection_index, buffer, &m_row);
                        menu_command_map[opt_idx++] = 8;
                    }

                    m_row++;
                    print_ui_option(opt_idx, active_selection_index, "Return to Exchange Floor", &m_row);
                    menu_command_map[opt_idx++] = 0;

                    if (c_cargo_intel[0] > 0) {
                        snprintf(buffer, sizeof(buffer), ANSI_COLOR_RED "Leak Scandal (-1 Intel: Crash [%s] stock)" ANSI_COLOR_RESET, eq_ticker[eq]);
                        print_ui_option(opt_idx, active_selection_index, buffer, &m_row);
                        menu_command_map[opt_idx++] = 9;
                    }
                    if (eq >= 1 && eq <= loaded_equity_count && eq_history) {
                        m_row++;
                        render_candlestick_chart(eq_ticker[eq], eq_history[eq], eq_hist_count[eq], price, 0, ui_menu_x, m_row);
                    }
                } else if (current_hq_state == HQ_VAULT) {
                    int pid = active_party[selected_vault_slot];
                    const char* pname = (pid != -1) ? get_hero_name(pid) : "None";
                    const char* s1 = (pid != -1 && c_eq_slot1[pid] != 0) ? req_name[c_eq_slot1[pid]] : "Empty";
                    const char* s2 = (pid != -1 && c_eq_slot2[pid] != 0) ? req_name[c_eq_slot2[pid]] : "Empty";
                    print_matrix_line(m_row++, ui_menu_x, "\033[1;36m[ VAULT ] Target: [%d] %s\033[0m  (1: %s | 2: %s)", selected_vault_slot + 1,
                                      pname, s1, s2);
                    print_matrix_line(m_row++, ui_menu_x, "\033[90m[%s/%s or %s] Switch Hero | [Enter] Equip | [%s] Unequip All\033[0m",
                                      kb_label(KB_LEFT), kb_label(KB_RIGHT), kb_label(KB_VIEW_CYCLE), kb_label(KB_UNEQUIP_ALL));
                    m_row++;

                    int start_idx = menu_page * 10;
                    int valid_items = 0;
                    int displayed = 0;
                    for (int i = 1; i < MAX_RELIQUARIES; i++) {
                        if (inventory_reliquaries[i] > 0 && strlen(req_name[i]) > 0) {
                            if (valid_items >= start_idx && displayed < 10) {
                                extern void get_lua_stat_delta(int base_val, int mod_val, char* out_buffer, size_t max_len);
                                char acc_delta[64];
                                char spd_delta[64];

                                int preview_id = (pid != -1) ? pid : 0;
                                int base_acc = (preview_id != 0) ? c_acc[preview_id] : 0;
                                int base_spd = (preview_id != 0) ? c_spd[preview_id] : 0;

                                get_lua_stat_delta(base_acc, req_acc_mod[i], acc_delta, sizeof(acc_delta));
                                get_lua_stat_delta(base_spd, req_spd_mod[i], spd_delta, sizeof(spd_delta));

                                const char* align_tag = (req_rarity[i] == 4)   ? ANSI_COLOR_YELLOW " [HOLY]" ANSI_COLOR_RESET
                                                        : (req_rarity[i] == 5) ? ANSI_COLOR_MAGENTA " [UNHOLY]" ANSI_COLOR_RESET
                                                                               : "";
                                snprintf(buffer, sizeof(buffer), "%dx %-16s%s | Dmg: %+d%% | Acc: %s | Spd: %s", inventory_reliquaries[i],
                                         req_name[i], align_tag, req_dmg_mod[i], acc_delta, spd_delta);
                                print_ui_option(opt_idx, active_selection_index, buffer, &m_row);
                                menu_command_map[opt_idx++] = 1000 + i;
                                displayed++;
                            }
                            valid_items++;
                        }
                    }
                    if (menu_page > 0) {
                        print_ui_option(opt_idx, active_selection_index, "Previous Page", &m_row);
                        menu_command_map[opt_idx++] = 91;
                    }
                    if (valid_items > start_idx + displayed) {
                        print_ui_option(opt_idx, active_selection_index, "Next Page", &m_row);
                        menu_command_map[opt_idx++] = 92;
                    }
                    m_row++;
                    print_ui_option(opt_idx, active_selection_index, "Back to Factorium", &m_row);
                    menu_command_map[opt_idx++] = 0;
                } else if (current_hq_state == HQ_CARGO_OVERFLOW || current_hq_state == HQ_DEPOT) {
                    int current_cargo = 0;
                    for (int i = 1; i < MAX_ITEMS; i++) current_cargo += ship_cargo[i];

                    if (current_cargo > ship_max_cargo) {
                        print_matrix_line(m_row++, ui_menu_x, "\033[1;31mC A R G O   H O L D  ( %d / %d ) - OVERBURDENED!\033[0m", current_cargo,
                                          ship_max_cargo);
                    } else {
                        print_matrix_line(m_row++, ui_menu_x, "\033[1;33mC A R G O   H O L D  ( %d / %d )\033[0m", current_cargo, ship_max_cargo);
                    }
                    m_row++;

                    int start_idx = menu_page * 10;
                    int valid_items = 0;
                    int displayed = 0;
                    for (int i = 1; i < MAX_ITEMS; i++) {
                        if (item_name[i][0] != '\0') {
                            if (valid_items >= start_idx && displayed < 10) {
                                snprintf(buffer, sizeof(buffer), "%-18s | Ship: %-4d | Depot: %-4d", item_name[i], ship_cargo[i], hq_cargo[i]);
                                print_ui_option(opt_idx, active_selection_index, buffer, &m_row);
                                menu_command_map[opt_idx++] = i;
                                displayed++;
                            }
                            valid_items++;
                        }
                    }
                    m_row++;
                    if (menu_page > 0) {
                        print_ui_option(opt_idx, active_selection_index, "Previous Page", &m_row);
                        menu_command_map[opt_idx++] = 91;
                    }
                    if (valid_items > start_idx + displayed) {
                        print_ui_option(opt_idx, active_selection_index, "Next Page", &m_row);
                        menu_command_map[opt_idx++] = 92;
                    }

                    m_row++;
                    print_matrix_line(m_row++, ui_menu_x, "\033[90m[ Press '%s' to Memorize Manifest | '%s' to Load Manifest ]\033[0m",
                                      kb_label(KB_MANIFEST_SAVE), kb_label(KB_MANIFEST_LOAD));
                    print_ui_option(opt_idx, active_selection_index, "Complete Transfers & Return", &m_row);
                    menu_command_map[opt_idx++] = 0;
                } else if (current_hq_state == HQ_DEPOT_TRANSFER) {
                    snprintf(buffer, sizeof(buffer), "[ %s ]", item_name[pending_transfer_item]);
                    print_matrix_line(m_row++, ui_menu_x, "\033[1;36m%s\033[0m", buffer);
                    m_row++;
                    snprintf(buffer, sizeof(buffer), "Ship: %4d   <-- Left / Right -->   Depot: %4d", ship_cargo[pending_transfer_item],
                             hq_cargo[pending_transfer_item]);
                    print_matrix_line(m_row++, ui_menu_x, "%s", buffer);
                    m_row++;
                    print_matrix_line(m_row++, ui_menu_x, "\033[90m(%s/%s: 10x | %s/%s: 100x | %s/%s: MAX)\033[0m", kb_label(KB_STEP_LEFT),
                                      kb_label(KB_STEP_RIGHT), kb_label(KB_BIG_LEFT), kb_label(KB_BIG_RIGHT), kb_label(KB_MAX_RIGHT),
                                      kb_label(KB_MAX_LEFT));
                    m_row += 2;
                    print_ui_option(opt_idx, active_selection_index, "Confirm & Return", &m_row);
                    menu_command_map[opt_idx++] = 0;
                } else if (current_hq_state == HQ_DIPLOMACY) {
                    int start_idx = menu_page * 10;
                    int valid_items = 0;
                    int displayed = 0;

                    for (int i = 1; i < MAX_DYNASTIES; i++) {
                        if (strlen(dyn_name[i]) > 0 && dyn_merged_with[i] == 0) {
                            if (valid_items >= start_idx && displayed < 10) {
                                const char* status = (dyn_relation[i] <= -50)
                                                         ? ANSI_COLOR_RED "EMBARGOED" ANSI_COLOR_RESET
                                                         : ((dyn_relation[i] >= 50) ? ANSI_COLOR_GREEN "ALLIED   " ANSI_COLOR_RESET : "NEUTRAL  ");
                                int dip_res = gRules.diplomacy_resource_item_id;
                                const char* cost_col =
                                    (c_credits[0] >= gRules.cost_diplomacy_cr && has_item_stock(dip_res, gRules.cost_diplomacy_iron))
                                        ? ANSI_COLOR_GREEN
                                        : ANSI_COLOR_RED;
                                int dyn_w = ui_matrix_right - ui_menu_x - 48;
                                if (dyn_w < 20) dyn_w = 20;
                                if (dyn_w > 30) dyn_w = 30;
                                if (dip_res > 0 && dip_res < MAX_ITEMS && gRules.cost_diplomacy_iron > 0) {
                                    snprintf(buffer, sizeof(buffer), "%-*.*s | Rel: %4d | %s | %s(Cost: %dcr, %d %s)%s", dyn_w, dyn_w, dyn_name[i],
                                             dyn_relation[i], status, cost_col, gRules.cost_diplomacy_cr, gRules.cost_diplomacy_iron,
                                             item_name[dip_res], ANSI_COLOR_RESET);
                                } else {
                                    snprintf(buffer, sizeof(buffer), "%-*.*s | Rel: %4d | %s | %s(Cost: %dcr)%s", dyn_w, dyn_w, dyn_name[i],
                                             dyn_relation[i], status, cost_col, gRules.cost_diplomacy_cr, ANSI_COLOR_RESET);
                                }
                                print_ui_option(opt_idx, active_selection_index, buffer, &m_row);
                                menu_command_map[opt_idx++] = i;
                                displayed++;
                            }
                            valid_items++;
                        }
                    }
                    m_row++;
                    if (menu_page > 0) {
                        print_ui_option(opt_idx, active_selection_index, "Previous Page", &m_row);
                        menu_command_map[opt_idx++] = 91;
                    }
                    if (valid_items > start_idx + displayed) {
                        print_ui_option(opt_idx, active_selection_index, "Next Page", &m_row);
                        menu_command_map[opt_idx++] = 92;
                    }
                    print_ui_option(opt_idx, active_selection_index, "Back to Factorium", &m_row);
                    menu_command_map[opt_idx++] = 0;
                } else if (current_hq_state == HQ_CYBERNETICS) {
                    int start_idx = menu_page * 3;
                    int valid_items = 0;
                    int displayed = 0;
                    for (int i = 1; i < MAX_ENTITIES; i++) {
                        bool can_treat_mut = (c_mutilation[i] > 0 && c_is_canonized[i] == 0);
                        if (c_crew_active[i] == 1 && (can_treat_mut || c_is_sinner[i] == 1)) {
                            if (valid_items >= start_idx && displayed < 3) {
                                if (can_treat_mut) {
                                    int m_id = c_mutilation[i];
                                    int graft_res = gRules.graft_resource_item_id;
                                    if (graft_res > 0 && graft_res < MAX_ITEMS && gRules.cost_graft_iron > 0) {
                                        snprintf(buffer, sizeof(buffer), "[GRAFT]    %-22.22s | Replace %s (%dcr, %d %s)", get_hero_name(i),
                                                 mut_name[m_id], gRules.cost_graft_cr, gRules.cost_graft_iron, item_name[graft_res]);
                                    } else {
                                        snprintf(buffer, sizeof(buffer), "[GRAFT]    %-22.22s | Replace %s (%dcr)", get_hero_name(i), mut_name[m_id],
                                                 gRules.cost_graft_cr);
                                    }
                                    print_ui_option(opt_idx, active_selection_index, buffer, &m_row);
                                    menu_command_map[opt_idx++] = i;

                                    int archo_g = 0;
                                    for (int g = 1; g <= loaded_graft_count; g++) {
                                        if (graft_target_mut[g] == m_id && graft_type[g] == 2) {
                                            archo_g = g;
                                            break;
                                        }
                                    }
                                    if (archo_g > 0) {
                                        snprintf(buffer, sizeof(buffer),
                                                 ANSI_COLOR_CYAN "[ARCHO]    %-22.22s | %s (0 Dread) (%dcr, 1 Intel)" ANSI_COLOR_RESET,
                                                 get_hero_name(i), graft_name[archo_g], gRules.cost_graft_cr * 2);
                                        print_ui_option(opt_idx, active_selection_index, buffer, &m_row);
                                        menu_command_map[opt_idx++] = 4000 + i;
                                    }

                                    snprintf(buffer, sizeof(buffer), "[CANONIZE] %-22.22s | %s (+%d%% DMG, +%d%% CRIT) (%dcr)", get_hero_name(i),
                                             mut_canon_name[m_id], mut_canon_dmg_mod[m_id], mut_canon_crit_mod[m_id], gRules.cost_canonize);
                                    print_ui_option(opt_idx, active_selection_index, buffer, &m_row);
                                    menu_command_map[opt_idx++] = 2000 + i;
                                }
                                if (c_is_sinner[i] == 1) {
                                    snprintf(buffer, sizeof(buffer), "[ABSOLVE]  %-22.22s | Electro-Exorcism & Trepanation (%dcr)", get_hero_name(i),
                                             gRules.cost_absolve);
                                    print_ui_option(opt_idx, active_selection_index, buffer, &m_row);
                                    menu_command_map[opt_idx++] = 6000 + i;
                                }
                                displayed++;
                            }
                            valid_items++;
                        }
                    }
                    m_row++;
                    if (menu_page > 0) {
                        print_ui_option(opt_idx, active_selection_index, "Previous Page", &m_row);
                        menu_command_map[opt_idx++] = 91;
                    }
                    if (valid_items > start_idx + displayed) {
                        print_ui_option(opt_idx, active_selection_index, "Next Page", &m_row);
                        menu_command_map[opt_idx++] = 92;
                    }
                    print_ui_option(opt_idx, active_selection_index, "Back to Factorium", &m_row);
                    menu_command_map[opt_idx++] = 0;
                } else if (current_hq_state == HQ_CONFESSIONAL) {
                    int conf_tier = get_facility_bonus(8);
                    print_matrix_line(m_row++, ui_menu_x, "\033[90m══╡ \033[36mC O N D I T I O N I N G   C H A M B E R  (Tier %d) \033[90m╞══\033[0m",
                                      conf_tier);
                    m_row++;

                    int start_idx = menu_page * 5;
                    int valid_items = 0;
                    int displayed = 0;
                    for (int i = 1; i < MAX_ENTITIES; i++) {
                        if (c_crew_active[i] == 1 && (c_crew_quirk_neg[i] > 0 || conf_tier >= 2)) {
                            if (valid_items >= start_idx && displayed < 5) {
                                if (c_crew_quirk_neg[i] > 0) {
                                    char nq_buf[128];
                                    format_neg_quirk(c_crew_quirk_neg[i], nq_buf, sizeof(nq_buf));
                                    snprintf(buffer, sizeof(buffer), "[PURGE] %-22.22s | Excise \033[31m%s\033[0m (%d cr)", get_hero_name(i), nq_buf,
                                             gRules.quirk_purge_cost);
                                    print_ui_option(opt_idx, active_selection_index, buffer, &m_row);
                                    menu_command_map[opt_idx++] = i;
                                }
                                if (conf_tier >= 2) {
                                    char pq_buf[128];
                                    format_pos_quirk(c_crew_quirk_pos[i], pq_buf, sizeof(pq_buf));
                                    snprintf(buffer, sizeof(buffer), "[INDOCTRINATE] %-22.22s | Reroll \033[32m%s\033[0m (%d cr)", get_hero_name(i),
                                             pq_buf, gRules.quirk_roll_cost);
                                    print_ui_option(opt_idx, active_selection_index, buffer, &m_row);
                                    menu_command_map[opt_idx++] = 2000 + i;
                                }
                                displayed++;
                            }
                            valid_items++;
                        }
                    }
                    if (valid_items == 0) {
                        print_matrix_line(m_row++, ui_menu_x, "\033[90mNo indentures require conditioning.\033[0m");
                    }
                    m_row++;
                    if (menu_page > 0) {
                        print_ui_option(opt_idx, active_selection_index, "Previous Page", &m_row);
                        menu_command_map[opt_idx++] = 91;
                    }
                    if (valid_items > start_idx + displayed) {
                        print_ui_option(opt_idx, active_selection_index, "Next Page", &m_row);
                        menu_command_map[opt_idx++] = 92;
                    }
                    print_ui_option(opt_idx, active_selection_index, "Back to Factorium", &m_row);
                    menu_command_map[opt_idx++] = 0;
                } else if (current_hq_state == HQ_TRADE) {
                    int start_idx = menu_page * 10;
                    int valid_items = 0;
                    int displayed = 0;
                    for (int i = 1; i < MAX_ITEMS; i++) {
                        if (item_name[i][0] != '\0') {
                            if (valid_items >= start_idx && displayed < 10) {
                                int live_p = (item_market_price && item_market_price[i] > 0) ? item_market_price[i] : item_base_price[i];
                                int buy_p = (live_p * gRules.trade_buy_pct) / 100;
                                int sell_p = (live_p * gRules.trade_sell_pct) / 100;
                                int total_inv = ship_cargo[i] + hq_cargo[i];
                                snprintf(buffer, sizeof(buffer), "%-14s | Buy:%3dcr  Sell:%3dcr | Owned:%3d", item_name[i], buy_p, sell_p, total_inv);
                                print_ui_option(opt_idx, active_selection_index, buffer, &m_row);
                                menu_command_map[opt_idx++] = i;
                                displayed++;
                            }
                            valid_items++;
                        }
                    }
                    m_row++;
                    if (menu_page > 0) {
                        print_ui_option(opt_idx, active_selection_index, "Previous Page", &m_row);
                        menu_command_map[opt_idx++] = 91;
                    }
                    if (valid_items > start_idx + displayed) {
                        print_ui_option(opt_idx, active_selection_index, "Next Page", &m_row);
                        menu_command_map[opt_idx++] = 92;
                    }
                    print_ui_option(opt_idx, active_selection_index, "Back to Factorium", &m_row);
                    menu_command_map[opt_idx++] = 0;
                    int hov = (active_selection_index >= 1 && active_selection_index < opt_idx) ? menu_command_map[active_selection_index] : 0;
                    m_row++;
                    clear_matrix_tail(m_row);
                    if (hov >= 1 && hov < MAX_ITEMS && item_history && item_hist_count[hov] > 0) {
                        int live_p = (item_market_price && item_market_price[hov] > 0) ? item_market_price[hov] : item_base_price[hov];
                        int hov_buy = (live_p * gRules.trade_buy_pct) / 100;
                        int hov_sell = (live_p * gRules.trade_sell_pct) / 100;

                        render_candlestick_chart(item_name[hov], item_history[hov], item_hist_count[hov], hov_buy, hov_sell, ui_menu_x, m_row);
                    }
                } else if (current_hq_state == HQ_TRADE_TRANSFER) {
                    int item = pending_transfer_item;
                    int live_p = (item_market_price && item_market_price[item] > 0) ? item_market_price[item] : item_base_price[item];
                    int buy_p = (live_p * gRules.trade_buy_pct) / 100;
                    int sell_p = (live_p * gRules.trade_sell_pct) / 100;
                    int total_inv = ship_cargo[item] + hq_cargo[item];

                    snprintf(buffer, sizeof(buffer), "[ %s Market ]", item_name[item]);
                    print_matrix_line(m_row++, ui_menu_x, "\033[1;36m%s\033[0m", buffer);
                    m_row++;
                    snprintf(buffer, sizeof(buffer), "Cr:%-5d <-- S:%3d / B:%3d --> Inv:%3d", c_credits[0], sell_p, buy_p, total_inv);
                    print_matrix_line(m_row++, ui_menu_x, "%s", buffer);
                    m_row++;

                    print_matrix_line(m_row++, ui_menu_x, "\033[90m(%s/%s: 10x | %s/%s: 100x)\033[0m", kb_label(KB_STEP_LEFT),
                                      kb_label(KB_STEP_RIGHT), kb_label(KB_BIG_LEFT), kb_label(KB_BIG_RIGHT));
                    m_row += 2;
                    print_ui_option(opt_idx, active_selection_index, "Confirm & Return", &m_row);
                    menu_command_map[opt_idx++] = 0;
                    if (item >= 1 && item < MAX_ITEMS && item_history && item_hist_count[item] > 0) {
                        m_row++;
                        render_candlestick_chart(item_name[item], item_history[item], item_hist_count[item], buy_p, sell_p, ui_menu_x, m_row);
                    }
                } else if (current_hq_state == HQ_DRILLS) {
                    print_matrix_line(m_row++, ui_menu_x, "\033[90m══╡ \033[36mM O N A S T I C   G U I L D   D R I L L S \033[90m╞══\033[0m");
                    print_matrix_line(m_row++, ui_menu_x, "Intel Available: \033[36m%d\033[0m | Max %d Drills per Indenture", c_cargo_intel[0],
                                      gRules.max_drills_per_hero);
                    print_matrix_line(m_row++, ui_menu_x, "\033[90m[%s/%s or %s] Switch Indenture | [Enter] Master Drill | [Esc] Back\033[0m",
                                      kb_label(KB_LEFT), kb_label(KB_RIGHT), kb_label(KB_VIEW_CYCLE));
                    m_row++;

                    if (selected_drill_hero == 0) {
                        for (int i = 1; i < MAX_ENTITIES; i++) {
                            if (c_crew_active[i] == 1 && (c_crew_health[i] > 0 || c_deaths_door[i] == 1)) {
                                snprintf(buffer, sizeof(buffer), "%-24.24s | Drills: %d/%d | HP:%d Dmg:%d-%d Acc:%d Spd:%d", get_hero_name(i),
                                         c_drill_count[i], gRules.max_drills_per_hero, get_max_hp(i), c_min_dmg[i] + get_patent_bonus(9),
                                         c_max_dmg[i] + get_patent_bonus(9), c_acc[i], c_spd[i]);
                                print_ui_option(opt_idx, active_selection_index, buffer, &m_row);
                                menu_command_map[opt_idx++] = i;
                            }
                        }
                        m_row++;
                        print_ui_option(opt_idx, active_selection_index, "Back to Factorium", &m_row);
                        menu_command_map[opt_idx++] = 0;
                    } else {
                        int id = selected_drill_hero;
                        print_matrix_line(m_row++, ui_menu_x, "Training: \033[1;36m%s\033[0m (%d/%d Drills)", get_hero_name(id), c_drill_count[id],
                                          gRules.max_drills_per_hero);
                        m_row++;

                        int d_start = menu_page * 5;
                        int d_valid = 0, d_shown = 0;
                        for (int d = 1; d < MAX_DRILLS; d++) {
                            if (strlen(drill_name[d]) == 0) continue;
                            if (d_valid >= d_start && d_shown < 5) {
                                bool has_it = (d < 53) && ((c_drill_mask[id] & (1ULL << d)) != 0);
                                int req = (drill_req_id) ? drill_req_id[d] : 0;
                                bool locked = (req > 0 && req < MAX_DRILLS && req < 53 && !(c_drill_mask[id] & (1ULL << req)));
                                if (has_it) {
                                    snprintf(buffer, sizeof(buffer), "\033[32m[MASTERED]\033[0m %-44s", drill_name[d]);
                                } else if (locked) {
                                    snprintf(buffer, sizeof(buffer), "\033[90m[LOCKED: %s]\033[0m %s", drill_name[req], drill_name[d]);
                                } else {
                                    const char* col = (c_credits[0] >= drill_cost_cr[d] && c_cargo_intel[0] >= drill_cost_intel[d]) ? ANSI_COLOR_GREEN
                                                                                                                                    : ANSI_COLOR_RED;
                                    snprintf(buffer, sizeof(buffer), "%-44s (%s%d cr, %d Intel\033[0m)", drill_name[d], col, drill_cost_cr[d],
                                             drill_cost_intel[d]);
                                }
                                print_ui_option(opt_idx, active_selection_index, buffer, &m_row);
                                menu_command_map[opt_idx++] = d;
                                if (drill_desc[d][0] != '\0') {
                                    print_matrix_line(m_row++, ui_menu_x, "      \033[90m%s\033[0m", drill_desc[d]);
                                }
                                d_shown++;
                            }
                            d_valid++;
                        }
                        m_row++;
                        if (menu_page > 0) {
                            print_ui_option(opt_idx, active_selection_index, "Previous Page", &m_row);
                            menu_command_map[opt_idx++] = 91;
                        }
                        if (d_valid > d_start + d_shown) {
                            print_ui_option(opt_idx, active_selection_index, "Next Page", &m_row);
                            menu_command_map[opt_idx++] = 92;
                        }
                        print_ui_option(opt_idx, active_selection_index, "Back to Factorium", &m_row);
                        menu_command_map[opt_idx++] = 0;
                    }
                } else if (current_hq_state == HQ_MOD_MODAL) {
                    print_matrix_line(m_row++, ui_menu_x, "%s══╡ \033[37m%s %s╞══\033[0m", gTheme.muted_color, gModModal.title, gTheme.muted_color);
                    m_row++;
                    if (gModModal.body[0] != '\0') {
                        int mwrap = ui_matrix_right - ui_menu_x;
                        if (mwrap > 64) mwrap = 64;
                        if (mwrap < 20) mwrap = 20;
                        char body_lines[MAX_PANEL_LINES][MAX_LINE_LEN] = {{0}};
                        int lc = wrap_text_to_panel(gModModal.body, mwrap, body_lines);
                        for (int i = 0; i < lc; i++) {
                            print_matrix_line(m_row++, ui_menu_x, "%s", body_lines[i]);
                        }
                        m_row++;
                    }
                    for (int i = 0; i < gModModal.option_count; i++) {
                        print_ui_option(opt_idx, active_selection_index, gModModal.options[i], &m_row);
                        menu_command_map[opt_idx++] = i + 1;
                    }
                    m_row++;
                    print_ui_option(opt_idx, active_selection_index, "Close", &m_row);
                    menu_command_map[opt_idx++] = 0;
                }
            } else if (current_state == STATE_EMBARK) {
                if (selected_embark_loc == 0) {
                    print_matrix_line(m_row++, ui_menu_x, "\033[90m══╡ \033[37m%s \033[90m╞══\033[0m", T("embark_title", "T H E   O U T L A N D S"));
                    print_matrix_line(m_row++, ui_menu_x, "\033[90m%s\033[0m",
                                      T("embark_sub", "Select a Sector. Companies levy tariffs at 50%+ Influence."));
                    m_row++;

                    int start_idx = menu_page * 10;
                    int valid_locs = 0;
                    int displayed = 0;
                    for (int l = 1; l < MAX_LOCATIONS; l++) {
                        if (strlen(loc_name[l]) == 0) continue;
                        if (runs_completed == 0 && l != 1) continue;

                        if (valid_locs >= start_idx && displayed < 10) {
                            int ctrl_eq = 0;
                            int tax = get_location_tax_rate(l, &ctrl_eq);
                            int inf = loc_influence ? loc_influence[l] : 0;

                            char inf_buf[48];
                            if (loc_owner_faction_id[l] == 0) {
                                snprintf(inf_buf, sizeof(inf_buf), "\033[32mPerimeter (0%%)\033[0m");
                            } else {
                                const char* tick = (ctrl_eq > 0) ? eq_ticker[ctrl_eq] : "CORP";
                                const char* ic = (inf >= gRules.tax_inf_low) ? ANSI_COLOR_RED : ANSI_COLOR_YELLOW;
                                snprintf(inf_buf, sizeof(inf_buf), "[%s] %s%3d%%\033[0m", tick, ic, inf);
                            }

                            char tax_buf[48];
                            if (tax == 0 && ctrl_eq > 0 && inf >= gRules.tax_inf_low && eq_shares_owned[ctrl_eq] >= gRules.tax_immunity_shares) {
                                snprintf(tax_buf, sizeof(tax_buf), ANSI_COLOR_CYAN "IMMUNE" ANSI_COLOR_RESET);
                            } else if (tax == 0) {
                                snprintf(tax_buf, sizeof(tax_buf), ANSI_COLOR_GREEN "TAX FREE" ANSI_COLOR_RESET);
                            } else {
                                snprintf(tax_buf, sizeof(tax_buf), ANSI_COLOR_RED "Tax:%2d%%" ANSI_COLOR_RESET, tax);
                            }

                            int loc_w = ui_matrix_right - ui_menu_x - 42;
                            if (loc_w < 24) loc_w = 24;
                            if (loc_w > 34) loc_w = 34;
                            snprintf(buffer, sizeof(buffer), "\033[36m%-*.*s\033[0m | Thr:%3d%% | %-18s | %s", loc_w, loc_w, loc_name[l],
                                     loc_threat[l], inf_buf, tax_buf);
                            print_ui_option(opt_idx, active_selection_index, buffer, &m_row);
                            menu_command_map[opt_idx++] = l;
                            displayed++;
                        }
                        valid_locs++;
                    }
                    m_row++;
                    if (menu_page > 0) {
                        print_ui_option(opt_idx, active_selection_index, "Previous Page", &m_row);
                        menu_command_map[opt_idx++] = 91;
                    }
                    if (valid_locs > start_idx + displayed) {
                        print_ui_option(opt_idx, active_selection_index, "Next Page", &m_row);
                        menu_command_map[opt_idx++] = 92;
                    }
                    print_ui_option(opt_idx, active_selection_index, T("embark_back_hq", "Return to Factorium"), &m_row);
                    menu_command_map[opt_idx++] = 0;
                } else {
                    int lid = selected_embark_loc;
                    int ctrl_eq = 0;
                    int tax = get_location_tax_rate(lid, &ctrl_eq);
                    int inf = loc_influence ? loc_influence[lid] : 0;

                    print_matrix_line(m_row++, ui_menu_x, "\033[90m══╡ \033[36m%s \033[90m╞══\033[0m", loc_name[lid]);
                    if (loc_desc[lid][0] != '\0') {
                        int desc_w = ui_matrix_right - ui_menu_x;
                        if (desc_w < 20) desc_w = 20;
                        char dlines[MAX_PANEL_LINES][MAX_LINE_LEN] = {{0}};
                        int dlc = wrap_text_to_panel(loc_desc[lid], desc_w, dlines);
                        for (int dl = 0; dl < dlc; dl++) {
                            print_matrix_line(m_row++, ui_menu_x, "\033[90m%s\033[0m", dlines[dl]);
                        }
                    }
                    int recon_eq = get_sector_controlling_equity(lid);
                    if (loc_owner_faction_id[lid] > 0) {
                        const char* tick = (recon_eq > 0) ? eq_ticker[recon_eq] : ((ctrl_eq > 0) ? eq_ticker[ctrl_eq] : "CORP");
                        if (recon_eq > 0) {
                            print_matrix_line(m_row++, ui_menu_x, "Threat: %d%% | Influence: [%s] %d%% | Tariff: %d%% | 100 Tel -> [%s] Outlook",
                                              loc_threat[lid], tick, inf, tax, eq_ticker[recon_eq]);
                        } else {
                            print_matrix_line(m_row++, ui_menu_x, "Threat: %d%% | Influence: [%s] %d%% | Tariff: %d%% | Recon: None", loc_threat[lid],
                                              tick, inf, tax);
                        }
                    } else {
                        print_matrix_line(m_row++, ui_menu_x, "Threat: %d%% | Home Perimeter | Tariff: 0%% | Recon: None", loc_threat[lid]);
                    }
                    m_row++;

                    for (int i = 0; i < active_quest_count; i++) {
                        if (quest_board[i].active == 1) {
                            int t = quest_board[i].difficulty_modifier;
                            int mt = quest_board[i].mission_type;
                            const char* t_tag = (t == 1)   ? ANSI_COLOR_GREEN "[I]  " ANSI_COLOR_RESET
                                                : (t == 2) ? ANSI_COLOR_YELLOW "[II] " ANSI_COLOR_RESET
                                                           : ANSI_COLOR_RED "[III]" ANSI_COLOR_RESET;
                            const char* eff =
                                (mt == 2)   ? ANSI_COLOR_RED "[BOSS: 1.6x Pay, -40% Thr, Archotech Relic, +2 Intel, -15% Audit]" ANSI_COLOR_RESET
                                : (mt == 4) ? ANSI_COLOR_CYAN "(-20% Inf, Crash Stock)" ANSI_COLOR_RESET
                                : (mt == 3)
                                    ? ANSI_COLOR_YELLOW "(+15% Inf, High Salvage)" ANSI_COLOR_RESET
                                    : (loc_owner_faction_id[lid] > 0 ? "\033[90m(+10% Inf, Standard)\033[0m" : "\033[90m(Perimeter Defense)\033[0m");

                            snprintf(buffer, sizeof(buffer), "%s %-14s | %d cr | %d Nodes | %s", t_tag, ui_mission_types[mt - 1],
                                     quest_board[i].reward_credits, quest_board[i].distance + 2, eff);
                            print_ui_option(opt_idx, active_selection_index, buffer, &m_row);
                            menu_command_map[opt_idx++] = i + 1;
                        }
                    }
                    m_row++;
                    print_ui_option(opt_idx, active_selection_index, T("embark_back_map", "Back to Outlands"), &m_row);
                    menu_command_map[opt_idx++] = 0;
                }
            } else if (current_state == STATE_RETURN_TRANSIT) {
                if (debrief_review_mode) {
                    print_matrix_line(m_row++, ui_menu_x, "\033[90m══╡ \033[37m%s \033[90m╞══\033[0m",
                                      T("debrief_title", "E X P E D I T I O N   D E B R I E F I N G"));
                    m_row++;

                    int first_non_empty = MAX_LOG_LINES;
                    for (int i = 0; i < MAX_LOG_LINES; i++) {
                        if (sys_log[i][0] != '\0') {
                            if (first_non_empty == MAX_LOG_LINES) first_non_empty = i;
                        }
                    }

                    int page_size = 12;
                    int start_idx = first_non_empty + (menu_page * page_size);
                    int shown = 0;
                    for (int i = start_idx; i < MAX_LOG_LINES && shown < page_size; i++) {
                        if (sys_log[i][0] != '\0') {
                            print_matrix_line(m_row++, ui_menu_x, "%s", sys_log[i]);
                            shown++;
                        }
                    }

                    m_row++;
                    if (menu_page > 0) {
                        print_ui_option(opt_idx, active_selection_index, "Scroll Up (Earlier)", &m_row);
                        menu_command_map[opt_idx++] = 91;
                    }
                    if (start_idx + shown < MAX_LOG_LINES && sys_log[start_idx + shown][0] != '\0') {
                        print_ui_option(opt_idx, active_selection_index, "Scroll Down (More)", &m_row);
                        menu_command_map[opt_idx++] = 92;
                    }
                    print_ui_option(opt_idx, active_selection_index, T("debrief_ack", "Acknowledge & Enter Factorium"), &m_row);
                    menu_command_map[opt_idx++] = 1;
                } else {
                    print_matrix_line(m_row++, ui_menu_x, "\033[90m══╡ \033[37m%s \033[90m╞══\033[0m",
                                      T("return_title", "R E T U R N   T R A N S I T"));
                    m_row++;
                    print_matrix_line(m_row++, ui_menu_x, "%s", T("return_sub", "The lander docks at Factorium. Salvage is being tabulated."));
                    m_row++;

                    int current_cargo = 0;
                    for (int i = 1; i < MAX_ITEMS; i++) current_cargo += ship_cargo[i];

                    if (current_cargo > ship_max_cargo) {
                        print_matrix_line(m_row++, ui_menu_x, "\033[1;31m>> WARNING: Cargo hold limit exceeded (%d/%d)!\033[0m", current_cargo,
                                          ship_max_cargo);
                        print_matrix_line(m_row++, ui_menu_x, ">> You MUST jettison excess payload to proceed.");
                        m_row++;

                        int start_idx = menu_page * 10;
                        int valid_items = 0;
                        int displayed = 0;
                        for (int i = 1; i < MAX_ITEMS; i++) {
                            if (item_name[i][0] != '\0' && ship_cargo[i] > 0) {
                                if (valid_items >= start_idx && displayed < 10) {
                                    snprintf(buffer, sizeof(buffer), "Jettison %s (%d)", item_name[i], ship_cargo[i]);
                                    print_ui_option(opt_idx, active_selection_index, buffer, &m_row);
                                    menu_command_map[opt_idx++] = i;
                                    displayed++;
                                }
                                valid_items++;
                            }
                        }
                        m_row++;
                        if (menu_page > 0) {
                            print_ui_option(opt_idx, active_selection_index, "Previous Page", &m_row);
                            menu_command_map[opt_idx++] = 91;
                        }
                        if (valid_items > start_idx + displayed) {
                            print_ui_option(opt_idx, active_selection_index, "Next Page", &m_row);
                            menu_command_map[opt_idx++] = 92;
                        }
                    } else {
                        print_matrix_line(m_row++, ui_menu_x, "\033[1;32m>> Docking clearance granted. Ready for debriefing.\033[0m");
                        m_row++;
                        const char* ret_label = (global_debt_cycle <= 1) ? T("return_audit", "Submit to Panopticon Audit & Enter")
                                                                         : T("return_enter", "Debrief & Enter Factorium");
                        print_ui_option(opt_idx, active_selection_index, ret_label, &m_row);
                        menu_command_map[opt_idx++] = 1;
                    }
                }
            } else if (current_state == STATE_EXPEDITION || current_state == STATE_TRANSIT) {
                if (exped_state == EXPED_HAZARD_WAIT) {
                    print_ui_option(opt_idx, active_selection_index, "Endure Hazard", &m_row);
                    menu_command_map[opt_idx++] = 1;
                    print_ui_option(opt_idx, active_selection_index, "Force a Detour (-15 Momentum)", &m_row);
                    menu_command_map[opt_idx++] = 2;
                    int bypass_id = event_bypass_id[active_hazard_roll];
                    if (bypass_id > 0 && bypass_id <= loaded_class_count) {
                        snprintf(buffer, sizeof(buffer), "Bypass Hazard (Requires %s in Party)", blueprint_names[bypass_id]);
                        print_ui_option(opt_idx, active_selection_index, buffer, &m_row);
                        menu_command_map[opt_idx++] = 3;
                    }
                    int wc_id = (event_fail_dmg[active_hazard_roll] > 0) ? gRules.hazard_dmg_item_id : gRules.hazard_stress_item_id;
                    if (wc_id > 0 && wc_id < MAX_ITEMS && item_name[wc_id][0] != '\0') {
                        const char* wc_col = (ship_cargo[wc_id] > 0) ? ANSI_COLOR_GREEN : "\033[90m";
                        snprintf(buffer, sizeof(buffer), "Use %s (%sOwned: %d\033[0m)", item_name[wc_id], wc_col, ship_cargo[wc_id]);
                        print_ui_option(opt_idx, active_selection_index, buffer, &m_row);
                        menu_command_map[opt_idx++] = 4;
                    }
                } else if (exped_state == EXPED_CURIO_WAIT) {
                    char panel_lines[MAX_PANEL_LINES][MAX_LINE_LEN] = {{0}};
                    int line_count = 0;
                    int cwrap = ui_matrix_right - ui_menu_x - 4;
                    if (cwrap > 60) cwrap = 60;
                    if (cwrap < 20) cwrap = 20;
                    snprintf(panel_lines[line_count++], MAX_LINE_LEN, ANSI_COLOR_YELLOW ">>> %s <<<" ANSI_COLOR_RESET,
                             curio_name[active_hazard_roll]);
                    line_count +=
                        wrap_text_to_panel_max(curio_prompt[active_hazard_roll], cwrap, &panel_lines[line_count], MAX_PANEL_LINES - line_count);
                    draw_gothic_panel(ui_menu_x, m_row, panel_lines, line_count, true);
                    m_row += line_count + 3;
                    int cur_aid = active_party[curio_actor_slot];
                    if (cur_aid != -1 && (c_crew_health[cur_aid] > 0 || c_deaths_door[cur_aid] == 1)) {
                        snprintf(buffer, sizeof(buffer), "Acting Hero: \033[1;36m[%d] %s\033[0m (HP:%d/%d DR:%d) [Select to Switch]",
                                 curio_actor_slot + 1, get_hero_name(cur_aid), c_crew_health[cur_aid], get_max_hp(cur_aid), c_crew_stress[cur_aid]);
                        print_ui_option(opt_idx, active_selection_index, buffer, &m_row);
                        menu_command_map[opt_idx++] = 5;
                    }
                    print_ui_option(opt_idx, active_selection_index, "Touch Bare-Handed", &m_row);
                    menu_command_map[opt_idx++] = 1;
                    print_ui_option(opt_idx, active_selection_index, "Ignore", &m_row);
                    menu_command_map[opt_idx++] = 3;
                    print_ui_option(opt_idx, active_selection_index, "Spend 1 Intel", &m_row);
                    menu_command_map[opt_idx++] = 4;
                    m_row++;

                    int start_idx = menu_page * 10;
                    int valid_items = 0;
                    int displayed = 0;
                    for (int i = 1; i < MAX_ITEMS; i++) {
                        if (item_name[i][0] != '\0' && ship_cargo[i] > 0) {
                            if (valid_items >= start_idx && displayed < 10) {
                                snprintf(buffer, sizeof(buffer), "Use %s", item_name[i]);
                                print_ui_option(opt_idx, active_selection_index, buffer, &m_row);
                                menu_command_map[opt_idx++] = 10 + i;
                                displayed++;
                            }
                            valid_items++;
                        }
                    }
                    if (menu_page > 0) {
                        print_ui_option(opt_idx, active_selection_index, "Previous Page", &m_row);
                        menu_command_map[opt_idx++] = 91;
                    }
                    if (valid_items > start_idx + displayed) {
                        print_ui_option(opt_idx, active_selection_index, "Next Page", &m_row);
                        menu_command_map[opt_idx++] = 92;
                    }
                } else if (exped_state == EXPED_BIVOUAC_WAIT) {
                    int rat_id = gRules.rations_item_id;
                    const char* rname = (rat_id > 0 && rat_id < MAX_ITEMS) ? item_name[rat_id] : "Rations";
                    print_matrix_line(m_row++, ui_menu_x, "\033[90m══╡ \033[37m%s \033[90m╞══\033[0m", T("camp_title", "F I E L D   C A M P"));
                    int rat_stock = (rat_id > 0 && rat_id < MAX_ITEMS) ? ship_cargo[rat_id] : 0;
                    print_matrix_line(m_row++, ui_menu_x, "(%s Available: %d | Camp Actions Left: %d)", rname, rat_stock, camp_actions_remaining);
                    m_row++;
                    for (int p = 0; p < MAX_COMBAT_SLOTS; p++) {
                        int id = active_party[p];
                        if (id != -1 && (c_crew_health[id] > 0 || c_deaths_door[id] == 1)) {
                            int c_id = c_crew_faction[id];
                            if (c_id <= 0 || c_id >= MAX_CAMP_SKILLS || !camp_skill_name || camp_skill_name[c_id][0] == '\0') continue;
                            const char* scope = (camp_skill_target[c_id] == 0) ? "Self" : "Party";
                            char eff_buf[48];
                            if (camp_skill_type[c_id] == 1)
                                snprintf(eff_buf, sizeof(eff_buf), "+%d ACC/DDG", camp_skill_amount[c_id]);
                            else if (camp_skill_type[c_id] == 2)
                                snprintf(eff_buf, sizeof(eff_buf), "+%d HP", camp_skill_amount[c_id]);
                            else if (camp_skill_type[c_id] == 4)
                                snprintf(eff_buf, sizeof(eff_buf), "-%d Dread", camp_skill_amount[c_id]);
                            else
                                snprintf(eff_buf, sizeof(eff_buf), "Special");
                            snprintf(buffer, sizeof(buffer), "%s: %s", get_hero_name(id), camp_skill_name[c_id]);
                            print_ui_option(opt_idx, active_selection_index, buffer, &m_row);
                            menu_command_map[opt_idx++] = p + 1;
                            print_matrix_line(m_row++, ui_menu_x, "      \033[90m[%s: %s] (%d %s)\033[0m", scope, eff_buf, camp_skill_cost[c_id],
                                              rname);
                        }
                    }
                    m_row++;
                    print_ui_option(opt_idx, active_selection_index, T("camp_break", "Break Camp"), &m_row);
                    menu_command_map[opt_idx++] = 0;
                } else if (exped_state == EXPED_COMBAT_WAIT_SKILL) {
                    int cid = combat_turn_order[current_combatant_index];
                    static int last_snapped_turn = -1;
                    static int last_snapped_idx = -1;
                    static int last_snapped_cid = -1;

                    if (last_snapped_turn != current_turn_number || last_snapped_idx != current_combatant_index || last_snapped_cid != cid) {
                        if (c_last_skill[cid] != 0) {
                            for (int s = 0; s < gRules.skills_per_unit; s++) {
                                if (c_skills[cid][s] == c_last_skill[cid]) {
                                    active_selection_index = s + 1;
                                    break;
                                }
                            }
                        }
                        last_snapped_turn = current_turn_number;
                        last_snapped_idx = current_combatant_index;
                        last_snapped_cid = cid;
                    }

                    char enemy_panel[MAX_PANEL_LINES][MAX_LINE_LEN] = {{0}};
                    int enemy_lines = 0;
                    snprintf(enemy_panel[enemy_lines++], MAX_LINE_LEN, "\033[1;31m%s\033[0m", T("combat_enemy_hdr", "--- ENEMY VANGUARD ---"));
                    int printed_enemies[MAX_COMBAT_SLOTS] = {-1, -1, -1, -1};
                    int pe_count = 0;
                    for (int e = 0; e < MAX_COMBAT_SLOTS; e++) {
                        int eid = enemy_party[e];
                        if (eid != -1 && c_crew_health[eid] > 0) {
                            bool already = false;
                            for (int i = 0; i < pe_count; i++) {
                                if (printed_enemies[i] == eid) already = true;
                            }

                            if (!already) {
                                printed_enemies[pe_count++] = eid;

                                const char* intent_str = ANSI_COLOR_YELLOW "-> Movements erratic" ANSI_COLOR_RESET;
                                if (c_is_wreckage[eid] == 1) {
                                    intent_str = "\033[90m-> Inert wreckage (blocking lane)\033[0m";
                                } else {
                                    int ai_pref = e_bp_target_priority[c_crew_faction[eid]];
                                    if (ai_pref == 1)
                                        intent_str = ANSI_COLOR_YELLOW "-> Stalking the Vanguard" ANSI_COLOR_RESET;
                                    else if (ai_pref == 2)
                                        intent_str = ANSI_COLOR_YELLOW "-> Eyeing the Rearguard" ANSI_COLOR_RESET;
                                    else if (ai_pref == 3)
                                        intent_str = ANSI_COLOR_YELLOW "-> Hunting the Wounded" ANSI_COLOR_RESET;
                                    else if (ai_pref == 4)
                                        intent_str = ANSI_COLOR_YELLOW "-> Preying on the Fearful" ANSI_COLOR_RESET;
                                }
                                char stat_buf[128] = "";
                                if (c_stealth_dur[eid] > 0) strncat(stat_buf, "\033[90m[STLH]\033[0m ", sizeof(stat_buf) - strlen(stat_buf) - 1);
                                if (c_token_block[eid] > 0) {
                                    char bt[32];
                                    snprintf(bt, sizeof(bt), "\033[36m[BLK:%d]\033[0m ", c_token_block[eid]);
                                    strncat(stat_buf, bt, sizeof(stat_buf) - strlen(stat_buf) - 1);
                                }
                                if (c_token_vuln[eid] > 0) strncat(stat_buf, "\033[31m[VULN]\033[0m ", sizeof(stat_buf) - strlen(stat_buf) - 1);
                                if (c_token_blind[eid] > 0) strncat(stat_buf, "\033[33m[BLND]\033[0m ", sizeof(stat_buf) - strlen(stat_buf) - 1);
                                if (c_token_combo[eid] > 0) strncat(stat_buf, "\033[36m[LOCK]\033[0m ", sizeof(stat_buf) - strlen(stat_buf) - 1);
                                for (int s = 1; s <= loaded_status_count; s++) {
                                    if (c_status_dur[eid][s] > 0) {
                                        char temp[32];
                                        snprintf(temp, sizeof(temp), "%.4s(%d:%dt) ", stat_name[s], c_status_mag[eid][s], c_status_dur[eid][s]);
                                        strncat(stat_buf, temp, sizeof(stat_buf) - strlen(stat_buf) - 1);
                                    }
                                }
                                int e_max_hp =
                                    (c_is_wreckage[eid] == 1) ? e_bp_hp[0] : (c_max_hp[eid] > 0 ? c_max_hp[eid] : e_bp_hp[c_crew_faction[eid]]);
                                snprintf(enemy_panel[enemy_lines++], MAX_LINE_LEN, "Hostile [%d]: %-15s | HP: %3d/%3d | %s %s", e + 1,
                                         e_bp_name[c_crew_faction[eid]], c_crew_health[eid], e_max_hp, stat_buf, intent_str);
                            }
                        }
                    }

                    draw_gothic_panel(ui_menu_x, m_row, enemy_panel, enemy_lines, false);
                    m_row += enemy_lines + 3;
                    char ally_panel[MAX_PANEL_LINES][MAX_LINE_LEN] = {{0}};
                    int ally_lines = 0;
                    char timeline[512] = "";
                    int tl_shown = 0;
                    for (int i = current_combatant_index + 1; i < combat_combatant_count && tl_shown < 5; i++) {
                        int next_id = combat_turn_order[i];
                        if (next_id <= 0 || next_id >= MAX_ENTITIES || (c_crew_health[next_id] <= 0 && c_deaths_door[next_id] == 0) ||
                            c_is_wreckage[next_id] == 1) {
                            continue;
                        }
                        bool next_is_player = false;
                        for (int p = 0; p < MAX_COMBAT_SLOTS; p++)
                            if (active_party[p] == next_id) next_is_player = true;
                        const char* next_name = next_is_player ? get_hero_name(next_id) : e_bp_name[c_crew_faction[next_id]];

                        if (tl_shown > 0) strncat(timeline, " \033[90m->\033[0m ", sizeof(timeline) - strlen(timeline) - 1);
                        strncat(timeline, next_is_player ? ANSI_COLOR_CYAN : ANSI_COLOR_RED, sizeof(timeline) - strlen(timeline) - 1);
                        strncat(timeline, next_name, 32);
                        strncat(timeline, ANSI_COLOR_RESET, sizeof(timeline) - strlen(timeline) - 1);
                        tl_shown++;
                    }
                    snprintf(ally_panel[ally_lines++], MAX_LINE_LEN, "\033[90mTimeline: \033[0m%s", timeline);
                    int true_max_hp = get_max_hp(cid);
                    int my_slot = -1;
                    for (int p = 0; p < MAX_COMBAT_SLOTS; p++) {
                        if (active_party[p] == cid) {
                            my_slot = p;
                            break;
                        }
                    }

                    if (c_crew_stress[cid] < 0) {
                        snprintf(ally_panel[ally_lines++], MAX_LINE_LEN,
                                 "\033[1;36mActive [%d]: %s (HP: %d/%d | \033[33mFervor: +%d\033[1;36m)\033[0m", my_slot + 1, get_hero_name(cid),
                                 c_crew_health[cid], true_max_hp, -c_crew_stress[cid]);
                    } else {
                        snprintf(ally_panel[ally_lines++], MAX_LINE_LEN, "\033[1;36mActive [%d]: %s (HP: %d/%d | Dread: %d)\033[0m", my_slot + 1,
                                 get_hero_name(cid), c_crew_health[cid], true_max_hp, c_crew_stress[cid]);
                    }

                    draw_gothic_panel(ui_menu_x, m_row, ally_panel, ally_lines, false);
                    m_row += ally_lines + 3;
                    for (int s = 0; s < gRules.skills_per_unit; s++) {
                        int sk_id = c_skills[cid][s];
                        if (sk_id != 0) {
                            bool can_launch = (my_slot != -1 && skill_launch[sk_id][my_slot] == 1);
                            const char* ready_color = (c_skill_cd[cid][s] == 0 && can_launch) ? ANSI_COLOR_CYAN : ANSI_COLOR_RED;

                            char info[64];
                            if (skill_is_heal[sk_id]) {
                                if (skill_heal_max[sk_id] > 0)
                                    snprintf(info, sizeof(info), "Heal %d-%d", skill_heal_min[sk_id], skill_heal_max[sk_id]);
                                else
                                    snprintf(info, sizeof(info), "Tactical Buff");
                            } else {
                                snprintf(info, sizeof(info), "Acc:%+d Crit:%+d%%", skill_acc_mod[sk_id], skill_crit_mod[sk_id]);
                            }

                            snprintf(buffer, sizeof(buffer), "%-16s %s[CD:%d]%s | %-16s %s", skill_name[sk_id], ready_color, c_skill_cd[cid][s],
                                     ANSI_COLOR_RESET, info, skill_is_aoe[sk_id] ? "[AOE]" : "");
                            print_ui_option(opt_idx, active_selection_index, buffer, &m_row);
                            menu_command_map[opt_idx++] = s + 1;
                        }
                    }
                    if (ui_matrix_bottom - m_row >= 13) m_row++;
                    const char* imp_col = (squad_momentum >= gRules.impetus_momentum_cost) ? ANSI_COLOR_YELLOW : "\033[90m";
                    snprintf(buffer, sizeof(buffer), "%s [%s]", T("combat_pass", "Pass Turn"), kb_label(KB_COMBAT_PASS));
                    print_ui_option(opt_idx, active_selection_index, buffer, &m_row);
                    menu_command_map[opt_idx++] = 25;

                    snprintf(buffer, sizeof(buffer), "%s [%s]", T("combat_move", "Move"), kb_label(KB_COMBAT_MOVE));
                    print_ui_option(opt_idx, active_selection_index, buffer, &m_row);
                    menu_command_map[opt_idx++] = 26;

                    print_ui_option(opt_idx, active_selection_index, T("combat_retreat", "Retreat"), &m_row);
                    menu_command_map[opt_idx++] = 27;

                    snprintf(buffer, sizeof(buffer), "%s [%s]", T("combat_inspect", "Inspect Targets"), kb_label(KB_COMBAT_INSPECT));
                    print_ui_option(opt_idx, active_selection_index, buffer, &m_row);
                    menu_command_map[opt_idx++] = 28;

                    snprintf(buffer, sizeof(buffer), "%s [%s]", T("combat_log", "Combat Log"), kb_label(KB_COMBAT_LOG));
                    print_ui_option(opt_idx, active_selection_index, buffer, &m_row);
                    menu_command_map[opt_idx++] = 29;

                    snprintf(buffer, sizeof(buffer), "%s%s [%s] (%d Mom: +1 Action, -10 Dread)\033[0m", imp_col,
                             T("combat_overclock", "Overclock Surge"), kb_label(KB_COMBAT_OVERCLOCK), gRules.impetus_momentum_cost);
                    print_ui_option(opt_idx, active_selection_index, buffer, &m_row);
                    menu_command_map[opt_idx++] = 30;
                    int hovered_cmd =
                        (active_selection_index >= 1 && active_selection_index < opt_idx) ? menu_command_map[active_selection_index] : 0;
                    int hover_row = m_row;
                    if (ui_matrix_bottom - hover_row >= 8) hover_row++;
                    if (hovered_cmd >= 1 && hovered_cmd <= gRules.skills_per_unit) {
                        int hovered_sk = c_skills[cid][hovered_cmd - 1];
                        if (hovered_sk != 0) {
                            clear_matrix_tail(hover_row);
                            render_ordnance_readout(cid, my_slot, hovered_sk, ui_menu_x, hover_row);
                        } else {
                            clear_matrix_tail(hover_row);
                        }
                    } else {
                        clear_matrix_tail(hover_row);
                    }
                } else if (exped_state == EXPED_COMBAT_WAIT_TARGET) {
                    int current_id = combat_turn_order[current_combatant_index];
                    bool is_heal = (skill_is_heal[pending_skill_id] == 1);
                    int shown_tids[MAX_COMBAT_SLOTS], shown_cnt = 0;
                    for (int i = 0; i < MAX_COMBAT_SLOTS; i++) {
                        int tid = is_heal ? active_party[i] : enemy_party[i];
                        bool valid_target = is_heal ? (is_hero_alive(tid) && skill_target[pending_skill_id][i] == 1 &&
                                                       !(skill_apply_guard[pending_skill_id] == 1 && tid == current_id))
                                                    : (tid != -1 && c_crew_health[tid] > 0 && skill_target[pending_skill_id][i] == 1 &&
                                                       (c_stealth_dur[tid] == 0 || skill_clears_stealth[pending_skill_id] == 1));

                        bool dup_t = false;
                        for (int k = 0; k < shown_cnt; k++)
                            if (shown_tids[k] == tid) dup_t = true;
                        if (valid_target && !dup_t) {
                            shown_tids[shown_cnt++] = tid;
                            const char* tname = is_heal ? get_hero_name(tid) : e_bp_name[c_crew_faction[tid]];
                            if (is_heal) {
                                if (skill_heal_max[pending_skill_id] > 0) {
                                    int aid = active_quest.anomaly_id;
                                    int h_mult = (anom_heal_mult && aid >= 0 && aid < MAX_ANOMALIES) ? anom_heal_mult[aid] : 100;
                                    int h_min = (skill_heal_min[pending_skill_id] * h_mult) / 100;
                                    int h_max = (skill_heal_max[pending_skill_id] * h_mult) / 100;
                                    if (h_mult > 0) {
                                        if (h_min < 1) h_min = 1;
                                        if (h_max < 1) h_max = 1;
                                    }
                                    snprintf(buffer, sizeof(buffer), "[A%d] %-24.24s (HP:%d/%d) | Heal: " ANSI_COLOR_GREEN "%d-%d" ANSI_COLOR_RESET,
                                             i + 1, tname, c_crew_health[tid], get_max_hp(tid), h_min, h_max);
                                } else {
                                    snprintf(buffer, sizeof(buffer), "[A%d] %-24.24s (HP:%d/%d) | " ANSI_COLOR_CYAN "Apply Buff" ANSI_COLOR_RESET,
                                             i + 1, tname, c_crew_health[tid], get_max_hp(tid));
                                }
                            } else {
                                int hit_chance = 0, min_dmg = 0, max_dmg = 0, crit_chance = 0;
                                calc_attack_preview(current_id, tid, i, pending_skill_id, &hit_chance, &min_dmg, &max_dmg, &crit_chance, NULL);
                                int e_max_hp =
                                    (c_is_wreckage[tid] == 1) ? e_bp_hp[0] : (c_max_hp[tid] > 0 ? c_max_hp[tid] : e_bp_hp[c_crew_faction[tid]]);
                                const char* lock_tag = (c_token_combo[tid] > 0) ? ANSI_COLOR_CYAN " [LOCK]" ANSI_COLOR_RESET : "";
                                snprintf(buffer, sizeof(buffer),
                                         "[E%d] %-14s (HP:%d/%d)%s | Hit: " ANSI_COLOR_YELLOW "%2d%%" ANSI_COLOR_RESET " | Dmg: " ANSI_COLOR_RED
                                         "%d-%d" ANSI_COLOR_RESET " | Crit: " ANSI_COLOR_MAGENTA "%d%%" ANSI_COLOR_RESET,
                                         i + 1, tname, c_crew_health[tid], e_max_hp, lock_tag, hit_chance, min_dmg, max_dmg, crit_chance);
                            }
                            print_ui_option(opt_idx, active_selection_index, buffer, &m_row);
                            menu_command_map[opt_idx++] = i + 1;
                        }
                    }
                    m_row++;
                    print_ui_option(opt_idx, active_selection_index, "Cancel", &m_row);
                    menu_command_map[opt_idx++] = 0;
                } else if (exped_state == EXPED_COMBAT_CONFIRM_TARGET) {
                    int current_id = combat_turn_order[current_combatant_index];
                    int target_id = (skill_is_heal[pending_skill_id] == 1) ? active_party[pending_target_slot] : enemy_party[pending_target_slot];
                    const char* tname = (skill_is_heal[pending_skill_id] == 1) ? get_hero_name(target_id) : e_bp_name[c_crew_faction[target_id]];

                    print_matrix_line(m_row++, ui_menu_x, "\033[90m══╡ \033[37mTACTICAL FORECAST \033[90m╞══\033[0m");
                    if (skill_is_heal[pending_skill_id] == 1) {
                        int aid = active_quest.anomaly_id;
                        int h_mult = (anom_heal_mult && aid >= 0 && aid < MAX_ANOMALIES) ? anom_heal_mult[aid] : 100;
                        int h_min = (skill_heal_min[pending_skill_id] * h_mult) / 100;
                        int h_max = (skill_heal_max[pending_skill_id] * h_mult) / 100;
                        if (h_mult > 0) {
                            if (h_min < 1) h_min = 1;
                            if (h_max < 1) h_max = 1;
                        }
                        snprintf(buffer, sizeof(buffer),
                                 "Target: \033[7m [ %s ] \033[0m | Projected Heal: " ANSI_COLOR_GREEN "%d-%d" ANSI_COLOR_RESET, tname, h_min, h_max);
                        print_matrix_line(m_row++, ui_menu_x, "%s", buffer);
                    } else {
                        int hit_chance = 0, min_dmg = 0, max_dmg = 0, crit_chance = 0;
                        calc_attack_preview(current_id, target_id, pending_target_slot, pending_skill_id, &hit_chance, &min_dmg, &max_dmg,
                                            &crit_chance, NULL);

                        snprintf(buffer, sizeof(buffer),
                                 "Target: \033[7m\033[31m [ %s ] \033[0m | Hit: " ANSI_COLOR_YELLOW "%d%%" ANSI_COLOR_RESET " | Dmg: " ANSI_COLOR_RED
                                 "%d-%d" ANSI_COLOR_RESET " | Crit: " ANSI_COLOR_MAGENTA "%d%%" ANSI_COLOR_RESET,
                                 tname, hit_chance, min_dmg, max_dmg, crit_chance);
                        print_matrix_line(m_row++, ui_menu_x, "%s", buffer);
                    }
                    if (runs_completed == 0) {
                        print_matrix_line(m_row++, ui_menu_x,
                                          "\033[1;36m[ TACTICAL ADVISORY ] Review projected hit odds and critical chances. Press (1) to "
                                          "execute.\033[0m");
                        m_row++;
                    }
                    print_ui_option(opt_idx, active_selection_index, "CONFIRM STRIKE", &m_row);
                    menu_command_map[opt_idx++] = 1;
                    print_ui_option(opt_idx, active_selection_index, "Cancel", &m_row);
                    menu_command_map[opt_idx++] = 0;
                } else if (exped_state == EXPED_INSPECT_TARGET) {
                    print_matrix_line(m_row++, ui_menu_x, "\033[90m══╡ \033[37mTACTICAL INSPECTION \033[90m╞══\033[0m");
                    int seen_a[MAX_COMBAT_SLOTS], sa_cnt = 0;
                    for (int i = 0; i < gRules.combat_slots; i++) {
                        int aid = active_party[i];
                        if (aid != -1 && (c_crew_health[aid] > 0 || c_deaths_door[aid] == 1)) {
                            bool dup = false;
                            for (int k = 0; k < sa_cnt; k++)
                                if (seen_a[k] == aid) dup = true;
                            if (!dup) {
                                seen_a[sa_cnt++] = aid;
                                snprintf(buffer, sizeof(buffer), "Inspect Ally: %s", get_hero_name(aid));
                                print_ui_option(opt_idx, active_selection_index, buffer, &m_row);
                                menu_command_map[opt_idx++] = i + 1;
                            }
                        }
                    }
                    int seen_e[MAX_COMBAT_SLOTS], se_cnt = 0;
                    for (int i = 0; i < gRules.combat_slots; i++) {
                        int eid = enemy_party[i];
                        if (eid != -1 && c_crew_health[eid] > 0) {
                            bool dup = false;
                            for (int k = 0; k < se_cnt; k++)
                                if (seen_e[k] == eid) dup = true;
                            if (!dup) {
                                seen_e[se_cnt++] = eid;
                                snprintf(buffer, sizeof(buffer), "Inspect Enemy: %s", e_bp_name[c_crew_faction[eid]]);
                                print_ui_option(opt_idx, active_selection_index, buffer, &m_row);
                                menu_command_map[opt_idx++] = i + 1 + gRules.combat_slots;
                            }
                        }
                    }
                    m_row++;
                    print_ui_option(opt_idx, active_selection_index, "Lower Spyglass", &m_row);
                    menu_command_map[opt_idx++] = 0;
                } else if (exped_state == EXPED_COMBAT_WAIT_MOVE) {
                    print_ui_option(opt_idx, active_selection_index, "Move Forward", &m_row);
                    menu_command_map[opt_idx++] = 1;
                    print_ui_option(opt_idx, active_selection_index, "Move Backward", &m_row);
                    menu_command_map[opt_idx++] = 2;
                    print_ui_option(opt_idx, active_selection_index, "Cancel", &m_row);
                    menu_command_map[opt_idx++] = 0;
                } else if (exped_state == EXPED_COMBAT_WIN) {
                    print_matrix_line(m_row++, ui_menu_x, "\033[1;36m%s\033[0m", T("combat_win_hdr", "--- HOSTILES ELIMINATED ---"));

                    m_row++;
                    print_ui_option(opt_idx, active_selection_index, T("combat_win_btn", "Collect Spoils and Continue"), &m_row);
                    menu_command_map[opt_idx++] = 1;
                } else if (exped_state == EXPED_WAIT_DECISION) {
                    if (current_node + 1 < total_nodes) {
                        print_ui_option(opt_idx, active_selection_index, T("exped_forward", "Press Forward (Drains Momentum)"), &m_row);
                        menu_command_map[opt_idx++] = 1;
                    }
                    if (is_extraction) {
                        print_ui_option(opt_idx, active_selection_index, T("exped_extract", "Board Lander & Extract to HQ"), &m_row);
                        menu_command_map[opt_idx++] = 2;
                    } else {
                        print_ui_option(opt_idx, active_selection_index, T("exped_abort", "Retreat in Shame (Forfeit Contract, Keep Spoils)"),
                                        &m_row);
                        menu_command_map[opt_idx++] = 2;
                    }
                } else if (exped_state == EXPED_LOG_VIEW) {
                    print_matrix_line(m_row++, ui_menu_x, "\033[90m══╡ \033[37mCAMPAIGN CHRONICLE \033[90m╞══\033[0m");
                    int start_line = MAX_LOG_LINES - 15 - (menu_page * 15);
                    for (int i = start_line; i < start_line + 15; i++) {
                        if (i >= 0 && i < MAX_LOG_LINES && strlen(sys_log[i]) > 0) {
                            print_matrix_line(m_row++, ui_menu_x, "%s", sys_log[i]);
                        }
                    }
                    m_row++;
                    if (menu_page > 0) {
                        print_ui_option(opt_idx, active_selection_index, "Scroll Down (Newer)", &m_row);
                        menu_command_map[opt_idx++] = 91;
                    }
                    if (start_line > 0) {
                        print_ui_option(opt_idx, active_selection_index, "Scroll Up (Older)", &m_row);
                        menu_command_map[opt_idx++] = 92;
                    }
                    print_ui_option(opt_idx, active_selection_index, "Close Log", &m_row);
                    menu_command_map[opt_idx++] = 0;
                }
            }

            max_selection_index = opt_idx - 1;
            if (max_selection_index < 1) max_selection_index = 1;
            if (active_selection_index > max_selection_index) {
                active_selection_index = max_selection_index;
                last_selection_index = -1;
            }
            flush_matrix_viewport();
            if (!only_cursor_moved) {
                render_control_footer(cols, rows);
            }
            if (gModWindow.is_open) {
                mod_window_render(&gModWindow, cols, rows);
            }
            if (esc_menu.is_open) {
                esc_menu_render(&esc_menu, cols, rows);
            }

            printf("\033[?2026l");
            fflush(stdout);
        }
#endif
#endif
    }

#ifdef USE_SDL
    if (tex_bg) SDL_DestroyTexture(tex_bg);
    if (tex_btn) SDL_DestroyTexture(tex_btn);
    TTF_CloseFont(global_font);
    IMG_Quit();
    TTF_Quit();
    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
    Mix_FreeChunk(sfx_hit);
    Mix_FreeChunk(sfx_heal);
    Mix_FreeMusic(bgm_dungeon);
    Mix_CloseAudio();
    clear_text_cache();
#endif
    shutdown_term_audio();
    shutdown_engine();
#ifdef USE_SDL
    SDL_Quit();
#endif
#ifdef _WIN32
    if (has_orig_inMode && hIn != INVALID_HANDLE_VALUE) {
        SetConsoleMode(hIn, orig_inMode | ENABLE_EXTENDED_FLAGS);
    }
#endif
#ifdef USE_TERMINAL
    printf("\033[?1000l\033[?1002l\033[?1003l\033[?1006l\033[?25h\033[?1049l");
    fflush(stdout);
#endif
    return 0;
}
