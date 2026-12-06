#pragma once

#include "kokiri_catalog.h"
#include "oot_graphics_services.h"

#include <cstdint>
#include <string>
#include <vector>

namespace LabPbrKokiri {

class KokiriMaterialsSession {
  public:
    ShipNativeStatus Init(const ShipNativeRuntime* runtime);
    void Shutdown();

    bool Enable();
    void Disable();
    bool Toggle();

    bool Enabled() const { return enabled_; }
    uint64_t OwnerHandle() const { return owner_handle_; }
    size_t RegisteredCount() const { return handles_.size(); }
    uint32_t ConflictCount() const { return conflicts_; }
    std::string Status() const;

  private:
    const ShipOotMaterialsV1* materials_ = nullptr;
    uint64_t owner_handle_ = 0;
    bool enabled_ = false;
    uint32_t conflicts_ = 0;
    std::vector<uint64_t> handles_;
};

} // namespace LabPbrKokiri
