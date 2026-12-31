#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <assert.h>
#include "../../src/platform/win32_frame_cpu.h"
#endif

int main(void) {
#ifdef SYSTEM_CPU_SET_INFORMATION_PARKED
    SYSTEM_CPU_SET_INFORMATION set[6] = {0};
    ULONG ids[64];
    for (unsigned i = 0; i < 6; ++i) {
        set[i].Size = sizeof(*set);
        set[i].Type = CpuSetInformation;
        set[i].CpuSet.Id = 31 + i;
        set[i].CpuSet.CoreIndex = i / 2;
    }
    assert(!frame_cpu_ids(set, sizeof(set), ids));
    set[2].CpuSet.EfficiencyClass = 7;
    set[3].CpuSet.EfficiencyClass = 7;
    // Two siblings on one core are not sufficient.
    assert(!frame_cpu_ids(set, sizeof(set), ids));
    set[4].CpuSet.EfficiencyClass = 7;
    set[5].CpuSet.EfficiencyClass = 7;
    set[5].CpuSet.Parked = TRUE;
    assert(frame_cpu_ids(set, sizeof(set), ids) == 3);
    assert(ids[0] == 33 && ids[1] == 34 && ids[2] == 35);
    set[0].CpuSet.Group = 1;
    assert(!frame_cpu_ids(set, sizeof(set), ids));
    set[0].CpuSet.Group = 0;
    set[2].CpuSet.Allocated = TRUE;
    assert(!frame_cpu_ids(set, sizeof(set), ids));
    set[2].CpuSet.Allocated = FALSE;
    set[4].CpuSet.EfficiencyClass = 8;
    assert(!frame_cpu_ids(set, sizeof(set), ids));
    set[4].CpuSet.EfficiencyClass = 7;
    assert(!frame_cpu_ids(set, sizeof(set) - 1, ids));
    set[0].Size = 0;
    assert(!frame_cpu_ids(set, sizeof(set), ids));
#endif
    return 0;
}
