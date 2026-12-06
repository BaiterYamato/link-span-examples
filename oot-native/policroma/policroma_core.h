#pragma once

#include "bridge_prepare.h"
#include "world_graph_adapter.h"
#include "oot_graphics_services.h"
#include "oot_resources.h"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace PolicromaMigration {

constexpr float kDefaultCloudHeight = 3000.0f;
constexpr float kDefaultFogScale = 0.0f;
constexpr float kMinPositiveFogScale = 1.0f / 256.0f;
constexpr float kMaxFogScale = 4.0f;
constexpr float kDefaultGroundY = 0.0f;
constexpr float kAutoSkyLight = -1.0f;
constexpr float kMaxSkyLight = 240.0f;
constexpr float kDefaultSkyLight = 240.0f;

class PolicromaSession {
  public:
    ShipNativeStatus Init(const ShipNativeRuntime* runtime);
    void Shutdown();

    bool HasParameters() const;
    bool HasFogRamp() const;
    bool HasSkyExposure() const;
    bool HasPackTextures() const;
    float CloudHeight() const { return cloud_height_; }
    bool GbufferF0() const { return gbuffer_f0_ != 0.0f; }
    bool Active() const { return active_; }
    uint64_t GraphOwner() const { return graph_owner_; }
    uint64_t MaterialsOwner() const { return materials_owner_; }
    size_t RegisteredTransmissions() const { return transmission_handles_.size(); }

    using TransformPasses = std::function<bool(std::vector<ShaderPacks::PassSource>&, std::string&)>;
    bool ActivateProgram(const PolicromaProgram* program, PolicromaText manifest, unsigned max_version,
                         ApplyManifest apply, std::string& error, const TransformPasses& transform = {});
    void Deactivate();
    std::string ListPacks() const;
    std::string LoadPack(std::string_view selection);
    std::string SetParameter(std::string_view assignment);
    std::string Status() const;

  private:
    void SendParameters() const;
    void ClearTransmissions();

    std::filesystem::path shaderpack_root_;
    const ShipOotWorldGraphsV1* graphs_ = nullptr;
    const ShipOotMaterialsV1* materials_ = nullptr;
    const ShipOotResourcesV1* resources_ = nullptr;
    uint64_t graph_owner_ = 0;
    uint64_t materials_owner_ = 0;
    bool active_ = false;
    std::string active_name_;
    std::vector<uint64_t> transmission_handles_;

    float cloud_height_ = kDefaultCloudHeight;
    float fog_scale_ = kDefaultFogScale;
    float ground_y_ = kDefaultGroundY;
    float sky_light_ = kDefaultSkyLight;
    float gbuffer_f0_ = 0.0f;
};

} // namespace PolicromaMigration
