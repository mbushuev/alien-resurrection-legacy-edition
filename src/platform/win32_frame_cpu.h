/* Soft CPU selection for the foreground simulation thread on hybrid PCs.
 * Windows headers must be included first. Leave homogeneous and multi-group
 * systems, external affinity policy and reserved CPUs alone. */
#pragma once
#ifdef SYSTEM_CPU_SET_INFORMATION_PARKED
static ULONG frame_cpu_ids(const SYSTEM_CPU_SET_INFORMATION *info, ULONG bytes,
                           ULONG ids[64]) {
    ULONG count = 0;
    unsigned low = 256, high = 0;
    BYTE first = 0;
    BOOL distinct = FALSE;
    while (bytes) {
        if (bytes < sizeof(*info) || info->Size < sizeof(*info) ||
            info->Size > bytes || info->Size % sizeof(ULONG)) return 0;
        if (info->Type == CpuSetInformation) {
            unsigned rank = info->CpuSet.EfficiencyClass;
            if (info->CpuSet.Group || info->CpuSet.AllFlags &
                (SYSTEM_CPU_SET_INFORMATION_ALLOCATED | SYSTEM_CPU_SET_INFORMATION_REALTIME))
                return 0;
            if (rank < low) low = rank;
            if (rank > high) {
                high = rank;
                count = 0;
                distinct = FALSE;
            }
            if (rank == high && !info->CpuSet.Parked) {
                if (count == 64) return 0;
                if (!count) first = info->CpuSet.CoreIndex;
                else if (info->CpuSet.CoreIndex != first) distinct = TRUE;
                ids[count++] = info->CpuSet.Id;
            }
        }
        bytes -= info->Size;
        info = (const SYSTEM_CPU_SET_INFORMATION *)((const BYTE *)info + info->Size);
    }
    return distinct && high > low ? count : 0;
}
#endif
