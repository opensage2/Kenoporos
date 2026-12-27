#ifndef STATE_NAV_H
#define STATE_NAV_H

void generate_quest_board(void);
void generate_derelict_grid(void);
void expedition_debriefing(int mission_success);
void cycle_orbital_mandates(void);
int get_stacked_mult(int base_val, int mult_type);
int get_panopticon_lock(void);
void process_relic_xp(int entity_id, int xp_amount);
void update_embark_logic(float dt, int cmd);
void update_return_transit_logic(float dt, int cmd);
void generate_location_contracts(int loc_id);
int get_location_tax_rate(int loc_id, int* out_eq_id);

#define OUTLOOK_NONE 0
#define OUTLOOK_BUY  1
#define OUTLOOK_HOLD 2
#define OUTLOOK_SELL -1

extern int eq_next_drift[256];
extern int eq_outlook_known[256];
int get_sector_controlling_equity(int loc_id);
void init_equity_outlooks(void);
int get_equity_outlook_signal(int eq_id);
#endif