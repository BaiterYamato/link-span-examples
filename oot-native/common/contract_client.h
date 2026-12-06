#pragma once
// Cliente mínimo do contrato gráfico V1 (HOST-SLIM-002 A1, graphics-contract.md).
// Cópia idêntica em cada mod da fatia BC; não depende de headers do jogo.
#include <shiplua/native/ship_native_abi.h>

#include "oot_graphics_hooks.h"
#include "oot_graphics_services.h"
#include "oot_hooks.h"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

namespace linkspan_contract {

// Tabela de serviço com versão e tamanho conferidos; ausente ou menor = nullptr (tratar como UNSUPPORTED).
template <class T> const T* Service(const ShipNativeRuntime* runtime, const char* name, uint32_t version) {
    if (!runtime || !runtime->get_service)
        return nullptr;
    const auto* table = static_cast<const T*>(runtime->get_service(runtime->context, name, version, sizeof(T)));
    return table && table->size >= sizeof(T) ? table : nullptr;
}

// Payload de hook com tamanho mínimo conferido.
template <class T> T* Payload(const ShipNativeHookCall* call) {
    if (!call || !call->payload || call->payload_size < sizeof(T))
        return nullptr;
    auto* payload = static_cast<T*>(call->payload);
    return payload->size >= sizeof(T) ? payload : nullptr;
}

class Hooks {
  public:
    ShipNativeStatus Add(const ShipNativeRuntime* runtime, const char* point, uint32_t version, uint32_t minimum,
                         uint32_t mode, uint32_t phase, int32_t priority, ShipNativeHookFn callback, void* user) {
        if (!runtime || !runtime->register_hook)
            return SHIP_NATIVE_UNSUPPORTED;
        if (count_ == handles_.size())
            return SHIP_NATIVE_LIMIT;
        ShipNativeHookSpec spec{};
        spec.size = sizeof(spec);
        spec.point = point;
        spec.version = version;
        spec.minimum_payload_size = minimum;
        spec.mode = mode;
        spec.phase = phase;
        spec.priority = priority;
        spec.callback = callback;
        spec.user = user;
        uint64_t handle = 0;
        const ShipNativeStatus status = runtime->register_hook(runtime->context, &spec, &handle);
        if (status == SHIP_NATIVE_OK)
            handles_[count_++] = handle;
        return status;
    }
    std::size_t Count() const {
        return count_;
    }

  private:
    std::array<uint64_t, 8> handles_{};
    std::size_t count_ = 0;
};

// Tick por faixa: OBSERVE, AFTER, em oot.play.update (graphics-contract.md, "Ordem de tick").
inline ShipNativeStatus AddTick(Hooks& hooks, const ShipNativeRuntime* runtime, int32_t band, ShipNativeHookFn callback,
                                void* user) {
    return hooks.Add(runtime, LINKSPAN_OOT_HOOK_PLAY_UPDATE, LINKSPAN_OOT_HOOKS_VERSION, sizeof(ShipOotPlayHookV1),
                     SHIP_NATIVE_HOOK_OBSERVE, SHIP_NATIVE_HOOK_AFTER, band, callback, user);
}

// Dono de snapshots: acquire só no init; nomes '<mod-id>/<recurso>'.
class Snapshots {
  public:
    bool Acquire(const ShipNativeRuntime* runtime) {
        table_ = Service<ShipOotSnapshotsV1>(runtime, LINKSPAN_OOT_SNAPSHOTS_SERVICE,
                                             LINKSPAN_OOT_GRAPHICS_SERVICE_VERSION);
        owner_ = 0;
        return table_ && table_->acquire && table_->acquire(runtime, &owner_) == SHIP_NATIVE_OK && owner_ != 0;
    }
    bool Ready() const {
        return table_ && owner_ != 0;
    }
    uint64_t Declare(const char* name, uint32_t kind, uint32_t width, uint32_t height, uint32_t depth,
                     uint32_t byteCount, const float* minimum = nullptr, const float* maximum = nullptr) {
        if (!Ready())
            return 0;
        ShipOotSnapshotDescV1 desc{};
        desc.size = sizeof(desc);
        desc.kind = kind;
        desc.schema_version = 1;
        desc.width = width;
        desc.height = height;
        desc.depth = depth;
        desc.byte_count = byteCount;
        for (int i = 0; i < 3; ++i) {
            desc.minimum[i] = minimum ? minimum[i] : 0.0f;
            desc.maximum[i] = maximum ? maximum[i] : 0.0f;
        }
        uint64_t resource = 0;
        return table_->declare_resource(owner_, name, &desc, &resource) == SHIP_NATIVE_OK ? resource : 0;
    }
    ShipNativeStatus Publish(uint64_t resource, const void* bytes, uint32_t count, uint64_t epoch) const {
        return Ready() && resource ? table_->publish(owner_, resource, bytes, count, epoch) : SHIP_NATIVE_UNSUPPORTED;
    }
    uint64_t Subscribe(const char* name) {
        uint64_t subscription = 0;
        return Ready() && table_->subscribe(owner_, name, &subscription) == SHIP_NATIVE_OK ? subscription : 0;
    }
    bool Requested(uint64_t resource) const {
        uint32_t requested = 0;
        return Ready() && resource && table_->is_requested(owner_, resource, &requested) == SHIP_NATIVE_OK &&
               requested != 0;
    }
    // Uma revisão coerente: info e read com a mesma revisão. UNSUPPORTED = sem recurso ou sem snapshot.
    ShipNativeStatus Read(uint64_t subscription, std::vector<uint8_t>& bytes, ShipOotSnapshotInfoV1& info) const {
        bytes.clear();
        info = {};
        info.size = sizeof(info);
        info.desc.size = sizeof(info.desc);
        if (!Ready() || !subscription)
            return SHIP_NATIVE_UNSUPPORTED;
        ShipNativeStatus status = table_->info(owner_, subscription, &info);
        if (status != SHIP_NATIVE_OK)
            return status;
        bytes.resize(info.desc.byte_count);
        uint32_t required = 0;
        status = table_->read(owner_, subscription, info.revision, bytes.empty() ? nullptr : bytes.data(),
                              static_cast<uint32_t>(bytes.size()), &required);
        if (status != SHIP_NATIVE_OK) {
            bytes.clear();
            return status;
        }
        bytes.resize(required);
        return SHIP_NATIVE_OK;
    }
    // No shutdown o host já bloqueou o dono e devolve INVALID_ARGUMENT sem efeito; o status fica para teste.
    ShipNativeStatus Release() {
        ShipNativeStatus status = SHIP_NATIVE_UNSUPPORTED;
        if (Ready())
            status = table_->release(owner_);
        owner_ = 0;
        table_ = nullptr;
        return status;
    }

  private:
    const ShipOotSnapshotsV1* table_ = nullptr;
    uint64_t owner_ = 0;
};

inline bool ReadFrame(const ShipOotEnvironmentV1* environment, void* play, ShipOotEnvironmentFrameV1& frame) {
    frame = {};
    frame.size = sizeof(frame);
    return environment && environment->read && environment->read(play, &frame) == SHIP_NATIVE_OK &&
           frame.scene_epoch != 0;
}

inline bool Finite3(const float* v) {
    return v && std::isfinite(v[0]) && std::isfinite(v[1]) && std::isfinite(v[2]);
}

// Leitura do snapshot de clima do world-weather (b6, 64 bytes, schema 1): vento nos bytes 32..63.
inline constexpr const char* WeatherSnapshotName = "linkspan.world_weather/weather";
inline constexpr uint32_t WeatherSnapshotBytes = 64;

// Registro de toque na água (graphics-contract.md, convenção mod→mod), 16 bytes.
struct WaterTouchV1 {
    float x, y, z;
    int16_t radius, radius_max;
};
static_assert(sizeof(WaterTouchV1) == 16, "water_touches usa registros de 16 bytes");

} // namespace linkspan_contract
