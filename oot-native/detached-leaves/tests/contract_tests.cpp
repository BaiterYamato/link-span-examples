// detached-leaves contra o host falso do contrato V1: consumo do effect, water_touches, vento, world_draw e unload.
#include "fake_host.h"
#include "leaves_core.h"

using namespace fake;

namespace {
ShipOotEffectHookV1 BushCut(float x, float y, float z, float scale = 0.4f) {
    auto e = Effect(LINKSPAN_OOT_EFFECT_BUSH_CUT);
    e.event.bush_cut.position[0] = x;
    e.event.bush_cut.position[1] = y;
    e.event.bush_cut.position[2] = z;
    e.event.bush_cut.scale[0] = e.event.bush_cut.scale[1] = e.event.bush_cut.scale[2] = scale;
    return e;
}
ShipNativeStatus Start(Host& host, Mod& mod, detached_leaves::Provider& provider) {
    return host.Init(mod, [&](const ShipNativeRuntime* rt) { return provider.Init(rt); });
}
float MeanX(const detached_leaves::Provider& provider) {
    float sum = 0;
    int n = 0;
    for (const auto& leaf : provider.Pool().Items())
        if (leaf.state != leaves::State::Free) {
            sum += leaf.position.x;
            ++n;
        }
    return n ? sum / n : 0;
}
// Mod de clima falso: publica vento forte em +X na faixa WIND.
struct FakeWeather {
    linkspan_contract::Snapshots owner;
    uint64_t resource = 0;
    Probe probe;
    linkspan_contract::Hooks hooks;
    bool Start(Host& host, Mod& mod) {
        if (host.Init(mod, [&](const ShipNativeRuntime* rt) {
                return owner.Acquire(rt) && (resource = owner.Declare(linkspan_contract::WeatherSnapshotName,
                                                                      LINKSPAN_OOT_SNAPSHOT_F32_BUFFER, 16, 1, 1, 64))
                           ? SHIP_NATIVE_OK
                           : SHIP_NATIVE_FAILURE;
            }) != SHIP_NATIVE_OK)
            return false;
        probe.onTick = [this, &host]() {
            float frame[16]{};
            frame[8] = 60;  // velocidade X
            frame[11] = 1;  // relógio
            frame[15] = WindField::GustAmplitude;
            owner.Publish(resource, frame, sizeof(frame), host.epoch);
        };
        return linkspan_contract::AddTick(hooks, &mod.runtime, LINKSPAN_OOT_TICK_PRIORITY_WIND, &Probe::Callback,
                                          &probe) == SHIP_NATIVE_OK;
    }
};
} // namespace

int main() {
    // Registro e consumo.
    {
        Host host;
        Mod& mod = host.AddMod(detached_leaves::ModId);
        detached_leaves::Provider provider;
        CHECK(Start(host, mod, provider) == SHIP_NATIVE_OK);
        CHECK(mod.acquireCalls == 1);
        CHECK(host.FindHook(mod, LINKSPAN_OOT_HOOK_EFFECT)->mode == SHIP_NATIVE_HOOK_TRANSFORM);
        const HookEntry* tick = host.FindHook(mod, LINKSPAN_OOT_HOOK_PLAY_UPDATE);
        CHECK(tick->mode == SHIP_NATIVE_HOOK_OBSERVE && tick->phase == SHIP_NATIVE_HOOK_AFTER &&
              tick->priority == LINKSPAN_OOT_TICK_PRIORITY_CONSUMERS);
        CHECK(host.FindHook(mod, LINKSPAN_OOT_HOOK_WORLD_DRAW)->mode == SHIP_NATIVE_HOOK_OBSERVE);
        const Resource* touches = host.FindResource(detached_leaves::TouchesSnapshotName);
        CHECK(touches && touches->desc.kind == LINKSPAN_OOT_SNAPSHOT_BYTES && touches->desc.byte_count % 16 == 0);

        // Corte do arbusto: pontas assumidas (12 folhas), vanilla das pontas não roda.
        auto cut = BushCut(0, 50, 0);
        CHECK(!host.Effect(cut) && cut.consumed == 1);
        CHECK(provider.Count() == 12 && host.vanillaRuns == 0);

        // Outro TRANSFORM consumiu antes: o provider preserva consumed=1 e não emite.
        Mod& other = host.AddMod("linkspan.other_leaves");
        linkspan_contract::Hooks otherHooks;
        CHECK(otherHooks.Add(&other.runtime, LINKSPAN_OOT_HOOK_EFFECT, LINKSPAN_OOT_HOOK_EFFECT_VERSION,
                             sizeof(ShipOotEffectHookV1), SHIP_NATIVE_HOOK_TRANSFORM, SHIP_NATIVE_HOOK_BEFORE, 100,
                             [](void*, const ShipNativeHookCall* call) -> ShipNativeStatus {
                                 static_cast<ShipOotEffectHookV1*>(call->payload)->consumed = 1;
                                 return SHIP_NATIVE_OK;
                             },
                             nullptr) == SHIP_NATIVE_OK);
        cut = BushCut(100, 50, 0);
        CHECK(!host.Effect(cut) && cut.consumed == 1 && provider.Count() == 12);
        host.Unload(other);

        // Pausa: não consome; o host roda o vanilla uma vez.
        host.frame.paused = 1;
        cut = BushCut(0, 50, 0);
        CHECK(host.Effect(cut) && cut.consumed == 0 && host.vanillaRuns == 1 && provider.Count() == 12);
        host.frame.paused = 0;

        // Escala inválida: não consome.
        cut = BushCut(0, 50, 0, 0);
        CHECK(host.Effect(cut) && cut.consumed == 0);

        // Folha de árvore amarela.
        auto leaf = Effect(LINKSPAN_OOT_EFFECT_TREE_LEAF);
        leaf.event.tree_leaf.position[1] = 80;
        leaf.event.tree_leaf.yaw = 0x4000;
        leaf.event.tree_leaf.leaf_type = detached_leaves::WoodLeafYellow;
        CHECK(!host.Effect(leaf) && leaf.consumed == 1 && provider.Count() == 13);
        bool yellow = false;
        for (const auto& l : provider.Pool().Items())
            yellow = yellow || (l.state != leaves::State::Free && l.kind == leaves::Kind::Yellow);
        CHECK(yellow);

        // Explosão não é deste mod: payload intocado.
        auto bomb = Effect(LINKSPAN_OOT_EFFECT_EXPLOSION);
        CHECK(host.Effect(bomb) && bomb.consumed == 0);

        // world_draw: só OPA, matriz e interpolação balanceadas; uma DL por folha.
        host.Tick();
        host.draws.clear();
        host.WorldDraw(LINKSPAN_OOT_WORLD_DRAW_TRANSLUCENT);
        CHECK(host.draws.empty());
        host.WorldDraw(LINKSPAN_OOT_WORLD_DRAW_OPAQUE);
        CHECK(host.draws.size() == provider.Count());
        for (const auto& d : host.draws)
            CHECK(d.path == detached_leaves::LeafDisplayList && d.layer == LINKSPAN_OOT_RENDER_OPAQUE && d.depth == 1);
        CHECK(host.matrixDepth == 0 && host.interpolationDepth == 0);

        // Troca de cena: world_draw da época nova antes do tick não desenha a lista velha.
        host.ChangeScene();
        host.draws.clear();
        host.WorldDraw(LINKSPAN_OOT_WORLD_DRAW_OPAQUE);
        CHECK(host.draws.empty());
        host.Tick();
        CHECK(provider.Count() == 0);

        // Unload: hooks e water_touches somem; o effect volta ao vanilla.
        host.Unload(mod);
        provider.Shutdown();
        CHECK(provider.ReleaseStatus() == SHIP_NATIVE_INVALID_ARGUMENT);
        CHECK(host.HookCount(mod) == 0 && !host.FindResource(detached_leaves::TouchesSnapshotName));
        cut = BushCut(0, 50, 0);
        CHECK(host.Effect(cut) && cut.consumed == 0);
    }
    // water_touches: emitido em CONSUMERS e lido na faixa WATER do mesmo tick; vazio sem toque.
    {
        Host host;
        host.water = [](float x, float z, float& y) {
            y = 10;
            return std::fabs(x) < 200 && std::fabs(z) < 200;
        };
        Mod& mod = host.AddMod(detached_leaves::ModId);
        Mod& water = host.AddMod("linkspan.water_ripple");
        detached_leaves::Provider provider;
        CHECK(Start(host, mod, provider) == SHIP_NATIVE_OK);
        linkspan_contract::Snapshots reader;
        uint64_t subscription = 0;
        CHECK(host.Init(water, [&](const ShipNativeRuntime* rt) {
            return reader.Acquire(rt) && (subscription = reader.Subscribe(detached_leaves::TouchesSnapshotName))
                       ? SHIP_NATIVE_OK
                       : SHIP_NATIVE_FAILURE;
        }) == SHIP_NATIVE_OK);
        Probe probe;
        std::size_t touches = 0, emptyTicks = 0, records = 0;
        bool sameTick = true;
        probe.onTick = [&]() {
            std::vector<uint8_t> bytes;
            ShipOotSnapshotInfoV1 info;
            if (reader.Read(subscription, bytes, info) != SHIP_NATIVE_OK)
                return;
            CHECK(bytes.size() % 16 == 0 && info.desc.schema_version == 1);
            sameTick = sameTick && info.scene_epoch == host.epoch;
            if (bytes.empty()) {
                ++emptyTicks;
                return;
            }
            ++touches;
            records += bytes.size() / 16;
            linkspan_contract::WaterTouchV1 first;
            std::memcpy(&first, bytes.data(), sizeof(first));
            CHECK(first.radius == 20 && first.radius_max == 80 && std::fabs(first.y - 10) < 1.0f);
        };
        linkspan_contract::Hooks probeHooks;
        CHECK(linkspan_contract::AddTick(probeHooks, &water.runtime, LINKSPAN_OOT_TICK_PRIORITY_WATER,
                                         &Probe::Callback, &probe) == SHIP_NATIVE_OK);
        host.Tick();
        auto cut = BushCut(0, 40, 0);
        CHECK(!host.Effect(cut));
        host.trace.clear();
        for (int i = 0; i < 120; ++i)
            host.Tick();
        CHECK(host.trace[0] == detached_leaves::ModId && host.trace[1] == "linkspan.water_ripple");
        CHECK(touches > 0 && records > 0 && emptyTicks > 0 && sameTick);
        // Época antiga: publish FAILURE sem quebrar e sem alterar a revisão.
        const uint64_t revision = host.FindResource(detached_leaves::TouchesSnapshotName)->revision;
        host.envEpoch = host.epoch;
        host.epoch += 1;
        const unsigned failures = host.publishFailures;
        host.Tick();
        CHECK(host.publishFailures == failures + 1);
        CHECK(host.FindResource(detached_leaves::TouchesSnapshotName)->revision == revision);
        host.envEpoch = 0;
        // Unload do emissor: o leitor recebe UNSUPPORTED e segue sem toques.
        host.Unload(mod);
        provider.Shutdown();
        std::vector<uint8_t> bytes;
        ShipOotSnapshotInfoV1 info;
        CHECK(reader.Read(subscription, bytes, info) == SHIP_NATIVE_UNSUPPORTED);
    }
    // Vento: o snapshot da faixa WIND empurra as folhas no mesmo tick.
    {
        float calm = 0, windy = 0;
        for (int pass = 0; pass < 2; ++pass) {
            Host host;
            host.floor = [](float, float, float, ShipOotWorldHitV1&) { return false; }; // queda livre
            Mod& mod = host.AddMod(detached_leaves::ModId);
            Mod& weather = host.AddMod("linkspan.world_weather");
            detached_leaves::Provider provider;
            FakeWeather fakeWeather;
            CHECK(Start(host, mod, provider) == SHIP_NATIVE_OK);
            if (pass == 1)
                CHECK(fakeWeather.Start(host, weather));
            host.Tick();
            auto cut = BushCut(0, 500, 0);
            CHECK(!host.Effect(cut));
            for (int i = 0; i < 20; ++i)
                host.Tick();
            (pass == 0 ? calm : windy) = MeanX(provider);
        }
        CHECK(windy > calm + 5.0f);
    }
    // Render V4: serviço ausente ou ponteiro nulo recusa Init sem registrar hooks nem snapshots.
    {
        Host host;
        host.hasRenderV4 = false;
        Mod& mod = host.AddMod(detached_leaves::ModId);
        detached_leaves::Provider provider;
        CHECK(Start(host, mod, provider) == SHIP_NATIVE_UNSUPPORTED);
        CHECK(host.HookCount(mod) == 0 && !host.FindResource(detached_leaves::TouchesSnapshotName));
        provider.Shutdown();
    }
    {
        Host host;
        host.renderV4.emit_prim_color = nullptr;
        Mod& mod = host.AddMod(detached_leaves::ModId);
        detached_leaves::Provider provider;
        CHECK(Start(host, mod, provider) == SHIP_NATIVE_UNSUPPORTED);
        CHECK(host.HookCount(mod) == 0 && !host.FindResource(detached_leaves::TouchesSnapshotName));
        provider.Shutdown();
    }
    // Render V4: sequência cor -> desenho por variante (Bush, Green, Yellow), falha de emissão sem cor residual e unload.
    {
        Host host;
        Mod& mod = host.AddMod(detached_leaves::ModId);
        detached_leaves::Provider provider;
        CHECK(Start(host, mod, provider) == SHIP_NATIVE_OK);
        host.Tick();

        auto cut = BushCut(0, 50, 0);
        CHECK(!host.Effect(cut) && cut.consumed == 1);
        auto greenLeaf = Effect(LINKSPAN_OOT_EFFECT_TREE_LEAF);
        greenLeaf.event.tree_leaf.position[1] = 60;
        greenLeaf.event.tree_leaf.leaf_type = 0x17; // folha verde (nao WOOD_LEAF_YELLOW)
        CHECK(!host.Effect(greenLeaf) && greenLeaf.consumed == 1);
        auto yellowLeaf = Effect(LINKSPAN_OOT_EFFECT_TREE_LEAF);
        yellowLeaf.event.tree_leaf.position[1] = 70;
        yellowLeaf.event.tree_leaf.leaf_type = detached_leaves::WoodLeafYellow;
        CHECK(!host.Effect(yellowLeaf) && yellowLeaf.consumed == 1);

        // Coleta a ordem esperada diretamente do pool para verificar pareamento cor -> desenho.
        std::vector<leaves::Kind> expectedKinds;
        for (const auto& l : provider.Pool().Items())
            if (l.state != leaves::State::Free && l.size > 0)
                expectedKinds.push_back(l.kind);
        CHECK(expectedKinds.size() == 14);

        host.draws.clear();
        host.primColors.clear();
        host.renderOps.clear();
        host.WorldDraw(LINKSPAN_OOT_WORLD_DRAW_TRANSLUCENT);
        CHECK(host.primColors.empty() && host.draws.empty() && host.renderOps.empty());

        host.WorldDraw(LINKSPAN_OOT_WORLD_DRAW_OPAQUE);
        CHECK(host.primColors.size() == expectedKinds.size());
        CHECK(host.draws.size() == expectedKinds.size());
        CHECK(host.renderOps.size() == expectedKinds.size() * 2);
        CHECK(host.matrixDepth == 0 && host.interpolationDepth == 0);
        unsigned seenBush = 0, seenGreen = 0, seenYellow = 0;
        for (std::size_t i = 0; i < expectedKinds.size(); ++i) {
            const auto& colorOp = host.renderOps[i * 2];
            const auto& drawOp = host.renderOps[i * 2 + 1];
            CHECK(colorOp.kind == RenderOp::Kind::PrimColor && drawOp.kind == RenderOp::Kind::Draw);
            CHECK(colorOp.layer == LINKSPAN_OOT_RENDER_OPAQUE && drawOp.layer == LINKSPAN_OOT_RENDER_OPAQUE);
            CHECK(colorOp.depth == 1 && drawOp.depth == 1);
            CHECK(drawOp.path == detached_leaves::LeafDisplayList);
            CHECK(colorOp.color.m == 0 && colorOp.color.l == 0 && colorOp.color.a == 255);
            if (expectedKinds[i] == leaves::Kind::Bush) {
                CHECK(colorOp.color.r == 255 && colorOp.color.g == 255 && colorOp.color.b == 255);
                ++seenBush;
            } else if (expectedKinds[i] == leaves::Kind::Yellow) {
                CHECK(colorOp.color.r == 180 && colorOp.color.g == 155 && colorOp.color.b == 0);
                ++seenYellow;
            } else {
                CHECK(colorOp.color.r == 50 && colorOp.color.g == 170 && colorOp.color.b == 70);
                ++seenGreen;
            }
        }
        CHECK(seenBush == 12 && seenGreen == 1 && seenYellow == 1);

        // Falha pontual de emit_prim_color na folha amarela: pula o desenho dessa instancia (evita cor residual),
        // preserva as demais instancias e mantem matriz/interpolacao equilibradas.
        host.draws.clear();
        host.primColors.clear();
        host.renderOps.clear();
        host.onEmitPrimColor = [](uint8_t, uint8_t, uint8_t, uint8_t r, uint8_t g, uint8_t b, uint8_t) {
            return (r == 180 && g == 155 && b == 0) ? SHIP_NATIVE_FAILURE : SHIP_NATIVE_OK;
        };
        host.WorldDraw(LINKSPAN_OOT_WORLD_DRAW_OPAQUE);
        host.onEmitPrimColor = nullptr;
        CHECK(host.primColors.size() == expectedKinds.size() - 1);
        CHECK(host.draws.size() == expectedKinds.size() - 1);
        CHECK(host.renderOps.size() == (expectedKinds.size() - 1) * 2);
        CHECK(host.matrixDepth == 0 && host.interpolationDepth == 0);

        // Unload: WorldDraw nao emite cor nem desenho e efeitos voltam ao vanilla.
        host.Unload(mod);
        provider.Shutdown();
        host.draws.clear();
        host.primColors.clear();
        host.renderOps.clear();
        host.WorldDraw(LINKSPAN_OOT_WORLD_DRAW_OPAQUE);
        CHECK(host.primColors.empty() && host.draws.empty() && host.renderOps.empty());
        cut = BushCut(0, 50, 0);
        CHECK(host.Effect(cut) && cut.consumed == 0);
    }
    std::puts("detached-leaves: contrato ok");
    return 0;
}
