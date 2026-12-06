#include "decals_core.h"

namespace impact_decals {

using namespace linkspan_contract;

ShipNativeStatus Provider::Init(const ShipNativeRuntime* runtime) {
    environment_ = Service<ShipOotEnvironmentV1>(runtime, LINKSPAN_OOT_ENVIRONMENT_SERVICE,
                                                 LINKSPAN_OOT_GRAPHICS_SERVICE_VERSION);
    world_ = Service<ShipOotWorldV1>(runtime, LINKSPAN_OOT_WORLD_SERVICE, LINKSPAN_OOT_WORLD_VERSION);
    if (!environment_ || !world_ || !world_->line_test || !snapshots_.Acquire(runtime))
        return SHIP_NATIVE_UNSUPPORTED;
    resource_ = snapshots_.Declare(DecalsSnapshotName, LINKSPAN_OOT_SNAPSHOT_F32_BUFFER,
                                   static_cast<uint32_t>(decals::ConstantVectors * 4), 1, 1,
                                   static_cast<uint32_t>(sizeof(decals::Frame)));
    if (!resource_)
        return SHIP_NATIVE_FAILURE;
    // Explosão e varrida são observações: nunca suprimem o original (graphics-contract.md, Hooks).
    if (hooks_.Add(runtime, LINKSPAN_OOT_HOOK_EFFECT, LINKSPAN_OOT_HOOK_EFFECT_VERSION, sizeof(ShipOotEffectHookV1),
                   SHIP_NATIVE_HOOK_OBSERVE, SHIP_NATIVE_HOOK_AFTER, 0, &OnEffect, this) != SHIP_NATIVE_OK ||
        AddTick(hooks_, runtime, LINKSPAN_OOT_TICK_PRIORITY_SURFACE, &OnTick, this) != SHIP_NATIVE_OK)
        return SHIP_NATIVE_FAILURE;
    return SHIP_NATIVE_OK;
}

void Provider::Shutdown() {
    releaseStatus_ = snapshots_.Release();
    environment_ = nullptr;
    world_ = nullptr;
    resource_ = 0;
}

void Provider::Reset() {
    pool_.Reset();
    pool_.Synchronize(0, -1, -1);
    hasTick_ = false;
}

// Sincroniza antes dos eventos e avança no máximo um passo por tick, como ImpactDecals.cpp.
bool Provider::Prepare(void* play, ShipOotEnvironmentFrameV1& frame) {
    frame = {};
    if (!snapshots_.Requested(resource_) || !ReadFrame(environment_, play, frame)) {
        Reset();
        return false;
    }
    const uint32_t tick = frame.frame;
    const bool changed =
        pool_.Synchronize(static_cast<std::uintptr_t>(frame.scene_epoch), frame.scene_id, frame.room_id);
    if (changed || (hasTick_ && tick < lastTick_)) {
        if (!changed)
            pool_.Reset();
        lastTick_ = tick;
        hasTick_ = true;
    }
    if (!hasTick_) {
        lastTick_ = tick;
        hasTick_ = true;
    }
    if (tick != lastTick_) {
        // OoT: 20 ticks/s. Sem catch-up depois de pausa ou tick omitido.
        pool_.Step(1.0f / 20.0f, frame.paused != 0);
        lastTick_ = tick;
    }
    return frame.paused == 0;
}

// BGCHECK_SCENE no host A3 (z64bgcheck.h). O ID 50 pode pertencer a DynaPoly.
void Provider::Trace(const float* start, const float* end, decals::Kind kind, float radius) {
    constexpr int32_t SceneBgId = 0x7FFF;
    ShipOotWorldHitV1 hit{};
    hit.size = sizeof(hit);
    if (world_->line_test(start, end,
                          LINKSPAN_OOT_WORLD_LINE_WALL | LINKSPAN_OOT_WORLD_LINE_FLOOR | LINKSPAN_OOT_WORLD_LINE_CEILING,
                          &hit) != SHIP_NATIVE_OK ||
        !hit.hit || hit.bg_id != SceneBgId || hit.floor_type == 6 || !Finite3(hit.pos) || !Finite3(hit.normal))
        return;
    const float length =
        std::sqrt(hit.normal[0] * hit.normal[0] + hit.normal[1] * hit.normal[1] + hit.normal[2] * hit.normal[2]);
    if (!std::isfinite(length) || length < 0.001f)
        return;
    const decals::Vec3 n{ hit.normal[0] / length, hit.normal[1] / length, hit.normal[2] / length };
    const decals::Vec3 p{ hit.pos[0], hit.pos[1], hit.pos[2] };
    if (pool_.Recent(p, n, kind, radius * 0.5f, 0.18f))
        return;
    const bool scorch = kind == decals::Kind::Scorch;
    pool_.Insert(p, n, radius, kind, scorch ? 45.0f : 25.0f, scorch ? 12.0f : 8.0f);
}

void Provider::Publish(uint64_t epoch) {
    const decals::Frame frame = pool_.Publish();
    // Época antiga: FAILURE e revisão anterior preservada; as marcas são da cena que acabou.
    if (snapshots_.Publish(resource_, &frame, sizeof(frame), epoch) == SHIP_NATIVE_FAILURE)
        Reset();
}

ShipNativeStatus SHIP_NATIVE_CALL Provider::OnEffect(void* user, const ShipNativeHookCall* call) {
    auto& self = *static_cast<Provider*>(user);
    const auto* effect = Payload<ShipOotEffectHookV1>(call);
    if (!effect ||
        (effect->kind != LINKSPAN_OOT_EFFECT_EXPLOSION && effect->kind != LINKSPAN_OOT_EFFECT_SWORD_SWEEP))
        return SHIP_NATIVE_OK;
    ShipOotEnvironmentFrameV1 frame;
    if (!self.Prepare(effect->play_state, frame))
        return SHIP_NATIVE_OK;
    if (effect->kind == LINKSPAN_OOT_EFFECT_SWORD_SWEEP) {
        const auto& sweep = effect->event.sword_sweep;
        if (!Finite3(sweep.from) || !Finite3(sweep.to))
            return SHIP_NATIVE_OK;
        self.Trace(sweep.from, sweep.to, decals::Kind::Sword, 12.0f);
    } else {
        const float* origin = effect->event.explosion.position;
        if (!Finite3(origin))
            return SHIP_NATIVE_OK;
        constexpr float reach = 80.0f;
        // Seis sondas por evento. Bomba no ar sem superfície não deixa marca.
        static constexpr float directions[6][3] = { { 0, -1, 0 }, { 0, 1, 0 },  { -1, 0, 0 },
                                                    { 1, 0, 0 },  { 0, 0, -1 }, { 0, 0, 1 } };
        for (const auto& d : directions) {
            const float end[3]{ origin[0] + reach * d[0], origin[1] + reach * d[1], origin[2] + reach * d[2] };
            self.Trace(origin, end, decals::Kind::Scorch, 44.0f);
        }
    }
    self.Publish(frame.scene_epoch);
    return SHIP_NATIVE_OK;
}

ShipNativeStatus SHIP_NATIVE_CALL Provider::OnTick(void* user, const ShipNativeHookCall* call) {
    auto& self = *static_cast<Provider*>(user);
    const auto* play = Payload<ShipOotPlayHookV1>(call);
    ShipOotEnvironmentFrameV1 frame;
    self.Prepare(play ? play->play_state : nullptr, frame);
    if (frame.scene_epoch && self.snapshots_.Requested(self.resource_))
        self.Publish(frame.scene_epoch);
    return SHIP_NATIVE_OK;
}

} // namespace impact_decals
