#pragma once

#include <algorithm>
#include <cstdint>

#include "oot_fog.h"

// SDK v1 (SDK-V1-HOSTCLEAN, D5): o ar acima do dossel de Kokiri. Até a 0.33.8 o host e o renderer guardavam estes
// valores (meia altura 56, fase 0,55, ganho e feixe pelos CVars FogreKokiri*, abertura do lago fixa no shader).
// Agora o mod os envia no perfil de ar do flow V2 (LINKSPAN_OOT_FOG_FLOW_AIR_PROFILE); os números são os mesmos.
#ifdef LINKSPAN_OOT_FOG_FLOW_AIR_PROFILE
namespace fogair {

inline constexpr char ProfileSetting[] = "gDeveloperTools.FogreKokiriAirProfile"; // 0 = suportes sem faixa de ar
inline constexpr char PhaseSetting[] = "gDeveloperTools.FogreKokiriAirPhase";     // 0 = luz do sol isotrópica
inline constexpr char BeamGainSetting[] = "gDeveloperTools.FogreKokiriBeamGain";  // x100, 100..300
inline constexpr char ShaftSetting[] = "gDeveloperTools.FogreKokiriShaftStrength"; // x100, 0..300

inline constexpr float HalfHeight = 56.0f;
inline constexpr float Anisotropy = 0.55f;
// Abertura no dossel acima do lago de Kokiri, por onde o feixe passa.
inline constexpr float ShaftHeight = 285.0f;
inline constexpr float ShaftCenterX = 1100.0f, ShaftCenterZ = 405.0f;
inline constexpr float ShaftRadiusX = 56.0f, ShaftRadiusZ = 34.0f;

struct Settings {
    int profile = 1;  // ProfileSetting
    int phase = 1;    // PhaseSetting
    int beamGain = 100;
    int shaft = 0;
    int canopy = 0;   // gDeveloperTools.FogreKokiriCanopy
    bool canopyCells = false; // o flow leva upper_cells nesta submissão
    bool mainRoom = false;    // sala 0 de Kokiri
};

// false: nada a enviar (fora da sala 0, ou sem faixa de ar e sem pedido de geometria solar).
inline bool kokiriProfile(const Settings& s, ShipOotFogAirProfileV1& out) {
    out = ShipOotFogAirProfileV1{};
    if (!s.mainRoom) return false;
    out.size = sizeof(out);
    out.half_height = s.profile != 0 && s.canopyCells ? HalfHeight : 0.0f;
    out.sun_anisotropy = s.phase != 0 ? Anisotropy : 0.0f;
    out.beam_gain = std::clamp(s.beamGain, 100, 300) * 0.01f;
    out.shaft_strength = std::clamp(s.shaft, 0, 300) * 0.01f;
    out.shaft_height = ShaftHeight;
    out.shaft_center[0] = ShaftCenterX;
    out.shaft_center[1] = ShaftCenterZ;
    out.shaft_radius[0] = ShaftRadiusX;
    out.shaft_radius[1] = ShaftRadiusZ;
    // Com o pack em lights_fog, a sala sem céu normal só captura os oclusores do sol com feixe ou dossel ligado.
    if (s.shaft > 0 || s.canopy > 0) out.flags |= LINKSPAN_OOT_FOG_AIR_SOLAR_GEOMETRY;
    return out.half_height > 0.0f || out.flags != 0u;
}

} // namespace fogair
#endif
