module;

#include <algorithm>
#include <cmath>
#include <expected>
#include <format>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// Szene des Benchmarks als Daten (R7.2): Welt, Eingriffe ins Terrain und Kameraflug in einer
// JSON-Datei unter assets/benchmark/. Neue Szenen brauchen keinen Code.
//
//   {
//     "format": "ngine.benchmark-scene",
//     "version": 1,
//     "title": "Valley by day",
//     "heights": "ground",
//     "world": { "format": "ngine.scene", "version": 1, "entities": [ ... ] },
//     "edits": [ { "mode": "remove", "from": [x, y, z], "to": [x, y, z], "radius": 4 } ],
//     "path": [ { "t": 0, "eye": [x, y, z], "target": [x, y, z] }, ... ]
//   }
//
// "world" ist eine Szene der Engine (scene::load_scene(), WORLD-05): Terrain, Himmel, Lichter und
// was sonst reflektiert ist; fehlende Felder behalten ihre Vorgaben. Mit "heights": "ground"
// (Vorgabe) zählt y in Metern über dem Boden an derselben Stelle (x, z), mit "absolute" in der
// Welt; so bleibt ein Flug über dem Boden, auch wenn sich der Generator ändert. Eingriffe sind
// Kugeln
// ("at") oder Reihen von Kugeln auf einer Strecke ("from", "to", "spacing" in Metern, Vorgabe die
// Hälfte des Radius), etwa für einen Stollen; Radius in Metern. Mit "stress" steigert die Szene
// eine Last in Stufen (benchmark.stress).
export module benchmark.scene;

import ngine.core;
import ngine.math;
import ngine.serialize;
import benchmark.path;
import benchmark.stress;

namespace benchmark {

using namespace ngine;
using math::DVec3;

export inline constexpr std::string_view scene_file_format = "ngine.benchmark-scene";
export inline constexpr i64 scene_file_version = 1;

export enum class EditMode : u8 { Remove, Add };

// Eingriff ins Terrain: Kugeln mit radius von from bis to im Abstand spacing (eine Kugel, wenn
// from gleich to ist); Lage wie in der Datei.
export struct SceneEdit {
    EditMode mode = EditMode::Remove;
    DVec3 from;
    DVec3 to;
    f64 radius = 3.0;
    f64 spacing = 1.5;
    // Material neuer Samples (nur Add).
    u8 material = 2;
};

// Eine Kugel in der Welt (nach resolve_edits()).
export struct SphereEdit {
    EditMode mode = EditMode::Remove;
    DVec3 center;
    f64 radius = 3.0;
    u8 material = 2;
};

// Höchstens so viele Kugeln je Strecke.
export inline constexpr usize max_edit_spheres = 10'000;

export struct SceneDesc {
    std::string title;
    // Höhen über dem Boden statt in der Welt.
    bool heights_above_ground = true;
    // Szene der Engine im Format ngine.scene.
    json::Value world;
    std::vector<SceneEdit> edits;
    // Stützpunkte wie in der Datei (Höhen noch nicht aufgelöst).
    std::vector<PathKey> path;
    // Nur Stresstests.
    std::optional<StressDesc> stress;
};

namespace {

std::expected<DVec3, std::string> vector_of(const json::Value& object, std::string_view key,
                                            std::string_view where) {
    const json::Value* value = object.find(key);
    const json::Array* array = value != nullptr ? value->array() : nullptr;
    if (array == nullptr || array->size() != 3) {
        return std::unexpected(std::format("{}: {} must be [x, y, z]", where, key));
    }
    DVec3 result;
    f64* parts[] = {&result.x, &result.y, &result.z};
    for (usize i = 0; i < 3; ++i) {
        const auto number = (*array)[i].to_f64();
        if (!number || !std::isfinite(*number)) {
            return std::unexpected(std::format("{}: {} contains no number", where, key));
        }
        *parts[i] = *number;
    }
    return result;
}

std::expected<f64, std::string> number_of(const json::Value& object, std::string_view key,
                                          std::optional<f64> fallback, std::string_view where) {
    const json::Value* value = object.find(key);
    if (value == nullptr && fallback) {
        return *fallback;
    }
    const auto number = value != nullptr ? value->to_f64() : std::nullopt;
    if (!number || !std::isfinite(*number)) {
        return std::unexpected(std::format("{}: {} must be a number", where, key));
    }
    return *number;
}

std::expected<void, std::string> parse_edit(const json::Value& value, usize index,
                                            std::vector<SceneEdit>& edits) {
    const std::string where = std::format("Edit {}", index + 1);
    const json::Value* mode_value = value.find("mode");
    const std::string* mode = mode_value != nullptr ? mode_value->string() : nullptr;
    if (mode == nullptr || (*mode != "remove" && *mode != "add")) {
        return std::unexpected(where + ": mode must be remove or add");
    }
    const auto radius = number_of(value, "radius", std::nullopt, where);
    if (!radius) {
        return std::unexpected(radius.error());
    }
    if (*radius <= 0.0 || *radius > 64.0) {
        return std::unexpected(where + ": radius must be between 0 and 64 m");
    }
    const auto material = number_of(value, "material", 2.0, where);
    if (!material || *material < 0.0 || *material > 255.0) {
        return std::unexpected(where + ": material must be a number from 0 to 255");
    }
    const bool single = value.find("at") != nullptr;
    const auto from = vector_of(value, single ? "at" : "from", where);
    const auto to = vector_of(value, single ? "at" : "to", where);
    const auto spacing = number_of(value, "spacing", *radius * 0.5, where);
    if (!from || !to || !spacing) {
        return std::unexpected(!from ? from.error() : !to ? to.error() : spacing.error());
    }
    if (*spacing < *radius * 0.05) {
        return std::unexpected(where + ": spacing must be at least 5 % of the radius");
    }
    edits.push_back({.mode = *mode == "remove" ? EditMode::Remove : EditMode::Add,
                     .from = *from,
                     .to = *to,
                     .radius = *radius,
                     .spacing = *spacing,
                     .material = static_cast<u8>(*material)});
    return {};
}

} // namespace

// Liest eine Szene; Fehler nennen die Stelle. Der Flug braucht mindestens zwei Stützpunkte mit
// steigender Zeit ab 0.
export [[nodiscard]] std::expected<SceneDesc, std::string> parse_scene(const json::Value& value) {
    if (value.object() == nullptr) {
        return std::unexpected("Scene: expected a JSON object");
    }
    const json::Value* format = value.find("format");
    if (format == nullptr || format->string() == nullptr ||
        *format->string() != scene_file_format) {
        return std::unexpected(std::format("Scene: format must be {}", scene_file_format));
    }
    const json::Value* version = value.find("version");
    if (version == nullptr || version->to_i64() != scene_file_version) {
        return std::unexpected(std::format("Scene: version {} expected", scene_file_version));
    }
    SceneDesc scene;
    if (const json::Value* title = value.find("title"); title != nullptr && title->string()) {
        scene.title = *title->string();
    }
    if (const json::Value* heights = value.find("heights")) {
        const std::string* text = heights->string();
        if (text == nullptr || (*text != "ground" && *text != "absolute")) {
            return std::unexpected("Scene: heights must be ground or absolute");
        }
        scene.heights_above_ground = *text == "ground";
    }
    const json::Value* world = value.find("world");
    if (world == nullptr || world->object() == nullptr) {
        return std::unexpected("Scene: world is missing (a scene in the format ngine.scene)");
    }
    scene.world = *world;
    if (const json::Value* edits = value.find("edits")) {
        if (edits->array() == nullptr) {
            return std::unexpected("Scene: edits must be an array");
        }
        for (usize i = 0; i < edits->array()->size(); ++i) {
            if (auto parsed = parse_edit((*edits->array())[i], i, scene.edits); !parsed) {
                return std::unexpected(parsed.error());
            }
        }
    }
    const json::Value* path = value.find("path");
    if (path == nullptr || path->array() == nullptr || path->array()->size() < 2) {
        return std::unexpected("Scene: path needs at least two control points");
    }
    for (usize i = 0; i < path->array()->size(); ++i) {
        const json::Value& key = (*path->array())[i];
        const std::string where = std::format("Control point {}", i + 1);
        const auto time = number_of(key, "t", std::nullopt, where);
        const auto eye = vector_of(key, "eye", where);
        const auto target = vector_of(key, "target", where);
        if (!time || !eye || !target) {
            return std::unexpected(!time ? time.error() : !eye ? eye.error() : target.error());
        }
        const f64 previous = scene.path.empty() ? -1.0 : scene.path.back().time;
        if (scene.path.empty() ? *time != 0.0 : *time <= previous) {
            return std::unexpected(where + ": t starts at 0 and must increase");
        }
        scene.path.push_back({.time = *time, .eye = *eye, .target = *target});
    }
    if (const json::Value* stress = value.find("stress")) {
        auto parsed = parse_stress(*stress);
        if (!parsed) {
            return std::unexpected("Scene: " + parsed.error());
        }
        if (parsed->kind == StressKind::Players || parsed->kind == StressKind::Hosting) {
            return std::unexpected("Scene: players and hosting belong into benchmark/server and "
                                   "benchmark/host, not into a scene");
        }
        scene.stress = *std::move(parsed);
    }
    return scene;
}

// Höhe des Bodens in Metern (Welt) an der Stelle (x, z).
export using GroundHeight = std::function<f64(f64 x, f64 z)>;

// Lage in der Welt: mit heights_above_ground plus Höhe des Bodens an derselben Stelle.
export [[nodiscard]] DVec3 resolve_point(const SceneDesc& scene, DVec3 point,
                                         const GroundHeight& ground) {
    return scene.heights_above_ground ? DVec3{point.x, point.y + ground(point.x, point.z), point.z}
                                      : point;
}

// Alle Eingriffe als Kugeln in der Welt, in der Reihenfolge der Datei. Die Enden einer Strecke
// werden aufgelöst, dazwischen läuft sie gerade (ein Stollen folgt nicht dem Boden darüber).
export [[nodiscard]] std::vector<SphereEdit> resolve_edits(const SceneDesc& scene,
                                                           const GroundHeight& ground) {
    std::vector<SphereEdit> spheres;
    for (const SceneEdit& edit : scene.edits) {
        const DVec3 from = resolve_point(scene, edit.from, ground);
        const DVec3 to = resolve_point(scene, edit.to, ground);
        const f64 steps_wanted = std::ceil(math::length(to - from) / edit.spacing);
        const auto steps =
            static_cast<usize>(std::min(steps_wanted, static_cast<f64>(max_edit_spheres - 1)));
        for (usize step = 0; step <= steps; ++step) {
            const f64 w = steps == 0 ? 0.0 : static_cast<f64>(step) / static_cast<f64>(steps);
            spheres.push_back({.mode = edit.mode,
                               .center = from * (1.0 - w) + to * w,
                               .radius = edit.radius,
                               .material = edit.material});
        }
    }
    return spheres;
}

// Setzt die Sichtweite aller Terrains der Welt (Terrain::view_distance in Metern), z. B. für
// schwache GPUs oder die CI. Liefert, wie viele Terrains es waren.
export usize override_view_distance(SceneDesc& scene, f64 meters) {
    const auto member = [](json::Value& object, std::string_view key) -> json::Value* {
        json::Object* members = object.object();
        if (members == nullptr) {
            return nullptr;
        }
        const auto found = std::ranges::find(*members, key, &json::Member::key);
        return found != members->end() ? &found->value : nullptr;
    };
    json::Value* entities = member(scene.world, "entities");
    if (entities == nullptr || entities->array() == nullptr) {
        return 0;
    }
    usize count = 0;
    for (json::Value& entity : *entities->array()) {
        json::Value* components = member(entity, "components");
        json::Value* terrain = components != nullptr ? member(*components, "Terrain") : nullptr;
        if (terrain != nullptr && terrain->object() != nullptr) {
            (*terrain)["view_distance"] = meters;
            ++count;
        }
    }
    return count;
}

export [[nodiscard]] CameraPath resolve_path(const SceneDesc& scene, const GroundHeight& ground) {
    std::vector<PathKey> keys;
    keys.reserve(scene.path.size());
    for (const PathKey& key : scene.path) {
        keys.push_back({.time = key.time,
                        .eye = resolve_point(scene, key.eye, ground),
                        .target = resolve_point(scene, key.target, ground)});
    }
    return CameraPath{std::move(keys)};
}

} // namespace benchmark
