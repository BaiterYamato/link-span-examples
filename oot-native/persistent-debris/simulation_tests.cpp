#include <iostream>
#define CHECK(condition) do { if (!(condition)) { std::cerr << __FILE__ << ":" << __LINE__ << ": " #condition "\n"; return 1; } } while (false)

#include "rigid_debris.h"
#include <limits>
#include <memory>
int main() {
    auto a = std::make_unique<rigid_debris::Pool>();
    auto b = std::make_unique<rigid_debris::Pool>();
    rigid_debris::Spawn spawn;
    spawn.position = {0, 100, 0};
    spawn.velocity = {5, 0, 0};
    auto ia = a->Insert(spawn), ib = b->Insert(spawn);
    CHECK(ia != rigid_debris::Pool::invalid && ia == ib);
    for (int i=0; i<10; ++i) {
        a->Step({}); b->Step({});
        CHECK(a->Get(ia).position.x == b->Get(ib).position.x);
        CHECK(a->Get(ia).position.y == b->Get(ib).position.y);
    }
    CHECK(a->Get(ia).position.y < 100);
    spawn.mass = -1;
    CHECK(a->Insert(spawn) == rigid_debris::Pool::invalid);
    spawn.mass = 1;
    spawn.position.x = std::numeric_limits<float>::quiet_NaN();
    CHECK(a->Insert(spawn) == rigid_debris::Pool::invalid);
    spawn.position.x = 0;
    for (std::size_t i=0; i<rigid_debris::Pool::capacity+5; ++i) a->Insert(spawn);
    CHECK(a->Count() == rigid_debris::Pool::capacity);
    a->Reset();
    CHECK(a->Count() == 0);
    return 0;
}
