#pragma once
// Host falso do contrato gráfico V1 (HOST-SLIM-002 A1) para os testes de provider da fatia BC.
// Cópia idêntica em cada mod. Implementa as regras do graphics-contract.md que os providers usam:
// acquire só no init e fora de despacho, prefixo '<mod-id>/', época de publish, BYTES com capacidade,
// is_requested por assinatura, consumo do effect só por TRANSFORM OK, limb_transform só pos/rot,
// e unload (hooks e objetos removidos; handle bloqueado devolve INVALID_ARGUMENT).
#include "contract_client.h"
#include "oot_render.h"
#include "oot_world.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#define CHECK(x)                                                                                                       \
    do {                                                                                                               \
        if (!(x)) {                                                                                                    \
            std::fprintf(stderr, "falhou: %s (%s:%d)\n", #x, __FILE__, __LINE__);                                      \
            std::exit(1);                                                                                              \
        }                                                                                                              \
    } while (0)

namespace fake {

class Host;
inline Host*& Current() {
    static Host* host = nullptr;
    return host;
}

struct Mod {
    std::string id;
    ShipNativeRuntime runtime{};
    bool initializing = false;
    bool unloaded = false;
    uint64_t owner = 0;
    bool released = false;
    unsigned acquireCalls = 0;
};

struct HookEntry {
    uint64_t handle = 0;
    Mod* mod = nullptr;
    std::string point;
    uint32_t version = 0, minimum = 0, mode = 0, phase = 0;
    int32_t priority = 0;
    ShipNativeHookFn callback = nullptr;
    void* user = nullptr;
    uint64_t order = 0;
};

struct Resource {
    uint64_t handle = 0;
    Mod* owner = nullptr;
    std::string name;
    ShipOotSnapshotDescV1 desc{};
    std::vector<uint8_t> bytes;
    uint32_t published = 0;
    uint64_t revision = 0, epoch = 0;
    bool has = false;
};

struct Subscription {
    uint64_t handle = 0;
    Mod* owner = nullptr;
    std::string name;
};

struct Draw {
    std::string path;
    uint8_t layer = 0;
    int depth = 0;
};

struct PrimColor {
    uint8_t layer = 0;
    uint8_t m = 0, l = 0, r = 0, g = 0, b = 0, a = 0;
    int depth = 0;
};

struct RenderOp {
    enum class Kind { PrimColor, Draw } kind = Kind::Draw;
    uint8_t layer = 0;
    PrimColor color{};
    std::string path;
    int depth = 0;
};

class Host {
  public:
    Host() {
        Current() = this;
        frame.size = sizeof(frame);
        frame.frame = 1;
        frame.delta_seconds = 0.05f;
        frame.scene_id = 0x51;
        environment = { sizeof(ShipOotEnvironmentV1), &EnvRead, &EnvResident };
        snapshots = { sizeof(ShipOotSnapshotsV1), &SnapAcquire,   &SnapRelease,  &SnapDeclare,
                      &SnapRemove,                 &SnapPublish,   &SnapSubscribe, &SnapUnsubscribe,
                      &SnapRequested,              &SnapInfo,      &SnapRead };
        world = { sizeof(ShipOotWorldV1), &WorldFloor, &WorldLine, &WorldWall, &WorldWater };
        render = {};
        render.size = sizeof(render);
        render.draw_display_list = &RenderDraw;
        render.matrix_push = &RenderPush;
        render.matrix_pop = &RenderPop;
        render.matrix_translate = &RenderTranslate;
        render.matrix_scale = &RenderScale;
        render.matrix_rotate_zyx = &RenderRotateZyx;
        render.matrix_translate_new = &RenderTranslate;
        render.matrix_rotate_axis = &RenderRotateAxis;
        render.interpolation_begin = &RenderInterpolationBegin;
        render.interpolation_end = &RenderInterpolationEnd;
        renderV4 = {};
        renderV4.size = sizeof(renderV4);
        renderV4.draw_display_list = render.draw_display_list;
        renderV4.matrix_push = render.matrix_push;
        renderV4.matrix_pop = render.matrix_pop;
        renderV4.matrix_translate = render.matrix_translate;
        renderV4.matrix_scale = render.matrix_scale;
        renderV4.matrix_rotate_zyx = render.matrix_rotate_zyx;
        renderV4.matrix_translate_new = render.matrix_translate_new;
        renderV4.matrix_rotate_axis = render.matrix_rotate_axis;
        renderV4.interpolation_begin = render.interpolation_begin;
        renderV4.interpolation_end = render.interpolation_end;
        renderV4.emit_prim_color = &RenderEmitPrimColor;
        floor = [](float x, float, float z, ShipOotWorldHitV1& hit) {
            hit.hit = 1;
            hit.pos[0] = x;
            hit.pos[1] = 0;
            hit.pos[2] = z;
            hit.normal[1] = 1;
            hit.bg_id = 50;
            return true;
        };
    }
    ~Host() {
        if (Current() == this)
            Current() = nullptr;
    }

    Mod& AddMod(const std::string& id) {
        mods.push_back(std::make_unique<Mod>());
        Mod& mod = *mods.back();
        mod.id = id;
        mod.runtime.size = sizeof(ShipNativeRuntime);
        mod.runtime.abi_major = SHIP_NATIVE_ABI_MAJOR;
        mod.runtime.abi_minor = SHIP_NATIVE_ABI_MINOR;
        mod.runtime.context = &mod;
        mod.runtime.get_service = &GetService;
        mod.runtime.register_hook = &RegisterHook;
        mod.runtime.unregister_hook = &UnregisterHook;
        mod.runtime.resolve_symbol = &ResolveSymbol;
        return mod;
    }

    // Executa `init` com o mod no estado de init do provider (único momento em que acquire vale).
    template <class F> ShipNativeStatus Init(Mod& mod, F&& init) {
        mod.initializing = true;
        const ShipNativeStatus status = init(&mod.runtime);
        mod.initializing = false;
        return status;
    }

    // Unload: remove hooks e objetos do dono antes do shutdown; o handle fica bloqueado.
    void Unload(Mod& mod) {
        mod.unloaded = true;
        hooks.erase(std::remove_if(hooks.begin(), hooks.end(), [&](const HookEntry& h) { return h.mod == &mod; }),
                    hooks.end());
        RemoveOwned(mod);
    }

    void ChangeScene() {
        ++epoch;
        frame.frame = 1;
        for (auto& r : resources)
            r.has = false;
    }

    // oot.play.update, OBSERVE AFTER, por prioridade (maior antes; empate pela ordem de registro).
    void Tick(void* play = PlayState()) {
        ShipOotPlayHookV1 payload{ sizeof(payload), play };
        Dispatch(LINKSPAN_OOT_HOOK_PLAY_UPDATE, &payload, sizeof(payload));
        frame.frame += 1;
    }

    // Devolve true quando o host executaria o caminho vanilla.
    bool Effect(ShipOotEffectHookV1& payload) {
        Dispatch(LINKSPAN_OOT_HOOK_EFFECT, &payload, sizeof(payload));
        const bool consumable = payload.kind == LINKSPAN_OOT_EFFECT_FRAGMENT ||
                                payload.kind == LINKSPAN_OOT_EFFECT_BUSH_CUT ||
                                payload.kind == LINKSPAN_OOT_EFFECT_TREE_LEAF ||
                                payload.kind == LINKSPAN_OOT_EFFECT_RIPPLE || payload.kind == LINKSPAN_OOT_EFFECT_SPLASH;
        if (consumable && payload.consumed)
            return false;
        ++vanillaRuns;
        return true;
    }

    void LimbTransform(ShipOotLimbTransformHookV1& payload) {
        Dispatch(LINKSPAN_OOT_HOOK_LIMB_TRANSFORM, &payload, sizeof(payload));
    }

    void WorldDraw(uint32_t layer, void* play = PlayState()) {
        ShipOotWorldDrawHookV1 payload{};
        payload.size = sizeof(payload);
        payload.layer = layer;
        payload.play_state = play;
        payload.scene_epoch = epoch;
        payload.frame = frame.frame;
        const bool previousScope = inDrawScope;
        inDrawScope = true;
        Dispatch(LINKSPAN_OOT_HOOK_WORLD_DRAW, &payload, sizeof(payload));
        inDrawScope = previousScope;
    }

    static void* PlayState() {
        static int play = 0;
        return &play;
    }

    // Publica como outro mod (emissor falso) dentro do mesmo tick.
    const Resource* FindResource(const std::string& name) const {
        for (const auto& r : resources)
            if (r.name == name)
                return &r;
        return nullptr;
    }

    std::size_t HookCount(const Mod& mod, const char* point = nullptr) const {
        std::size_t n = 0;
        for (const auto& h : hooks)
            if (h.mod == &mod && (!point || h.point == point))
                ++n;
        return n;
    }
    const HookEntry* FindHook(const Mod& mod, const char* point) const {
        for (const auto& h : hooks)
            if (h.mod == &mod && h.point == point)
                return &h;
        return nullptr;
    }

    // Estado público para os testes.
    ShipOotEnvironmentFrameV1 frame{};
    uint64_t epoch = 1;
    uint64_t envEpoch = 0; // != 0: época que o environment devolve (simula leitura antiga)
    bool gameplay = true;
    bool hasEnvironment = true, hasSnapshots = true, hasWorld = true, hasRender = true, hasRenderV4 = true;
    bool inDrawScope = false;
    std::function<bool(const ShipOotDisplayListRefV1&)> resident = [](const ShipOotDisplayListRefV1&) { return true; };
    std::function<bool(float, float, float, ShipOotWorldHitV1&)> floor;
    std::function<bool(const float*, const float*, uint32_t, ShipOotWorldHitV1&)> line;
    std::function<bool(const float*, const float*, float, float, ShipOotWorldHitV1&)> wall;
    std::function<bool(float, float, float&)> water;
    std::map<std::string, uintptr_t> symbols;
    std::vector<std::string> graphNames; // entradas/bindings do grafo ativo
    std::vector<Draw> draws;
    std::vector<PrimColor> primColors;
    std::vector<RenderOp> renderOps;
    std::function<ShipNativeStatus(uint8_t, uint8_t, uint8_t, uint8_t, uint8_t, uint8_t, uint8_t)> onEmitPrimColor;
    int matrixDepth = 0, interpolationDepth = 0;
    unsigned vanillaRuns = 0, dispatching = 0, residentChecks = 0, publishFailures = 0;
    std::vector<std::string> trace; // ordem de execução de hooks de tick (por id de mod)

    std::vector<std::unique_ptr<Mod>> mods;
    std::vector<HookEntry> hooks, pending;
    std::vector<Resource> resources;
    std::vector<Subscription> subscriptions;
    ShipOotEnvironmentV1 environment{};
    ShipOotSnapshotsV1 snapshots{};
    ShipOotWorldV1 world{};
    ShipOotRenderV3 render{};
    ShipOotRenderV4 renderV4{};
    uint64_t nextHandle = 0x1000, nextOrder = 0, nextRevision = 0;

  private:
    static Host& H() {
        return *Current();
    }
    static Mod* ModOf(const ShipNativeRuntime* runtime) {
        if (!runtime)
            return nullptr;
        for (auto& m : H().mods)
            if (&m->runtime == runtime)
                return m.get();
        return nullptr;
    }
    static Mod* ModOf(void* context) {
        for (auto& m : H().mods)
            if (m.get() == context)
                return m.get();
        return nullptr;
    }
    static Mod* Owner(uint64_t handle) {
        if (!handle)
            return nullptr;
        for (auto& m : H().mods)
            if (m->owner == handle && !m->unloaded && !m->released)
                return m.get();
        return nullptr;
    }
    void RemoveOwned(Mod& mod) {
        resources.erase(
            std::remove_if(resources.begin(), resources.end(), [&](const Resource& r) { return r.owner == &mod; }),
            resources.end());
        subscriptions.erase(std::remove_if(subscriptions.begin(), subscriptions.end(),
                                           [&](const Subscription& s) { return s.owner == &mod; }),
                            subscriptions.end());
    }

    void Dispatch(const char* point, void* payload, uint32_t size) {
        std::vector<HookEntry> list;
        for (const auto& h : hooks)
            if (h.point == point && size >= h.minimum)
                list.push_back(h);
        std::stable_sort(list.begin(), list.end(), [](const HookEntry& a, const HookEntry& b) {
            return a.priority != b.priority ? a.priority > b.priority : a.order < b.order;
        });
        ++dispatching;
        auto call = [&](const HookEntry& h, uint32_t mode, uint32_t phase) {
            ShipNativeHookCall c{};
            c.size = sizeof(c);
            c.mode = mode;
            c.phase = phase;
            c.payload_size = size;
            c.payload = payload;
            c.point = point;
            c.point_version = h.version;
            if (std::string(point) == LINKSPAN_OOT_HOOK_PLAY_UPDATE)
                trace.push_back(h.mod->id);
            return h.callback(h.user, &c);
        };
        for (const auto& h : list)
            if (h.mode == SHIP_NATIVE_HOOK_OBSERVE && h.phase == SHIP_NATIVE_HOOK_BEFORE)
                call(h, h.mode, h.phase);
        for (const auto& h : list) {
            if (h.mode != SHIP_NATIVE_HOOK_TRANSFORM)
                continue;
            std::vector<uint8_t> before(static_cast<uint8_t*>(payload), static_cast<uint8_t*>(payload) + size);
            const ShipNativeStatus status = call(h, h.mode, SHIP_NATIVE_HOOK_BEFORE);
            if (status != SHIP_NATIVE_OK) {
                std::memcpy(payload, before.data(), size);
                continue;
            }
            CommitTransform(point, payload, before.data());
        }
        for (const auto& h : list)
            if (h.mode == SHIP_NATIVE_HOOK_OBSERVE && h.phase == SHIP_NATIVE_HOOK_AFTER)
                call(h, h.mode, h.phase);
        --dispatching;
        if (!dispatching) {
            for (auto& h : pending)
                hooks.push_back(h);
            pending.clear();
        }
    }

    // Só os campos que o contrato permite mudar sobrevivem a um TRANSFORM OK.
    static void CommitTransform(const char* point, void* payload, const uint8_t* before) {
        const std::string p = point;
        if (p == LINKSPAN_OOT_HOOK_EFFECT) {
            auto* now = static_cast<ShipOotEffectHookV1*>(payload);
            ShipOotEffectHookV1 old;
            std::memcpy(&old, before, sizeof(old));
            const uint32_t consumed = old.consumed ? 1u : (now->consumed ? 1u : 0u);
            *now = old;
            now->consumed = consumed;
        } else if (p == LINKSPAN_OOT_HOOK_LIMB_TRANSFORM) {
            auto* now = static_cast<ShipOotLimbTransformHookV1*>(payload);
            ShipOotLimbTransformHookV1 old;
            std::memcpy(&old, before, sizeof(old));
            float pos[3]{ now->pos[0], now->pos[1], now->pos[2] };
            int16_t rot[3]{ now->rot[0], now->rot[1], now->rot[2] };
            *now = old;
            if (linkspan_contract::Finite3(pos)) {
                std::memcpy(now->pos, pos, sizeof(pos));
                std::memcpy(now->rot, rot, sizeof(rot));
            }
        }
    }

    static const void* SHIP_NATIVE_CALL GetService(void*, const char* name, uint32_t version, uint32_t minimum) {
        Host& h = H();
        const std::string n = name ? name : "";
        if (n == LINKSPAN_OOT_ENVIRONMENT_SERVICE && version == 1 && h.hasEnvironment &&
            minimum <= sizeof(h.environment))
            return &h.environment;
        if (n == LINKSPAN_OOT_SNAPSHOTS_SERVICE && version == 1 && h.hasSnapshots && minimum <= sizeof(h.snapshots))
            return &h.snapshots;
        if (n == LINKSPAN_OOT_WORLD_SERVICE && version == LINKSPAN_OOT_WORLD_VERSION && h.hasWorld &&
            minimum <= sizeof(h.world))
            return &h.world;
        if (n == LINKSPAN_OOT_RENDER_SERVICE && version == LINKSPAN_OOT_RENDER_VERSION_3 && h.hasRender &&
            minimum <= sizeof(h.render))
            return &h.render;
        if (n == LINKSPAN_OOT_RENDER_SERVICE && version == LINKSPAN_OOT_RENDER_VERSION_4 && h.hasRender &&
            h.hasRenderV4 && minimum <= sizeof(h.renderV4))
            return &h.renderV4;
        return nullptr;
    }

    static ShipNativeStatus SHIP_NATIVE_CALL RegisterHook(void* context, const ShipNativeHookSpec* spec,
                                                          uint64_t* handle) {
        Mod* mod = ModOf(context);
        if (!mod || mod->unloaded || !spec || !spec->point || !spec->callback || !handle)
            return SHIP_NATIVE_INVALID_ARGUMENT;
        const std::string p = spec->point;
        uint32_t modes = 0, version = 0, payload = 0;
        if (p == LINKSPAN_OOT_HOOK_PLAY_UPDATE) {
            modes = SHIP_NATIVE_HOOK_OBSERVE | SHIP_NATIVE_HOOK_REPLACE;
            version = LINKSPAN_OOT_HOOKS_VERSION;
            payload = sizeof(ShipOotPlayHookV1);
        } else if (p == LINKSPAN_OOT_HOOK_EFFECT) {
            modes = SHIP_NATIVE_HOOK_OBSERVE | SHIP_NATIVE_HOOK_TRANSFORM;
            version = LINKSPAN_OOT_HOOK_EFFECT_VERSION;
            payload = sizeof(ShipOotEffectHookV1);
        } else if (p == LINKSPAN_OOT_HOOK_LIMB_TRANSFORM) {
            modes = SHIP_NATIVE_HOOK_OBSERVE | SHIP_NATIVE_HOOK_TRANSFORM;
            version = LINKSPAN_OOT_HOOK_LIMB_TRANSFORM_VERSION;
            payload = sizeof(ShipOotLimbTransformHookV1);
        } else if (p == LINKSPAN_OOT_HOOK_WORLD_DRAW) {
            modes = SHIP_NATIVE_HOOK_OBSERVE;
            version = LINKSPAN_OOT_HOOK_WORLD_DRAW_VERSION;
            payload = sizeof(ShipOotWorldDrawHookV1);
        } else {
            return SHIP_NATIVE_UNSUPPORTED;
        }
        if (spec->version != version || !(modes & spec->mode) || spec->minimum_payload_size > payload)
            return SHIP_NATIVE_UNSUPPORTED;
        HookEntry entry;
        entry.handle = ++H().nextHandle;
        entry.mod = mod;
        entry.point = p;
        entry.version = spec->version;
        entry.minimum = spec->minimum_payload_size;
        entry.mode = spec->mode;
        entry.phase = spec->phase;
        entry.priority = spec->priority;
        entry.callback = spec->callback;
        entry.user = spec->user;
        entry.order = ++H().nextOrder;
        (H().dispatching ? H().pending : H().hooks).push_back(entry);
        *handle = entry.handle;
        return SHIP_NATIVE_OK;
    }
    static ShipNativeStatus SHIP_NATIVE_CALL UnregisterHook(void* context, uint64_t handle) {
        auto& list = H().hooks;
        const auto it = std::find_if(list.begin(), list.end(),
                                     [&](const HookEntry& h) { return h.handle == handle && h.mod == context; });
        if (it == list.end())
            return SHIP_NATIVE_INVALID_ARGUMENT;
        list.erase(it);
        return SHIP_NATIVE_OK;
    }
    static ShipNativeStatus SHIP_NATIVE_CALL ResolveSymbol(void*, const char* name, uintptr_t* address) {
        if (!address)
            return SHIP_NATIVE_INVALID_ARGUMENT;
        *address = 0;
        const auto it = H().symbols.find(name ? name : "");
        if (it == H().symbols.end())
            return SHIP_NATIVE_UNSUPPORTED;
        *address = it->second;
        return SHIP_NATIVE_OK;
    }

    // linkspan.oot.environment
    static ShipNativeStatus SHIP_NATIVE_CALL EnvRead(void*, ShipOotEnvironmentFrameV1* out) {
        if (!out || out->size < sizeof(*out))
            return SHIP_NATIVE_INVALID_ARGUMENT;
        if (!H().gameplay)
            return SHIP_NATIVE_UNSUPPORTED;
        *out = H().frame;
        out->scene_epoch = H().envEpoch ? H().envEpoch : H().epoch;
        return SHIP_NATIVE_OK;
    }
    static ShipNativeStatus SHIP_NATIVE_CALL EnvResident(void*, const ShipOotDisplayListRefV1* ref,
                                                         uint32_t* resident) {
        if (!ref || !resident)
            return SHIP_NATIVE_INVALID_ARGUMENT;
        ++H().residentChecks;
        *resident = ref->scene_epoch == H().epoch && ref->object_slot >= 0 && H().resident(*ref) ? 1u : 0u;
        return SHIP_NATIVE_OK;
    }

    // linkspan.oot.snapshots
    static ShipNativeStatus SHIP_NATIVE_CALL SnapAcquire(const ShipNativeRuntime* runtime, uint64_t* owner) {
        Mod* mod = ModOf(runtime);
        if (!owner)
            return SHIP_NATIVE_INVALID_ARGUMENT;
        *owner = 0;
        if (!mod || mod->unloaded)
            return SHIP_NATIVE_INVALID_ARGUMENT;
        ++mod->acquireCalls;
        if (H().dispatching || !mod->initializing)
            return SHIP_NATIVE_UNSUPPORTED;
        if (!mod->owner || mod->released) {
            mod->owner = ++H().nextHandle;
            mod->released = false;
        }
        *owner = mod->owner;
        return SHIP_NATIVE_OK;
    }
    static ShipNativeStatus SHIP_NATIVE_CALL SnapRelease(uint64_t handle) {
        Mod* mod = Owner(handle);
        if (!mod)
            return SHIP_NATIVE_INVALID_ARGUMENT;
        H().RemoveOwned(*mod);
        mod->released = true;
        return SHIP_NATIVE_OK;
    }
    static ShipNativeStatus SHIP_NATIVE_CALL SnapDeclare(uint64_t handle, const char* name,
                                                         const ShipOotSnapshotDescV1* desc, uint64_t* out) {
        Mod* mod = Owner(handle);
        if (!mod || !name || !desc || !out || desc->size < sizeof(*desc))
            return SHIP_NATIVE_INVALID_ARGUMENT;
        const std::string n = name;
        if (n.size() + 1 > LINKSPAN_OOT_GRAPHICS_MAX_NAME || n.rfind(mod->id + "/", 0) != 0 ||
            n.size() == mod->id.size() + 1 || H().FindResource(n))
            return SHIP_NATIVE_INVALID_ARGUMENT;
        if (desc->kind < LINKSPAN_OOT_SNAPSHOT_BYTES || desc->kind > LINKSPAN_OOT_SNAPSHOT_VECTOR3_GRID_F32 ||
            desc->schema_version == 0 || desc->byte_count == 0 || desc->byte_count > LINKSPAN_OOT_SNAPSHOT_MAX_BYTES)
            return SHIP_NATIVE_INVALID_ARGUMENT;
        const uint64_t cells = uint64_t{ desc->width } * desc->height * desc->depth;
        if ((desc->kind == LINKSPAN_OOT_SNAPSHOT_F32_BUFFER && desc->byte_count % 4 != 0) ||
            (desc->kind == LINKSPAN_OOT_SNAPSHOT_RGBA16F_TEXTURE && cells * 8 != desc->byte_count) ||
            (desc->kind == LINKSPAN_OOT_SNAPSHOT_VECTOR3_GRID_F32 && cells * 12 != desc->byte_count))
            return SHIP_NATIVE_INVALID_ARGUMENT;
        Resource r;
        r.handle = ++H().nextHandle;
        r.owner = mod;
        r.name = n;
        r.desc = *desc;
        H().resources.push_back(r);
        *out = r.handle;
        return SHIP_NATIVE_OK;
    }
    static Resource* Owned(uint64_t handle, uint64_t resource) {
        Mod* mod = Owner(handle);
        if (!mod)
            return nullptr;
        for (auto& r : H().resources)
            if (r.handle == resource && r.owner == mod)
                return &r;
        return nullptr;
    }
    static ShipNativeStatus SHIP_NATIVE_CALL SnapRemove(uint64_t handle, uint64_t resource) {
        if (!Owned(handle, resource))
            return SHIP_NATIVE_INVALID_ARGUMENT;
        auto& list = H().resources;
        list.erase(std::remove_if(list.begin(), list.end(), [&](const Resource& r) { return r.handle == resource; }),
                   list.end());
        return SHIP_NATIVE_OK;
    }
    static ShipNativeStatus SHIP_NATIVE_CALL SnapPublish(uint64_t handle, uint64_t resource, const void* bytes,
                                                         uint32_t count, uint64_t epoch) {
        Resource* r = Owned(handle, resource);
        if (!r || (count && !bytes))
            return SHIP_NATIVE_INVALID_ARGUMENT;
        if (epoch != H().epoch) {
            ++H().publishFailures;
            return SHIP_NATIVE_FAILURE;
        }
        if (r->desc.kind == LINKSPAN_OOT_SNAPSHOT_BYTES) {
            if (count > r->desc.byte_count)
                return SHIP_NATIVE_LIMIT;
        } else if (count != r->desc.byte_count) {
            return SHIP_NATIVE_INVALID_ARGUMENT;
        }
        r->bytes.assign(static_cast<const uint8_t*>(bytes), static_cast<const uint8_t*>(bytes) + count);
        r->published = count;
        r->revision = ++H().nextRevision;
        r->epoch = epoch;
        r->has = true;
        return SHIP_NATIVE_OK;
    }
    static ShipNativeStatus SHIP_NATIVE_CALL SnapSubscribe(uint64_t handle, const char* name, uint64_t* out) {
        Mod* mod = Owner(handle);
        if (!mod || !name || !out)
            return SHIP_NATIVE_INVALID_ARGUMENT;
        Subscription s{ ++H().nextHandle, mod, name };
        H().subscriptions.push_back(s);
        *out = s.handle;
        return SHIP_NATIVE_OK;
    }
    static Subscription* OwnedSubscription(uint64_t handle, uint64_t subscription) {
        Mod* mod = Owner(handle);
        if (!mod)
            return nullptr;
        for (auto& s : H().subscriptions)
            if (s.handle == subscription && s.owner == mod)
                return &s;
        return nullptr;
    }
    static ShipNativeStatus SHIP_NATIVE_CALL SnapUnsubscribe(uint64_t handle, uint64_t subscription) {
        if (!OwnedSubscription(handle, subscription))
            return SHIP_NATIVE_INVALID_ARGUMENT;
        auto& list = H().subscriptions;
        list.erase(std::remove_if(list.begin(), list.end(),
                                  [&](const Subscription& s) { return s.handle == subscription; }),
                   list.end());
        return SHIP_NATIVE_OK;
    }
    static ShipNativeStatus SHIP_NATIVE_CALL SnapRequested(uint64_t handle, uint64_t resource, uint32_t* out) {
        Resource* r = Owned(handle, resource);
        if (!r || !out)
            return SHIP_NATIVE_INVALID_ARGUMENT;
        bool requested = std::find(H().graphNames.begin(), H().graphNames.end(), r->name) != H().graphNames.end();
        for (const auto& s : H().subscriptions)
            requested = requested || s.name == r->name;
        *out = requested ? 1u : 0u;
        return SHIP_NATIVE_OK;
    }
    static ShipNativeStatus SHIP_NATIVE_CALL SnapInfo(uint64_t handle, uint64_t subscription,
                                                      ShipOotSnapshotInfoV1* out) {
        Subscription* s = OwnedSubscription(handle, subscription);
        if (!s || !out || out->size < sizeof(*out))
            return SHIP_NATIVE_INVALID_ARGUMENT;
        const Resource* r = H().FindResource(s->name);
        if (!r || !r->has)
            return SHIP_NATIVE_UNSUPPORTED;
        out->desc = r->desc;
        if (r->desc.kind == LINKSPAN_OOT_SNAPSHOT_BYTES)
            out->desc.byte_count = r->published;
        out->revision = r->revision;
        out->scene_epoch = r->epoch;
        return SHIP_NATIVE_OK;
    }
    static ShipNativeStatus SHIP_NATIVE_CALL SnapRead(uint64_t handle, uint64_t subscription, uint64_t revision,
                                                      void* output, uint32_t capacity, uint32_t* required) {
        Subscription* s = OwnedSubscription(handle, subscription);
        if (!s || !required)
            return SHIP_NATIVE_INVALID_ARGUMENT;
        const Resource* r = H().FindResource(s->name);
        if (!r || !r->has)
            return SHIP_NATIVE_UNSUPPORTED;
        if (revision != 0 && revision != r->revision)
            return SHIP_NATIVE_FAILURE;
        *required = r->published;
        if (!output || capacity == 0)
            return SHIP_NATIVE_OK;
        if (capacity < r->published)
            return SHIP_NATIVE_LIMIT;
        if (r->published)
            std::memcpy(output, r->bytes.data(), r->published);
        return SHIP_NATIVE_OK;
    }

    // linkspan.oot.world
    static ShipNativeStatus SHIP_NATIVE_CALL WorldFloor(float x, float y, float z, ShipOotWorldHitV1* hit) {
        if (!hit)
            return SHIP_NATIVE_INVALID_ARGUMENT;
        const uint32_t size = hit->size;
        *hit = {};
        hit->size = size;
        if (H().floor)
            H().floor(x, y, z, *hit);
        return SHIP_NATIVE_OK;
    }
    static ShipNativeStatus SHIP_NATIVE_CALL WorldLine(const float* from, const float* to, uint32_t surfaces,
                                                       ShipOotWorldHitV1* hit) {
        if (!hit || !from || !to)
            return SHIP_NATIVE_INVALID_ARGUMENT;
        const uint32_t size = hit->size;
        *hit = {};
        hit->size = size;
        if (H().line)
            H().line(from, to, surfaces, *hit);
        return SHIP_NATIVE_OK;
    }
    static ShipNativeStatus SHIP_NATIVE_CALL WorldWall(const float* from, const float* to, float radius, float height,
                                                       ShipOotWorldHitV1* hit) {
        if (!hit || !from || !to)
            return SHIP_NATIVE_INVALID_ARGUMENT;
        const uint32_t size = hit->size;
        *hit = {};
        hit->size = size;
        std::memcpy(hit->pos, to, sizeof(hit->pos));
        if (H().wall)
            H().wall(from, to, radius, height, *hit);
        return SHIP_NATIVE_OK;
    }
    static ShipNativeStatus SHIP_NATIVE_CALL WorldWater(float x, float z, float* y) {
        if (!y)
            return SHIP_NATIVE_INVALID_ARGUMENT;
        return H().water && H().water(x, z, *y) ? SHIP_NATIVE_OK : SHIP_NATIVE_FAILURE;
    }

    // linkspan.oot.render V3/V4 (só o que os mods da BC usam)
    static ShipNativeStatus SHIP_NATIVE_CALL RenderDraw(void*, const char* path, uint8_t layer) {
        const std::string p = path ? path : "";
        H().draws.push_back({ p, layer, H().matrixDepth });
        H().renderOps.push_back({ RenderOp::Kind::Draw, layer, {}, p, H().matrixDepth });
        return SHIP_NATIVE_OK;
    }
    static ShipNativeStatus SHIP_NATIVE_CALL RenderEmitPrimColor(uint8_t layer, uint8_t m, uint8_t l, uint8_t r,
                                                                 uint8_t g, uint8_t b, uint8_t a) {
        if (!H().inDrawScope)
            return SHIP_NATIVE_UNSUPPORTED;
        if (layer != LINKSPAN_OOT_RENDER_OPAQUE && layer != LINKSPAN_OOT_RENDER_TRANSLUCENT)
            return SHIP_NATIVE_INVALID_ARGUMENT;
        if (H().onEmitPrimColor) {
            const ShipNativeStatus status = H().onEmitPrimColor(layer, m, l, r, g, b, a);
            if (status != SHIP_NATIVE_OK)
                return status;
        }
        const PrimColor color{ layer, m, l, r, g, b, a, H().matrixDepth };
        H().primColors.push_back(color);
        H().renderOps.push_back({ RenderOp::Kind::PrimColor, layer, color, {}, H().matrixDepth });
        return SHIP_NATIVE_OK;
    }
    static ShipNativeStatus SHIP_NATIVE_CALL RenderPush() {
        ++H().matrixDepth;
        return SHIP_NATIVE_OK;
    }
    static ShipNativeStatus SHIP_NATIVE_CALL RenderPop() {
        --H().matrixDepth;
        return SHIP_NATIVE_OK;
    }
    static ShipNativeStatus SHIP_NATIVE_CALL RenderTranslate(float x, float y, float z) {
        return std::isfinite(x) && std::isfinite(y) && std::isfinite(z) ? SHIP_NATIVE_OK
                                                                         : SHIP_NATIVE_INVALID_ARGUMENT;
    }
    static ShipNativeStatus SHIP_NATIVE_CALL RenderScale(float x, float y, float z) {
        return RenderTranslate(x, y, z);
    }
    static ShipNativeStatus SHIP_NATIVE_CALL RenderRotateZyx(int16_t, int16_t, int16_t) {
        return SHIP_NATIVE_OK;
    }
    static ShipNativeStatus SHIP_NATIVE_CALL RenderRotateAxis(float radians, float x, float y, float z) {
        return std::isfinite(radians) && RenderTranslate(x, y, z) == SHIP_NATIVE_OK ? SHIP_NATIVE_OK
                                                                                    : SHIP_NATIVE_INVALID_ARGUMENT;
    }
    static ShipNativeStatus SHIP_NATIVE_CALL RenderInterpolationBegin(const void*, int32_t) {
        ++H().interpolationDepth;
        return SHIP_NATIVE_OK;
    }
    static ShipNativeStatus SHIP_NATIVE_CALL RenderInterpolationEnd() {
        --H().interpolationDepth;
        return SHIP_NATIVE_OK;
    }
};

// Emissor/leitor falso registrado como outro mod, com callback por std::function.
struct Probe {
    std::function<void()> onTick;
    static ShipNativeStatus SHIP_NATIVE_CALL Callback(void* user, const ShipNativeHookCall*) {
        auto* self = static_cast<Probe*>(user);
        if (self->onTick)
            self->onTick();
        return SHIP_NATIVE_OK;
    }
};

inline ShipOotEffectHookV1 Effect(uint32_t kind) {
    ShipOotEffectHookV1 e{};
    e.size = sizeof(e);
    e.kind = kind;
    e.play_state = Host::PlayState();
    return e;
}

} // namespace fake
