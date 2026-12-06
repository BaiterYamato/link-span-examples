#include "water_core.h"

#include <algorithm>
#include <stdexcept>

namespace water_ripple {

using namespace linkspan_contract;

namespace {
constexpr int StepsPerTick = 3;     // 20 Hz de jogo, passo fixo de 1/60 s
constexpr int QuietTicks = 20 * 12; // sem eventos por 12 s: o campo já decaiu
constexpr float PlaneTolerance = 2.0f;
constexpr float Strength = 1.0f;
constexpr float SearchRadius = 384.0f; // WaterRipple.cpp, NearbyWater
constexpr float ProbeSpacing = 96.0f;
} // namespace

ShipNativeStatus Provider::Init(const ShipNativeRuntime* runtime) {
    environment_ = Service<ShipOotEnvironmentV1>(runtime, LINKSPAN_OOT_ENVIRONMENT_SERVICE,
                                                 LINKSPAN_OOT_GRAPHICS_SERVICE_VERSION);
    world_ = Service<ShipOotWorldV1>(runtime, LINKSPAN_OOT_WORLD_SERVICE, LINKSPAN_OOT_WORLD_VERSION);
    if (!environment_ || !world_ || !world_->water_surface || !snapshots_.Acquire(runtime))
        return SHIP_NATIVE_UNSUPPORTED;
    // Solver de águas rasas (padrão do host desde 12/11), 128×128, passo 1/60 s.
    config_.side = Side;
    config_.solver = water::Solver::ShallowWater;
    ripple_ = snapshots_.Declare(RippleSnapshotName, LINKSPAN_OOT_SNAPSHOT_F32_BUFFER, 8, 1, 1, sizeof(Frame));
    fieldResource_ = snapshots_.Declare(FieldSnapshotName, LINKSPAN_OOT_SNAPSHOT_RGBA16F_TEXTURE, Side, Side, 1,
                                        FieldBytes);
    touches_ = snapshots_.Subscribe(LeafTouchesName); // sem emissor: UNSUPPORTED e nenhum toque
    if (!ripple_ || !fieldResource_)
        return SHIP_NATIVE_FAILURE;
    // Anéis e respingos seguem no vanilla: o mod só observa (graphics-contract.md, Hooks).
    if (hooks_.Add(runtime, LINKSPAN_OOT_HOOK_EFFECT, LINKSPAN_OOT_HOOK_EFFECT_VERSION, sizeof(ShipOotEffectHookV1),
                   SHIP_NATIVE_HOOK_OBSERVE, SHIP_NATIVE_HOOK_AFTER, 0, &OnEffect, this) != SHIP_NATIVE_OK ||
        AddTick(hooks_, runtime, LINKSPAN_OOT_TICK_PRIORITY_WATER, &OnTick, this) != SHIP_NATIVE_OK)
        return SHIP_NATIVE_FAILURE;
    return SHIP_NATIVE_OK;
}

void Provider::Shutdown() {
    releaseStatus_ = snapshots_.Release();
    environment_ = nullptr;
    world_ = nullptr;
    Drop();
}

bool Provider::Wanted() const {
    return snapshots_.Requested(ripple_) || snapshots_.Requested(fieldResource_);
}

void Provider::Drop() {
    field_.reset();
    packed_.clear();
    current_ = {};
    hasPlane_ = false;
    quiet_ = QuietTicks;
    neutralPending_ = true;
}

bool Provider::Prepare(float y, float focusX, float focusZ) {
    if (!field_) {
        try {
            field_ = std::make_unique<water::Field>(config_);
        } catch (const std::invalid_argument&) {
            return false;
        }
        packed_.assign(std::size_t{ Side } * Side * 4, 0);
    }
    if (!hasPlane_ || std::fabs(y - planeY_) > PlaneTolerance) {
        field_->Reset();
        planeY_ = y;
        hasPlane_ = true;
    }
    field_->Follow(focusX, focusZ);
    quiet_ = 0;
    return true;
}

void Provider::Ripple(const float* pos, int16_t radius, int16_t radiusMax, float focusX, float focusZ) {
    if (!Finite3(pos) || !Prepare(pos[1], focusX, focusZ))
        return;
    const float size = static_cast<float>(std::max(radius, radiusMax));
    if (field_->Inject(pos[0], pos[2], std::clamp(size * 0.06f, 20.0f, 64.0f),
                       -std::clamp(40.0f + size * 0.12f, 40.0f, 160.0f)))
        ++injections_;
}

void Provider::Splash(const float* pos, int16_t scale, float focusX, float focusZ) {
    if (!Finite3(pos) || !Prepare(pos[1], focusX, focusZ))
        return;
    const float size = static_cast<float>(std::max<int16_t>(scale, 0));
    if (field_->Inject(pos[0], pos[2], std::clamp(24.0f + size * 0.05f, 24.0f, 80.0f),
                       -std::clamp(120.0f + size * 0.1f, 120.0f, 220.0f)))
        ++injections_;
}

// Golpe que cruza o plano dentro da água: um impulso por varrida (InjectMeleeWater, com o segmento do evento).
void Provider::Sweep(const float* from, const float* to) {
    if (!field_ || !hasPlane_ || !Finite3(from) || !Finite3(to))
        return;
    const float dy = to[1] - from[1];
    float t = 0.5f;
    if (std::fabs(dy) > 0.0001f) {
        t = (planeY_ - from[1]) / dy;
        if (t < 0.0f || t > 1.0f)
            return;
    } else if (std::fabs(from[1] - planeY_) > PlaneTolerance) {
        return;
    }
    const float x = from[0] + t * (to[0] - from[0]);
    const float z = from[2] + t * (to[2] - from[2]);
    float surface = planeY_;
    if (world_->water_surface(x, z, &surface) != SHIP_NATIVE_OK || std::fabs(surface - planeY_) > PlaneTolerance)
        return;
    if (field_->Inject(x, z, 24.0f, -120.0f)) {
        quiet_ = 0;
        ++injections_;
    }
}

// O V1 não expõe waterboxes nem esteiras: procura a superfície mais próxima do Link por sondas de
// water_surface numa grade 5×5 (±192) e deixa a corrente de fundo em zero.
bool Provider::NearbyWater(const ShipOotEnvironmentFrameV1& frame, float* focus) {
    const float* player = frame.player_position;
    if (!Finite3(player))
        return false;
    float best = SearchRadius * SearchRadius;
    bool found = false;
    for (int gz = -2; gz <= 2; ++gz)
        for (int gx = -2; gx <= 2; ++gx) {
            const float x = player[0] + gx * ProbeSpacing, z = player[2] + gz * ProbeSpacing;
            float y = 0;
            if (world_->water_surface(x, z, &y) != SHIP_NATIVE_OK || !std::isfinite(y) ||
                std::fabs(player[1] - y) > SearchRadius)
                continue;
            const float distance = (x - player[0]) * (x - player[0]) + (z - player[2]) * (z - player[2]);
            if (distance >= best && found)
                continue;
            best = distance;
            focus[0] = x;
            focus[1] = y;
            focus[2] = z;
            found = true;
        }
    return found;
}

// Toques do tick, publicados pelos emissores na faixa CONSUMERS (graphics-contract.md, water_touches).
void Provider::ReadTouches(float focusX, float focusZ) {
    ShipOotSnapshotInfoV1 info;
    if (snapshots_.Read(touches_, touchBytes_, info) != SHIP_NATIVE_OK || info.desc.schema_version != 1 ||
        touchBytes_.size() % sizeof(WaterTouchV1) != 0)
        return;
    for (std::size_t offset = 0; offset < touchBytes_.size(); offset += sizeof(WaterTouchV1)) {
        WaterTouchV1 touch;
        std::memcpy(&touch, touchBytes_.data() + offset, sizeof(touch));
        const float pos[3]{ touch.x, touch.y, touch.z };
        Ripple(pos, touch.radius, touch.radius_max, focusX, focusZ);
    }
}

bool Provider::PublishNeutral(uint64_t epoch) {
    if (!neutralPending_)
        return true;
    current_ = {};
    // Mesmo sem campo local, uma revisão neutra substitui a última textura do pack.
    std::vector<uint16_t> zeros(FieldBytes / sizeof(uint16_t), 0);
    const auto b5 = snapshots_.Publish(ripple_, &current_, sizeof(current_), epoch);
    const auto t4 = snapshots_.Publish(fieldResource_, zeros.data(), FieldBytes, epoch);
    neutralPending_ = b5 != SHIP_NATIVE_OK || t4 != SHIP_NATIVE_OK;
    return !neutralPending_;
}

void Provider::Publish(bool active, uint64_t epoch) {
    if (!field_)
        return;
    const auto uv = field_->WorldToUV();
    current_.worldToUV = { uv[0], uv[1], uv[2], uv[3] };
    current_.info = { planeY_, Strength, 1.0f / Side, active ? 2.0f : 0.0f };
    if (active)
        field_->PackTextureRGBA16FlowXZ(packed_);
    else
        std::fill(packed_.begin(), packed_.end(), uint16_t{ 0 });
    // Época antiga: FAILURE nos dois recursos, revisões anteriores preservadas; o tick seguinte republica.
    snapshots_.Publish(ripple_, &current_, sizeof(current_), epoch);
    snapshots_.Publish(fieldResource_, packed_.data(), FieldBytes, epoch);
}

ShipNativeStatus SHIP_NATIVE_CALL Provider::OnEffect(void* user, const ShipNativeHookCall* call) {
    auto& self = *static_cast<Provider*>(user);
    const auto* effect = Payload<ShipOotEffectHookV1>(call);
    if (!effect || !self.Wanted())
        return SHIP_NATIVE_OK;
    ShipOotEnvironmentFrameV1 frame;
    if (!ReadFrame(self.environment_, effect->play_state, frame) || !Finite3(frame.player_position))
        return SHIP_NATIVE_OK;
    if (frame.scene_epoch != self.session_) {
        self.Drop();
        self.session_ = frame.scene_epoch;
    }
    if (!self.PublishNeutral(frame.scene_epoch))
        return SHIP_NATIVE_OK;
    const float x = frame.player_position[0], z = frame.player_position[2];
    const auto& water = effect->event.water;
    switch (effect->kind) {
        case LINKSPAN_OOT_EFFECT_RIPPLE:
            self.Ripple(water.position, water.radius, water.radius_max, x, z);
            break;
        case LINKSPAN_OOT_EFFECT_SPLASH:
            self.Splash(water.position, water.scale, x, z);
            break;
        case LINKSPAN_OOT_EFFECT_SWORD_SWEEP:
            if (self.field_) self.field_->Follow(x, z);
            self.Sweep(effect->event.sword_sweep.from, effect->event.sword_sweep.to);
            break;
        default:
            break;
    }
    return SHIP_NATIVE_OK;
}

ShipNativeStatus SHIP_NATIVE_CALL Provider::OnTick(void* user, const ShipNativeHookCall* call) {
    auto& self = *static_cast<Provider*>(user);
    const auto* play = Payload<ShipOotPlayHookV1>(call);
    ShipOotEnvironmentFrameV1 frame;
    // Sem pack que declare o b5/t4: sem grade nem simulação.
    if (!self.Wanted() || !play || !ReadFrame(self.environment_, play->play_state, frame)) {
        self.Drop();
        return SHIP_NATIVE_OK;
    }
    if (frame.scene_epoch != self.session_) {
        self.Drop();
        self.session_ = frame.scene_epoch;
    }
    if (!self.PublishNeutral(frame.scene_epoch))
        return SHIP_NATIVE_OK;
    if (frame.paused)
        return SHIP_NATIVE_OK;
    float focus[3]{};
    if (!self.NearbyWater(frame, focus)) {
        // Suspende sem apagar o campo; não repete upload de zeros a cada tick.
        if (self.field_ && self.Active())
            self.Publish(false, frame.scene_epoch);
        return SHIP_NATIVE_OK;
    }
    if (!self.field_ || !self.hasPlane_ || std::fabs(focus[1] - self.planeY_) > PlaneTolerance) {
        if (!self.Prepare(focus[1], frame.player_position[0], frame.player_position[2]))
            return SHIP_NATIVE_OK;
        self.quiet_ = QuietTicks; // Prepare não representa um evento neste caminho.
    }
    self.field_->Follow(frame.player_position[0], frame.player_position[2]);
    self.ReadTouches(frame.player_position[0], frame.player_position[2]);
    self.field_->SetBackgroundCurrent({});
    if (self.quiet_ >= QuietTicks) {
        if (self.Active())
            self.Publish(false, frame.scene_epoch);
        return SHIP_NATIVE_OK;
    }
    for (int i = 0; i < StepsPerTick; ++i)
        self.field_->Step();
    if (++self.quiet_ >= QuietTicks) {
        self.field_->Reset();
        self.Publish(false, frame.scene_epoch);
    } else {
        self.Publish(true, frame.scene_epoch);
    }
    return SHIP_NATIVE_OK;
}

} // namespace water_ripple
