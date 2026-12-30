#pragma once
#include <stdbool.h>

extern bool auriga_study, auriga_stress, auriga_stress_v1, auriga_displays;
bool auriga_lamp_on(void);
bool auriga_attached(void);
extern bool auriga_show, auriga_shot;
extern unsigned auriga_ticks, auriga_chapter;
enum { AURIGA_HALL, AURIGA_INCIDENT, AURIGA_CORRIDOR, AURIGA_DIVE };
bool auriga_pool(const char *name);
bool auriga_pool_active(void);
unsigned auriga_section(void);
unsigned auriga_duration(void);
unsigned auriga_room(void);
float auriga_fade(void);
void auriga_place(void);
unsigned auriga_ambush_start(void);
extern bool auriga_trace;
extern bool auriga_reference, auriga_hold, auriga_sweep;
const char *auriga_view_name(void);
unsigned auriga_total_ticks(void);
const char *auriga_name(void);
bool auriga_mark(void);
