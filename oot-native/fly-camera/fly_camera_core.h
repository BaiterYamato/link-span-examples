#pragma once

// Câmera livre de debug (F8) como mod de ferramenta (SDK v1, D5). Até o N01 ela vivia no host (Mouse.cpp e
// FlyCamera.h, com o hook sempre instalado); aqui ela usa só o serviço linkspan.oot.camera, o serviço
// linkspan.oot.movement (ajustes e "Link no chão") e o hook oot.input.pad. Sem este mod, o host não tem nada dela.

#include <cstdint>

#include <shiplua/native/ship_native_abi.h>

#include "oot_camera.h"
#include "oot_engine.h"
#include "oot_hooks.h"

#include "fly_camera_math.h"

namespace flycam {

inline constexpr char Owner[] = "linkspan.tools.fly_camera";
inline constexpr char DebugSetting[] = "gDeveloperTools.DebugEnabled";
inline constexpr char ToggleSetting[] = "gDeveloperTools.FlyCameraToggle"; // console: 1 alterna e volta a 0
inline constexpr char MirroredSetting[] = "gEnhancements.MirroredWorld";

enum Key : uint32_t {
    KeyToggle = 1u << 0,
    KeyForward = 1u << 1,
    KeyBackward = 1u << 2,
    KeyLeft = 1u << 3,
    KeyRight = 1u << 4,
    KeyUp = 1u << 5,
    KeyDown = 1u << 6,
    KeyBoost = 1u << 7,
};
inline constexpr uint32_t FlightKeys = KeyForward | KeyBackward | KeyLeft | KeyRight | KeyUp | KeyDown | KeyBoost;

// Teclado, mouse e relógio. A versão real usa Win32 na thread do jogo (provider.cpp); os testes usam uma falsa.
class Platform {
  public:
    virtual ~Platform() = default;
    virtual bool Focused() = 0;                    // a janela em primeiro plano é a do jogo
    virtual uint32_t Keys() = 0;                   // Key* seguradas agora
    virtual bool CaptureMouse(bool capture) = 0;   // devolve se o mouse ficou preso
    virtual void TakeMouseDelta(int& dx, int& dy) = 0;
    virtual double Seconds() = 0;
};

struct Services {
    const ShipOotCameraV1* camera = nullptr;
    const ShipOotMovementV1* movement = nullptr;
};

enum class Event { None, Started, Refused, Stopped, Moved };

class Controller {
  public:
    Controller(const Services& services, Platform& platform) : mServices(services), mPlatform(platform) {
    }

    // Uma vez por leitura de controle (oot.input.pad). true: zere a porta 0 (voando ou esperando soltar as teclas).
    bool Tick();
    // oot.play.destroy e shutdown: devolve a câmera e solta o mouse.
    void Destroy();

    bool Active() const {
        return mToken != 0;
    }
    Event LastEvent() const {
        return mLastEvent;
    }
    const ShipOotCameraViewV1& View() const {
        return mView;
    }

  private:
    int32_t Setting(const char* name, int32_t fallback) const;
    bool Blocked() const;
    bool Start();
    void Stop();

    Services mServices;
    Platform& mPlatform;
    uint64_t mToken = 0;
    ShipFlyCamera::Pose mPose{};
    ShipOotCameraViewV1 mView{};
    double mLastSeconds = 0.0;
    uint32_t mPreviousKeys = 0;
    bool mCapturedMouse = false;
    bool mAwaitingRelease = false;
    Event mLastEvent = Event::None;
};

// Porta 0 neutra, preservando err_no (o estado do controle).
inline void NeutralizePort0(ShipOotInputPadHookV1& payload) {
    if (payload.port_count == 0)
        return;
    const uint8_t error = payload.pads[0].err_no;
    payload.pads[0] = ShipOotInputPadV1{};
    payload.pads[0].err_no = error;
}

} // namespace flycam
