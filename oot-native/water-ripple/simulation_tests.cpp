#include <iostream>
#define CHECK(condition) do { if (!(condition)) { std::cerr << __FILE__ << ":" << __LINE__ << ": " #condition "\n"; return 1; } } while (false)

#include "water_ripple_field.h"
#include <cmath>
#include <limits>
#include <stdexcept>
#include <vector>
int main() {
    water::Config cfg;
    cfg.side=16;
    cfg.edgeCells=2;
    water::Field a(cfg), b(cfg);
    CHECK(a.Inject(0,0,30,40) && b.Inject(0,0,30,40));
    for (int i=0;i<30;++i) { a.Step(); b.Step(); }
    CHECK(a.Steps()==30 && a.SampleHeight(0,0)==b.SampleHeight(0,0));
    CHECK(std::isfinite(a.SampleHeight(0,0)));
    CHECK(!a.Inject(0,0,-1,40));
    CHECK(!a.Inject(std::numeric_limits<float>::quiet_NaN(),0,30,40));
    std::vector<float> shortBuffer(1);
    CHECK(!a.PackTexture(shortBuffer));
    a.Reset();
    CHECK(a.Steps()==0 && a.SampleHeight(0,0)==0);
    bool rejected=false;
    try { auto bad=cfg; bad.side=0; water::Field invalid(bad); }
    catch (const std::invalid_argument&) { rejected=true; }
    CHECK(rejected);
    return 0;
}
