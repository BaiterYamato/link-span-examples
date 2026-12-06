// hat-physics contra o host falso do contrato V1: limb_transform (só pos/rot), vento, idade e unload.
#include "fake_host.h"
#include "hat_core.h"

using namespace fake;
using namespace hat_physics;

namespace {
int32_t gSave[4] = { 0, 0, 0, 0 }; // entranceIndex, linkAge, ...

// Layout de MtxF do produtor (fast/types.h), copiado literalmente no payload.
struct HostMtxF {
    float xx, yx, zx, wx, xy, yy, zy, wy, xz, yz, zz, wz, xw, yw, zw, ww;
};
static_assert(sizeof(HostMtxF) == 16 * sizeof(float));
static_assert(offsetof(HostMtxF, xw) == 12 * sizeof(float));
void World(float* out, float x, float y, float z, float yaw = 0) {
    const float c = std::cos(yaw) * 0.01f, s = std::sin(yaw) * 0.01f;
    const HostMtxF m{ c, 0, -s, 0, 0, 0.01f, 0, 0, s, 0, c, 0, x, y, z, 1 };
    std::memcpy(out, &m, sizeof(m));
}
ShipOotLimbTransformHookV1 Limb(int32_t limb, const float* parent, uint32_t path = LINKSPAN_OOT_LIMB_PATH_GAMEPLAY) {
    ShipOotLimbTransformHookV1 l{};
    l.size = sizeof(l);
    l.path = path;
    l.play_state = Host::PlayState();
    l.limb = limb;
    l.pos[0] = 400; // jointPos local do chapéu (unidades do modelo)
    l.rot[2] = 0x1000;
    std::memcpy(l.parent_matrix, parent, sizeof(l.parent_matrix));
    return l;
}
// Um desenho de gameplay: HEAD (pai = tronco) e depois HAT (pai = cabeça).
ShipOotLimbTransformHookV1 DrawHat(Host& host, float x, float y = 40, float z = 0) {
    float torso[16], head[16];
    World(torso, x, y, z);
    World(head, x, y + 8, z);
    auto h = Limb(LimbHead, torso);
    host.LimbTransform(h);
    auto hat = Limb(LimbHat, head);
    host.LimbTransform(hat);
    return hat;
}
bool Unchanged(const ShipOotLimbTransformHookV1& l) {
    return l.pos[0] == 400 && l.pos[1] == 0 && l.pos[2] == 0 && l.rot[0] == 0 && l.rot[1] == 0 && l.rot[2] == 0x1000;
}
ShipNativeStatus Start(Host& host, Mod& mod, Provider& provider) {
    host.symbols[SaveContextSymbol] = reinterpret_cast<uintptr_t>(gSave);
    return host.Init(mod, [&](const ShipNativeRuntime* rt) { return provider.Init(rt); });
}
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
            frame[10] = 60; // vento em +Z
            frame[11] = 1;
            frame[15] = WindField::GustAmplitude;
            owner.Publish(resource, frame, sizeof(frame), host.epoch);
        };
        return linkspan_contract::AddTick(hooks, &mod.runtime, LINKSPAN_OOT_TICK_PRIORITY_WIND, &Probe::Callback,
                                          &probe) == SHIP_NATIVE_OK;
    }
};
} // namespace

int main() {
    // Mesmo MtxF que o host copia: translação e rotação não são intercambiáveis.
    {
        float raw[16];
        World(raw, 100, 40, 200, hat::Pi / 2);
        const Mat4 m = FromHostMtxF(raw);
        const auto origin = Point(m, {});
        const auto localX = Point(m, { 100, 0, 0 });
        CHECK(std::fabs(origin.x - 100) < .001f && std::fabs(origin.y - 40) < .001f &&
              std::fabs(origin.z - 200) < .001f);
        CHECK(std::fabs(localX.x - 100) < .001f && std::fabs(localX.z - 199) < .001f);
    }
    // Composição: T(j)·R·T(a)·Rc·T(−a) == T(pos')·R(rot'), dentro da quantização binária.
    {
        const float joint[3]{ 400, -20, 35 };
        const int16_t rot[3]{ 0x0800, -0x1200, 0x2400 };
        const hat::Quat q = hat::AxisAngle(hat::Unit(hat::Vec3{ 0.3f, 1, -0.4f }), 0.45f);
        float pos[3];
        int16_t out[3];
        CHECK(ComposeCorrection(joint, rot, 700, q, pos, out));
        const Mat4 expected =
            Multiply(Multiply(Multiply(Multiply(Translation(joint[0], joint[1], joint[2]), RotationZYX(rot)),
                                       Translation(700, 0, 0)),
                              Rotation(q)),
                     Translation(-700, 0, 0));
        const Mat4 actual = Multiply(Translation(pos[0], pos[1], pos[2]), RotationZYX(out));
        for (const hat::Vec3 p : { hat::Vec3{}, hat::Vec3{ 700, 0, 0 }, hat::Vec3{ 150, -300, 90 } })
            CHECK(hat::Length(Point(expected, p) - Point(actual, p)) < 0.5f);
        // Identidade não muda nada.
        CHECK(ComposeCorrection(joint, rot, 700, hat::Quat{}, pos, out));
        CHECK(std::fabs(pos[0] - joint[0]) < 1e-3f && out[0] == rot[0] && out[1] == rot[1] && out[2] == rot[2]);
    }
    // Registro, filtros e corrente em movimento.
    {
        Host host;
        Mod& mod = host.AddMod(ModId);
        Provider provider;
        CHECK(Start(host, mod, provider) == SHIP_NATIVE_OK);
        CHECK(mod.acquireCalls == 1);
        CHECK(host.FindHook(mod, LINKSPAN_OOT_HOOK_LIMB_TRANSFORM)->mode == SHIP_NATIVE_HOOK_TRANSFORM);
        const HookEntry* tick = host.FindHook(mod, LINKSPAN_OOT_HOOK_PLAY_UPDATE);
        CHECK(tick->priority == LINKSPAN_OOT_TICK_PRIORITY_CONSUMERS && tick->phase == SHIP_NATIVE_HOOK_AFTER);
        float m[16];
        World(m, 0, 40, 0);
        // Outros limbs e caminhos reservados não mudam.
        auto other = Limb(LimbUpper, m);
        host.LimbTransform(other);
        CHECK(Unchanged(other));
        auto reserved = Limb(LimbHat, m, 2);
        host.LimbTransform(reserved);
        CHECK(Unchanged(reserved) && !provider.Stepped());
        // Primeiro desenho: corrente nasce em repouso; correção identidade não toca pos/rot.
        host.Tick();
        CHECK(Unchanged(DrawHat(host, 0)));
        CHECK(provider.Stepped() && provider.Anchor() == 700.0f);
        // Correndo em +X: a corrente atrasa e a correção vira pos/rot finitos e diferentes.
        bool corrected = false;
        for (int i = 1; i <= 30; ++i) {
            host.Tick();
            const auto hat = DrawHat(host, 12.0f * i);
            CHECK(linkspan_contract::Finite3(hat.pos));
            corrected = corrected || !Unchanged(hat);
        }
        CHECK(corrected && provider.Output().feasible);
        // Pausa: sem passo; a última correção continua aplicada igual nos dois desenhos.
        host.frame.paused = 1;
        host.Tick();
        const auto a = DrawHat(host, 360), b = DrawHat(host, 360);
        CHECK(std::memcmp(a.pos, b.pos, sizeof(a.pos)) == 0 && std::memcmp(a.rot, b.rot, sizeof(a.rot)) == 0);
        host.frame.paused = 0;
        // Troca de cena: descontinuidade, corrente em repouso de novo.
        host.ChangeScene();
        host.Tick();
        CHECK(Unchanged(DrawHat(host, 0)));
        // Criança: dobradiça e corrente menores.
        gSave[1] = 1;
        host.Tick();
        DrawHat(host, 0);
        CHECK(provider.Anchor() == 500.0f);
        gSave[1] = 0;
        // Unload: hook some; limb volta intocado; release devolve INVALID_ARGUMENT.
        host.Unload(mod);
        provider.Shutdown();
        CHECK(provider.ReleaseStatus() == SHIP_NATIVE_INVALID_ARGUMENT && host.HookCount(mod) == 0);
        host.Tick();
        for (int i = 0; i < 3; ++i)
            CHECK(Unchanged(DrawHat(host, 50.0f * i)));
    }
    // Vento da faixa WIND, lido em CONSUMERS: com vento o gorro sai do repouso parado.
    {
        int16_t calm[3]{}, windy[3]{};
        for (int pass = 0; pass < 2; ++pass) {
            Host host;
            Mod& mod = host.AddMod(ModId);
            Mod& weather = host.AddMod("linkspan.world_weather");
            Provider provider;
            FakeWeather fake;
            CHECK(Start(host, mod, provider) == SHIP_NATIVE_OK);
            if (pass == 1)
                CHECK(fake.Start(host, weather));
            ShipOotLimbTransformHookV1 hat{};
            for (int i = 0; i < 40; ++i) {
                host.Tick();
                hat = DrawHat(host, 0);
            }
            CHECK(provider.HasWind() == (pass == 1));
            std::memcpy(pass ? windy : calm, hat.rot, sizeof(calm));
        }
        CHECK(std::memcmp(calm, windy, sizeof(calm)) != 0);
    }
    // Sem gSaveContext no catálogo público: recusa a carga.
    {
        Host host;
        Mod& mod = host.AddMod(ModId);
        Provider provider;
        CHECK(host.Init(mod, [&](const ShipNativeRuntime* rt) { return provider.Init(rt); }) ==
              SHIP_NATIVE_UNSUPPORTED);
    }
    std::puts("hat-physics: contrato ok");
    return 0;
}
