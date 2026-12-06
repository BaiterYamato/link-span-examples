#include "debris_core.h"

#include <algorithm>

namespace persistent_debris {

using namespace linkspan_contract;
using rigid_debris::Quat;
using rigid_debris::Vec3;

namespace {
// BGCHECK_SCENE em soh/include/z64bgcheck.h no host A3. O valor 50 já pode ser um ator DynaPoly.
constexpr int32_t SceneFloorBgId = 0x7FFF;

constexpr char OtrPrefix[] = "__OTR__";
constexpr size_t OtrPrefixLength = sizeof(OtrPrefix) - 1;

bool Asset(const void* dl, const char* name) {
    if (!dl || std::memcmp(dl, OtrPrefix, OtrPrefixLength) != 0)
        return false;
    return std::strncmp(static_cast<const char*>(dl), name, std::strlen(name) + 1) == 0;
}
Vec3 Vector(const float* p) {
    return { p[0], p[1], p[2] };
}
} // namespace

Material Identify(int16_t object, const void* dl, const char** path) {
    *path = nullptr;
    if (!dl)
        return Material::None;
    if (object == ObjectGameplayFieldKeep) {
        if (Asset(dl, FieldFragmentDL))
            return *path = FieldFragmentDL, Material::Stone;
        if (Asset(dl, SilverRockFragmentDL))
            return *path = SilverRockFragmentDL, Material::Stone;
    } else if (object == ObjectGameplayDangeonKeep) {
        if (Asset(dl, PotFragmentDL))
            return *path = PotFragmentDL, Material::Pot;
        if (Asset(dl, WoodenBoxFragmentDL))
            return *path = WoodenBoxFragmentDL, Material::Wood;
    } else if (object == ObjectTsubo && Asset(dl, TsuboFragmentDL)) {
        return *path = TsuboFragmentDL, Material::Pot;
    } else if (object == ObjectBombiwa && Asset(dl, BombiwaFragmentDL)) {
        return *path = BombiwaFragmentDL, Material::Stone;
    }
    return Material::None;
}

ShipNativeStatus Provider::Init(const ShipNativeRuntime* runtime) {
    environment_ = Service<ShipOotEnvironmentV1>(runtime, LINKSPAN_OOT_ENVIRONMENT_SERVICE,
                                                 LINKSPAN_OOT_GRAPHICS_SERVICE_VERSION);
    world_ = Service<ShipOotWorldV1>(runtime, LINKSPAN_OOT_WORLD_SERVICE, LINKSPAN_OOT_WORLD_VERSION);
    render_ = Service<ShipOotRenderV4>(runtime, LINKSPAN_OOT_RENDER_SERVICE, LINKSPAN_OOT_RENDER_VERSION_4);
    if (!environment_ || !environment_->display_list_resident || !world_ || !world_->raycast_floor ||
        !world_->wall_check || !world_->water_surface || !render_ || !render_->draw_display_list ||
        !render_->matrix_push || !render_->matrix_pop || !render_->matrix_translate_new ||
        !render_->matrix_rotate_axis || !render_->matrix_scale || !render_->interpolation_begin ||
        !render_->interpolation_end || !render_->emit_prim_color)
        return SHIP_NATIVE_UNSUPPORTED;
    // Fragmento: TRANSFORM consumível. Explosão: OBSERVE, nunca suprime o original.
    if (hooks_.Add(runtime, LINKSPAN_OOT_HOOK_EFFECT, LINKSPAN_OOT_HOOK_EFFECT_VERSION, sizeof(ShipOotEffectHookV1),
                   SHIP_NATIVE_HOOK_TRANSFORM, SHIP_NATIVE_HOOK_BEFORE, 0, &OnFragment, this) != SHIP_NATIVE_OK ||
        hooks_.Add(runtime, LINKSPAN_OOT_HOOK_EFFECT, LINKSPAN_OOT_HOOK_EFFECT_VERSION, sizeof(ShipOotEffectHookV1),
                   SHIP_NATIVE_HOOK_OBSERVE, SHIP_NATIVE_HOOK_AFTER, 0, &OnExplosion, this) != SHIP_NATIVE_OK ||
        AddTick(hooks_, runtime, LINKSPAN_OOT_TICK_PRIORITY_CONSUMERS, &OnTick, this) != SHIP_NATIVE_OK ||
        hooks_.Add(runtime, LINKSPAN_OOT_HOOK_WORLD_DRAW, LINKSPAN_OOT_HOOK_WORLD_DRAW_VERSION,
                   sizeof(ShipOotWorldDrawHookV1), SHIP_NATIVE_HOOK_OBSERVE, SHIP_NATIVE_HOOK_AFTER, 0, &OnWorldDraw,
                   this) != SHIP_NATIVE_OK)
        return SHIP_NATIVE_FAILURE;
    return SHIP_NATIVE_OK;
}

void Provider::Shutdown() {
    // Nenhum serviço com dono: o host já removeu os hooks; só soltar as cópias retidas.
    Clear();
    environment_ = nullptr;
    world_ = nullptr;
    render_ = nullptr;
}

void Provider::Clear() {
    pool_.Reset();
    visuals_ = {};
    hasTick_ = hasPlayer_ = hasExplosionTick_ = false;
    explosionCount_ = 0;
}

// Troca de época, cena, sala ou contador que volta: as listas retidas deixam de valer (graphics-contract.md, Retenção).
void Provider::Prepare(const ShipOotEnvironmentFrameV1& frame) {
    if (session_ == frame.scene_epoch && scene_ == frame.scene_id && room_ == frame.room_id &&
        !(hasTick_ && frame.frame < lastTick_))
        return;
    Clear();
    session_ = frame.scene_epoch;
    scene_ = frame.scene_id;
    room_ = frame.room_id;
}

bool Provider::Floor(void* context, Vec3 point, rigid_debris::Ground& out) {
    auto& self = *static_cast<Provider*>(context);
    // Sonda curta acima do canto: corrige penetração sem escolher andares muito acima.
    ShipOotWorldHitV1 hit{};
    hit.size = sizeof(hit);
    if (self.world_->raycast_floor(point.x, point.y + 12, point.z, &hit) != SHIP_NATIVE_OK || !hit.hit ||
        hit.bg_id != SceneFloorBgId || !std::isfinite(hit.pos[1]) || hit.pos[1] <= -32000.0f || !Finite3(hit.normal))
        return false;
    out.height = hit.pos[1];
    out.normal = rigid_debris::Unit({ hit.normal[0], hit.normal[1], hit.normal[2] });
    return out.normal.y > .05f;
}

bool Provider::Wall(void* context, Vec3 previous, Vec3 next, float radius, rigid_debris::Wall& out) {
    auto& self = *static_cast<Provider*>(context);
    const float from[3]{ previous.x, previous.y, previous.z }, to[3]{ next.x, next.y, next.z };
    ShipOotWorldHitV1 hit{};
    hit.size = sizeof(hit);
    if (self.world_->wall_check(from, to, radius, 0.0f, &hit) != SHIP_NATIVE_OK || !hit.hit || !Finite3(hit.pos))
        return false;
    out.push = Vector(hit.pos) - next;
    out.normal = rigid_debris::Unit(out.push);
    return rigid_debris::Finite(out.push);
}

bool Provider::Water(void* context, Vec3 point, float& surface) {
    auto& self = *static_cast<Provider*>(context);
    surface = point.y;
    return self.world_->water_surface(point.x, point.z, &surface) == SHIP_NATIVE_OK && std::isfinite(surface);
}

ShipNativeStatus SHIP_NATIVE_CALL Provider::OnFragment(void* user, const ShipNativeHookCall* call) {
    auto& self = *static_cast<Provider*>(user);
    auto* effect = Payload<ShipOotEffectHookV1>(call);
    if (!effect || effect->kind != LINKSPAN_OOT_EFFECT_FRAGMENT || effect->consumed)
        return SHIP_NATIVE_OK;
    const auto& f = effect->event.fragment;
    const auto& ref = f.display_list;
    ShipOotEnvironmentFrameV1 frame;
    if (!ReadFrame(self.environment_, effect->play_state, frame) || frame.paused || !Finite3(f.position) ||
        !Finite3(f.velocity) || f.scale <= 0 || ref.size < sizeof(ShipOotDisplayListRefV1))
        return SHIP_NATIVE_UNSUPPORTED;
    // Só lista retida de objeto carregado, da época atual.
    if (ref.object_slot < 0 || ref.scene_epoch != frame.scene_epoch || ref.object_id != f.object_id)
        return SHIP_NATIVE_UNSUPPORTED;
    const char* path = nullptr;
    const Material material = Identify(f.object_id, ref.display_list, &path);
    if (material == Material::None)
        return SHIP_NATIVE_UNSUPPORTED;
    self.Prepare(frame);
    rigid_debris::Spawn s;
    s.position = Vector(f.position);
    s.velocity = Vector(f.velocity) * 20;
    // Aproximações de caixa por material, na escala visual do vanilla (PersistentDebris.cpp).
    const float size = std::clamp(f.scale * (material == Material::Stone ? .17f : .055f), .35f, 7.0f);
    s.halfExtents = { size, size * (material == Material::Stone ? .8f : .3f), size * .8f };
    const float density = material == Material::Wood ? .45f : (material == Material::Stone ? 2.7f : 1.7f);
    s.mass = 8 * s.halfExtents.x * s.halfExtents.y * s.halfExtents.z * density * self.pool_.config.waterDensity;
    s.restitution = material == Material::Stone ? .22f : .3f;
    s.friction = material == Material::Wood ? .7f : .6f;
    // Derivação determinística: não consome o RNG do jogo.
    const float seed = static_cast<float>((self.nextEpoch_ % 127) + 1);
    s.orientation = Quat::AxisAngle({ 1, .7f, .3f }, seed * .713f);
    const unsigned spin = (static_cast<unsigned>(static_cast<uint16_t>(f.flags)) >> 5) & 3;
    s.angularVelocity = Vec3{ 1, .27f, .43f } * static_cast<float>(spin * 3);
    const auto id = self.pool_.Insert(s);
    if (id == rigid_debris::Pool::invalid)
        return SHIP_NATIVE_UNSUPPORTED;
    if (self.nextEpoch_ == 0x7fffffff)
        self.nextEpoch_ = 0;
    auto& v = self.visuals_[id];
    // A lista retida mantém a referência do evento. O render V4 exige o caminho sem a assinatura OTR.
    v.path = path + OtrPrefixLength;
    v.ref = ref;
    v.color = f.color_index;
    v.scale = f.scale / 256.0f;
    v.translucent = (f.flags & 0x80) != 0;
    v.epoch = ++self.nextEpoch_;
    effect->consumed = 1;
    return SHIP_NATIVE_OK;
}

ShipNativeStatus SHIP_NATIVE_CALL Provider::OnExplosion(void* user, const ShipNativeHookCall* call) {
    auto& self = *static_cast<Provider*>(user);
    const auto* effect = Payload<ShipOotEffectHookV1>(call);
    if (!effect || effect->kind != LINKSPAN_OOT_EFFECT_EXPLOSION || !Finite3(effect->event.explosion.position))
        return SHIP_NATIVE_OK;
    ShipOotEnvironmentFrameV1 frame;
    if (!ReadFrame(self.environment_, effect->play_state, frame) || frame.paused)
        return SHIP_NATIVE_OK;
    self.Prepare(frame);
    if (!self.hasExplosionTick_ || self.explosionTick_ != frame.frame) {
        self.explosionTick_ = frame.frame;
        self.explosionCount_ = 0;
        self.hasExplosionTick_ = true;
    }
    const Vec3 p = Vector(effect->event.explosion.position);
    for (uint32_t i = 0; i < self.explosionCount_; ++i)
        if (rigid_debris::Length(self.explosions_[i] - p) < 1)
            return SHIP_NATIVE_OK;
    if (self.explosionCount_ < self.explosions_.size())
        self.explosions_[self.explosionCount_++] = p;
    self.pool_.Explosion(p);
    return SHIP_NATIVE_OK;
}

ShipNativeStatus SHIP_NATIVE_CALL Provider::OnTick(void* user, const ShipNativeHookCall* call) {
    auto& self = *static_cast<Provider*>(user);
    const auto* play = Payload<ShipOotPlayHookV1>(call);
    ShipOotEnvironmentFrameV1 frame;
    if (!play || !ReadFrame(self.environment_, play->play_state, frame)) {
        self.Clear();
        self.session_ = 0;
        return SHIP_NATIVE_OK;
    }
    self.Prepare(frame);
    if (self.hasTick_ && self.lastTick_ == frame.frame)
        return SHIP_NATIVE_OK;
    self.lastTick_ = frame.frame;
    self.hasTick_ = true;
    if (frame.paused) {
        self.hasPlayer_ = false;
        return SHIP_NATIVE_OK;
    }
    if (Finite3(frame.player_position)) {
        const Vec3 position = Vector(frame.player_position);
        const Vec3 velocity = self.hasPlayer_ ? (position - self.previousPlayer_) * 20 : Vec3{};
        // Transições e teleporte não viram um chute de velocidade arbitrária.
        if (rigid_debris::Length(velocity) < 2000)
            self.pool_.PushSphere(position + Vec3{ 0, 3, 0 }, velocity, 10);
        self.previousPlayer_ = position;
        self.hasPlayer_ = true;
    } else {
        self.hasPlayer_ = false;
    }
    self.pool_.Step({ &self, &Floor, &Wall, &Water });
    return SHIP_NATIVE_OK;
}

// Dentro da captura do mundo, na camada do caco; cada lista retida é revalidada no mesmo quadro.
ShipNativeStatus SHIP_NATIVE_CALL Provider::OnWorldDraw(void* user, const ShipNativeHookCall* call) {
    auto& self = *static_cast<Provider*>(user);
    const auto* draw = Payload<ShipOotWorldDrawHookV1>(call);
    if (!draw || !self.render_ || self.pool_.Count() == 0)
        return SHIP_NATIVE_OK;
    const bool translucent = draw->layer == LINKSPAN_OOT_WORLD_DRAW_TRANSLUCENT;
    const uint8_t layer = translucent ? LINKSPAN_OOT_RENDER_TRANSLUCENT : LINKSPAN_OOT_RENDER_OPAQUE;
    const auto& r = *self.render_;
    // Cores da referência 668d1c6e9 (PersistentDebris.cpp:169-182); índice fora de 0..1 não emite cor.
    static constexpr uint8_t colors[2][3] = { { 255, 255, 255 }, { 235, 170, 130 } };
    for (std::size_t i = 0; i < rigid_debris::Pool::capacity; ++i) {
        const auto& body = self.pool_.Get(i);
        if (!body.active)
            continue;
        const Visual& v = self.visuals_[i];
        uint32_t resident = 0;
        if (self.environment_->display_list_resident(draw->play_state, &v.ref, &resident) != SHIP_NATIVE_OK ||
            resident != 1) {
            // Cópia inválida: descartar (objeto descarregado, outro slot/segmento ou época antiga).
            self.pool_.Remove(i);
            self.visuals_[i] = {};
            continue;
        }
        if (v.translucent != translucent || !v.path)
            continue;
        r.interpolation_begin(&v, v.epoch);
        if (r.matrix_push() != SHIP_NATIVE_OK) {
            r.interpolation_end();
            continue;
        }
        r.matrix_translate_new(body.position.x, body.position.y, body.position.z);
        const Quat q = body.orientation.Normalized();
        const float s = std::sqrt(std::max(0.0f, 1.0f - q.w * q.w));
        if (s > 1e-6f)
            r.matrix_rotate_axis(2.0f * std::acos(std::clamp(q.w, -1.0f, 1.0f)), q.x / s, q.y / s, q.z / s);
        r.matrix_scale(v.scale, v.scale, v.scale);
        bool canDraw = true;
        if (v.color >= 0 && v.color < 2) {
            // Se a emissão de cor falhar, pula o desenho para não herdar cor residual de outra instância.
            canDraw = r.emit_prim_color(layer, 0, 0, colors[v.color][0], colors[v.color][1], colors[v.color][2], 255) ==
                      SHIP_NATIVE_OK;
        }
        if (canDraw)
            r.draw_display_list(draw->play_state, v.path, layer);
        r.matrix_pop();
        r.interpolation_end();
    }
    return SHIP_NATIVE_OK;
}

} // namespace persistent_debris
