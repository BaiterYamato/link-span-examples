#pragma once
#include "contract_client.h"
#include "decal_pool.h"
#include "oot_world.h"

namespace impact_decals {

inline constexpr const char* ModId = "linkspan.impact_decals";
inline constexpr const char* DecalsSnapshotName = "linkspan.impact_decals/decals";
// b7 LinkSpanDecals: cabeçalho + 32 marcas × 3 float4 = 97 float4 (graphics-contract.md).
static_assert(decals::ConstantVectors == LINKSPAN_OOT_GRAPH_CB_DECALS_VECTORS, "b7 tem 97 float4");

class Provider {
  public:
    ShipNativeStatus Init(const ShipNativeRuntime* runtime);
    void Shutdown();

    std::size_t Count() const {
        return pool_.Count();
    }
    ShipNativeStatus ReleaseStatus() const {
        return releaseStatus_;
    }

  private:
    static ShipNativeStatus SHIP_NATIVE_CALL OnEffect(void* user, const ShipNativeHookCall* call);
    static ShipNativeStatus SHIP_NATIVE_CALL OnTick(void* user, const ShipNativeHookCall* call);
    bool Prepare(void* play, ShipOotEnvironmentFrameV1& frame);
    void Trace(const float* start, const float* end, decals::Kind kind, float radius);
    void Reset();
    void Publish(uint64_t epoch);

    const ShipOotEnvironmentV1* environment_ = nullptr;
    const ShipOotWorldV1* world_ = nullptr;
    linkspan_contract::Snapshots snapshots_;
    linkspan_contract::Hooks hooks_;
    uint64_t resource_ = 0;
    decals::Pool pool_;
    bool hasTick_ = false;
    uint32_t lastTick_ = 0;
    ShipNativeStatus releaseStatus_ = SHIP_NATIVE_UNSUPPORTED;
};

} // namespace impact_decals
