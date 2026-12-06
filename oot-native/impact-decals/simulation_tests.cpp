#include <iostream>
#define CHECK(condition) do { if (!(condition)) { std::cerr << __FILE__ << ":" << __LINE__ << ": " #condition "\n"; return 1; } } while (false)

#include "decal_pool.h"
int main() {
    decals::Pool a,b;
    CHECK(a.Synchronize(1,2,3) && b.Synchronize(1,2,3));
    for (std::size_t i=0;i<decals::Capacity+4;++i) {
        decals::Vec3 pos{static_cast<float>(i),0,0}, normal{0,1,0};
        CHECK(a.Insert(pos,normal,1,decals::Kind::Sword,5,1));
        CHECK(b.Insert(pos,normal,1,decals::Kind::Sword,5,1));
    }
    CHECK(a.Count()==decals::Capacity && b.Count()==decals::Capacity);
    CHECK(a.Publish().data == b.Publish().data);
    CHECK(!a.Insert({0,0,0},{0,0,0},1,decals::Kind::Sword,5,1));
    CHECK(!a.Insert({0,0,0},{0,1,0},-1,decals::Kind::Sword,5,1));
    auto frame=a.Publish().data;
    a.Step(1,true);
    CHECK(a.Publish().data==frame);
    a.Step(6);
    CHECK(a.Count()==0);
    CHECK(a.Synchronize(1,3,3));
    a.Reset();
    CHECK(a.Count()==0);
    return 0;
}
