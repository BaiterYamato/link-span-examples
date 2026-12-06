#pragma once
#include "contract_client.h"
#include "leaf_emitter.h"
#include "oot_render.h"
#include "oot_world.h"
#include "wind_field.h"

namespace detached_leaves {

inline constexpr const char* ModId = "linkspan.detached_leaves";
// Convenção mod→mod (graphics-contract.md): BYTES, schema 1, registros de 16 bytes, reescrito a cada tick.
inline constexpr const char* TouchesSnapshotName = "linkspan.detached_leaves/water_touches";
inline constexpr uint32_t TouchesCapacity =
    static_cast<uint32_t>(leaves::Capacity * sizeof(linkspan_contract::WaterTouchV1));
// Ponta de arbusto do gameplay_keep (soh/assets/objects/gameplay_keep/gameplay_keep.h).
inline constexpr const char* LeafDisplayList = "__OTR__objects/gameplay_keep/gCuttableShrubTipDL";
inline constexpr int16_t WoodLeafYellow = 0x18; // WOOD_LEAF_YELLOW (z_en_wood02.h)

class Provider {
  public:
    ShipNativeStatus Init(const ShipNativeRuntime* runtime);
    void Shutdown();

    std::size_t Count() const {
        return pool_.Count();
    }
    const leaves::Pool& Pool() const {
        return pool_;
    }
    ShipNativeStatus ReleaseStatus() const {
        return releaseStatus_;
    }

  private:
    static ShipNativeStatus SHIP_NATIVE_CALL OnEffect(void* user, const ShipNativeHookCall* call);
    static ShipNativeStatus SHIP_NATIVE_CALL OnTick(void* user, const ShipNativeHookCall* call);
    static ShipNativeStatus SHIP_NATIVE_CALL OnWorldDraw(void* user, const ShipNativeHookCall* call);
    static leaves::Surface Sample(void* context, leaves::Vec3 position, float ceiling);
    void Prepare(const ShipOotEnvironmentFrameV1& frame);
    void Reset();
    void PublishTouches(const leaves::Events* events, uint64_t epoch);

    const ShipOotEnvironmentV1* environment_ = nullptr;
    const ShipOotWorldV1* world_ = nullptr;
    const ShipOotRenderV4* render_ = nullptr;
    linkspan_contract::Snapshots snapshots_;
    linkspan_contract::Hooks hooks_;
    uint64_t touches_ = 0, weather_ = 0;
    leaves::Pool pool_;
    leaves::Emitter emitter_;
    uint64_t session_ = 0;
    int scene_ = -1, room_ = -1;
    uint32_t lastTick_ = 0;
    bool initialized_ = false;
    std::vector<uint8_t> weatherBytes_;
    std::array<linkspan_contract::WaterTouchV1, leaves::Capacity> records_{};
    ShipNativeStatus releaseStatus_ = SHIP_NATIVE_UNSUPPORTED;
};

} // namespace detached_leaves
