#include <iostream>
#define CHECK(condition) do { if (!(condition)) { std::cerr << __FILE__ << ":" << __LINE__ << ": " #condition "\n"; return 1; } } while (false)

#include "hat_chain.h"
#include <cmath>
#include <limits>
int main() {
    hat::Chain a, b;
    hat::Input in;
    a.Step(in); b.Step(in);
    for (int i = 0; i < 80; ++i) {
        in.root.position.x += 0.3f;
        in.wind = {10, 0, 4};
        const auto& x = a.Step(in);
        const auto& y = b.Step(in);
        CHECK(std::abs(x.tip.x-y.tip.x) < 1e-6f);
        CHECK(std::abs(x.tip.y-y.tip.y) < 1e-6f);
        CHECK(std::isfinite(x.tip.x) && std::isfinite(x.tip.y));
        CHECK(std::abs(hat::Length(x.tip - in.root.position)-15.0f) < 0.01f);
    }
    auto before = a.Read().tip;
    in.paused = true;
    in.root.position.x += 500;
    CHECK(a.Step(in).tip.x == before.x);
    in.paused = false;
    in.root.position.x = std::numeric_limits<float>::quiet_NaN();
    CHECK(a.Step(in).tip.x == before.x);
    in.root.position = {};
    a.Clear(); a.Step(in);
    b.Clear(); b.Step(in);
    CHECK(a.Read().tip.x == b.Read().tip.x);
    CHECK(a.Read().tip.y == b.Read().tip.y);
    return 0;
}
