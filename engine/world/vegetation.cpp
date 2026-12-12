module;

#include <algorithm>
#include <cmath>
#include <expected>
#include <format>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

module ngine.world;

import ngine.core;
import ngine.filesystem;
import ngine.math;
import ngine.reflect;
import ngine.serialize;
import ngine.voxel;

namespace ngine::world {

namespace {

reflect::TypeRegistry vegetation_types() {
    reflect::TypeRegistry types;
    register_vegetation_types(types);
    return types;
}

VegetationTable make_standard() {
    VegetationTable table;
    table.kinds = {
        {.name = "Busch",
         .shape = PlantShape::Bush,
         .spacing = 3.0f,
         .density = 0.35f,
         .max_slope = 35.0f,
         .cluster_scale = 40.0f,
         .cluster = 0.6f,
         .min_scale = 0.7f,
         .max_scale = 1.3f,
         .max_level = 1,
         .height = 1.1f,
         .sway = 0.12f,
         .color = {0.035f, 0.11f, 0.025f}},
        {.name = "Laubbaum",
         .shape = PlantShape::Broadleaf,
         .spacing = 7.0f,
         .density = 0.55f,
         .max_slope = 28.0f,
         .cluster_scale = 90.0f,
         .cluster = 0.9f,
         .min_scale = 0.75f,
         .max_scale = 1.25f,
         .max_level = 2,
         .height = 9.0f,
         .trunk_radius = 0.25f,
         .trunk_height = 4.0f,
         .sway = 0.35f,
         .color = {0.045f, 0.13f, 0.025f}},
        {.name = "Nadelbaum",
         .shape = PlantShape::Conifer,
         .spacing = 6.0f,
         .density = 0.6f,
         .max_slope = 32.0f,
         .cluster_scale = 120.0f,
         .cluster = 1.0f,
         .min_scale = 0.8f,
         .max_scale = 1.3f,
         .max_level = 2,
         .height = 12.0f,
         .trunk_radius = 0.22f,
         .trunk_height = 5.0f,
         .sway = 0.25f,
         .color = {0.02f, 0.07f, 0.03f},
         .trunk_color = {0.09f, 0.05f, 0.03f}},
    };
    return table;
}

constexpr f64 degrees_to_radians = 3.14159265358979323846 / 180.0;

} // namespace

const VegetationTable& standard_vegetation() {
    static const VegetationTable table = make_standard();
    return table;
}

std::vector<voxel::PlantRule> plant_rules(const VegetationTable& table) {
    std::vector<voxel::PlantRule> rules;
    rules.reserve(table.kinds.size());
    for (const VegetationKind& kind : table.kinds) {
        // Werte aus f32 werden exakt zu f64; der Kosinus entsteht auf jedem Rechner aus derselben
        // Zahl, kann aber zwischen Bibliotheken im letzten Bit abweichen. Er wird deshalb auf
        // 1/65536 gerundet, damit die Verteilung bitgleich bleibt (ADR 0060).
        const f64 slope = std::clamp(static_cast<f64>(kind.max_slope), 0.0, 90.0);
        const f64 cosine = std::round(std::cos(slope * degrees_to_radians) * 65536.0) / 65536.0;
        rules.push_back(
            {.spacing = static_cast<f64>(std::max(kind.spacing, 0.1f)) / voxel::voxel_size,
             .density = std::clamp(static_cast<f64>(kind.density), 0.0, 1.0),
             .materials = kind.materials,
             .min_normal_y = cosine,
             .cluster_scale =
                 static_cast<f64>(std::max(kind.cluster_scale, 0.0f)) / voxel::voxel_size,
             .cluster = std::clamp(static_cast<f64>(kind.cluster), 0.0, 1.0),
             .min_scale = static_cast<f64>(kind.min_scale),
             .max_scale = static_cast<f64>(std::max(kind.max_scale, kind.min_scale)),
             .max_level = static_cast<u8>(std::min(kind.max_level, 2u))});
    }
    return rules;
}

voxel::PlantDesc plant_desc(const Vegetation& vegetation, u32 terrain_seed,
                            std::span<const voxel::PlantRule> rules) {
    return {.seed = voxel::mix_seed(terrain_seed, 0x56454745ull + vegetation.seed),
            .rules = rules,
            .density = vegetation.enabled
                           ? std::clamp(static_cast<f64>(vegetation.density), 0.0, 4.0)
                           : 0.0,
            .clearing_x = vegetation.clearing.x / voxel::voxel_size,
            .clearing_z = vegetation.clearing.z / voxel::voxel_size,
            .clearing_radius =
                static_cast<f64>(std::max(vegetation.clearing_radius, 0.0f)) / voxel::voxel_size};
}

void register_vegetation_types(reflect::TypeRegistry& types) {
    if (types.find<math::Vec3>() == nullptr) {
        types.add<math::Vec3>("Vec3")
            .field("x", &math::Vec3::x)
            .field("y", &math::Vec3::y)
            .field("z", &math::Vec3::z);
    }
    if (types.find<math::DVec3>() == nullptr) {
        types.add<math::DVec3>("DVec3")
            .field("x", &math::DVec3::x)
            .field("y", &math::DVec3::y)
            .field("z", &math::DVec3::z);
    }
    if (types.find<Vegetation>() == nullptr) {
        types.add<Vegetation>("Vegetation")
            .replicated()
            .field("enabled", &Vegetation::enabled)
            .field("density", &Vegetation::density)
            .range(0.0, 4.0, 0.01)
            .field("seed", &Vegetation::seed)
            .field("grass", &Vegetation::grass)
            .field("clearing", &Vegetation::clearing)
            .field("clearing_radius", &Vegetation::clearing_radius)
            .range(0.0, 1000.0, 0.5);
    }
    if (types.find<PlantShape>() == nullptr) {
        types.add<PlantShape>("PlantShape")
            .value("Bush", PlantShape::Bush)
            .value("Broadleaf", PlantShape::Broadleaf)
            .value("Conifer", PlantShape::Conifer);
    }
    if (types.find<VegetationKind>() == nullptr) {
        types.add<VegetationKind>("VegetationKind")
            .field("name", &VegetationKind::name)
            .field("shape", &VegetationKind::shape)
            .field("model", &VegetationKind::model)
            .hint(reflect::Hint::Asset)
            .field("spacing", &VegetationKind::spacing)
            .range(0.5, 100.0, 0.1)
            .field("density", &VegetationKind::density)
            .range(0.0, 1.0, 0.01)
            .field("materials", &VegetationKind::materials)
            .field("max_slope", &VegetationKind::max_slope)
            .range(0.0, 90.0, 0.5)
            .field("cluster_scale", &VegetationKind::cluster_scale)
            .range(0.0, 1000.0, 1.0)
            .field("cluster", &VegetationKind::cluster)
            .range(0.0, 1.0, 0.01)
            .field("min_scale", &VegetationKind::min_scale)
            .range(0.1, 4.0, 0.01)
            .field("max_scale", &VegetationKind::max_scale)
            .range(0.1, 4.0, 0.01)
            .field("max_level", &VegetationKind::max_level)
            .range(0.0, 2.0, 1.0)
            .field("height", &VegetationKind::height)
            .range(0.1, 60.0, 0.1)
            .field("trunk_radius", &VegetationKind::trunk_radius)
            .range(0.0, 2.0, 0.01)
            .field("trunk_height", &VegetationKind::trunk_height)
            .range(0.0, 30.0, 0.1)
            .field("sway", &VegetationKind::sway)
            .range(0.0, 4.0, 0.01)
            .field("color", &VegetationKind::color)
            .hint(reflect::Hint::Color)
            .field("trunk_color", &VegetationKind::trunk_color)
            .hint(reflect::Hint::Color);
    }
    if (types.find<GrassDesc>() == nullptr) {
        types.add<GrassDesc>("GrassDesc")
            .field("enabled", &GrassDesc::enabled)
            .field("materials", &GrassDesc::materials)
            .field("density", &GrassDesc::density)
            .range(0.0, 200.0, 0.5)
            .field("height", &GrassDesc::height)
            .range(0.01, 3.0, 0.01)
            .field("width", &GrassDesc::width)
            .range(0.005, 0.5, 0.005)
            .field("max_slope", &GrassDesc::max_slope)
            .range(0.0, 90.0, 0.5)
            .field("color_base", &GrassDesc::color_base)
            .hint(reflect::Hint::Color)
            .field("color_tip", &GrassDesc::color_tip)
            .hint(reflect::Hint::Color)
            .field("sway", &GrassDesc::sway)
            .range(0.0, 4.0, 0.01);
    }
}

Result<VegetationTable> parse_vegetation(std::string_view text) {
    auto root = json::parse(text);
    if (!root) {
        return std::unexpected(
            std::format("Zeile {}: {}", root.error().line, root.error().message));
    }
    const json::Value* format = root->find("format");
    if (format == nullptr || format->string() == nullptr ||
        *format->string() != vegetation_format) {
        return std::unexpected(std::format("Kein Format \"{}\"", vegetation_format));
    }
    const reflect::TypeRegistry types = vegetation_types();
    VegetationTable table;
    if (const json::Value* grass = root->find("grass"); grass != nullptr) {
        if (auto read = serialize::from_json(*grass, table.grass, types); !read) {
            return std::unexpected(std::format("Gras: {}", read.error()));
        }
    }
    const json::Value* list = root->find("kinds");
    if (list == nullptr || list->array() == nullptr) {
        return std::unexpected(std::string{"Schlüssel \"kinds\" mit einer Liste fehlt"});
    }
    if (list->array()->size() > max_vegetation_kinds) {
        return std::unexpected(std::format("Mehr als {} Pflanzenarten", max_vegetation_kinds));
    }
    for (const json::Value& entry : *list->array()) {
        VegetationKind kind;
        if (auto read = serialize::from_json(entry, kind, types); !read) {
            return std::unexpected(std::format("Art {}: {}", table.kinds.size(), read.error()));
        }
        table.kinds.push_back(std::move(kind));
    }
    return table;
}

std::string write_vegetation(const VegetationTable& table) {
    const reflect::TypeRegistry types = vegetation_types();
    json::Array kinds;
    for (const VegetationKind& kind : table.kinds) {
        kinds.push_back(serialize::to_json(kind, types));
    }
    json::Value root;
    root["format"] = vegetation_format;
    root["version"] = vegetation_version;
    root["grass"] = serialize::to_json(table.grass, types);
    root["kinds"] = json::Value{std::move(kinds)};
    return json::write(root);
}

Result<VegetationTable> load_vegetation_file(std::string_view path) {
    auto text = filesystem::read_text(path);
    if (!text) {
        return std::unexpected(text.error());
    }
    auto table = parse_vegetation(*text);
    if (!table) {
        return std::unexpected(std::format("{}: {}", path, table.error()));
    }
    return table;
}

Result<void> save_vegetation_file(const VegetationTable& table, std::string_view path) {
    return filesystem::write_text(path, write_vegetation(table));
}

} // namespace ngine::world
