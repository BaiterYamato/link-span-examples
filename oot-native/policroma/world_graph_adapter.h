#pragma once

#include "PassSource.h"
#include "oot_graphics_services.h"

#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace PolicromaMigration {

struct OwnedTransmissionMaterial {
    int32_t scene_id = -1;
    std::string texture;
    float tint[4]{};
    float light[4]{};
};

struct WorldGraphData {
    std::string name;
    std::vector<std::string> source_paths;
    std::vector<std::string> source_texts;
    std::vector<ShipOotGraphSourceV1> sources;

    std::vector<std::string> texture_names;
    std::vector<std::string> texture_bytes;
    std::vector<ShipOotGraphTextureV1> textures;

    std::vector<std::string> pass_names;
    std::vector<std::string> pass_fragments;
    std::vector<std::string> pass_vertices;
    std::vector<ShaderPacks::SnapshotNames> pass_snapshots;
    std::vector<std::vector<ShipOotGraphInputV1>> pass_inputs;
    std::vector<std::vector<ShipOotGraphBindingV1>> pass_bindings;
    std::vector<ShipOotGraphPassV1> passes;

    std::vector<OwnedTransmissionMaterial> transmissions;

    ShipOotWorldGraphV1 View() const;
};

// Converte uma sequência validada de PassSource (saída de Prepare) para ShipOotWorldGraphV1
// sem depender de nenhum símbolo legado LinkSpan_GetPolicromaBridge*.
bool BuildWorldGraph(std::string_view name, std::span<const ShaderPacks::PassSource> passes, uint32_t host_features,
                     WorldGraphData& output, std::string& error);

} // namespace PolicromaMigration
