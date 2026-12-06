// water-ripple contra o host falso do contrato V1: b5/t4 por interesse, eventos observados, water_touches e unload.
#include "fake_host.h"
#include "water_core.h"

using namespace fake;

namespace {
ShipOotEffectHookV1 RippleAt(float x, float y, float z) {
    auto e = Effect(LINKSPAN_OOT_EFFECT_RIPPLE);
    e.event.water.position[0] = x;
    e.event.water.position[1] = y;
    e.event.water.position[2] = z;
    e.event.water.radius = 100;
    e.event.water.radius_max = 400;
    return e;
}
// Emissor falso com o id real do detached-leaves, na faixa CONSUMERS.
struct FakeLeaves {
    linkspan_contract::Snapshots owner;
    uint64_t resource = 0;
    Probe probe;
    linkspan_contract::Hooks hooks;
    std::vector<uint8_t> next;
    bool Start(Host& host, Mod& mod) {
        if (host.Init(mod, [&](const ShipNativeRuntime* rt) {
                return owner.Acquire(rt) && (resource = owner.Declare(water_ripple::LeafTouchesName,
                                                                      LINKSPAN_OOT_SNAPSHOT_BYTES, 2048, 1, 1, 2048))
                           ? SHIP_NATIVE_OK
                           : SHIP_NATIVE_FAILURE;
            }) != SHIP_NATIVE_OK)
            return false;
        probe.onTick = [this, &host]() {
            owner.Publish(resource, next.empty() ? nullptr : next.data(), static_cast<uint32_t>(next.size()),
                          host.epoch);
            next.clear();
        };
        return linkspan_contract::AddTick(hooks, &mod.runtime, LINKSPAN_OOT_TICK_PRIORITY_CONSUMERS,
                                          &Probe::Callback, &probe) == SHIP_NATIVE_OK;
    }
    void Touch(float x, float y, float z) {
        linkspan_contract::WaterTouchV1 t{ x, y, z, 20, 80 };
        const auto* p = reinterpret_cast<const uint8_t*>(&t);
        next.insert(next.end(), p, p + sizeof(t));
    }
};

void ReattachPublishesNeutral() {
    Host host;
    host.water = [](float, float, float& y) { y = 10; return true; };
    host.frame.player_position[1] = 12;
    Mod& mod = host.AddMod(water_ripple::ModId);
    water_ripple::Provider provider;
    CHECK(host.Init(mod, [&](const ShipNativeRuntime* rt) { return provider.Init(rt); }) == SHIP_NATIVE_OK);
    host.graphNames = { water_ripple::RippleSnapshotName, water_ripple::FieldSnapshotName };
    host.Tick();
    auto ring = RippleAt(0, 10, 0);
    host.Effect(ring); host.Tick();
    CHECK(provider.Active());
    const auto before5 = host.FindResource(water_ripple::RippleSnapshotName)->revision;
    const auto before4 = host.FindResource(water_ripple::FieldSnapshotName)->revision;
    host.graphNames.clear(); host.Tick();
    CHECK(!provider.HasField());
    // Mesmo sem água próxima e pausado, retomar o pack não pode reviver b5/t4 antigos.
    host.graphNames = { water_ripple::RippleSnapshotName, water_ripple::FieldSnapshotName };
    host.water = [](float, float, float&) { return false; };
    host.frame.paused = 1;
    host.Tick();
    const Resource* b5 = host.FindResource(water_ripple::RippleSnapshotName);
    const Resource* t4 = host.FindResource(water_ripple::FieldSnapshotName);
    CHECK(b5->revision > before5 && t4->revision > before4);
    CHECK(b5->bytes.size() == sizeof(water_ripple::Frame) && t4->bytes.size() == water_ripple::FieldBytes);
    water_ripple::Frame frame{}; std::memcpy(&frame, b5->bytes.data(), sizeof(frame));
    CHECK(frame.info[3] == 0.0f);
    for (const auto byte : t4->bytes) CHECK(byte == 0);
    host.Unload(mod); provider.Shutdown();
}

void FirstTouchAtDistance() {
    Host host;
    host.water = [](float, float, float& y) { y = 10; return true; };
    host.frame.player_position[0] = 5000; host.frame.player_position[1] = 12;
    Mod& mod = host.AddMod(water_ripple::ModId);
    Mod& leavesMod = host.AddMod("linkspan.detached_leaves");
    water_ripple::Provider provider; FakeLeaves leaves;
    CHECK(host.Init(mod, [&](const ShipNativeRuntime* rt) { return provider.Init(rt); }) == SHIP_NATIVE_OK);
    CHECK(leaves.Start(host, leavesMod));
    host.graphNames = { water_ripple::RippleSnapshotName, water_ripple::FieldSnapshotName };
    leaves.Touch(5000, 10, 0); host.Tick();
    CHECK(provider.Injections() == 1 && provider.Active());
    // Retomar e receber evento direto antes do primeiro tick também centraliza a grade.
    host.graphNames.clear(); host.Tick(); CHECK(!provider.HasField());
    host.graphNames = { water_ripple::RippleSnapshotName, water_ripple::FieldSnapshotName };
    host.frame.player_position[0] = 10000;
    auto ring = RippleAt(10000, 10, 0); host.Effect(ring);
    CHECK(provider.Injections() == 2);
    auto splash = Effect(LINKSPAN_OOT_EFFECT_SPLASH);
    host.frame.player_position[0] = -5000;
    splash.event.water.position[0] = -5000; splash.event.water.position[1] = 10; splash.event.water.scale = 100;
    host.Effect(splash); CHECK(provider.Injections() == 3);
    host.Unload(mod); provider.Shutdown();
}
} // namespace

int main(int argc, char** argv) {
    if (argc == 2 && std::strcmp(argv[1], "reattach") == 0) { ReattachPublishesNeutral(); return 0; }
    if (argc == 2 && std::strcmp(argv[1], "distance") == 0) { FirstTouchAtDistance(); return 0; }
    ReattachPublishesNeutral();
    FirstTouchAtDistance();
    Host host;
    host.water = [](float x, float z, float& y) {
        y = 10;
        return std::fabs(x) < 1000 && std::fabs(z) < 1000;
    };
    host.frame.player_position[1] = 12;
    Mod& mod = host.AddMod(water_ripple::ModId);
    Mod& leavesMod = host.AddMod("linkspan.detached_leaves");
    water_ripple::Provider provider;
    CHECK(host.Init(mod, [&](const ShipNativeRuntime* rt) { return provider.Init(rt); }) == SHIP_NATIVE_OK);
    CHECK(mod.acquireCalls == 1);
    const HookEntry* tick = host.FindHook(mod, LINKSPAN_OOT_HOOK_PLAY_UPDATE);
    CHECK(tick && tick->priority == LINKSPAN_OOT_TICK_PRIORITY_WATER && tick->phase == SHIP_NATIVE_HOOK_AFTER);
    CHECK(host.FindHook(mod, LINKSPAN_OOT_HOOK_EFFECT)->mode == SHIP_NATIVE_HOOK_OBSERVE);
    const Resource* b5 = host.FindResource(water_ripple::RippleSnapshotName);
    const Resource* t4 = host.FindResource(water_ripple::FieldSnapshotName);
    CHECK(b5 && b5->desc.byte_count == 32 && t4 && t4->desc.kind == LINKSPAN_OOT_SNAPSHOT_RGBA16F_TEXTURE &&
          t4->desc.byte_count == water_ripple::FieldBytes);

    // Emissor ausente e sem interesse: nada é alocado; o anel vanilla continua.
    auto ring = RippleAt(0, 10, 0);
    CHECK(host.Effect(ring) && ring.consumed == 0);
    host.Tick();
    CHECK(!provider.HasField() && provider.Injections() == 0);

    // Pack ativo pede b5 e t4.
    host.graphNames = { water_ripple::RippleSnapshotName, water_ripple::FieldSnapshotName };
    host.Tick(); // encontra a água e prepara o plano, ainda quieto
    CHECK(provider.HasField() && !provider.Active());
    ring = RippleAt(0, 10, 0);
    CHECK(host.Effect(ring) && ring.consumed == 0); // observação: o anel vanilla roda
    CHECK(provider.Injections() == 1);
    host.Tick();
    CHECK(provider.Active() && provider.Current().info[0] == 10.0f && provider.Current().info[3] == 2.0f);
    CHECK(host.FindResource(water_ripple::RippleSnapshotName)->has &&
          host.FindResource(water_ripple::FieldSnapshotName)->published == water_ripple::FieldBytes);

    // water_touches: emissor em CONSUMERS publica, a água lê no mesmo tick (WATER).
    FakeLeaves leaves;
    CHECK(leaves.Start(host, leavesMod));
    leaves.Touch(30, 10, 30);
    const unsigned before = provider.Injections();
    host.trace.clear();
    host.Tick();
    CHECK(host.trace[0] == "linkspan.detached_leaves" && host.trace[1] == water_ripple::ModId);
    CHECK(provider.Injections() == before + 1);
    // Sem toque no tick: snapshot vazio, nenhuma injeção.
    host.Tick();
    CHECK(provider.Injections() == before + 1);
    // Tamanho que não é múltiplo de 16 é ignorado.
    leaves.next.assign(24, 0);
    host.Tick();
    CHECK(provider.Injections() == before + 1);

    // Varrida que cruza o plano dentro da água: um impulso.
    auto sweep = Effect(LINKSPAN_OOT_EFFECT_SWORD_SWEEP);
    sweep.event.sword_sweep.from[1] = 30;
    sweep.event.sword_sweep.to[1] = -10;
    CHECK(host.Effect(sweep));
    CHECK(provider.Injections() == before + 2);

    // Época antiga: os dois publish falham e as revisões ficam.
    const uint64_t r5 = host.FindResource(water_ripple::RippleSnapshotName)->revision;
    host.envEpoch = host.epoch;
    host.epoch += 1;
    const unsigned failures = host.publishFailures;
    host.Tick();
    CHECK(host.publishFailures >= failures + 2);
    CHECK(host.FindResource(water_ripple::RippleSnapshotName)->revision == r5);
    host.envEpoch = 0;
    // Época nova: campo zerado e publicado inativo.
    host.Tick();
    CHECK(!provider.Active() && host.FindResource(water_ripple::RippleSnapshotName)->has);

    // Longe da água: suspende sem falha.
    host.frame.player_position[0] = 5000;
    host.Tick();
    CHECK(!provider.Active());
    host.frame.player_position[0] = 0;

    // Sem interesse de novo: o campo é liberado.
    host.graphNames.clear();
    host.Tick();
    CHECK(!provider.HasField());

    // Unload: hooks e recursos somem; release devolve INVALID_ARGUMENT; eventos não chegam.
    host.graphNames = { water_ripple::RippleSnapshotName };
    host.Unload(mod);
    provider.Shutdown();
    CHECK(provider.ReleaseStatus() == SHIP_NATIVE_INVALID_ARGUMENT);
    CHECK(host.HookCount(mod) == 0 && !host.FindResource(water_ripple::RippleSnapshotName) &&
          !host.FindResource(water_ripple::FieldSnapshotName));
    const unsigned final = provider.Injections();
    ring = RippleAt(0, 10, 0);
    CHECK(host.Effect(ring));
    leaves.Touch(0, 10, 0);
    host.Tick();
    CHECK(provider.Injections() == final);
    std::puts("water-ripple: contrato ok");
    return 0;
}
