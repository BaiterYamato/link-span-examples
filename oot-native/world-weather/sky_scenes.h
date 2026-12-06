#pragma once
// O environment V1 não expõe skybox nem flash de relâmpago (graphics-contract.md, linkspan.oot.environment).
// No host, WetSurface (ExposedSky) e WindField (AmbientSky) decidiam pelo skybox. Aqui a decisão é do mod,
// por cena: áreas externas do overworld, da cidadela e do pátio, pelos nomes de soh/include/tables/scene_table.h
// (Shipwright 668d1c6e9). É uma inferência por nome, não conferida contra o skybox real de cada cena; Zora's
// Domain (0x58) e Goron City (0x62) ficam fora por serem cavernas.
namespace world_weather {
inline bool OutdoorScene(int scene) {
    if (scene >= 0x1B && scene <= 0x22) // entrada, beco e mercado (dia, noite, ruínas)
        return true;
    switch (scene) {
        case 0x45: // SCENE_CASTLE_COURTYARD_GUARDS_DAY
        case 0x46: // SCENE_CASTLE_COURTYARD_GUARDS_NIGHT
        case 0x4A: // SCENE_CASTLE_COURTYARD_ZELDA
            return true;
        case 0x58: // SCENE_ZORAS_DOMAIN
        case 0x62: // SCENE_GORON_CITY
            return false;
        default:
            return scene >= 0x51 && scene <= 0x64; // spot00..ganon_tou
    }
}
} // namespace world_weather
