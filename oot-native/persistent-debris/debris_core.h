#pragma once
#include "contract_client.h"
#include "oot_render.h"
#include "oot_world.h"
#include "rigid_debris.h"

namespace persistent_debris {

inline constexpr const char* ModId = "linkspan.persistent_debris";

// IDs de soh/include/tables/object_table.h e caminhos OTR das listas emitidas pelo host.
// Pontas e caules de arbusto ficam fora da lista positiva.
inline constexpr int16_t ObjectGameplayFieldKeep = 0x0002;
inline constexpr int16_t ObjectGameplayDangeonKeep = 0x0003;
inline constexpr int16_t ObjectTsubo = 0x012C;
inline constexpr int16_t ObjectBombiwa = 0x0163;
// ResourceMgr_OTRSigCheck exige que o endereço do caminho OTR seja par.
alignas(2) inline constexpr char PotFragmentDL[] = "__OTR__objects/gameplay_dangeon_keep/gPotFragmentDL";
alignas(2) inline constexpr char WoodenBoxFragmentDL[] = "__OTR__objects/gameplay_dangeon_keep/gSmallWoodenBoxFragmentDL";
alignas(2) inline constexpr char TsuboFragmentDL[] = "__OTR__objects/object_tsubo/object_tsubo_DL_001960";
alignas(2) inline constexpr char BombiwaFragmentDL[] = "__OTR__objects/object_bombiwa/object_bombiwa_DL_0009E0";
alignas(2) inline constexpr char FieldFragmentDL[] = "__OTR__objects/gameplay_field_keep/gFieldKakeraDL";
alignas(2) inline constexpr char SilverRockFragmentDL[] = "__OTR__objects/gameplay_field_keep/gSilverRockFragmentsDL";

enum class Material { None, Pot, Wood, Stone };
// Lê no máximo o prefixo e o nome conhecido; um ponteiro de DL binária nunca é tratado como string.
Material Identify(int16_t objectId, const void* displayList, const char** path);

struct Visual {
    const char* path = nullptr; // constante do mod, não o ponteiro do jogo
    ShipOotDisplayListRefV1 ref{};
    int16_t color = -1;
    float scale = 1;
    bool translucent = false;
    int32_t epoch = 0; // filho de interpolação por spawn
};

class Provider {
  public:
    ShipNativeStatus Init(const ShipNativeRuntime* runtime);
    void Shutdown();

    const rigid_debris::Pool& Pool() const {
        return pool_;
    }
    std::size_t Count() const {
        return pool_.Count();
    }

  private:
    static ShipNativeStatus SHIP_NATIVE_CALL OnFragment(void* user, const ShipNativeHookCall* call);
    static ShipNativeStatus SHIP_NATIVE_CALL OnExplosion(void* user, const ShipNativeHookCall* call);
    static ShipNativeStatus SHIP_NATIVE_CALL OnTick(void* user, const ShipNativeHookCall* call);
    static ShipNativeStatus SHIP_NATIVE_CALL OnWorldDraw(void* user, const ShipNativeHookCall* call);
    static bool Floor(void* context, rigid_debris::Vec3 point, rigid_debris::Ground& out);
    static bool Wall(void* context, rigid_debris::Vec3 previous, rigid_debris::Vec3 next, float radius,
                     rigid_debris::Wall& out);
    static bool Water(void* context, rigid_debris::Vec3 point, float& surface);
    void Prepare(const ShipOotEnvironmentFrameV1& frame);
    void Clear();

    const ShipOotEnvironmentV1* environment_ = nullptr;
    const ShipOotWorldV1* world_ = nullptr;
    const ShipOotRenderV4* render_ = nullptr;
    linkspan_contract::Hooks hooks_;
    rigid_debris::Pool pool_;
    std::array<Visual, rigid_debris::Pool::capacity> visuals_{};
    uint64_t session_ = 0;
    int scene_ = -1, room_ = -1;
    int32_t nextEpoch_ = 0;
    uint32_t lastTick_ = 0;
    bool hasTick_ = false, hasPlayer_ = false;
    rigid_debris::Vec3 previousPlayer_{};
    std::array<rigid_debris::Vec3, 16> explosions_{};
    uint32_t explosionTick_ = 0, explosionCount_ = 0;
    bool hasExplosionTick_ = false;
};

} // namespace persistent_debris
