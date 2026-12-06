#include "hat_core.h"

#include <algorithm>

namespace hat_physics {

using namespace linkspan_contract;

namespace {
constexpr float BinaryToRadians = hat::Pi / 32768.0f;
int16_t ToBinary(float radians) {
    long value = std::lround(radians / BinaryToRadians);
    value = ((value % 65536) + 65536) % 65536;
    return static_cast<int16_t>(static_cast<uint16_t>(value));
}
} // namespace

Mat4 FromHostMtxF(const float* p) {
    Mat4 out;
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c)
            out.m[r][c] = p[c * 4 + r];
    return out;
}

Mat4 Multiply(const Mat4& a, const Mat4& b) {
    Mat4 out;
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c) {
            float sum = 0;
            for (int k = 0; k < 4; ++k)
                sum += a.m[r][k] * b.m[k][c];
            out.m[r][c] = sum;
        }
    return out;
}

Mat4 Translation(float x, float y, float z) {
    Mat4 out;
    for (int i = 0; i < 4; ++i)
        out.m[i][i] = 1;
    out.m[0][3] = x;
    out.m[1][3] = y;
    out.m[2][3] = z;
    return out;
}

Mat4 RotationZYX(const int16_t rot[3]) {
    const float x = rot[0] * BinaryToRadians, y = rot[1] * BinaryToRadians, z = rot[2] * BinaryToRadians;
    Mat4 rx = Translation(0, 0, 0), ry = rx, rz = rx;
    rx.m[1][1] = std::cos(x);
    rx.m[1][2] = -std::sin(x);
    rx.m[2][1] = std::sin(x);
    rx.m[2][2] = std::cos(x);
    ry.m[0][0] = std::cos(y);
    ry.m[0][2] = std::sin(y);
    ry.m[2][0] = -std::sin(y);
    ry.m[2][2] = std::cos(y);
    rz.m[0][0] = std::cos(z);
    rz.m[0][1] = -std::sin(z);
    rz.m[1][0] = std::sin(z);
    rz.m[1][1] = std::cos(z);
    return Multiply(Multiply(rz, ry), rx);
}

Mat4 Rotation(hat::Quat q) {
    Mat4 m = Translation(0, 0, 0);
    m.m[0][0] = 1 - 2 * (q.y * q.y + q.z * q.z);
    m.m[0][1] = 2 * (q.x * q.y - q.z * q.w);
    m.m[0][2] = 2 * (q.x * q.z + q.y * q.w);
    m.m[1][0] = 2 * (q.x * q.y + q.z * q.w);
    m.m[1][1] = 1 - 2 * (q.x * q.x + q.z * q.z);
    m.m[1][2] = 2 * (q.y * q.z - q.x * q.w);
    m.m[2][0] = 2 * (q.x * q.z - q.y * q.w);
    m.m[2][1] = 2 * (q.y * q.z + q.x * q.w);
    m.m[2][2] = 1 - 2 * (q.x * q.x + q.y * q.y);
    return m;
}

hat::Vec3 Point(const Mat4& m, hat::Vec3 p) {
    return { m.m[0][3] + m.m[0][0] * p.x + m.m[0][1] * p.y + m.m[0][2] * p.z,
             m.m[1][3] + m.m[1][0] * p.x + m.m[1][1] * p.y + m.m[1][2] * p.z,
             m.m[2][3] + m.m[2][0] * p.x + m.m[2][1] * p.y + m.m[2][2] * p.z };
}

// Colunas da matriz: remove escala uniforme; rejeita shear e reflexão (HatPhysics.cpp, Orientation).
bool Orientation(const Mat4& mat, hat::Quat& out, float& scale) {
    const auto& m = mat.m;
    hat::Vec3 x{ m[0][0], m[1][0], m[2][0] }, y{ m[0][1], m[1][1], m[2][1] }, z{ m[0][2], m[1][2], m[2][2] };
    const float sx = hat::Length(x), sy = hat::Length(y), sz = hat::Length(z);
    if (!hat::Finite(x) || !hat::Finite(y) || !hat::Finite(z) || !hat::Finite(Point(mat, {})) || sx < 1e-5f ||
        sy < 1e-5f || sz < 1e-5f)
        return false;
    scale = (sx + sy + sz) / 3;
    x = x / sx;
    y = y / sy;
    z = z / sz;
    if (std::abs(sx - scale) > scale * .05f || std::abs(sy - scale) > scale * .05f ||
        std::abs(sz - scale) > scale * .05f || std::abs(hat::Dot(x, y)) > .02f || std::abs(hat::Dot(x, z)) > .02f ||
        std::abs(hat::Dot(y, z)) > .02f || hat::Dot(hat::Cross(x, y), z) < .98f)
        return false;
    const float trace = x.x + y.y + z.z;
    hat::Quat q;
    if (trace > 0) {
        const float s = 2 * std::sqrt(trace + 1);
        q = { s * .25f, (y.z - z.y) / s, (z.x - x.z) / s, (x.y - y.x) / s };
    } else if (x.x > y.y && x.x > z.z) {
        const float s = 2 * std::sqrt(1 + x.x - y.y - z.z);
        q = { (y.z - z.y) / s, s * .25f, (y.x + x.y) / s, (z.x + x.z) / s };
    } else if (y.y > z.z) {
        const float s = 2 * std::sqrt(1 + y.y - x.x - z.z);
        q = { (z.x - x.z) / s, (y.x + x.y) / s, s * .25f, (z.y + y.z) / s };
    } else {
        const float s = 2 * std::sqrt(1 + z.z - x.x - y.y);
        q = { (x.y - y.x) / s, (z.x + x.z) / s, (z.y + y.z) / s, s * .25f };
    }
    out = hat::Unit(q);
    return true;
}

bool ComposeCorrection(const float joint[3], const int16_t rot[3], float anchor, hat::Quat q, float pos[3],
                       int16_t outRot[3]) {
    const Mat4 r = RotationZYX(rot);
    const Mat4 rc = Rotation(hat::Unit(q));
    const Mat4 rr = Multiply(r, rc);
    // pos' = joint + R·(a − Rc·a)
    const hat::Vec3 a{ anchor, 0, 0 };
    const hat::Vec3 rca = Point(rc, a);
    const hat::Vec3 offset = Point(r, a - rca);
    pos[0] = joint[0] + offset.x;
    pos[1] = joint[1] + offset.y;
    pos[2] = joint[2] + offset.z;
    // R' = Rz(a)·Ry(b)·Rx(c): b = asin(−R20), a = atan2(R10, R00), c = atan2(R21, R22).
    const auto& m = rr.m;
    const float sb = std::clamp(-m[2][0], -1.0f, 1.0f);
    const float b = std::asin(sb);
    float az, cx;
    if (std::abs(sb) < 0.9999f) {
        az = std::atan2(m[1][0], m[0][0]);
        cx = std::atan2(m[2][1], m[2][2]);
    } else {
        az = 0; // gimbal: toda a rotação no eixo X
        cx = std::atan2(-m[1][2], m[1][1]);
    }
    if (!std::isfinite(pos[0]) || !std::isfinite(pos[1]) || !std::isfinite(pos[2]) || !std::isfinite(az) ||
        !std::isfinite(b) || !std::isfinite(cx))
        return false;
    outRot[0] = ToBinary(cx);
    outRot[1] = ToBinary(b);
    outRot[2] = ToBinary(az);
    return true;
}

ShipNativeStatus Provider::Init(const ShipNativeRuntime* runtime) {
    environment_ = Service<ShipOotEnvironmentV1>(runtime, LINKSPAN_OOT_ENVIRONMENT_SERVICE,
                                                 LINKSPAN_OOT_GRAPHICS_SERVICE_VERSION);
    world_ = Service<ShipOotWorldV1>(runtime, LINKSPAN_OOT_WORLD_SERVICE, LINKSPAN_OOT_WORLD_VERSION);
    // O payload não traz a idade: catálogo público da ABI 1.4, com host_layout_id do manifesto.
    if (!environment_ || !runtime || !runtime->resolve_symbol ||
        runtime->resolve_symbol(runtime->context, SaveContextSymbol, &saveContext_) != SHIP_NATIVE_OK ||
        !saveContext_ || !snapshots_.Acquire(runtime))
        return SHIP_NATIVE_UNSUPPORTED;
    weather_ = snapshots_.Subscribe(WeatherSnapshotName); // opcional: sem world-weather, vento zero
    if (hooks_.Add(runtime, LINKSPAN_OOT_HOOK_LIMB_TRANSFORM, LINKSPAN_OOT_HOOK_LIMB_TRANSFORM_VERSION,
                   sizeof(ShipOotLimbTransformHookV1), SHIP_NATIVE_HOOK_TRANSFORM, SHIP_NATIVE_HOOK_BEFORE, 0, &OnLimb,
                   this) != SHIP_NATIVE_OK ||
        AddTick(hooks_, runtime, LINKSPAN_OOT_TICK_PRIORITY_CONSUMERS, &OnTick, this) != SHIP_NATIVE_OK)
        return SHIP_NATIVE_FAILURE;
    return SHIP_NATIVE_OK;
}

void Provider::Shutdown() {
    releaseStatus_ = snapshots_.Release();
    environment_ = nullptr;
    world_ = nullptr;
    saveContext_ = 0;
    Forget();
}

bool Provider::Adult() const {
    int32_t age = 0;
    std::memcpy(&age, reinterpret_cast<const void*>(saveContext_ + LinkAgeOffset), sizeof(age));
    return age == 0;
}

void Provider::Forget() {
    chain_.Clear();
    hasTick_ = false;
    haveTorso_ = false;
}

// Faixa CONSUMERS: o vento do tick já foi publicado na faixa WIND.
ShipNativeStatus SHIP_NATIVE_CALL Provider::OnTick(void* user, const ShipNativeHookCall*) {
    auto& self = *static_cast<Provider*>(user);
    ShipOotSnapshotInfoV1 info;
    self.hasWind_ = self.snapshots_.Read(self.weather_, self.weatherBytes_, info) == SHIP_NATIVE_OK &&
                    info.desc.schema_version == 1 && self.weatherBytes_.size() == WeatherSnapshotBytes;
    if (self.hasWind_)
        std::memcpy(&self.wind_, self.weatherBytes_.data() + 32, sizeof(self.wind_));
    else
        self.wind_ = {};
    return SHIP_NATIVE_OK;
}

ShipNativeStatus SHIP_NATIVE_CALL Provider::OnLimb(void* user, const ShipNativeHookCall* call) {
    auto& self = *static_cast<Provider*>(user);
    auto* limb = Payload<ShipOotLimbTransformHookV1>(call);
    // V1 só despacha GAMEPLAY; outros caminhos ficam reservados e são ignorados.
    if (!limb || limb->path != LINKSPAN_OOT_LIMB_PATH_GAMEPLAY)
        return SHIP_NATIVE_OK;
    if (limb->limb == LimbHead) {
        // Pai da cabeça = UPPER: ombros e tronco seguem o tronco, não a rotação da cabeça.
        self.torso_ = FromHostMtxF(limb->parent_matrix);
        self.haveTorso_ = true;
        return SHIP_NATIVE_OK;
    }
    if (limb->limb != LimbHat)
        return SHIP_NATIVE_OK;
    const ShipNativeStatus status = self.Hat(*limb);
    self.haveTorso_ = false;
    return status;
}

// Passo da corrente uma vez por tick e aplicação da correção (HatPhysics_OnLimb + HatPhysics_Apply).
ShipNativeStatus Provider::Hat(ShipOotLimbTransformHookV1& limb) {
    ShipOotEnvironmentFrameV1 frame;
    if (!ReadFrame(environment_, limb.play_state, frame) || !haveTorso_ || !Finite3(limb.pos)) {
        Forget();
        return SHIP_NATIVE_UNSUPPORTED;
    }
    const Mat4 head = FromHostMtxF(limb.parent_matrix);
    const bool adult = Adult();
    const bool paused = frame.paused != 0;
    bool changed = session_ != frame.scene_epoch || scene_ != frame.scene_id || room_ != frame.room_id ||
                   age_ != static_cast<int>(adult);
    if (!paused && (changed || !hasTick_ || frame.frame != lastTick_)) {
        anchor_ = adult ? 700.0f : 500.0f;
        const Mat4 animated = Multiply(Multiply(Multiply(head, Translation(limb.pos[0], limb.pos[1], limb.pos[2])),
                                                RotationZYX(limb.rot)),
                                       Translation(anchor_, 0, 0)); // dobradiça virtual no topo da cabeça
        hat::Input input;
        float scale = 0;
        if (!Orientation(animated, input.root.orientation, scale)) {
            Forget();
            return SHIP_NATIVE_UNSUPPORTED;
        }
        input.root.position = Point(animated, {});
        hat::Config wanted = hat::ForAge(adult);
        const float ratio = scale / .01f;
        wanted.length *= ratio;
        wanted.thickness *= ratio;
        if (changed || std::abs(config_.length - wanted.length) > .001f) {
            config_ = wanted;
            chain_ = hat::Chain(config_);
            changed = true;
        }
        auto local = [&](const Mat4& m, hat::Vec3 p) { return hat::Local(input.root, Point(m, p)); };
        input.colliders.spheres[0] = { local(head, { 350, 0, 0 }), (adult ? 5.5f : 4.3f) * ratio };
        input.colliders.spheres[1] = { local(torso_, { 0, 0, 700 }), (adult ? 4.2f : 3.2f) * ratio };
        input.colliders.spheres[2] = { local(torso_, { 0, 0, -700 }), (adult ? 4.2f : 3.2f) * ratio };
        input.colliders.torso = { local(torso_, { 0, 0, 0 }), local(torso_, { -1000, 0, 0 }),
                                  (adult ? 6.0f : 4.5f) * ratio };
        if (hasWind_) {
            const auto v = WindField::VelocityAt(wind_, input.root.position.x, input.root.position.z);
            input.wind = { v[0], v[1], v[2] };
        }
        // O V1 não expõe PLAYER_STATE2_UNDERWATER: debaixo d'água = superfície acima da dobradiça.
        float surface = 0;
        input.underwater = world_ && world_->water_surface &&
                           world_->water_surface(input.root.position.x, input.root.position.z, &surface) ==
                               SHIP_NATIVE_OK &&
                           surface > input.root.position.y;
        // Troca de cena/sala/idade, rewind ou lacuna de tick não acumula energia.
        input.discontinuity = changed || !hasTick_ || frame.frame - lastTick_ != 1;
        chain_.Step(input);
        session_ = frame.scene_epoch;
        scene_ = frame.scene_id;
        room_ = frame.room_id;
        age_ = static_cast<int>(adult);
        lastTick_ = frame.frame;
        hasTick_ = true;
    }
    const bool stale = session_ != frame.scene_epoch || scene_ != frame.scene_id || room_ != frame.room_id ||
                       age_ != static_cast<int>(adult);
    if (!hasTick_ || stale || !chain_.Read().feasible || (!paused && lastTick_ != frame.frame))
        return SHIP_NATIVE_OK;
    const auto q = chain_.Read().correction;
    // Correção identidade não toca pos/rot, inclusive no primeiro desenho.
    if (q.x * q.x + q.y * q.y + q.z * q.z < 1e-12f)
        return SHIP_NATIVE_OK;
    float pos[3];
    int16_t rot[3];
    if (!ComposeCorrection(limb.pos, limb.rot, anchor_, q, pos, rot))
        return SHIP_NATIVE_UNSUPPORTED;
    std::memcpy(limb.pos, pos, sizeof(pos));
    std::memcpy(limb.rot, rot, sizeof(rot));
    return SHIP_NATIVE_OK;
}

} // namespace hat_physics
