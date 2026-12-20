#include "Harness.h"

static test::Suite basics ("processor basics", []
{
    StMbProcessor p;
    p.setPlayConfigDetails (2, 2, 48000.0, 512);
    p.prepareToPlay (48000.0, 512);
    test::designState (p);
    test::runMusic (p, 20);
    test::check (p.isBandUsed (3) && ! p.isBandUsed (4), "the design state uses four bands");
});
