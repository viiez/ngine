module;

#include <algorithm>
#include <charconv>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

module ngine.platform;

import ngine.core;

namespace ngine::platform::detail {

namespace {

std::string_view trim(std::string_view text) {
    const auto first = text.find_first_not_of(" \t\r");
    if (first == std::string_view::npos) {
        return {};
    }
    const auto last = text.find_last_not_of(" \t\r");
    return text.substr(first, last - first + 1);
}

// Ruft visit(schlüssel, wert) für jede Zeile der Form „schlüssel <trenner> wert“.
template <typename Visit>
void for_each_entry(std::string_view text, char separator, Visit visit) {
    while (!text.empty()) {
        const auto end = text.find('\n');
        const std::string_view line = text.substr(0, end);
        text = end == std::string_view::npos ? std::string_view{} : text.substr(end + 1);
        const auto at = line.find(separator);
        if (at != std::string_view::npos) {
            visit(trim(line.substr(0, at)), trim(line.substr(at + 1)));
        }
    }
}

bool has_word(std::string_view words, std::string_view word) {
    while (!words.empty()) {
        const auto end = words.find(' ');
        if (words.substr(0, end) == word) {
            return true;
        }
        words = end == std::string_view::npos ? std::string_view{} : words.substr(end + 1);
    }
    return false;
}

u64 to_u64(std::string_view text) {
    u64 value = 0;
    std::from_chars(text.data(), text.data() + text.size(), value);
    return value;
}

// Wert aus os-release, ohne Anführungszeichen.
std::string unquote(std::string_view value) {
    if (value.size() >= 2 && (value.front() == '"' || value.front() == '\'') &&
        value.back() == value.front()) {
        value = value.substr(1, value.size() - 2);
    }
    return std::string{value};
}

} // namespace

CpuInfo parse_cpuinfo(std::string_view text) {
    CpuInfo info;
    std::string_view flags;
    // Kerne als Paare aus Sockel und Kern; ARM nennt beides nicht.
    std::set<std::pair<u64, u64>> cores;
    u64 physical_id = 0;
    for_each_entry(text, ':', [&](std::string_view key, std::string_view value) {
        if (key == "processor") {
            ++info.logical_cores;
        } else if ((key == "model name" || key == "Model") && info.model.empty()) {
            // „Model“: ARM-Boards wie der Raspberry Pi nennen nur das Gerät.
            info.model = std::string{value};
        } else if ((key == "flags" || key == "Features") && flags.empty()) {
            flags = value;
        } else if (key == "physical id") {
            physical_id = to_u64(value);
        } else if (key == "core id") {
            cores.emplace(physical_id, to_u64(value));
        }
    });
    info.physical_cores = cores.empty() ? info.logical_cores : static_cast<u32>(cores.size());

    // Namen von Linux auf die Namen in simd_feature_names.
    constexpr std::pair<std::string_view, std::string_view> linux_names[] = {
        {"sse4_2", "sse4.2"},   {"avx", "avx"},    {"avx2", "avx2"},
        {"avx512f", "avx512f"}, {"asimd", "neon"}, {"sve", "sve"}};
    for (const std::string_view name : simd_feature_names) {
        const auto* entry = std::ranges::find(
            linux_names, name, &std::pair<std::string_view, std::string_view>::second);
        if (entry != std::ranges::end(linux_names) && has_word(flags, entry->first)) {
            info.simd_features.emplace_back(name);
        }
    }
    return info;
}

u64 parse_meminfo_total(std::string_view text) {
    u64 bytes = 0;
    for_each_entry(text, ':', [&](std::string_view key, std::string_view value) {
        if (key == "MemTotal") {
            // Angabe in kB, gemeint sind KiB.
            bytes = to_u64(value) * 1024;
        }
    });
    return bytes;
}

ProcessMemory parse_process_status(std::string_view text) {
    ProcessMemory memory;
    for_each_entry(text, ':', [&](std::string_view key, std::string_view value) {
        // Angaben in kB, gemeint sind KiB.
        if (key == "VmRSS") {
            memory.resident_bytes = to_u64(value) * 1024;
        } else if (key == "VmHWM") {
            memory.peak_resident_bytes = to_u64(value) * 1024;
        }
    });
    return memory;
}

std::string parse_os_release_name(std::string_view text) {
    std::string pretty;
    std::string name;
    std::string version;
    for_each_entry(text, '=', [&](std::string_view key, std::string_view value) {
        if (key == "PRETTY_NAME") {
            pretty = unquote(value);
        } else if (key == "NAME") {
            name = unquote(value);
        } else if (key == "VERSION") {
            version = unquote(value);
        }
    });
    if (!pretty.empty()) {
        return pretty;
    }
    return version.empty() ? name : name + " " + version;
}

} // namespace ngine::platform::detail
