#include "leaves_core.h"

namespace detached_leaves {

using namespace linkspan_contract;

ShipNativeStatus Provider::Init(const ShipNativeRuntime* runtime) {
    environment_ = Service<ShipOotEnvironmentV1>(runtime, LINKSPAN_OOT_ENVIRONMENT_SERVICE,
                                                 LINKSPAN_OOT_GRAPHICS_SERVICE_VERSION);
    world_ = Service<ShipOotWorldV1>(runtime, LINKSPAN_OOT_WORLD_SERVICE, LINKSPAN_OOT_WORLD_VERSION);
    render_ = Service<ShipOotRenderV4>(runtime, LINKSPAN_OOT_RENDER_SERVICE, LINKSPAN_OOT_RENDER_VERSION_4);
    if (!environment_ || !world_ || !world_->raycast_floor || !world_->water_surface || !render_ ||
        !render_->draw_display_list || !render_->matrix_push || !render_->matrix_pop ||
        !render_->matrix_translate_new || !render_->matrix_rotate_axis || !render_->matrix_scale ||
        !render_->interpolation_begin || !render_->interpolation_end || !render_->emit_prim_color ||
        !snapshots_.Acquire(runtime))
        return SHIP_NATIVE_UNSUPPORTED;
    touches_ = snapshots_.Declare(TouchesSnapshotName, LINKSPAN_OOT_SNAPSHOT_BYTES, TouchesCapacity, 1, 1,
                                  TouchesCapacity);
    weather_ = snapshots_.Subscribe(WeatherSnapshotName); // opcional: sem world-weather, vento zero
    if (!touches_)
        return SHIP_NATIVE_FAILURE;
    if (hooks_.Add(runtime, LINKSPAN_OOT_HOOK_EFFECT, LINKSPAN_OOT_HOOK_EFFECT_VERSION, sizeof(ShipOotEffectHookV1),
                   SHIP_NATIVE_HOOK_TRANSFORM, SHIP_NATIVE_HOOK_BEFORE, 0, &OnEffect, this) != SHIP_NATIVE_OK ||
        AddTick(hooks_, runtime, LINKSPAN_OOT_TICK_PRIORITY_CONSUMERS, &OnTick, this) != SHIP_NATIVE_OK ||
        hooks_.Add(runtime, LINKSPAN_OOT_HOOK_WORLD_DRAW, LINKSPAN_OOT_HOOK_WORLD_DRAW_VERSION,
                   sizeof(ShipOotWorldDrawHookV1), SHIP_NATIVE_HOOK_OBSERVE, SHIP_NATIVE_HOOK_AFTER, 0, &OnWorldDraw,
                   this) != SHIP_NATIVE_OK)
        return SHIP_NATIVE_FAILURE;
    return SHIP_NATIVE_OK;
}

void Provider::Shutdown() {
    releaseStatus_ = snapshots_.Release();
    environment_ = nullptr;
    world_ = nullptr;
    render_ = nullptr;
    Reset();
}

void Provider::Reset() {
    pool_.Reset();
    session_ = 0;
    scene_ = room_ = -1;
    lastTick_ = 0;
    initialized_ = false;
}

// Troca de época, cena, sala ou contador que volta: pool e RNG visual recomeçam (DetachedLeaves.cpp, Prepare).
void Provider::Prepare(const ShipOotEnvironmentFrameV1& frame) {
    if (initialized_ && session_ == frame.scene_epoch && scene_ == frame.scene_id && room_ == frame.room_id &&
        frame.frame >= lastTick_)
        return;
    pool_.Reset();
    session_ = frame.scene_epoch;
    scene_ = frame.scene_id;
    room_ = frame.room_id;
    lastTick_ = frame.frame;
    initialized_ = true;
    emitter_.Reset(scene_);
}

leaves::Surface Provider::Sample(void* context, leaves::Vec3 position, float ceiling) {
    auto& self = *static_cast<Provider*>(context);
    leaves::Surface surface;
    ShipOotWorldHitV1 hit{};
    hit.size = sizeof(hit);
    // Só chão estático da cena (bg 50), sem superfície tipo 6; nenhum polígono é retido.
    if (self.world_->raycast_floor(position.x, ceiling, position.z, &hit) == SHIP_NATIVE_OK && hit.hit &&
        hit.bg_id == 50 && hit.floor_type != 6 && std::isfinite(hit.pos[1]) && hit.pos[1] > -32000.0f &&
        Finite3(hit.normal)) {
        surface.ground = true;
        surface.groundY = hit.pos[1];
        surface.normal = { hit.normal[0], hit.normal[1], hit.normal[2] };
    }
    float waterY = position.y;
    if (self.world_->water_surface(position.x, position.z, &waterY) == SHIP_NATIVE_OK && std::isfinite(waterY)) {
        surface.water = true;
        surface.waterY = waterY;
    }
    return surface;
}

void Provider::PublishTouches(const leaves::Events* events, uint64_t epoch) {
    std::size_t count = 0;
    if (events) {
        for (std::size_t i = 0; i < events->count && count < records_.size(); ++i) {
            const auto& p = events->water[i].position;
            // Mesmo raio que DetachedLeaves.cpp passava a WaterRipple_OnRipple.
            records_[count++] = { p.x, p.y, p.z, 20, 80 };
        }
    }
    // Vazio também é publicado: o leitor distingue "nenhum toque" de "sem emissor".
    snapshots_.Publish(touches_, records_.data(), static_cast<uint32_t>(count * sizeof(WaterTouchV1)), epoch);
}

ShipNativeStatus SHIP_NATIVE_CALL Provider::OnEffect(void* user, const ShipNativeHookCall* call) {
    auto& self = *static_cast<Provider*>(user);
    auto* effect = Payload<ShipOotEffectHookV1>(call);
    if (!effect || (effect->kind != LINKSPAN_OOT_EFFECT_BUSH_CUT && effect->kind != LINKSPAN_OOT_EFFECT_TREE_LEAF))
        return SHIP_NATIVE_OK;
    // Outro TRANSFORM já assumiu: preservar consumed=1 e não emitir de novo.
    if (effect->consumed)
        return SHIP_NATIVE_OK;
    ShipOotEnvironmentFrameV1 frame;
    if (!ReadFrame(self.environment_, effect->play_state, frame) || frame.paused)
        return SHIP_NATIVE_UNSUPPORTED; // sem consumo: o host roda o vanilla uma vez
    self.Prepare(frame);
    if (effect->kind == LINKSPAN_OOT_EFFECT_BUSH_CUT) {
        const auto& cut = effect->event.bush_cut;
        // Só as pontas: caules, drops e RNG continuam no caminho original.
        if (!Finite3(cut.position) || !std::isfinite(cut.scale[0]) || cut.scale[0] <= 0)
            return SHIP_NATIVE_UNSUPPORTED;
        self.emitter_.BushCut(self.pool_, { cut.position[0], cut.position[1], cut.position[2] }, cut.scale[0]);
    } else {
        const auto& leaf = effect->event.tree_leaf;
        if (!Finite3(leaf.position))
            return SHIP_NATIVE_UNSUPPORTED;
        const float yaw = static_cast<float>(leaf.yaw) * (leaves::Pi / 32768.0f);
        const bool yellow = (leaf.leaf_type & 0xFF) == WoodLeafYellow;
        self.emitter_.TreeLeaf(self.pool_, { leaf.position[0], leaf.position[1], leaf.position[2] }, yaw, yellow);
    }
    effect->consumed = 1;
    return SHIP_NATIVE_OK;
}

ShipNativeStatus SHIP_NATIVE_CALL Provider::OnTick(void* user, const ShipNativeHookCall* call) {
    auto& self = *static_cast<Provider*>(user);
    const auto* play = Payload<ShipOotPlayHookV1>(call);
    ShipOotEnvironmentFrameV1 frame;
    if (!play || !ReadFrame(self.environment_, play->play_state, frame)) {
        self.Reset();
        return SHIP_NATIVE_OK;
    }
    self.Prepare(frame);
    // Idempotente por frame de gameplay; o tick que reiniciou o pool não avança (DetachedLeaves.cpp, Tick).
    const bool advance = frame.frame != self.lastTick_;
    self.lastTick_ = frame.frame;
    if (!advance || frame.paused) {
        self.PublishTouches(nullptr, frame.scene_epoch);
        return SHIP_NATIVE_OK;
    }
    // Vento do tick publicado na faixa WIND; sem snapshot, valor neutro.
    WindField::Frame wind{};
    ShipOotSnapshotInfoV1 info;
    const bool hasWind = self.snapshots_.Read(self.weather_, self.weatherBytes_, info) == SHIP_NATIVE_OK &&
                         info.desc.schema_version == 1 && self.weatherBytes_.size() == WeatherSnapshotBytes;
    if (hasWind)
        std::memcpy(&wind, self.weatherBytes_.data() + 32, sizeof(wind));
    leaves::Winds winds{};
    for (std::size_t i = 0; i < leaves::Capacity && hasWind; ++i) {
        const auto& leaf = self.pool_.Items()[i];
        if (leaf.state == leaves::State::Free)
            continue;
        const auto v = WindField::VelocityAt(wind, leaf.position.x, leaf.position.z);
        winds[i] = { v[0], v[1], v[2] };
    }
    const auto events = self.pool_.Step({ &self, &Sample }, winds);
    self.PublishTouches(&events, frame.scene_epoch);
    return SHIP_NATIVE_OK;
}

// Dentro da captura do mundo: as folhas entram em sombras e na oclusão da névoa.
ShipNativeStatus SHIP_NATIVE_CALL Provider::OnWorldDraw(void* user, const ShipNativeHookCall* call) {
    auto& self = *static_cast<Provider*>(user);
    const auto* draw = Payload<ShipOotWorldDrawHookV1>(call);
    if (!draw || !self.render_ || draw->layer != LINKSPAN_OOT_WORLD_DRAW_OPAQUE || !self.initialized_ ||
        draw->scene_epoch != self.session_ || self.pool_.Count() == 0)
        return SHIP_NATIVE_OK;
    const auto& r = *self.render_;
    if (r.matrix_push() != SHIP_NATIVE_OK)
        return SHIP_NATIVE_OK;
    for (const auto& leaf : self.pool_.Items()) {
        if (leaf.state == leaves::State::Free || leaf.size <= 0)
            continue;
        r.interpolation_begin(&leaf, static_cast<int32_t>(leaf.generation));
        r.matrix_translate_new(leaf.position.x, leaf.position.y, leaf.position.z);
        // Eixo Y da placa até a normal do solo, depois yaw, pêndulo e a ponta deitada (DetachedLeaves.cpp, Draw).
        const auto n = leaves::Unit(leaf.normal);
        const float axisLength = std::hypot(n.z, n.x);
        if (axisLength > 0.0001f)
            r.matrix_rotate_axis(std::acos(std::clamp(n.y, -1.0f, 1.0f)), n.z / axisLength, 0, -n.x / axisLength);
        r.matrix_rotate_axis(leaf.yaw, 0, 1, 0);
        r.matrix_rotate_axis(leaf.tilt, 1, 0, 0);
        r.matrix_rotate_axis(-0.5f * leaves::Pi, 1, 0, 0);
        const float scale = leaf.scale * leaf.size;
        r.matrix_scale(scale, scale, scale);
        // Cores da referência 668d1c6e9 (DetachedLeaves.cpp:185-188), emitidas inline via Render V4.
        const bool yellow = leaf.kind == leaves::Kind::Yellow;
        const bool bush = leaf.kind == leaves::Kind::Bush;
        const uint8_t red = bush ? 255 : (yellow ? 180 : 50);
        const uint8_t green = bush ? 255 : (yellow ? 155 : 170);
        const uint8_t blue = bush ? 255 : (yellow ? 0 : 70);
        // Se a emissão de cor falhar, pula o desenho para não herdar cor residual de outra instância.
        if (r.emit_prim_color(LINKSPAN_OOT_RENDER_OPAQUE, 0, 0, red, green, blue, 255) == SHIP_NATIVE_OK)
            r.draw_display_list(draw->play_state, LeafDisplayList, LINKSPAN_OOT_RENDER_OPAQUE);
        r.interpolation_end();
    }
    r.matrix_pop();
    return SHIP_NATIVE_OK;
}

} // namespace detached_leaves
