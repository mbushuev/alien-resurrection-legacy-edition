/* Host snapshots are separate from the PlayStation memory card. */
#pragma once
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum { SLOT_COUNT = 10, SLOT_WIDTH = 320, SLOT_HEIGHT = 180 };
typedef struct SlotInfo {
    bool occupied, valid, preview;
    unsigned level, section;
    char date[32], detail[112];
    uint8_t rgba[SLOT_WIDTH * SLOT_HEIGHT * 4];
} SlotInfo;

void slot_read(int index, bool backup, SlotInfo *info);
void slot_request(int index, bool load, bool backup);
int slot_finished(bool save, bool ok);
#ifdef __cplusplus
}
#endif
