#include "ui_sdl2.h"

#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include "ecs_globals.h"

extern int current_turn_number;
extern int active_hazard_roll;

SDL_Texture* load_texture(SDL_Renderer* renderer, const char* path) {
    SDL_Surface* loaded_surface = IMG_Load(path);
    if (!loaded_surface) {
        printf(">> FATAL: Unable to load image %s! SDL_image Error: %s\n", path, IMG_GetError());
        return NULL;
    }
    SDL_Texture* texture = SDL_CreateTextureFromSurface(renderer, loaded_surface);
    SDL_FreeSurface(loaded_surface);
    return texture;
}

int render_sdl_hq(SDL_Renderer* renderer, TTF_Font* font, SDL_Texture* bg_tex, SDL_Texture* btn_tex, int hq_state, int mouse_x, int mouse_y,
                  bool mouse_clicked) {
    SDL_RenderClear(renderer);
    SDL_RenderCopy(renderer, bg_tex, NULL, NULL);
    SDL_Color white = {255, 255, 255, 255}, gold = {255, 215, 0, 255}, gray = {150, 150, 150, 255}, red = {255, 50, 50, 255},
              cyan = {100, 200, 255, 255};
    char buf[256];

    int clicked_cmd = -1;

    sprintf(buf, "--- SURFACE ENCAMPMENT ---  [ Debt Cycle: %d | Tithe Quota: %d cr ]", global_debt_cycle, audit_quota);
    draw_text(renderer, font, 50, 40, buf, gold);
    int current_cargo = ship_cargo[1] + ship_cargo[2] + ship_cargo[3] + ship_cargo[4] + ship_cargo[5] + ship_cargo[6];
    sprintf(buf, "Treasury: %d cr | Caravan Capacity: %d/%d", c_credits[0], current_cargo, ship_max_cargo);
    draw_text(renderer, font, 50, 90, buf, white);

    sprintf(buf, "Iron: %d | Lantern Fuel: %d | Salvage: %d | Rations: %d | Breach Charges: %d", ship_cargo[1], ship_cargo[2], ship_cargo[3],
            ship_cargo[4], ship_cargo[5]);
    draw_text(renderer, font, 50, 120, buf, gray);
    draw_text(renderer, font, 50, 180, "--- ACTIVE DUNGEON PARTY ---", gold);

    for (int i = 0; i < MAX_COMBAT_SLOTS; i++) {
        if (active_party[i] != -1) {
            int id = active_party[i];
            sprintf(buf, "Position %d: %s | HP: %d | Stress: %d/100", i + 1, blueprint_names[c_crew_faction[id]], c_crew_health[id],
                    c_crew_stress[id]);
            draw_text(renderer, font, 50, 220 + (i * 30), buf, (c_crew_health[id] <= 0) ? red : white);
        } else {
            sprintf(buf, "Position %d: [ EMPTY ]", i + 1);
            draw_text(renderer, font, 50, 220 + (i * 30), buf, gray);
        }
    }

    if (hq_state == HQ_VICTORY) {
        draw_text(renderer, font, 50, 400, ">> HOSTILE TAKEOVER INITIATED <<", gold);
        draw_text(renderer, font, 50, 440, "You own a controlling majority in the sector monopoly.", white);
        draw_text(renderer, font, 50, 480, "The Panopticon is yours.", white);
        if (DrawButton(renderer, font, btn_tex, (SDL_Rect){50, 550, 250, 40}, "Retire to Main Menu", mouse_x, mouse_y, mouse_clicked))
            clicked_cmd = 0;
    } else if (hq_state == HQ_VAULT) {
        draw_text(renderer, font, 50, 400, "--- RELIQUARY VAULT ---", gold);

        int y_offset = 440;
        int drawn_relics = 0;
        for (int i = 1; i <= MAX_RELIQUARIES; i++) {
            if (inventory_reliquaries[i] > 0) {
                sprintf(buf, "%dx [%s]", inventory_reliquaries[i], req_name[i]);
                if (DrawButton(renderer, font, btn_tex, (SDL_Rect){50, y_offset, 350, 40}, buf, mouse_x, mouse_y, mouse_clicked)) {
                    clicked_cmd = 100 + i;
                }
                y_offset += 45;
                drawn_relics++;
                if (drawn_relics > 5) break;
            }
        }
        if (drawn_relics == 0) draw_text(renderer, font, 50, 440, "Vault is empty.", gray);

        draw_text(renderer, font, 450, 400, "--- EQUIP TO SLOT 1 ---", cyan);
        for (int p = 0; p < MAX_COMBAT_SLOTS; p++) {
            int id = active_party[p];
            if (id != -1 && c_crew_health[id] > 0) {
                sprintf(buf, "Equip to %s", blueprint_names[c_crew_faction[id]]);
                if (DrawButton(renderer, font, btn_tex, (SDL_Rect){450, 440 + (p * 45), 300, 40}, buf, mouse_x, mouse_y, mouse_clicked)) {
                    clicked_cmd = 200 + p;
                }
            }
        }

        if (DrawButton(renderer, font, btn_tex, (SDL_Rect){800, 440, 200, 40}, "Back to HQ", mouse_x, mouse_y, mouse_clicked)) clicked_cmd = 0;
    } else if (hq_state == HQ_OUTPOST_UPGRADE) {
        draw_text(renderer, font, 50, 400, "--- FACILITY MANAGEMENT ---", gold);
        if (DrawButton(renderer, font, btn_tex, (SDL_Rect){50, 450, 250, 40}, "Upgrade Facility", mouse_x, mouse_y, mouse_clicked)) clicked_cmd = 1;
        if (DrawButton(renderer, font, btn_tex, (SDL_Rect){320, 450, 250, 40}, "Demolish", mouse_x, mouse_y, mouse_clicked)) clicked_cmd = 2;
        if (DrawButton(renderer, font, btn_tex, (SDL_Rect){50, 500, 250, 40}, "Cancel", mouse_x, mouse_y, mouse_clicked)) clicked_cmd = 0;

    } else if (hq_state == HQ_CARGO_OVERFLOW) {
        draw_text(renderer, font, 50, 400, ">> OVERENCUMBERED: JETTISON CARGO <<", red);
        if (DrawButton(renderer, font, btn_tex, (SDL_Rect){50, 450, 250, 40}, "Dump Iron", mouse_x, mouse_y, mouse_clicked)) clicked_cmd = 1;
        if (DrawButton(renderer, font, btn_tex, (SDL_Rect){320, 450, 250, 40}, "Dump Fuel", mouse_x, mouse_y, mouse_clicked)) clicked_cmd = 2;
        if (DrawButton(renderer, font, btn_tex, (SDL_Rect){590, 450, 250, 40}, "Dump Salvage", mouse_x, mouse_y, mouse_clicked)) clicked_cmd = 3;
        if (DrawButton(renderer, font, btn_tex, (SDL_Rect){50, 500, 250, 40}, "Dump Rations", mouse_x, mouse_y, mouse_clicked)) clicked_cmd = 4;
        if (DrawButton(renderer, font, btn_tex, (SDL_Rect){320, 500, 250, 40}, "Dump Charges", mouse_x, mouse_y, mouse_clicked)) clicked_cmd = 5;

    } else if (hq_state == HQ_OUTPOST_BUILD) {
        draw_text(renderer, font, 50, 400, "--- AVAILABLE LEASES ---", cyan);
        int y = 440;
        for (int f = 1; f <= loaded_facility_count; f++) {
            sprintf(buf, "%s (%d cr, %d Fe)", fac_name[f], fac_cost_cr[f][0], fac_cost_iron[f][0]);
            if (DrawButton(renderer, font, btn_tex, (SDL_Rect){50, y, 400, 40}, buf, mouse_x, mouse_y, mouse_clicked)) clicked_cmd = f;
            y += 45;
            if (y > 650) break;
        }
        if (DrawButton(renderer, font, btn_tex, (SDL_Rect){500, 440, 200, 40}, "Cancel", mouse_x, mouse_y, mouse_clicked)) clicked_cmd = 0;

    } else if (hq_state == HQ_OUTPOST_MAIN) {
        draw_text(renderer, font, 50, 400, "--- FRONTIER OUTPOST ---", gold);
        for (int i = 0; i < MAX_HQ_SLOTS; i++) {
            int f_id = hq_slots_active[i];
            if (f_id != 0) {
                sprintf(buf, "Slot %d: [%s] %s (Lvl %d)", i + 1, fac_sponsor[f_id], fac_name[f_id], hq_slots_level[i] + 1);
            } else {
                sprintf(buf, "Slot %d: [ EMPTY DECK SPACE ]", i + 1);
            }
            if (DrawButton(renderer, font, btn_tex, (SDL_Rect){50, 440 + (i * 45), 500, 40}, buf, mouse_x, mouse_y, mouse_clicked))
                clicked_cmd = i + 1;
        }
        if (DrawButton(renderer, font, btn_tex, (SDL_Rect){600, 440, 200, 40}, "Back to HQ", mouse_x, mouse_y, mouse_clicked)) clicked_cmd = 0;

    } else if (hq_state == HQ_ROSTER_MAIN || hq_state == HQ_ROSTER_DISMISS || hq_state == HQ_ROSTER_SWAP) {
        draw_text(renderer, font, 50, 40, "--- THE MERCENARY ROSTER ---", gold);
        int y = 100;
        for (int i = 1; i < MAX_ENTITIES; i++) {
            if (c_crew_active[i] == 1) {
                bool active = false;
                for (int p = 0; p < MAX_COMBAT_SLOTS; p++)
                    if (active_party[p] == i) active = true;

                const char* status = active ? "[ACTIVE] " : "";
                sprintf(buf, "%s[ID: %d] %s | HP: %d/%d | Stress: %d", status, i, blueprint_names[c_crew_faction[i]], c_crew_health[i],
                        blueprint_hp[c_crew_faction[i]], c_crew_stress[i]);
                draw_text(renderer, font, 50, y, buf, active ? cyan : white);

                if (hq_state == HQ_ROSTER_DISMISS) {
                    if (DrawButton(renderer, font, btn_tex, (SDL_Rect){600, y - 5, 120, 35}, "Dismiss", mouse_x, mouse_y, mouse_clicked))
                        clicked_cmd = i;
                } else if (hq_state == HQ_ROSTER_SWAP) {
                    if (DrawButton(renderer, font, btn_tex, (SDL_Rect){600, y - 5, 120, 35}, active ? "Remove" : "Equip", mouse_x, mouse_y,
                                   mouse_clicked))
                        clicked_cmd = i;
                }

                y += 45;
                if (y > 600) break;
            }
        }

        if (hq_state == HQ_ROSTER_MAIN) {
            if (DrawButton(renderer, font, btn_tex, (SDL_Rect){50, 650, 200, 40}, "Swap Menu", mouse_x, mouse_y, mouse_clicked)) clicked_cmd = 1;
            if (DrawButton(renderer, font, btn_tex, (SDL_Rect){270, 650, 200, 40}, "Dismiss Menu", mouse_x, mouse_y, mouse_clicked)) clicked_cmd = 2;
            if (DrawButton(renderer, font, btn_tex, (SDL_Rect){490, 650, 200, 40}, "Back to HQ", mouse_x, mouse_y, mouse_clicked)) clicked_cmd = 0;
        } else {
            if (DrawButton(renderer, font, btn_tex, (SDL_Rect){50, 650, 200, 40}, "Cancel", mouse_x, mouse_y, mouse_clicked)) clicked_cmd = 0;
        }
    } else {
        draw_text(renderer, font, 50, 400, "COMMANDS:", gold);
        if (hq_state == HQ_MAIN) {
            if (DrawButton(renderer, font, btn_tex, (SDL_Rect){50, 440, 180, 40}, "Buy Iron", mouse_x, mouse_y, mouse_clicked)) clicked_cmd = 1;
            if (DrawButton(renderer, font, btn_tex, (SDL_Rect){240, 440, 180, 40}, "Sell Iron", mouse_x, mouse_y, mouse_clicked)) clicked_cmd = 2;
            if (DrawButton(renderer, font, btn_tex, (SDL_Rect){430, 440, 180, 40}, "Outpost", mouse_x, mouse_y, mouse_clicked)) clicked_cmd = 8;
            if (DrawButton(renderer, font, btn_tex, (SDL_Rect){620, 440, 180, 40}, "EMBARK", mouse_x, mouse_y, mouse_clicked)) clicked_cmd = 15;
        } else {
            if (DrawButton(renderer, font, btn_tex, (SDL_Rect){50, 440, 250, 40}, "Return to Main Menu", mouse_x, mouse_y, mouse_clicked))
                clicked_cmd = 0;
        }
    }

    return clicked_cmd;
}

int render_sdl_embark(SDL_Renderer* renderer, TTF_Font* font, SDL_Texture* bg_tex, SDL_Texture* btn_tex, int mouse_x, int mouse_y,
                      bool mouse_clicked) {
    SDL_RenderClear(renderer);
    SDL_RenderCopy(renderer, bg_tex, NULL, NULL);
    SDL_Color white = {255, 255, 255, 255}, gold = {255, 215, 0, 255}, cyan = {100, 200, 255, 255};
    draw_text(renderer, font, 50, 40, "--- EXPEDITION MANIFEST & ROUTE ---", gold);
    char buf[256];
    int clicked_cmd = -1;

    if (active_quest.active == 0) {
        for (int i = 0; i < 3; i++) {
            sprintf(buf, "[%d] %s - %s (T%d) | Payout: %d cr", i + 1, loc_name[quest_board[i].location_id],
                    ui_mission_types[quest_board[i].mission_type - 1], quest_board[i].difficulty_modifier, quest_board[i].reward_credits);
            draw_text(renderer, font, 50, 100 + (i * 40), buf, white);
            if (DrawButton(renderer, font, btn_tex, (SDL_Rect){50, 100 + (i * 40), 600, 30}, "", mouse_x, mouse_y, mouse_clicked))
                clicked_cmd = i + 1;
        }
        if (DrawButton(renderer, font, btn_tex, (SDL_Rect){50, 260, 250, 40}, "Return to Camp", mouse_x, mouse_y, mouse_clicked)) clicked_cmd = 4;
    } else {
        sprintf(buf, ">> LOCKED ROUTE: %s | %d Chambers Deep", loc_name[active_quest.location_id], total_nodes);
        draw_text(renderer, font, 50, 100, buf, gold);

        draw_text(renderer, font, 50, 160, "Expedition Requisition:", cyan);
        if (DrawButton(renderer, font, btn_tex, (SDL_Rect){50, 200, 250, 40}, "Buy Fuel (5cr)", mouse_x, mouse_y, mouse_clicked)) clicked_cmd = 4;
        if (DrawButton(renderer, font, btn_tex, (SDL_Rect){320, 200, 250, 40}, "Buy Rations (15cr)", mouse_x, mouse_y, mouse_clicked))
            clicked_cmd = 5;
        if (DrawButton(renderer, font, btn_tex, (SDL_Rect){50, 250, 250, 40}, "Buy Breach Charges (40cr)", mouse_x, mouse_y, mouse_clicked))
            clicked_cmd = 6;
        if (DrawButton(renderer, font, btn_tex, (SDL_Rect){320, 250, 250, 40}, "Buy Ward (30cr)", mouse_x, mouse_y, mouse_clicked)) clicked_cmd = 7;

        sprintf(buf, "Current Inventory Load: %d/%d", (ship_cargo[1] + ship_cargo[2] + ship_cargo[3] + ship_cargo[4] + ship_cargo[5] + ship_cargo[6]),
                ship_max_cargo);
        draw_text(renderer, font, 50, 320, buf, white);
        if (DrawButton(renderer, font, btn_tex, (SDL_Rect){50, 380, 300, 40}, "DESCEND INTO THE DEPTHS", mouse_x, mouse_y, mouse_clicked))
            clicked_cmd = 9;
        if (DrawButton(renderer, font, btn_tex, (SDL_Rect){50, 430, 300, 40}, "Cancel Expedition", mouse_x, mouse_y, mouse_clicked)) clicked_cmd = 10;
    }
    return clicked_cmd;
}

int render_sdl_expedition(SDL_Renderer* renderer, TTF_Font* font, SDL_Texture* bg_tex, SDL_Texture* btn_tex, int exp_state, int mouse_x, int mouse_y,
                          bool mouse_clicked) {
    SDL_RenderClear(renderer);
    SDL_RenderCopy(renderer, bg_tex, NULL, NULL);

    int ox = 0, oy = 0;
    if (screen_shake_frames > 0) {
        ox = (rand() % 10) - 5;
        oy = (rand() % 10) - 5;
        screen_shake_frames--;
    }

    if (damage_flash_frames > 0) {
        SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
        SDL_SetRenderDrawColor(renderer, 255, 0, 0, 100);
        SDL_Rect fullscreen = {0, 0, 1280, 720};
        SDL_RenderFillRect(renderer, &fullscreen);
        SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_NONE);
        damage_flash_frames--;
    }

    SDL_Color white = {255, 255, 255, 255}, gold = {255, 215, 0, 255}, red = {255, 80, 80, 255}, green = {100, 255, 100, 255},
              gray = {120, 120, 120, 255}, cyan = {100, 200, 255, 255};
    char buf[256];
    int clicked_cmd = -1;

    sprintf(buf, "--- DUNGEON DEPTH %d --- (Escalation: %d%% | Momentum: %d)", current_node + 1, sector_escalation, squad_momentum);
    draw_text(renderer, font, 50 + ox, 30 + oy, buf, gold);

    draw_text(renderer, font, 50 + ox, 300 + oy, "PARTY", cyan);
    for (int i = 0; i < MAX_COMBAT_SLOTS; i++) {
        if (active_party[i] != -1) {
            int id = active_party[i];
            if (c_crew_health[id] > 0) {
                sprintf(buf, "Position %d: %s | HP: %d/%d | Stress: %d", i + 1, blueprint_names[c_crew_faction[id]], c_crew_health[id],
                        blueprint_hp[c_crew_faction[id]], c_crew_stress[id]);
                draw_text(renderer, font, 50 + ox, 340 + oy + (i * 30), buf, green);
            } else {
                sprintf(buf, "Position %d: DEAD", i + 1);
                draw_text(renderer, font, 50 + ox, 340 + oy + (i * 30), buf, red);
            }
        }
    }

    draw_text(renderer, font, 600 + ox, 300 + oy, "HOSTILES", red);
    const char* category_labels[] = {"Unknown", "Automata", "Mutant", "Scum", "Retainer"};
    for (int i = 0; i < MAX_COMBAT_SLOTS; i++) {
        if (enemy_party[i] != -1) {
            int id = enemy_party[i];
            if (c_crew_health[id] > 0) {
                int fac_id = c_crew_faction[id];

                int cat = e_bp_category[c_crew_faction[id]];
                const char* cat_str = (cat >= 1 && cat <= 4) ? category_labels[cat] : category_labels[0];

                const char* armored_tag = (e_bp_res_breach[fac_id] > 50) ? "[ARMORED] " : "";
                const char* evasive_tag = (e_bp_dodge[fac_id] > 20) ? "[EVASIVE] " : "";
                const char* heavy_tag = (e_bp_res_move[fac_id] > 80) ? "[UNMOVABLE] " : "";

                sprintf(buf, "Pos %d: %s [%s] %s%s%s| HP: %d/%d", i + 1, e_bp_name[fac_id], cat_str, armored_tag, evasive_tag, heavy_tag,
                        c_crew_health[id], e_bp_hp[fac_id]);
                draw_text(renderer, font, 600 + ox, 340 + oy + (i * 30), buf, white);

            } else {
                sprintf(buf, "Position %d: Corpse", i + 1);
                draw_text(renderer, font, 600 + ox, 340 + oy + (i * 30), buf, gray);
            }
        }
    }

    if (exp_state == 1) {  // EXPED_HAZARD_WAIT
        draw_text(renderer, font, 50 + ox, 500 + oy, "HAZARD ENCOUNTERED:", red);
        draw_text(renderer, font, 50 + ox, 540 + oy, event_prompt[active_hazard_roll], white);
        if (DrawButton(renderer, font, btn_tex, (SDL_Rect){50 + ox, 600 + oy, 200, 40}, "Endure Hazard", mouse_x, mouse_y, mouse_clicked))
            clicked_cmd = 1;
        if (DrawButton(renderer, font, btn_tex, (SDL_Rect){270 + ox, 600 + oy, 200, 40}, "Detour (2 Fuel)", mouse_x, mouse_y, mouse_clicked))
            clicked_cmd = 2;
        if (DrawButton(renderer, font, btn_tex, (SDL_Rect){490 + ox, 600 + oy, 200, 40}, "Class Bypass", mouse_x, mouse_y, mouse_clicked))
            clicked_cmd = 3;

    } else if (exp_state == 2) {  // EXPED_BIVOUAC_WAIT
        draw_text(renderer, font, 50 + ox, 500 + oy, "CAMP ESTABLISHED. Select Bivouac Routine:", gold);
        for (int p = 0; p < MAX_COMBAT_SLOTS; p++) {
            if (active_party[p] != -1 && c_crew_health[active_party[p]] > 0) {
                sprintf(buf, "%s", camp_skill_name[c_crew_faction[active_party[p]]]);
                if (DrawButton(renderer, font, btn_tex, (SDL_Rect){50 + ox + (p * 220), 560 + oy, 200, 40}, buf, mouse_x, mouse_y, mouse_clicked))
                    clicked_cmd = p + 1;
            }
        }
        if (DrawButton(renderer, font, btn_tex, (SDL_Rect){50 + ox, 620 + oy, 200, 40}, "Break Camp", mouse_x, mouse_y, mouse_clicked))
            clicked_cmd = 5;

    } else if (exp_state >= 3 && exp_state <= 8) {
        if (exp_state == 6) {
            if (DrawButton(renderer, font, btn_tex, (SDL_Rect){50 + ox, 600 + oy, 120, 40}, "Skill 1", mouse_x, mouse_y, mouse_clicked))
                clicked_cmd = 1;
            if (DrawButton(renderer, font, btn_tex, (SDL_Rect){180 + ox, 600 + oy, 120, 40}, "Skill 2", mouse_x, mouse_y, mouse_clicked))
                clicked_cmd = 2;
            if (DrawButton(renderer, font, btn_tex, (SDL_Rect){310 + ox, 600 + oy, 120, 40}, "Skill 3", mouse_x, mouse_y, mouse_clicked))
                clicked_cmd = 3;
            if (DrawButton(renderer, font, btn_tex, (SDL_Rect){440 + ox, 600 + oy, 120, 40}, "Skill 4", mouse_x, mouse_y, mouse_clicked))
                clicked_cmd = 4;
            if (DrawButton(renderer, font, btn_tex, (SDL_Rect){570 + ox, 600 + oy, 120, 40}, "Pass", mouse_x, mouse_y, mouse_clicked))
                clicked_cmd = 5;
        } else if (exp_state == 7) {
            draw_text(renderer, font, 50 + ox, 560 + oy, "SELECT TARGET:", white);
            if (DrawButton(renderer, font, btn_tex, (SDL_Rect){50 + ox, 600 + oy, 120, 40}, "Target 1", mouse_x, mouse_y, mouse_clicked))
                clicked_cmd = 1;
            if (DrawButton(renderer, font, btn_tex, (SDL_Rect){180 + ox, 600 + oy, 120, 40}, "Target 2", mouse_x, mouse_y, mouse_clicked))
                clicked_cmd = 2;
            if (DrawButton(renderer, font, btn_tex, (SDL_Rect){310 + ox, 600 + oy, 120, 40}, "Target 3", mouse_x, mouse_y, mouse_clicked))
                clicked_cmd = 3;
            if (DrawButton(renderer, font, btn_tex, (SDL_Rect){440 + ox, 600 + oy, 120, 40}, "Target 4", mouse_x, mouse_y, mouse_clicked))
                clicked_cmd = 4;
            if (DrawButton(renderer, font, btn_tex, (SDL_Rect){570 + ox, 600 + oy, 120, 40}, "Cancel", mouse_x, mouse_y, mouse_clicked))
                clicked_cmd = 0;
        }
    } else if (exp_state == 10) {
        if (DrawButton(renderer, font, btn_tex, (SDL_Rect){50 + ox, 560 + oy, 220, 40}, "Proceed Deeper", mouse_x, mouse_y, mouse_clicked))
            clicked_cmd = 1;
        if (DrawButton(renderer, font, btn_tex, (SDL_Rect){290 + ox, 560 + oy, 220, 40}, "Flee to Surface", mouse_x, mouse_y, mouse_clicked))
            clicked_cmd = 2;
    }

    return clicked_cmd;
}

int render_sdl_game_over(SDL_Renderer* renderer, TTF_Font* font, SDL_Texture* bg_tex, SDL_Texture* btn_tex, int mouse_x, int mouse_y,
                         bool mouse_clicked) {
    SDL_RenderClear(renderer);
    SDL_RenderCopy(renderer, bg_tex, NULL, NULL);
    SDL_Color red = {255, 80, 80, 255}, white = {255, 255, 255, 255};

    draw_text(renderer, font, 450, 250, "C H A R T E R   T E R M I N A T E D", red);
    draw_text(renderer, font, 400, 320, game_over_reason, white);

    if (DrawButton(renderer, font, btn_tex, (SDL_Rect){500, 450, 250, 50}, "Accept Fate", mouse_x, mouse_y, mouse_clicked)) {
        return 99;
    }
    return -1;
}

bool DrawButton(SDL_Renderer* renderer, TTF_Font* font, SDL_Texture* tex, SDL_Rect bounds, const char* label, int mouse_x, int mouse_y,
                bool mouse_clicked) {
    bool is_hovered = (mouse_x >= bounds.x && mouse_x <= (bounds.x + bounds.w) && mouse_y >= bounds.y && mouse_y <= (bounds.y + bounds.h));

    if (is_hovered)
        SDL_SetTextureColorMod(tex, 150, 150, 150);
    else
        SDL_SetTextureColorMod(tex, 255, 255, 255);

    SDL_RenderCopy(renderer, tex, NULL, &bounds);

    SDL_Color textColor = {255, 255, 255, 255};
    draw_text(renderer, font, bounds.x + 20, bounds.y + 10, label, textColor);

    return (is_hovered && mouse_clicked);
}

int render_sdl_main_menu(SDL_Renderer* renderer, TTF_Font* font, SDL_Texture* bg_tex, SDL_Texture* btn_tex, int menu_state, char save_labels[3][128],
                         int mouse_x, int mouse_y, bool mouse_clicked) {
    SDL_RenderClear(renderer);
    SDL_RenderCopy(renderer, bg_tex, NULL, NULL);
    SDL_Color white = {255, 255, 255, 255};
    int clicked_cmd = -1;

    if (menu_state == 0) {
        draw_text(renderer, font, 500, 200, "K E N O P O R O S", white);
        if (DrawButton(renderer, font, btn_tex, (SDL_Rect){500, 300, 250, 50}, "1. Establish/Load Charter", mouse_x, mouse_y, mouse_clicked))
            clicked_cmd = 1;
        if (DrawButton(renderer, font, btn_tex, (SDL_Rect){500, 380, 250, 50}, "2. Quit", mouse_x, mouse_y, mouse_clicked)) clicked_cmd = 2;
    } else if (menu_state == 1) {
        draw_text(renderer, font, 450, 100, "Select Charter Memory Slot", white);

        for (int i = 0; i < 3; i++) {
            if (DrawButton(renderer, font, btn_tex, (SDL_Rect){400, 200 + (i * 80), 450, 50}, save_labels[i], mouse_x, mouse_y, mouse_clicked)) {
                clicked_cmd = 10 + i;
            }
        }

        if (DrawButton(renderer, font, btn_tex, (SDL_Rect){400, 480, 200, 50}, "Back", mouse_x, mouse_y, mouse_clicked)) clicked_cmd = 99;
    }
    return clicked_cmd;
}

int render_sdl_briefing(SDL_Renderer* renderer, TTF_Font* font, SDL_Texture* bg_tex, SDL_Texture* btn_tex, int mouse_x, int mouse_y,
                        bool mouse_clicked) {
    SDL_RenderClear(renderer);
    SDL_RenderCopy(renderer, bg_tex, NULL, NULL);
    SDL_Color white = {255, 255, 255, 255}, gold = {255, 215, 0, 255};

    draw_text(renderer, font, 200, 200, "I N I T I A L I Z I N G   C H A R T E R", gold);
    draw_text(renderer, font, 200, 260, "You are a middle-management proxy. The Monopolies have granted you a ship,", white);
    draw_text(renderer, font, 200, 300, "a disposable roster of mercenaries, and an impossible quota.", white);
    draw_text(renderer, font, 200, 360, "Extract salvage from the dead-space sectors and pay your Panopticon tithe", white);
    draw_text(renderer, font, 200, 400, "before the debt cycle ends, or they will liquidate your charter and your life.", white);

    if (DrawButton(renderer, font, btn_tex, (SDL_Rect){200, 500, 300, 50}, "Sign Charter", mouse_x, mouse_y, mouse_clicked)) {
        return 1;
    }
    return -1;
}

#define TEXT_CACHE_SIZE 256

typedef struct {
    char text[128];
    SDL_Color color;
    SDL_Texture* texture;
    int w, h;
    Uint32 last_used;
} TextCacheEntry;

static TextCacheEntry text_cache[TEXT_CACHE_SIZE];
static Uint32 current_frame = 0;

void clear_text_cache() {
    for (int i = 0; i < TEXT_CACHE_SIZE; i++) {
        if (text_cache[i].texture) {
            SDL_DestroyTexture(text_cache[i].texture);
            text_cache[i].texture = NULL;
        }
        text_cache[i].text[0] = '\0';
    }
}

void draw_text(SDL_Renderer* renderer, TTF_Font* font, int x, int y, const char* text, SDL_Color color) {
    if (!text || strlen(text) == 0) return;
    current_frame++;

    int oldest_idx = 0;
    Uint32 oldest_time = 0xFFFFFFFF;

    for (int i = 0; i < TEXT_CACHE_SIZE; i++) {
        if (text_cache[i].texture && strcmp(text_cache[i].text, text) == 0 && text_cache[i].color.r == color.r && text_cache[i].color.g == color.g &&
            text_cache[i].color.b == color.b) {
            text_cache[i].last_used = current_frame;
            SDL_Rect dest = {x, y, text_cache[i].w, text_cache[i].h};
            SDL_RenderCopy(renderer, text_cache[i].texture, NULL, &dest);
            return;
        }

        if (text_cache[i].last_used < oldest_time) {
            oldest_time = text_cache[i].last_used;
            oldest_idx = i;
        }
    }

    SDL_Surface* surface = TTF_RenderText_Blended(font, text, color);
    if (!surface) return;

    if (text_cache[oldest_idx].texture) {
        SDL_DestroyTexture(text_cache[oldest_idx].texture);
    }

    strncpy(text_cache[oldest_idx].text, text, 127);
    text_cache[oldest_idx].color = color;
    text_cache[oldest_idx].texture = SDL_CreateTextureFromSurface(renderer, surface);
    text_cache[oldest_idx].w = surface->w;
    text_cache[oldest_idx].h = surface->h;
    text_cache[oldest_idx].last_used = current_frame;

    SDL_Rect dest = {x, y, surface->w, surface->h};
    SDL_RenderCopy(renderer, text_cache[oldest_idx].texture, NULL, &dest);

    SDL_FreeSurface(surface);
}
