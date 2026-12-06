#pragma once

#include "oot_resources.h"

#include <filesystem>
#include <string>
#include <string_view>

namespace PolicromaMigration {

class PolicromaSession;

std::string ListNativePacks(const std::filesystem::path& root, const ShipOotResourcesV1* resources = nullptr);
std::string LoadNativePack(PolicromaSession& session, const std::filesystem::path& root,
                           const ShipOotResourcesV1* resources, std::string_view selection);

} // namespace PolicromaMigration
