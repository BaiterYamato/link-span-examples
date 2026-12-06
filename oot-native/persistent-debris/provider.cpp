#include "debris_core.h"

#include <new>

namespace {
ShipNativeStatus SHIP_NATIVE_CALL Init(const ShipNativeRuntime* runtime, void** instance) {
    if (!instance)
        return SHIP_NATIVE_INVALID_ARGUMENT;
    *instance = nullptr;
    if (!runtime || runtime->size < sizeof(ShipNativeRuntime) || runtime->abi_major != SHIP_NATIVE_ABI_MAJOR ||
        runtime->abi_minor < 2)
        return SHIP_NATIVE_UNSUPPORTED;
    auto* provider = new (std::nothrow) persistent_debris::Provider();
    if (!provider)
        return SHIP_NATIVE_FAILURE;
    // O shutdown roda também após init parcial; a instância vai para ele em qualquer caso.
    *instance = provider;
    return provider->Init(runtime);
}

void SHIP_NATIVE_CALL Shutdown(void* instance) {
    auto* provider = static_cast<persistent_debris::Provider*>(instance);
    if (!provider)
        return;
    provider->Shutdown();
    delete provider;
}
} // namespace

extern "C" SHIP_NATIVE_EXPORT const ShipNativeDescriptor* SHIP_NATIVE_CALL ShipNative_Query() {
    static const ShipNativeDescriptor descriptor{ sizeof(ShipNativeDescriptor), SHIP_NATIVE_ABI_MAJOR, 4, Init,
                                                  Shutdown };
    return &descriptor;
}
