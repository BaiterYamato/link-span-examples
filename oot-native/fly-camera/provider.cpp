// Provider da câmera livre (ferramenta de debug). Entrada por Win32 na thread do jogo: a janela do SoH é criada e
// bombeada nessa thread, então GetAsyncKeyState, SetCursorPos, ClipCursor e ShowCursor valem para ela.
#include "fly_camera_core.h"

#include <chrono>
#include <cstddef>
#include <new>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace {

#ifdef _WIN32
class Win32Platform final : public flycam::Platform {
  public:
    bool Focused() override {
        return GameWindow() != nullptr;
    }

    uint32_t Keys() override {
        uint32_t keys = 0;
        const auto held = [](int key) { return (GetAsyncKeyState(key) & 0x8000) != 0; };
        if (held(VK_F8)) keys |= flycam::KeyToggle;
        if (held('W')) keys |= flycam::KeyForward;
        if (held('S')) keys |= flycam::KeyBackward;
        if (held('A')) keys |= flycam::KeyLeft;
        if (held('D')) keys |= flycam::KeyRight;
        if (held(VK_SPACE)) keys |= flycam::KeyUp;
        if (held(VK_CONTROL)) keys |= flycam::KeyDown;
        if (held(VK_SHIFT)) keys |= flycam::KeyBoost;
        return keys;
    }

    bool CaptureMouse(bool capture) override {
        if (!capture) {
            ClipCursor(nullptr);
            if (mHidden) {
                ShowCursor(TRUE);
                mHidden = false;
            }
            mWindow = nullptr;
            return false;
        }
        mWindow = GameWindow();
        if (!mWindow || !UpdateCenter())
            return false;
        if (!mHidden) {
            ShowCursor(FALSE);
            mHidden = true;
        }
        SetCursorPos(mCenter.x, mCenter.y);
        return true;
    }

    void TakeMouseDelta(int& dx, int& dy) override {
        dx = dy = 0;
        POINT cursor{};
        if (!mWindow || !UpdateCenter() || !GetCursorPos(&cursor))
            return;
        dx = cursor.x - mCenter.x;
        dy = cursor.y - mCenter.y;
        SetCursorPos(mCenter.x, mCenter.y);
    }

    double Seconds() override {
        return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    }

  private:
    static HWND GameWindow() {
        HWND window = GetForegroundWindow();
        DWORD process = 0;
        if (!window || !GetWindowThreadProcessId(window, &process) || process != GetCurrentProcessId())
            return nullptr;
        return window;
    }

    // Recalcula a cada uso: a janela pode mudar de tamanho ou de lugar durante o voo.
    bool UpdateCenter() {
        RECT client{};
        if (!GetClientRect(mWindow, &client) || client.right <= client.left || client.bottom <= client.top)
            return false;
        MapWindowPoints(mWindow, nullptr, reinterpret_cast<POINT*>(&client), 2);
        ClipCursor(&client);
        mCenter = { (client.left + client.right) / 2, (client.top + client.bottom) / 2 };
        return true;
    }

    HWND mWindow = nullptr;
    POINT mCenter{};
    bool mHidden = false;
};
#endif

struct Provider {
#ifdef _WIN32
    Win32Platform platform;
#endif
    flycam::Services services;
    flycam::Controller* controller = nullptr;
};

ShipNativeStatus SHIP_NATIVE_CALL OnInputPad(void* user, const ShipNativeHookCall* call) {
    auto* provider = static_cast<Provider*>(user);
    if (!provider || !provider->controller || !call || !call->payload ||
        call->payload_size < sizeof(ShipOotInputPadHookV1))
        return SHIP_NATIVE_UNSUPPORTED;
    auto& payload = *static_cast<ShipOotInputPadHookV1*>(call->payload);
    if (provider->controller->Tick())
        flycam::NeutralizePort0(payload);
    return SHIP_NATIVE_OK;
}

ShipNativeStatus SHIP_NATIVE_CALL OnPlayDestroy(void* user, const ShipNativeHookCall*) {
    auto* provider = static_cast<Provider*>(user);
    if (provider && provider->controller)
        provider->controller->Destroy();
    return SHIP_NATIVE_OK;
}

ShipNativeStatus SHIP_NATIVE_CALL Init(const ShipNativeRuntime* runtime, void** instance) {
    if (!instance)
        return SHIP_NATIVE_INVALID_ARGUMENT;
    *instance = nullptr;
    if (!runtime || runtime->size < offsetof(ShipNativeRuntime, unregister_hook) + sizeof(runtime->unregister_hook) ||
        runtime->abi_major != SHIP_NATIVE_ABI_MAJOR || runtime->abi_minor < 2 || !runtime->get_service ||
        !runtime->register_hook)
        return SHIP_NATIVE_UNSUPPORTED;
#ifndef _WIN32
    return SHIP_NATIVE_UNSUPPORTED;
#else
    auto* provider = new (std::nothrow) Provider();
    if (!provider)
        return SHIP_NATIVE_FAILURE;
    *instance = provider; // o shutdown roda também após init parcial
    provider->services.camera = static_cast<const ShipOotCameraV1*>(runtime->get_service(
        runtime->context, LINKSPAN_OOT_CAMERA_SERVICE, LINKSPAN_OOT_CAMERA_VERSION, sizeof(ShipOotCameraV1)));
    provider->services.movement = static_cast<const ShipOotMovementV1*>(
        runtime->get_service(runtime->context, LINKSPAN_OOT_MOVEMENT_SERVICE, LINKSPAN_OOT_MOVEMENT_VERSION,
                             offsetof(ShipOotMovementV1, is_player_grounded) + sizeof(void*)));
    if (!provider->services.camera || !provider->services.movement)
        return SHIP_NATIVE_UNSUPPORTED;
    provider->controller = new (std::nothrow) flycam::Controller(provider->services, provider->platform);
    if (!provider->controller)
        return SHIP_NATIVE_FAILURE;

    // Prioridade baixa: roda depois dos outros TRANSFORM e zera o resultado final enquanto voa.
    ShipNativeHookSpec pad{ sizeof(ShipNativeHookSpec),        LINKSPAN_OOT_HOOK_INPUT_PAD,
                            LINKSPAN_OOT_HOOK_INPUT_PAD_VERSION, sizeof(ShipOotInputPadHookV1),
                            SHIP_NATIVE_HOOK_TRANSFORM,          SHIP_NATIVE_HOOK_BEFORE,
                            -1000,                               OnInputPad,
                            provider };
    uint64_t handle = 0;
    ShipNativeStatus status = runtime->register_hook(runtime->context, &pad, &handle);
    if (status != SHIP_NATIVE_OK)
        return status;
    ShipNativeHookSpec destroy{ sizeof(ShipNativeHookSpec), LINKSPAN_OOT_HOOK_PLAY_DESTROY,
                                LINKSPAN_OOT_HOOKS_VERSION, sizeof(ShipOotPlayHookV1),
                                SHIP_NATIVE_HOOK_OBSERVE,   SHIP_NATIVE_HOOK_BEFORE,
                                0,                          OnPlayDestroy,
                                provider };
    return runtime->register_hook(runtime->context, &destroy, &handle);
#endif
}

void SHIP_NATIVE_CALL Shutdown(void* instance) {
    auto* provider = static_cast<Provider*>(instance);
    if (!provider)
        return;
    if (provider->controller) {
        provider->controller->Destroy();
        delete provider->controller;
    }
    delete provider;
}

} // namespace

extern "C" SHIP_NATIVE_EXPORT const ShipNativeDescriptor* SHIP_NATIVE_CALL ShipNative_Query() {
    static const ShipNativeDescriptor descriptor{ sizeof(ShipNativeDescriptor), SHIP_NATIVE_ABI_MAJOR, 2, Init,
                                                  Shutdown };
    return &descriptor;
}
