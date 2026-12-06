#include "world_graph_adapter.h"

#include <algorithm>
#include <cstring>
#include <map>

namespace PolicromaMigration {
namespace {

bool AddSource(std::map<std::string, std::string>& table, const std::string& path, const std::string& text,
               size_t& total_bytes, std::string& error) {
    if (path.empty() || path.size() >= LINKSPAN_OOT_GRAPHICS_MAX_PATH) {
        error = "Caminho de fonte HLSL inválido.";
        return false;
    }
    const auto existing = table.find(path);
    if (existing != table.end()) {
        if (existing->second != text) {
            error = "Fonte duplicada com conteúdo divergente: " + path;
            return false;
        }
        return true;
    }
    if (table.size() >= LINKSPAN_OOT_GRAPH_MAX_SOURCES) {
        error = "Quantidade de fontes excede o limite do contrato.";
        return false;
    }
    if (text.empty() || total_bytes + text.size() > LINKSPAN_OOT_GRAPH_MAX_SOURCE_BYTES) {
        error = "Tamanho total de fontes excede o limite do contrato.";
        return false;
    }
    total_bytes += text.size();
    table.emplace(path, text);
    return true;
}

bool MapInput(int legacy_input, const std::vector<std::string>& texture_names, ShipOotGraphInputV1& out,
              std::string& error) {
    out = {};
    out.size = sizeof(ShipOotGraphInputV1);
    out.sampler_flags = 0u; // Reservado pelo contrato V1; sempre 0.

    if (legacy_input == ShaderPacks::UnboundInput) {
        out.kind = LINKSPAN_OOT_GRAPH_INPUT_NONE;
        return true;
    }
    if (legacy_input == ShaderPacks::SceneColorInput) {
        out.kind = LINKSPAN_OOT_GRAPH_INPUT_SCENE_COLOR;
        return true;
    }
    if (legacy_input == ShaderPacks::SceneDepthInput) {
        out.kind = LINKSPAN_OOT_GRAPH_INPUT_SCENE_DEPTH;
        return true;
    }
    if (legacy_input == ShaderPacks::SceneSunShadowInput) {
        out.kind = LINKSPAN_OOT_GRAPH_INPUT_SCENE_SHADOW;
        out.name = LINKSPAN_OOT_GRAPH_SHADOW_SUN;
        return true;
    }
    if (legacy_input == ShaderPacks::SceneGeometryShadowInput) {
        out.kind = LINKSPAN_OOT_GRAPH_INPUT_SCENE_SHADOW;
        out.name = LINKSPAN_OOT_GRAPH_SHADOW_GEOMETRY;
        return true;
    }
    if (legacy_input == ShaderPacks::SceneFogShadowInput) {
        out.kind = LINKSPAN_OOT_GRAPH_INPUT_SCENE_SHADOW;
        out.name = LINKSPAN_OOT_GRAPH_SHADOW_FOG;
        return true;
    }
    if (legacy_input == ShaderPacks::ScenePointShadowInput) {
        out.kind = LINKSPAN_OOT_GRAPH_INPUT_SCENE_SHADOW;
        out.name = LINKSPAN_OOT_GRAPH_SHADOW_POINT;
        return true;
    }
    if (legacy_input == ShaderPacks::SceneMaterialNormalInput) {
        out.kind = LINKSPAN_OOT_GRAPH_INPUT_SCENE_MATERIAL_NORMAL;
        return true;
    }
    if (legacy_input == ShaderPacks::SceneMaterialSpecularInput) {
        out.kind = LINKSPAN_OOT_GRAPH_INPUT_SCENE_MATERIAL_SPECULAR;
        return true;
    }
    if (legacy_input == ShaderPacks::SceneNoiseInput) {
        out.kind = LINKSPAN_OOT_GRAPH_INPUT_NOISE;
        return true;
    }
    if (legacy_input == ShaderPacks::ZeroInput) {
        out.kind = LINKSPAN_OOT_GRAPH_INPUT_ZERO;
        return true;
    }
    if (legacy_input == ShaderPacks::OneInput) {
        out.kind = LINKSPAN_OOT_GRAPH_INPUT_ONE;
        return true;
    }
    if (ShaderPacks::IsPackTextureInput(legacy_input)) {
        const unsigned idx = ShaderPacks::PackTextureIndex(legacy_input);
        if (idx >= texture_names.size()) {
            error = "Índice de textura do pack fora do intervalo.";
            return false;
        }
        out.kind = LINKSPAN_OOT_GRAPH_INPUT_TEXTURE;
        out.name = texture_names[idx].c_str();
        return true;
    }
    if (ShaderPacks::IsHistoryInput(legacy_input)) {
        out.kind = LINKSPAN_OOT_GRAPH_INPUT_HISTORY;
        out.pass_index = ShaderPacks::HistoryPass(legacy_input);
        out.output_index = ShaderPacks::HistoryOutput(legacy_input);
        return true;
    }
    if (legacy_input > 0) {
        out.kind = LINKSPAN_OOT_GRAPH_INPUT_PREVIOUS_PASS;
        out.pass_index = ShaderPacks::InputPass(legacy_input);
        out.output_index = ShaderPacks::InputOutput(legacy_input);
        return true;
    }
    error = "Entrada de passe desconhecida.";
    return false;
}

} // namespace

ShipOotWorldGraphV1 WorldGraphData::View() const {
    ShipOotWorldGraphV1 graph{};
    graph.size = sizeof(ShipOotWorldGraphV1);
    graph.name = name.c_str();
    graph.sources = sources.empty() ? nullptr : sources.data();
    graph.source_count = static_cast<uint32_t>(sources.size());
    graph.textures = textures.empty() ? nullptr : textures.data();
    graph.texture_count = static_cast<uint32_t>(textures.size());
    graph.passes = passes.empty() ? nullptr : passes.data();
    graph.pass_count = static_cast<uint32_t>(passes.size());
    return graph;
}

bool BuildWorldGraph(std::string_view name, std::span<const ShaderPacks::PassSource> passes, uint32_t host_features,
                     WorldGraphData& output, std::string& error) {
    error.clear();
    output = {};

    if (name.empty() || name.size() >= LINKSPAN_OOT_GRAPHICS_MAX_NAME) {
        error = "Nome do grafo inválido.";
        return false;
    }
    if (!ShaderPacks::ValidPassSources(passes)) {
        error = "Grafo de passes inválido.";
        return false;
    }
    if (passes.size() > LINKSPAN_OOT_GRAPH_MAX_PASSES) {
        error = "Quantidade de passes excede o limite do contrato.";
        return false;
    }

    const uint32_t shader_model = passes.front().shaderModel;
    if (shader_model == 5u && !(host_features & LINKSPAN_OOT_GRAPH_FEATURE_SHADER_MODEL_5)) {
        error = "O host não suporta Shader Model 5.";
        return false;
    }

    output.name.assign(name);

    std::map<std::string, std::string> unique_sources;
    size_t total_source_bytes = 0;
    for (const auto& pass : passes) {
        if (!AddSource(unique_sources, pass.file, pass.source, total_source_bytes, error))
            return false;
        if (!pass.vertexFile.empty()) {
            if (!AddSource(unique_sources, pass.vertexFile, pass.vertexSource, total_source_bytes, error))
                return false;
        }
        if (pass.includes) {
            for (const auto& [inc_path, inc_text] : *pass.includes) {
                if (!AddSource(unique_sources, inc_path, inc_text, total_source_bytes, error))
                    return false;
            }
        }
    }

    output.source_paths.reserve(unique_sources.size());
    output.source_texts.reserve(unique_sources.size());
    output.sources.reserve(unique_sources.size());
    for (const auto& [path, text] : unique_sources) {
        output.source_paths.push_back(path);
        output.source_texts.push_back(text);
    }
    for (size_t i = 0; i < output.source_paths.size(); ++i) {
        ShipOotGraphSourceV1 src{};
        src.size = sizeof(ShipOotGraphSourceV1);
        src.path = output.source_paths[i].c_str();
        src.text = output.source_texts[i].c_str();
        src.text_bytes = static_cast<uint32_t>(output.source_texts[i].size());
        output.sources.push_back(src);
    }

    if (const auto& pack_textures = passes.front().textures; pack_textures && !pack_textures->empty()) {
        if (!(host_features & LINKSPAN_OOT_GRAPH_FEATURE_PACK_TEXTURES)) {
            error = "O host não suporta texturas próprias do pack.";
            return false;
        }
        if (pack_textures->size() > LINKSPAN_OOT_GRAPH_MAX_TEXTURES) {
            error = "Quantidade de texturas excede o limite do contrato.";
            return false;
        }
        output.texture_names.reserve(pack_textures->size());
        output.texture_bytes.reserve(pack_textures->size());
        output.textures.reserve(pack_textures->size());
        for (const auto& tex : *pack_textures) {
            if (tex.name.empty() || tex.name.size() >= LINKSPAN_OOT_GRAPHICS_MAX_NAME || tex.bytes.empty()) {
                error = "Textura do pack inválida.";
                return false;
            }
            if (std::find(output.texture_names.begin(), output.texture_names.end(), tex.name) !=
                output.texture_names.end()) {
                error = "Textura duplicada no grafo: " + tex.name;
                return false;
            }
            output.texture_names.push_back(tex.name);
            output.texture_bytes.push_back(tex.bytes);
        }
        for (size_t i = 0; i < output.texture_names.size(); ++i) {
            ShipOotGraphTextureV1 desc{};
            desc.size = sizeof(ShipOotGraphTextureV1);
            desc.name = output.texture_names[i].c_str();
            desc.encoded_bytes = output.texture_bytes[i].data();
            desc.byte_count = static_cast<uint32_t>(output.texture_bytes[i].size());
            desc.flip_y = (*pack_textures)[i].flip ? 1u : 0u;
            output.textures.push_back(desc);
        }
    }

    if (const auto& rules = passes.front().transmissionMaterials; rules && !rules->empty()) {
        output.transmissions.reserve(rules->size());
        for (const auto& rule : *rules) {
            OwnedTransmissionMaterial item{};
            item.scene_id = static_cast<int32_t>(rule.scene);
            item.texture = rule.texture;
            std::copy_n(rule.tint.begin(), 4, item.tint);
            std::copy_n(rule.light.begin(), 4, item.light);
            output.transmissions.push_back(std::move(item));
        }
    }

    output.pass_names.reserve(passes.size());
    output.pass_fragments.reserve(passes.size());
    output.pass_vertices.reserve(passes.size());
    output.pass_snapshots.resize(passes.size());
    output.pass_inputs.resize(passes.size());
    output.pass_bindings.resize(passes.size());
    output.passes.reserve(passes.size());

    for (size_t i = 0; i < passes.size(); ++i) {
        const auto& src = passes[i];
        output.pass_names.push_back(src.file);
        output.pass_fragments.push_back(src.file);
        output.pass_vertices.push_back(src.vertexFile);

        output.pass_snapshots[i] = src.snapshots;
        const auto& snapshots = output.pass_snapshots[i];
        if (std::any_of(snapshots.begin(), snapshots.end(), [](const std::string& key) {
                return key.size() >= LINKSPAN_OOT_GRAPHICS_MAX_NAME;
            })) {
            error = "Nome de snapshot excede o limite do contrato.";
            return false;
        }
        constexpr size_t ripple_slot = LINKSPAN_OOT_GRAPH_T_WATER_RIPPLE_FIELD;
        const auto& ripple_field = snapshots.back();
        if (!ripple_field.empty() && src.inputs[ripple_slot] != ShaderPacks::UnboundInput) {
            error = "O snapshot t4 conflita com uma entrada já declarada.";
            return false;
        }

        size_t input_count = src.inputs.size();
        while (input_count > 0 && src.inputs[input_count - 1] == ShaderPacks::UnboundInput)
            --input_count;
        if (!ripple_field.empty())
            input_count = std::max(input_count, ripple_slot + 1);
        if (input_count > LINKSPAN_OOT_GRAPH_MAX_INPUTS) {
            error = "Quantidade de entradas excede o limite do contrato.";
            return false;
        }
        output.pass_inputs[i].reserve(input_count);
        for (size_t k = 0; k < input_count; ++k) {
            ShipOotGraphInputV1 mapped{};
            if (!MapInput(src.inputs[k], output.texture_names, mapped, error))
                return false;
            if (k == ripple_slot && !ripple_field.empty()) {
                mapped.kind = LINKSPAN_OOT_GRAPH_INPUT_SNAPSHOT;
                mapped.name = ripple_field.c_str();
            }
            output.pass_inputs[i].push_back(mapped);
        }

        constexpr uint32_t slots[] = { LINKSPAN_OOT_GRAPH_CB_WATER_RIPPLE, LINKSPAN_OOT_GRAPH_CB_WEATHER,
                                       LINKSPAN_OOT_GRAPH_CB_DECALS };
        constexpr uint32_t vectors[] = { LINKSPAN_OOT_GRAPH_CB_WATER_RIPPLE_VECTORS, LINKSPAN_OOT_GRAPH_CB_WEATHER_VECTORS,
                                         LINKSPAN_OOT_GRAPH_CB_DECALS_VECTORS };
        for (size_t k = 0; k < std::size(slots); ++k) {
            if (!snapshots[k].empty())
                output.pass_bindings[i].push_back({ sizeof(ShipOotGraphBindingV1), snapshots[k].c_str(),
                                                   1u, slots[k], vectors[k] * 16u });
        }
    }

    for (size_t i = 0; i < passes.size(); ++i) {
        const auto& src = passes[i];
        const bool is_final = (i + 1 == passes.size());
        ShipOotGraphPassV1 desc{};
        desc.size = sizeof(ShipOotGraphPassV1);
        desc.name = output.pass_names[i].c_str();
        desc.fragment_source = output.pass_fragments[i].c_str();
        desc.vertex_source = output.pass_vertices[i].empty() ? nullptr : output.pass_vertices[i].c_str();
        desc.entry_point = "main";
        desc.language = LINKSPAN_OOT_GRAPH_SHADER_HLSL;
        desc.shader_model = src.shaderModel;
        desc.divisor = src.divisor;
        desc.width = src.width;
        desc.height = src.height;
        desc.output_count = src.outputs;
        desc.output_format = is_final ? LINKSPAN_OOT_GRAPH_FORMAT_RGBA8 : LINKSPAN_OOT_GRAPH_FORMAT_RGBA16F;
        desc.persistent = src.persistent ? 1u : 0u;
        desc.fog_after = src.fogOver ? 1u : 0u;
        desc.inputs = output.pass_inputs[i].empty() ? nullptr : output.pass_inputs[i].data();
        desc.input_count = static_cast<uint32_t>(output.pass_inputs[i].size());
        desc.bindings = output.pass_bindings[i].empty() ? nullptr : output.pass_bindings[i].data();
        desc.binding_count = static_cast<uint32_t>(output.pass_bindings[i].size());
        output.passes.push_back(desc);
    }

    return true;
}

} // namespace PolicromaMigration
