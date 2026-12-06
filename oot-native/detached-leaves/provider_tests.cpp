// Carga da DLL real: descriptor e recusa sem runtime. Os testes contra o host falso ficam em tests/.
#include <shiplua/native/ship_native_abi.h>

#include <cstdio>

extern "C" const ShipNativeDescriptor* SHIP_NATIVE_CALL ShipNative_Query();

int main() {
    const auto* descriptor = ShipNative_Query();
    if (!descriptor || descriptor->size != sizeof(ShipNativeDescriptor) ||
        descriptor->abi_major != SHIP_NATIVE_ABI_MAJOR || descriptor->abi_minor != 4 || !descriptor->init ||
        !descriptor->shutdown) {
        std::fprintf(stderr, "Descriptor invalido\n");
        return 1;
    }
    void* instance = reinterpret_cast<void*>(1);
    if (descriptor->init(nullptr, &instance) != SHIP_NATIVE_UNSUPPORTED || instance != nullptr ||
        descriptor->init(nullptr, nullptr) != SHIP_NATIVE_INVALID_ARGUMENT) {
        std::fprintf(stderr, "Sem runtime o provider deve recusar a carga\n");
        return 1;
    }
    descriptor->shutdown(nullptr);
    return 0;
}
