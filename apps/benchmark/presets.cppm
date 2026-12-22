module;

#include <array>
#include <expected>
#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// Vorgaben des Benchmarks (R7.2): Auflösung, Qualitätsstufe und Anteil der Auflösung, in dem die
// Szene vor dem Hochskalieren (TAAU) rechnet. Als Daten in assets/benchmark/vorgaben.json:
//
//   { "format": "ngine.benchmark-presets", "version": 1,
//     "presets": [ { "name": "1080p Hoch", "width": 1920, "height": 1080, "quality": "hoch" },
//                  { "name": "4K Hochskaliert", "width": 3840, "height": 2160, "quality": "hoch",
//                    "scene_scale": 0.5 } ] }
//
// Die Stufe steht als Text wie bei --quality der Sandbox (niedrig, mittel, hoch, ultra); die App
// prüft sie, damit diese Bibliothek ohne Renderer auskommt.
export module benchmark.presets;

import ngine.core;
import ngine.serialize;

namespace benchmark {

using namespace ngine;

export inline constexpr std::string_view presets_file_format = "ngine.benchmark-presets";
export inline constexpr i64 presets_file_version = 1;

export struct Preset {
    std::string name;
    u32 width = 1920;
    u32 height = 1080;
    std::string quality = "hoch";
    // Anteil der Auflösung für die Szene (0,25 bis 1); darunter skaliert TAAU hoch.
    f64 scene_scale = 1.0;
};

// Liest alle Vorgaben; Namen sind eindeutig, Auflösungen von 64 bis 16 384 Pixeln.
export [[nodiscard]] std::expected<std::vector<Preset>, std::string>
parse_presets(const json::Value& value) {
    const json::Value* format = value.find("format");
    if (format == nullptr || format->string() == nullptr ||
        *format->string() != presets_file_format) {
        return std::unexpected(std::format("Vorgaben: format muss {} sein", presets_file_format));
    }
    const json::Value* version = value.find("version");
    if (version == nullptr || version->to_i64() != presets_file_version) {
        return std::unexpected(std::format("Vorgaben: version {} erwartet", presets_file_version));
    }
    const json::Value* list = value.find("presets");
    if (list == nullptr || list->array() == nullptr || list->array()->empty()) {
        return std::unexpected("Vorgaben: presets fehlt oder ist leer");
    }
    std::vector<Preset> presets;
    for (const json::Value& entry : *list->array()) {
        Preset preset;
        const json::Value* name = entry.find("name");
        if (name == nullptr || name->string() == nullptr || name->string()->empty()) {
            return std::unexpected("Vorgaben: jede Vorgabe braucht einen Namen");
        }
        preset.name = *name->string();
        const std::string where = "Vorgabe " + preset.name;
        for (const Preset& other : presets) {
            if (other.name == preset.name) {
                return std::unexpected(where + ": Name doppelt");
            }
        }
        const std::array<std::pair<std::string_view, u32*>, 2> sizes{
            {{"width", &preset.width}, {"height", &preset.height}}};
        for (const auto& [key, target] : sizes) {
            const json::Value* size = entry.find(key);
            const auto pixels = size != nullptr ? size->to_u64() : std::nullopt;
            if (!pixels || *pixels < 64 || *pixels > 16384) {
                return std::unexpected(
                    std::format("{}: {} muss eine ganze Zahl von 64 bis 16384 sein", where, key));
            }
            *target = static_cast<u32>(*pixels);
        }
        if (const json::Value* quality = entry.find("quality")) {
            if (quality->string() == nullptr) {
                return std::unexpected(where + ": quality muss Text sein");
            }
            preset.quality = *quality->string();
        }
        if (const json::Value* scale = entry.find("scene_scale")) {
            const auto number = scale->to_f64();
            if (!number || !(*number >= 0.25 && *number <= 1.0)) {
                return std::unexpected(where + ": scene_scale muss zwischen 0.25 und 1 liegen");
            }
            preset.scene_scale = *number;
        }
        presets.push_back(std::move(preset));
    }
    return presets;
}

} // namespace benchmark
