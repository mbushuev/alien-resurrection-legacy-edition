#pragma once
#include <stdbool.h>
#include <stdint.h>

extern bool g_legacy_60, g_legacy_balance;
bool legacy_gameplay(void);
bool legacy_hatched(uint32_t obj);
void legacy_save_budget(uint32_t *mask, uint32_t *work);
void legacy_load_budget(uint32_t mask, uint32_t work);
bool legacy_skip_contact(void);
