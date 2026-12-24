#include "../packaging/ios/PacingObservation.h"
#include <assert.h>
int main(void) {
    G3PaceObservation p={0};
    G3PaceWindowStats w;
    double p95,max;
    g3PacePresented(&p,1,0,10.05); // feedback can arrive unordered
    g3PacePresented(&p,1,0,10.01);
    g3PacePresented(&p,1,0,10.02);
    g3PacePresented(&p,1,0,10.02);
    g3PacePresented(&p,1,0,0);
    assert(g3PaceTake(&p,&w));
    assert(w.actualCount==3 && w.duplicateTime==1 && w.zeroTime==1);
    assert(g3PaceActualIntervals(&w,&p95,&max) && fabs(p95-30)<1e-8 && fabs(max-30)<1e-8);
    g3PacePresented(&p,2,0,50);
    assert(g3PaceTake(&p,&w) && !g3PaceActualIntervals(&w,&p95,&max));
    for(unsigned i=1;i<=G3PaceDeltaMax+1;++i) g3PacePresented(&p,3,0,i);
    assert(g3PaceTake(&p,&w) && w.actualOverflow && !g3PaceActualIntervals(&w,&p95,&max));
}
