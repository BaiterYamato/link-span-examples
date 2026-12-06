#include "labpbr_core.h"

#include <memory>
#include <utility>

namespace LabPbrKokiri {
namespace {

bool ValidMaterialsService(const ShipOotMaterialsV1* svc) {
    return svc && svc->size >= sizeof(ShipOotMaterialsV1) && svc->acquire && svc->release && svc->register_material &&
           svc->unregister_material;
}

} // namespace

ShipNativeStatus KokiriMaterialsSession::Init(const ShipNativeRuntime* runtime) {
    if (!runtime || runtime->size < sizeof(ShipNativeRuntime) || !runtime->get_service || !runtime->register_function)
        return SHIP_NATIVE_UNSUPPORTED;

    const auto* svc = static_cast<const ShipOotMaterialsV1*>(runtime->get_service(
        runtime->context, LINKSPAN_OOT_MATERIALS_SERVICE, LINKSPAN_OOT_GRAPHICS_SERVICE_VERSION,
        sizeof(ShipOotMaterialsV1)));
    if (!ValidMaterialsService(svc))
        return SHIP_NATIVE_UNSUPPORTED;

    uint64_t owner = 0;
    const ShipNativeStatus status = svc->acquire(runtime, &owner);
    if (status != SHIP_NATIVE_OK || owner == 0)
        return status == SHIP_NATIVE_OK ? SHIP_NATIVE_FAILURE : status;

    materials_ = svc;
    owner_handle_ = owner;
    (void)Enable();
    return SHIP_NATIVE_OK;
}

bool KokiriMaterialsSession::Enable() {
    if (!materials_ || !owner_handle_)
        return false;
    if (enabled_)
        return true;

    conflicts_ = 0;
    handles_.clear();
    for (const auto& spec : kKokiriSurfaces) {
        BuiltMaterial built;
        if (!BuildMaterialDescriptor(spec, kModVfsPrefix, built))
            continue;
        uint64_t handle = 0;
        const ShipNativeStatus st = materials_->register_material(owner_handle_, &built.desc, &handle);
        if (st == SHIP_NATIVE_OK && handle != 0) {
            handles_.push_back(handle);
        } else {
            ++conflicts_;
        }
    }
    enabled_ = !handles_.empty();
    return enabled_;
}

void KokiriMaterialsSession::Disable() {
    if (materials_ && owner_handle_) {
        for (uint64_t handle : handles_) {
            (void)materials_->unregister_material(owner_handle_, handle);
        }
    }
    handles_.clear();
    conflicts_ = 0;
    enabled_ = false;
}

bool KokiriMaterialsSession::Toggle() {
    if (enabled_) {
        Disable();
        return false;
    }
    (void)Enable();
    return enabled_;
}

void KokiriMaterialsSession::Shutdown() {
    Disable();
    if (materials_ && owner_handle_) {
        (void)materials_->release(owner_handle_);
    }
    owner_handle_ = 0;
    materials_ = nullptr;
}

std::string KokiriMaterialsSession::Status() const {
    return std::string("enabled=") + (enabled_ ? "1" : "0") + " registered=" + std::to_string(handles_.size()) +
           "/4 conflicts=" + std::to_string(conflicts_) + " vfs=" + std::string(kModVfsPrefix);
}

} // namespace LabPbrKokiri

namespace {

ShipNativeStatus Reply(ShipNativeWriteFn write, void* writer, std::string_view text) {
    return write(writer, text.data(), static_cast<uint32_t>(text.size()));
}

ShipNativeStatus SHIP_NATIVE_CALL FnEnable(void* user, const char*, uint32_t, ShipNativeWriteFn write, void* writer) {
    auto* session = static_cast<LabPbrKokiri::KokiriMaterialsSession*>(user);
    if (!session || !write)
        return SHIP_NATIVE_INVALID_ARGUMENT;
    (void)session->Enable();
    return Reply(write, writer, session->Status());
}

ShipNativeStatus SHIP_NATIVE_CALL FnDisable(void* user, const char*, uint32_t, ShipNativeWriteFn write, void* writer) {
    auto* session = static_cast<LabPbrKokiri::KokiriMaterialsSession*>(user);
    if (!session || !write)
        return SHIP_NATIVE_INVALID_ARGUMENT;
    session->Disable();
    return Reply(write, writer, session->Status());
}

ShipNativeStatus SHIP_NATIVE_CALL FnToggle(void* user, const char*, uint32_t, ShipNativeWriteFn write, void* writer) {
    auto* session = static_cast<LabPbrKokiri::KokiriMaterialsSession*>(user);
    if (!session || !write)
        return SHIP_NATIVE_INVALID_ARGUMENT;
    (void)session->Toggle();
    return Reply(write, writer, session->Status());
}

ShipNativeStatus SHIP_NATIVE_CALL FnStatus(void* user, const char*, uint32_t, ShipNativeWriteFn write, void* writer) {
    auto* session = static_cast<LabPbrKokiri::KokiriMaterialsSession*>(user);
    if (!session || !write)
        return SHIP_NATIVE_INVALID_ARGUMENT;
    return Reply(write, writer, session->Status());
}

ShipNativeStatus SHIP_NATIVE_CALL Init(const ShipNativeRuntime* runtime, void** instance) {
    if (!runtime || !instance || runtime->size < sizeof(ShipNativeRuntime))
        return SHIP_NATIVE_UNSUPPORTED;
    *instance = nullptr;
    auto session = std::make_unique<LabPbrKokiri::KokiriMaterialsSession>();
    const ShipNativeStatus st = session->Init(runtime);
    if (st != SHIP_NATIVE_OK)
        return st;

    auto* raw = session.release();
    *instance = raw; // Publicado antes de register_function para rollback seguro em Shutdown.
    for (const auto& [name, fn] : { std::pair{ "enable", &FnEnable },
                                    std::pair{ "disable", &FnDisable },
                                    std::pair{ "toggle", &FnToggle },
                                    std::pair{ "status", &FnStatus } }) {
        const ShipNativeStatus reg = runtime->register_function(runtime->context, name, fn, raw);
        if (reg != SHIP_NATIVE_OK)
            return reg;
    }
    return SHIP_NATIVE_OK;
}

void SHIP_NATIVE_CALL Shutdown(void* instance) {
    std::unique_ptr<LabPbrKokiri::KokiriMaterialsSession> session(
        static_cast<LabPbrKokiri::KokiriMaterialsSession*>(instance));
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
