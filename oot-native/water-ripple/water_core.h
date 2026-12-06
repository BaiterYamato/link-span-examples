#pragma once
#include "contract_client.h"
#include "oot_world.h"
#include "water_ripple_field.h"

#include <memory>

namespace water_ripple {

inline constexpr const char* ModId = "linkspan.water_ripple";
// b5 LinkSpanWaterRipple (2 float4: worldToUV, info) e t4 LinkSpanWaterRippleField (RGBA16F 128×128).
inline constexpr const char* RippleSnapshotName = "linkspan.water_ripple/ripple";
inline constexpr const char* FieldSnapshotName = "linkspan.water_ripple/field";
// Emissor V1 (fatia B): id real do detached-leaves.
inline constexpr const char* LeafTouchesName = "linkspan.detached_leaves/water_touches";
inline constexpr unsigned Side = 128;
inline constexpr uint32_t FieldBytes = Side * Side * 4 * sizeof(uint16_t);

struct Frame {
    std::array<float, 4> worldToUV{}; // uv = worldXZ * xy + zw
    std::array<float, 4> info{};      // planeY, força, 1/Side, inativo (0) / fluxo XZ (2)
};
static_assert(sizeof(Frame) == LINKSPAN_OOT_GRAPH_CB_WATER_RIPPLE_VECTORS * 16, "b5 tem 2 float4");

class Provider {
  public:
    ShipNativeStatus Init(const ShipNativeRuntime* runtime);
    void Shutdown();

    const Frame& Current() const {
        return current_;
    }
    bool Active() const {
        return current_.info[3] != 0.0f;
    }
    bool HasField() const {
        return field_ != nullptr;
    }
    unsigned Injections() const {
        return injections_;
    }
    ShipNativeStatus ReleaseStatus() const {
        return releaseStatus_;
    }

  private:
    static ShipNativeStatus SHIP_NATIVE_CALL OnEffect(void* user, const ShipNativeHookCall* call);
    static ShipNativeStatus SHIP_NATIVE_CALL OnTick(void* user, const ShipNativeHookCall* call);
    bool Wanted() const;
    bool Prepare(float y, float focusX, float focusZ);
    void Drop();
    void Ripple(const float* pos, int16_t radius, int16_t radiusMax, float focusX, float focusZ);
    void Splash(const float* pos, int16_t scale, float focusX, float focusZ);
    void Sweep(const float* from, const float* to);
    bool NearbyWater(const ShipOotEnvironmentFrameV1& frame, float* focus);
    void ReadTouches(float focusX, float focusZ);
    bool PublishNeutral(uint64_t epoch);
    void Publish(bool active, uint64_t epoch);

    const ShipOotEnvironmentV1* environment_ = nullptr;
    const ShipOotWorldV1* world_ = nullptr;
    linkspan_contract::Snapshots snapshots_;
    linkspan_contract::Hooks hooks_;
    uint64_t ripple_ = 0, fieldResource_ = 0, touches_ = 0;
    std::unique_ptr<water::Field> field_;
    std::vector<uint16_t> packed_;
    std::vector<uint8_t> touchBytes_;
    Frame current_{};
    water::Config config_{};
    float planeY_ = 0.0f;
    bool hasPlane_ = false;
    bool neutralPending_ = true;
    int quiet_ = 0;
    uint64_t session_ = 0;
    unsigned injections_ = 0;
    ShipNativeStatus releaseStatus_ = SHIP_NATIVE_UNSUPPORTED;
};

} // namespace water_ripple
