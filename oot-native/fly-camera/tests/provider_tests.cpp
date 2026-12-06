// Carrega a DLL do provider e confere o descriptor e o init: sem os serviços de câmera e movimento, recusa sem
// registrar hook; com eles, registra exatamente oot.input.pad (TRANSFORM) e oot.play.destroy (OBSERVE).
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "fly_camera_core.h"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace {

int failures = 0;
void check(bool ok, const char* what) {
    if (!ok) {
        std::fprintf(stderr, "FALHOU: %s\n", what);
        ++failures;
    }
}

struct Registered {
    std::string point;
    uint32_t mode;
    uint32_t version;
};
std::vector<Registered> hooks;
bool offerServices = false;

ShipNativeStatus SHIP_NATIVE_CALL Acquire(const char*, uint64_t*) { return SHIP_NATIVE_LIMIT; }
ShipNativeStatus SHIP_NATIVE_CALL Release(uint64_t) { return SHIP_NATIVE_OK; }
ShipNativeStatus SHIP_NATIVE_CALL SetView(uint64_t, const ShipOotCameraViewV1*) { return SHIP_NATIVE_LIMIT; }
ShipNativeStatus SHIP_NATIVE_CALL GetView(ShipOotCameraViewV1*) { return SHIP_NATIVE_UNSUPPORTED; }
uint8_t SHIP_NATIVE_CALL IsOwned(uint64_t) { return 0; }
const ShipOotCameraV1 camera{ sizeof(ShipOotCameraV1), Acquire, Release, SetView, GetView, IsOwned };
ShipOotMovementV1 movement{};

const void* SHIP_NATIVE_CALL GetService(void*, const char* name, uint32_t, uint32_t) {
    if (!offerServices)
        return nullptr;
    if (std::strcmp(name, LINKSPAN_OOT_CAMERA_SERVICE) == 0)
        return &camera;
    if (std::strcmp(name, LINKSPAN_OOT_MOVEMENT_SERVICE) == 0)
        return &movement;
    return nullptr;
}
ShipNativeStatus SHIP_NATIVE_CALL RegisterHook(void*, const ShipNativeHookSpec* spec, uint64_t* handle) {
    hooks.push_back({ spec->point, spec->mode, spec->version });
    *handle = hooks.size();
    return SHIP_NATIVE_OK;
}
ShipNativeStatus SHIP_NATIVE_CALL UnregisterHook(void*, uint64_t) { return SHIP_NATIVE_OK; }

} // namespace

int main(int argc, char** argv) {
#ifdef _WIN32
    if (argc < 2)
        return 2;
    HMODULE library = LoadLibraryA(argv[1]);
    check(library != nullptr, "DLL não carregou");
    if (!library)
        return 1;
    auto query = reinterpret_cast<ShipNativeQueryFn>(GetProcAddress(library, "ShipNative_Query"));
    check(query != nullptr, "ShipNative_Query ausente");
    if (!query)
        return 1;
    const ShipNativeDescriptor* descriptor = query();
    check(descriptor && descriptor->abi_major == SHIP_NATIVE_ABI_MAJOR && descriptor->abi_minor == 2,
          "descriptor ABI 1.2");
    movement.size = sizeof(movement);
    ShipNativeRuntime runtime{};
    runtime.size = sizeof(runtime);
    runtime.abi_major = SHIP_NATIVE_ABI_MAJOR;
    runtime.abi_minor = 2;
    runtime.get_service = GetService;
    runtime.register_hook = RegisterHook;
    runtime.unregister_hook = UnregisterHook;

    void* instance = nullptr;
    check(descriptor->init(&runtime, &instance) == SHIP_NATIVE_UNSUPPORTED, "init sem serviços não recusou");
    check(hooks.empty(), "hook registrado sem os serviços");
    descriptor->shutdown(instance);

    offerServices = true;
    instance = nullptr;
    check(descriptor->init(&runtime, &instance) == SHIP_NATIVE_OK, "init com serviços falhou");
    check(hooks.size() == 2, "esperava 2 hooks");
    if (hooks.size() == 2) {
        check(hooks[0].point == LINKSPAN_OOT_HOOK_INPUT_PAD && hooks[0].mode == SHIP_NATIVE_HOOK_TRANSFORM &&
                  hooks[0].version == LINKSPAN_OOT_HOOK_INPUT_PAD_VERSION,
              "hook de input");
        check(hooks[1].point == LINKSPAN_OOT_HOOK_PLAY_DESTROY && hooks[1].mode == SHIP_NATIVE_HOOK_OBSERVE,
              "hook de play.destroy");
    }
    descriptor->shutdown(instance);
    FreeLibrary(library);
#else
    (void)argc;
    (void)argv;
#endif
    if (failures)
        return 1;
    std::puts("fly_camera_provider: OK");
    return 0;
}
