// Standalone. Build with -Isrc/render.
#include "light_cell.h"
#include <assert.h>
#include <math.h>

int main(void) {
    const uint32_t cells[][2] = {
        {0xfff60002u, 1u | (2u << 16)}, // z < -10
        {3, 0x80000001u},
        {0x00140001u, 3u | (4u << 16)}, // y < 20
        {3, 0}, {3, 7}
    };
    float q[3][3] = {{8,2,-11}, {1,25,-20}, {-4,8,-14}};
    uint32_t m = 0;
    assert(light_cell_mask(cells,5,q,&m) && m == 0x80000001u);
    q[2][2] = -10.125f;
    assert(!light_cell_mask(cells,5,q,&m));
    q[2][2] = 0;
    assert(!light_cell_mask(cells,5,q,&m));
    q[0][2] = q[1][2] = 0;
    assert(!light_cell_mask(cells,5,q,&m));
    q[1][1] = 0;
    assert(light_cell_mask(cells,5,q,&m) && !m);
    q[0][1] = q[1][1] = q[2][1] = 21;
    assert(light_cell_mask(cells,5,q,&m) && m == 7);
    assert(!light_cell_mask(cells,4,q,&m));
    q[1][1] = NAN;
    assert(!light_cell_mask(cells,5,q,&m));
    const uint32_t loop[][2] = {{0,0}};
    assert(!light_cell_mask(loop,1,q,&m));
    return 0;
}
