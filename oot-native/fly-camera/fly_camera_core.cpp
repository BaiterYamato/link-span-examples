#include "fly_camera_core.h"

#include <algorithm>

namespace flycam {

int32_t Controller::Setting(const char* name, int32_t fallback) const {
    const auto* movement = mServices.movement;
    return movement && movement->get_setting_int ? movement->get_setting_int(name, fallback) : fallback;
}

bool Controller::Blocked() const {
    return Setting(DebugSetting, 0) == 0 || !mPlatform.Focused();
}

bool Controller::Start() {
    const auto* camera = mServices.camera;
    const auto* movement = mServices.movement;
    // Como no host antigo: só parte com Link parado no chão (o serviço cobre o "no chão").
    if (!movement || !movement->is_player_grounded || !movement->is_player_grounded())
        return false;
    mView = ShipOotCameraViewV1{};
    mView.size = sizeof(mView);
    if (camera->get_view(&mView) != SHIP_NATIVE_OK || !ShipFlyCamera::Seed(mPose, mView.eye, mView.at))
        return false;
    // Fora de gameplay, em cutscene ou com outro dono, acquire devolve LIMIT.
    if (camera->acquire(Owner, &mToken) != SHIP_NATIVE_OK) {
        mToken = 0;
        return false;
    }
    if (camera->set_view(mToken, &mView) != SHIP_NATIVE_OK || !mPlatform.CaptureMouse(true)) {
        Stop();
        return false;
    }
    mCapturedMouse = true;
    int dx = 0, dy = 0;
    mPlatform.TakeMouseDelta(dx, dy); // descarta o movimento anterior à captura
    mLastSeconds = mPlatform.Seconds();
    return true;
}

void Controller::Stop() {
    if (mCapturedMouse) {
        mPlatform.CaptureMouse(false);
        mCapturedMouse = false;
    }
    if (mToken != 0) {
        mServices.camera->release(mToken);
        mToken = 0;
    }
}

void Controller::Destroy() {
    Stop();
    mAwaitingRelease = false;
}

bool Controller::Tick() {
    mLastEvent = Event::None;
    if (!mServices.camera)
        return false;
    const uint32_t keys = mPlatform.Focused() ? mPlatform.Keys() : 0u;
    const bool keyboardToggle = (keys & KeyToggle) && !(mPreviousKeys & KeyToggle);
    mPreviousKeys = keys;
    bool consoleToggle = false;
    if (Setting(ToggleSetting, 0) != 0) {
        consoleToggle = true;
        if (mServices.movement && mServices.movement->set_setting_int)
            mServices.movement->set_setting_int(ToggleSetting, 0);
    }
    const bool toggle = keyboardToggle || consoleToggle;
    if (!toggle && mToken == 0 && !mAwaitingRelease)
        return false;

    const bool blocked = Blocked();
    if (mToken != 0) {
        if (toggle || blocked || !mServices.camera->is_owned(mToken)) {
            Stop();
            mLastEvent = Event::Stopped;
            mAwaitingRelease = (keys & FlightKeys) != 0;
        } else {
            const double now = mPlatform.Seconds();
            // Limitado para um engasgo não teleportar a câmera.
            const float seconds = static_cast<float>(std::clamp(now - mLastSeconds, 0.0, 0.1));
            mLastSeconds = now;
            ShipFlyCamera::FrameInput input{};
            mPlatform.TakeMouseDelta(input.mouseX, input.mouseY);
            input.forward = !!(keys & KeyForward) - !!(keys & KeyBackward);
            input.right = !!(keys & KeyRight) - !!(keys & KeyLeft);
            input.up = !!(keys & KeyUp) - !!(keys & KeyDown);
            input.boost = (keys & KeyBoost) != 0;
            ShipFlyCamera::Update(mPose, input, seconds, Setting(MirroredSetting, 0) != 0, mView.at);
            std::copy(mPose.eye.begin(), mPose.eye.end(), mView.eye);
            if (mServices.camera->set_view(mToken, &mView) == SHIP_NATIVE_OK) {
                mLastEvent = Event::Moved;
                return true;
            }
            Stop();
            mLastEvent = Event::Stopped;
            mAwaitingRelease = (keys & FlightKeys) != 0;
        }
    } else if (toggle) {
        if (!blocked && Start()) {
            mLastEvent = Event::Started;
            return true;
        }
        mLastEvent = Event::Refused;
    }
    // Uma tecla de voo ainda segurada não vira movimento nem ação do Link na saída.
    mAwaitingRelease = mAwaitingRelease && (keys & FlightKeys) != 0;
    return mAwaitingRelease;
}

} // namespace flycam
