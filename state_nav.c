#include "state_nav.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "audio_engine.h"
#include "ecs_globals.h"
#include "state_combat.h"
#include "state_hq.h"

extern int objective_fight_active;
extern int objective_haul_pending;

int eq_next_drift[256] = {0};
int eq_outlook_known[256] = {0};

int get_sector_controlling_equity(int loc_id) {
    if (loc_id <= 0 || loc_id >= MAX_LOCATIONS || !loc_owner_faction_id || !eq_sponsor_id || !eq_price) return 0;
    int owner = loc_owner_faction_id[loc_id];
    if (owner <= 0) return 0;
    for (int i = 1; i <= loaded_equity_count && i < 256; i++) {
        if (eq_sponsor_id[i] == owner && eq_price[i] > 0) return i;
    }
    return 0;
}

static int roll_equity_drift(int eq_id) {
    int g = (eq_growth && eq_id > 0 && eq_id < MAX_EQUITIES) ? (eq_growth[eq_id] / 2) : 0;
    int d = (rand() % 23) - 11 + g;
    if (eq_price && eq_id > 0 && eq_id < MAX_EQUITIES && eq_price[eq_id] <= 5 && d < 0) d = 0;
    return d;
}

void init_equity_outlooks(void) {
    memset(eq_next_drift, 0, sizeof(eq_next_drift));
    memset(eq_outlook_known, 0, sizeof(eq_outlook_known));
    for (int i = 1; i <= loaded_equity_count && i < 256; i++) {
        if (eq_price && eq_price[i] > 0) {
            eq_next_drift[i] = roll_equity_drift(i);
        }
    }
}

int get_equity_outlook_signal(int eq_id) {
    if (eq_id <= 0 || eq_id >= 256 || eq_id > loaded_equity_count) return OUTLOOK_NONE;
    if (!eq_price || eq_price[eq_id] <= 0 || eq_outlook_known[eq_id] == 0) return OUTLOOK_NONE;
    int d = eq_next_drift[eq_id];
    if (d >= 5) return OUTLOOK_BUY;
    if (d <= -5 && eq_price[eq_id] > 5) return OUTLOOK_SELL;
    return OUTLOOK_HOLD;
}

int get_location_tax_rate(int loc_id, int* out_eq_id) {
    if (out_eq_id) *out_eq_id = 0;
    if (loc_id <= 0 || loc_id >= MAX_LOCATIONS) return 0;

    int owner = loc_owner_faction_id[loc_id];
    if (owner <= 0) return 0;

    int eq_id = 0;
    for (int i = 1; i <= loaded_equity_count; i++) {
        if (eq_sponsor_id[i] == owner) {
            eq_id = i;
            break;
        }
    }
    if (out_eq_id) *out_eq_id = eq_id;

    int inf = loc_influence ? loc_influence[loc_id] : 0;
    if (inf < gRules.tax_inf_low) return 0;
    if (eq_id > 0 && eq_shares_owned[eq_id] >= gRules.tax_immunity_shares) return 0;

    int rate = (inf >= gRules.tax_inf_high) ? gRules.tax_rate_high : gRules.tax_rate_low;
    rate -= get_facility_bonus(6);
    return (rate < 0) ? 0 : rate;
}

void generate_location_contracts(int loc_id) {
    active_quest_count = 0;
    if (loc_id <= 0 || loc_id >= MAX_LOCATIONS) return;

    if (gRules.tutorial_enabled && runs_completed == 0 && loc_id == 1) {
        quest_board[0].active = 1;
        quest_board[0].location_id = 1;
        quest_board[0].anomaly_id = 0;
        quest_board[0].mission_type = 1;
        quest_board[0].target_equity = 1;
        quest_board[0].distance = 2;
        quest_board[0].difficulty_modifier = 1;
        quest_board[0].reward_credits = 750;
        active_quest_count = 1;
        return;
    }

    int owner = loc_owner_faction_id[loc_id];
    int ctrl_eq = 1;
    for (int i = 1; i <= loaded_equity_count; i++) {
        if (eq_sponsor_id[i] == owner) {
            ctrl_eq = i;
            break;
        }
    }

    int base_tier = (loc_threat[loc_id] < 34) ? 1 : (loc_threat[loc_id] < 67 ? 2 : 3);
    int base_pay = (loc_base_payout[loc_id] > 0) ? loc_base_payout[loc_id] : 250;

    // 3 stances: Sweep, Sabotage/Salvage, and Boss Hunt (or elevated Sweep when Threat is low on Perimeter)
    bool offer_boss = (loc_threat[loc_id] >= 40) || (owner == 0 && loc_threat[loc_id] >= 25);
    int m_types[3] = {1, (owner > 0 ? 4 : 3), (offer_boss ? 2 : (owner > 0 ? 3 : 1))};
    int tiers[3] = {base_tier, base_tier, (offer_boss || owner == 0) ? (base_tier < 3 ? base_tier + 1 : 3) : base_tier};

    active_quest_count = 3;
    for (int i = 0; i < 3; i++) {
        quest_board[i].active = 1;
        quest_board[i].location_id = loc_id;
        quest_board[i].anomaly_id = (loaded_anomaly_count > 0 && (rand() % 100 < (15 * tiers[i]))) ? (1 + (rand() % loaded_anomaly_count)) : 0;
        quest_board[i].mission_type = m_types[i];
        quest_board[i].target_equity = ctrl_eq;
        quest_board[i].difficulty_modifier = tiers[i];
        quest_board[i].distance = 2 + tiers[i] + (rand() % 2);
        int mult_pct = (m_types[i] == 2) ? 160 : ((m_types[i] == 3) ? 115 : 100);
        quest_board[i].reward_credits = (base_pay * tiers[i] * mult_pct) / 100;
    }
}

void generate_quest_board() {
    active_quest_count = 0;

    if (gRules.tutorial_enabled && runs_completed == 0 && c_credits[0] >= 500) {
        quest_board[0].active = 1;
        quest_board[0].location_id = 1;
        quest_board[0].anomaly_id = 0;
        quest_board[0].mission_type = 1;
        quest_board[0].target_equity = 1;
        quest_board[0].distance = 2;
        quest_board[0].difficulty_modifier = 1;
        quest_board[0].reward_credits = 750;
        active_quest_count = 1;
        return;
    }

    int lowest_loc = 1;
    int lowest_threat = 999;
    for (int l = 1; l < MAX_LOCATIONS; l++) {
        if (strlen(loc_name[l]) > 0 && loc_threat[l] < lowest_threat) {
            lowest_threat = loc_threat[l];
            lowest_loc = l;
        }
    }

    active_quest_count = 3;
    for (int i = 0; i < 3; i++) {
        quest_board[i].active = 1;
        int loc_id = (i == 0 || loaded_location_count <= 0) ? lowest_loc : (1 + (rand() % loaded_location_count));
        int base_tier = (loc_threat[loc_id] < 34) ? 1 : (loc_threat[loc_id] < 67 ? 2 : 3);
        int tier = (i == 0) ? 1 : ((i == 1) ? base_tier : (base_tier < 3 ? base_tier + 1 : 3));

        quest_board[i].location_id = loc_id;
        quest_board[i].anomaly_id = (loaded_anomaly_count > 0 && (rand() % 100 < (15 * tier))) ? (1 + (rand() % loaded_anomaly_count)) : 0;
        quest_board[i].mission_type = (ui_mission_type_count > 0) ? (1 + (rand() % ui_mission_type_count)) : 1;
        quest_board[i].target_equity = (loaded_equity_count > 0) ? (1 + (rand() % loaded_equity_count)) : 1;
        quest_board[i].difficulty_modifier = tier;
        quest_board[i].distance = 2 + tier + (rand() % 2);
        int base_pay = (loc_base_payout[loc_id] > 0) ? loc_base_payout[loc_id] : 250;
        quest_board[i].reward_credits = base_pay * tier;
    }
}

void generate_derelict_grid() {
    total_nodes = active_quest.distance + 2;
    if (total_nodes > MAX_NODES) total_nodes = MAX_NODES;
    if (total_nodes < 2) total_nodes = 2;
    current_node = 0;
    grid_scouted = 0;
    sector_escalation = 0;
    grid_nodes[0] = 0;

    int lid = active_quest.location_id;
    int w_c = (lid > 0 && lid < MAX_LOCATIONS && loc_w_combat) ? loc_w_combat[lid] : 50;
    int w_h = (lid > 0 && lid < MAX_LOCATIONS && loc_w_hazard) ? loc_w_hazard[lid] : 30;
    int w_u = (lid > 0 && lid < MAX_LOCATIONS && loc_w_curio) ? loc_w_curio[lid] : 10;
    int w_e = (lid > 0 && lid < MAX_LOCATIONS && loc_w_empty) ? loc_w_empty[lid] : 10;
    int w_tot = w_c + w_h + w_u + w_e;
    if (w_tot <= 0) {
        w_c = 50;
        w_h = 30;
        w_u = 10;
        w_e = 10;
        w_tot = 100;
    }

    for (int i = 1; i < total_nodes - 1; i++) {
        int roll = rand() % w_tot;
        if (roll < w_c)
            grid_nodes[i] = 1;
        else if (roll < w_c + w_h)
            grid_nodes[i] = 2;
        else if (roll < w_c + w_h + w_u)
            grid_nodes[i] = 5;
        else
            grid_nodes[i] = 0;
    }

    int has_biv = (lid > 0 && lid < MAX_LOCATIONS && loc_has_bivouac) ? loc_has_bivouac[lid] : 1;
    int has_boss = (lid > 0 && lid < MAX_LOCATIONS && loc_has_boss) ? loc_has_boss[lid] : 1;
    int midpoint = total_nodes / 2;
    if (has_biv && midpoint > 0 && midpoint < total_nodes - 1) {
        grid_nodes[midpoint] = 4;
    }
    if (has_boss) {
        grid_nodes[total_nodes - 1] = 3;
    }
}

static void maybe_trigger_mandate(bool is_audit_renewal) {
    if (gRules.mandate_trigger_mode == 0) return;
    if (gRules.mandate_trigger_mode == 1 && !is_audit_renewal) return;
    if (gRules.mandate_trigger_mode == 2 && is_audit_renewal) return;
    if (!active_mandate_timers || !mand_name || MAX_MANDATES <= 0) return;

    int active_cnt = 0;
    int pool[64], cnt = 0;
    for (int i = 0; i < MAX_MANDATES; i++) {
        if (active_mandate_timers[i] > 0)
            active_cnt++;
        else if (mand_name[i][0] != '\0' && cnt < 64)
            pool[cnt++] = i;
    }
    if (active_cnt >= gRules.mandate_max_active || cnt == 0) return;
    if ((rand() % 100) >= gRules.mandate_chance_pct) return;

    int pick = pool[rand() % cnt];
    active_mandate_timers[pick] = (mand_duration && mand_duration[pick] > 0) ? mand_duration[pick] : 4;
    char bark[256];
    snprintf(bark, sizeof(bark), ANSI_COLOR_YELLOW ">> [ %s ] %s (%d runs): %s" ANSI_COLOR_RESET, gRules.mandate_label, mand_name[pick],
             active_mandate_timers[pick], mand_desc[pick]);
    push_event(EVENT_SYS_MSG, -1, -1, 0, bark);
    broadcast_lua_event("on_mandate_start", pick);
}

static bool liquidate_negative_ledger(void) {
    if (c_credits[0] >= 0) return false;
    push_event(EVENT_SYS_MSG, -1, -1, 0,
               ANSI_COLOR_RED ">> [ CRITICAL DEBT ] Your ledger is negative! Selling off physical assets to appease creditors..." ANSI_COLOR_RESET);
    int salv_id = gRules.salvage_item_id;
    while (c_credits[0] < 0 && salv_id > 0 && salv_id < MAX_ITEMS && (ship_cargo[salv_id] > 0 || hq_cargo[salv_id] > 0)) {
        if (hq_cargo[salv_id] > 0)
            hq_cargo[salv_id]--;
        else
            ship_cargo[salv_id]--;
        c_credits[0] += 250;
    }
    while (c_credits[0] < 0 && MAX_ITEMS > 1 && (ship_cargo[1] > 0 || hq_cargo[1] > 0)) {
        if (hq_cargo[1] > 0)
            hq_cargo[1]--;
        else
            ship_cargo[1]--;
        c_credits[0] += market_iron_price;
    }
    for (int i = 0; c_credits[0] < 0 && i < MAX_HQ_SLOTS; i++) {
        if (hq_slots_active[i] != 0) {
            char lease_bark[128];
            snprintf(lease_bark, sizeof(lease_bark), ">> Auditors have repossessed your %s lease to cover debt.", fac_name[hq_slots_active[i]]);
            push_event(EVENT_SYS_MSG, -1, -1, 0, lease_bark);
            hq_slots_active[i] = 0;
            hq_slots_level[i] = 0;
            c_credits[0] += 1000;
        }
    }
    if (c_credits[0] < 0) {
        trigger_game_over("Your ledger is completely negative. The Monopolies have seized your ship to cover your debts. You are ruined.");
        return true;
    }
    return false;
}

void expedition_debriefing(int mission_success) {
    push_event(EVENT_SYS_MSG, -1, -1, 0, ANSI_COLOR_CYAN "--- EXPEDITION DEBRIEFING ---" ANSI_COLOR_RESET);
    int prev_eq_price[256] = {0};
    for (int i = 1; i <= loaded_equity_count && i < 256; i++) prev_eq_price[i] = eq_price[i];
    for (int i = 1; i < MAX_ENTITIES; i++) {
        if (c_crew_active[i] == 1 && c_crew_health[i] < 0) {
            c_crew_active[i] = 0;
            for (int j = 0; j < MAX_ENTITIES; j++) {
                c_affinity[i][j] = 0;
                c_affinity[j][i] = 0;
            }
            for (int p = 0; p < MAX_COMBAT_SLOTS; p++) {
                if (active_party[p] == i) active_party[p] = -1;
            }
        }
    }
    compact_party_slots(active_party);
    int loc_owner = (active_quest.location_id > 0 && active_quest.location_id < MAX_LOCATIONS) ? loc_owner_faction_id[active_quest.location_id] : 0;

    if (mission_success == 1) {
        int lid = active_quest.location_id;
        int ctrl_eq = 0;
        int total_tax_rate = get_location_tax_rate(lid, &ctrl_eq);
        int gross_pay = active_quest.reward_credits;
        int tax_amount = (gross_pay * total_tax_rate) / 100;
        int net_pay = gross_pay - tax_amount;
        c_credits[0] += net_pay;

        if (loc_owner > 0 && lid > 0 && lid < MAX_LOCATIONS && loc_influence) {
            int inf_delta = (active_quest.mission_type == 4) ? -20 : (active_quest.mission_type == 3) ? 15 : 10;
            loc_influence[lid] += inf_delta;
            if (loc_influence[lid] > 100) loc_influence[lid] = 100;
            if (loc_influence[lid] < 0) loc_influence[lid] = 0;

            char inf_bark[128];
            const char* tick = (ctrl_eq > 0) ? eq_ticker[ctrl_eq] : dyn_name[loc_owner];
            snprintf(inf_bark, sizeof(inf_bark), ">> [%s] Influence in %s shifts %+d%% (Now %d%%).", tick, loc_name[lid], inf_delta,
                     loc_influence[lid]);
            push_event(EVENT_SYS_MSG, -1, -1, 0, inf_bark);

            if (active_quest.mission_type != 4) {
                dyn_relation[loc_owner] += 15;
                if (dyn_relation[loc_owner] > 100) dyn_relation[loc_owner] = 100;
                if (ctrl_eq > 0) {
                    eq_price[ctrl_eq] += 25;
                    snprintf(inf_bark, sizeof(inf_bark), ">> [%s] Supply lines secured. Stock surges +25 cr.", eq_ticker[ctrl_eq]);
                    push_event(EVENT_SYS_MSG, -1, -1, 0, inf_bark);
                }
            }
        }

        char payout_msg[128];
        if (total_tax_rate == 0 && ctrl_eq > 0 && eq_shares_owned[ctrl_eq] >= gRules.tax_immunity_shares) {
            snprintf(payout_msg, sizeof(payout_msg), ">> Contract Fulfilled. Net: %d cr (Tax Waived: Shareholder Immunity)", net_pay);
        } else if (total_tax_rate == 0) {
            snprintf(payout_msg, sizeof(payout_msg), ">> Contract Fulfilled. Net: %d cr (Tax-Free Zone)", net_pay);
        } else {
            const char* tick = (ctrl_eq > 0) ? eq_ticker[ctrl_eq] : "Charter";
            snprintf(payout_msg, sizeof(payout_msg), ">> Contract Fulfilled. Net: %d cr (%s %d%% Tariff = -%d cr)", net_pay, tick, total_tax_rate,
                     tax_amount);
        }
        push_event(EVENT_SYS_MSG, -1, -1, 0, payout_msg);
    } else {
        push_event(EVENT_SYS_MSG, -1, -1, 0, ">> Contract Failed. Zero payout authorized.");
    }

    int lid = active_quest.location_id;
    if (lid > 0 && lid < MAX_LOCATIONS) {
        if (loc_owner_faction_id[lid] == 0) {
            // Home Perimeter: winning clears raiders, retreating lets them press in
            if (mission_success == 1) {
                loc_threat[lid] -= 25;
                if (loc_threat[lid] < 0) loc_threat[lid] = 0;
                char t_bark[128];
                snprintf(t_bark, sizeof(t_bark), ANSI_COLOR_GREEN ">> [%s] Perimeter swept clean. Threat drops to %d%%." ANSI_COLOR_RESET,
                         loc_name[lid], loc_threat[lid]);
                push_event(EVENT_SYS_MSG, -1, -1, 0, t_bark);
            } else {
                loc_threat[lid] += 10;
                if (loc_threat[lid] > 100) loc_threat[lid] = 100;
                char t_bark[128];
                snprintf(t_bark, sizeof(t_bark), ANSI_COLOR_RED ">> [%s] Raiders emboldened by your retreat! Threat rises to %d%%." ANSI_COLOR_RESET,
                         loc_name[lid], loc_threat[lid]);
                push_event(EVENT_SYS_MSG, -1, -1, 0, t_bark);
            }
        } else if (mission_success == 1 && active_quest.mission_type == 2) {
            loc_threat[lid] -= 40;
            if (loc_threat[lid] < 0) loc_threat[lid] = 0;
            char t_bark[128];
            snprintf(t_bark, sizeof(t_bark), ANSI_COLOR_GREEN ">> [ SECTOR PACIFIED ] %s Threat slashed to %d%%!" ANSI_COLOR_RESET, loc_name[lid],
                     loc_threat[lid]);
            push_event(EVENT_SYS_MSG, -1, -1, 0, t_bark);
        } else {
            int rate = (loc_escalation_rate[lid] > 0) ? loc_escalation_rate[lid] : 15;
            int delta = (mission_success == 1) ? rate : 5;
            if (mission_success == 1 && active_quest.mission_type == 4) delta += 15;
            loc_threat[lid] += delta;
            if (loc_threat[lid] > 100) loc_threat[lid] = 100;
            char t_bark[128];
            snprintf(t_bark, sizeof(t_bark), ">> [%s] Sector Threat rises to %d%%.", loc_name[lid], loc_threat[lid]);
            push_event(EVENT_SYS_MSG, -1, -1, 0, t_bark);

            if (MAX_LOCATIONS > 1 && loc_owner_faction_id[1] == 0) {
                loc_threat[1] += 10;
                if (loc_threat[1] > 100) loc_threat[1] = 100;
            }
        }
    }

    if (MAX_LOCATIONS > 1 && loc_owner_faction_id[1] == 0 && loc_threat[1] >= gRules.perimeter_raid_threat && c_credits[0] > 0) {
        int stolen_cr = (c_credits[0] * gRules.perimeter_raid_pct) / 100;
        if (stolen_cr > gRules.perimeter_raid_cap) stolen_cr = gRules.perimeter_raid_cap;
        c_credits[0] -= stolen_cr;
        char raid_bark[128];
        snprintf(raid_bark, sizeof(raid_bark),
                 ANSI_COLOR_RED ">> [ PERIMETER RAID ] Unchecked scavengers hit your outer depots (-%d cr)! Sweep the Perimeter!" ANSI_COLOR_RESET,
                 stolen_cr);
        push_event(EVENT_SYS_MSG, -1, -1, 0, raid_bark);
    }
    system_market_tick();
    if (loc_influence && loaded_location_count > 1) {
        int creep_loc = 1 + (rand() % loaded_location_count);
        if (loc_owner_faction_id[creep_loc] > 0 && loc_influence[creep_loc] < 100) {
            loc_influence[creep_loc] += 5;
            if (loc_influence[creep_loc] > 100) loc_influence[creep_loc] = 100;
        }
    }
    cycle_orbital_mandates();
    maybe_trigger_mandate(false);
    runs_completed++;

    for (int i = 1; i <= loaded_equity_count; i++) {
        int shift = 0;
        char bark[128];

        if (mission_success == 1 && active_quest.mission_type == 3 && eq_monopoly_source[i] == loc_owner) {
            shift += (session_salvage_extracted * 10);
            snprintf(bark, sizeof(bark), ">> [%s] Monopoly secured. Stock rises %+d cr.", eq_ticker[i], shift);
            push_event(EVENT_SYS_MSG, -1, -1, 0, bark);
        }
        if (mission_success == 1 && active_quest.mission_type == 4 && eq_sponsor_id[i] == loc_owner) {
            shift -= (30 * active_quest.difficulty_modifier);
            snprintf(bark, sizeof(bark), ">> [%s] Sponsor infrastructure destroyed! Stock crashes %+d cr.", eq_ticker[i], shift);
            push_event(EVENT_SYS_MSG, -1, -1, 0, bark);
        }
        int active_pan = (get_panopticon_lock() != -1) ? get_panopticon_lock() : panopticon_level;
        if (active_pan == 2 && eq_monopoly_target[i] == 1 && (rand() % 100) < 25) {
            shift -= 15;
            snprintf(bark, sizeof(bark), ">> [%s] Imperial tariffs strangle trade. Stock falls.", eq_ticker[i]);
            push_event(EVENT_SYS_MSG, -1, -1, 0, bark);
        }
        if (shift != 0) {
            eq_price[i] += shift;
            if (eq_price[i] < 5) eq_price[i] = 5;
        }
    }

    int target_equity = (gRules.win_equity_id > 0 && gRules.win_equity_id <= loaded_equity_count) ? gRules.win_equity_id : 1;
    int disclosure_thresh = (campaign_win_shares * gRules.buyout_disclosure_pct) / 100;
    int cooloff_thresh = (campaign_win_shares * gRules.buyout_cooloff_pct) / 100;
    if (loaded_equity_count >= target_equity && eq_price[target_equity] > 0) {
        if (eq_shares_owned[target_equity] >= disclosure_thresh && buyout_premium_active == 0) {
            buyout_premium_active = 1;
            eq_price[target_equity] = (eq_price[target_equity] * (100 + gRules.buyout_premium_pct)) / 100;
            push_event(EVENT_SYS_MSG, -1, -1, 0,
                       ANSI_COLOR_YELLOW
                       ">> [ EXCHANGE WRIT ] Your 30%% hold is public! Market prices in a +25%% takeover premium." ANSI_COLOR_RESET);
        } else if (eq_shares_owned[target_equity] < cooloff_thresh && buyout_premium_active == 1) {
            buyout_premium_active = 0;
            eq_price[target_equity] = (eq_price[target_equity] * 100) / (100 + gRules.buyout_premium_pct);
            if (eq_price[target_equity] < 5) eq_price[target_equity] = 5;
            push_event(EVENT_SYS_MSG, -1, -1, 0, ">> [ EXCHANGE WRIT ] Takeover rumors fade; premium evaporates.");
        }
    }

    for (int i = 1; i <= loaded_equity_count && i < 256; i++) {
        if (eq_price[i] > 0) {
            int drift = eq_next_drift[i];
            int delta = (eq_price[i] * drift) / 100;
            if (drift >= 5 && delta < 1) delta = 1;
            if (drift <= -5 && delta > -1) delta = -1;
            eq_price[i] += delta;
            if (eq_price[i] < 5) eq_price[i] = 5;
            if (eq_history) record_candle(eq_history[i], &eq_hist_count[i], prev_eq_price[i], eq_price[i]);
            int live_div = (eq_price[i] * eq_yield[i]) / 100;
            if (live_div < 1 && eq_yield[i] > 0) live_div = 1;
            eq_div_per_share[i] = live_div;
        }
    }

    int total_dividend = 0;
    for (int i = 1; i <= loaded_equity_count; i++) {
        if (eq_shares_owned[i] > 0) total_dividend += eq_div_per_share[i] * eq_shares_owned[i];
    }

    if (total_dividend > 0) {
        c_credits[0] += total_dividend;
        char bark[128];
        snprintf(bark, sizeof(bark), ">> Total Dividend Income wired to Ledger: +%d cr", total_dividend);
        push_event(EVENT_SYS_MSG, -1, -1, 0, bark);
    }

    int total_margin_call = 0;
    int fee_disc = get_facility_bonus(10);
    if (fee_disc > 75) fee_disc = 75;

    for (int i = 1; i <= loaded_equity_count; i++) {
        if (eq_shares_shorted[i] > 0) {
            int liability = eq_price[i] * eq_shares_shorted[i];
            int interest = (liability * gRules.short_fee_pct * (100 - fee_disc)) / 10000;
            if (interest < 1) interest = 1;
            int short_div = eq_div_per_share[i] * eq_shares_shorted[i];

            c_credits[0] -= (interest + short_div);
            long long liab_scaled = (long long)liability * 100LL;
            long long limit_scaled = (c_credits[0] > 0) ? ((long long)c_credits[0] * (long long)gRules.margin_call_pct) : 0LL;
            if (liab_scaled > limit_scaled) {
                total_margin_call += liability;
                eq_shares_shorted[i] = 0;
                char bark[256];
                audio_play_sfx("scandal_leak");
                snprintf(bark, sizeof(bark),
                         ANSI_COLOR_RED ">> [ MARGIN CALL ] [%s] exceeded %d%% of liquid assets! Bank auto-liquidates!" ANSI_COLOR_RESET,
                         eq_ticker[i], gRules.margin_call_pct);
                push_event(EVENT_SYS_MSG, -1, -1, 0, bark);
            }
        }
    }

    if (total_margin_call > 0) {
        c_credits[0] -= total_margin_call;
        char debt_bark[256];
        snprintf(debt_bark, sizeof(debt_bark), ">> Liquidated %d cr from your ledger to satisfy corporate debt.", total_margin_call);
        push_event(EVENT_SYS_MSG, -1, -1, 0, debt_bark);
    }
    if (c_credits[0] < 0 && liquidate_negative_ledger()) return;

    if (gRules.feature_audit) {
        global_debt_cycle--;
        if (global_debt_cycle <= 0) {
            audio_play_sfx("audit_warn");
            push_event(EVENT_SYS_MSG, -1, -1, 0, ANSI_COLOR_YELLOW ">> [ INCOMING TRANSMISSION: THE PANOPTICON AUDIT ]" ANSI_COLOR_RESET);
            if (c_credits[0] >= audit_quota) {
                c_credits[0] -= audit_quota;
                audit_quota = (audit_quota * (100 + gRules.audit_growth_pct)) / 100;
                if (audit_quota > gRules.audit_max_quota) audit_quota = gRules.audit_max_quota;

                global_debt_cycle = (gRules.audit_cycle_length > 0) ? gRules.audit_cycle_length : 4;
                push_event(EVENT_SYS_MSG, -1, -1, 0, ">> Quota paid in full. Your charter is renewed for another cycle.");
                maybe_trigger_mandate(true);
            } else {
                push_event(EVENT_SYS_MSG, -1, -1, 0, ">> [ DEFAULT ] You failed to meet the quota. Initiating hostile asset liquidation...");

                for (int i = 1; i <= loaded_equity_count; i++) {
                    if (eq_shares_owned[i] > 0) {
                        int fire_sale_value = (eq_price[i] / 2) * eq_shares_owned[i];
                        c_credits[0] += fire_sale_value;
                        eq_shares_owned[i] = 0;
                        recalc_all_heroes();
                        char bark[128];
                        snprintf(bark, sizeof(bark), ">> Seized and sold all [%s] shares for %d cr.", eq_ticker[i], fire_sale_value);
                        push_event(EVENT_SYS_MSG, -1, -1, 0, bark);
                    }
                }

                for (int i = 0; c_credits[0] < audit_quota && i < MAX_HQ_SLOTS; i++) {
                    if (hq_slots_active[i] != 0) {
                        char bark[128];
                        snprintf(bark, sizeof(bark), ">> Auditors repossessed your %s lease.", fac_name[hq_slots_active[i]]);
                        push_event(EVENT_SYS_MSG, -1, -1, 0, bark);
                        hq_slots_active[i] = 0;
                        hq_slots_level[i] = 0;
                        c_credits[0] += 1000;
                    }
                }

                if (c_credits[0] >= audit_quota) {
                    c_credits[0] -= audit_quota;
                    audit_quota = (audit_quota * (100 + gRules.audit_growth_pct)) / 100;
                    if (audit_quota > gRules.audit_max_quota) audit_quota = gRules.audit_max_quota;
                    global_debt_cycle = (gRules.audit_cycle_length > 0) ? gRules.audit_cycle_length : 4;
                    push_event(EVENT_SYS_MSG, -1, -1, 0, ">> Quota paid in full. Your charter is renewed for another cycle.");
                    maybe_trigger_mandate(true);
                } else {
                    bool has_living_crew = false;
                    for (int p = 0; p < MAX_COMBAT_SLOTS; p++) {
                        if (active_party[p] != -1 && (c_crew_health[active_party[p]] > 0 || c_deaths_door[active_party[p]] == 1)) {
                            has_living_crew = true;
                            break;
                        }
                    }
                    if (!has_living_crew) {
                        int fill = 0;
                        for (int i = 1; i < MAX_ENTITIES && fill < gRules.combat_slots; i++) {
                            if (c_crew_active[i] == 1 && (c_crew_health[i] > 0 || c_deaths_door[i] == 1)) {
                                int cls = c_crew_faction[i];
                                int req_sz = (blueprint_size_slots && cls > 0 && cls < MAX_CLASSES && blueprint_size_slots[cls] > 0)
                                                 ? blueprint_size_slots[cls]
                                                 : 1;
                                if (fill + req_sz <= gRules.combat_slots) {
                                    for (int k = 0; k < req_sz; k++) active_party[fill++] = i;
                                    has_living_crew = true;
                                }
                            }
                        }
                    }
                    if (!has_living_crew) {
                        trigger_game_over(
                            "You defaulted on the Panopticon Audit with no living Vanguard to defend the Factorium. Your charter is liquidated.");
                        return;
                    }
                    push_event(EVENT_SYS_MSG, -1, -1, 0,
                               ANSI_COLOR_RED
                               ">> [ LIQUIDATION ] You cannot cover the debt. Liquidators have breached the airlock." ANSI_COLOR_RESET);
                    c_credits[0] = 0;
                    squad_momentum = 0;
                    expedition_telemetry = 0;
                    audit_quota = (audit_quota * (100 + gRules.audit_default_surcharge_pct)) / 100;
                    if (audit_quota > gRules.audit_max_quota) audit_quota = gRules.audit_max_quota;
                    global_debt_cycle = (gRules.audit_cycle_length > 0) ? gRules.audit_cycle_length : 4;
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
                    session_salvage_extracted = 0;
                    session_iron_spent = 0;
                    sector_escalation = 0;
                    current_state = STATE_EXPEDITION;
                    exped_state = EXPED_COMBAT_INIT;
                    return;
                }
            }
        }
    }

    session_salvage_extracted = 0;
    session_iron_spent = 0;

    int uniq_party[MAX_COMBAT_SLOTS];
    int uniq_cnt = 0;
    for (int p = 0; p < gRules.combat_slots; p++) {
        int pid = active_party[p];
        if (pid <= 0 || c_crew_active[pid] != 1) continue;
        bool dup = false;
        for (int k = 0; k < uniq_cnt; k++) {
            if (uniq_party[k] == pid) {
                dup = true;
                break;
            }
        }
        if (!dup) uniq_party[uniq_cnt++] = pid;
    }

    if (mission_success == 1) {
        push_event(EVENT_SYS_MSG, -1, -1, 0, ">> Shared triumph forged their bonds in blood. (Affinity Increased)");
        c_cargo_intel[0] += active_quest.difficulty_modifier;
        if (active_quest.mission_type == 2) {
            c_cargo_intel[0] += 2;
            push_event(EVENT_SYS_MSG, -1, -1, 0, ANSI_COLOR_CYAN ">> [ BOSS INTEL ] Recovered +2 bonus Classified Intel Drives." ANSI_COLOR_RESET);
            if (gRules.feature_audit && audit_quota > gRules.audit_base_quota) {
                int rebate = (audit_quota * 15) / 100;
                audit_quota -= rebate;
                if (audit_quota < gRules.audit_base_quota) audit_quota = gRules.audit_base_quota;
                char rb[128];
                snprintf(rb, sizeof(rb), ANSI_COLOR_GREEN ">> [ PANOPTICON BOUNTY ] Audit Quota reduced by %d cr (Now %d cr)." ANSI_COLOR_RESET,
                         rebate, audit_quota);
                push_event(EVENT_SYS_MSG, -1, -1, 0, rb);
            }
        }
    } else {
        push_event(EVENT_SYS_MSG, -1, -1, 0, ">> The cowardice of the retreat left bitter resentments. (Affinity Decreased)");
        for (int i = 0; i < uniq_cnt; i++) {
            int pid = uniq_party[i];
            if (c_crew_health[pid] > 0 || c_deaths_door[pid] == 1) process_relic_xp(pid, -40);
        }
    }

    int affinity_gain = 5 * active_quest.difficulty_modifier;
    int affinity_loss = 10 * active_quest.difficulty_modifier;

    for (int p1 = 0; p1 < uniq_cnt; p1++) {
        for (int p2 = p1 + 1; p2 < uniq_cnt; p2++) {
            int id1 = uniq_party[p1];
            int id2 = uniq_party[p2];
            if (id1 != -1 && id2 != -1 && id1 != id2 && (c_crew_health[id1] > 0 || c_deaths_door[id1] == 1) &&
                (c_crew_health[id2] > 0 || c_deaths_door[id2] == 1)) {
                if (mission_success == 1) {
                    c_affinity[id1][id2] += affinity_gain;
                    c_affinity[id2][id1] += affinity_gain;
                } else {
                    c_affinity[id1][id2] -= affinity_loss;
                    c_affinity[id2][id1] -= affinity_loss;
                }

                if (c_affinity[id1][id2] > 50) c_affinity[id1][id2] = 50;
                c_affinity[id2][id1] = c_affinity[id1][id2];
                if (c_affinity[id1][id2] < -50) c_affinity[id1][id2] = -50;
                c_affinity[id2][id1] = c_affinity[id1][id2];
            }
        }
    }

    for (int i = 0; i < uniq_cnt; i++) {
        int id = uniq_party[i];
        if (c_crew_health[id] >= 0) {
            int quirk_roll = rand() % 100;
            if (quirk_roll < 20 && c_crew_quirk_pos[id] == 0 && loaded_pos_quirk_count > 0) {
                c_crew_quirk_pos[id] = 1 + (rand() % loaded_pos_quirk_count);
                char bark[128];
                snprintf(bark, sizeof(bark), ">> %s gained the [%s] trait!", get_hero_name(id), quirk_pos_name[c_crew_quirk_pos[id]]);
                push_event(EVENT_SYS_MSG, -1, -1, 0, bark);
            } else if (quirk_roll > 80 && c_crew_quirk_neg[id] == 0 && loaded_neg_quirk_count > 0) {
                c_crew_quirk_neg[id] = 1 + (rand() % loaded_neg_quirk_count);
                char bark[128];
                snprintf(bark, sizeof(bark), ">> %s developed the [%s] trait...", get_hero_name(id), quirk_neg_name[c_crew_quirk_neg[id]]);
                push_event(EVENT_SYS_MSG, -1, -1, 0, bark);
            }
            if (c_is_exalted[id] > 0) {
                c_is_exalted[id] = 0;
                char bark[128];
                snprintf(bark, sizeof(bark), ">> %s's Exalted state fades as they return to orbit.", get_hero_name(id));
                push_event(EVENT_SYS_MSG, -1, -1, 0, bark);
            }
            c_temp_acc[id] = 0;
            c_temp_dodge[id] = 0;
            recalc_hero_stats(id);
        }
    }
    int total_living_crew = 0;
    for (int i = 1; i < MAX_ENTITIES; i++) {
        if (c_crew_active[i] == 1 && (c_crew_health[i] > 0 || c_deaths_door[i] == 1)) total_living_crew++;
    }

    if (total_living_crew == 0 && c_credits[0] < gRules.recruit_cost) {
        push_event(EVENT_SYS_MSG, -1, -1, 0,
                   ANSI_COLOR_RED
                   ">> [ EMERGENCY CONSCRIPTION ] Roster depleted. Automated security presses local serfs to fulfill the charter." ANSI_COLOR_RESET);
        c_credits[0] = 0;
        audit_quota += 5000;
        system_recruit_hero();
        system_recruit_hero();
    } else if (total_living_crew == 0 && c_credits[0] >= gRules.recruit_cost) {
        push_event(EVENT_SYS_MSG, -1, -1, 0, ANSI_COLOR_RED ">> Your roster is dead. Recruit new blood or face liquidation." ANSI_COLOR_RESET);
    }

    if (MAX_DYNASTIES > 2 && runs_completed >= 4 && (rand() % 100) < 3) {
        int dyn_a = 1 + (rand() % (MAX_DYNASTIES - 1));
        int dyn_b = 1 + (rand() % (MAX_DYNASTIES - 1));
        int w_eq = (gRules.win_equity_id > 0 && gRules.win_equity_id <= loaded_equity_count) ? gRules.win_equity_id : 1;
        if (loaded_equity_count >= w_eq && eq_sponsor_id[w_eq] == dyn_a) {
            int tmp = dyn_a;
            dyn_a = dyn_b;
            dyn_b = tmp;
        }
        if (dyn_a != dyn_b && dyn_name[dyn_a][0] != '\0' && dyn_name[dyn_b][0] != '\0' && dyn_merged_with[dyn_a] == 0 &&
            dyn_merged_with[dyn_b] == 0) {
            dyn_merged_with[dyn_a] = dyn_b;
            char merge_msg[256];
            snprintf(merge_msg, sizeof(merge_msg),
                     ANSI_COLOR_MAGENTA "[ DYNASTIC UNION ]" ANSI_COLOR_RESET " %s has been absorbed by %s! Sectors and charters consolidate!",
                     dyn_name[dyn_a], dyn_name[dyn_b]);
            push_event(EVENT_SYS_MSG, -1, -1, 0, merge_msg);
            for (int l = 1; l < MAX_LOCATIONS; l++) {
                if (loc_owner_faction_id[l] == dyn_a) {
                    loc_owner_faction_id[l] = dyn_b;
                    if (loc_influence) {
                        loc_influence[l] += 20;
                        if (loc_influence[l] > 100) loc_influence[l] = 100;
                    }
                }
            }
            for (int eq = 1; eq <= loaded_equity_count; eq++) {
                if (eq == w_eq) continue;
                if (eq_sponsor_id[eq] == dyn_a && eq_price[eq] > 0) {
                    int target_eq = 0;
                    for (int t = 1; t <= loaded_equity_count; t++) {
                        if (eq_sponsor_id[t] == dyn_b && eq_price[t] > 0) {
                            target_eq = t;
                            break;
                        }
                    }
                    if (target_eq != 0) {
                        if (eq_shares_shorted[eq] > 0) {
                            int settle = eq_price[eq] * eq_shares_shorted[eq];
                            c_credits[0] -= settle;
                            if (liquidate_negative_ledger()) return;
                            eq_shares_shorted[eq] = 0;
                            char s_msg[128];
                            snprintf(s_msg, sizeof(s_msg),
                                     ANSI_COLOR_YELLOW ">> [%s] Delisted — open Wind-Sales auto-settled (-%d cr)." ANSI_COLOR_RESET, eq_ticker[eq],
                                     settle);
                            push_event(EVENT_SYS_MSG, -1, -1, 0, s_msg);
                        }
                        int prev_tp = eq_price[target_eq];
                        eq_price[target_eq] += (eq_price[eq] * 3) / 4;
                        if (eq_history) record_candle(eq_history[target_eq], &eq_hist_count[target_eq], prev_tp, eq_price[target_eq]);
                        eq_earnings[target_eq] += eq_earnings[eq];
                        eq_shares_owned[target_eq] += eq_shares_owned[eq];
                        eq_shares_owned[eq] = 0;
                        eq_price[eq] = 0;
                        eq_earnings[eq] = 0;
                        if (eq < 256) {
                            eq_next_drift[eq] = 0;
                            eq_outlook_known[eq] = 0;
                        }
                        eq_div_per_share[target_eq] += (eq_div_per_share[eq] / 2);
                        eq_div_per_share[eq] = 0;
                    }
                }
            }
            recalc_all_heroes();
        }
    }
    for (int i = 1; i <= loaded_equity_count && i < 256; i++) {
        eq_outlook_known[i] = 0;
        eq_next_drift[i] = (eq_price[i] > 0) ? roll_equity_drift(i) : 0;
    }
    int outlook_eq = get_sector_controlling_equity(active_quest.location_id);
    if (expedition_telemetry >= 100 && outlook_eq > 0) {
        eq_outlook_known[outlook_eq] = 1;
        int sig = get_equity_outlook_signal(outlook_eq);
        char obark[256];
        if (sig == OUTLOOK_BUY) {
            snprintf(obark, sizeof(obark),
                     ANSI_COLOR_GREEN ">> [ SECTOR OUTLOOK: [%s] -> BUY ] Strong ground output. Stock projected UP next cycle." ANSI_COLOR_RESET,
                     eq_ticker[outlook_eq]);
        } else if (sig == OUTLOOK_SELL) {
            snprintf(obark, sizeof(obark),
                     ANSI_COLOR_RED
                     ">> [ SECTOR OUTLOOK: [%s] -> SELL ] Supply strain on the ground. Stock projected DOWN next cycle (Sell / "
                     "Wind-Sale)." ANSI_COLOR_RESET,
                     eq_ticker[outlook_eq]);
        } else {
            snprintf(obark, sizeof(obark),
                     ANSI_COLOR_YELLOW
                     ">> [ SECTOR OUTLOOK: [%s] -> HOLD ] Steady ground operations. Stock projected FLAT next cycle." ANSI_COLOR_RESET,
                     eq_ticker[outlook_eq]);
        }
        push_event(EVENT_SYS_MSG, -1, -1, 0, obark);
    }
    expedition_telemetry = 0;

    for (int i = 0; i < MAX_HQ_SLOTS; i++) {
        int f_id = hq_slots_active[i];
        int lvl = hq_slots_level[i];
        if (f_id <= 0 || f_id >= MAX_FACILITIES || lvl < 0 || lvl >= MAX_FACILITY_LEVELS) continue;

        if (fac_effect_type[f_id] == 3) {
            int item_id = fac_target_item[f_id];
            int qty = fac_effect_val[f_id][lvl];
            if (item_id > 0 && item_id < MAX_ITEMS && qty > 0) {
                hq_cargo[item_id] += qty;
                char bark[128];
                snprintf(bark, sizeof(bark), ANSI_COLOR_CYAN ">> [ %s ] Produced +%d %s for the Factorium Depot." ANSI_COLOR_RESET, fac_name[f_id],
                         qty, item_name[item_id]);
                push_event(EVENT_SYS_MSG, -1, -1, 0, bark);
            }
        }
        if (fac_lua_hook && fac_lua_hook[f_id][0] != '\0') {
            broadcast_lua_event(fac_lua_hook[f_id], lvl + 1);
        }
    }

    int stress_rel = get_facility_bonus(7);
    if (stress_rel > 0) {
        for (int e = 1; e < MAX_ENTITIES; e++) {
            if (c_crew_active[e] == 1 && c_crew_stress[e] > 0) {
                bool in_party = false;
                for (int p = 0; p < MAX_COMBAT_SLOTS; p++) {
                    if (active_party[p] == e) in_party = true;
                }
                if (!in_party) {
                    c_crew_stress[e] -= stress_rel;
                    if (c_crew_stress[e] < 0) c_crew_stress[e] = 0;
                }
            }
        }
    }
    broadcast_lua_event("on_debrief_end", mission_success);
    broadcast_lua_event("on_audit_tick", global_debt_cycle);
    generate_quest_board();
}

int get_panopticon_lock() {
    int locked_level = -1;
    if (!active_mandate_timers || !mand_panopticon_lock) return -1;
    for (int i = 0; i < MAX_MANDATES; i++) {
        if (active_mandate_timers[i] > 0 && mand_panopticon_lock[i] != -1) {
            locked_level = mand_panopticon_lock[i];
        }
    }
    return locked_level;
}

void update_embark_logic(float dt, int cmd) {
    (void)dt;
    if (cmd == -999) return;

    if (selected_embark_loc == 0) {
        if (cmd == 0) {
            current_state = STATE_HQ;
            menu_page = 0;
        } else if (cmd == 91 && menu_page > 0) {
            menu_page--;
        } else if (cmd == 92) {
            menu_page++;
        } else if (cmd >= 1 && cmd < MAX_LOCATIONS && strlen(loc_name[cmd]) > 0) {
            selected_embark_loc = cmd;
            menu_page = 0;
            generate_location_contracts(cmd);
        }
    } else {
        if (cmd == 0) {
            selected_embark_loc = 0;
            menu_page = 0;
        } else if (cmd >= 1 && cmd <= active_quest_count) {
            int q_idx = cmd - 1;
            if (quest_board[q_idx].active == 1) {
                active_quest = quest_board[q_idx];
                quest_board[q_idx].active = 0;
                selected_embark_loc = 0;
                is_extraction = 0;
                boss_spawned = 0;
                objective_fight_active = 0;
                objective_haul_pending = 0;
                expedition_telemetry = 0;
                generate_derelict_grid();

                if (get_facility_bonus(2) > 0) {
                    grid_scouted = 1;
                    push_event(EVENT_SYS_MSG, -1, -1, 0, ANSI_COLOR_CYAN ">> [ AUGUR SPIRE ] Outland routes and hazards mapped." ANSI_COLOR_RESET);
                }
                for (int i = 0; i < MAX_HQ_SLOTS; i++) {
                    int f_id = hq_slots_active[i];
                    int lvl = hq_slots_level[i];
                    if (f_id > 0 && f_id < MAX_FACILITIES && fac_effect_type[f_id] == 5 && lvl >= 0 && lvl < MAX_FACILITY_LEVELS) {
                        int item_id = fac_target_item[f_id];
                        int qty = fac_effect_val[f_id][lvl];
                        if (item_id > 0 && item_id < MAX_ITEMS && qty > 0) {
                            ship_cargo[item_id] += qty;
                            char bark[128];
                            snprintf(bark, sizeof(bark), ANSI_COLOR_GREEN ">> [ %s ] Loaded +%d %s for deployment." ANSI_COLOR_RESET, fac_name[f_id],
                                     qty, item_name[item_id]);
                            push_event(EVENT_SYS_MSG, -1, -1, 0, bark);
                        }
                    }
                }
                broadcast_lua_event("on_expedition_start", active_quest.location_id);
                init_mission_momentum();
                distance_remaining = active_quest.distance;
                exped_state = EXPED_EVAL_NODE;
                menu_page = 0;

                current_state = STATE_TRANSIT;
                audio_play_sfx("extract_dock");
                push_event(EVENT_SYS_MSG, -1, -1, 0, ">> Vanguard deployed. Breaching the Outlands perimeter.");
            }
        }
    }
    save_game();
}

void update_return_transit_logic(float dt, int cmd) {
    (void)dt;
    if (cmd == -999) return;

    int current_cargo = 0;
    for (int i = 1; i < MAX_ITEMS; i++) current_cargo += ship_cargo[i];

    if (current_cargo > ship_max_cargo) {
        if (cmd == 91 && menu_page > 0) {
            menu_page--;
        } else if (cmd == 92) {
            menu_page++;
        } else if (cmd > 0 && cmd < MAX_ITEMS && ship_cargo[cmd] > 0) {
            ship_cargo[cmd]--;
            char msg[128];
            snprintf(msg, sizeof(msg), "Jettisoned 1 %s into the void.", item_name[cmd]);
            push_event(EVENT_SYS_MSG, -1, -1, 0, msg);
        } else if (cmd == 1) {
            push_event(EVENT_SYS_MSG, -1, -1, 0, ">> WARNING: Mass limit exceeded! You MUST jettison excess payload!");
        }
    } else if (debrief_review_mode) {
        if (cmd == 91 && menu_page > 0)
            menu_page--;
        else if (cmd == 92)
            menu_page++;
        else if (cmd == 1 || cmd == 0) {
            debrief_review_mode = false;
            menu_page = 0;
            current_state = STATE_HQ;
        }
    } else {
        if (cmd == 1) {
            for (int i = 0; i < MAX_LOG_LINES; i++) sys_log[i][0] = '\0';
            expedition_debriefing(is_extraction);
            is_extraction = 0;
            if (current_state == STATE_RETURN_TRANSIT) {
                current_state = STATE_HQ;
                current_hq_state = HQ_MAIN;
                save_game();
                current_state = STATE_RETURN_TRANSIT;
                debrief_review_mode = true;
                menu_page = 0;
            } else {
                save_game();
            }
        }
    }
}
