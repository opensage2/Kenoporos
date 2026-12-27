#ifndef STATE_COMBAT_H
#define STATE_COMBAT_H

#include "ecs_globals.h"

void apply_damage(int target_id, int damage, const char* target_name);
void shift_entity(int entity_id, int move_amount);
void execute_attack(int attacker_id, int target_id, int skill_id, const char* target_name);
void execute_heal(int healer_id, int target_id, int skill_id, const char* target_name);
void roll_for_mutilation(int target_id, const char* target_name);
void recycle_combat_entities(void);
void resolve_curio(int c_idx, int actor_id, int item_used);
void update_expedition_logic(float dt, int cmd);
void check_roster_attrition(void);
void process_active_statuses(int entity_id);
void apply_stress(int id, int amount);

#endif