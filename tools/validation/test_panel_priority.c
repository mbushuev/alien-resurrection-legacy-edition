#include "panel_priority.h"
#include <assert.h>

int main(void) {
    assert(sizeof(PanelLight)==64);
    assert(panel_rows(24)==4 && panel_rows(25)==4 && panel_rows(32)==4);
    assert(panel_rows(33)==8 && panel_rows(124)==16 && panel_rows(129)==32);
    unsigned level[PANEL_CACHE]={0};
    for (unsigned n=0;n<=PANEL_CACHE;n++) {
        unsigned rows=panel_rows(n);
        assert(rows>=4 && rows*PANEL_COLS>=n);
        assert(!(rows & (rows-1)) && rows*PANEL_TILE<=8192);
        for (unsigned i=0;i<n;i++) {
            level[i]=panel_step(level[i],true,i+1==n,true);
            assert(level[i]==PANEL_FADE_STEPS);
            assert(i/PANEL_COLS<rows);
        }
    }
    // Closing one door removes just that fixture, including on a split draw.
    level[24]=panel_step(level[24],false,false,false);
    assert(level[24]==0 && level[23]==PANEL_FADE_STEPS && level[25]==PANEL_FADE_STEPS);
    for (unsigned i=1;i<=PANEL_FADE_STEPS;i++) {
        level[24]=panel_step(level[24],true,false,true);
        assert(level[24]==i && panel_step(i,true,false,false)==i);
    }
    return 0;
}
