#include <iostream>
#define CHECK(condition) do { if (!(condition)) { std::cerr << __FILE__ << ":" << __LINE__ << ": " #condition "\n"; return 1; } } while (false)

#include "leaf_sim.h"
#include "leaf_emitter.h"
int main() {
    leaves::Pool a,b;
    leaves::Spawn spawn;
    spawn.position.y = 100;
    auto ia=a.Insert(spawn), ib=b.Insert(spawn);
    CHECK(ia < leaves::Capacity && ia==ib);
    leaves::Winds winds{};
    for (int i=0; i<20; ++i) {
        a.Step({},winds); b.Step({},winds);
        CHECK(a.Items()[ia].position.y == b.Items()[ib].position.y);
    }
    CHECK(a.Items()[ia].position.y < 100);
    auto pos=a.Items()[ia].position;
    a.Step({},winds,true);
    CHECK(a.Items()[ia].position.y == pos.y);
    spawn.scale=-1;
    CHECK(a.Insert(spawn)==leaves::Capacity);
    spawn.scale=0.04f;
    for (std::size_t i=0;i<leaves::Capacity+5;++i) a.Insert(spawn);
    CHECK(a.Count()==leaves::Capacity);
    a.Reset();
    CHECK(a.Count()==0);
    leaves::Emitter first, second;
    first.Reset(42); second.Reset(42);
    first.BushCut(a, {1,2,3}, 0.4f);
    b.Reset();
    second.BushCut(b, {1,2,3}, 0.4f);
    CHECK(a.Count()==12 && b.Count()==12);
    CHECK(a.Items()[0].position.x==b.Items()[0].position.x);
    CHECK(a.Items()[0].velocity.y==b.Items()[0].velocity.y);
    CHECK(a.Items()[0].scale==b.Items()[0].scale);
    return 0;
}
