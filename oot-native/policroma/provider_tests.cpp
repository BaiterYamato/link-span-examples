#include "policroma_core.h"

#include <filesystem>
#include <fstream>
#include <zip.h>
#ifdef _WIN32
#include <d3dcompiler.h>
#include <d3d11shader.h>
#endif

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <vector>
#include <utility>

#define CHECK(expr)                                                                                  \
    do {                                                                                             \
        if (!(expr)) {                                                                               \
            std::fprintf(stderr, "FALHOU: %s (linha %d)\n", #expr, __LINE__);                        \
            std::exit(1);                                                                            \
        }                                                                                            \
    } while (0)

extern "C" const ShipNativeDescriptor* SHIP_NATIVE_CALL ShipNative_Query();

namespace {

struct FakeHost {
    bool provide_graphs = true;
    bool provide_materials = true;
    uint32_t graphs_size_override = 0;
    bool acquire_window_open = true;
    uint32_t features = LINKSPAN_OOT_GRAPH_FEATURE_SHADER_MODEL_5 | LINKSPAN_OOT_GRAPH_FEATURE_IRIS_CONSTANTS |
                        LINKSPAN_OOT_GRAPH_FEATURE_PACK_TEXTURES | LINKSPAN_OOT_GRAPH_FEATURE_PROVIDER_PARAMETERS |
                        LINKSPAN_OOT_GRAPH_FEATURE_FOG_RAMP | LINKSPAN_OOT_GRAPH_FEATURE_SKY_EXPOSURE |
                        LINKSPAN_OOT_GRAPH_FEATURE_TRANSMISSION;

    uint64_t next_handle = 100;
    std::set<uint64_t> graph_owners;
    std::set<uint64_t> material_owners;

    uint64_t active_graph_owner = 0;
    std::string active_graph_name;
    uint32_t active_pass_count = 0;
    uint32_t active_source_count = 0;
    uint32_t active_texture_count = 0;
    std::vector<uint32_t> active_divisors;
    std::string active_bloom_source;
    std::string active_unbound_source;
    std::map<std::string, std::string> active_sources;
    struct ActivePass {
        std::string pixel;
        std::string vertex;
        uint32_t shader_model;
    };
    std::vector<ActivePass> active_passes;
    std::vector<uint32_t> last_input_kinds;
    std::vector<uint32_t> last_sampler_flags;
    struct SnapshotBinding {
        std::string name;
        uint32_t schema, bytes;
        bool operator==(const SnapshotBinding&) const = default;
    };
    std::map<uint32_t, SnapshotBinding> active_bindings;
    std::string active_ripple_field;

    float params[4]{};
    uint32_t param_count = 0;
    uint32_t set_param_calls = 0;
    uint32_t deactivate_calls = 0;
    uint32_t release_calls = 0;
    uint32_t activate_calls = 0;
    bool reject_next_graph = false;

    struct TransmissionEntry {
        uint64_t owner = 0;
        int32_t scene = -1;
        std::string texture;
        float strength = 0.0f;
    };
    std::map<uint64_t, TransmissionEntry> transmissions;

    struct RegFn {
        ShipNativeFunction fn = nullptr;
        void* user = nullptr;
    };
    std::map<std::string, RegFn> functions;

    bool provide_resources = false;
    std::map<std::string, std::string> vfs_files;

    ShipOotWorldGraphsV1 graphs_table{};
    ShipOotMaterialsV1 materials_table{};
    ShipOotResourcesV1 resources_table{};
    ShipNativeRuntime runtime{};

    static FakeHost* active_host;

    void Setup() {
        active_host = this;

        graphs_table = {};
        graphs_table.size = graphs_size_override ? graphs_size_override : sizeof(ShipOotWorldGraphsV1);
        graphs_table.acquire = &GraphAcquire;
        graphs_table.release = &GraphRelease;
        graphs_table.activate = &GraphActivate;
        graphs_table.deactivate = &GraphDeactivate;
        graphs_table.set_parameters = &GraphSetParameters;
        graphs_table.max_passes = LINKSPAN_OOT_GRAPH_MAX_PASSES;
        graphs_table.max_inputs = LINKSPAN_OOT_GRAPH_MAX_INPUTS;
        graphs_table.max_outputs = LINKSPAN_OOT_GRAPH_MAX_OUTPUTS;
        graphs_table.max_textures = LINKSPAN_OOT_GRAPH_MAX_TEXTURES;
        graphs_table.max_bindings = LINKSPAN_OOT_GRAPH_MAX_BINDINGS;
        graphs_table.features = features;

        materials_table = {};
        materials_table.size = sizeof(ShipOotMaterialsV1);
        materials_table.acquire = &MatAcquire;
        materials_table.release = &MatRelease;
        materials_table.register_transmission = &MatRegisterTransmission;
        materials_table.unregister_transmission = &MatUnregisterTransmission;

        resources_table = {};
        resources_table.size = sizeof(ShipOotResourcesV1);
        resources_table.has_file = &ResHasFile;
        resources_table.read_file = &ResReadFile;
        resources_table.list_files = &ResListFiles;

        runtime = {};
        runtime.size = sizeof(ShipNativeRuntime);
        runtime.abi_major = SHIP_NATIVE_ABI_MAJOR;
        runtime.abi_minor = 4u;
        runtime.context = this;
        runtime.register_function = &RegisterFunction;
        runtime.get_service = &GetService;
    }

    void SimulateHostUnload(uint64_t graph_owner, uint64_t mat_owner) {
        if (active_graph_owner == graph_owner) {
            active_graph_owner = 0;
            active_graph_name.clear();
            active_pass_count = 0;
        }
        graph_owners.erase(graph_owner);
        material_owners.erase(mat_owner);
        for (auto it = transmissions.begin(); it != transmissions.end();) {
            if (it->second.owner == mat_owner)
                it = transmissions.erase(it);
            else
                ++it;
        }
    }

    static ShipNativeStatus SHIP_NATIVE_CALL WriteString(void* w, const char* bytes, uint32_t len) {
        static_cast<std::string*>(w)->assign(bytes, len);
        return SHIP_NATIVE_OK;
    }

    std::string Call(const std::string& fn_name, const std::string& arg) {
        auto it = functions.find(fn_name);
        CHECK(it != functions.end());
        std::string out;
        const ShipNativeStatus st = it->second.fn(it->second.user, arg.data(), static_cast<uint32_t>(arg.size()),
                                                  &WriteString, &out);
        CHECK(st == SHIP_NATIVE_OK);
        return out;
    }

    static ShipNativeStatus SHIP_NATIVE_CALL RegisterFunction(void* ctx, const char* name, ShipNativeFunction fn,
                                                              void* user) {
        auto* h = static_cast<FakeHost*>(ctx);
        h->functions[name] = { fn, user };
        return SHIP_NATIVE_OK;
    }

    static const void* SHIP_NATIVE_CALL GetService(void* ctx, const char* name, uint32_t version, uint32_t min_size) {
        auto* h = static_cast<FakeHost*>(ctx);
        if (version != LINKSPAN_OOT_GRAPHICS_SERVICE_VERSION)
            return nullptr;
        if (std::strcmp(name, LINKSPAN_OOT_WORLD_GRAPH_SERVICE) == 0 && h->provide_graphs) {
            h->graphs_table.features = h->features;
            if (h->graphs_table.size < min_size)
                return &h->graphs_table; // Permite testar rejeição por size pequeno.
            return &h->graphs_table;
        }
        if (std::strcmp(name, LINKSPAN_OOT_MATERIALS_SERVICE) == 0 && h->provide_materials) {
            return &h->materials_table;
        }
        if (std::strcmp(name, LINKSPAN_OOT_RESOURCES_SERVICE) == 0 && version == LINKSPAN_OOT_RESOURCES_VERSION &&
            min_size <= sizeof(ShipOotResourcesV1) && h->provide_resources) {
            return &h->resources_table;
        }
        return nullptr;
    }

    static ShipNativeStatus SHIP_NATIVE_CALL GraphAcquire(const ShipNativeRuntime* rt, uint64_t* owner) {
        auto* h = active_host;
        if (!rt || !owner || rt->context != h)
            return SHIP_NATIVE_INVALID_ARGUMENT;
        if (!h->acquire_window_open)
            return SHIP_NATIVE_UNSUPPORTED;
        const uint64_t id = h->next_handle++;
        h->graph_owners.insert(id);
        *owner = id;
        return SHIP_NATIVE_OK;
    }

    static ShipNativeStatus SHIP_NATIVE_CALL GraphRelease(uint64_t owner) {
        auto* h = active_host;
        ++h->release_calls;
        if (!h->graph_owners.count(owner))
            return SHIP_NATIVE_INVALID_ARGUMENT;
        if (h->active_graph_owner == owner) {
            h->active_graph_owner = 0;
            h->active_graph_name.clear();
            h->active_pass_count = 0;
        }
        h->graph_owners.erase(owner);
        return SHIP_NATIVE_OK;
    }

    static ShipNativeStatus SHIP_NATIVE_CALL GraphActivate(uint64_t owner, const ShipOotWorldGraphV1* graph,
                                                           char* error, uint32_t capacity) {
        auto* h = active_host;
        auto write_err = [&](std::string_view msg) {
            if (!error || !capacity)
                return;
            const size_t n = std::min<size_t>(msg.size(), capacity - 1);
            std::memcpy(error, msg.data(), n);
            error[n] = '\0';
        };
        write_err("");
        ++h->activate_calls;
        if (std::exchange(h->reject_next_graph, false)) {
            write_err("rejeicao de compilacao simulada");
            return SHIP_NATIVE_FAILURE;
        }
        if (!h->graph_owners.count(owner) || !graph || graph->size < sizeof(ShipOotWorldGraphV1))
            return SHIP_NATIVE_INVALID_ARGUMENT;
        if (h->active_graph_owner && h->active_graph_owner != owner) {
            write_err("outro mod já tem o grafo ativo");
            return SHIP_NATIVE_LIMIT;
        }
        if (!graph->passes || !graph->pass_count || graph->pass_count > h->graphs_table.max_passes) {
            write_err("passes inválidos");
            return SHIP_NATIVE_INVALID_ARGUMENT;
        }
        h->active_divisors.clear();
        h->last_input_kinds.clear();
        h->last_sampler_flags.clear();
        h->active_bindings.clear();
        h->active_ripple_field.clear();
        for (uint32_t i = 0; i < graph->pass_count; ++i) {
            const auto& p = graph->passes[i];
            h->active_divisors.push_back(p.divisor);
            if (p.size < sizeof(ShipOotGraphPassV1) || !p.fragment_source)
                return SHIP_NATIVE_INVALID_ARGUMENT;
            for (uint32_t k = 0; k < p.input_count; ++k) {
                if (p.inputs[k].sampler_flags != 0) {
                    write_err("sampler_flags precisa ser 0");
                    return SHIP_NATIVE_INVALID_ARGUMENT;
                }
                h->last_input_kinds.push_back(p.inputs[k].kind);
                h->last_sampler_flags.push_back(p.inputs[k].sampler_flags);
                if (p.inputs[k].kind == LINKSPAN_OOT_GRAPH_INPUT_SNAPSHOT) {
                    CHECK(k == LINKSPAN_OOT_GRAPH_T_WATER_RIPPLE_FIELD && p.inputs[k].name);
                    h->active_ripple_field = p.inputs[k].name;
                }
            }
            for (uint32_t k = 0; k < p.binding_count; ++k) {
                const auto& binding = p.bindings[k];
                CHECK(binding.size == sizeof(binding) && binding.snapshot_name);
                h->active_bindings[binding.slot] = { binding.snapshot_name, binding.schema_version,
                                                     binding.byte_count };
            }
        }
        h->active_bloom_source.clear();
        h->active_unbound_source.clear();
        h->active_sources.clear();
        h->active_passes.clear();
        for (uint32_t i = 0; i < graph->source_count; ++i) {
            const auto& source = graph->sources[i];
            const std::string spath(source.path);
            const std::string stext(source.text, source.text_bytes);
            if (spath == "shaders/bright.hlsl")
                h->active_bloom_source = stext;
            if (spath == "shaders/unbound.hlsl")
                h->active_unbound_source = stext;
            h->active_sources[spath] = stext;
        }
        for (uint32_t i = 0; i < graph->pass_count; ++i) {
            const auto& pass = graph->passes[i];
            h->active_passes.push_back({ pass.fragment_source ? pass.fragment_source : "",
                                         pass.vertex_source ? pass.vertex_source : "", pass.shader_model });
        }
        h->active_graph_owner = owner;
        h->active_graph_name = graph->name ? graph->name : "";
        h->active_pass_count = graph->pass_count;
        h->active_source_count = graph->source_count;
        h->active_texture_count = graph->texture_count;
        return SHIP_NATIVE_OK;
    }

    static ShipNativeStatus SHIP_NATIVE_CALL GraphDeactivate(uint64_t owner) {
        auto* h = active_host;
        ++h->deactivate_calls;
        if (h->active_graph_owner == owner) {
            h->active_bindings.clear();
            h->active_ripple_field.clear();
        }
        if (!h->graph_owners.count(owner))
            return SHIP_NATIVE_INVALID_ARGUMENT;
        if (h->active_graph_owner == owner) {
            h->active_graph_owner = 0;
            h->active_graph_name.clear();
            h->active_pass_count = 0;
        }
        return SHIP_NATIVE_OK;
    }

    static ShipNativeStatus SHIP_NATIVE_CALL GraphSetParameters(uint64_t owner, const float* values, uint32_t count) {
        auto* h = active_host;
        if (!h->graph_owners.count(owner) || count > 4 || (count && !values))
            return SHIP_NATIVE_INVALID_ARGUMENT;
        for (uint32_t i = 0; i < count; ++i) {
            if (!std::isfinite(values[i]))
                return SHIP_NATIVE_INVALID_ARGUMENT;
            h->params[i] = values[i];
        }
        h->param_count = count;
        ++h->set_param_calls;
        return SHIP_NATIVE_OK;
    }

    static ShipNativeStatus SHIP_NATIVE_CALL MatAcquire(const ShipNativeRuntime* rt, uint64_t* owner) {
        auto* h = active_host;
        if (!rt || !owner || rt->context != h)
            return SHIP_NATIVE_INVALID_ARGUMENT;
        if (!h->acquire_window_open)
            return SHIP_NATIVE_UNSUPPORTED;
        const uint64_t id = h->next_handle++;
        h->material_owners.insert(id);
        *owner = id;
        return SHIP_NATIVE_OK;
    }

    static ShipNativeStatus SHIP_NATIVE_CALL MatRelease(uint64_t owner) {
        auto* h = active_host;
        if (!h->material_owners.count(owner))
            return SHIP_NATIVE_INVALID_ARGUMENT;
        for (auto it = h->transmissions.begin(); it != h->transmissions.end();) {
            if (it->second.owner == owner)
                it = h->transmissions.erase(it);
            else
                ++it;
        }
        h->material_owners.erase(owner);
        return SHIP_NATIVE_OK;
    }

    static ShipNativeStatus SHIP_NATIVE_CALL MatRegisterTransmission(uint64_t owner,
                                                                     const ShipOotTransmissionMaterialV1* mat,
                                                                     uint64_t* handle) {
        auto* h = active_host;
        if (!h->material_owners.count(owner) || !mat || !handle || mat->size < sizeof(ShipOotTransmissionMaterialV1) ||
            mat->scene_id < 0 || !mat->texture_path || !mat->texture_path[0])
            return SHIP_NATIVE_INVALID_ARGUMENT;
        uint32_t in_scene = 0;
        for (const auto& [id, entry] : h->transmissions) {
            (void)id;
            if (entry.scene != mat->scene_id)
                continue;
            if (entry.texture == mat->texture_path)
                return SHIP_NATIVE_INVALID_ARGUMENT;
            ++in_scene;
        }
        if (in_scene >= LINKSPAN_OOT_MAX_TRANSMISSION_MATERIALS)
            return SHIP_NATIVE_LIMIT;
        const uint64_t id = h->next_handle++;
        h->transmissions.emplace(id, TransmissionEntry{ owner, mat->scene_id, mat->texture_path, mat->tint[3] });
        *handle = id;
        return SHIP_NATIVE_OK;
    }

    static ShipNativeStatus SHIP_NATIVE_CALL MatUnregisterTransmission(uint64_t owner, uint64_t handle) {
        auto* h = active_host;
        if (!h->material_owners.count(owner))
            return SHIP_NATIVE_INVALID_ARGUMENT;
        auto it = h->transmissions.find(handle);
        if (it == h->transmissions.end() || it->second.owner != owner)
            return SHIP_NATIVE_INVALID_ARGUMENT;
        h->transmissions.erase(it);
        return SHIP_NATIVE_OK;
    }

    static uint8_t SHIP_NATIVE_CALL ResHasFile(const char* path) {
        return (active_host && path && active_host->vfs_files.contains(path)) ? 1u : 0u;
    }

    static ShipNativeStatus SHIP_NATIVE_CALL ResReadFile(const char* path, uint8_t* output, uint32_t capacity,
                                                         uint32_t* output_size) {
        auto* h = active_host;
        if (!h || !path || !output_size)
            return SHIP_NATIVE_INVALID_ARGUMENT;
        auto it = h->vfs_files.find(path);
        if (it == h->vfs_files.end()) {
            *output_size = 0;
            return SHIP_NATIVE_UNSUPPORTED;
        }
        const auto& data = it->second;
        *output_size = static_cast<uint32_t>(data.size());
        if (!output && capacity == 0)
            return SHIP_NATIVE_OK;
        if (capacity < *output_size)
            return SHIP_NATIVE_LIMIT;
        if (*output_size)
            std::memcpy(output, data.data(), *output_size);
        return SHIP_NATIVE_OK;
    }

    static ShipNativeStatus SHIP_NATIVE_CALL ResListFiles(const char* mask, ShipOotResourcePathFn cb, void* user) {
        auto* h = active_host;
        if (!h || !cb)
            return SHIP_NATIVE_INVALID_ARGUMENT;
        const std::string_view filter = mask ? mask : "";
        for (const auto& [path, _] : h->vfs_files) {
            if (filter == "mod/*/shaderpacks/*" &&
                !(path.starts_with("mod/") && path.find("/shaderpacks/") != path.npos))
                continue;
            const ShipNativeStatus st = cb(user, path.c_str(), static_cast<uint32_t>(path.size()));
            if (st != SHIP_NATIVE_OK)
                return st;
        }
        return SHIP_NATIVE_OK;
    }
};

FakeHost* FakeHost::active_host = nullptr;

void TestMissingAndAcquireWindow() {
    const ShipNativeDescriptor* desc = ShipNative_Query();
    CHECK(desc && desc->abi_major == SHIP_NATIVE_ABI_MAJOR && desc->abi_minor == 4u && desc->init && desc->shutdown);

    // 1. Serviço world_graph ausente -> fallback limpo UNSUPPORTED.
    {
        FakeHost host;
        host.provide_graphs = false;
        host.Setup();
        void* instance = nullptr;
        CHECK(desc->init(&host.runtime, &instance) == SHIP_NATIVE_UNSUPPORTED);
        CHECK(instance == nullptr);
    }

    // 2. Tabela world_graph menor que o contrato -> UNSUPPORTED.
    {
        FakeHost host;
        host.graphs_size_override = 16u;
        host.Setup();
        void* instance = nullptr;
        CHECK(desc->init(&host.runtime, &instance) == SHIP_NATIVE_UNSUPPORTED);
        CHECK(instance == nullptr);
    }

    // 3. acquire fora da janela de init -> UNSUPPORTED.
    {
        FakeHost host;
        host.acquire_window_open = false;
        host.Setup();
        void* instance = nullptr;
        CHECK(desc->init(&host.runtime, &instance) == SHIP_NATIVE_UNSUPPORTED);
        CHECK(instance == nullptr);
    }
}

void TestGraphPreparationActivationAndParameters() {
    FakeHost host;
    host.Setup();

    PolicromaMigration::PolicromaSession session;
    CHECK(session.Init(&host.runtime) == SHIP_NATIVE_OK);
    CHECK(session.GraphOwner() != 0 && session.MaterialsOwner() != 0);

    // Programa com 2 passes: passe 0 persistente (scene color + sun shadow + pack texture),
    // passe 1 final (previous pass + history + scene depth), mais material de transmissão.
    PolicromaText name{ "KokiriTest", 10 };
    PolicromaText f0{ "shaders/bright.hlsl", 19 }, t0{ "float4 main() : SV_Target { return 1; }", 39 };
    PolicromaText f1{ "shaders/final.hlsl", 18 }, t1{ "float4 main() : SV_Target { return 0; }", 39 };
    PolicromaPass passes[2]{
        { { f0, t0 }, 2, { PolicromaSceneColorInput, PolicromaSceneSunShadowInput, PolicromaUnboundInput, PolicromaUnboundInput } },
        { { f1, t1 }, 1, { 1, PolicromaSceneDepthInput, PolicromaUnboundInput, PolicromaUnboundInput } },
    };
    PolicromaSource inc{ { "shaders/lib/common.hlsli", 24 }, { "// common", 9 } };
    PolicromaMaterial mat{};
    mat.scene = 85;
    mat.texture = { "scenes/shared/spot04_scene/glass", 32 };
    mat.tint[0] = 0.2f; mat.tint[1] = 0.8f; mat.tint[2] = 0.3f; mat.tint[3] = 0.5f;
    mat.light[0] = 0.0f; mat.light[1] = 100.0f; mat.light[2] = 0.0f; mat.light[3] = 250.0f;

    PolicromaProgram program{ name, passes, &inc, &mat, 2, 1, 1 };
    PolicromaText manifest{ "{\"version\":3}", 13 };
    auto apply = [](std::string_view, std::vector<ShaderPacks::PassSource>& v, unsigned) {
        v[0].persistent = true;
        v[0].shaderModel = 5;
        v[1].shaderModel = 5;
        auto textures = std::make_shared<ShaderPacks::PackTextures>();
        textures->push_back({ "lut", "shaders/lut.png", "PNGDATA", true });
        v[0].textures = textures;
        v[1].textures = textures;
        v[0].inputs[2] = ShaderPacks::PackTextureInputBase;
        v[1].inputs[2] = ShaderPacks::HistoryInput(0);
    };

    std::string error;
    CHECK(session.ActivateProgram(&program, manifest, 3u, apply, error));
    CHECK(error.empty());
    CHECK(session.Active());
    CHECK(host.active_graph_owner == session.GraphOwner());
    CHECK(host.active_graph_name == "KokiriTest");
    CHECK(host.active_pass_count == 2u);
    CHECK(host.active_source_count == 3u); // bright.hlsl + final.hlsl + common.hlsli
    CHECK(host.active_texture_count == 1u);
    CHECK(session.RegisteredTransmissions() == 1u);
    CHECK(host.transmissions.size() == 1u);
    CHECK(std::all_of(host.last_sampler_flags.begin(), host.last_sampler_flags.end(), [](uint32_t f) { return f == 0; }));
    CHECK(std::find(host.last_input_kinds.begin(), host.last_input_kinds.end(), LINKSPAN_OOT_GRAPH_INPUT_HISTORY) !=
          host.last_input_kinds.end());
    CHECK(std::find(host.last_input_kinds.begin(), host.last_input_kinds.end(), LINKSPAN_OOT_GRAPH_INPUT_TEXTURE) !=
          host.last_input_kinds.end());

    // Parâmetros ao vivo e rejeição de entradas inválidas.
    CHECK(session.SetParameter("cloud_height=4200") == "ok\nlive");
    CHECK(std::fabs(host.params[0] - 4200.0f) < 1e-3f);
    CHECK(session.SetParameter("fog_scale=0.125") == "ok\nlive");
    CHECK(std::fabs(host.params[1] - 0.125f) < 1e-4f);
    CHECK(session.SetParameter("ground_y=-120") == "ok\nlive");
    CHECK(std::fabs(host.params[2] + 120.0f) < 1e-3f);
    CHECK(session.SetParameter("sky_light=-1") == "ok\nlive");
    CHECK(std::fabs(host.params[3] + 1.0f) < 1e-3f);
    CHECK(session.SetParameter("gbuffer_f0=1") == "ok\nreload");

    // Rejeições sem mutar os parâmetros anteriores.
    const uint32_t calls_before = host.set_param_calls;
    CHECK(session.SetParameter("desconhecido=1").starts_with("erro\n"));
    CHECK(session.SetParameter("cloud_height=nan").starts_with("erro\n"));
    CHECK(session.SetParameter("fog_scale=0.0001").starts_with("erro\n"));
    CHECK(session.SetParameter("sky_light=999").starts_with("erro\n"));
    CHECK(host.set_param_calls == calls_before);
    CHECK(std::fabs(host.params[0] - 4200.0f) < 1e-3f);

    // Sem SKY_EXPOSURE, sky_light=-1 cai no fallback 240.
    host.features &= ~LINKSPAN_OOT_GRAPH_FEATURE_SKY_EXPOSURE;
    host.graphs_table.features = host.features;
    CHECK(session.SetParameter("sky_light=-1") == "ok\nlive");
    CHECK(std::fabs(host.params[3] - 240.0f) < 1e-3f);

    // Desativação limpa grafo e transmissões.
    session.Deactivate();
    CHECK(!session.Active());
    CHECK(host.active_graph_owner == 0);
    CHECK(host.transmissions.empty());

    session.Shutdown();
    CHECK(host.graph_owners.empty());
    CHECK(host.material_owners.empty());
}

void TestRejectionsConflictAndHostFirstUnload() {
    FakeHost host;
    host.features &= ~LINKSPAN_OOT_GRAPH_FEATURE_SHADER_MODEL_5;
    host.Setup();

    PolicromaMigration::PolicromaSession session;
    CHECK(session.Init(&host.runtime) == SHIP_NATIVE_OK);

    // SM5 rejeitado quando o host não anuncia FEATURE_SHADER_MODEL_5.
    PolicromaText name{ "Sm5Pack", 7 };
    PolicromaText f0{ "shaders/final.hlsl", 18 }, t0{ "float4 main() : SV_Target { return 1; }", 39 };
    PolicromaPass pass{ { f0, t0 }, 1, { PolicromaSceneColorInput, PolicromaUnboundInput, PolicromaUnboundInput, PolicromaUnboundInput } };
    PolicromaProgram prog{ name, &pass, nullptr, nullptr, 1, 0, 0 };
    PolicromaText manifest{ "{}", 2 };
    auto set_sm5 = [](std::string_view, std::vector<ShaderPacks::PassSource>& v, unsigned) { v[0].shaderModel = 5; };
    std::string err;
    CHECK(!session.ActivateProgram(&prog, manifest, 3u, set_sm5, err));
    CHECK(err.find("Shader Model 5") != std::string::npos);
    CHECK(!session.Active());

    // Conflito com outro dono ativo retorna LIMIT sem derrubar o outro dono.
    uint64_t other_owner = 0;
    CHECK(FakeHost::GraphAcquire(&host.runtime, &other_owner) == SHIP_NATIVE_OK);
    host.active_graph_owner = other_owner;
    host.active_graph_name = "OtherMod";
    CHECK(!session.ActivateProgram(&prog, {}, 2u, nullptr, err));
    CHECK(host.active_graph_owner == other_owner);
    CHECK(host.active_graph_name == "OtherMod");
    CHECK(FakeHost::GraphRelease(other_owner) == SHIP_NATIVE_OK);

    // Ativa com sucesso agora que o slot ficou livre.
    CHECK(session.ActivateProgram(&prog, {}, 2u, nullptr, err));
    CHECK(session.Active() && host.active_graph_owner == session.GraphOwner());

    // Unload iniciado pelo host (handles já invalidados antes de Shutdown).
    host.SimulateHostUnload(session.GraphOwner(), session.MaterialsOwner());
    CHECK(host.active_graph_owner == 0);
    session.Shutdown();
    CHECK(!session.Active() && session.GraphOwner() == 0 && session.MaterialsOwner() == 0);
}

void TestAbiFunctionsAndLifecycle() {
    FakeHost host;
    host.Setup();
    const ShipNativeDescriptor* desc = ShipNative_Query();
    void* instance = nullptr;
    CHECK(desc->init(&host.runtime, &instance) == SHIP_NATIVE_OK);
    CHECK(instance != nullptr);

    CHECK(host.Call("status", "").find("active=0") != std::string::npos);
    CHECK(host.Call("parameters", "cloud_height=3500") == "ok\nlive");
    CHECK(host.Call("parameters", "fog_scale=-1").starts_with("erro\n"));
    CHECK(host.Call("off", "") == "ok\nShaderpacks desligados.");

    desc->shutdown(instance);
    CHECK(host.graph_owners.empty());
    CHECK(host.material_owners.empty());
}

void TestPublicHlslLoad() {
    FakeHost host;
    host.Setup();
    const auto* descriptor = ShipNative_Query();
    void* instance = nullptr;
    CHECK(descriptor->init(&host.runtime, &instance) == SHIP_NATIVE_OK);
    host.acquire_window_open = false;

    const auto names = host.Call("list", "");
    CHECK(names.starts_with("ok\n"));
    CHECK(names.find("Link-Span\tKokiriBloom\n") != names.npos);
    CHECK(names.find("Link-Span\tKokiriBloom.zip\n") != names.npos);
    CHECK(host.Call("load", "KokiriBloom") == "ok\n\n");
    CHECK(host.active_graph_name == "KokiriBloom" && host.active_pass_count == 7u);
    CHECK(host.active_source_count == 5u);
    CHECK(host.active_bloom_source.find("main(") != std::string::npos);
    const auto directory_source = host.active_bloom_source;
    CHECK((host.active_divisors == std::vector<uint32_t>{2, 2, 2, 4, 4, 4, 1}));
    CHECK(host.last_input_kinds.back() == LINKSPAN_OOT_GRAPH_INPUT_PREVIOUS_PASS);
    const auto active_owner = host.active_graph_owner;
    CHECK(active_owner != 0 && host.activate_calls == 1u);
    CHECK(host.Call("load", "InvalidBloom").starts_with("erro\nDepend"));
    CHECK(host.Call("load", "../KokiriBloom").starts_with("erro\n"));
    CHECK(host.activate_calls == 1u);

    host.reject_next_graph = true;
    CHECK(host.Call("load", "KokiriBloom.zip") == "erro\nrejeicao de compilacao simulada");
    CHECK(host.active_graph_owner == active_owner && host.active_graph_name == "KokiriBloom");
    CHECK(host.Call("status", "").starts_with("active=1 pack=KokiriBloom "));

    CHECK(host.Call("load", "KokiriBloom.zip") == "ok\n\n");
    CHECK(host.active_graph_name == "KokiriBloom.zip" && host.active_pass_count == 7u);
    CHECK(host.active_bloom_source == directory_source);
    CHECK(host.Call("off", "").starts_with("ok\n"));
    CHECK(host.active_graph_owner == 0 && host.deactivate_calls == 1u);
    CHECK(host.Call("status", "").starts_with("active=0 pack=none"));
    CHECK(host.Call("load", "KokiriBloom") == "ok\n\n");
    descriptor->shutdown(instance);
    CHECK(host.active_graph_owner == 0 && host.deactivate_calls == 2u);
    CHECK(host.graph_owners.empty() && host.material_owners.empty() && host.transmissions.empty());
}

void TestPreparedKokiriUnbound() {
    FakeHost host;
    host.Setup();
    const auto* descriptor = ShipNative_Query();
    void* instance = nullptr;
    CHECK(descriptor->init(&host.runtime, &instance) == SHIP_NATIVE_OK);
    host.acquire_window_open = false;

    const auto names = host.Call("list", "");
    for (const std::string name : { "KokiriUnbound", "KokiriUnbound.zip" }) {
        CHECK(names.find("Link-Span\t" + name + "\n") != names.npos);
        CHECK(host.Call("load", name) == "ok\n\n");
        CHECK(host.active_graph_owner != 0 && host.active_graph_name == name && host.active_pass_count == 2u);
        CHECK((host.active_divisors == std::vector<uint32_t>{2, 1}));
        CHECK(std::count(host.last_input_kinds.begin(), host.last_input_kinds.end(),
                         LINKSPAN_OOT_GRAPH_INPUT_SCENE_SHADOW) == 2);
        CHECK(host.active_unbound_source.starts_with("#define KOKIRI_STATIC_SUN_SHADOW 1\n"));
        CHECK(host.active_unbound_source.find("#define KOKIRI_MATERIAL_TRANSMISSION 1\n") != std::string::npos);
        CHECK(host.transmissions.size() == 1u);
        const auto& material = host.transmissions.begin()->second;
        CHECK(material.scene == 73 && material.texture == "objects/object_fish/gFishingAquariumGlassTex");
        CHECK(std::abs(material.strength - 0.95f) < 0.0001f);
        CHECK(host.Call("status", "").find("transmissions=1") != std::string::npos);
    }

    CHECK(host.Call("off", "").starts_with("ok\n"));
    CHECK(host.active_graph_owner == 0 && host.transmissions.empty());
    CHECK(host.Call("load", "KokiriBloom.zip") == "ok\n\n");
    CHECK(host.active_graph_name == "KokiriBloom.zip" && host.active_pass_count == 7u);
    CHECK(host.transmissions.empty());
    CHECK(host.Call("load", "KokiriUnbound.zip") == "ok\n\n");
    CHECK(host.transmissions.size() == 1u);
    descriptor->shutdown(instance);
    CHECK(host.active_graph_owner == 0 && host.graph_owners.empty() && host.material_owners.empty());
    CHECK(host.transmissions.empty());
    std::puts("KokiriUnbound: pasta e ZIP, 2 passes e 1 material de transmissao por carga");
}

#ifdef _WIN32
void CompileHlslChecked(const std::string& path, const std::string& source, const char* target,
                        bool checkSnapshots = false);
#endif

void TestVfsExamplesWithoutExternalDir() {
    namespace fs = std::filesystem;
    const fs::path original_cwd = fs::current_path();
    const fs::path o2r_path = original_cwd / "linkspan.shaderpack_examples.o2r";
    CHECK(fs::is_regular_file(o2r_path));

    // Carrega o .o2r real gerado por build_examples_o2r.py para o VFS simulado sob mod/linkspan.shaderpack_examples/.
    FakeHost host;
    host.provide_resources = true;
    int zerr = 0;
    zip_t* z = zip_open(o2r_path.string().c_str(), ZIP_RDONLY, &zerr);
    CHECK(z != nullptr);
    const zip_int64_t count = zip_get_num_entries(z, 0);
    CHECK(count > 0);
    for (zip_int64_t i = 0; i < count; ++i) {
        zip_stat_t st{};
        CHECK(zip_stat_index(z, static_cast<zip_uint64_t>(i), 0, &st) == 0);
        zip_file_t* f = zip_fopen_index(z, static_cast<zip_uint64_t>(i), 0);
        CHECK(f != nullptr);
        std::string data(static_cast<size_t>(st.size), '\0');
        CHECK(zip_fread(f, data.data(), data.size()) == static_cast<zip_int64_t>(data.size()));
        zip_fclose(f);
        host.vfs_files["mod/linkspan.shaderpack_examples/" + std::string(st.name)] = std::move(data);
    }
    zip_close(z);

    // Muda para um diretorio vazio SEM pasta shaderpacks/ externa.
    const fs::path empty_cwd = original_cwd / "no-external-shaderpacks";
    fs::remove_all(empty_cwd);
    fs::create_directories(empty_cwd);
    fs::current_path(empty_cwd);

    host.Setup();
    const auto* descriptor = ShipNative_Query();
    void* instance = nullptr;
    CHECK(descriptor->init(&host.runtime, &instance) == SHIP_NATIVE_OK);
    host.acquire_window_open = false;

    const auto names = host.Call("list", "");
    for (const std::string expected : { "KokiriBloom", "KokiriHaze", "KokiriHazeWorld", "KokiriLight.hlsl", "KokiriUnbound", "KokiriSnapshots" }) {
        CHECK(names.find("Link-Span\t" + expected + "\n") != names.npos);
    }

    // Carrega KokiriBloom via VFS (7 passes, 0 transmissoes).
    CHECK(host.Call("load", "KokiriBloom") == "ok\n\n");
    CHECK(host.active_graph_owner != 0 && host.active_graph_name == "KokiriBloom" && host.active_pass_count == 7u);
    CHECK(host.transmissions.empty());

    // Carrega KokiriUnbound via VFS (2 passes, SCENE_SHADOW, defines HLSL e 1 transmissao do vidro).
    CHECK(host.Call("load", "KokiriUnbound") == "ok\n\n");
    CHECK(host.active_graph_name == "KokiriUnbound" && host.active_pass_count == 2u);
    CHECK((host.active_divisors == std::vector<uint32_t>{2, 1}));
    CHECK(std::count(host.last_input_kinds.begin(), host.last_input_kinds.end(),
                     LINKSPAN_OOT_GRAPH_INPUT_SCENE_SHADOW) == 2);
    CHECK(host.active_unbound_source.starts_with("#define KOKIRI_STATIC_SUN_SHADOW 1\n"));
    CHECK(host.active_unbound_source.find("#define KOKIRI_MATERIAL_TRANSMISSION 1\n") != std::string::npos);
    CHECK(host.transmissions.size() == 1u);
    const auto& material = host.transmissions.begin()->second;
    CHECK(material.scene == 73 && material.texture == "objects/object_fish/gFishingAquariumGlassTex");
    CHECK(std::abs(material.strength - 0.95f) < 0.0001f);

    // Carrega shader unico KokiriLight.hlsl via VFS.
    CHECK(host.Call("load", "KokiriLight.hlsl") == "ok\n\n");
    CHECK(host.active_graph_name == "KokiriLight.hlsl" && host.active_pass_count == 1u);
    CHECK(host.transmissions.empty());

    // No producer or snapshots service in FakeHost. Binding submission must still succeed.
    CHECK(host.Call("load", "KokiriSnapshots") == "ok\n\n");
    CHECK(host.active_graph_name == "KokiriSnapshots" && host.active_pass_count == 1u);
    const std::map<uint32_t, FakeHost::SnapshotBinding> expected{
        { 5, { "linkspan.water_ripple/ripple", 1, 32 } },
        { 6, { "linkspan.world_weather/weather", 1, 64 } },
        { 7, { "linkspan.impact_decals/decals", 1, 1552 } },
    };
    CHECK(host.active_bindings == expected && host.active_ripple_field == "linkspan.water_ripple/field");
    CHECK(host.last_input_kinds.size() == 5u &&
          host.last_input_kinds[0] == LINKSPAN_OOT_GRAPH_INPUT_SCENE_COLOR &&
          host.last_input_kinds[1] == LINKSPAN_OOT_GRAPH_INPUT_SCENE_DEPTH &&
          host.last_input_kinds[2] == LINKSPAN_OOT_GRAPH_INPUT_NONE &&
          host.last_input_kinds[3] == LINKSPAN_OOT_GRAPH_INPUT_NONE &&
          host.last_input_kinds[4] == LINKSPAN_OOT_GRAPH_INPUT_SNAPSHOT);

#ifdef _WIN32
    auto source = host.active_sources.at("shaders/snapshots.hlsl");
    const std::string include = "#include \"/lib/world.hlsli\"";
    const auto start = source.find(include);
    CHECK(start != source.npos);
    source.replace(start, include.size(), host.active_sources.at("shaders/lib/world.hlsli"));
    CompileHlslChecked("shaders/snapshots.hlsl", source, "ps_5_0", true);
#endif

    const auto owner = host.active_graph_owner;
    host.reject_next_graph = true;
    CHECK(host.Call("load", "KokiriBloom").starts_with("erro\n"));
    CHECK(host.active_graph_owner == owner && host.active_graph_name == "KokiriSnapshots");
    CHECK(host.active_bindings == expected && host.active_ripple_field == "linkspan.water_ripple/field");
    CHECK(host.Call("off", "").starts_with("ok\n"));
    CHECK(host.active_bindings.empty() && host.active_ripple_field.empty());
    CHECK(host.Call("load", "KokiriSnapshots") == "ok\n\n");
    CHECK(host.Call("load", "KokiriBloom") == "ok\n\n");
    CHECK(host.active_bindings.empty() && host.active_ripple_field.empty());

    CHECK(host.Call("off", "").starts_with("ok\n"));
    descriptor->shutdown(instance);
    CHECK(host.active_graph_owner == 0 && host.graph_owners.empty() && host.material_owners.empty());
    fs::current_path(original_cwd);
    fs::remove_all(empty_cwd);
    std::puts("VFS: 6 exemplos, snapshots A3 opcionais, reflexao HLSL e rollback/off: PASS");
}

void TestExternalVsVfsPrecedenceAndFallback() {
    namespace fs = std::filesystem;
    const fs::path original_cwd = fs::current_path();
    const fs::path o2r_path = original_cwd / "linkspan.shaderpack_examples.o2r";
    CHECK(fs::is_regular_file(o2r_path));

    auto load_o2r = [&](FakeHost& host) {
        host.provide_resources = true;
        int zerr = 0;
        zip_t* z = zip_open(o2r_path.string().c_str(), ZIP_RDONLY, &zerr);
        CHECK(z != nullptr);
        const zip_int64_t count = zip_get_num_entries(z, 0);
        for (zip_int64_t i = 0; i < count; ++i) {
            zip_stat_t st{};
            CHECK(zip_stat_index(z, static_cast<zip_uint64_t>(i), 0, &st) == 0);
            zip_file_t* f = zip_fopen_index(z, static_cast<zip_uint64_t>(i), 0);
            CHECK(f != nullptr);
            std::string data(static_cast<size_t>(st.size), '\0');
            CHECK(zip_fread(f, data.data(), data.size()) == static_cast<zip_int64_t>(data.size()));
            zip_fclose(f);
            host.vfs_files["mod/linkspan.shaderpack_examples/" + std::string(st.name)] = std::move(data);
        }
        zip_close(z);
    };

    const fs::path work = original_cwd / "vfs-precedence-case";
    fs::remove_all(work);
    fs::create_directories(work / "shaderpacks");

    // 1) Externo valido vs VFS homonimo: externo tem prioridade e list nao duplica.
    fs::copy(original_cwd / "shaderpacks" / "KokiriBloom", work / "shaderpacks" / "KokiriBloom",
             fs::copy_options::recursive);
    {
        const fs::path bright = work / "shaderpacks" / "KokiriBloom" / "shaders" / "bright.hlsl";
        std::ifstream in(bright, std::ios::binary);
        std::string orig((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        std::ofstream out(bright, std::ios::binary | std::ios::trunc);
        out << "// EXTERNAL_PRIORITY_MARKER\n" << orig;
    }

    // 2) Externo invalido (sem shaders/linkspan-v2.json) vs VFS homonimo: list e load caem no VFS valido.
    fs::create_directories(work / "shaderpacks" / "KokiriHaze" / "shaders");
    {
        std::ofstream out(work / "shaderpacks" / "KokiriHaze" / "shaders" / "readme.txt", std::ios::binary);
        out << "not a valid native pack";
    }
    // Externo invalido (ZIP corrompido com extensao .zip, selecionado por Candidates) vs VFS homonimo:
    // exercita excecao de leitura do ZIP e fallback para o VFS valido.
    {
        std::ofstream out(work / "shaderpacks" / "KokiriUnbound.zip", std::ios::binary);
        out << "not a valid zip archive";
    }
    // Externo invalido SEM homonimo VFS: devolve diagnostico util (nao "Pack ausente").
    fs::create_directories(work / "shaderpacks" / "OnlyBrokenExt" / "shaders");
    {
        std::ofstream out(work / "shaderpacks" / "OnlyBrokenExt" / "shaders" / "dummy.txt", std::ios::binary);
        out << "broken";
    }

    FakeHost host;
    load_o2r(host);
    // Replica KokiriUnbound no VFS sob nome homonimo KokiriUnbound.zip para validar fallback de ZIP corrompido.
    {
        std::vector<std::pair<std::string, std::string>> extra;
        const std::string src_prefix = "mod/linkspan.shaderpack_examples/shaderpacks/KokiriUnbound/";
        const std::string dst_prefix = "mod/linkspan.shaderpack_examples/shaderpacks/KokiriUnbound.zip/";
        for (const auto& [k, v] : host.vfs_files) {
            if (k.starts_with(src_prefix))
                extra.emplace_back(dst_prefix + k.substr(src_prefix.size()), v);
        }
        for (auto& [k, v] : extra)
            host.vfs_files.emplace(std::move(k), std::move(v));
    }
    // 3) Pack VFS com manifesto JSON corrompido: falha de carga preserva grafo ativo.
    host.vfs_files["mod/linkspan.shaderpack_examples/shaderpacks/BrokenVfs/shaders/linkspan-v2.json"] =
        "{ invalid json";

    fs::current_path(work);
    host.Setup();
    const auto* descriptor = ShipNative_Query();
    void* instance = nullptr;
    CHECK(descriptor->init(&host.runtime, &instance) == SHIP_NATIVE_OK);
    host.acquire_window_open = false;

    const auto listed = host.Call("list", "");
    const std::string bloom_row = "Link-Span\tKokiriBloom\n";
    const auto first_bloom = listed.find(bloom_row);
    CHECK(first_bloom != listed.npos && listed.find(bloom_row, first_bloom + 1) == listed.npos);
    CHECK(listed.find("Link-Span\tKokiriHaze\n") != listed.npos);
    CHECK(listed.find("Link-Span\tKokiriUnbound\n") != listed.npos);
    CHECK(listed.find("OnlyBrokenExt") == listed.npos);

    // Externo valido vence o VFS homonimo.
    CHECK(host.Call("load", "KokiriBloom") == "ok\n\n");
    CHECK(host.active_graph_name == "KokiriBloom" && host.active_pass_count == 7u);
    CHECK(host.active_bloom_source.starts_with("// EXTERNAL_PRIORITY_MARKER\n"));

    // Externo invalido (pasta sem manifesto) cai no VFS homonimo valido.
    CHECK(host.Call("load", "KokiriHaze") == "ok\n\n");
    CHECK(host.active_graph_name == "KokiriHaze" && host.active_pass_count == 1u);

    // Externo invalido (KokiriUnbound.zip corrompido) lanca excecao no ZIP e cai no VFS homonimo valido.
    CHECK(host.Call("load", "KokiriUnbound.zip") == "ok\n\n");
    CHECK(host.active_graph_name == "KokiriUnbound.zip" && host.active_pass_count == 2u);
    CHECK(host.transmissions.size() == 1u);
    CHECK(host.Call("load", "KokiriHaze") == "ok\n\n");

    // Externo invalido sem substituto VFS retorna diagnostico util.
    const auto broken_ext = host.Call("load", "OnlyBrokenExt");
    CHECK(broken_ext.starts_with("erro\n"));
    CHECK(broken_ext.find("indisponível") != broken_ext.npos);
    CHECK(host.active_graph_name == "KokiriHaze" && host.active_pass_count == 1u);

    // Falha de carga VFS preserva o grafo ativo anterior.
    const auto broken_vfs = host.Call("load", "BrokenVfs");
    CHECK(broken_vfs.starts_with("erro\n"));
    CHECK(host.active_graph_owner != 0 && host.active_graph_name == "KokiriHaze" && host.active_pass_count == 1u);

    descriptor->shutdown(instance);
    CHECK(host.active_graph_owner == 0 && host.graph_owners.empty() && host.material_owners.empty());
    fs::current_path(original_cwd);
    fs::remove_all(work);
    std::puts("Precedencia externo/VFS, fallback de externo invalido e preservacao de grafo ativo: PASS");
}

#ifdef _WIN32
void CompileHlslChecked(const std::string& path, const std::string& source, const char* target, bool checkSnapshots) {
    ID3DBlob* bytecode = nullptr;
    ID3DBlob* errors = nullptr;
    const HRESULT hr = D3DCompile(source.data(), source.size(), path.c_str(), nullptr, nullptr, "main", target,
                                  D3DCOMPILE_OPTIMIZATION_LEVEL1, 0, &bytecode, &errors);
    if (FAILED(hr)) {
        const char* msg = errors ? static_cast<const char*>(errors->GetBufferPointer()) : "(sem mensagem)";
        std::fprintf(stderr, "D3DCompile falhou (%s, %s):\n%s\n", path.c_str(), target, msg);
        if (errors) errors->Release();
        if (bytecode) bytecode->Release();
        std::exit(1);
    }
    if (checkSnapshots) {
        ID3D11ShaderReflection* reflection = nullptr;
        CHECK(SUCCEEDED(D3DReflect(bytecode->GetBufferPointer(), bytecode->GetBufferSize(),
                                   IID_ID3D11ShaderReflection, reinterpret_cast<void**>(&reflection))));
        struct Expected {
            const char* name;
            unsigned slot, vectors;
        };
        const Expected bindings[] = {
            { "LinkSpanWaterRipple", 5, 2 }, { "LinkSpanWeather", 6, 4 },
            { "LinkSpanDecals", 7, 97 }, { "LinkSpanWaterRippleField", 4, 0 },
        };
        for (const auto& binding : bindings) {
            D3D11_SHADER_INPUT_BIND_DESC resource{};
            CHECK(SUCCEEDED(reflection->GetResourceBindingDescByName(binding.name, &resource)));
            CHECK(resource.BindPoint == binding.slot && resource.BindCount == 1u);
            if (binding.vectors) {
                CHECK(resource.Type == D3D_SIT_CBUFFER);
                auto* buffer = reflection->GetConstantBufferByName(binding.name);
                D3D11_SHADER_BUFFER_DESC desc{};
                D3D11_SHADER_TYPE_DESC type{};
                CHECK(SUCCEEDED(buffer->GetDesc(&desc)) && desc.Size == binding.vectors * 16u && desc.Variables == 1u);
                CHECK(SUCCEEDED(buffer->GetVariableByIndex(0)->GetType()->GetDesc(&type)) &&
                      type.Class == D3D_SVC_VECTOR && type.Type == D3D_SVT_FLOAT && type.Rows == 1u &&
                      type.Columns == 4u && type.Elements == binding.vectors);
            } else {
                CHECK(resource.Type == D3D_SIT_TEXTURE && resource.Dimension == D3D_SRV_DIMENSION_TEXTURE2D &&
                      resource.ReturnType == D3D_RETURN_TYPE_FLOAT);
            }
        }
        reflection->Release();
    }
    if (errors) errors->Release();
    if (bytecode) bytecode->Release();
}
#endif

void TestGlslAndIrisPublicEntryAndD3DCompile() {
    namespace fs = std::filesystem;
    FakeHost host;
    host.Setup();
    const auto* descriptor = ShipNative_Query();
    void* instance = nullptr;
    CHECK(descriptor->init(&host.runtime, &instance) == SHIP_NATIVE_OK);
    host.acquire_window_open = false;

    const auto listed = host.Call("list", "");
    CHECK(listed.find("Link-Span\tPolicromaGlsl\n") != listed.npos);
    CHECK(listed.find("Iris\tIrisMinimo\n") != listed.npos);
    CHECK(listed.find("Iris\tIrisMaterial\n") != listed.npos);
    CHECK(listed.find("Iris\tIrisMaterial.zip\n") != listed.npos);

    auto verify_active_passes = [&](size_t expected_passes, bool expect_vertex) {
        CHECK(host.active_graph_owner != 0 && host.active_pass_count == expected_passes);
        CHECK(host.active_passes.size() == expected_passes);
        bool saw_vertex = false;
        for (const auto& pass : host.active_passes) {
            auto pit = host.active_sources.find(pass.pixel);
            CHECK(pit != host.active_sources.end() && !pit->second.empty());
#ifdef _WIN32
            CompileHlslChecked(pass.pixel, pit->second, pass.shader_model == 5 ? "ps_5_0" : "ps_4_0");
#endif
            if (!pass.vertex.empty()) {
                saw_vertex = true;
                auto vit = host.active_sources.find(pass.vertex);
                CHECK(vit != host.active_sources.end() && !vit->second.empty());
#ifdef _WIN32
                CompileHlslChecked(pass.vertex, vit->second, pass.shader_model == 5 ? "vs_5_0" : "vs_4_0");
#endif
            }
        }
        CHECK(saw_vertex == expect_vertex);
    };

    // 1) Pack Link-Span GLSL (.fsh + lib/grade.glsl)
    const auto glsl_reply = host.Call("load", "PolicromaGlsl");
    if (!glsl_reply.starts_with("ok\n"))
        std::fprintf(stderr, "PolicromaGlsl: %s\n", glsl_reply.c_str());
    CHECK(glsl_reply.starts_with("ok\nambiente\n"));
    CHECK(host.active_graph_name == "PolicromaGlsl");
    verify_active_passes(2u, false);

    // 2) Pack Iris com multiplos passes (.fsh + .vsh + lib/common.glsl)
    const auto iris_minimo_reply = host.Call("load", "IrisMinimo");
    if (!iris_minimo_reply.starts_with("ok\n"))
        std::fprintf(stderr, "IrisMinimo: %s\n", iris_minimo_reply.c_str());
    CHECK(iris_minimo_reply == "ok\n\n");
    CHECK(host.active_graph_name == "IrisMinimo");
    verify_active_passes(3u, true);

    // 3) Pack Iris com shaders.properties (IrisMaterial)
    const auto iris_material_reply = host.Call("load", "IrisMaterial");
    if (!iris_material_reply.starts_with("ok\n"))
        std::fprintf(stderr, "IrisMaterial: %s\n", iris_material_reply.c_str());
    CHECK(iris_material_reply == "ok\n\n");
    CHECK(host.active_graph_name == "IrisMaterial");
    verify_active_passes(2u, true);
    CHECK(host.Call("load", "IrisMaterial.zip") == "ok\n\n");
    CHECK(host.active_graph_name == "IrisMaterial.zip");
    verify_active_passes(2u, true);

    // 4) Pack Iris com erro de sintaxe GLSL: recusa e preserva grafo ativo (IrisMaterial)
    const fs::path broken_dir = fs::current_path() / "shaderpacks" / "BrokenIris";
    fs::create_directories(broken_dir / "shaders");
    {
        std::ofstream out(broken_dir / "shaders" / "final.fsh", std::ios::binary | std::ios::trunc);
        out << "#version 120\nvoid main() { THIS_IS_INVALID_GLSL( }\n";
    }
    const auto broken_reply = host.Call("load", "BrokenIris");
    CHECK(broken_reply.starts_with("erro\n"));
    CHECK(host.active_graph_owner != 0 && host.active_graph_name == "IrisMaterial.zip" && host.active_pass_count == 2u);
    fs::remove_all(broken_dir);

    CHECK(host.Call("off", "").starts_with("ok\n"));
    CHECK(host.active_graph_owner == 0);
    descriptor->shutdown(instance);
    CHECK(host.graph_owners.empty() && host.material_owners.empty());
#ifdef _WIN32
    std::puts("D3DCompile nos perfis do grafo A3: PASS");
#endif
    std::puts("GLSL/Iris (PolicromaGlsl + IrisMinimo + IrisMaterial + BrokenIris): PASS");
}


void TestIrisOptionalFiles() {
    namespace fs = std::filesystem;
    using PackEntries = std::map<std::string, std::string>;
    const fs::path root = fs::current_path() / "shaderpacks";

    const auto write_pack = [&](const std::string& name, const PackEntries& entries) {
        const auto folder = root / name;
        const auto archive = root / (name + ".zip");
        int zip_error = 0;
        zip_t* zip = zip_open(archive.string().c_str(), ZIP_CREATE | ZIP_TRUNCATE, &zip_error);
        CHECK(zip);
        for (const auto& [file, bytes] : entries) {
            const auto path = folder / file;
            fs::create_directories(path.parent_path());
            std::ofstream out(path, std::ios::binary | std::ios::trunc);
            CHECK(out.write(bytes.data(), static_cast<std::streamsize>(bytes.size())));
            out.close();
            CHECK(out.good());
            zip_source_t* source = zip_source_buffer(zip, bytes.data(), bytes.size(), 0);
            CHECK(source && zip_file_add(zip, file.c_str(), source, ZIP_FL_ENC_UTF_8) >= 0);
        }
        CHECK(zip_close(zip) == 0);
    };

    constexpr char pixel_png[] =
        "\x89\x50\x4e\x47\x0d\x0a\x1a\x0a\x00\x00\x00\x0d"
        "\x49\x48\x44\x52\x00\x00\x00\x01\x00\x00\x00\x01"
        "\x08\x06\x00\x00\x00\x1f\x15\xc4\x89\x00\x00\x00"
        "\x0d\x49\x44\x41\x54\x78\x9c\x63\xf8\xcf\xc0\xf0"
        "\x1f\x00\x05\x00\x01\xff\x89\x99\x3d\x1d\x00\x00"
        "\x00\x00\x49\x45\x4e\x44\xae\x42\x60\x82";
    const std::string pixel(pixel_png, sizeof(pixel_png) - 1);
    std::string oversized = pixel;
    oversized.resize(1024 * 1024 + 1);
    const std::string fragment = "#version 120\nuniform sampler2D colortex0;\n"
                                 "void main() { gl_FragColor = texture2D(colortex0, vec2(0.5)); }\n";
    const std::string properties = "texture.composite.colortex0=pixel.png\n";

    write_pack("IrisDefaults", {{"shaders/final.fsh", fragment}, {"shaders/shaders.properties", ""}});
    write_pack("IrisTextureDefault", {{"shaders/final.fsh", fragment},
                                     {"shaders/shaders.properties", properties}, {"shaders/pixel.png", pixel}});
    write_pack("IrisEmptyMetadata", {{"shaders/final.fsh", fragment}, {"shaders/shaders.properties", properties},
                                    {"shaders/pixel.png", pixel}, {"shaders/pixel.png.mcmeta", ""}});
    write_pack("IrisOversizedUnused", {{"shaders/final.fsh", fragment}, {"shaders/pixel.png", pixel},
                                      {"shaders/shaders.properties",
                                       properties + "texture.composite.colortex3=unused.png\n"},
                                      {"shaders/unused.png", oversized}});
    write_pack("IrisUppercasePng", {{"shaders/final.fsh", fragment},
                                   {"shaders/shaders.properties", "texture.composite.colortex0=pixel.PNG\n"},
                                   {"shaders/pixel.PNG", pixel}});
    write_pack("IrisEmptyRequired", {{"shaders/final.fsh", ""}});

    FakeHost host;
    host.Setup();
    const auto* descriptor = ShipNative_Query();
    void* instance = nullptr;
    CHECK(descriptor->init(&host.runtime, &instance) == SHIP_NATIVE_OK);
    host.acquire_window_open = false;

    const auto listed = host.Call("list", "");
    for (const std::string suffix : {"", ".zip"}) {
        const auto load = [&](const std::string& base, uint32_t textures) {
            const auto name = base + suffix;
            CHECK(listed.find("Iris\t" + name + '\n') != listed.npos);
            const auto reply = host.Call("load", name);
            if (reply != "ok\n\n")
                std::fprintf(stderr, "%s: %s\n", name.c_str(), reply.c_str());
            CHECK(reply == "ok\n\n");
            CHECK(host.active_graph_name == name && host.active_pass_count == 1u);
            CHECK(host.active_texture_count == textures);
        };

        load("IrisDefaults", 0u);
        load("IrisTextureDefault", 1u);
        const auto reference_sources = host.active_sources;
        load("IrisEmptyMetadata", 1u);
        CHECK(host.active_sources == reference_sources);
        load("IrisOversizedUnused", 1u);
        CHECK(host.active_sources == reference_sources);
        load("IrisUppercasePng", 1u);
        CHECK(host.active_sources == reference_sources);

#ifdef _WIN32
        const auto& pass = host.active_passes.front();
        CompileHlslChecked(pass.pixel, host.active_sources.at(pass.pixel),
                           pass.shader_model == 5 ? "ps_5_0" : "ps_4_0");
#endif

        const auto owner = host.active_graph_owner;
        const auto calls = host.activate_calls;
        const auto name = "IrisEmptyRequired" + suffix;
        CHECK(listed.find("Iris\t" + name + '\n') != listed.npos);
        const auto rejected = host.Call("load", name);
        CHECK(rejected.starts_with("erro\n") && rejected.find("shaders/final.fsh") != rejected.npos);
        CHECK(host.activate_calls == calls && host.active_graph_owner == owner);
        CHECK(host.active_graph_name == "IrisUppercasePng" + suffix && host.active_texture_count == 1u);
        CHECK(host.active_pass_count == 1u && host.active_sources == reference_sources);
    }

    descriptor->shutdown(instance);
    CHECK(host.active_graph_owner == 0 && host.graph_owners.empty() && host.material_owners.empty());
    std::puts("Iris pasta/ZIP: defaults, mcmeta vazio, PNG opcional >1 MiB, extensao PNG e rollback: PASS");
}

} // namespace

int main() {
    TestMissingAndAcquireWindow();
    TestGraphPreparationActivationAndParameters();
    TestRejectionsConflictAndHostFirstUnload();
    TestAbiFunctionsAndLifecycle();
    TestPublicHlslLoad();
    TestPreparedKokiriUnbound();
    TestVfsExamplesWithoutExternalDir();
    TestExternalVsVfsPrecedenceAndFallback();
    TestGlslAndIrisPublicEntryAndD3DCompile();
    TestIrisOptionalFiles();
    std::printf("policroma_provider_tests: PASS (10 cenarios)\n");
    return 0;
}
