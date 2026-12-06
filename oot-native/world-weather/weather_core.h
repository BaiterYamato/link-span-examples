#pragma once
#include "contract_client.h"
#include "wet_surface_state.h"
#include "wind_field.h"

namespace world_weather {

inline constexpr const char* ModId = "linkspan.world_weather";
inline constexpr float AmbientWind = 40.0f; // gDeveloperTools.WindAmbient padrão do host

// b6 LinkSpanWeather (graphics-contract.md): umidade {chuva, molhamento, segundos, flash}, {vento xyz, exposição};
// vento {velocidade xyz, relógio}, {deslocamento xyz, rajada}. Sempre 64 bytes, schema 1.
struct alignas(16) WeatherFrame {
    WetSurface::Frame wet{};
    WindField::Frame wind{};
};
static_assert(sizeof(WeatherFrame) == linkspan_contract::WeatherSnapshotBytes, "b6 tem 4 float4");

class Provider {
  public:
    ShipNativeStatus Init(const ShipNativeRuntime* runtime);
    void Shutdown();

    const WeatherFrame& Frame() const {
        return frame_;
    }
    ShipNativeStatus ReleaseStatus() const {
        return releaseStatus_;
    }
    unsigned Publishes() const {
        return publishes_;
    }

  private:
    static ShipNativeStatus SHIP_NATIVE_CALL WindTick(void* user, const ShipNativeHookCall* call);
    static ShipNativeStatus SHIP_NATIVE_CALL SurfaceTick(void* user, const ShipNativeHookCall* call);
    bool Read(const ShipNativeHookCall* call, ShipOotEnvironmentFrameV1& frame);
    void Publish(uint64_t epoch);

    const ShipOotEnvironmentV1* environment_ = nullptr;
    linkspan_contract::Snapshots snapshots_;
    linkspan_contract::Hooks hooks_;
    uint64_t resource_ = 0;
    WindField::State wind_;
    WetSurface::State wet_;
    WeatherFrame frame_{};
    ShipNativeStatus releaseStatus_ = SHIP_NATIVE_UNSUPPORTED;
    unsigned publishes_ = 0;
};

} // namespace world_weather
