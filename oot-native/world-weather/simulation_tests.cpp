#include <iostream>
#define CHECK(condition) do { if (!(condition)) { std::cerr << __FILE__ << ":" << __LINE__ << ": " #condition "\n"; return 1; } } while (false)

#include "wind_field.h"
#include "wet_surface_state.h"
int main() {
    WindField::State windA, windB;
    WindField::Input wind;
    wind.session=1; wind.scene=1; wind.direction={1,0,0}; wind.speed=255;
    windA.Step(wind); windB.Step(wind);
    for (unsigned i=1;i<=20;++i) {
        wind.tick=i;
        auto a=windA.Step(wind), b=windB.Step(wind);
        CHECK(a.velocityClock==b.velocityClock && a.offsetGust==b.offsetGust);
        CHECK(a.velocityClock[0]<=WindField::MaxSpeed);
    }
    auto before=windA.Step(wind);
    wind.tick++; wind.paused=true;
    CHECK(windA.Step(wind).velocityClock[3]==before.velocityClock[3]);
    wind.scene++; wind.paused=false;
    CHECK(windA.Step(wind).velocityClock[3]==0);
    wind.enabled=false;
    CHECK(windA.Step(wind).velocityClock[0]==0);
    WetSurface::State wetA,wetB;
    WetSurface::Input wet;
    wet.session=1; wet.scene=1; wet.outdoor=true; wet.rain=1;
    wetA.Step(wet); wetB.Step(wet);
    for (unsigned i=1;i<=20;++i) {
        wet.tick=i;
        auto a=wetA.Step(wet), b=wetB.Step(wet);
        CHECK(a.weather==b.weather);
        CHECK(a.weather[1]>=0 && a.weather[1]<=1);
    }
    auto now=wetA.Step(wet);
    CHECK(now.weather[1]>0);
    wet.tick++; wet.paused=true;
    CHECK(wetA.Step(wet).weather[1]==now.weather[1]);
    wet.scene++; wet.paused=false;
    CHECK(wetA.Step(wet).weather[1]==0);
    wet.session=0;
    CHECK(wetA.Step(wet).weather[0]==0);
    return 0;
}
