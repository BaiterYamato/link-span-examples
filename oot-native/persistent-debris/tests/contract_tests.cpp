// persistent-debris contra o host falso do contrato V1: fragmento consumível, retenção da DL e unload.
#include "debris_core.h"
#include "fake_host.h"

#include <string_view>

using namespace fake;

namespace {
// Cópias locais, como o jogo entrega: o ponteiro do jogo não é o literal do mod.
char gPot[] = "__OTR__objects/gameplay_dangeon_keep/gPotFragmentDL";
char gShrubTip[] = "__OTR__objects/gameplay_keep/gCuttableShrubTipDL";
char gStone[] = "__OTR__objects/object_bombiwa/object_bombiwa_DL_0009E0";
const unsigned char gBinary[16] = { 0xDE, 0x01, 0, 0, 0, 0, 0, 0, 0xDF, 0, 0, 0, 0, 0, 0, 0 };

ShipOotEffectHookV1 Fragment(const Host& host, int16_t object, const void* dl, int16_t slot = 5, int16_t flags = 0,
                             int16_t colorIndex = -1) {
    auto e = Effect(LINKSPAN_OOT_EFFECT_FRAGMENT);
    auto& f = e.event.fragment;
    f.position[1] = 30;
    f.velocity[0] = 1;
    f.velocity[1] = 2;
    f.scale = 64;
    f.flags = flags;
    f.color_index = colorIndex;
    f.object_id = object;
    f.display_list.size = sizeof(f.display_list);
    f.display_list.object_id = object;
    f.display_list.object_slot = slot;
    f.display_list.scene_epoch = host.epoch;
    f.display_list.object_segment = nullptr; // SoH: lista é caminho OTR estático, segmento pode ser nulo
    f.display_list.display_list = dl;
    return e;
}
void UseA3SceneFloor(Host& host) {
    host.floor = [](float x, float, float z, ShipOotWorldHitV1& hit) {
        hit.hit = 1;
        hit.pos[0] = x;
        hit.pos[2] = z;
        hit.normal[1] = 1;
        hit.bg_id = 0x7FFF; // BGCHECK_SCENE returned by OotNativeWorldGame.
        return true;
    };
}

std::string_view ResourcePath(std::string_view otr) {
    return otr.substr(std::string_view("__OTR__").size());
}

ShipNativeStatus SHIP_NATIVE_CALL DrawLikeA3(void* play, const char* path, uint8_t layer) {
    // OotNativeView.cpp rejects the OTR signature before calling the game bridge.
    if (!path || std::string_view(path).starts_with("__OTR__"))
        return SHIP_NATIVE_INVALID_ARGUMENT;
    return Current()->render.draw_display_list(play, path, layer);
}

float Speed(const persistent_debris::Provider& p) {
    float best = 0;
    for (std::size_t i = 0; i < rigid_debris::Pool::capacity; ++i)
        if (p.Pool().Get(i).active)
            best = std::max(best, rigid_debris::Length(p.Pool().Get(i).velocity));
    return best;
}
} // namespace

int main() {
    // Obj_Tsubo and En_Ishi use these object/path pairs in EffectSsKakera_Spawn.
    // Each fragment must still reach world_draw after the vanilla lifetime.
    struct NaturalFragment {
        int16_t object;
        const char* path;
        int16_t flags;
        int16_t color;
    };
    const NaturalFragment naturalFragments[] = {
        { 0x0003, "__OTR__objects/gameplay_dangeon_keep/gPotFragmentDL", 32, -1 },
        { 0x012C, "__OTR__objects/object_tsubo/object_tsubo_DL_001960", 64, -1 },
        { 0x0002, "__OTR__objects/gameplay_field_keep/gFieldKakeraDL", 33, -1 },
        { 0x0002, "__OTR__objects/gameplay_field_keep/gSilverRockFragmentsDL", 69, 0 },
    };
    for (const auto& fragment : naturalFragments) {
        Host sceneHost;
        UseA3SceneFloor(sceneHost);
        sceneHost.renderV4.draw_display_list = &DrawLikeA3;
        CHECK(sceneHost.renderV4.draw_display_list(Host::PlayState(), fragment.path, LINKSPAN_OOT_RENDER_OPAQUE) ==
              SHIP_NATIVE_INVALID_ARGUMENT);
        auto& sceneMod = sceneHost.AddMod(persistent_debris::ModId);
        persistent_debris::Provider sceneProvider;
        CHECK(sceneHost.Init(sceneMod, [&](const ShipNativeRuntime* rt) { return sceneProvider.Init(rt); }) ==
              SHIP_NATIVE_OK);
        auto event = Fragment(sceneHost, fragment.object, fragment.path, 5, fragment.flags, fragment.color);
        CHECK(!sceneHost.Effect(event) && event.consumed == 1 && sceneProvider.Count() == 1);
        for (int frame = 0; frame < 180; ++frame)
            sceneHost.Tick();
        CHECK(sceneProvider.Count() == 1);
        const auto& body = sceneProvider.Pool().Get(0);
        CHECK(body.active && body.position.y > 0.0f && body.position.y < 10.0f);
        sceneHost.WorldDraw(LINKSPAN_OOT_WORLD_DRAW_OPAQUE);
        CHECK(sceneHost.draws.size() == 1 && sceneHost.draws[0].path == ResourcePath(fragment.path));
        sceneHost.Unload(sceneMod);
        sceneProvider.Shutdown();
    }

    Host host;
    UseA3SceneFloor(host);
    Mod& mod = host.AddMod(persistent_debris::ModId);
    persistent_debris::Provider provider;
    CHECK(host.Init(mod, [&](const ShipNativeRuntime* rt) { return provider.Init(rt); }) == SHIP_NATIVE_OK);
    CHECK(host.HookCount(mod, LINKSPAN_OOT_HOOK_EFFECT) == 2 && host.HookCount(mod, LINKSPAN_OOT_HOOK_WORLD_DRAW) == 1);
    const HookEntry* tick = host.FindHook(mod, LINKSPAN_OOT_HOOK_PLAY_UPDATE);
    CHECK(tick && tick->priority == LINKSPAN_OOT_TICK_PRIORITY_CONSUMERS && tick->phase == SHIP_NATIVE_HOOK_AFTER);
    const char* path = nullptr;
    CHECK(persistent_debris::Identify(persistent_debris::ObjectGameplayDangeonKeep, gBinary, &path) ==
              persistent_debris::Material::None &&
          !path);
    CHECK(persistent_debris::Identify(persistent_debris::ObjectGameplayDangeonKeep, gPot, &path) ==
              persistent_debris::Material::Pot &&
          path && std::strcmp(path, persistent_debris::PotFragmentDL) == 0);

    // Caco de pote do gameplay_dangeon_keep: consumido, o Kakera vanilla não nasce.
    auto pot = Fragment(host, persistent_debris::ObjectGameplayDangeonKeep, gPot);
    CHECK(!host.Effect(pot) && pot.consumed == 1 && provider.Count() == 1);

    // Recusas preservam o vanilla uma vez: lista fora da lista positiva, DL binária, objeto não carregado,
    // época antiga e objeto diferente do ref.
    unsigned vanilla = host.vanillaRuns;
    auto tip = Fragment(host, persistent_debris::ObjectGameplayDangeonKeep, gShrubTip);
    CHECK(host.Effect(tip) && tip.consumed == 0);
    auto binary = Fragment(host, persistent_debris::ObjectGameplayDangeonKeep, gBinary);
    CHECK(host.Effect(binary) && binary.consumed == 0);
    auto unloaded = Fragment(host, persistent_debris::ObjectGameplayDangeonKeep, gPot, -1);
    CHECK(host.Effect(unloaded) && unloaded.consumed == 0);
    auto stale = Fragment(host, persistent_debris::ObjectGameplayDangeonKeep, gPot);
    stale.event.fragment.display_list.scene_epoch = host.epoch - 1;
    CHECK(host.Effect(stale) && stale.consumed == 0);
    auto wrongObject = Fragment(host, persistent_debris::ObjectTsubo, gPot);
    CHECK(host.Effect(wrongObject) && wrongObject.consumed == 0);
    CHECK(host.vanillaRuns == vanilla + 5 && provider.Count() == 1);

    // Pausa: não consome.
    host.frame.paused = 1;
    pot = Fragment(host, persistent_debris::ObjectGameplayDangeonKeep, gPot);
    CHECK(host.Effect(pot) && pot.consumed == 0);
    host.frame.paused = 0;

    // Outro TRANSFORM já assumiu: preservar consumed=1 sem criar corpo.
    Mod& other = host.AddMod("linkspan.other_debris");
    linkspan_contract::Hooks otherHooks;
    CHECK(otherHooks.Add(&other.runtime, LINKSPAN_OOT_HOOK_EFFECT, LINKSPAN_OOT_HOOK_EFFECT_VERSION,
                         sizeof(ShipOotEffectHookV1), SHIP_NATIVE_HOOK_TRANSFORM, SHIP_NATIVE_HOOK_BEFORE, 100,
                         [](void*, const ShipNativeHookCall* call) -> ShipNativeStatus {
                             static_cast<ShipOotEffectHookV1*>(call->payload)->consumed = 1;
                             return SHIP_NATIVE_OK;
                         },
                         nullptr) == SHIP_NATIVE_OK);
    pot = Fragment(host, persistent_debris::ObjectGameplayDangeonKeep, gPot);
    CHECK(!host.Effect(pot) && pot.consumed == 1 && provider.Count() == 1);
    host.Unload(other);

    // Pedra translúcida (flag 0x80): desenhada só na camada XLU.
    auto stone = Fragment(host, persistent_debris::ObjectBombiwa, gStone, 7, 0x80);
    CHECK(!host.Effect(stone) && provider.Count() == 2);

    // Tick na faixa CONSUMERS: os cacos caem até o chão.
    for (int i = 0; i < 40; ++i)
        host.Tick();
    for (std::size_t i = 0; i < rigid_debris::Pool::capacity; ++i)
        if (provider.Pool().Get(i).active)
            CHECK(provider.Pool().Get(i).position.y < 30.0f && provider.Pool().Get(i).position.y > -2.0f);

    // world_draw: OPA desenha o pote pelo caminho do mod, XLU a pedra; cada desenho checa residência.
    host.draws.clear();
    host.residentChecks = 0;
    host.WorldDraw(LINKSPAN_OOT_WORLD_DRAW_OPAQUE);
    CHECK(host.draws.size() == 1 && host.draws[0].path == ResourcePath(persistent_debris::PotFragmentDL) &&
          host.draws[0].layer == LINKSPAN_OOT_RENDER_OPAQUE);
    host.WorldDraw(LINKSPAN_OOT_WORLD_DRAW_TRANSLUCENT);
    CHECK(host.draws.size() == 2 && host.draws[1].path == ResourcePath(persistent_debris::BombiwaFragmentDL) &&
          host.draws[1].layer == LINKSPAN_OOT_RENDER_TRANSLUCENT);
    CHECK(host.residentChecks == 4 && host.matrixDepth == 0 && host.interpolationDepth == 0);

    // Explosão: observação (vanilla roda, consumed 0) que empurra os cacos.
    const float before = Speed(provider);
    auto bomb = Effect(LINKSPAN_OOT_EFFECT_EXPLOSION);
    bomb.event.explosion.position[1] = 5;
    CHECK(host.Effect(bomb) && bomb.consumed == 0);
    CHECK(Speed(provider) > before + 10.0f);

    // Objeto descarregado (resident=0): a cópia é descartada sem desenhar.
    host.resident = [](const ShipOotDisplayListRefV1& ref) { return ref.object_id != persistent_debris::ObjectBombiwa; };
    host.draws.clear();
    host.WorldDraw(LINKSPAN_OOT_WORLD_DRAW_OPAQUE);
    host.WorldDraw(LINKSPAN_OOT_WORLD_DRAW_TRANSLUCENT);
    CHECK(provider.Count() == 1 && host.draws.size() == 1);
    host.resident = [](const ShipOotDisplayListRefV1&) { return true; };

    // Época nova: a lista retida da cena anterior não é desenhada e o corpo sai.
    host.ChangeScene();
    host.draws.clear();
    host.WorldDraw(LINKSPAN_OOT_WORLD_DRAW_OPAQUE);
    CHECK(host.draws.empty() && provider.Count() == 0);

    // Unload: hooks somem; fragmento volta ao vanilla.
    pot = Fragment(host, persistent_debris::ObjectGameplayDangeonKeep, gPot);
    CHECK(!host.Effect(pot) && provider.Count() == 1);
    host.Unload(mod);
    provider.Shutdown();
    CHECK(host.HookCount(mod) == 0 && provider.Count() == 0);
    pot = Fragment(host, persistent_debris::ObjectGameplayDangeonKeep, gPot);
    CHECK(host.Effect(pot) && pot.consumed == 0);

    // Render V4: serviço ausente ou ponteiro nulo recusa Init sem registrar hooks.
    {
        Host v3Only;
        v3Only.hasRenderV4 = false;
        Mod& m = v3Only.AddMod(persistent_debris::ModId);
        persistent_debris::Provider p;
        CHECK(v3Only.Init(m, [&](const ShipNativeRuntime* rt) { return p.Init(rt); }) == SHIP_NATIVE_UNSUPPORTED);
        CHECK(v3Only.HookCount(m) == 0);
        p.Shutdown();
    }
    {
        Host nullFn;
        nullFn.renderV4.emit_prim_color = nullptr;
        Mod& m = nullFn.AddMod(persistent_debris::ModId);
        persistent_debris::Provider p;
        CHECK(nullFn.Init(m, [&](const ShipNativeRuntime* rt) { return p.Init(rt); }) == SHIP_NATIVE_UNSUPPORTED);
        CHECK(nullFn.HookCount(m) == 0);
        p.Shutdown();
    }

    // Render V4: sequência cor -> desenho em OPA e XLU (color_index 0, 1 e fora de 0..1), falha sem cor residual e unload.
    {
        Host colorHost;
        Mod& m = colorHost.AddMod(persistent_debris::ModId);
        persistent_debris::Provider p;
        CHECK(colorHost.Init(m, [&](const ShipNativeRuntime* rt) { return p.Init(rt); }) == SHIP_NATIVE_OK);

        // OPA: color 0 (255,255,255,255), color 1 (235,170,130,255), color -1 (sem cor), color 2 (sem cor).
        auto opa0 = Fragment(colorHost, persistent_debris::ObjectGameplayDangeonKeep, gPot, 5, 0, 0);
        auto opa1 = Fragment(colorHost, persistent_debris::ObjectGameplayDangeonKeep, gPot, 5, 0, 1);
        auto opaNeg = Fragment(colorHost, persistent_debris::ObjectGameplayDangeonKeep, gPot, 5, 0, -1);
        auto opaOut = Fragment(colorHost, persistent_debris::ObjectGameplayDangeonKeep, gPot, 5, 0, 2);
        // XLU: color 1 (235,170,130,255), color 0 (255,255,255,255), color -1 (sem cor).
        auto xlu1 = Fragment(colorHost, persistent_debris::ObjectBombiwa, gStone, 7, 0x80, 1);
        auto xlu0 = Fragment(colorHost, persistent_debris::ObjectBombiwa, gStone, 7, 0x80, 0);
        auto xluNeg = Fragment(colorHost, persistent_debris::ObjectBombiwa, gStone, 7, 0x80, -1);
        CHECK(!colorHost.Effect(opa0) && !colorHost.Effect(opa1) && !colorHost.Effect(opaNeg) &&
              !colorHost.Effect(opaOut) && !colorHost.Effect(xlu1) && !colorHost.Effect(xlu0) &&
              !colorHost.Effect(xluNeg));
        CHECK(p.Count() == 7);

        // Camada OPA: 2 emissoes de cor + 4 desenhos na ordem exata.
        colorHost.draws.clear();
        colorHost.primColors.clear();
        colorHost.renderOps.clear();
        colorHost.WorldDraw(LINKSPAN_OOT_WORLD_DRAW_OPAQUE);
        CHECK(colorHost.primColors.size() == 2 && colorHost.draws.size() == 4 && colorHost.renderOps.size() == 6);
        CHECK(colorHost.matrixDepth == 0 && colorHost.interpolationDepth == 0);
        CHECK(colorHost.renderOps[0].kind == RenderOp::Kind::PrimColor &&
              colorHost.renderOps[0].layer == LINKSPAN_OOT_RENDER_OPAQUE && colorHost.renderOps[0].depth == 1 &&
              colorHost.renderOps[0].color.m == 0 && colorHost.renderOps[0].color.l == 0 &&
              colorHost.renderOps[0].color.r == 255 && colorHost.renderOps[0].color.g == 255 &&
              colorHost.renderOps[0].color.b == 255 && colorHost.renderOps[0].color.a == 255);
        CHECK(colorHost.renderOps[1].kind == RenderOp::Kind::Draw &&
              colorHost.renderOps[1].path == ResourcePath(persistent_debris::PotFragmentDL) &&
              colorHost.renderOps[1].layer == LINKSPAN_OOT_RENDER_OPAQUE);
        CHECK(colorHost.renderOps[2].kind == RenderOp::Kind::PrimColor &&
              colorHost.renderOps[2].layer == LINKSPAN_OOT_RENDER_OPAQUE && colorHost.renderOps[2].depth == 1 &&
              colorHost.renderOps[2].color.m == 0 && colorHost.renderOps[2].color.l == 0 &&
              colorHost.renderOps[2].color.r == 235 && colorHost.renderOps[2].color.g == 170 &&
              colorHost.renderOps[2].color.b == 130 && colorHost.renderOps[2].color.a == 255);
        CHECK(colorHost.renderOps[3].kind == RenderOp::Kind::Draw &&
              colorHost.renderOps[3].path == ResourcePath(persistent_debris::PotFragmentDL) &&
              colorHost.renderOps[3].layer == LINKSPAN_OOT_RENDER_OPAQUE);
        CHECK(colorHost.renderOps[4].kind == RenderOp::Kind::Draw &&
              colorHost.renderOps[5].kind == RenderOp::Kind::Draw);

        // Camada XLU: 2 emissoes de cor (1 depois 0) + 3 desenhos na ordem exata.
        colorHost.draws.clear();
        colorHost.primColors.clear();
        colorHost.renderOps.clear();
        colorHost.WorldDraw(LINKSPAN_OOT_WORLD_DRAW_TRANSLUCENT);
        CHECK(colorHost.primColors.size() == 2 && colorHost.draws.size() == 3 && colorHost.renderOps.size() == 5);
        CHECK(colorHost.matrixDepth == 0 && colorHost.interpolationDepth == 0);
        CHECK(colorHost.renderOps[0].kind == RenderOp::Kind::PrimColor &&
              colorHost.renderOps[0].layer == LINKSPAN_OOT_RENDER_TRANSLUCENT &&
              colorHost.renderOps[0].color.r == 235 && colorHost.renderOps[0].color.g == 170 &&
              colorHost.renderOps[0].color.b == 130 && colorHost.renderOps[0].color.a == 255);
        CHECK(colorHost.renderOps[1].kind == RenderOp::Kind::Draw &&
              colorHost.renderOps[1].path == ResourcePath(persistent_debris::BombiwaFragmentDL) &&
              colorHost.renderOps[1].layer == LINKSPAN_OOT_RENDER_TRANSLUCENT);
        CHECK(colorHost.renderOps[2].kind == RenderOp::Kind::PrimColor &&
              colorHost.renderOps[2].layer == LINKSPAN_OOT_RENDER_TRANSLUCENT &&
              colorHost.renderOps[2].color.r == 255 && colorHost.renderOps[2].color.g == 255 &&
              colorHost.renderOps[2].color.b == 255 && colorHost.renderOps[2].color.a == 255);
        CHECK(colorHost.renderOps[3].kind == RenderOp::Kind::Draw &&
              colorHost.renderOps[4].kind == RenderOp::Kind::Draw);

        // Falha pontual de emit_prim_color para color_index=1 em OPA: pula o desenho desse caco (evita cor residual),
        // preserva os outros 3 cacos OPA e mantem pilhas equilibradas.
        colorHost.draws.clear();
        colorHost.primColors.clear();
        colorHost.renderOps.clear();
        colorHost.onEmitPrimColor = [](uint8_t, uint8_t, uint8_t, uint8_t r, uint8_t g, uint8_t b, uint8_t) {
            return (r == 235 && g == 170 && b == 130) ? SHIP_NATIVE_FAILURE : SHIP_NATIVE_OK;
        };
        colorHost.WorldDraw(LINKSPAN_OOT_WORLD_DRAW_OPAQUE);
        colorHost.onEmitPrimColor = nullptr;
        CHECK(colorHost.primColors.size() == 1 && colorHost.draws.size() == 3 && colorHost.renderOps.size() == 4);
        CHECK(colorHost.matrixDepth == 0 && colorHost.interpolationDepth == 0);

        // Unload: WorldDraw nao emite cor nem desenho e efeitos voltam ao vanilla.
        colorHost.Unload(m);
        p.Shutdown();
        colorHost.draws.clear();
        colorHost.primColors.clear();
        colorHost.renderOps.clear();
        colorHost.WorldDraw(LINKSPAN_OOT_WORLD_DRAW_OPAQUE);
        colorHost.WorldDraw(LINKSPAN_OOT_WORLD_DRAW_TRANSLUCENT);
        CHECK(colorHost.primColors.empty() && colorHost.draws.empty() && colorHost.renderOps.empty());
        auto afterUnload = Fragment(colorHost, persistent_debris::ObjectGameplayDangeonKeep, gPot, 5, 0, 0);
        CHECK(colorHost.Effect(afterUnload) && afterUnload.consumed == 0);
    }
    std::puts("persistent-debris: contrato ok");
    return 0;
}
