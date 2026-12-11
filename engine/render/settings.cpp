module;

#include <cctype>
#include <optional>
#include <string>
#include <string_view>

module ngine.render;

import ngine.core;

namespace ngine::render {

RenderSettings quality_settings(Quality quality) {
    RenderSettings settings{.quality = quality};
    switch (quality) {
    case Quality::Low:
        settings.shadow_resolution = 1024;
        settings.bloom_levels = 4;
        break;
    case Quality::Medium: settings.shadow_resolution = 1536; break;
    case Quality::High: settings.shadow_resolution = 2048; break;
    case Quality::Ultra:
        settings.shadow_resolution = 4096;
        settings.bloom_levels = 7;
        break;
    }
    return settings;
}

std::string_view quality_name(Quality quality) {
    switch (quality) {
    case Quality::Low: return "niedrig";
    case Quality::Medium: return "mittel";
    case Quality::High: return "hoch";
    case Quality::Ultra: return "ultra";
    }
    return "hoch";
}

std::optional<Quality> parse_quality(std::string_view text) {
    std::string lower;
    lower.reserve(text.size());
    for (const char c : text) {
        lower.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    }
    if (lower == "niedrig" || lower == "low" || lower == "0") {
        return Quality::Low;
    }
    if (lower == "mittel" || lower == "medium" || lower == "1") {
        return Quality::Medium;
    }
    if (lower == "hoch" || lower == "high" || lower == "2") {
        return Quality::High;
    }
    if (lower == "ultra" || lower == "3") {
        return Quality::Ultra;
    }
    return std::nullopt;
}

} // namespace ngine::render
