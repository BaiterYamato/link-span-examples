// impact-decals contra o host falso do contrato V1: eventos observados, b7 por interesse, época e unload.
#include "decals_core.h"
#include "fake_host.h"

using namespace fake;

namespace {
float Count(const Host& host) {
    const Resource* r = host.FindResource(impact_decals::DecalsSnapshotName);
    if (!r || !r->has || r->published != sizeof(decals::Frame))
        return -1;
    float count = 0;
    std::memcpy(&count, r->bytes.data(), sizeof(count));
    return count;
}
ShipOotEffectHookV1 Explosion(float x, float y, float z) {
    auto e = Effect(LINKSPAN_OOT_EFFECT_EXPLOSION);
    e.event.explosion.position[0] = x;
    e.event.explosion.position[1] = y;
    e.event.explosion.position[2] = z;
    return e;
}
// Chão em y = 0 (BGCHECK_SCENE do A3) para sondas que descem; resto sem colisão.
bool FloorLine(const float* from, const float* to, uint32_t, ShipOotWorldHitV1& hit) {
    if (!(from[1] > 0 && to[1] <= 0))
        return false;
    const float t = from[1] / (from[1] - to[1]);
    hit.hit = 1;
    hit.pos[0] = from[0] + (to[0] - from[0]) * t;
    hit.pos[1] = 0;
    hit.pos[2] = from[2] + (to[2] - from[2]) * t;
    hit.normal[1] = 1;
    hit.bg_id = 0x7FFF;
    return true;
}
} // namespace

int main() {
    Host host;
    Mod& mod = host.AddMod(impact_decals::ModId);
    impact_decals::Provider provider;
    CHECK(host.Init(mod, [&](const ShipNativeRuntime* rt) { return provider.Init(rt); }) == SHIP_NATIVE_OK);
    CHECK(mod.acquireCalls == 1);
    const HookEntry* effect = host.FindHook(mod, LINKSPAN_OOT_HOOK_EFFECT);
    const HookEntry* tick = host.FindHook(mod, LINKSPAN_OOT_HOOK_PLAY_UPDATE);
    CHECK(effect && effect->mode == SHIP_NATIVE_HOOK_OBSERVE);
    CHECK(tick && tick->mode == SHIP_NATIVE_HOOK_OBSERVE && tick->phase == SHIP_NATIVE_HOOK_AFTER &&
          tick->priority == LINKSPAN_OOT_TICK_PRIORITY_SURFACE);
    host.line = FloorLine;

    // Sem interesse no b7: nada é simulado nem publicado; o original sempre roda.
    auto bomb = Explosion(10, 20, 30);
    CHECK(host.Effect(bomb) && bomb.consumed == 0);
    CHECK(provider.Count() == 0 && Count(host) == -1);

    // Pack ativo liga o binding: a explosão deixa uma marca no chão (só a sonda para baixo acerta).
    host.graphNames.push_back(impact_decals::DecalsSnapshotName);
    host.Tick();
    CHECK(Count(host) == 0);
    bomb = Explosion(10, 20, 30);
    CHECK(host.Effect(bomb) && bomb.consumed == 0);
    CHECK(provider.Count() == 1 && Count(host) == 1);
    const auto* snapshot = host.FindResource(impact_decals::DecalsSnapshotName);
    CHECK(snapshot->desc.schema_version == 1 && snapshot->desc.byte_count == sizeof(decals::Frame));
    decals::Frame published{};
    std::memcpy(&published, snapshot->bytes.data(), sizeof(published));
    const std::array<float, 4> scorchPosition{ 10.0f, 0.0f, 30.0f, 44.0f };
    CHECK(published.data[1] == scorchPosition);
    CHECK(published.data[2][1] == 1.0f &&
          published.data[2][3] == static_cast<float>(decals::Kind::Scorch) && published.data[3][1] > 0.0f);
    // Mesma explosão logo depois: deduplicada por Recent.
    bomb = Explosion(10, 20, 30);
    host.Effect(bomb);
    CHECK(provider.Count() == 1);

    // Varrida da espada: DynaPoly (ID 50) e superfície tipo 6 não acrescentam marcas ao b7.
    auto sweep = Effect(LINKSPAN_OOT_EFFECT_SWORD_SWEEP);
    sweep.event.sword_sweep.from[0] = 200;
    sweep.event.sword_sweep.from[1] = 10;
    sweep.event.sword_sweep.to[0] = 200;
    sweep.event.sword_sweep.to[1] = -10;
    host.line = [](const float* f, const float* t, uint32_t s, ShipOotWorldHitV1& hit) {
        FloorLine(f, t, s, hit);
        hit.bg_id = 50;
        return true;
    };
    CHECK(host.Effect(sweep) && sweep.consumed == 0);
    CHECK(provider.Count() == 1 && Count(host) == 1);
    host.line = [](const float* f, const float* t, uint32_t s, ShipOotWorldHitV1& hit) {
        FloorLine(f, t, s, hit);
        hit.floor_type = 6;
        return true;
    };
    CHECK(host.Effect(sweep) && sweep.consumed == 0);
    CHECK(provider.Count() == 1 && Count(host) == 1);
    host.line = FloorLine;
    CHECK(host.Effect(sweep) && sweep.consumed == 0);
    CHECK(provider.Count() == 2 && Count(host) == 2);

    // Pausa: evento ignorado.
    host.frame.paused = 1;
    bomb = Explosion(400, 20, 400);
    host.Effect(bomb);
    CHECK(provider.Count() == 2);
    host.frame.paused = 0;

    // Época antiga durante o evento: publish FAILURE, revisão anterior preservada, marcas da cena velha descartadas.
    const uint64_t revision = host.FindResource(impact_decals::DecalsSnapshotName)->revision;
    host.envEpoch = host.epoch;
    host.epoch += 1;
    bomb = Explosion(-300, 20, -300);
    host.Effect(bomb);
    CHECK(host.publishFailures >= 1);
    CHECK(host.FindResource(impact_decals::DecalsSnapshotName)->revision == revision);
    CHECK(provider.Count() == 0);
    host.envEpoch = 0;
    host.Tick();
    CHECK(Count(host) == 0); // época nova publica vazio

    // Troca de sala zera o pool (Synchronize por época, cena e sala).
    bomb = Explosion(10, 20, 30);
    host.Effect(bomb);
    CHECK(provider.Count() == 1);
    host.frame.room_id = 2;
    host.Tick();
    CHECK(provider.Count() == 0);

    // Unload: hooks e b7 somem; eventos não chegam; release devolve INVALID_ARGUMENT.
    host.Unload(mod);
    provider.Shutdown();
    CHECK(provider.ReleaseStatus() == SHIP_NATIVE_INVALID_ARGUMENT);
    CHECK(host.HookCount(mod) == 0 && !host.FindResource(impact_decals::DecalsSnapshotName));
    bomb = Explosion(10, 20, 30);
    CHECK(host.Effect(bomb));
    CHECK(provider.Count() == 0);
    std::puts("impact-decals: contrato ok");
    return 0;
}
