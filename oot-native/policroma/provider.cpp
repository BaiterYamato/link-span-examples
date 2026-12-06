#include "policroma_core.h"
#include "native_pack.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <memory>
#include <new>
#include <utility>

namespace PolicromaMigration {
namespace {

struct ParameterKey {
    std::string_view name;
    double minimum;
    double maximum;
    double positive_minimum;
    std::string_view range_error;
    bool at_load;
    int slot; // 0=cloud_height, 1=fog_scale, 2=ground_y, 3=sky_light, 4=gbuffer_f0
};

constexpr ParameterKey kParameterKeys[] = {
    { "cloud_height=", -4000.0, 20000.0, -4000.0, "Altura das nuvens fora de -4000..20000.", false, 0 },
    { "fog_scale=", 0.0, kMaxFogScale, kMinPositiveFogScale, "Escala da névoa fora de 0 (automática) ou 1/256..4.",
      false, 1 },
    { "ground_y=", -20000.0, 20000.0, -20000.0, "Altura do chão fora de -20000..20000.", false, 2 },
    { "sky_light=", kAutoSkyLight, kMaxSkyLight, kAutoSkyLight, "Luz do céu fora de -1 (automática) ou 0..240.",
      false, 3 },
    { "gbuffer_f0=", 0.0, 1.0, 0.0, "Normais reconstruídas fora de 0..1.", true, 4 },
};

bool ValidGraphsService(const ShipOotWorldGraphsV1* svc) {
    return svc && svc->size >= sizeof(ShipOotWorldGraphsV1) && svc->acquire && svc->release && svc->activate &&
           svc->deactivate;
}

bool ValidMaterialsService(const ShipOotMaterialsV1* svc) {
    return svc && svc->size >= sizeof(ShipOotMaterialsV1) && svc->acquire && svc->release &&
           svc->register_transmission && svc->unregister_transmission;
}

} // namespace

ShipNativeStatus PolicromaSession::Init(const ShipNativeRuntime* runtime) {
    if (!runtime || runtime->size < sizeof(ShipNativeRuntime) || !runtime->get_service || !runtime->register_function)
        return SHIP_NATIVE_UNSUPPORTED;

    // No Windows portátil o host usa o diretório de trabalho da aplicação.
    std::error_code directory_error;
    shaderpack_root_ = std::filesystem::current_path(directory_error);
    if (directory_error)
        return SHIP_NATIVE_FAILURE;
    shaderpack_root_ /= "shaderpacks";

    const auto* graphs = static_cast<const ShipOotWorldGraphsV1*>(runtime->get_service(
        runtime->context, LINKSPAN_OOT_WORLD_GRAPH_SERVICE, LINKSPAN_OOT_GRAPHICS_SERVICE_VERSION,
        sizeof(ShipOotWorldGraphsV1)));
    if (!ValidGraphsService(graphs))
        return SHIP_NATIVE_UNSUPPORTED;

    uint64_t graph_owner = 0;
    const ShipNativeStatus acquire_status = graphs->acquire(runtime, &graph_owner);
    if (acquire_status != SHIP_NATIVE_OK || graph_owner == 0)
        return acquire_status == SHIP_NATIVE_OK ? SHIP_NATIVE_FAILURE : acquire_status;

    graphs_ = graphs;
    graph_owner_ = graph_owner;

    const auto* materials = static_cast<const ShipOotMaterialsV1*>(runtime->get_service(
        runtime->context, LINKSPAN_OOT_MATERIALS_SERVICE, LINKSPAN_OOT_GRAPHICS_SERVICE_VERSION,
        sizeof(ShipOotMaterialsV1)));
    if (ValidMaterialsService(materials)) {
        uint64_t mat_owner = 0;
        if (materials->acquire(runtime, &mat_owner) == SHIP_NATIVE_OK && mat_owner != 0) {
            materials_ = materials;
            materials_owner_ = mat_owner;
        }
    }

    // Servico VFS opcional (somente leitura) para listar/carregar exemplos montados sob mod/*/shaderpacks/.
    const auto* resources = static_cast<const ShipOotResourcesV1*>(runtime->get_service(
        runtime->context, LINKSPAN_OOT_RESOURCES_SERVICE, LINKSPAN_OOT_RESOURCES_VERSION,
        sizeof(ShipOotResourcesV1)));
    if (resources && resources->size >= sizeof(ShipOotResourcesV1) && resources->list_files && resources->read_file) {
        resources_ = resources;
    }

    return SHIP_NATIVE_OK;
}

void PolicromaSession::ClearTransmissions() {
    if (materials_ && materials_owner_) {
        for (uint64_t handle : transmission_handles_) {
            (void)materials_->unregister_transmission(materials_owner_, handle);
        }
    }
    transmission_handles_.clear();
}

void PolicromaSession::Deactivate() {
    ClearTransmissions();
    if (std::exchange(active_, false) && graphs_ && graph_owner_) {
        (void)graphs_->deactivate(graph_owner_);
    }
    active_name_.clear();
}

void PolicromaSession::Shutdown() {
    Deactivate();
    if (materials_ && materials_owner_) {
        (void)materials_->release(materials_owner_);
    }
    if (graphs_ && graph_owner_) {
        (void)graphs_->release(graph_owner_);
    }
    materials_owner_ = 0;
    graph_owner_ = 0;
    materials_ = nullptr;
    graphs_ = nullptr;
    resources_ = nullptr;
}

bool PolicromaSession::HasParameters() const {
    return graphs_ && graphs_->set_parameters && (graphs_->features & LINKSPAN_OOT_GRAPH_FEATURE_PROVIDER_PARAMETERS);
}

bool PolicromaSession::HasFogRamp() const {
    return graphs_ && (graphs_->features & LINKSPAN_OOT_GRAPH_FEATURE_FOG_RAMP);
}

bool PolicromaSession::HasSkyExposure() const {
    return graphs_ && (graphs_->features & LINKSPAN_OOT_GRAPH_FEATURE_SKY_EXPOSURE);
}

bool PolicromaSession::HasPackTextures() const {
    return graphs_ && (graphs_->features & LINKSPAN_OOT_GRAPH_FEATURE_PACK_TEXTURES);
}

void PolicromaSession::SendParameters() const {
    if (!HasParameters() || !graph_owner_)
        return;
    const float sky = (sky_light_ < 0.0f && !HasSkyExposure()) ? kMaxSkyLight : sky_light_;
    const float values[4]{ cloud_height_, fog_scale_, ground_y_, sky };
    (void)graphs_->set_parameters(graph_owner_, values, 4u);
}

bool PolicromaSession::ActivateProgram(const PolicromaProgram* program, PolicromaText manifest, unsigned max_version,
                                       ApplyManifest apply, std::string& error, const TransformPasses& transform) {
    error.clear();
    if (!graphs_ || !graph_owner_) {
        error = "Serviço world_graph indisponível.";
        return false;
    }

    std::vector<ShaderPacks::PassSource> prepared;
    if (!Prepare(program, manifest, max_version, apply, prepared, error) ||
        (transform && !transform(prepared, error)))
        return false;

    WorldGraphData graph_data;
    const std::string_view name(program->name.data, program->name.size);
    if (!BuildWorldGraph(name, prepared, graphs_->features, graph_data, error))
        return false;

    const ShipOotWorldGraphV1 view = graph_data.View();
    char diagnostic[2048]{};
    const ShipNativeStatus status = graphs_->activate(graph_owner_, &view, diagnostic, sizeof(diagnostic));
    if (status != SHIP_NATIVE_OK) {
        error = diagnostic[0] ? std::string(diagnostic)
                              : (status == SHIP_NATIVE_LIMIT ? "Outro mod já mantém o grafo ativo."
                                                             : "Falha ao ativar o grafo no host.");
        return false;
    }

    // Troca materiais de transmissão somente após o novo grafo ser aceito transacionalmente.
    ClearTransmissions();
    if (!graph_data.transmissions.empty() && materials_ && materials_owner_ &&
        (graphs_->features & LINKSPAN_OOT_GRAPH_FEATURE_TRANSMISSION)) {
        for (const auto& item : graph_data.transmissions) {
            ShipOotTransmissionMaterialV1 desc{};
            desc.size = sizeof(ShipOotTransmissionMaterialV1);
            desc.scene_id = item.scene_id;
            desc.texture_path = item.texture.c_str();
            std::copy_n(item.tint, 4, desc.tint);
            std::copy_n(item.light, 4, desc.light);
            uint64_t handle = 0;
            if (materials_->register_transmission(materials_owner_, &desc, &handle) == SHIP_NATIVE_OK && handle != 0) {
                transmission_handles_.push_back(handle);
            }
        }
    }

    active_ = true;
    active_name_.assign(name);
    SendParameters();
    return true;
}

std::string PolicromaSession::ListPacks() const {
    return ListNativePacks(shaderpack_root_, resources_);
}

std::string PolicromaSession::LoadPack(std::string_view selection) {
    return LoadNativePack(*this, shaderpack_root_, resources_, selection);
}

std::string PolicromaSession::SetParameter(std::string_view assignment) {
    const auto found = std::find_if(std::begin(kParameterKeys), std::end(kParameterKeys),
                                    [assignment](const ParameterKey& key) { return assignment.starts_with(key.name); });
    if (found == std::end(kParameterKeys))
        return "erro\nParâmetro desconhecido.";

    const std::string value_str(assignment.substr(found->name.size()));
    if (value_str.empty())
        return "erro\n" + std::string(found->range_error);
    char* end = nullptr;
    const double value = std::strtod(value_str.c_str(), &end);
    if (end == value_str.c_str() || *end != '\0' || !std::isfinite(value) || value < found->minimum ||
        value > found->maximum || (value > 0.0 && value < found->positive_minimum)) {
        return "erro\n" + std::string(found->range_error);
    }

    const float v = static_cast<float>(value);
    switch (found->slot) {
        case 0: cloud_height_ = v; break;
        case 1: fog_scale_ = v; break;
        case 2: ground_y_ = v; break;
        case 3: sky_light_ = v; break;
        case 4: gbuffer_f0_ = v; break;
        default: break;
    }
    SendParameters();
    return (HasParameters() && !found->at_load) ? "ok\nlive" : "ok\nreload";
}

std::string PolicromaSession::Status() const {
    return std::string("active=") + (active_ ? "1" : "0") + " pack=" + (active_name_.empty() ? "none" : active_name_) +
           " transmissions=" + std::to_string(transmission_handles_.size()) +
           " live_params=" + (HasParameters() ? "1" : "0");
}

} // namespace PolicromaMigration

namespace {

ShipNativeStatus SHIP_NATIVE_CALL FnList(void* user, const char*, uint32_t,
                                         ShipNativeWriteFn write, void* writer) {
    auto* session = static_cast<PolicromaMigration::PolicromaSession*>(user);
    if (!session || !write)
        return SHIP_NATIVE_INVALID_ARGUMENT;
    const auto reply = session->ListPacks();
    return write(writer, reply.data(), static_cast<uint32_t>(reply.size()));
}

ShipNativeStatus SHIP_NATIVE_CALL FnLoad(void* user, const char* request, uint32_t length,
                                         ShipNativeWriteFn write, void* writer) {
    auto* session = static_cast<PolicromaMigration::PolicromaSession*>(user);
    if (!session || !write || (!request && length))
        return SHIP_NATIVE_INVALID_ARGUMENT;
    const auto reply = session->LoadPack(std::string_view(request ? request : "", length));
    return write(writer, reply.data(), static_cast<uint32_t>(reply.size()));
}

ShipNativeStatus SHIP_NATIVE_CALL FnParameters(void* user, const char* request, uint32_t length,
                                               ShipNativeWriteFn write, void* writer) {
    auto* session = static_cast<PolicromaMigration::PolicromaSession*>(user);
    if (!session || !write || (!request && length))
        return SHIP_NATIVE_INVALID_ARGUMENT;
    const std::string reply = session->SetParameter(std::string_view(request ? request : "", length));
    return write(writer, reply.data(), static_cast<uint32_t>(reply.size()));
}

ShipNativeStatus SHIP_NATIVE_CALL FnOff(void* user, const char*, uint32_t, ShipNativeWriteFn write, void* writer) {
    auto* session = static_cast<PolicromaMigration::PolicromaSession*>(user);
    if (!session || !write)
        return SHIP_NATIVE_INVALID_ARGUMENT;
    session->Deactivate();
    const std::string_view msg = "ok\nShaderpacks desligados.";
    return write(writer, msg.data(), static_cast<uint32_t>(msg.size()));
}

ShipNativeStatus SHIP_NATIVE_CALL FnStatus(void* user, const char*, uint32_t, ShipNativeWriteFn write, void* writer) {
    auto* session = static_cast<PolicromaMigration::PolicromaSession*>(user);
    if (!session || !write)
        return SHIP_NATIVE_INVALID_ARGUMENT;
    const std::string status = session->Status();
    return write(writer, status.data(), static_cast<uint32_t>(status.size()));
}

ShipNativeStatus SHIP_NATIVE_CALL Init(const ShipNativeRuntime* runtime, void** instance) {
    if (!runtime || !instance || runtime->size < sizeof(ShipNativeRuntime))
        return SHIP_NATIVE_UNSUPPORTED;
    *instance = nullptr;
    auto session = std::make_unique<PolicromaMigration::PolicromaSession>();
    const ShipNativeStatus init_status = session->Init(runtime);
    if (init_status != SHIP_NATIVE_OK)
        return init_status;

    auto* raw = session.release();
    *instance = raw; // Publicado antes de register_function para rollback seguro em Shutdown.
    for (const auto& [name, fn] : { std::pair{ "list", &FnList },
                                    std::pair{ "load", &FnLoad },
                                    std::pair{ "parameters", &FnParameters },
                                    std::pair{ "off", &FnOff },
                                    std::pair{ "status", &FnStatus } }) {
        const ShipNativeStatus reg = runtime->register_function(runtime->context, name, fn, raw);
        if (reg != SHIP_NATIVE_OK)
            return reg;
    }
    return SHIP_NATIVE_OK;
}

void SHIP_NATIVE_CALL Shutdown(void* instance) {
    std::unique_ptr<PolicromaMigration::PolicromaSession> session(
        static_cast<PolicromaMigration::PolicromaSession*>(instance));
    if (session)
        session->Shutdown();
}

} // namespace

extern "C" SHIP_NATIVE_EXPORT const ShipNativeDescriptor* SHIP_NATIVE_CALL ShipNative_Query() {
    static const ShipNativeDescriptor descriptor{
        sizeof(ShipNativeDescriptor), SHIP_NATIVE_ABI_MAJOR, 4u, Init, Shutdown
    };
    return &descriptor;
}
