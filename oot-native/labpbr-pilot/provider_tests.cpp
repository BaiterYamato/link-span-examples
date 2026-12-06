#include "labpbr_core.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <vector>

#define CHECK(expr)                                                                                  \
    do {                                                                                             \
        if (!(expr)) {                                                                               \
            std::fprintf(stderr, "FALHOU: %s (linha %d)\n", #expr, __LINE__);                        \
            std::exit(1);                                                                            \
        }                                                                                            \
    } while (0)

extern "C" const ShipNativeDescriptor* SHIP_NATIVE_CALL ShipNative_Query();

namespace {

constexpr uint32_t kAllMaterialFlags =
    LINKSPAN_OOT_MATERIAL_CLAMP_U | LINKSPAN_OOT_MATERIAL_CLAMP_V | LINKSPAN_OOT_MATERIAL_ALPHA_CUTOUT;

struct FakeMaterialsHost {
    bool provide_service = true;
    uint32_t service_size_override = 0;
    bool acquire_window_open = true;
    uint64_t next_handle = 1;
    std::set<uint64_t> owners;

    struct Entry {
        uint64_t owner = 0;
        std::string texture;
        int32_t scene = LINKSPAN_OOT_MATERIAL_ANY_SCENE;
        uint32_t width = 0;
        uint32_t height = 0;
        uint32_t flags_mask = 0;
        uint32_t flags_value = 0;
        std::string normal_map;
        std::string specular_map;
    };
    std::map<uint64_t, Entry> materials;
    std::map<std::string, std::vector<uint8_t>> vfs_files;

    struct RegFn {
        ShipNativeFunction fn = nullptr;
        void* user = nullptr;
    };
    std::map<std::string, RegFn> functions;

    ShipOotMaterialsV1 table{};
    ShipNativeRuntime runtime{};

    static FakeMaterialsHost* active;

    void Setup() {
        active = this;
        table = {};
        table.size = service_size_override ? service_size_override : sizeof(ShipOotMaterialsV1);
        table.acquire = &Acquire;
        table.release = &Release;
        table.register_material = &RegisterMaterial;
        table.unregister_material = &UnregisterMaterial;

        runtime = {};
        runtime.size = sizeof(ShipNativeRuntime);
        runtime.abi_major = SHIP_NATIVE_ABI_MAJOR;
        runtime.abi_minor = 4u;
        runtime.context = this;
        runtime.register_function = &RegisterFunction;
        runtime.get_service = &GetService;
    }

    static bool Intersect(const Entry& a, const Entry& b) {
        const auto scene_hit = [](int32_t x, int32_t y) {
            return x == LINKSPAN_OOT_MATERIAL_ANY_SCENE || y == LINKSPAN_OOT_MATERIAL_ANY_SCENE || x == y;
        };
        const auto dim_hit = [](uint32_t x, uint32_t y) { return !x || !y || x == y; };
        return a.texture == b.texture && scene_hit(a.scene, b.scene) && dim_hit(a.width, b.width) &&
               dim_hit(a.height, b.height) && ((a.flags_mask & b.flags_mask) & (a.flags_value ^ b.flags_value)) == 0;
    }

    uint64_t Resolve(int32_t scene, std::string_view texture, uint32_t width, uint32_t height, uint32_t flags) const {
        for (const auto& [id, m] : materials) {
            if (m.texture == texture && (m.scene == LINKSPAN_OOT_MATERIAL_ANY_SCENE || m.scene == scene) &&
                (!m.width || m.width == width) && (!m.height || m.height == height) &&
                (flags & m.flags_mask) == m.flags_value) {
                return id;
            }
        }
        return 0;
    }

    bool LoadMaterialPair(uint64_t id, std::vector<uint8_t>& normal_png, std::vector<uint8_t>& specular_png) const {
        auto it = materials.find(id);
        if (it == materials.end())
            return false;
        auto fn = vfs_files.find(it->second.normal_map);
        auto fs = vfs_files.find(it->second.specular_map);
        if (fn == vfs_files.end() || fs == vfs_files.end() || fn->second.empty() || fs->second.empty())
            return false;
        normal_png = fn->second;
        specular_png = fs->second;
        return true;
    }

    void SimulateHostUnload(uint64_t owner) {
        for (auto it = materials.begin(); it != materials.end();) {
            if (it->second.owner == owner)
                it = materials.erase(it);
            else
                ++it;
        }
        owners.erase(owner);
    }

    static ShipNativeStatus SHIP_NATIVE_CALL WriteString(void* w, const char* bytes, uint32_t len) {
        static_cast<std::string*>(w)->assign(bytes, len);
        return SHIP_NATIVE_OK;
    }

    std::string Call(const std::string& fn_name, const std::string& arg) {
        auto it = functions.find(fn_name);
        CHECK(it != functions.end());
        std::string out;
        CHECK(it->second.fn(it->second.user, arg.data(), static_cast<uint32_t>(arg.size()), &WriteString, &out) ==
              SHIP_NATIVE_OK);
        return out;
    }

    static ShipNativeStatus SHIP_NATIVE_CALL RegisterFunction(void* ctx, const char* name, ShipNativeFunction fn,
                                                              void* user) {
        static_cast<FakeMaterialsHost*>(ctx)->functions[name] = { fn, user };
        return SHIP_NATIVE_OK;
    }

    static const void* SHIP_NATIVE_CALL GetService(void* ctx, const char* name, uint32_t version, uint32_t) {
        auto* h = static_cast<FakeMaterialsHost*>(ctx);
        if (version == LINKSPAN_OOT_GRAPHICS_SERVICE_VERSION && std::strcmp(name, LINKSPAN_OOT_MATERIALS_SERVICE) == 0 &&
            h->provide_service) {
            return &h->table;
        }
        return nullptr;
    }

    static ShipNativeStatus SHIP_NATIVE_CALL Acquire(const ShipNativeRuntime* rt, uint64_t* owner) {
        auto* h = active;
        if (!rt || !owner || rt->context != h)
            return SHIP_NATIVE_INVALID_ARGUMENT;
        if (!h->acquire_window_open)
            return SHIP_NATIVE_UNSUPPORTED;
        const uint64_t id = h->next_handle++;
        h->owners.insert(id);
        *owner = id;
        return SHIP_NATIVE_OK;
    }

    static ShipNativeStatus SHIP_NATIVE_CALL Release(uint64_t owner) {
        auto* h = active;
        if (!h->owners.count(owner))
            return SHIP_NATIVE_INVALID_ARGUMENT;
        h->SimulateHostUnload(owner);
        return SHIP_NATIVE_OK;
    }

    static ShipNativeStatus SHIP_NATIVE_CALL RegisterMaterial(uint64_t owner, const ShipOotMaterialV1* mat,
                                                              uint64_t* handle) {
        auto* h = active;
        if (!h->owners.count(owner) || !handle || !mat || mat->size < sizeof(ShipOotMaterialV1) ||
            !mat->texture_path || !mat->texture_path[0] || std::strncmp(mat->texture_path, "__OTR__", 7) == 0 ||
            mat->scene_id < LINKSPAN_OOT_MATERIAL_ANY_SCENE || (mat->flags_mask & ~kAllMaterialFlags) ||
            (mat->flags_value & ~mat->flags_mask)) {
            return SHIP_NATIVE_INVALID_ARGUMENT;
        }
        *handle = 0;
        Entry entry{};
        entry.owner = owner;
        entry.texture = mat->texture_path;
        entry.scene = mat->scene_id;
        entry.width = mat->width;
        entry.height = mat->height;
        entry.flags_mask = mat->flags_mask;
        entry.flags_value = mat->flags_value;
        entry.normal_map = mat->normal_map_path ? mat->normal_map_path : "";
        entry.specular_map = mat->specular_map_path ? mat->specular_map_path : "";

        for (const auto& [id, existing] : h->materials) {
            (void)id;
            if (Intersect(existing, entry))
                return SHIP_NATIVE_INVALID_ARGUMENT;
        }
        const uint64_t id = h->next_handle++;
        h->materials.emplace(id, std::move(entry));
        *handle = id;
        return SHIP_NATIVE_OK;
    }

    static ShipNativeStatus SHIP_NATIVE_CALL UnregisterMaterial(uint64_t owner, uint64_t handle) {
        auto* h = active;
        if (!h->owners.count(owner))
            return SHIP_NATIVE_INVALID_ARGUMENT;
        auto it = h->materials.find(handle);
        if (it == h->materials.end() || it->second.owner != owner)
            return SHIP_NATIVE_INVALID_ARGUMENT;
        h->materials.erase(it);
        return SHIP_NATIVE_OK;
    }
};

FakeMaterialsHost* FakeMaterialsHost::active = nullptr;

void TestMissingAndAcquireWindow() {
    const ShipNativeDescriptor* desc = ShipNative_Query();
    CHECK(desc && desc->abi_major == SHIP_NATIVE_ABI_MAJOR && desc->abi_minor == 4u);

    {
        FakeMaterialsHost host;
        host.provide_service = false;
        host.Setup();
        void* instance = nullptr;
        CHECK(desc->init(&host.runtime, &instance) == SHIP_NATIVE_UNSUPPORTED);
        CHECK(instance == nullptr);
    }
    {
        FakeMaterialsHost host;
        host.service_size_override = 16u;
        host.Setup();
        void* instance = nullptr;
        CHECK(desc->init(&host.runtime, &instance) == SHIP_NATIVE_UNSUPPORTED);
        CHECK(instance == nullptr);
    }
    {
        FakeMaterialsHost host;
        host.acquire_window_open = false;
        host.Setup();
        void* instance = nullptr;
        CHECK(desc->init(&host.runtime, &instance) == SHIP_NATIVE_UNSUPPORTED);
        CHECK(instance == nullptr);
    }
}

void TestKokiriCatalogFlagsAndVfsMaps() {
    FakeMaterialsHost host;
    host.Setup();

    host.vfs_files["mod/linkspan.labpbr_pilot/materials/kokiri-floor_n.png"] = { 0x89, 'P', 'N', 'G', 1 };
    host.vfs_files["mod/linkspan.labpbr_pilot/materials/kokiri-floor_s.png"] = { 0x89, 'P', 'N', 'G', 2 };
    host.vfs_files["mod/linkspan.labpbr_pilot/materials/kokiri-stone_n.png"] = { 0x89, 'P', 'N', 'G', 3 };

    const ShipNativeDescriptor* desc = ShipNative_Query();
    void* instance = nullptr;
    CHECK(desc->init(&host.runtime, &instance) == SHIP_NATIVE_OK);
    CHECK(host.materials.size() == 4u);
    CHECK(host.Call("status", "").find("registered=4/4 conflicts=0") != std::string::npos);

    for (const auto& [id, m] : host.materials) {
        (void)id;
        CHECK(LabPbrKokiri::ValidModVfsPath(m.normal_map));
        CHECK(LabPbrKokiri::ValidModVfsPath(m.specular_map));
    }

    const uint64_t floor_id = host.Resolve(85, "scenes/shared/spot04_scene/spot04_sceneTex_010618", 32, 32, 0u);
    CHECK(floor_id != 0);
    CHECK(host.Resolve(85, "scenes/shared/spot04_scene/spot04_sceneTex_010618", 32, 32,
                       LINKSPAN_OOT_MATERIAL_CLAMP_U) == floor_id);
    CHECK(host.Resolve(85, "scenes/shared/spot04_scene/spot04_sceneTex_010618", 32, 32,
                       LINKSPAN_OOT_MATERIAL_CLAMP_V) == 0);
    CHECK(host.Resolve(85, "scenes/shared/spot04_scene/spot04_sceneTex_010618", 32, 32,
                       LINKSPAN_OOT_MATERIAL_ALPHA_CUTOUT) == 0);
    CHECK(host.Resolve(85, "scenes/shared/spot04_scene/spot04_sceneTex_010618", 16, 32, 0u) == 0);

    const uint64_t stone_id = host.Resolve(85, "scenes/shared/spot04_scene/spot04_room_0Tex_00C708", 32, 16, 0u);
    CHECK(stone_id != 0);

    const uint32_t cutout_v = LINKSPAN_OOT_MATERIAL_CLAMP_V | LINKSPAN_OOT_MATERIAL_ALPHA_CUTOUT;
    const uint64_t wood_id = host.Resolve(85, "scenes/shared/spot04_scene/spot04_room_0Tex_00D508", 16, 32, cutout_v);
    CHECK(wood_id != 0);
    CHECK(host.Resolve(85, "scenes/shared/spot04_scene/spot04_room_0Tex_00D508", 16, 32,
                       cutout_v | LINKSPAN_OOT_MATERIAL_CLAMP_U) == wood_id);
    CHECK(host.Resolve(85, "scenes/shared/spot04_scene/spot04_room_0Tex_00D508", 16, 32,
                       LINKSPAN_OOT_MATERIAL_CLAMP_V) == 0);

    const uint64_t veg_id = host.Resolve(85, "scenes/shared/spot04_scene/spot04_room_0Tex_010D08", 32, 64, cutout_v);
    CHECK(veg_id != 0);
    CHECK(host.Resolve(85, "scenes/shared/spot04_scene/spot04_room_0Tex_010D08", 32, 64, 0u) == 0);

    std::vector<uint8_t> n_png, s_png;
    CHECK(host.LoadMaterialPair(floor_id, n_png, s_png) && n_png.size() == 5u && s_png.size() == 5u);
    CHECK(!host.LoadMaterialPair(stone_id, n_png, s_png));
    CHECK(!host.LoadMaterialPair(veg_id, n_png, s_png));

    CHECK(host.Call("disable", "").find("enabled=0 registered=0/4") != std::string::npos);
    CHECK(host.materials.empty());
    CHECK(host.Resolve(85, "scenes/shared/spot04_scene/spot04_sceneTex_010618", 32, 32, 0u) == 0);

    CHECK(host.Call("toggle", "").find("enabled=1 registered=4/4") != std::string::npos);
    CHECK(host.materials.size() == 4u);

    desc->shutdown(instance);
    CHECK(host.materials.empty());
    CHECK(host.owners.empty());
}

void TestClampUContractConflictAndHostFirstUnload() {
    FakeMaterialsHost host;
    host.Setup();

    uint64_t other_owner = 0;
    CHECK(FakeMaterialsHost::Acquire(&host.runtime, &other_owner) == SHIP_NATIVE_OK);

    ShipOotMaterialV1 other_floor{};
    other_floor.size = sizeof(other_floor);
    other_floor.texture_path = "scenes/shared/spot04_scene/spot04_sceneTex_010618";
    other_floor.scene_id = 85;
    other_floor.width = 32;
    other_floor.height = 32;
    other_floor.flags_mask = LINKSPAN_OOT_MATERIAL_CLAMP_U;
    other_floor.flags_value = LINKSPAN_OOT_MATERIAL_CLAMP_U;
    uint64_t other_handle = 0;
    CHECK(FakeMaterialsHost::RegisterMaterial(other_owner, &other_floor, &other_handle) == SHIP_NATIVE_OK);

    CHECK(host.Resolve(85, other_floor.texture_path, 32, 32, LINKSPAN_OOT_MATERIAL_CLAMP_U) == other_handle);
    CHECK(host.Resolve(85, other_floor.texture_path, 32, 32, 0u) == 0);

    LabPbrKokiri::KokiriMaterialsSession session;
    CHECK(session.Init(&host.runtime) == SHIP_NATIVE_OK);
    CHECK(session.RegisteredCount() == 3u);
    CHECK(session.ConflictCount() == 1u);
    CHECK(host.materials.count(other_handle) == 1u);

    host.SimulateHostUnload(session.OwnerHandle());
    CHECK(host.materials.size() == 1u && host.materials.count(other_handle) == 1u);
    session.Shutdown();
    CHECK(session.OwnerHandle() == 0 && !session.Enabled());
    CHECK(host.materials.size() == 1u && host.materials.count(other_handle) == 1u);

    CHECK(FakeMaterialsHost::Release(other_owner) == SHIP_NATIVE_OK);
    CHECK(host.materials.empty());
}

void TestEnableRetriesAfterAllConflicts() {
    FakeMaterialsHost host;
    host.Setup();
    uint64_t other_owner = 0;
    CHECK(FakeMaterialsHost::Acquire(&host.runtime, &other_owner) == SHIP_NATIVE_OK);
    for (const auto& spec : LabPbrKokiri::kKokiriSurfaces) {
        LabPbrKokiri::BuiltMaterial material;
        CHECK(LabPbrKokiri::BuildMaterialDescriptor(spec, LabPbrKokiri::kModVfsPrefix, material));
        uint64_t handle = 0;
        CHECK(FakeMaterialsHost::RegisterMaterial(other_owner, &material.desc, &handle) == SHIP_NATIVE_OK);
    }

    const auto* descriptor = ShipNative_Query();
    void* instance = nullptr;
    CHECK(descriptor->init(&host.runtime, &instance) == SHIP_NATIVE_OK);
    CHECK(host.Call("status", "").starts_with("enabled=0 registered=0/4 conflicts=4"));
    CHECK(host.Call("enable", "").starts_with("enabled=0 registered=0/4 conflicts=4"));
    CHECK(host.materials.size() == 4u);
    for (const auto& [handle, material] : host.materials) {
        (void)handle;
        CHECK(material.owner == other_owner);
    }

    CHECK(FakeMaterialsHost::Release(other_owner) == SHIP_NATIVE_OK);
    CHECK(host.Call("enable", "").starts_with("enabled=1 registered=4/4 conflicts=0"));
    CHECK(host.materials.size() == 4u);
    CHECK(host.Call("enable", "").starts_with("enabled=1 registered=4/4 conflicts=0"));
    descriptor->shutdown(instance);
    CHECK(host.materials.empty() && host.owners.empty());
}

} // namespace

int main() {
    TestMissingAndAcquireWindow();
    TestKokiriCatalogFlagsAndVfsMaps();
    TestClampUContractConflictAndHostFirstUnload();
    TestEnableRetriesAfterAllConflicts();
    std::printf("labpbr_pilot_provider_tests: PASS (4 cenarios)\n");
    return 0;
}
