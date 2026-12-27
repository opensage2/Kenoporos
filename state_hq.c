#include "state_hq.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "audio_engine.h"
#include "cJSON.h"
#include "ecs_globals.h"
#include "ecs_loaders.h"
#include "state_nav.h"

extern int objective_fight_active;
extern int objective_haul_pending;

static int get_equity_float_cap(int eq) {
    int win_eq = (gRules.win_equity_id > 0 && gRules.win_equity_id <= loaded_equity_count) ? gRules.win_equity_id : 1;
    if (eq == win_eq) return campaign_win_shares;
    int cap = 25;
    if (eq_patent_shares && eq_patent_shares[eq] > cap) cap = eq_patent_shares[eq];
    return cap;
}

static void check_patent_toast(int eq, int old_shares) {
    if (!eq_patent_type || !eq_patent_shares || !eq_patent_name) return;
    if (eq_patent_type[eq] <= 0 || eq_patent_shares[eq] <= 0 || eq_patent_name[eq][0] == '\0') return;
    bool was_active = (old_shares >= eq_patent_shares[eq]);
    bool now_active = (eq_shares_owned[eq] >= eq_patent_shares[eq]);
    if (!was_active && now_active) {
        char toast[128];
        audio_play_sfx("patent_unlock");
        snprintf(toast, sizeof(toast), ANSI_COLOR_GREEN ">> [ PATENT ACTIVE ] %s" ANSI_COLOR_RESET, eq_patent_name[eq]);
        push_event(EVENT_SYS_MSG, -1, -1, 0, toast);
    } else if (was_active && !now_active) {
        char toast[128];
        snprintf(toast, sizeof(toast), ANSI_COLOR_RED ">> [ PATENT REVOKED ] %s" ANSI_COLOR_RESET, eq_patent_name[eq]);
        push_event(EVENT_SYS_MSG, -1, -1, 0, toast);
    }
}

static bool shift_party_block(int hero_id, int dir) {
    if (hero_id <= 0 || dir == 0) return false;

    typedef struct {
        int id;
        int size;
    } PartyBlock;

    PartyBlock blocks[MAX_COMBAT_SLOTS];
    int block_count = 0;
    int cur_idx = -1;

    for (int i = 0; i < gRules.combat_slots; i++) {
        int id = active_party[i];
        if (id == -1) continue;
        if (block_count > 0 && blocks[block_count - 1].id == id) {
            blocks[block_count - 1].size++;
        } else {
            blocks[block_count].id = id;
            blocks[block_count].size = 1;
            if (id == hero_id) cur_idx = block_count;
            block_count++;
        }
    }

    if (cur_idx == -1) return false;
    int dest_idx = cur_idx + (dir < 0 ? -1 : 1);
    if (dest_idx < 0 || dest_idx >= block_count) return false;

    PartyBlock tmp = blocks[cur_idx];
    blocks[cur_idx] = blocks[dest_idx];
    blocks[dest_idx] = tmp;

    int slot = 0;
    for (int i = 0; i < block_count; i++) {
        for (int s = 0; s < blocks[i].size && slot < gRules.combat_slots; s++) {
            active_party[slot++] = blocks[i].id;
        }
    }
    while (slot < gRules.combat_slots) {
        active_party[slot++] = -1;
    }
    return true;
}

void update_hq_logic(float dt, int cmd) {
    (void)dt;
    static int last_input_len = -1;
    static int last_hq_state = -1;

    int total_cargo = 0;
    for (int i = 1; i < MAX_ITEMS; i++) total_cargo += ship_cargo[i];
    if (current_hq_state == HQ_MAIN && total_cargo > ship_max_cargo) {
        current_hq_state = HQ_DEPOT;
        cmd = -999;
    }

    if (input_len != last_input_len) {
        last_input_len = input_len;
    }
    if ((int)current_hq_state != last_hq_state) {
        last_hq_state = current_hq_state;
    }

    if (cmd != -999) {
        switch (current_hq_state) {
            case HQ_MAIN:
                if (cmd >= 500 && cmd < 500 + mod_hq_action_count) {
                    broadcast_lua_event(mod_hq_actions[cmd - 500].lua_callback, 0);
                    break;
                }
                switch (cmd) {
                    case 1: {
                        menu_page = 0;
                        current_hq_state = HQ_TRADE;
                        break;
                    }
                    case 5: {
                        int free_slot = -1;
                        for (int i = 1; i < MAX_ENTITIES; i++) {
                            if (c_crew_active[i] == 0) {
                                free_slot = i;
                                break;
                            }
                        }
                        if (free_slot == -1) {
                            push_event(EVENT_SYS_MSG, -1, -1, 0, ">> Roster full! Dismiss an indenture before drafting.");
                            break;
                        }
                        if (loaded_class_count <= 0) {
                            push_event(EVENT_SYS_MSG, -1, -1, 0, ">> No mercenary classes loaded.");
                            break;
                        }
                        int rec_cost = get_mandate_service_mult(get_discounted_cost(gRules.recruit_cost, 9), 2);
                        if (c_credits[0] >= rec_cost) {
                            c_credits[0] -= rec_cost;
                            system_recruit_hero();
                        } else {
                            char msg[64];
                            snprintf(msg, sizeof(msg), "Insufficient credits (%d cr required).", rec_cost);
                            push_event(EVENT_SYS_MSG, -1, -1, 0, msg);
                        }
                        break;
                    }
                    case 6: {
                        bool needs_medicae = false;
                        for (int i = 1; i < MAX_ENTITIES; i++) {
                            if (c_crew_active[i] == 1 && (c_crew_health[i] > 0 || c_deaths_door[i] == 1)) {
                                if (c_crew_health[i] < get_max_hp(i) || c_crew_stress[i] > 0 || c_deaths_door[i] == 1) {
                                    needs_medicae = true;
                                    break;
                                }
                            }
                        }
                        if (!needs_medicae) {
                            push_event(EVENT_SYS_MSG, -1, -1, 0, ">> Retinue is already healthy and composed — no credits spent.");
                            break;
                        }
                        int heal_cost = get_mandate_service_mult(get_discounted_cost(gRules.roster_heal_cost, 4), 1);
                        if (c_credits[0] >= heal_cost) {
                            c_credits[0] -= heal_cost;
                            for (int i = 1; i < MAX_ENTITIES; i++) {
                                if (c_crew_active[i] == 1 && (c_crew_health[i] > 0 || c_deaths_door[i] == 1)) {
                                    c_crew_health[i] = get_max_hp(i);
                                    if (c_crew_stress[i] > 0) {
                                        c_crew_stress[i] -= 40;
                                        if (c_crew_stress[i] < 0) c_crew_stress[i] = 0;
                                    }
                                    c_deaths_door[i] = 0;
                                    recalc_hero_stats(i);
                                }
                            }
                            push_event(EVENT_SYS_MSG, -1, -1, 0, "Entire roster fully healed and stabilized.");
                        } else {
                            char msg[64];
                            snprintf(msg, sizeof(msg), "Insufficient credits (%d cr required).", heal_cost);
                            push_event(EVENT_SYS_MSG, -1, -1, 0, msg);
                        }
                        break;
                    }
                    case 7: {
                        menu_page = 0;
                        current_hq_state = HQ_DEPOT;
                        break;
                    }
                    case 8: {
                        menu_page = 0;
                        current_hq_state = HQ_OUTPOST_MAIN;
                        break;
                    }
                    case 9: {
                        menu_page = 0;
                        current_hq_state = HQ_CYBERNETICS;
                        break;
                    }
                    case 10: {
                        if (get_facility_bonus(8) > 0) {
                            menu_page = 0;
                            current_hq_state = HQ_CONFESSIONAL;
                        } else {
                            push_event(EVENT_SYS_MSG, -1, -1, 0,
                                       ANSI_COLOR_RED ">> Build a Chancery Confessional (effect_type 8) first." ANSI_COLOR_RESET);
                        }
                        break;
                    }
                    case 11: {
                        menu_page = 0;
                        current_hq_state = HQ_EXCHANGE;
                        break;
                    }
                    case 12: {
                        menu_page = 0;
                        selected_relic_id = 0;
                        selected_vault_slot = 0;
                        for (int p = 0; p < MAX_COMBAT_SLOTS; p++) {
                            if (active_party[p] != -1 && (c_crew_health[active_party[p]] > 0 || c_deaths_door[active_party[p]] == 1)) {
                                selected_vault_slot = p;
                                break;
                            }
                        }
                        current_hq_state = HQ_VAULT;
                        break;
                    }
                    case 13: {
                        menu_page = 0;
                        current_hq_state = HQ_DIPLOMACY;
                        break;
                    }
                    case 14: {
                        menu_page = 0;
                        current_hq_state = HQ_ROSTER_MAIN;
                        break;
                    }
                    case 15: {
                        bool has_living_crew = false;
                        for (int p = 0; p < MAX_COMBAT_SLOTS; p++) {
                            if (active_party[p] != -1 && (c_crew_health[active_party[p]] > 0 || c_deaths_door[active_party[p]] == 1))
                                has_living_crew = true;
                        }
                        if (!has_living_crew)
                            push_event(EVENT_SYS_MSG, -1, -1, 0, "Cannot embark without a living crew in the active squad!");
                        else {
                            menu_page = 0;
                            selected_embark_loc = 0;
                            current_hq_state = HQ_PRE_FLIGHT;
                        }
                        break;
                    }
                    case 16: {
                        menu_page = 0;
                        selected_drill_hero = 0;
                        for (int i = 1; i < MAX_ENTITIES; i++) {
                            if (c_crew_active[i] == 1 && (c_crew_health[i] > 0 || c_deaths_door[i] == 1)) {
                                selected_drill_hero = i;
                                break;
                            }
                        }
                        current_hq_state = HQ_DRILLS;
                        break;
                    }
                    case 99: {
                        bool has_living_crew = false;
                        for (int p = 0; p < MAX_COMBAT_SLOTS; p++) {
                            if (active_party[p] != -1 && (c_crew_health[active_party[p]] > 0 || c_deaths_door[active_party[p]] == 1)) {
                                has_living_crew = true;
                                break;
                            }
                        }
                        if (!has_living_crew) {
                            push_event(EVENT_SYS_MSG, -1, -1, 0,
                                       ANSI_COLOR_RED ">> Cannot initiate Charter Buyout without a living Vanguard!" ANSI_COLOR_RESET);
                            break;
                        }

                        int win_eq = (gRules.win_equity_id > 0 && gRules.win_equity_id <= loaded_equity_count) ? gRules.win_equity_id : 1;
                        if (win_eq <= 0 || win_eq > loaded_equity_count) break;
                        int control_req = (campaign_win_shares / 2) + 1;
                        if (eq_shares_owned[win_eq] < control_req) {
                            char bark[128];
                            snprintf(bark, sizeof(bark),
                                     ANSI_COLOR_RED ">> Need %d+ shares (51%%) to launch a Tender Offer, or %d for full ownership." ANSI_COLOR_RESET,
                                     control_req, campaign_win_shares);
                            push_event(EVENT_SYS_MSG, -1, -1, 0, bark);
                            break;
                        }

                        int rem_shares = campaign_win_shares - eq_shares_owned[win_eq];
                        if (rem_shares > 0) {
                            int tender_price = (eq_price[win_eq] * 120) / 100;  // +20% buyout control premium
                            int tender_cost = rem_shares * tender_price;
                            if (c_credits[0] < tender_cost) {
                                char bark[128];
                                snprintf(bark, sizeof(bark),
                                         ANSI_COLOR_RED
                                         ">> Tender Offer requires %d cr to buy out remaining %d shares (@ %d cr/sh)." ANSI_COLOR_RESET,
                                         tender_cost, rem_shares, tender_price);
                                push_event(EVENT_SYS_MSG, -1, -1, 0, bark);
                                break;
                            }
                            c_credits[0] -= tender_cost;
                            eq_shares_owned[win_eq] = campaign_win_shares;
                            recalc_all_heroes();
                            char t_bark[128];
                            snprintf(t_bark, sizeof(t_bark),
                                     ANSI_COLOR_YELLOW ">> [ TENDER OFFER ACCEPTED ] Bought out %d minority shares for %d cr!" ANSI_COLOR_RESET,
                                     rem_shares, tender_cost);
                            push_event(EVENT_SYS_MSG, -1, -1, 0, t_bark);
                        }

                        push_event(
                            EVENT_SYS_MSG, -1, -1, 0,
                            ANSI_COLOR_CYAN
                            ">> HOSTILE TAKEOVER INITIATED. The Panopticon deploys its Death-Squad to liquidate your charter." ANSI_COLOR_RESET);

                        active_quest.location_id = 1;
                        active_quest.anomaly_id = 0;
                        active_quest.mission_type = 99;
                        active_quest.difficulty_modifier = 3;
                        active_quest.distance = 1;
                        total_nodes = 1;
                        current_node = 0;
                        distance_remaining = 0;
                        grid_nodes[0] = 0;
                        is_extraction = 0;
                        boss_spawned = 1;
                        objective_fight_active = 0;
                        objective_haul_pending = 0;
                        expedition_telemetry = 0;
                        sector_escalation = 0;
                        init_mission_momentum();

                        current_state = STATE_EXPEDITION;
                        exped_state = EXPED_COMBAT_INIT;

                        break;
                    }
                }
                break;

            case HQ_OUTPOST_MAIN:
                if (cmd == 0)
                    current_hq_state = HQ_MAIN;
                else if (cmd >= 1 && cmd <= MAX_HQ_SLOTS) {
                    selected_hq_slot = cmd - 1;
                    menu_page = 0;
                    if (hq_slots_active[selected_hq_slot] == 0)
                        current_hq_state = HQ_OUTPOST_BUILD;
                    else
                        current_hq_state = HQ_OUTPOST_UPGRADE;
                }
                break;

            case HQ_OUTPOST_BUILD:
                if (cmd == 0)
                    current_hq_state = HQ_OUTPOST_MAIN;
                else if (cmd == 91 && menu_page > 0)
                    menu_page--;
                else if (cmd == 92)
                    menu_page++;
                else if (cmd > 0 && cmd <= loaded_facility_count) {
                    int f_cost_cr = fac_cost_cr[cmd][0];
                    int f_cost_iron = fac_cost_iron[cmd][0];
                    int res_id = get_facility_resource_id(cmd);
                    if (c_credits[0] >= f_cost_cr && has_item_stock(res_id, f_cost_iron)) {
                        c_credits[0] -= f_cost_cr;
                        spend_item_stock(res_id, f_cost_iron);
                        hq_slots_active[selected_hq_slot] = cmd;
                        hq_slots_level[selected_hq_slot] = 0;
                        push_event(EVENT_SYS_MSG, -1, -1, 0, "Charter signed. Facility constructed.");
                        current_hq_state = HQ_OUTPOST_MAIN;
                    } else {
                        audio_play_sfx("ui_denied");
                        push_event(EVENT_SYS_MSG, -1, -1, 0, "[ DENIED ] Insufficient capital.");
                    }
                }
                break;

            case HQ_OUTPOST_UPGRADE:
                if (cmd == 0) {
                    pending_confirm_action = 0;
                    current_hq_state = HQ_OUTPOST_MAIN;
                } else if (cmd == 1) {
                    pending_confirm_action = 0;
                    int f_id = hq_slots_active[selected_hq_slot];
                    int lvl = hq_slots_level[selected_hq_slot];
                    if (lvl + 1 < fac_max_levels[f_id]) {
                        int next_lvl = lvl + 1;
                        int res_id = get_facility_resource_id(f_id);
                        if (c_credits[0] >= fac_cost_cr[f_id][next_lvl] && has_item_stock(res_id, fac_cost_iron[f_id][next_lvl])) {
                            c_credits[0] -= fac_cost_cr[f_id][next_lvl];
                            spend_item_stock(res_id, fac_cost_iron[f_id][next_lvl]);
                            hq_slots_level[selected_hq_slot]++;
                            push_event(EVENT_SYS_MSG, -1, -1, 0, "Facility upgraded.");
                        } else {
                            audio_play_sfx("ui_denied");
                            push_event(EVENT_SYS_MSG, -1, -1, 0, "[ DENIED ] Insufficient capital.");
                        }
                    }
                    current_hq_state = HQ_OUTPOST_MAIN;
                } else if (cmd == 20) {
                    pending_confirm_action = 1;
                } else if (cmd == 2 && pending_confirm_action == 1) {
                    pending_confirm_action = 0;
                    hq_slots_active[selected_hq_slot] = 0;
                    hq_slots_level[selected_hq_slot] = 0;
                    push_event(EVENT_SYS_MSG, -1, -1, 0, "Explosives set. Space cleared.");
                    current_hq_state = HQ_OUTPOST_MAIN;
                }
                break;
            case HQ_ROSTER_MAIN:
                if (cmd == 0) {
                    pending_confirm_action = 0;
                    pending_target_entity = 0;
                    current_hq_state = HQ_MAIN;
                } else if (cmd == 91 && menu_page > 0) {
                    menu_page--;
                } else if (cmd == 92) {
                    menu_page++;
                } else if (cmd == 9) {
                    pending_confirm_action = 0;
                    pending_target_entity = 0;
                    menu_page = 0;
                    if (!roster_detail_mode && !roster_affinity_mode) {
                        roster_detail_mode = true;
                    } else if (roster_detail_mode) {
                        roster_detail_mode = false;
                        roster_affinity_mode = true;
                    } else {
                        roster_affinity_mode = false;
                    }
                } else if (cmd == 67) {
                    pending_confirm_action = 0;
                    pending_target_entity = 0;
                    for (int p = 0; p < gRules.combat_slots; p++) active_party[p] = -1;
                    push_event(EVENT_SYS_MSG, -1, -1, 0, ANSI_COLOR_YELLOW ">> Vanguard formation dissolved." ANSI_COLOR_RESET);
                } else if (cmd >= 1001 && cmd < 1000 + MAX_ENTITIES) {
                    pending_confirm_action = 0;
                    pending_target_entity = 0;
                    int id = cmd - 1000;
                    if (c_crew_active[id] == 1) {
                        int in_slot = -1;
                        for (int p = 0; p < gRules.combat_slots; p++) {
                            if (active_party[p] == id) {
                                in_slot = p;
                                break;
                            }
                        }
                        if (in_slot != -1) {
                            for (int p = 0; p < gRules.combat_slots; p++) {
                                if (active_party[p] == id) active_party[p] = -1;
                            }
                            compact_party_slots(active_party);
                            push_event(EVENT_SYS_MSG, -1, -1, 0, ">> Indenture moved to reserve barracks.");
                        } else {
                            int cls = c_crew_faction[id];
                            int req_sz = (blueprint_size_slots && cls > 0 && cls < MAX_CLASSES && blueprint_size_slots[cls] > 0)
                                             ? blueprint_size_slots[cls]
                                             : 1;
                            int empty_slot = -1;
                            for (int p = 0; p <= gRules.combat_slots - req_sz; p++) {
                                bool free_ok = true;
                                for (int k = 0; k < req_sz; k++) {
                                    if (active_party[p + k] != -1) free_ok = false;
                                }
                                if (free_ok) {
                                    empty_slot = p;
                                    break;
                                }
                            }
                            if (empty_slot != -1) {
                                for (int k = 0; k < req_sz; k++) active_party[empty_slot + k] = id;
                                push_event(EVENT_SYS_MSG, -1, -1, 0, ">> Indenture assigned to active Vanguard.");
                            } else {
                                char full_msg[128];
                                snprintf(full_msg, sizeof(full_msg),
                                         ANSI_COLOR_YELLOW ">> Vanguard full (%d/%d). Bench an active hero first." ANSI_COLOR_RESET,
                                         gRules.combat_slots, gRules.combat_slots);
                                push_event(EVENT_SYS_MSG, -1, -1, 0, full_msg);
                            }
                        }
                    }
                } else if (cmd >= 2001 && cmd < 2000 + MAX_ENTITIES) {
                    pending_confirm_action = 0;
                    pending_target_entity = 0;
                    shift_party_block(cmd - 2000, -1);
                } else if (cmd >= 3001 && cmd < 3000 + MAX_ENTITIES) {
                    pending_confirm_action = 0;
                    pending_target_entity = 0;
                    shift_party_block(cmd - 3000, 1);
                } else if (cmd >= 4001 && cmd < 4000 + MAX_ENTITIES) {
                    int id = cmd - 4000;
                    if (c_crew_active[id] == 1) {
                        if (pending_confirm_action == 2 && pending_target_entity == id) {
                            unequip_reliquary(id, 1);
                            unequip_reliquary(id, 2);
                            c_crew_active[id] = 0;
                            c_crew_health[id] = 0;
                            c_crew_stress[id] = 0;
                            for (int j = 0; j < MAX_ENTITIES; j++) {
                                c_affinity[id][j] = 0;
                                c_affinity[j][id] = 0;
                            }
                            for (int p = 0; p < gRules.combat_slots; p++) {
                                if (active_party[p] == id) active_party[p] = -1;
                            }
                            compact_party_slots(active_party);
                            pending_confirm_action = 0;
                            pending_target_entity = 0;
                            push_event(EVENT_SYS_MSG, -1, -1, 0, ANSI_COLOR_RED ">> Indenture contract terminated." ANSI_COLOR_RESET);
                        } else {
                            pending_confirm_action = 2;
                            pending_target_entity = id;
                            char warn[128];
                            snprintf(warn, sizeof(warn), ANSI_COLOR_RED ">> Press [X] again to permanently dismiss %s." ANSI_COLOR_RESET,
                                     get_hero_name(id));
                            push_event(EVENT_SYS_MSG, -1, -1, 0, warn);
                        }
                    }
                }
                break;
            case HQ_ROSTER_REORDER:
                if (cmd == 0)
                    current_hq_state = HQ_ROSTER_MAIN;
                else if (cmd >= 1 && cmd < gRules.combat_slots && active_party[cmd - 1] != -1) {
                    if (shift_party_block(active_party[cmd - 1], 1)) {
                        push_event(EVENT_SYS_MSG, -1, -1, 0, "Formation adjusted.");
                    }
                }
                break;
            case HQ_ROSTER_SWAP:
                if (cmd == 0) {
                    current_hq_state = HQ_ROSTER_MAIN;
                } else if (cmd > 0 && cmd < MAX_ENTITIES && c_crew_active[cmd] == 1) {
                    int in_slot = -1;
                    for (int i = 0; i < gRules.combat_slots; i++) {
                        if (active_party[i] == cmd) in_slot = i;
                    }

                    if (in_slot != -1) {
                        active_party[in_slot] = -1;
                        compact_party_slots(active_party);
                        push_event(EVENT_SYS_MSG, -1, -1, 0, "Indenture moved to reserve barracks.");
                    } else {
                        int empty_slot = -1;
                        for (int i = 0; i < gRules.combat_slots; i++) {
                            if (active_party[i] == -1) {
                                empty_slot = i;
                                break;
                            }
                        }

                        if (empty_slot != -1) {
                            active_party[empty_slot] = cmd;
                            push_event(EVENT_SYS_MSG, -1, -1, 0, "Mercenary joined active squad.");
                        } else {
                            active_party[0] = cmd;
                            push_event(EVENT_SYS_MSG, -1, -1, 0, "Squad full. Replaced Slot 1.");
                        }
                    }
                    current_hq_state = HQ_ROSTER_MAIN;
                }
                break;

            case HQ_VAULT:
                if (cmd == 0) {
                    current_hq_state = HQ_MAIN;
                } else if (cmd == 91 && menu_page > 0) {
                    menu_page--;
                } else if (cmd == 92) {
                    menu_page++;
                } else if (cmd == 501 || cmd == 502) {  // Next / Prev pinned hero
                    int dir = (cmd == 501) ? 1 : -1;
                    int cur_id = active_party[selected_vault_slot];
                    for (int step = 1; step <= gRules.combat_slots; step++) {
                        int nxt = (selected_vault_slot + dir * step + gRules.combat_slots) % gRules.combat_slots;
                        int nid = active_party[nxt];
                        if (nid != -1 && nid != cur_id && (c_crew_health[nid] > 0 || c_deaths_door[nid] == 1)) {
                            selected_vault_slot = nxt;
                            break;
                        }
                    }
                } else if (cmd == 503) {  // Unequip pinned hero
                    int ent_id = active_party[selected_vault_slot];
                    if (ent_id != -1) {
                        unequip_reliquary(ent_id, 1);
                        unequip_reliquary(ent_id, 2);
                    }
                } else if (cmd >= 1000 && cmd < 1000 + MAX_RELIQUARIES) {
                    int ent_id = active_party[selected_vault_slot];
                    if (ent_id != -1 && (c_crew_health[ent_id] > 0 || c_deaths_door[ent_id] == 1)) {
                        int r_slot = (c_eq_slot1[ent_id] == 0) ? 1 : ((c_eq_slot2[ent_id] == 0) ? 2 : 1);
                        equip_reliquary(ent_id, r_slot, cmd - 1000);
                    }
                }
                break;
            case HQ_PRE_FLIGHT:
                if (cmd == 0)
                    current_hq_state = HQ_MAIN;
                else if (cmd == 1) {
                    menu_page = 0;
                    selected_embark_loc = 0;
                    current_hq_state = HQ_MAIN;
                    current_state = STATE_EMBARK;
                    save_game();
                }
                break;
            case HQ_EXCHANGE: {
                if (cmd == 0) {
                    current_hq_state = HQ_MAIN;
                } else if (cmd == 91 && menu_page > 0)
                    menu_page--;
                else if (cmd == 92)
                    menu_page++;
                else if (cmd >= 1000 && cmd < 5000) {
                    int mode = cmd / 1000;
                    int eq = cmd % 1000;
                    if (eq >= 1 && eq <= loaded_equity_count && eq_price[eq] > 0) {
                        int sponsor = eq_sponsor_id[eq];
                        if (sponsor > 0 && dyn_relation[sponsor] <= -50) {
                            push_event(EVENT_SYS_MSG, -1, -1, 0, ANSI_COLOR_RED "[ EMBARGOED ] Trade denied." ANSI_COLOR_RESET);
                        } else {
                            int qty = (mode == 2 || mode == 4) ? 5 : 1;
                            int old_sh = eq_shares_owned[eq];
                            if (mode == 1 || mode == 2) {  // Buy
                                int cap = get_equity_float_cap(eq);
                                int avail = cap - eq_shares_owned[eq];
                                if (avail <= 0) {
                                    audio_play_sfx("ui_denied");
                                    push_event(EVENT_SYS_MSG, -1, -1, 0,
                                               ANSI_COLOR_YELLOW ">> [ FLOAT EXHAUSTED ] No more public shares available." ANSI_COLOR_RESET);
                                } else {
                                    if (qty > avail) qty = avail;
                                    if (c_credits[0] >= eq_price[eq] * qty) {
                                        c_credits[0] -= eq_price[eq] * qty;
                                        eq_shares_owned[eq] += qty;
                                        audio_play_sfx("trade_coins");
                                        recalc_all_heroes();
                                        check_patent_toast(eq, old_sh);
                                    } else {
                                        audio_play_sfx("ui_denied");
                                        push_event(EVENT_SYS_MSG, -1, -1, 0, ANSI_COLOR_RED ">> Insufficient treasury." ANSI_COLOR_RESET);
                                    }
                                }
                            } else {  // Sell
                                if (eq_shares_owned[eq] < qty) qty = eq_shares_owned[eq];
                                if (qty > 0) {
                                    eq_shares_owned[eq] -= qty;
                                    c_credits[0] += eq_price[eq] * qty;
                                    audio_play_sfx("trade_coins");
                                    recalc_all_heroes();
                                    check_patent_toast(eq, old_sh);
                                }
                            }
                        }
                    }
                } else if (cmd >= 1 && cmd <= loaded_equity_count) {
                    int sponsor = eq_sponsor_id[cmd];
                    if (sponsor > 0 && dyn_relation[sponsor] <= -50) {
                        push_event(EVENT_SYS_MSG, -1, -1, 0,
                                   ANSI_COLOR_RED "[ EMBARGOED ] This House has frozen your ledger. Trade denied." ANSI_COLOR_RESET);
                    } else {
                        selected_equity_id = cmd;
                        current_hq_state = HQ_EXCHANGE_TRADE;
                    }
                }
                break;
            }
            case HQ_EXCHANGE_TRADE: {
                int eq = selected_equity_id;
                if (cmd == 0 || eq <= 0 || eq > loaded_equity_count) {
                    selected_equity_id = 0;
                    current_hq_state = HQ_EXCHANGE;
                    break;
                }
                int price = eq_price[eq];
                if (price <= 0) break;

                if (cmd == 1 || cmd == 2) {
                    int qty = (cmd == 1) ? 1 : 5;
                    int cap = get_equity_float_cap(eq);
                    int avail = cap - eq_shares_owned[eq];
                    if (avail <= 0) {
                        audio_play_sfx("ui_denied");
                        push_event(EVENT_SYS_MSG, -1, -1, 0,
                                   ANSI_COLOR_YELLOW ">> [ FLOAT EXHAUSTED ] You already hold all public shares of this House." ANSI_COLOR_RESET);
                    } else {
                        if (qty > avail) qty = avail;
                        int total = price * qty;
                        if (c_credits[0] >= total) {
                            int old_sh = eq_shares_owned[eq];
                            c_credits[0] -= total;
                            eq_shares_owned[eq] += qty;
                            recalc_all_heroes();
                            char bark[128];
                            audio_play_sfx("trade_coins");
                            snprintf(bark, sizeof(bark), ANSI_COLOR_GREEN ">> [ BOURSE ] Acquired %d share(s) of [%s] for %d cr." ANSI_COLOR_RESET,
                                     qty, eq_ticker[eq], total);
                            push_event(EVENT_SYS_MSG, -1, -1, 0, bark);
                            check_patent_toast(eq, old_sh);
                        } else {
                            audio_play_sfx("ui_denied");
                            push_event(EVENT_SYS_MSG, -1, -1, 0, ANSI_COLOR_RED ">> [ DENIED ] Insufficient treasury to purchase." ANSI_COLOR_RESET);
                        }
                    }
                } else if (cmd == 3 || cmd == 4) {
                    int qty = (cmd == 3) ? 1 : 5;
                    if (eq_shares_owned[eq] < qty) qty = eq_shares_owned[eq];
                    if (qty > 0) {
                        int old_sh = eq_shares_owned[eq];
                        int proceeds = price * qty;
                        eq_shares_owned[eq] -= qty;
                        recalc_all_heroes();
                        c_credits[0] += proceeds;
                        char bark[128];
                        audio_play_sfx("trade_coins");
                        snprintf(bark, sizeof(bark), ANSI_COLOR_YELLOW ">> [ BOURSE ] Sold %d share(s) of [%s] for +%d cr." ANSI_COLOR_RESET, qty,
                                 eq_ticker[eq], proceeds);
                        push_event(EVENT_SYS_MSG, -1, -1, 0, bark);
                        check_patent_toast(eq, old_sh);
                    } else {
                        push_event(EVENT_SYS_MSG, -1, -1, 0, ">> You hold no shares of this House to sell.");
                    }
                } else if (cmd == 5 || cmd == 6) {
                    int qty = (cmd == 5) ? 1 : 5;
                    int cur_liability = 0;
                    for (int i = 1; i <= loaded_equity_count; i++) {
                        cur_liability += eq_price[i] * eq_shares_shorted[i];
                    }
                    // Total open Wind-Sales cannot exceed current treasury
                    int free_cash = c_credits[0] - cur_liability;
                    if (free_cash >= price * qty && cur_liability + (price * qty) <= free_cash) {
                        eq_shares_shorted[eq] += qty;
                        c_credits[0] += (price * qty);
                        char bark[128];
                        snprintf(
                            bark, sizeof(bark),
                            ANSI_COLOR_MAGENTA
                            ">> [ WIND-SALE ] Sold %d future share(s) of [%s] in the wind (+%d cr). 2%% carrying fee per cycle." ANSI_COLOR_RESET,
                            qty, eq_ticker[eq], price * qty);
                        push_event(EVENT_SYS_MSG, -1, -1, 0, bark);
                    } else {
                        push_event(EVENT_SYS_MSG, -1, -1, 0,
                                   ANSI_COLOR_RED ">> [ BROKER REFUSAL ] Insufficient treasury collateral for a Wind-Sale." ANSI_COLOR_RESET);
                    }
                } else if (cmd == 7 || cmd == 8) {
                    int qty = (cmd == 7) ? 1 : eq_shares_shorted[eq];
                    if (qty <= 0) {
                        push_event(EVENT_SYS_MSG, -1, -1, 0, ">> You have no open Wind-Sales to settle on this ledger.");
                    } else {
                        int cost = price * qty;
                        if (c_credits[0] >= cost) {
                            c_credits[0] -= cost;
                            eq_shares_shorted[eq] -= qty;
                            char bark[128];
                            snprintf(bark, sizeof(bark),
                                     ANSI_COLOR_CYAN ">> [ SETTLED ] Delivered %d share(s) of [%s] for %d cr to close Wind-Sale." ANSI_COLOR_RESET,
                                     qty, eq_ticker[eq], cost);
                            push_event(EVENT_SYS_MSG, -1, -1, 0, bark);
                        } else {
                            push_event(EVENT_SYS_MSG, -1, -1, 0,
                                       ANSI_COLOR_RED ">> [ DENIED ] Insufficient treasury to settle this contract." ANSI_COLOR_RESET);
                        }
                    }
                } else if (cmd == 9) {
                    if (eq_price[eq] <= 5) {
                        push_event(EVENT_SYS_MSG, -1, -1, 0,
                                   ANSI_COLOR_YELLOW ">> Stock is already at rock bottom (5 cr) — no Intel spent." ANSI_COLOR_RESET);
                    } else if (c_cargo_intel[0] > 0) {
                        c_cargo_intel[0]--;
                        int drop = (eq_price[eq] * 25) / 100;
                        if (drop < 10) drop = 10;
                        int prev = eq_price[eq];
                        eq_price[eq] -= drop;
                        if (eq_price[eq] < 5) eq_price[eq] = 5;
                        if (eq_history) record_candle(eq_history[eq], &eq_hist_count[eq], prev, eq_price[eq]);
                        int live_div = (eq_price[eq] * eq_yield[eq]) / 100;
                        if (live_div < 1 && eq_yield[eq] > 0) live_div = 1;
                        eq_div_per_share[eq] = live_div;
                        if (eq < 256 && eq_price[eq] <= 5 && eq_next_drift[eq] < 0) eq_next_drift[eq] = 0;

                        char bark[128];
                        audio_play_sfx("scandal_leak");
                        snprintf(bark, sizeof(bark),
                                 ANSI_COLOR_RED ">> [ SCANDAL LEAKED ] Damning ledgers hit the floor! [%s] crashes to %d cr!" ANSI_COLOR_RESET,
                                 eq_ticker[eq], eq_price[eq]);
                        push_event(EVENT_SYS_MSG, -1, -1, 0, bark);
                    }
                }
                break;
            }
            case HQ_DIPLOMACY:
                if (cmd == 0) {
                    current_hq_state = HQ_MAIN;
                } else if (cmd == 91 && menu_page > 0) {
                    menu_page--;
                } else if (cmd == 92) {
                    menu_page++;
                } else if (cmd >= 1 && cmd < MAX_DYNASTIES) {
                    if (dyn_merged_with[cmd] != 0) {
                        push_event(EVENT_SYS_MSG, -1, -1, 0, ">> That House has been absorbed in a Dynastic Union.");
                    } else if (dyn_relation[cmd] >= 100) {
                        push_event(EVENT_SYS_MSG, -1, -1, 0, "Relations are already at maximum.");
                    } else if (c_credits[0] >= gRules.cost_diplomacy_cr &&
                               has_item_stock(gRules.diplomacy_resource_item_id, gRules.cost_diplomacy_iron)) {
                        c_credits[0] -= gRules.cost_diplomacy_cr;
                        spend_item_stock(gRules.diplomacy_resource_item_id, gRules.cost_diplomacy_iron);
                        dyn_relation[cmd] += 20;
                        if (dyn_relation[cmd] > 100) dyn_relation[cmd] = 100;

                        for (int l = 1; l < MAX_LOCATIONS; l++) {
                            if (loc_owner_faction_id[l] == cmd && loc_threat[l] > 0) {
                                loc_threat[l] -= 15;
                                if (loc_threat[l] < 0) loc_threat[l] = 0;
                            }
                        }
                        char bark[128];
                        snprintf(bark, sizeof(bark), "Tribute delivered. %s accepts the overture (+20 Relations).", dyn_name[cmd]);
                        push_event(EVENT_SYS_MSG, -1, -1, 0, bark);
                    } else {
                        int dip_res = gRules.diplomacy_resource_item_id;
                        char deny[128];
                        if (dip_res > 0 && dip_res < MAX_ITEMS && gRules.cost_diplomacy_iron > 0) {
                            snprintf(deny, sizeof(deny), "[ DENIED ] An emissary requires a tribute of %d cr and %d %s.", gRules.cost_diplomacy_cr,
                                     gRules.cost_diplomacy_iron, item_name[dip_res]);
                        } else {
                            snprintf(deny, sizeof(deny), "[ DENIED ] An emissary requires a tribute of %d cr.", gRules.cost_diplomacy_cr);
                        }
                        push_event(EVENT_SYS_MSG, -1, -1, 0, deny);
                    }
                }
                break;
            case HQ_CYBERNETICS: {
                if (cmd == 0) {
                    current_hq_state = HQ_MAIN;
                } else if (cmd == 91 && menu_page > 0)
                    menu_page--;
                else if (cmd == 92)
                    menu_page++;
                else if (cmd >= 6000 && cmd < 6000 + MAX_ENTITIES) {
                    int id = cmd - 6000;
                    if (c_crew_active[id] == 1 && c_is_sinner[id] == 1) {
                        if (c_credits[0] >= gRules.cost_absolve) {
                            c_credits[0] -= gRules.cost_absolve;
                            c_is_sinner[id] = 0;
                            c_affliction[id] = 0;
                            c_eq_slot1_xp[id] = 0;
                            c_eq_slot2_xp[id] = 0;
                            c_perm_spd[id] += 3;
                            c_perm_dodge[id] += 15;
                            recalc_hero_stats(id);
                            push_event(
                                EVENT_SYS_MSG, -1, -1, 0,
                                ">> Sinner absolved. The electro-exorcism purged their heresy, but the trauma scorched their combat reflexes.");
                        } else {
                            char deny[128];
                            snprintf(deny, sizeof(deny), "[ DENIED ] Absolution requires %d cr.", gRules.cost_absolve);
                            push_event(EVENT_SYS_MSG, -1, -1, 0, deny);
                        }
                    }
                } else if (cmd >= 4000 && cmd < 4000 + MAX_ENTITIES) {
                    int id = cmd - 4000;
                    if (c_crew_active[id] == 1 && c_mutilation[id] > 0 && c_is_canonized[id] == 0) {
                        int m_id = c_mutilation[id];
                        int archo_g = 0;
                        for (int g = 1; g <= loaded_graft_count; g++) {
                            if (graft_target_mut[g] == m_id && graft_type[g] == 2) {
                                archo_g = g;
                                break;
                            }
                        }
                        int archo_cr = gRules.cost_graft_cr * 2;
                        if (archo_g == 0) {
                            push_event(EVENT_SYS_MSG, -1, -1, 0, "[ DENIED ] No Archotech replacement exists for this injury.");
                        } else if (c_credits[0] >= archo_cr && c_cargo_intel[0] >= 1) {
                            c_credits[0] -= archo_cr;
                            c_cargo_intel[0] -= 1;
                            apply_cybernetic_graft(id, archo_g);
                        } else {
                            char deny[128];
                            snprintf(deny, sizeof(deny), "[ DENIED ] Archotech Graft requires %d cr and 1 Intel.", archo_cr);
                            push_event(EVENT_SYS_MSG, -1, -1, 0, deny);
                        }
                    }
                } else if (cmd >= 2000 && cmd < 2000 + MAX_ENTITIES) {
                    int id = cmd - 2000;
                    if (c_crew_active[id] == 1 && c_mutilation[id] > 0 && c_is_canonized[id] == 0) {
                        if (c_credits[0] >= gRules.cost_canonize) {
                            c_credits[0] -= gRules.cost_canonize;
                            c_is_canonized[id] = 1;
                            int m_id = c_mutilation[id];
                            char bark[128];
                            snprintf(bark, sizeof(bark), ANSI_COLOR_YELLOW ">> [ CANONIZED ] %s's %s is consecrated as [%s]!" ANSI_COLOR_RESET,
                                     get_hero_name(id), mut_name[m_id], mut_canon_name[m_id]);
                            push_event(EVENT_SYS_MSG, -1, -1, 0, bark);
                        } else {
                            char deny[128];
                            snprintf(deny, sizeof(deny), "[ DENIED ] Canonization requires a %d cr Chancery tithe.", gRules.cost_canonize);
                            push_event(EVENT_SYS_MSG, -1, -1, 0, deny);
                        }
                    }
                } else if (cmd > 0 && cmd < MAX_ENTITIES && c_crew_active[cmd] == 1) {
                    if (c_mutilation[cmd] == 0 && c_is_sinner[cmd] == 0) {
                        char deny[128];
                        snprintf(deny, sizeof(deny), "[ DENIED ] Subject possesses no ruined anatomy to amputate.");
                        push_event(EVENT_SYS_MSG, -1, -1, 0, deny);
                    } else if (c_mutilation[cmd] > 0 && c_is_canonized[cmd] == 0 && c_credits[0] >= gRules.cost_graft_cr &&
                               has_item_stock(gRules.graft_resource_item_id, gRules.cost_graft_iron)) {
                        int m_id = c_mutilation[cmd];
                        int graft = 0;
                        for (int g = 1; g <= loaded_graft_count; g++) {
                            if (graft_target_mut[g] == m_id && graft_type[g] == 1) {
                                graft = g;
                                break;
                            }
                        }
                        if (graft == 0 && loaded_graft_count >= 1) graft = 1;
                        if (graft == 0) {
                            push_event(EVENT_SYS_MSG, -1, -1, 0, "[ DENIED ] No prosthetic graft blueprint available.");
                        } else {
                            c_credits[0] -= gRules.cost_graft_cr;
                            spend_item_stock(gRules.graft_resource_item_id, gRules.cost_graft_iron);
                            apply_cybernetic_graft(cmd, graft);
                        }
                    } else {
                        push_event(EVENT_SYS_MSG, -1, -1, 0, "[ DENIED ] Insufficient funds or invalid patient status.");
                    }
                }
                break;
            }
            case HQ_CONFESSIONAL: {
                int conf_tier = get_facility_bonus(8);
                if (cmd == 0) {
                    current_hq_state = HQ_MAIN;
                } else if (cmd == 91 && menu_page > 0) {
                    menu_page--;
                } else if (cmd == 92) {
                    menu_page++;
                } else if (cmd >= 2000 && cmd < 2000 + MAX_ENTITIES) {
                    // Indoctrinates / Rerolls Positive Quirk
                    int id = cmd - 2000;
                    if (conf_tier < 2) {
                        push_event(EVENT_SYS_MSG, -1, -1, 0,
                                   ANSI_COLOR_RED ">> Upgrade the Confessional to Level 2 to indoctrinate traits." ANSI_COLOR_RESET);
                    } else if (c_crew_active[id] == 1 && loaded_pos_quirk_count > 0) {
                        if (c_credits[0] >= gRules.quirk_roll_cost) {
                            c_credits[0] -= gRules.quirk_roll_cost;
                            int old_q = c_crew_quirk_pos[id];
                            int new_q = 1 + (rand() % loaded_pos_quirk_count);
                            if (loaded_pos_quirk_count > 1 && new_q == old_q) {
                                new_q = (new_q % loaded_pos_quirk_count) + 1;
                            }
                            c_crew_quirk_pos[id] = new_q;
                            recalc_hero_stats(id);
                            int m_hp = get_max_hp(id);
                            if (c_crew_health[id] > m_hp) c_crew_health[id] = m_hp;

                            char bark[128];
                            snprintf(bark, sizeof(bark), ANSI_COLOR_CYAN ">> [ INDOCTRINATED ] %s conditioned with [%s]!" ANSI_COLOR_RESET,
                                     get_hero_name(id), quirk_pos_name[new_q]);
                            push_event(EVENT_SYS_MSG, -1, -1, 0, bark);
                            broadcast_lua_event("on_confessional_treat", id);
                        } else {
                            push_event(EVENT_SYS_MSG, -1, -1, 0, "[ DENIED ] Insufficient treasury for indoctrination.");
                        }
                    }
                } else if (cmd > 0 && cmd < MAX_ENTITIES && c_crew_active[cmd] == 1) {
                    // Purges Negative Quirk
                    if (c_crew_quirk_neg[cmd] == 0) {
                        push_event(EVENT_SYS_MSG, -1, -1, 0, ">> Subject carries no negative traits to purge.");
                    } else if (c_credits[0] >= gRules.quirk_purge_cost) {
                        c_credits[0] -= gRules.quirk_purge_cost;
                        int old_q = c_crew_quirk_neg[cmd];
                        c_crew_quirk_neg[cmd] = 0;

                        char bark[128];
                        snprintf(bark, sizeof(bark), ANSI_COLOR_GREEN ">> [ PURGED ] %s's [%s] was excised in the Confessional." ANSI_COLOR_RESET,
                                 get_hero_name(cmd), quirk_neg_name[old_q]);
                        push_event(EVENT_SYS_MSG, -1, -1, 0, bark);
                        broadcast_lua_event("on_confessional_treat", cmd);
                    } else {
                        push_event(EVENT_SYS_MSG, -1, -1, 0, "[ DENIED ] Insufficient treasury to purge trait.");
                    }
                }
                break;
            }
            case HQ_TRADE: {
                if (cmd == 0) {
                    current_hq_state = HQ_MAIN;
                } else if (cmd >= 1000 && cmd < 5000) {
                    int mode = cmd / 1000;
                    int item = cmd % 1000;
                    if (item >= 1 && item < MAX_ITEMS) {
                        int live_p = (item_market_price && item_market_price[item] > 0) ? item_market_price[item] : item_base_price[item];
                        int buy_p = (live_p * gRules.trade_buy_pct) / 100;
                        int sell_p = (live_p * gRules.trade_sell_pct) / 100;
                        int qty = (mode == 2 || mode == 4) ? 10 : 1;
                        if (mode == 1 || mode == 2) {
                            if (buy_p > 0 && qty > c_credits[0] / buy_p) qty = c_credits[0] / buy_p;
                            if (qty > 0 && buy_p > 0) {
                                hq_cargo[item] += qty;
                                c_credits[0] -= qty * buy_p;
                                audio_play_sfx("trade_coins");
                            }
                        } else if (sell_p > 0) {
                            if (hq_cargo[item] > 0 || ship_cargo[item] > 0) audio_play_sfx("trade_coins");
                            for (int s = 0; s < qty; s++) {
                                if (hq_cargo[item] > 0) {
                                    hq_cargo[item]--;
                                    c_credits[0] += sell_p;
                                } else if (ship_cargo[item] > 0) {
                                    ship_cargo[item]--;
                                    c_credits[0] += sell_p;
                                } else
                                    break;
                            }
                        }
                    }
                } else if (cmd == 91 && menu_page > 0) {
                    menu_page--;
                } else if (cmd == 92) {
                    menu_page++;
                } else if (cmd >= 1 && cmd < MAX_ITEMS) {
                    pending_transfer_item = cmd;
                    current_hq_state = HQ_TRADE_TRANSFER;
                } else if (cmd != -999) {
                    push_event(EVENT_SYS_MSG, -1, -1, 0, "Invalid selection.");
                }
                break;
            }
            case HQ_TRADE_TRANSFER: {
                if (cmd == 0) {
                    current_hq_state = HQ_TRADE;
                    pending_transfer_item = 0;
                } else if (cmd != -999) {
                    int amt = cmd;
                    int item = pending_transfer_item;
                    int live_p = (item_market_price && item_market_price[item] > 0) ? item_market_price[item] : item_base_price[item];
                    int buy_p = (live_p * gRules.trade_buy_pct) / 100;
                    int sell_p = (live_p * gRules.trade_sell_pct) / 100;

                    if (amt > 0) {
                        if (buy_p > 0) {
                            if (amt > c_credits[0] / buy_p) amt = c_credits[0] / buy_p;
                        } else {
                            amt = 0;
                        }
                        if (amt > 0 && buy_p > 0) {
                            hq_cargo[item] += amt;
                            c_credits[0] -= amt * buy_p;
                            audio_play_sfx("trade_coins");
                        }
                    } else if (amt < 0 && sell_p > 0) {
                        if (hq_cargo[item] > 0 || ship_cargo[item] > 0) audio_play_sfx("trade_coins");
                        int s_amt = -amt;
                        for (int i = 0; i < s_amt; i++) {
                            if (hq_cargo[item] > 0) {
                                hq_cargo[item]--;
                                c_credits[0] += sell_p;
                            } else if (ship_cargo[item] > 0) {
                                ship_cargo[item]--;
                                c_credits[0] += sell_p;
                            } else
                                break;
                        }
                    }
                }
                break;
            }

            case HQ_ROSTER_DISMISS:
                if (cmd == 0) {
                    pending_confirm_action = 0;
                    pending_target_entity = 0;
                    current_hq_state = HQ_ROSTER_MAIN;
                } else if (cmd == 999 && pending_confirm_action == 2) {
                    int cmd_id = pending_target_entity;
                    if (cmd_id > 0 && cmd_id < MAX_ENTITIES && c_crew_active[cmd_id] == 1) {
                        unequip_reliquary(cmd_id, 1);
                        unequip_reliquary(cmd_id, 2);
                        c_crew_active[cmd_id] = 0;
                        c_crew_health[cmd_id] = 0;
                        for (int j = 0; j < MAX_ENTITIES; j++) {
                            c_affinity[cmd_id][j] = 0;
                            c_affinity[j][cmd_id] = 0;
                        }
                        for (int p = 0; p < MAX_COMBAT_SLOTS; p++)
                            if (active_party[p] == cmd_id) active_party[p] = -1;
                        compact_party_slots(active_party);
                        push_event(EVENT_SYS_MSG, -1, -1, 0, "Mercenary contract terminated.");
                    }
                    pending_confirm_action = 0;
                    pending_target_entity = 0;
                    current_hq_state = HQ_ROSTER_MAIN;
                } else if (cmd > 0 && cmd < MAX_ENTITIES && c_crew_active[cmd] == 1) {
                    pending_target_entity = cmd;
                    pending_confirm_action = 2;
                }
                break;
            case HQ_CARGO_OVERFLOW:
            case HQ_DEPOT: {
                if (cmd == 0) {
                    int current_cargo = 0;
                    for (int i = 1; i < MAX_ITEMS; i++) current_cargo += ship_cargo[i];
                    if (current_cargo > ship_max_cargo) {
                        push_event(EVENT_SYS_MSG, -1, -1, 0, "Ship over mass limit! Offload cargo to the depot first.");
                    } else {
                        current_hq_state = HQ_MAIN;
                    }
                } else if (cmd == 77) {  // Memorize Manifest
                    cJSON* man = cJSON_CreateArray();
                    for (int i = 0; i < MAX_ITEMS; i++) cJSON_AddItemToArray(man, cJSON_CreateNumber(ship_cargo[i]));
                    char* out = cJSON_Print(man);
                    char path[256];
                    get_opensage_path(path, sizeof(path), "Kenoporos", "manifest.json");
                    FILE* fp = fopen(path, "w");
                    if (fp) {
                        fputs(out, fp);
                        fclose(fp);
                    }
                    free(out);
                    cJSON_Delete(man);
                    push_event(EVENT_SYS_MSG, -1, -1, 0, ANSI_COLOR_CYAN ">> Standard Issue Manifest memorized." ANSI_COLOR_RESET);
                } else if (cmd == 76) {  // Load Manifest
                    char path[256];
                    get_opensage_path(path, sizeof(path), "Kenoporos", "manifest.json");
                    char* buffer = read_file_to_buffer(path);
                    if (buffer) {
                        cJSON* man = cJSON_Parse(buffer);
                        if (man && cJSON_IsArray(man)) {
                            int current_cargo = 0;
                            for (int i = 1; i < MAX_ITEMS; i++) current_cargo += ship_cargo[i];

                            // Pass 1: unload excess items first to free hold space
                            for (int i = 1; i < MAX_ITEMS; i++) {
                                cJSON* item_node = cJSON_GetArrayItem(man, i);
                                if (item_node && cJSON_IsNumber(item_node)) {
                                    int diff = item_node->valueint - ship_cargo[i];
                                    if (diff < 0) {
                                        int excess = -diff;
                                        if (excess > ship_cargo[i]) excess = ship_cargo[i];
                                        if (excess > 0) {
                                            ship_cargo[i] -= excess;
                                            hq_cargo[i] += excess;
                                            current_cargo -= excess;
                                        }
                                    }
                                }
                            }
                            // Pass 2: load requested items into freed hold space
                            for (int i = 1; i < MAX_ITEMS; i++) {
                                cJSON* item_node = cJSON_GetArrayItem(man, i);
                                if (item_node && cJSON_IsNumber(item_node)) {
                                    int diff = item_node->valueint - ship_cargo[i];
                                    if (diff > 0) {
                                        int space = ship_max_cargo - current_cargo;
                                        if (space < 0) space = 0;
                                        if (diff > hq_cargo[i]) diff = hq_cargo[i];
                                        if (diff > space) diff = space;
                                        if (diff > 0) {
                                            ship_cargo[i] += diff;
                                            hq_cargo[i] -= diff;
                                            current_cargo += diff;
                                        }
                                    }
                                }
                            }
                            push_event(EVENT_SYS_MSG, -1, -1, 0, ANSI_COLOR_GREEN ">> Standard Issue Manifest fulfilled." ANSI_COLOR_RESET);
                        }
                        free(buffer);
                        if (man) cJSON_Delete(man);
                    } else {
                        push_event(EVENT_SYS_MSG, -1, -1, 0, ">> No saved manifest found. Press 'M' to memorize one first.");
                    }
                } else if (cmd >= 1000 && cmd < 5000) {
                    int mode = cmd / 1000;
                    int item = cmd % 1000;
                    if (item >= 1 && item < MAX_ITEMS) {
                        int qty = (mode == 2 || mode == 4) ? 10 : 1;
                        if (mode == 1 || mode == 2) {
                            if (qty > ship_cargo[item]) qty = ship_cargo[item];
                            ship_cargo[item] -= qty;
                            hq_cargo[item] += qty;
                        } else {
                            int cur_c = 0;
                            for (int ci = 1; ci < MAX_ITEMS; ci++) cur_c += ship_cargo[ci];
                            int space = ship_max_cargo - cur_c;
                            if (space < 0) space = 0;
                            if (qty > hq_cargo[item]) qty = hq_cargo[item];
                            if (qty > space) qty = space;
                            hq_cargo[item] -= qty;
                            ship_cargo[item] += qty;
                        }
                    }
                } else if (cmd == 91 && menu_page > 0) {
                    menu_page--;
                } else if (cmd == 92) {
                    menu_page++;
                } else if (cmd >= 1 && cmd < MAX_ITEMS) {
                    pending_transfer_item = cmd;
                    current_hq_state = HQ_DEPOT_TRANSFER;
                } else if (cmd != -999) {
                    push_event(EVENT_SYS_MSG, -1, -1, 0, "Invalid selection.");
                }
                break;
            }
            case HQ_DEPOT_TRANSFER: {
                if (cmd == 0) {
                    int current_cargo = 0;
                    for (int i = 1; i < MAX_ITEMS; i++) current_cargo += ship_cargo[i];
                    current_hq_state = (current_cargo > ship_max_cargo) ? HQ_CARGO_OVERFLOW : HQ_DEPOT;
                    pending_transfer_item = 0;
                } else if (cmd != -999) {
                    int amt = cmd;
                    if (amt > 0) {  // Ship to Depot
                        if (amt > ship_cargo[pending_transfer_item]) amt = ship_cargo[pending_transfer_item];
                        if (amt > 0) {
                            ship_cargo[pending_transfer_item] -= amt;
                            hq_cargo[pending_transfer_item] += amt;
                        }
                    } else if (amt < 0) {  // Depot to Ship
                        int cur_c = 0;
                        for (int ci = 1; ci < MAX_ITEMS; ci++) cur_c += ship_cargo[ci];
                        int space = ship_max_cargo - cur_c;
                        if (space < 0) space = 0;
                        int take_amt = -amt;
                        if (take_amt > hq_cargo[pending_transfer_item]) take_amt = hq_cargo[pending_transfer_item];
                        if (take_amt > space) take_amt = space;
                        if (take_amt > 0) {
                            hq_cargo[pending_transfer_item] -= take_amt;
                            ship_cargo[pending_transfer_item] += take_amt;
                        }
                    }
                }
                break;
            }
            case HQ_DRILLS: {
                if (cmd == 0) {
                    current_hq_state = HQ_MAIN;
                } else if (cmd == 91 && menu_page > 0) {
                    menu_page--;
                } else if (cmd == 92) {
                    menu_page++;
                } else if (cmd == 501 || cmd == 502) {
                    int ids[MAX_ENTITIES], cnt = 0, cur = 0;
                    for (int i = 1; i < MAX_ENTITIES; i++) {
                        if (c_crew_active[i] == 1 && (c_crew_health[i] > 0 || c_deaths_door[i] == 1)) {
                            if (i == selected_drill_hero) cur = cnt;
                            ids[cnt++] = i;
                        }
                    }
                    if (cnt > 0) {
                        int dir = (cmd == 501) ? 1 : -1;
                        selected_drill_hero = ids[(cur + dir + cnt) % cnt];
                    }
                } else if (selected_drill_hero == 0 && cmd > 0 && cmd < MAX_ENTITIES && c_crew_active[cmd] == 1) {
                    selected_drill_hero = cmd;
                } else if (selected_drill_hero != 0 && cmd > 0 && cmd < MAX_DRILLS && strlen(drill_name[cmd]) > 0) {
                    int id = selected_drill_hero;
                    if (c_drill_count[id] >= gRules.max_drills_per_hero) {
                        char max_bark[128];
                        snprintf(max_bark, sizeof(max_bark),
                                 ANSI_COLOR_RED ">> Indenture has reached maximum discipline (%d/%d Drills)." ANSI_COLOR_RESET,
                                 gRules.max_drills_per_hero, gRules.max_drills_per_hero);
                        push_event(EVENT_SYS_MSG, -1, -1, 0, max_bark);
                    } else if (cmd >= 53) {
                        push_event(EVENT_SYS_MSG, -1, -1, 0, ANSI_COLOR_RED ">> Drill ID exceeds engine bitmask limit (max 52)." ANSI_COLOR_RESET);
                    } else if (c_drill_mask[id] & (1ULL << cmd)) {
                        push_event(EVENT_SYS_MSG, -1, -1, 0, ANSI_COLOR_YELLOW ">> Already drilled in this doctrine." ANSI_COLOR_RESET);
                    } else if (drill_req_id && drill_req_id[cmd] > 0 && drill_req_id[cmd] < MAX_DRILLS && drill_req_id[cmd] < 53 &&
                               !(c_drill_mask[id] & (1ULL << drill_req_id[cmd]))) {
                        char req_bark[128];
                        snprintf(req_bark, sizeof(req_bark), ANSI_COLOR_RED ">> Guildmasters refuse. Master [%s] first." ANSI_COLOR_RESET,
                                 drill_name[drill_req_id[cmd]]);
                        push_event(EVENT_SYS_MSG, -1, -1, 0, req_bark);
                    } else if (c_credits[0] >= drill_cost_cr[cmd] && c_cargo_intel[0] >= drill_cost_intel[cmd]) {
                        c_credits[0] -= drill_cost_cr[cmd];
                        c_cargo_intel[0] -= drill_cost_intel[cmd];
                        c_drill_mask[id] |= (1ULL << cmd);
                        c_drill_count[id]++;
                        c_perm_hp[id] += drill_hp[cmd];
                        c_crew_health[id] += drill_hp[cmd];
                        if (c_deaths_door[id] == 1 && c_crew_health[id] > 0) c_deaths_door[id] = 0;
                        c_min_dmg[id] += drill_dmg[cmd];
                        c_max_dmg[id] += drill_dmg[cmd];
                        c_perm_acc[id] += drill_acc[cmd];
                        c_perm_crit[id] += drill_crit[cmd];
                        c_perm_dodge[id] += drill_dodge[cmd];
                        c_perm_spd[id] += drill_spd[cmd];
                        recalc_hero_stats(id);
                        char bark[128];
                        audio_play_sfx("patent_unlock");
                        snprintf(bark, sizeof(bark), ANSI_COLOR_CYAN ">> [ DRILLED ] %s mastered [%s]!" ANSI_COLOR_RESET, get_hero_name(id),
                                 drill_name[cmd]);
                        push_event(EVENT_SYS_MSG, -1, -1, 0, bark);
                    } else {
                        push_event(EVENT_SYS_MSG, -1, -1, 0,
                                   ANSI_COLOR_RED ">> Insufficient Credits or Intel for this Guild Drill." ANSI_COLOR_RESET);
                        audio_play_sfx("ui_denied");
                    }
                }
                break;
            }
            case HQ_MOD_MODAL:
                if (cmd == 0) {
                    current_hq_state = HQ_MAIN;
                } else if (cmd >= 1 && cmd <= gModModal.option_count) {
                    char cb[64];
                    snprintf(cb, sizeof(cb), "%s", gModModal.lua_callback);
                    current_hq_state = HQ_MAIN;
                    if (cb[0] != '\0') broadcast_lua_event(cb, cmd);
                }
                break;
            default:
                break;
        }
        save_game();
    }
}

int get_mandate_item_mult(int base_val, int item_id) {
    int val = base_val;
    if (!active_mandate_timers || item_id <= 0) return val;
    for (int i = 0; i < MAX_MANDATES; i++) {
        if (active_mandate_timers[i] <= 0) continue;
        if (item_id == 1 && mand_iron_mult && mand_iron_mult[i] > 0) val = (val * mand_iron_mult[i]) / 100;
        if (item_id == 2 && mand_fuel_mult && mand_fuel_mult[i] > 0) val = (val * mand_fuel_mult[i]) / 100;
        if (item_id == 3 && mand_salvage_mult && mand_salvage_mult[i] > 0) val = (val * mand_salvage_mult[i]) / 100;
        if (mand_item_mult_count && mand_item_mult_id && mand_item_mult_val) {
            for (int k = 0; k < mand_item_mult_count[i]; k++) {
                if (mand_item_mult_id[i][k] == item_id && mand_item_mult_val[i][k] > 0) {
                    val = (val * mand_item_mult_val[i][k]) / 100;
                }
            }
        }
    }
    return (val < 1 && base_val > 0) ? 1 : val;
}

int get_mandate_service_mult(int base_val, int service_type) {
    int val = base_val;
    if (!active_mandate_timers) return val;
    for (int i = 0; i < MAX_MANDATES; i++) {
        if (active_mandate_timers[i] <= 0) continue;
        int mult = 100;
        if (service_type == 1 && mand_heal_mult)
            mult = mand_heal_mult[i];
        else if (service_type == 2 && mand_recruit_mult)
            mult = mand_recruit_mult[i];
        if (mult > 0) val = (val * mult) / 100;
    }
    return (val < 1 && base_val > 0) ? 1 : val;
}

int get_stacked_mult(int base_val, int mult_type) {
    if (mult_type == 4) return get_mandate_service_mult(base_val, 1);
    return get_mandate_item_mult(base_val, mult_type);
}

void system_market_tick() {
    for (int i = 1; i < MAX_ITEMS; i++) {
        if (!item_name || item_name[i][0] == '\0' || item_base_price[i] <= 0) continue;
        int old_p = (item_market_price[i] > 0) ? item_market_price[i] : item_base_price[i];
        int base_p = item_base_price[i];

        int pull = (base_p - old_p) / 5;
        int noise = (base_p * ((rand() % 25) - 12)) / 100;
        int next_p = old_p + pull + noise;
        next_p = get_mandate_item_mult(next_p, i);

        int min_p = base_p / 2;
        if (min_p < 5) min_p = 5;
        int max_p = base_p * 2;
        if (next_p < min_p) next_p = min_p;
        if (next_p > max_p) next_p = max_p;

        item_market_price[i] = next_p;
        if (item_history) record_candle(item_history[i], &item_hist_count[i], old_p, next_p);
    }

    if (MAX_ITEMS > 1) {
        int old_iron = market_iron_price;
        market_iron_price = item_market_price[1];
        char bark[128];
        if (market_iron_price >= old_iron) {
            snprintf(bark, sizeof(bark), ANSI_COLOR_CYAN ">> [ MARKET TICK ] Commodity markets shift. %s trades at %d cr." ANSI_COLOR_RESET,
                     item_name[1], market_iron_price);
        } else {
            snprintf(bark, sizeof(bark), ANSI_COLOR_CYAN ">> [ MARKET TICK ] Commodity markets soften. %s trades at %d cr." ANSI_COLOR_RESET,
                     item_name[1], market_iron_price);
        }
        push_event(EVENT_SYS_MSG, -1, -1, 0, bark);
    }
}

void cycle_orbital_mandates() {
    if (!active_mandate_timers) return;
    for (int i = 0; i < MAX_MANDATES; i++) {
        if (active_mandate_timers[i] > 0) {
            if (mand_lua_hook && mand_lua_hook[i][0] != '\0') {
                broadcast_lua_event(mand_lua_hook[i], active_mandate_timers[i]);
            }
            active_mandate_timers[i]--;
            if (active_mandate_timers[i] == 0) {
                char bark[128];
                snprintf(bark, sizeof(bark), ANSI_COLOR_YELLOW ">> %s Expired: %s" ANSI_COLOR_RESET, gRules.mandate_label, mand_name[i]);
                push_event(EVENT_SYS_MSG, -1, -1, 0, bark);
            }
        }
    }
}

void system_recruit_hero() {
    int id = -1;
    for (int i = 1; i < MAX_ENTITIES; i++) {
        if (c_crew_active[i] == 0) {
            id = i;
            break;
        }
    }
    if (id == -1) {
        push_event(EVENT_SYS_MSG, -1, -1, 0, ">> Roster full! Cannot recruit.");
        return;
    }
    clear_entity_slot(id);
    for (int j = 0; j < MAX_ENTITIES; j++) {
        c_affinity[id][j] = 0;
        c_affinity[j][id] = 0;
    }
    for (int p = 0; p < MAX_COMBAT_SLOTS; p++) {
        if (active_party[p] == id) active_party[p] = -1;
    }
    if (loaded_class_count <= 0) {
        push_event(EVENT_SYS_MSG, -1, -1, 0, ">> No mercenary classes loaded.");
        return;
    }
    int active_count = 0;
    for (int i = 1; i < MAX_ENTITIES; i++) {
        if (c_crew_active[i] == 1) active_count++;
    }

    int class_id = 1 + (rand() % loaded_class_count);
    if (gRules.tutorial_enabled && runs_completed == 0 && active_count < gRules.starter_class_count) {
        int desired = gRules.starter_classes[active_count];
        if (desired > 0 && desired <= loaded_class_count) {
            class_id = desired;
        }
    }

    c_crew_active[id] = 1;
    c_crew_faction[id] = class_id;
    c_crew_health[id] = blueprint_hp[class_id];
    c_crew_stress[id] = 0;
    c_spd[id] = blueprint_spd[class_id];
    c_acc[id] = blueprint_acc[class_id];
    c_dodge[id] = blueprint_dodge[class_id];
    c_crit[id] = blueprint_crit[class_id];
    c_min_dmg[id] = blueprint_min_dmg[class_id];
    c_max_dmg[id] = blueprint_max_dmg[class_id];
    c_deaths_door[id] = 0;
    c_db_resist[id] = blueprint_db_resist[class_id];
    c_res_breach[id] = blueprint_res_breach[class_id];
    c_res_plasma[id] = blueprint_res_plasma[class_id];
    c_res_stun[id] = blueprint_res_stun[class_id];
    c_res_move[id] = blueprint_res_move[class_id];

    c_res_bleed[id] = blueprint_res_bleed[class_id];
    c_res_blight[id] = blueprint_res_blight[class_id];
    c_res_debuff[id] = blueprint_res_debuff[class_id];
    c_virtue_chance[id] = 25;

    int is_scion = (rand() % 100) < 20;
    int d_id = 0;
    c_temp_acc[id] = 0;
    c_temp_dodge[id] = 0;
    c_perm_spd[id] = 0;
    c_perm_acc[id] = 0;
    c_perm_dodge[id] = 0;

    c_perm_crit[id] = 0;
    c_perm_hp[id] = 0;
    c_drill_mask[id] = 0;
    c_drill_count[id] = 0;

    if (is_scion && MAX_DYNASTIES > 1) {
        int dpool[128], dcnt = 0;
        for (int d = 1; d < MAX_DYNASTIES && dcnt < 128; d++) {
            if (dyn_name[d][0] != '\0' && (!dyn_merged_with || dyn_merged_with[d] == 0)) {
                dpool[dcnt++] = d;
            }
        }
        if (dcnt > 0) {
            d_id = dpool[rand() % dcnt];
            c_crew_dynasty[id] = d_id;
            c_crew_health[id] += 5;
        } else {
            c_crew_dynasty[id] = 0;
        }
    } else {
        c_crew_dynasty[id] = 0;
    }
    generate_indenture_name(id);
    recalc_hero_stats(id);
    c_crew_health[id] = get_max_hp(id);
    for (int i = 0; i < gRules.skills_per_unit; i++) {
        c_skills[id][i] = blueprint_skills[class_id][i];
    }

    bool assigned = false;
    int required_size = (blueprint_size_slots && blueprint_size_slots[class_id] > 0) ? blueprint_size_slots[class_id] : 1;

    for (int i = 0; i <= gRules.combat_slots - required_size; i++) {
        bool slots_free = true;
        for (int s = 0; s < required_size; s++) {
            if (active_party[i + s] != -1) slots_free = false;
        }

        if (slots_free) {
            for (int s = 0; s < required_size; s++) {
                active_party[i + s] = id;
            }
            assigned = true;
            break;
        }
    }

    char bark[128];
    if (d_id > 0) {
        snprintf(bark, sizeof(bark), ">> [ SCION RECRUITED ] %s joins! (+5 HP, +5 ACC)", get_hero_name(id));
    } else {
        snprintf(bark, sizeof(bark), ">> Recruited %s with %d Max HP.", get_hero_name(id), blueprint_hp[class_id]);
    }
    push_event(EVENT_SYS_MSG, -1, -1, 0, bark);

    if (assigned)
        push_event(EVENT_SYS_MSG, -1, -1, 0, ">> Assigned to active expedition party.");
    else
        push_event(EVENT_SYS_MSG, -1, -1, 0, ">> Expedition party is full. Sent to reserve roster.");
    broadcast_lua_event("on_recruit", id);
}

void unequip_reliquary(int entity_id, int slot_num) {
    int req_id = (slot_num == 1) ? c_eq_slot1[entity_id] : c_eq_slot2[entity_id];
    if (req_id == 0) return;

    inventory_reliquaries[req_id]++;
    if (slot_num == 1) {
        c_eq_slot1[entity_id] = 0;
        c_eq_slot1_xp[entity_id] = 0;
    }
    if (slot_num == 2) {
        c_eq_slot2[entity_id] = 0;
        c_eq_slot2_xp[entity_id] = 0;
    }
    recalc_hero_stats(entity_id);
    char bark[128];
    snprintf(bark, sizeof(bark), ">> Removed [%s] from %s. Its memories fade into the void.", req_name[req_id], get_hero_name(entity_id));
    push_event(EVENT_SYS_MSG, -1, -1, 0, bark);
}

void equip_reliquary(int entity_id, int slot_num, int req_id) {
    if (inventory_reliquaries[req_id] <= 0) {
        push_event(EVENT_SYS_MSG, -1, -1, 0, ">> You do not possess this Relic in the vault.");
        return;
    }
    int other_id = (slot_num == 1) ? c_eq_slot2[entity_id] : c_eq_slot1[entity_id];
    if (other_id != 0) {
        int r_new = req_rarity[req_id];
        int r_old = req_rarity[other_id];
        if ((r_new == 4 && r_old == 5) || (r_new == 5 && r_old == 4)) {
            push_event(EVENT_SYS_MSG, -1, -1, 0,
                       ANSI_COLOR_RED ">> [ REJECTED ] Holy and Unholy relics violently repel one another!" ANSI_COLOR_RESET);
            return;
        }
    }

    if (req_rarity[req_id] >= 4 && inventory_reliquaries_decrypted[req_id] == 0) {
        if (c_cargo_intel[0] >= 1) {
            c_cargo_intel[0] -= 1;
            inventory_reliquaries_decrypted[req_id] = 1;
            push_event(EVENT_SYS_MSG, -1, -1, 0, ">> Expended 1 Classified Intel Drive to decrypt Archotech clearance codes.");
        } else {
            push_event(EVENT_SYS_MSG, -1, -1, 0, ">> [ DENIED ] High-Tier Archotech hardware requires 1 Classified Intel Drive to decrypt.");
            return;
        }
    }

    unequip_reliquary(entity_id, slot_num);

    inventory_reliquaries[req_id]--;
    if (slot_num == 1) c_eq_slot1[entity_id] = req_id;
    if (slot_num == 2) c_eq_slot2[entity_id] = req_id;
    recalc_hero_stats(entity_id);
    char bark[128];
    snprintf(bark, sizeof(bark), ">> Bound [%s] onto %s.", req_name[req_id], get_hero_name(entity_id));
    push_event(EVENT_SYS_MSG, -1, -1, 0, bark);
}

void apply_cybernetic_graft(int entity_id, int graft_id) {
    c_mutilation[entity_id] = 0;

    c_graft[entity_id] = graft_id;
    recalc_hero_stats(entity_id);

    int d_pen = (graft_stress_pen && graft_id > 0 && graft_id < MAX_GRAFTS) ? graft_stress_pen[graft_id] : 25;
    c_crew_stress[entity_id] += d_pen;

    char bark[128];
    if (d_pen > 0) {
        snprintf(bark, sizeof(bark), ">> Graft integrated. %s gains [%s], but phantom pain spikes! (+%d Dread)", get_hero_name(entity_id),
                 graft_name[graft_id], d_pen);
    } else {
        snprintf(bark, sizeof(bark), ANSI_COLOR_CYAN ">> [ ARCHOTECH ] %s seamlessly integrates [%s] (0 Dread)!" ANSI_COLOR_RESET,
                 get_hero_name(entity_id), graft_name[graft_id]);
    }
    push_event(EVENT_SYS_MSG, -1, -1, 0, bark);
}

int get_active_facility_level(int effect_type) {
    for (int i = 0; i < MAX_HQ_SLOTS; i++) {
        int f_id = hq_slots_active[i];
        if (f_id != 0 && fac_effect_type[f_id] == effect_type) {
            return hq_slots_level[i] + 1;
        }
    }
    return 0;
}

int get_facility_bonus(int effect_type) {
    int total = 0;
    for (int i = 0; i < MAX_HQ_SLOTS; i++) {
        int f_id = hq_slots_active[i];
        int lvl = hq_slots_level[i];
        if (f_id > 0 && f_id < MAX_FACILITIES && fac_effect_type[f_id] == effect_type) {
            if (lvl >= 0 && lvl < MAX_FACILITY_LEVELS) total += fac_effect_val[f_id][lvl];
        }
    }
    return total;
}

int get_discounted_cost(int base_cost, int effect_type) {
    int disc = get_facility_bonus(effect_type);
    if (disc > 75) disc = 75;
    int final_cost = (base_cost * (100 - disc)) / 100;
    return (final_cost < 1) ? 1 : final_cost;
}

int get_patent_bonus(int patent_type) {
    int total = 0;
    if (!eq_patent_type || !eq_patent_shares || !eq_shares_owned || !eq_patent_val) return 0;
    for (int i = 1; i <= loaded_equity_count; i++) {
        if (eq_patent_type && eq_patent_type[i] == patent_type && eq_patent_shares[i] > 0 && eq_shares_owned[i] >= eq_patent_shares[i]) {
            total += eq_patent_val[i];
        }
    }
    return total;
}
