module;

#include <algorithm>
#include <expected>
#include <format>
#include <random>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

module ngine.asset;

import ngine.core;
import ngine.filesystem;
import ngine.serialize;

namespace ngine::asset {

AssetId random_id() {
    // random_device liefert unter Linux und Windows echten Zufall; mt19937_64 streckt ihn.
    static thread_local std::mt19937_64 engine{[] {
        std::random_device device;
        return (u64{device()} << 32U) ^ device();
    }()};
    AssetId id = 0;
    while (id == 0) {
        id = engine();
    }
    return id;
}

AssetType type_of(std::string_view path) {
    const std::string extension = filesystem::extension(path);
    if (extension == ".gltf" || extension == ".glb") {
        return AssetType::Model;
    }
    if (extension == ".png" || extension == ".jpg" || extension == ".jpeg" || extension == ".tga" ||
        extension == ".bmp") {
        return AssetType::Texture;
    }
    if (extension == ".slang") {
        return AssetType::Shader;
    }
    if (extension == ".json" || extension == ".nscene") {
        return AssetType::Scene;
    }
    if (extension == ".prefab") {
        return AssetType::Prefab;
    }
    if (extension == ".input") {
        return AssetType::Input;
    }
    if (extension == ".terrain-materials") {
        return AssetType::TerrainMaterials;
    }
    if (extension == ".cs") {
        return AssetType::Script;
    }
    if (extension == ".wav" || extension == ".ogg" || extension == ".flac" || extension == ".mp3") {
        return AssetType::Sound;
    }
    if (extension == ".soundset") {
        return AssetType::SoundSet;
    }
    if (extension == ".animgraph") {
        return AssetType::AnimGraph;
    }
    if (extension == ".vegetation") {
        return AssetType::Vegetation;
    }
    return AssetType::Unknown;
}

std::string_view to_string(AssetType type) {
    switch (type) {
    case AssetType::Model: return "Model";
    case AssetType::Texture: return "Texture";
    case AssetType::Shader: return "Shader";
    case AssetType::Scene: return "Scene";
    case AssetType::Prefab: return "Prefab";
    case AssetType::Input: return "Input";
    case AssetType::TerrainMaterials: return "Terrain materials";
    case AssetType::Script: return "Script";
    case AssetType::Sound: return "Sound";
    case AssetType::SoundSet: return "Sound set";
    case AssetType::AnimGraph: return "Animation graph";
    case AssetType::Vegetation: return "Vegetation";
    case AssetType::Unknown: break;
    }
    return "Unknown";
}

std::string write_meta(AssetId id) {
    json::Value meta;
    meta["format"] = meta_format;
    meta["version"] = meta_version;
    meta["id"] = id;
    return json::write(meta);
}

Result<AssetId> parse_meta(std::string_view text) {
    auto parsed = json::parse(text);
    if (!parsed) {
        return std::unexpected(std::format("not valid JSON (line {}): {}", parsed.error().line,
                                           parsed.error().message));
    }
    const json::Value* format = parsed->find("format");
    if (format == nullptr || format->string() == nullptr || *format->string() != meta_format) {
        return std::unexpected(std::string{"\"format\" is missing or does not match"});
    }
    const json::Value* version = parsed->find("version");
    if (version == nullptr || version->to_i64() != meta_version) {
        return std::unexpected(std::format("Version is not supported (expected {})", meta_version));
    }
    const json::Value* id = parsed->find("id");
    const auto value = id != nullptr ? id->to_u64() : std::nullopt;
    if (!value || *value == 0) {
        return std::unexpected(std::string{"\"id\" is missing or 0"});
    }
    return *value;
}

Result<AssetDatabase> AssetDatabase::open(std::string_view root) {
    if (!filesystem::is_directory(root)) {
        return std::unexpected(std::format("Asset folder '{}' does not exist", root));
    }
    AssetDatabase database;
    database.root_ = filesystem::normalize(root);
    if (auto result = database.refresh(); !result) {
        return std::unexpected(std::move(result.error()));
    }
    return database;
}

Result<DatabaseChanges> AssetDatabase::refresh() {
    auto entries = filesystem::list_directory(root_, true);
    if (!entries) {
        return std::unexpected(std::move(entries.error()));
    }
    std::unordered_set<std::string> names;
    for (const filesystem::FileEntry& entry : *entries) {
        names.insert(entry.path);
        if (entry.unreadable) {
            log::warn("Asset folder {} cannot be read, its assets are missing", entry.path);
        }
    }

    DatabaseChanges changes;
    std::unordered_set<AssetId> before;
    for (const AssetInfo& info : assets_) {
        before.insert(info.id);
    }
    std::vector<AssetInfo> assets;
    std::unordered_set<AssetId> taken;
    for (const filesystem::FileEntry& entry : *entries) {
        const AssetType type = type_of(entry.path);
        if (entry.directory || type == AssetType::Unknown) {
            continue;
        }
        const std::string file = root_ + "/" + entry.path;
        const std::string meta_file = file + std::string{meta_extension};
        AssetId id = 0;
        if (names.contains(entry.path + std::string{meta_extension})) {
            if (auto text = filesystem::read_text(meta_file); !text) {
                // Die Kennung steht in der Datei, nur kommt gerade keiner heran (Rechte, gesperrt).
                // Eine neue würde sie überschreiben, und alle Verweise auf das Asset wären
                // verloren.
                const auto known = by_file_.find(file);
                if (known == by_file_.end()) {
                    log::error("Asset {}: {}; it is missing until the .meta file can be read",
                               entry.path, text.error());
                    continue;
                }
                id = assets_[known->second].id;
                log::warn("Asset {}: {}; it keeps its ID {}", entry.path, text.error(), id);
            } else if (auto parsed = parse_meta(*text)) {
                id = *parsed;
            } else {
                log::warn("Asset {}: invalid .meta file ({}), gets a new ID", entry.path,
                          parsed.error());
            }
        }
        if (id != 0 && taken.contains(id)) {
            log::warn("Asset {}: ID {} is a duplicate (copied .meta file?), gets a new one",
                      entry.path, id);
            id = 0;
        }
        if (id == 0) {
            id = random_id();
            if (auto written = filesystem::write_text(meta_file, write_meta(id)); !written) {
                log::error("Asset {}: {}", entry.path, written.error());
            } else {
                ++changes.created_meta;
                log::info("Asset {}: new ID {}", entry.path, id);
            }
        }
        taken.insert(id);
        if (!before.contains(id)) {
            ++changes.added;
        }
        assets.push_back({.id = id, .type = type, .path = entry.path, .file = file});
    }
    for (const AssetId id : before) {
        if (!taken.contains(id)) {
            ++changes.removed;
        }
    }
    assets_ = std::move(assets);
    rebuild_index();
    return changes;
}

void AssetDatabase::rebuild_index() {
    by_id_.clear();
    by_file_.clear();
    for (usize i = 0; i < assets_.size(); ++i) {
        by_id_.emplace(assets_[i].id, i);
        by_file_.emplace(assets_[i].file, i);
    }
}

const AssetInfo* AssetDatabase::find(AssetId id) const {
    const auto found = by_id_.find(id);
    return found != by_id_.end() ? &assets_[found->second] : nullptr;
}

const AssetInfo* AssetDatabase::find_path(std::string_view path) const {
    if (root_.empty()) {
        return nullptr;
    }
    // Relative Pfade gelten relativ zur Wurzel, nicht zum Arbeitsordner.
    const bool absolute = path.starts_with('/') || (path.size() > 1 && path[1] == ':');
    const std::string file =
        filesystem::normalize(absolute ? std::string{path} : root_ + "/" + std::string{path});
    const auto found = by_file_.find(file);
    return found != by_file_.end() ? &assets_[found->second] : nullptr;
}

} // namespace ngine::asset
