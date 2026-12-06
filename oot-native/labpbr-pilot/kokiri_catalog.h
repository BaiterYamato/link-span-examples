#pragma once

#include "oot_graphics_services.h"

#include <array>
#include <cstdint>
#include <string>
#include <string_view>

namespace LabPbrKokiri {

constexpr std::string_view kModVfsPrefix = "mod/linkspan.labpbr_pilot/materials/";

struct SurfaceSpec {
    const char* material;
    const char* texture_path; // VFS sem __OTR__
    const char* map_stem;
    uint32_t width;
    uint32_t height;
    bool clamp_v;      // LINKSPAN_OOT_MATERIAL_CLAMP_V (cmt clamp)
    bool alpha_cutout; // LINKSPAN_OOT_MATERIAL_ALPHA_CUTOUT (combiner texture_edge)
};

constexpr std::array<SurfaceSpec, 4> kKokiriSurfaces{{
    { "Floor", "scenes/shared/spot04_scene/spot04_sceneTex_010618", "kokiri-floor", 32u, 32u, false, false },
    { "Stone", "scenes/shared/spot04_scene/spot04_room_0Tex_00C708", "kokiri-stone", 32u, 16u, false, false },
    { "Wood", "scenes/shared/spot04_scene/spot04_room_0Tex_00D508", "kokiri-wood", 16u, 32u, true, true },
    { "Vegetation", "scenes/shared/spot04_scene/spot04_room_0Tex_010D08", "kokiri-vegetation", 32u, 64u, true, true },
}};

// Valida caminho VFS interno ao pacote do mod (sem pasta externa, sem __OTR__, sem traversal).
bool ValidModVfsPath(std::string_view path);

struct BuiltMaterial {
    std::string normal_map_vfs;
    std::string specular_map_vfs;
    ShipOotMaterialV1 desc{};
};

// Constrói o descritor V1 com regras exatas de graphics-contract.md:205-239.
// CLAMP_U permanece wildcard (0 na máscara) conforme o catálogo original de Kokiri;
// CLAMP_V e ALPHA_CUTOUT são casados exatamente.
bool BuildMaterialDescriptor(const SurfaceSpec& spec, std::string_view vfs_prefix, BuiltMaterial& out);

} // namespace LabPbrKokiri
