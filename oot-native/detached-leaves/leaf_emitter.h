#pragma once

#include "leaf_sim.h"

namespace leaves {
// RNG visual e distribuicao portados de DetachedLeaves.cpp. Nao usa RNG do jogo.
class Emitter {
  public:
    void Reset(int scene);
    void BushCut(Pool& pool, Vec3 position, float scale);
    void TreeLeaf(Pool& pool, Vec3 position, float yaw, bool yellow);

  private:
    float Random();
    void Emit(Pool& pool, Vec3 position, Kind kind, float scale, float yaw, bool bush);
    std::uint32_t randomState = 0x4c454146U;
};
}
