#ifndef STATE_HQ_H
#define STATE_HQ_H

void system_market_tick(void);
void system_recruit_hero(void);
void print_active_party(void);
void unequip_reliquary(int entity_id, int slot_num);
void equip_reliquary(int entity_id, int slot_num, int req_id);
void apply_cybernetic_graft(int entity_id, int graft_id);
int get_active_facility_level(int effect_type);
int get_facility_bonus(int effect_type);
void update_hq_logic(float dt, int cmd);
int get_discounted_cost(int base_cost, int effect_type);
int get_patent_bonus(int patent_type);

#endif