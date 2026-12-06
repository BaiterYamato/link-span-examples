#include "weather_core.h"
#include "sky_scenes.h"

namespace world_weather {

using namespace linkspan_contract;

ShipNativeStatus Provider::Init(const ShipNativeRuntime* runtime) {
    environment_ = Service<ShipOotEnvironmentV1>(runtime, LINKSPAN_OOT_ENVIRONMENT_SERVICE,
                                                 LINKSPAN_OOT_GRAPHICS_SERVICE_VERSION);
    if (!environment_ || !snapshots_.Acquire(runtime))
        return SHIP_NATIVE_UNSUPPORTED;
    resource_ = snapshots_.Declare(WeatherSnapshotName, LINKSPAN_OOT_SNAPSHOT_F32_BUFFER, 16, 1, 1,
                                   WeatherSnapshotBytes);
    if (!resource_)
        return SHIP_NATIVE_FAILURE;
    // Vento antes dos consumidores; umidade junto das superfícies (graphics-contract.md, "Ordem de tick").
    if (AddTick(hooks_, runtime, LINKSPAN_OOT_TICK_PRIORITY_WIND, &WindTick, this) != SHIP_NATIVE_OK ||
        AddTick(hooks_, runtime, LINKSPAN_OOT_TICK_PRIORITY_SURFACE, &SurfaceTick, this) != SHIP_NATIVE_OK)
        return SHIP_NATIVE_FAILURE;
    return SHIP_NATIVE_OK;
}

void Provider::Shutdown() {
    // O host já removeu hooks e objetos; release só confirma o bloqueio do dono.
    releaseStatus_ = snapshots_.Release();
    environment_ = nullptr;
    resource_ = 0;
}

bool Provider::Read(const ShipNativeHookCall* call, ShipOotEnvironmentFrameV1& frame) {
    const auto* play = Payload<ShipOotPlayHookV1>(call);
    if (!play || !ReadFrame(environment_, play->play_state, frame)) {
        // Fora de gameplay: estado neutro, sem publicar (não há época válida).
        wind_.Step({});
        wet_.Step({});
        frame_ = {};
        return false;
    }
    return true;
}

void Provider::Publish(uint64_t epoch) {
    if (!snapshots_.Requested(resource_))
        return;
    // Época antiga devolve FAILURE e mantém a revisão anterior; o próximo tick republica.
    if (snapshots_.Publish(resource_, &frame_, sizeof(frame_), epoch) == SHIP_NATIVE_OK)
        ++publishes_;
}

ShipNativeStatus SHIP_NATIVE_CALL Provider::WindTick(void* user, const ShipNativeHookCall* call) {
    auto& self = *static_cast<Provider*>(user);
    ShipOotEnvironmentFrameV1 frame;
    if (!self.Read(call, frame))
        return SHIP_NATIVE_OK;
    WindField::Input in;
    in.session = static_cast<std::uintptr_t>(frame.scene_epoch);
    in.scene = frame.scene_id;
    in.tick = frame.frame;
    in.paused = frame.paused != 0;
    in.direction = { frame.wind_direction[0], frame.wind_direction[1], frame.wind_direction[2] };
    in.speed = WindField::EffectiveSpeed(frame.wind_speed, OutdoorScene(frame.scene_id), AmbientWind);
    self.frame_.wind = self.wind_.Step(in);
    self.Publish(frame.scene_epoch);
    return SHIP_NATIVE_OK;
}

ShipNativeStatus SHIP_NATIVE_CALL Provider::SurfaceTick(void* user, const ShipNativeHookCall* call) {
    auto& self = *static_cast<Provider*>(user);
    ShipOotEnvironmentFrameV1 frame;
    if (!self.Read(call, frame))
        return SHIP_NATIVE_OK;
    WetSurface::Input in;
    in.session = static_cast<std::uintptr_t>(frame.scene_epoch);
    in.scene = frame.scene_id;
    in.outdoor = OutdoorScene(frame.scene_id);
    in.skybox = in.outdoor ? 1 : 0; // só detecta troca; o V1 não expõe o skybox real
    in.tick = frame.frame;
    in.paused = frame.paused != 0;
    in.rain = frame.rain;
    in.flash = 0.0f; // o V1 não expõe sLightningFlashAlpha
    const float x = frame.wind_direction[0], y = frame.wind_direction[1], z = frame.wind_direction[2];
    const float length = std::sqrt(x * x + y * y + z * z);
    if (length > 0.0f && std::isfinite(frame.wind_speed)) {
        const float speed = frame.wind_speed / length;
        in.wind = { x * speed, y * speed, z * speed };
    }
    self.frame_.wet = self.wet_.Step(in);
    self.Publish(frame.scene_epoch);
    return SHIP_NATIVE_OK;
}

} // namespace world_weather
