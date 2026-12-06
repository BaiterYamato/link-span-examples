// Câmera livre como mod: o controlador contra serviços falsos de câmera e movimento e uma plataforma falsa.
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>

#include "fly_camera_core.h"

namespace {

int failures = 0;
void check(bool ok, const char* what) {
    if (!ok) {
        std::fprintf(stderr, "FALHOU: %s\n", what);
        ++failures;
    }
}

// ---- serviço de câmera falso ----
struct FakeCamera {
    uint64_t owner = 0;
    std::string ownerName;
    ShipOotCameraViewV1 view{ sizeof(ShipOotCameraViewV1), { 0.0f, 50.0f, 0.0f }, { 0.0f, 50.0f, 100.0f }, 60.0f };
    ShipNativeStatus acquireStatus = SHIP_NATIVE_OK;
    int acquires = 0, releases = 0, sets = 0;
    bool owned = true;
} cam;

ShipNativeStatus SHIP_NATIVE_CALL Acquire(const char* name, uint64_t* token) {
    ++cam.acquires;
    if (cam.acquireStatus != SHIP_NATIVE_OK || cam.owner != 0)
        return cam.acquireStatus != SHIP_NATIVE_OK ? cam.acquireStatus : SHIP_NATIVE_LIMIT;
    cam.owner = *token = 77;
    cam.ownerName = name;
    cam.owned = true;
    return SHIP_NATIVE_OK;
}
ShipNativeStatus SHIP_NATIVE_CALL Release(uint64_t token) {
    ++cam.releases;
    if (token == cam.owner)
        cam.owner = 0;
    return SHIP_NATIVE_OK;
}
ShipNativeStatus SHIP_NATIVE_CALL SetView(uint64_t token, const ShipOotCameraViewV1* view) {
    if (token != cam.owner || !cam.owned)
        return SHIP_NATIVE_LIMIT;
    ++cam.sets;
    cam.view = *view;
    return SHIP_NATIVE_OK;
}
ShipNativeStatus SHIP_NATIVE_CALL GetView(ShipOotCameraViewV1* view) {
    *view = cam.view;
    return SHIP_NATIVE_OK;
}
uint8_t SHIP_NATIVE_CALL IsOwned(uint64_t token) {
    return token == cam.owner && cam.owned;
}
const ShipOotCameraV1 cameraTable{ sizeof(ShipOotCameraV1), Acquire, Release, SetView, GetView, IsOwned };

// ---- serviço de movimento falso (só ajustes e chão) ----
std::map<std::string, int32_t> settings;
bool grounded = true;
int32_t SHIP_NATIVE_CALL GetSetting(const char* name, int32_t fallback) {
    auto it = settings.find(name);
    return it == settings.end() ? fallback : it->second;
}
ShipNativeStatus SHIP_NATIVE_CALL SetSetting(const char* name, int32_t value) {
    settings[name] = value;
    return SHIP_NATIVE_OK;
}
uint8_t SHIP_NATIVE_CALL Grounded() {
    return grounded;
}
ShipOotMovementV1 MovementTable() {
    ShipOotMovementV1 table{};
    table.size = sizeof(table);
    table.get_setting_int = GetSetting;
    table.set_setting_int = SetSetting;
    table.is_player_grounded = Grounded;
    return table;
}

// ---- plataforma falsa ----
struct FakePlatform final : flycam::Platform {
    bool focused = true, captureWorks = true, captured = false;
    uint32_t keys = 0;
    int dx = 0, dy = 0;
    double now = 10.0;
    bool Focused() override { return focused; }
    uint32_t Keys() override { return keys; }
    bool CaptureMouse(bool capture) override {
        captured = capture && captureWorks;
        return captured;
    }
    void TakeMouseDelta(int& x, int& y) override {
        x = dx;
        y = dy;
        dx = dy = 0;
    }
    double Seconds() override { return now; }
};

void reset() {
    cam = FakeCamera{};
    settings.clear();
    settings[flycam::DebugSetting] = 1;
    grounded = true;
}

void noToggleDoesNothing() {
    reset();
    FakePlatform p;
    const auto movement = MovementTable();
    flycam::Controller c({ &cameraTable, &movement }, p);
    for (int i = 0; i < 5; ++i)
        check(!c.Tick(), "sem toggle, a porta foi zerada");
    check(cam.acquires == 0 && !c.Active(), "sem toggle, a câmera foi pedida");
}

void f8StartsMovesAndStops() {
    reset();
    FakePlatform p;
    const auto movement = MovementTable();
    flycam::Controller c({ &cameraTable, &movement }, p);
    p.keys = flycam::KeyToggle;
    check(c.Tick() && c.Active() && c.LastEvent() == flycam::Event::Started, "F8 não ligou");
    check(cam.ownerName == flycam::Owner && p.captured && cam.sets == 1, "posse/captura/vista inicial");
    check(c.Tick() && c.LastEvent() == flycam::Event::Moved, "F8 segurado religou ou desligou");
    p.keys = flycam::KeyForward;
    p.now += 0.05;
    const float z0 = cam.view.eye[2];
    check(c.Tick(), "voando, a porta não foi zerada");
    check(std::fabs(cam.view.eye[2] - (z0 + 0.05f * ShipFlyCamera::kFlightSpeed)) < 0.01f, "W não andou para +Z");
    check(cam.view.at[2] > cam.view.eye[2], "alvo não ficou à frente");
    p.keys = flycam::KeyForward | flycam::KeyToggle;
    check(c.Tick(), "saída com W segurado não esperou soltar");
    check(!c.Active() && cam.releases == 1 && !p.captured && c.LastEvent() == flycam::Event::Stopped,
          "F8 não devolveu câmera e mouse");
    p.keys = flycam::KeyForward;
    check(c.Tick(), "W ainda segurado deixou passar input");
    p.keys = 0;
    check(!c.Tick(), "soltou as teclas e a porta seguiu zerada");
}

void refusals() {
    reset();
    FakePlatform p;
    const auto movement = MovementTable();
    flycam::Controller c({ &cameraTable, &movement }, p);
    settings[flycam::DebugSetting] = 0;
    p.keys = flycam::KeyToggle;
    check(!c.Tick() && c.LastEvent() == flycam::Event::Refused && cam.acquires == 0, "ligou sem modo debug");
    settings[flycam::DebugSetting] = 1;
    grounded = false;
    p.keys = 0;
    c.Tick();
    p.keys = flycam::KeyToggle;
    check(!c.Tick() && cam.acquires == 0, "ligou com Link no ar");
    grounded = true;
    cam.acquireStatus = SHIP_NATIVE_LIMIT; // cutscene, título ou outro dono
    p.keys = 0;
    c.Tick();
    p.keys = flycam::KeyToggle;
    check(!c.Tick() && !c.Active(), "ligou com a câmera recusada");
    cam.acquireStatus = SHIP_NATIVE_OK;
    p.captureWorks = false;
    p.keys = 0;
    c.Tick();
    p.keys = flycam::KeyToggle;
    check(!c.Tick() && !c.Active() && cam.owner == 0 && cam.releases == 1, "sem mouse preso, a posse ficou");
    p.focused = false;
    p.captureWorks = true;
    p.keys = 0;
    c.Tick();
    settings[flycam::ToggleSetting] = 1;
    check(!c.Tick() && !c.Active(), "ligou com a janela sem foco");
}

void consoleToggleAndLeaseLoss() {
    reset();
    FakePlatform p;
    const auto movement = MovementTable();
    flycam::Controller c({ &cameraTable, &movement }, p);
    settings[flycam::ToggleSetting] = 1;
    check(c.Tick() && c.Active(), "toggle de console não ligou");
    check(settings[flycam::ToggleSetting] == 0, "toggle de console não voltou a 0");
    cam.owned = false; // troca de cena ou cutscene
    check(!c.Tick() && !c.Active() && !p.captured, "posse perdida não parou");
    check(cam.releases == 1, "release após perder a posse");
    settings[flycam::ToggleSetting] = 1;
    c.Tick();
    check(c.Active(), "religar pelo console");
    c.Destroy();
    check(!c.Active() && !p.captured && cam.owner == 0, "play.destroy não devolveu");
}

void neutralizeKeepsErrNo() {
    ShipOotInputPadHookV1 payload{};
    payload.size = sizeof(payload);
    payload.port_count = 1;
    payload.pads[0] = { 0x8000u, 40, -20, 3, 4, 7, { 0, 0, 0 } };
    payload.pads[1].button = 0x1000u;
    flycam::NeutralizePort0(payload);
    check(payload.pads[0].button == 0 && payload.pads[0].stick_x == 0 && payload.pads[0].stick_y == 0 &&
              payload.pads[0].right_stick_x == 0 && payload.pads[0].right_stick_y == 0,
          "porta 0 não zerou");
    check(payload.pads[0].err_no == 7, "err_no perdido");
    check(payload.pads[1].button == 0x1000u, "porta 1 mexida");
}

} // namespace

int main() {
    noToggleDoesNothing();
    f8StartsMovesAndStops();
    refusals();
    consoleToggleAndLeaseLoss();
    neutralizeKeepsErrNo();
    if (failures)
        return 1;
    std::puts("fly_camera: OK");
    return 0;
}
