#pragma once
#include "contract_client.h"
#include "hat_chain.h"
#include "oot_world.h"
#include "wind_field.h"

namespace hat_physics {

inline constexpr const char* ModId = "linkspan.hat_physics";
// PLAYER_LIMB_* de soh/include/z64player.h (Shipwright 668d1c6e9).
inline constexpr int32_t LimbUpper = 0x0A, LimbHead = 0x0B, LimbHat = 0x0C;
// gSaveContext (variables.h, catálogo público da ABI 1.4); linkAge em +0x04, 0 adulto, 1 criança (z64save.h).
inline constexpr const char* SaveContextSymbol = "gSaveContext";
inline constexpr std::size_t LinkAgeOffset = 0x04;

// Matriz interna m[linha][coluna]. O host copia MtxF (xx,yx,zx,wx,...,xw,yw,zw,ww):
// a translação está nos índices 12, 13 e 14 do payload.
struct Mat4 {
    float m[4][4]{};
};
Mat4 FromHostMtxF(const float* p);
Mat4 Multiply(const Mat4& a, const Mat4& b);
Mat4 Translation(float x, float y, float z);
// Rz · Ry · Rx com ângulos binários (0x8000 = 180°), a ordem de Matrix_TranslateRotateZYX.
Mat4 RotationZYX(const int16_t rot[3]);
Mat4 Rotation(hat::Quat q);
hat::Vec3 Point(const Mat4& m, hat::Vec3 p);
bool Orientation(const Mat4& m, hat::Quat& out, float& scale);
// T(joint)·R(rot)·T(a)·Rc·T(−a) = T(pos')·R(rot'), com a = (anchor, 0, 0). Falso se não finito.
bool ComposeCorrection(const float joint[3], const int16_t rot[3], float anchor, hat::Quat correction, float pos[3],
                       int16_t outRot[3]);

class Provider {
  public:
    ShipNativeStatus Init(const ShipNativeRuntime* runtime);
    void Shutdown();

    float Anchor() const {
        return anchor_;
    }
    bool Stepped() const {
        return hasTick_;
    }
    const hat::Output& Output() const {
        return chain_.Read();
    }
    bool HasWind() const {
        return hasWind_;
    }
    ShipNativeStatus ReleaseStatus() const {
        return releaseStatus_;
    }

  private:
    static ShipNativeStatus SHIP_NATIVE_CALL OnLimb(void* user, const ShipNativeHookCall* call);
    static ShipNativeStatus SHIP_NATIVE_CALL OnTick(void* user, const ShipNativeHookCall* call);
    bool Adult() const;
    void Forget();
    ShipNativeStatus Hat(ShipOotLimbTransformHookV1& limb);

    const ShipOotEnvironmentV1* environment_ = nullptr;
    const ShipOotWorldV1* world_ = nullptr;
    linkspan_contract::Snapshots snapshots_;
    linkspan_contract::Hooks hooks_;
    uint64_t weather_ = 0;
    uintptr_t saveContext_ = 0;
    std::vector<uint8_t> weatherBytes_;
    WindField::Frame wind_{};
    bool hasWind_ = false;
    hat::Chain chain_;
    hat::Config config_;
    Mat4 torso_{};
    bool haveTorso_ = false;
    uint64_t session_ = 0;
    int scene_ = -1, room_ = -1, age_ = -1;
    uint32_t lastTick_ = 0;
    bool hasTick_ = false;
    float anchor_ = 700;
    ShipNativeStatus releaseStatus_ = SHIP_NATIVE_UNSUPPORTED;
};

} // namespace hat_physics
