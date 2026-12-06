#include "leaf_emitter.h"
#include <algorithm>
#include <cmath>

namespace leaves {
void Emitter::Reset(int scene) {
    randomState = 0x4c454146U ^ static_cast<std::uint32_t>(scene);
    if (randomState == 0) {
        randomState = 1;
    }
}

float Emitter::Random() {
    randomState ^= randomState << 13;
    randomState ^= randomState >> 17;
    randomState ^= randomState << 5;
    return static_cast<float>(randomState >> 8) / 16777216.0f;
}

void Emitter::Emit(Pool& pool, Vec3 pos, Kind kind, float scale, float yaw, bool bush) {
    Spawn spawn;
    spawn.position = { pos.x + (Random() - 0.5f) * 14, pos.y + (bush ? 10 + Random() * 8 : 0),
                       pos.z + (Random() - 0.5f) * 14 };
    spawn.velocity = { (Random() - 0.5f) * 65, bush ? 30 + Random() * 40 : -10, (Random() - 0.5f) * 65 };
    spawn.yaw = yaw;
    spawn.phase = Random() * 2 * Pi;
    spawn.spin = (Random() - 0.5f) * 1.8f;
    spawn.scale = scale;
    spawn.kind = kind;
    pool.Insert(spawn);
}

void Emitter::BushCut(Pool& pool, Vec3 position, float scale) {
    if (!Finite(position) || !std::isfinite(scale) || scale <= 0) {
        return;
    }
    const float size = std::clamp(scale / 0.4f, 0.3f, 1.5f);
    for (int i = 0; i < 12; ++i) {
        const float leafScale = (0.14f + Random() * 0.10f) * size;
        const float yaw = Random() * 2 * Pi;
        Emit(pool, position, Kind::Bush, leafScale, yaw, true);
    }
}

void Emitter::TreeLeaf(Pool& pool, Vec3 position, float yaw, bool yellow) {
    if (!Finite(position) || !std::isfinite(yaw)) {
        return;
    }
    Emit(pool, position, yellow ? Kind::Yellow : Kind::Green, 0.12f, yaw, false);
}
}
