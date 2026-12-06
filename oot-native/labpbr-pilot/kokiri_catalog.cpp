#include "kokiri_catalog.h"

namespace LabPbrKokiri {

bool ValidModVfsPath(std::string_view path) {
    if (path.empty() || path.size() >= LINKSPAN_OOT_GRAPHICS_MAX_PATH)
        return false;
    if (!path.starts_with("mod/linkspan.labpbr_pilot/"))
        return false;
    if (path.starts_with("__OTR__") || path.find("..") != std::string_view::npos ||
        path.find('\\') != std::string_view::npos || path.find(':') != std::string_view::npos)
        return false;
    return true;
}

bool BuildMaterialDescriptor(const SurfaceSpec& spec, std::string_view vfs_prefix, BuiltMaterial& out) {
    out = {};
    if (!spec.texture_path || !spec.texture_path[0] || !spec.map_stem || !spec.map_stem[0])
        return false;
    std::string prefix(vfs_prefix);
    if (!prefix.empty() && prefix.back() != '/')
        prefix.push_back('/');
    out.normal_map_vfs = prefix + spec.map_stem + "_n.png";
    out.specular_map_vfs = prefix + spec.map_stem + "_s.png";
    if (!ValidModVfsPath(out.normal_map_vfs) || !ValidModVfsPath(out.specular_map_vfs))
        return false;

    const uint32_t mask = LINKSPAN_OOT_MATERIAL_CLAMP_V | LINKSPAN_OOT_MATERIAL_ALPHA_CUTOUT;
    const uint32_t value = (spec.clamp_v ? LINKSPAN_OOT_MATERIAL_CLAMP_V : 0u) |
                           (spec.alpha_cutout ? LINKSPAN_OOT_MATERIAL_ALPHA_CUTOUT : 0u);

    out.desc.size = sizeof(ShipOotMaterialV1);
    out.desc.texture_path = spec.texture_path;
    out.desc.scene_id = LINKSPAN_OOT_MATERIAL_ANY_SCENE;
    out.desc.width = spec.width;
    out.desc.height = spec.height;
    out.desc.flags_mask = mask;
    out.desc.flags_value = value;
    out.desc.normal_map_path = out.normal_map_vfs.c_str();
    out.desc.specular_map_path = out.specular_map_vfs.c_str();
    return true;
}

} // namespace LabPbrKokiri
