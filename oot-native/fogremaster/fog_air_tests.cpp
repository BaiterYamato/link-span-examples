// SDK v1 (D5): o perfil de ar que a FogreMaster envia no flow V2. Prova que o mod produz os mesmos números que o
// host e o renderer usavam e que eles cabem nas regras que o host aplica ao perfil (oot_fog.h).
#include <cmath>
#include <cstddef>
#include <cstdio>

#include "fog_air.h"

#ifndef LINKSPAN_OOT_FOG_FLOW_AIR_PROFILE
#error "fog_air_tests precisa do SDK v1 (LINKSPAN_OOT_FOG_FLOW_AIR_PROFILE)"
#endif

static_assert(sizeof(ShipOotFogAirProfileV1) == 44);
static_assert(offsetof(ShipOotFogFlowV2, air_profile) == offsetof(ShipOotFogFlowV2, detail) + sizeof(void*));

namespace {

int failures = 0;

void check(bool ok, const char* what) {
    if (!ok) {
        std::fprintf(stderr, "FALHOU: %s\n", what);
        ++failures;
    }
}

bool inRange(float v, float lo, float hi) { return std::isfinite(v) && v >= lo && v <= hi; }

// As mesmas regras de soh/soh/native/OotFogAirProfile.h (ReadAirProfile), escritas a partir do contrato público.
bool hostAccepts(const ShipOotFogAirProfileV1& a) {
    if (a.size < sizeof(a) || (a.flags & ~LINKSPAN_OOT_FOG_AIR_SOLAR_GEOMETRY) != 0u) return false;
    if (!inRange(a.half_height, 0.0f, LINKSPAN_OOT_FOG_AIR_MAX_HALF_HEIGHT) ||
        !inRange(a.sun_anisotropy, 0.0f, LINKSPAN_OOT_FOG_AIR_MAX_ANISOTROPY) ||
        !inRange(a.beam_gain, 1.0f, LINKSPAN_OOT_FOG_AIR_MAX_BEAM_GAIN) ||
        !inRange(a.shaft_strength, 0.0f, LINKSPAN_OOT_FOG_AIR_MAX_SHAFT_STRENGTH) ||
        !inRange(a.shaft_radius[0], 0.0f, 1.0e6f) || !inRange(a.shaft_radius[1], 0.0f, 1.0e6f))
        return false;
    return a.shaft_strength == 0.0f || (a.shaft_radius[0] > 0.0f && a.shaft_radius[1] > 0.0f);
}

fogair::Settings canopyOn() {
    fogair::Settings s;
    s.canopy = 100;
    s.canopyCells = true;
    s.mainRoom = true;
    return s;
}

void defaultsMatchTheFormerHostValues() {
    ShipOotFogAirProfileV1 a{};
    check(fogair::kokiriProfile(canopyOn(), a), "dossel ligado sem perfil");
    check(a.size == sizeof(a), "size");
    check(a.half_height == 56.0f, "meia altura 56 (antes KokiriAirHalfHeight)");
    check(a.sun_anisotropy == 0.55f, "fase 0,55 (antes FogreKokiriAirPhase no renderer)");
    check(a.beam_gain == 100 * 0.01f, "ganho padrao 1,0");
    check(a.shaft_strength == 0.0f, "feixe padrao desligado");
    check(a.shaft_height == 285.0f && a.shaft_center[0] == 1100.0f && a.shaft_center[1] == 405.0f &&
              a.shaft_radius[0] == 56.0f && a.shaft_radius[1] == 34.0f,
          "abertura do lago (antes fixa no shader)");
    check(a.flags == LINKSPAN_OOT_FOG_AIR_SOLAR_GEOMETRY, "dossel pede geometria solar");
    check(hostAccepts(a), "host recusaria o perfil padrao");
}

void settingsMapLikeTheFormerCVars() {
    ShipOotFogAirProfileV1 a{};
    auto s = canopyOn();
    s.profile = 0;
    check(fogair::kokiriProfile(s, a) && a.half_height == 0.0f, "FogreKokiriAirProfile=0 tira a faixa de ar");
    s = canopyOn();
    s.phase = 0;
    check(fogair::kokiriProfile(s, a) && a.sun_anisotropy == 0.0f, "FogreKokiriAirPhase=0 isotropico");
    s = canopyOn();
    s.beamGain = 50;
    s.shaft = 999;
    check(fogair::kokiriProfile(s, a) && a.beam_gain == 100 * 0.01f && a.shaft_strength == 300 * 0.01f,
          "clamp de ganho e feixe");
    check(hostAccepts(a), "host recusaria o feixe maximo");
    s.beamGain = 999;
    check(fogair::kokiriProfile(s, a) && a.beam_gain == 300 * 0.01f && hostAccepts(a), "ganho maximo");
}

void onlyMainRoomAndOnlyWhenNeeded() {
    ShipOotFogAirProfileV1 a{};
    auto s = canopyOn();
    s.mainRoom = false;
    check(!fogair::kokiriProfile(s, a), "perfil fora da sala 0");
    fogair::Settings off;
    off.mainRoom = true;
    check(!fogair::kokiriProfile(off, a), "perfil sem dossel nem feixe");
    off.shaft = 120;
    check(fogair::kokiriProfile(off, a) && a.half_height == 0.0f && a.flags == LINKSPAN_OOT_FOG_AIR_SOLAR_GEOMETRY &&
              hostAccepts(a),
          "so feixe: pede geometria solar sem faixa de ar");
}

void flowCarriesTheProfile() {
    ShipOotFogAirProfileV1 a{};
    fogair::kokiriProfile(canopyOn(), a);
    ShipOotFogFlowV2 flow{};
    flow.size = sizeof(flow);
    flow.flags = LINKSPAN_OOT_FOG_FLOW_STACKED_SUPPORTS | LINKSPAN_OOT_FOG_FLOW_AIR_PROFILE;
    flow.air_profile = &a;
    check(flow.size >= offsetof(ShipOotFogFlowV2, air_profile) + sizeof(flow.air_profile), "flow curto");
    check(flow.air_profile->half_height == 56.0f, "flow nao aponta o perfil");
}

} // namespace

int main() {
    defaultsMatchTheFormerHostValues();
    settingsMapLikeTheFormerCVars();
    onlyMainRoomAndOnlyWhenNeeded();
    flowCarriesTheProfile();
    if (failures) return 1;
    std::puts("fog_air: OK");
    return 0;
}
