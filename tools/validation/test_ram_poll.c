/* Synthetic comparison with the four-instruction loop emitted by recomp.py.
 * Build with and without -DRECOMP_TRACE. No game inputs are required. */
#include "recomp.h"
#include <assert.h>
#include <stdio.h>

uint32_t g_cycle_scale;

static void check(unsigned addr, int64_t distance, unsigned carry, bool ram) {
    CPU actual = {.cycles=123, .next_event=123+distance, .cycle_acc=carry};
    CPU ref = actual;
    CPU *c = &ref;
#ifdef RECOMP_TRACE
    ram = false;
#endif
    if (ram && g_cycle_scale && g_cycle_scale <= 0xffffu && distance <= 0xfffff)
        while (c->cycles < c->next_event) ADD_CYCLES(4);
    repeat_ram_poll(&actual, addr);
    assert(actual.cycles == ref.cycles);
    assert(actual.cycle_acc == ref.cycle_acc);
    assert(actual.next_event == ref.next_event);
}

int main(void) {
    const unsigned scales[] = {0, 1, 3, 4, 7, 8, 11, 12, 16, 25, 32, 63, 65535, 65536};
    for (unsigned j=0; j<sizeof scales / sizeof *scales; ++j) {
        g_cycle_scale=scales[j];
        for (unsigned a=0; a<16; ++a) {
            for (int d=-2; d<=260; ++d)
                check(0x80000004u, d, a, true);
            check(0x007ffffcu, 571, a, true);
            check(0xa0010000u, 8371, a, true);
            check(0x00800000u, 63, a, false);
            check(0x1f800000u, 63, a, false);
            check(0xbf801000u, 63, a, false);
            check(0xc0000000u, 63, a, false);
            check(0x80000000u, 0x100000, a, true);
        }
    }
    puts("PASS RAM poll cycle and remainder equivalence");
}
