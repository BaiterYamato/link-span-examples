#include "native_pack.h"

#include "GlslFragment.h"
#include "IrisPack.h"
#include "PackManifest.h"
#include "policroma_core.h"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <map>
#include <memory>
#include <set>
#include <stdexcept>
#include <zip.h>

namespace PolicromaMigration {
namespace {

namespace fs = std::filesystem;
using ShaderPacks::IncludeFiles;
using ShaderPacks::TransmissionMaterial;
using ShaderPacks::TransmissionMaterials;

constexpr std::string_view kManifest = "shaders/linkspan-v2.json";
constexpr std::string_view kLegacyShader = "shaders/linkspan-final-v1.hlsl";
constexpr size_t kMaxManifest = 16 * 1024;
constexpr size_t kMaxShader = 128 * 1024;
constexpr size_t kMaxIncludeBytes = 512 * 1024;
constexpr size_t kMaxIrisIncludes = 1024;
constexpr size_t kMaxIrisIncludeBytes = 8 * 1024 * 1024;
constexpr size_t kMaxIrisIncludeFile = 512 * 1024;
constexpr size_t kMaxIrisTexture = 1024 * 1024;
constexpr size_t kMaxEntries = 8192;

std::string Utf8(const fs::path& path) {
    const auto bytes = path.generic_u8string();
    return {bytes.begin(), bytes.end()};
}

std::string Extension(const fs::path& path) {
    auto extension = Utf8(path.extension());
    for (char& ch : extension) {
        if (ch >= 'A' && ch <= 'Z') ch += 'a' - 'A';
    }
    return extension;
}

PolicromaText Text(std::string_view text) {
    return {text.data(), static_cast<uint32_t>(text.size())};
}

bool ValidResourcePath(std::string_view path) {
    if (path.size() > 160) return false;
    while (!path.empty()) {
        const auto slash = path.find('/');
        const auto part = path.substr(0, slash);
        if (part.empty() || part == "." || part == ".." || part.ends_with('.') || part.ends_with(' ') ||
            part.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-. ") != part.npos) {
            return false;
        }
        if (slash == path.npos) return true;
        path.remove_prefix(slash + 1);
    }
    return false;
}

bool ValidShaderPath(std::string_view path, std::string_view extension) {
    return path.starts_with("shaders/") && path.ends_with(extension) && ValidResourcePath(path);
}

bool IsInside(const fs::path& root, const fs::path& target) {
    const auto relative = target.lexically_relative(root);
    return !relative.empty() && relative.begin() != relative.end() && *relative.begin() != ".." && target != root;
}

class PackFiles {
  public:
    explicit PackFiles(const fs::path& path) : path_(path) {
        if (fs::is_directory(path_)) {
            const auto shaders = path_ / "shaders";
            if (fs::canonical(shaders) != shaders)
                throw std::runtime_error("Pasta shaders fora do pack.");
            size_t visited = 0;
            for (const auto& entry : fs::recursive_directory_iterator(shaders)) {
                if (++visited > kMaxEntries)
                    throw std::runtime_error("O pack excede o limite de entradas.");
                if (!fs::is_regular_file(entry.symlink_status()))
                    continue;
                names_.push_back(Utf8(entry.path().lexically_relative(path_)));
            }
        } else if (Extension(path_) == ".hlsl") {
            standalone_ = true;
            names_.emplace_back(kLegacyShader);
        } else {
            OpenZip();
        }
    }

    PackFiles(const ShipOotResourcesV1* resources, std::string vfs_prefix, std::vector<std::string> names,
              std::string vfs_standalone = {})
        : names_(std::move(names)), resources_(resources), vfs_prefix_(std::move(vfs_prefix)),
          vfs_standalone_(std::move(vfs_standalone)) {
        standalone_ = !vfs_standalone_.empty();
    }

    bool Contains(std::string_view name) const {
        return std::find(names_.begin(), names_.end(), name) != names_.end();
    }

    const std::vector<std::string>& Names() const { return names_; }

    std::string Read(const std::string& name, size_t limit, bool binary = false) const {
        if (!ValidResourcePath(name) || !Contains(name))
            throw std::runtime_error("Entrada ausente ou inválida: " + name);
        std::string bytes = resources_ ? ReadVfs(name, limit) : (zip_ ? ReadZip(name, limit) : ReadDisk(name, limit));
        if (!binary && bytes.find('\0') != bytes.npos)
            throw std::runtime_error("Entrada de texto inválida: " + name);
        return bytes;
    }

    // Optional Iris sidecars and textures use defaults when missing or unreadable.
    // Required shaders still use Read, with its original diagnostics and limits.
    std::string ReadOptional(const std::string& name, size_t limit, bool binary = false) const {
        if (!Contains(name))
            return {};
        try {
            return Read(name, limit, binary);
        } catch (const std::runtime_error&) {
            return {};
        }
    }

  private:
    void OpenZip() {
        if (fs::file_size(path_) > 64u * 1024u * 1024u)
            throw std::runtime_error("ZIP acima do limite.");
#ifdef _WIN32
        std::unique_ptr<zip_source_t, decltype(&zip_source_free)> source(
            zip_source_win32w_create(path_.c_str(), 0, -1, nullptr), zip_source_free);
        if (source) {
            zip_.reset(zip_open_from_source(source.get(), ZIP_RDONLY | ZIP_CHECKCONS, nullptr));
            if (zip_) source.release();
        }
#else
        zip_.reset(zip_open(path_.c_str(), ZIP_RDONLY | ZIP_CHECKCONS, nullptr));
#endif
        if (!zip_) throw std::runtime_error("ZIP ilegível.");
        const auto count = zip_get_num_entries(zip_.get(), 0);
        if (count < 0 || count > static_cast<zip_int64_t>(kMaxEntries))
            throw std::runtime_error("O ZIP excede o limite de entradas.");
        for (zip_int64_t i = 0; i < count; ++i) {
            const char* name = zip_get_name(zip_.get(), static_cast<zip_uint64_t>(i), 0);
            if (!name) throw std::runtime_error("Entrada ZIP ilegível.");
            names_.emplace_back(name);
        }
    }

    std::string ReadZip(const std::string& name, size_t limit) const {
        zip_stat_t stats{};
        if (zip_stat(zip_.get(), name.c_str(), 0, &stats) != 0 || !(stats.valid & ZIP_STAT_SIZE) ||
            stats.size == 0 || stats.size > limit)
            throw std::runtime_error("Entrada ZIP vazia ou acima do limite: " + name);
        std::unique_ptr<zip_file_t, decltype(&zip_fclose)> file(zip_fopen(zip_.get(), name.c_str(), 0), zip_fclose);
        std::string bytes(static_cast<size_t>(stats.size), '\0');
        char extra;
        if (!file || zip_fread(file.get(), bytes.data(), bytes.size()) != static_cast<zip_int64_t>(bytes.size()) ||
            zip_fread(file.get(), &extra, 1) != 0)
            throw std::runtime_error("Falha de leitura do ZIP: " + name);
        return bytes;
    }

    std::string ReadDisk(const std::string& name, size_t limit) const {
        const auto file = standalone_ ? path_ : fs::canonical(path_ / name);
        if (!standalone_ && !IsInside(path_, file))
            throw std::runtime_error("Entrada fora do pack: " + name);
        const auto size = fs::file_size(file);
        if (!size || size > limit)
            throw std::runtime_error("Arquivo vazio ou acima do limite: " + name);
        std::ifstream stream(file, std::ios::binary);
        std::string bytes(static_cast<size_t>(size), '\0');
        if (!stream.read(bytes.data(), static_cast<std::streamsize>(bytes.size())) ||
            stream.peek() != std::char_traits<char>::eof())
            throw std::runtime_error("Falha de leitura: " + name);
        return bytes;
    }

    std::string ReadVfs(const std::string& name, size_t limit) const {
        const std::string full = standalone_ ? vfs_standalone_ : (vfs_prefix_ + name);
        uint32_t size = 0;
        if (resources_->read_file(full.c_str(), nullptr, 0, &size) != SHIP_NATIVE_OK || size == 0 || size > limit)
            throw std::runtime_error("Entrada VFS vazia ou acima do limite: " + name);
        std::string bytes(size, '\0');
        uint32_t actual = 0;
        if (resources_->read_file(full.c_str(), reinterpret_cast<uint8_t*>(bytes.data()), size, &actual) !=
                SHIP_NATIVE_OK ||
            actual != size)
            throw std::runtime_error("Falha de leitura VFS: " + name);
        return bytes;
    }

    fs::path path_;
    std::vector<std::string> names_;
    std::unique_ptr<zip_t, decltype(&zip_discard)> zip_{nullptr, zip_discard};
    const ShipOotResourcesV1* resources_ = nullptr;
    std::string vfs_prefix_;
    std::string vfs_standalone_;
    bool standalone_ = false;
};

struct VfsCandidate {
    std::string name;
    std::string prefix;
    std::string standalone_path;
    std::vector<std::string> names;
};

ShipNativeStatus SHIP_NATIVE_CALL CollectVfsPath(void* user, const char* path, uint32_t length) {
    auto* out = static_cast<std::vector<std::string>*>(user);
    if (out->size() >= kMaxEntries)
        return SHIP_NATIVE_LIMIT;
    if (path && length > 0)
        out->emplace_back(path, length);
    return SHIP_NATIVE_OK;
}

std::vector<VfsCandidate> VfsCandidates(const ShipOotResourcesV1* resources) {
    if (!resources || !resources->list_files || !resources->read_file)
        return {};
    std::vector<std::string> paths;
    const ShipNativeStatus status = resources->list_files("mod/*/shaderpacks/*", &CollectVfsPath, &paths);
    if (status != SHIP_NATIVE_OK && status != SHIP_NATIVE_LIMIT)
        return {};
    std::sort(paths.begin(), paths.end());
    std::map<std::string, VfsCandidate> by_name;
    for (const auto& full : paths) {
        if (!full.starts_with("mod/"))
            continue;
        const auto marker = full.find("/shaderpacks/");
        if (marker == full.npos || marker <= 4)
            continue;
        const std::string_view root_prefix(full.data(), marker + 13);
        const std::string_view rel(full.data() + root_prefix.size(), full.size() - root_prefix.size());
        if (rel.empty())
            continue;
        const auto slash = rel.find('/');
        if (slash == rel.npos) {
            if (rel.size() > 1024 || rel.find_first_of("\t\r\n") != rel.npos)
                continue;
            std::string lower(rel);
            for (char& ch : lower)
                if (ch >= 'A' && ch <= 'Z') ch += 'a' - 'A';
            if (!lower.ends_with(".hlsl"))
                continue;
            const std::string name(rel);
            if (!by_name.contains(name)) {
                by_name.emplace(name, VfsCandidate{name, {}, full, {std::string(kLegacyShader)}});
            }
            continue;
        }
        const std::string name(rel.substr(0, slash));
        const std::string subpath(rel.substr(slash + 1));
        if (name.empty() || name.size() > 1024 || name.find_first_of("\t\r\n") != name.npos || subpath.empty())
            continue;
        const std::string pack_prefix = std::string(root_prefix) + name + "/";
        auto [it, inserted] = by_name.emplace(name, VfsCandidate{name, pack_prefix, {}, {}});
        if (it->second.prefix == pack_prefix && it->second.standalone_path.empty()) {
            it->second.names.push_back(subpath);
        }
    }
    std::vector<VfsCandidate> result;
    result.reserve(by_name.size());
    for (auto& [_, candidate] : by_name)
        result.push_back(std::move(candidate));
    return result;
}

std::vector<fs::path> Candidates(const fs::path& root) {
    std::error_code failure;
    if (!fs::exists(root, failure) && !failure)
        return {};
    const auto base = fs::canonical(root);
    std::vector<fs::path> packs;
    size_t visited = 0;
    for (const auto& entry : fs::directory_iterator(base)) {
        if (++visited > kMaxEntries)
            throw std::runtime_error("A pasta shaderpacks excede o limite de entradas.");
        const auto name = Utf8(entry.path().filename());
        if (name.size() > 1024 || name.find_first_of("\t\r\n") != name.npos) continue;
        const auto status = entry.symlink_status();
        const auto extension = Extension(entry.path());
        if (!(fs::is_directory(status) || (fs::is_regular_file(status) &&
                                           (extension == ".zip" || extension == ".hlsl"))))
            continue;
        const auto target = fs::canonical(entry.path(), failure);
        if (!failure && IsInside(base, target) && target.filename() == entry.path().filename())
            packs.push_back(entry.path());
    }
    std::sort(packs.begin(), packs.end());
    return packs;
}

struct ProfileSelection {
    std::string active;
    std::vector<std::pair<std::string, std::string>> choices;
};

bool ReadTransmissionMaterials(const nlohmann::json& entries,
                               std::shared_ptr<const TransmissionMaterials>& result) {
    if (!entries.is_array() || entries.empty() || entries.size() > ShaderPacks::MaxTransmissionMaterials) return false;
    auto materials = std::make_shared<TransmissionMaterials>();
    for (const auto& entry : entries) {
        if (!entry.is_object() || !entry.contains("scene") || !entry["scene"].is_number_integer() ||
            entry["scene"] < 0 || entry["scene"] > 127 ||
            !entry.contains("texture") || !entry["texture"].is_string() ||
            !entry.contains("tint") || !entry["tint"].is_array() || entry["tint"].size() != 3 ||
            !entry.contains("strength") || !entry["strength"].is_number() ||
            !entry.contains("light") || !entry["light"].is_array() || entry["light"].size() != 4) return false;
        TransmissionMaterial material{};
        material.scene = entry["scene"].get<unsigned>();
        material.texture = entry["texture"].get<std::string>();
        if (material.texture.find('/') == material.texture.npos || !ValidResourcePath(material.texture) ||
            std::any_of(materials->begin(), materials->end(), [&](const auto& other) {
                return material.scene == other.scene && material.texture == other.texture;
            })) return false;
        for (size_t i = 0; i < 4; ++i) {
            const auto& tint = i < 3 ? entry["tint"][i] : entry["strength"];
            const auto& light = entry["light"][i];
            if (!tint.is_number() || !light.is_number()) return false;
            material.tint[i] = tint.get<float>();
            material.light[i] = light.get<float>();
            if (!std::isfinite(material.tint[i]) || material.tint[i] < 0 || material.tint[i] > 1 ||
                !std::isfinite(material.light[i]) || std::abs(material.light[i]) > 32768) return false;
        }
        if (material.light[3] < 1 || material.light[3] > 2048) return false;
        materials->push_back(std::move(material));
    }
    result = std::move(materials);
    return true;
}

bool ReadProfiles(const nlohmann::json& config, std::string_view requested, ProfileSelection& selection,
                  std::string& preamble, std::string& error) {
    if (!config.contains("profiles") && !config.contains("defaultProfile") && requested.empty()) return true;
    error = "Perfis inválidos. Declare IDs únicos, rótulos e definições inteiras HLSL.";
    if (!config.contains("profiles") || !config["profiles"].is_array() || config["profiles"].empty() ||
        config["profiles"].size() > 8 ||
        (config.contains("defaultProfile") && !config["defaultProfile"].is_string())) return false;
    std::map<std::string, std::string> definitions;
    for (const auto& profile : config["profiles"]) {
        if (!profile.is_object() || !profile.contains("id") || !profile["id"].is_string() ||
            !profile.contains("label") || !profile["label"].is_string() ||
            (profile.contains("defines") && (!profile["defines"].is_object() ||
                                             profile["defines"].size() > 16))) return false;
        const auto id = profile["id"].get<std::string>();
        const auto label = profile["label"].get<std::string>();
        if (id.empty() || id.size() > 32 ||
            id.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_-") != id.npos ||
            label.empty() || label.size() > 80 ||
            std::any_of(label.begin(), label.end(), [](unsigned char ch) { return ch < 32 || ch == 127; }) ||
            definitions.contains(id)) return false;
        std::string source;
        const auto defines = profile.value("defines", nlohmann::json::object());
        for (const auto& [key, value] : defines.items()) {
            if (!key.starts_with("POLICROMA_") || key.size() > 48 ||
                key.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_") != key.npos ||
                !value.is_number_integer()) return false;
            const auto number = value.get<double>();
            if (number < -1024 || number > 1024) return false;
            source += "#define " + key + " " + std::to_string(static_cast<int>(number)) + "\n";
        }
        definitions.emplace(id, std::move(source));
        selection.choices.emplace_back(id, label);
    }
    const auto defaultProfile = config.value("defaultProfile", selection.choices.front().first);
    if (!definitions.contains(defaultProfile)) return false;
    selection.active = requested.empty() ? defaultProfile : std::string(requested);
    const auto profile = definitions.find(selection.active);
    if (profile == definitions.end()) {
        error = "Perfil ausente no pack.";
        return false;
    }
    preamble = profile->second;
    error.clear();
    return true;
}

bool IsNative(const PackFiles& files) {
    return files.Contains(kManifest) || files.Contains(kLegacyShader);
}

bool IsIris(const PackFiles& files) {
    if (IsNative(files))
        return false;
    for (const auto& prog : ShaderPacks::IrisProgramOrder()) {
        for (const auto& candidate : ShaderPacks::IrisProgramFiles(prog)) {
            if (files.Contains(candidate))
                return true;
        }
    }
    return false;
}

bool ReadIncludesByExt(const PackFiles& files, std::string_view extension, size_t max_count,
                       size_t max_bytes, size_t max_file, IncludeFiles& out, std::string& error) {
    size_t include_bytes = 0;
    size_t count = 0;
    for (const auto& file : files.Names()) {
        if (!ValidShaderPath(file, extension))
            continue;
        if (count >= max_count || include_bytes >= max_bytes) {
            error = "O pack excede o limite de includes.";
            return false;
        }
        auto source = files.Read(file, std::min(max_file, max_bytes - include_bytes));
        include_bytes += source.size();
        ++count;
        if (!out.emplace(file, std::move(source)).second) {
            error = "Include duplicado: " + file;
            return false;
        }
    }
    return true;
}

std::string ActivateIris(PolicromaSession& session, const PackFiles& files, std::string_view name,
                         std::string_view requested) {
    if (!requested.empty())
        return "erro\nPacks Iris não declaram perfis nativos.";

    const auto properties = files.ReadOptional("shaders/shaders.properties", kMaxIrisIncludeFile);

    std::vector<ShaderPacks::IrisProgram> programs;
    for (const auto& prog_name : ShaderPacks::IrisProgramOrder()) {
        for (const auto& candidate : ShaderPacks::IrisProgramFiles(prog_name)) {
            if (!files.Contains(candidate))
                continue;
            ShaderPacks::IrisProgram prog{};
            prog.name = prog_name;
            prog.file = candidate;
            prog.source = files.Read(candidate, kMaxShader);
            const std::string vsh = ShaderPacks::IrisVertexFile(candidate);
            if (!vsh.empty() && files.Contains(vsh)) {
                prog.vertexFile = vsh;
                prog.vertexSource = files.Read(vsh, kMaxShader);
            }
            programs.push_back(std::move(prog));
            break;
        }
    }
    if (programs.empty())
        return "erro\nPack Iris sem programas suportados (deferred/composite/final).";

    IncludeFiles glsl_includes;
    std::string error;
    if (!ReadIncludesByExt(files, ".glsl", kMaxIrisIncludes, kMaxIrisIncludeBytes, kMaxIrisIncludeFile,
                           glsl_includes, error))
        return "erro\n" + error;

    std::vector<ShaderPacks::IrisTexture> textures;
    for (auto tex : ShaderPacks::ParseIrisTextures(properties)) {
        if (!tex.file.starts_with("shaders/") || !ValidResourcePath(tex.file) || Extension(tex.file) != ".png")
            continue;
        tex.bytes = files.ReadOptional(tex.file, kMaxIrisTexture, true);
        if (tex.bytes.empty())
            continue;
        if (!tex.bytes.starts_with("\x89PNG\r\n\x1a\n"))
            return "erro\nTextura PNG Iris inválida: " + tex.file;
        const auto mcmeta = files.ReadOptional(tex.file + ".mcmeta", kMaxManifest);
        tex.clamp = !mcmeta.empty() && ShaderPacks::IrisTextureClamp(mcmeta);
        textures.push_back(std::move(tex));
    }

    ShaderPacks::IrisHost host{};
    host.v3 = true;
    host.cloudHeight = session.CloudHeight();
    host.syntheticGbuffer = session.GbufferF0();
    host.parameters = session.HasParameters();
    host.fogRamp = session.HasFogRamp();
    host.skyExposure = session.HasSkyExposure();
    host.textures = session.HasPackTextures();

    std::vector<std::string> glsl;
    std::vector<std::string> vertex_glsl;
    std::string manifest;
    if (!ShaderPacks::BuildIrisGraph(programs, glsl_includes, glsl, manifest, error, host, &vertex_glsl, textures,
                                     ShaderPacks::ParseIrisUniforms(properties), properties))
        return "erro\n" + error;

    const auto config = nlohmann::json::parse(manifest);
    const auto& entries = config.at("passes");
    if (!entries.is_array() || entries.size() != glsl.size())
        return "erro\nManifesto Iris inconsistente.";

    IncludeFiles pack_sources;
    for (const auto& tex : textures)
        pack_sources.emplace(tex.file, tex.bytes);

    std::vector<std::string> filenames;
    filenames.reserve(entries.size());
    for (size_t i = 0; i < entries.size(); ++i) {
        filenames.push_back(entries[i].at("file").get<std::string>());
        if (i < vertex_glsl.size() && !vertex_glsl[i].empty())
            pack_sources.emplace(entries[i].at("vertex").get<std::string>(), std::move(vertex_glsl[i]));
    }

    std::vector<PolicromaPass> passes;
    passes.reserve(filenames.size());
    for (size_t i = 0; i < filenames.size(); ++i) {
        passes.push_back({{Text(filenames[i]), Text(glsl[i])}, 1,
                          {PolicromaSceneColorInput, PolicromaUnboundInput, PolicromaUnboundInput,
                           PolicromaUnboundInput}});
    }
    std::vector<PolicromaSource> resources;
    resources.reserve(pack_sources.size());
    for (const auto& [file, source] : pack_sources)
        resources.push_back({Text(file), Text(source)});

    const auto translate = [](std::vector<ShaderPacks::PassSource>& prepared, std::string& diagnostic) {
        const IncludeFiles empty_includes;
        for (auto& pass : prepared) {
            // Prepare already resolved vertex text and copied PNGs into typed textures.
            // Raw GLSL and PNG bytes are not HLSL include sources for the graph.
            pass.includes.reset();
            if (pass.file.ends_with(".hlsl"))
                continue;
            const bool ok = pass.vertexSource.empty()
                                ? ShaderPacks::TranslateGlslFragment(pass, empty_includes, {}, diagnostic)
                                : ShaderPacks::TranslateGlslProgram(pass, diagnostic);
            if (!ok) {
                diagnostic = pass.file + ": " + diagnostic;
                return false;
            }
        }
        return true;
    };

    const PolicromaProgram program{Text(name), passes.data(), resources.data(), nullptr,
                                   static_cast<uint32_t>(passes.size()), static_cast<uint32_t>(resources.size()), 0u};
    if (!session.ActivateProgram(&program, Text(manifest), 3, ShaderPacks::ApplyPackManifest, error, translate))
        return "erro\n" + error;
    return "ok\n\n";
}

std::string Activate(PolicromaSession& session, const PackFiles& files, std::string_view name,
                     std::string_view requested) {
    if (!IsNative(files)) return "erro\nFormato de shaderpack indisponível nesta versão.";

    std::string manifest;
    std::vector<std::string> filenames;
    std::string preamble;
    std::string error;
    ProfileSelection profiles;
    IncludeFiles includes;
    std::shared_ptr<const TransmissionMaterials> materials;

    if (files.Contains(kManifest)) {
        manifest = files.Read(std::string(kManifest), kMaxManifest);
        const auto config = nlohmann::json::parse(manifest);
        const auto& entries = config.at("passes");
        if (!entries.is_array() || entries.empty() || entries.size() > ShaderPacks::MaxPasses)
            return "erro\nNúmero de passes inválido.";
        for (const auto& entry : entries) {
            auto file = entry.at("file").get<std::string>();
            if ((!ValidShaderPath(file, ".hlsl") && !ValidShaderPath(file, ".fsh")) || entry.contains("vertex"))
                return "erro\nEsta versão exige passes HLSL ou GLSL (.fsh) de tela cheia.";
            filenames.push_back(std::move(file));
        }
        if (!ReadProfiles(config, requested, profiles, preamble, error)) return "erro\n" + error;
        if (config.contains("textures")) {
            const auto& textures = config.at("textures");
            if (!textures.is_array() || textures.empty() || textures.size() > ShaderPacks::MaxPackTextures)
                return "erro\nO manifesto exige de 1 a 6 texturas PNG.";
            for (const auto& texture : textures) {
                const auto file = texture.at("file").get<std::string>();
                if (!ValidShaderPath(file, ".png")) return "erro\nCaminho de textura inválido.";
                if (includes.contains(file)) continue;
                auto bytes = files.Read(file, 1024 * 1024, true);
                if (!bytes.starts_with("\x89PNG\r\n\x1a\n")) return "erro\nTextura PNG inválida: " + file;
                includes.emplace(file, std::move(bytes));
            }
        }
        if (config.contains("transmissionMaterials") &&
            !ReadTransmissionMaterials(config.at("transmissionMaterials"), materials))
            return "erro\nMateriais de transmissão inválidos.";
    } else {
        if (!requested.empty()) return "erro\nEste pack não declara perfis.";
        filenames.emplace_back(kLegacyShader);
    }

    if (!ReadIncludesByExt(files, ".hlsli", 32, kMaxIncludeBytes, kMaxShader, includes, error))
        return "erro\n" + error;

    std::vector<std::string> sources;
    sources.reserve(filenames.size());
    for (const auto& file : filenames) {
        auto source = files.Read(file, kMaxShader);
        if (!file.ends_with(".fsh") && !preamble.empty())
            source = preamble + "#line 1\n" + source;
        if (source.size() > kMaxShader)
            return "erro\nShader HLSL acima do limite: " + file;
        sources.push_back(std::move(source));
    }

    const auto translate = [&](std::vector<ShaderPacks::PassSource>& prepared, std::string& diagnostic) {
        IncludeFiles glsl_includes;
        bool loaded_includes = false;
        for (auto& pass : prepared) {
            if (!pass.file.ends_with(".fsh"))
                continue;
            if (!loaded_includes) {
                if (!ReadIncludesByExt(files, ".glsl", 32, kMaxIncludeBytes, kMaxShader, glsl_includes, diagnostic))
                    return false;
                loaded_includes = true;
            }
            if (!ShaderPacks::TranslateGlslFragment(pass, glsl_includes, preamble, diagnostic)) {
                diagnostic = pass.file + ": " + diagnostic;
                return false;
            }
        }
        return true;
    };

    std::vector<PolicromaPass> passes;
    for (size_t i = 0; i < filenames.size(); ++i) {
        passes.push_back({{Text(filenames[i]), Text(sources[i])}, 1,
                          {PolicromaSceneColorInput, PolicromaUnboundInput, PolicromaUnboundInput,
                           PolicromaUnboundInput}});
    }
    std::vector<PolicromaSource> resources;
    for (const auto& [file, source] : includes)
        resources.push_back({Text(file), Text(source)});
    std::vector<PolicromaMaterial> rules;
    if (materials) {
        for (const auto& material : *materials) {
            PolicromaMaterial rule{material.scene, Text(material.texture), {}, {}};
            std::copy(material.tint.begin(), material.tint.end(), rule.tint);
            std::copy(material.light.begin(), material.light.end(), rule.light);
            rules.push_back(rule);
        }
    }
    const PolicromaProgram program{Text(name), passes.data(), resources.data(), rules.data(),
                                   static_cast<uint32_t>(passes.size()), static_cast<uint32_t>(resources.size()),
                                   static_cast<uint32_t>(rules.size())};
    std::string reply = "ok\n" + profiles.active + '\n';
    for (const auto& [id, label] : profiles.choices)
        reply += id + '\t' + label + '\n';
    const auto manifest_text = manifest.empty() ? PolicromaText{} : Text(manifest);
    if (!session.ActivateProgram(&program, manifest_text, 3, ShaderPacks::ApplyPackManifest, error, translate))
        return "erro\n" + error;
    return reply;
}

} // namespace

std::string ListNativePacks(const fs::path& root, const ShipOotResourcesV1* resources) {
    try {
        std::string reply = "ok\n";
        std::set<std::string> listed;
        for (const auto& path : Candidates(root)) {
            std::string_view kind;
            try {
                const PackFiles files(path);
                if (IsNative(files))
                    kind = "Link-Span";
                else if (IsIris(files))
                    kind = "Iris";
                else
                    continue;
            } catch (const std::exception&) {
                continue;
            }
            const std::string name = Utf8(path.filename());
            listed.insert(name);
            const std::string row = std::string(kind) + '\t' + name + '\n';
            if (reply.size() + row.size() > SHIP_NATIVE_MAX_BYTES)
                return "erro\nO catálogo excede o limite de resposta.";
            reply += row;
        }
        for (const auto& candidate : VfsCandidates(resources)) {
            if (listed.contains(candidate.name))
                continue;
            std::string_view kind;
            try {
                const PackFiles files(resources, candidate.prefix, candidate.names, candidate.standalone_path);
                if (IsNative(files))
                    kind = "Link-Span";
                else if (IsIris(files))
                    kind = "Iris";
                else
                    continue;
            } catch (const std::exception&) {
                continue;
            }
            listed.insert(candidate.name);
            const std::string row = std::string(kind) + '\t' + candidate.name + '\n';
            if (reply.size() + row.size() > SHIP_NATIVE_MAX_BYTES)
                return "erro\nO catálogo excede o limite de resposta.";
            reply += row;
        }
        return reply;
    } catch (const std::exception& error) {
        return "erro\nFalha ao catalogar shaderpacks: " + std::string(error.what());
    }
}

std::string LoadNativePack(PolicromaSession& session, const fs::path& root, const ShipOotResourcesV1* resources,
                           std::string_view selection) {
    const auto separator = selection.find('\n');
    const auto name = selection.substr(0, separator);
    const auto profile = separator == selection.npos ? std::string_view{} : selection.substr(separator + 1);
    if (name.empty() || name.size() > 1024 || profile.size() > 32)
        return "erro\nNome de pack ou perfil inválido.";
    try {
        std::string external_error;
        for (const auto& path : Candidates(root)) {
            if (Utf8(path.filename()) != name)
                continue;
            try {
                const PackFiles files(path);
                if (IsNative(files))
                    return Activate(session, files, name, profile);
                if (IsIris(files))
                    return ActivateIris(session, files, name, profile);
                external_error = "Formato de shaderpack indisponível nesta versão.";
            } catch (const std::exception& error) {
                external_error = "Falha ao carregar shaderpack: " + std::string(error.what());
            }
        }
        std::string vfs_error;
        for (const auto& candidate : VfsCandidates(resources)) {
            if (candidate.name != name)
                continue;
            try {
                const PackFiles files(resources, candidate.prefix, candidate.names, candidate.standalone_path);
                if (IsNative(files))
                    return Activate(session, files, name, profile);
                if (IsIris(files))
                    return ActivateIris(session, files, name, profile);
                vfs_error = "Formato de shaderpack indisponível nesta versão.";
            } catch (const std::exception& error) {
                vfs_error = "Falha ao carregar shaderpack: " + std::string(error.what());
            }
        }
        if (!external_error.empty())
            return "erro\n" + external_error;
        if (!vfs_error.empty())
            return "erro\n" + vfs_error;
        return "erro\nPack ausente em shaderpacks.";
    } catch (const std::exception& error) {
        return "erro\nFalha ao carregar shaderpack: " + std::string(error.what());
    }
}

} // namespace PolicromaMigration
