module;

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <expected>
#include <format>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

// Bericht des Benchmarks (R7.2): Hardware, Regeln und je Szene die Bildzeit jedes Frames aller
// Läufe. Kennzahlen und Punktzahl werden aus den Bildzeiten berechnet, nicht gespeichert, damit
// --compare einen alten Bericht mit anderen Regeln auswerten kann. Als JSON zum Speichern und
// Vergleichen, als Markdown zum Lesen (Doku, CI).
export module benchmark.report;

import ngine.core;
import ngine.filesystem;
import ngine.platform;
import ngine.profile;
import ngine.serialize;
import benchmark.rules;

namespace benchmark {

using namespace ngine;

// Version des Formats; steigt, wenn sich die Bedeutung eines Felds ändert.
export inline constexpr u32 report_format_version = 1;

// Kennzahlen je Szene (Plan R7.2, Kennzahlen).
export enum class Metric : u8 {
    AverageFps,
    Low1Fps,
    Low01Fps,
    P50Ms,
    P95Ms,
    P99Ms,
    P999Ms,
    MaxMs,
};

export inline constexpr std::array all_metrics = {
    Metric::AverageFps, Metric::Low1Fps, Metric::Low01Fps, Metric::P50Ms,
    Metric::P95Ms,      Metric::P99Ms,   Metric::P999Ms,   Metric::MaxMs,
};

// Name in JSON und Markdown.
export [[nodiscard]] std::string_view metric_name(Metric metric) noexcept {
    switch (metric) {
    case Metric::AverageFps: return "fps";
    case Metric::Low1Fps: return "low_1_fps";
    case Metric::Low01Fps: return "low_0.1_fps";
    case Metric::P50Ms: return "p50_ms";
    case Metric::P95Ms: return "p95_ms";
    case Metric::P99Ms: return "p99_ms";
    case Metric::P999Ms: return "p99.9_ms";
    case Metric::MaxMs: return "max_ms";
    }
    return "fps";
}

// Bilder pro Sekunde: mehr ist besser; Bildzeiten: weniger ist besser.
export [[nodiscard]] bool higher_is_better(Metric metric) noexcept {
    return metric == Metric::AverageFps || metric == Metric::Low1Fps || metric == Metric::Low01Fps;
}

export [[nodiscard]] f64 metric_value(const profile::FrameTimeSummary& summary,
                                      Metric metric) noexcept {
    switch (metric) {
    case Metric::AverageFps: return summary.average_fps;
    case Metric::Low1Fps: return summary.low_1_fps;
    case Metric::Low01Fps: return summary.low_01_fps;
    case Metric::P50Ms: return summary.p50_ms;
    case Metric::P95Ms: return summary.p95_ms;
    case Metric::P99Ms: return summary.p99_ms;
    case Metric::P999Ms: return summary.p999_ms;
    case Metric::MaxMs: return summary.max_ms;
    }
    return 0.0;
}

// Die Grafikkarte, wie rhi::Capabilities sie beschreibt. Eigene Struktur, damit Bericht und
// Vergleich ohne RHI auskommen (Server, Tests).
export struct GpuInfo {
    std::string name;
    u32 vendor_id = 0;
    u32 device_id = 0;
    std::string driver;
    std::string api_version;
    u64 memory_bytes = 0;
};

export struct Hardware {
    platform::SystemInfo system;
    GpuInfo gpu;
};

// Zeit je Name (Abschnitt der CPU oder Pass der GPU) für jeden Frame eines Laufs, in ms. Zeilen
// sind Frames: ms[frame * names.size() + spalte].
export struct Breakdown {
    std::vector<std::string> names;
    std::vector<f64> ms;

    [[nodiscard]] bool empty() const noexcept {
        return names.empty() || ms.empty();
    }
    [[nodiscard]] std::span<const f64> frame(usize index) const noexcept {
        return std::span{ms}.subspan(index * names.size(), names.size());
    }
};

export struct Run {
    // Bildzeit jedes gemessenen Frames in ms auf der Uhr der GPU (frame_time() in
    // benchmark.record), ohne Aufwärmen.
    std::vector<f64> frame_ms;
    // Leer, wenn nicht gemessen; sonst ein Eintrag je Frame wie frame_ms.
    Breakdown cpu;
    Breakdown gpu;
    // Prüfsumme der Kamera über alle Frames (hash_pose()): gleich, wenn zwei Läufe dieselben
    // Frames gezeichnet haben; 0, wenn nicht gemessen.
    u64 camera_hash = 0;
    // Summe der Zeit, die der Zeichner auf das Terrain gewartet hat (nur feste Zeitbasis), und
    // wie viele Frames gewartet haben. In frame_ms steckt davon nichts, was die GPU stillstand.
    f64 terrain_wait_ms = 0.0;
    u32 terrain_wait_frames = 0;
    // Höchster belegter Grafikspeicher im Lauf und belegter Arbeitsspeicher am Ende (0 =
    // unbekannt).
    u64 gpu_memory_bytes = 0;
    u64 ram_bytes = 0;
};

export struct SceneResult {
    std::string scene;
    std::vector<Run> runs;
    // Laden der Szene bis zum ersten fertigen Frame (Welt, Terrain, Eingriffe, Assets).
    f64 load_ms = 0.0;
};

export struct Report {
    std::string engine_version;
    // Vorgabe (z. B. „1080p Hoch“) und Zeitbasis („fest“ oder „echtzeit“).
    std::string preset;
    std::string time_base;
    // Einstellungen der Vorgabe oder der freien Wahl.
    u32 width = 0;
    u32 height = 0;
    std::string quality;
    f64 scene_scale = 1.0;
    // Sichtweite des Terrains in Metern, wenn sie die Szenen überschreibt (--view), sonst 0.
    f64 view_distance = 0.0;
    // Start der App bis Gerät und Renderer bereit sind.
    f64 startup_ms = 0.0;
    Rules rules;
    Hardware hardware;
    std::vector<SceneResult> scenes;
};

// Eine Kennzahl einer Szene über alle Läufe: zusammengefasst nach den Regeln, mit Streuung.
export struct MetricStats {
    f64 value = 0.0;
    f64 spread = 0.0;
};

export [[nodiscard]] MetricStats scene_metric(const SceneResult& scene, Metric metric,
                                              const Rules& rules) {
    std::vector<f64> values;
    values.reserve(scene.runs.size());
    for (const Run& run : scene.runs) {
        values.push_back(metric_value(profile::summarize_frame_times(run.frame_ms), metric));
    }
    return {.value = aggregate(values, rules.aggregate, higher_is_better(metric)),
            .spread = spread(values)};
}

// Punktzahl: 10 × geometrisches Mittel der Bilder pro Sekunde aller Szenen (100 Bilder pro Sekunde
// überall ergeben 1 000 Punkte). Jede Szene zählt relativ gleich. Ohne Szenen oder mit einer Szene
// ohne Frames: 0.
export [[nodiscard]] f64 score(std::span<const SceneResult> scenes, const Rules& rules) {
    if (scenes.empty()) {
        return 0.0;
    }
    f64 log_sum = 0.0;
    for (const SceneResult& scene : scenes) {
        const f64 fps = scene_metric(scene, Metric::AverageFps, rules).value;
        if (!(fps > 0.0)) {
            return 0.0;
        }
        log_sum += std::log(fps);
    }
    return 10.0 * std::exp(log_sum / static_cast<f64>(scenes.size()));
}

namespace {

json::Value numbers(std::span<const f64> values) {
    json::Value array{json::Array{}};
    array.array()->reserve(values.size());
    for (const f64 value : values) {
        array.push_back(value);
    }
    return array;
}

json::Value strings(std::span<const std::string> values) {
    json::Value array{json::Array{}};
    for (const std::string& value : values) {
        array.push_back(value);
    }
    return array;
}

// Zeiten eines Frames als Objekt Name → ms.
json::Value frame_breakdown(const Breakdown& breakdown, usize frame) {
    json::Value object{json::Object{}};
    const auto times = breakdown.frame(frame);
    for (usize i = 0; i < times.size(); ++i) {
        object[breakdown.names[i]] = times[i];
    }
    return object;
}

json::Value summary_json(const profile::FrameTimeSummary& summary) {
    json::Value value;
    value["frames"] = summary.frames;
    value["total_ms"] = summary.total_ms;
    for (const Metric metric : all_metrics) {
        value[metric_name(metric)] = metric_value(summary, metric);
    }
    return value;
}

json::Value hardware_json(const Hardware& hardware) {
    json::Value value;
    json::Value& cpu = value["cpu"];
    cpu["model"] = hardware.system.cpu.model;
    cpu["physical_cores"] = hardware.system.cpu.physical_cores;
    cpu["logical_cores"] = hardware.system.cpu.logical_cores;
    cpu["simd"] = strings(hardware.system.cpu.simd_features);
    value["memory_bytes"] = hardware.system.memory_bytes;
    value["os"] = hardware.system.os;
    json::Value& gpu = value["gpu"];
    gpu["name"] = hardware.gpu.name;
    gpu["vendor_id"] = hardware.gpu.vendor_id;
    gpu["device_id"] = hardware.gpu.device_id;
    gpu["driver"] = hardware.gpu.driver;
    gpu["api_version"] = hardware.gpu.api_version;
    gpu["memory_bytes"] = hardware.gpu.memory_bytes;
    return value;
}

} // namespace

// Anzahl der langsamsten Frames je Lauf, die der Bericht mit Aufschlüsselung nennt (TD-96).
export inline constexpr u32 slowest_frame_count = 10;

// Als JSON. Mit detail stehen die Zeiten je Abschnitt und Pass für jeden Frame darin, sonst nur
// für die langsamsten Frames. Die Kennzahlen je Lauf stehen zum Lesen dabei; report_from_json
// rechnet sie neu.
export [[nodiscard]] json::Value to_json(const Report& report, bool detail) {
    json::Value value;
    value["format"] = report_format_version;
    value["engine_version"] = report.engine_version;
    value["preset"] = report.preset;
    value["time_base"] = report.time_base;
    json::Value& settings = value["settings"];
    settings["width"] = report.width;
    settings["height"] = report.height;
    settings["quality"] = report.quality;
    settings["scene_scale"] = report.scene_scale;
    settings["view_distance"] = report.view_distance;
    value["startup_ms"] = report.startup_ms;
    value["rules"] = to_json(report.rules);
    value["hardware"] = hardware_json(report.hardware);
    value["score"] = score(report.scenes, report.rules);
    json::Value& scenes = value["scenes"];
    scenes = json::Value{json::Array{}};
    for (const SceneResult& scene : report.scenes) {
        json::Value scene_value;
        scene_value["scene"] = scene.scene;
        scene_value["load_ms"] = scene.load_ms;
        json::Value& metrics = scene_value["metrics"];
        for (const Metric metric : all_metrics) {
            const MetricStats stats = scene_metric(scene, metric, report.rules);
            json::Value& entry = metrics[metric_name(metric)];
            entry["value"] = stats.value;
            entry["spread"] = stats.spread;
        }
        json::Value& runs = scene_value["runs"];
        runs = json::Value{json::Array{}};
        for (const Run& run : scene.runs) {
            json::Value run_value;
            run_value["summary"] = summary_json(profile::summarize_frame_times(run.frame_ms));
            // Als Text: JSON-Zahlen über 2^53 verlieren in vielen Werkzeugen Stellen.
            run_value["camera_hash"] = std::format("{:016x}", run.camera_hash);
            run_value["terrain_wait_ms"] = run.terrain_wait_ms;
            run_value["terrain_wait_frames"] = run.terrain_wait_frames;
            run_value["gpu_memory_bytes"] = run.gpu_memory_bytes;
            run_value["ram_bytes"] = run.ram_bytes;
            json::Value& slowest = run_value["slowest_frames"];
            slowest = json::Value{json::Array{}};
            for (const u32 frame : profile::slowest_frames(run.frame_ms, slowest_frame_count)) {
                json::Value entry;
                entry["frame"] = frame;
                entry["ms"] = run.frame_ms[frame];
                if (!run.cpu.empty()) {
                    entry["cpu_ms"] = frame_breakdown(run.cpu, frame);
                }
                if (!run.gpu.empty()) {
                    entry["gpu_ms"] = frame_breakdown(run.gpu, frame);
                }
                slowest.push_back(std::move(entry));
            }
            run_value["frame_ms"] = numbers(run.frame_ms);
            const std::array<std::pair<std::string_view, const Breakdown*>, 2> parts{
                {{"cpu", &run.cpu}, {"gpu", &run.gpu}}};
            for (const auto& [key, breakdown] : parts) {
                if (detail && !breakdown->empty()) {
                    json::Value& part = run_value[key];
                    part["names"] = strings(breakdown->names);
                    part["ms"] = numbers(breakdown->ms);
                }
            }
            runs.push_back(std::move(run_value));
        }
        scenes.push_back(std::move(scene_value));
    }
    return value;
}

namespace {

std::string text_of(const json::Value& object, std::string_view key) {
    const json::Value* value = object.find(key);
    const std::string* text = value != nullptr ? value->string() : nullptr;
    return text != nullptr ? *text : std::string{};
}

u64 u64_of(const json::Value& object, std::string_view key) {
    const json::Value* value = object.find(key);
    return value != nullptr ? value->to_u64().value_or(0) : 0;
}

u32 u32_of(const json::Value& object, std::string_view key) {
    return static_cast<u32>(std::min<u64>(u64_of(object, key), 0xFFFF'FFFFu));
}

f64 f64_of(const json::Value& object, std::string_view key, f64 fallback = 0.0) {
    const json::Value* value = object.find(key);
    return value != nullptr ? value->to_f64().value_or(fallback) : fallback;
}

u64 hex_of(const json::Value& object, std::string_view key) {
    const std::string text = text_of(object, key);
    u64 result = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), result, 16);
    return error == std::errc{} && end == text.data() + text.size() ? result : 0;
}

std::expected<std::vector<f64>, std::string> numbers_of(const json::Value* value,
                                                        std::string_view what) {
    const json::Array* array = value != nullptr ? value->array() : nullptr;
    if (array == nullptr) {
        return std::unexpected(std::format("Bericht: {} fehlt oder ist kein Array", what));
    }
    std::vector<f64> numbers;
    numbers.reserve(array->size());
    for (const json::Value& element : *array) {
        const auto number = element.to_f64();
        if (!number) {
            return std::unexpected(
                std::format("Bericht: {} enthält etwas anderes als Zahlen", what));
        }
        numbers.push_back(*number);
    }
    return numbers;
}

std::expected<Breakdown, std::string> breakdown_of(const json::Value* value, usize frames) {
    Breakdown breakdown;
    if (value == nullptr) {
        return breakdown;
    }
    const json::Value* names = value->find("names");
    const json::Array* name_array = names != nullptr ? names->array() : nullptr;
    if (name_array == nullptr) {
        return std::unexpected("Bericht: Aufschlüsselung ohne names");
    }
    for (const json::Value& name : *name_array) {
        const std::string* text = name.string();
        if (text == nullptr) {
            return std::unexpected("Bericht: names enthält etwas anderes als Text");
        }
        breakdown.names.push_back(*text);
    }
    auto ms = numbers_of(value->find("ms"), "Aufschlüsselung");
    if (!ms) {
        return std::unexpected(ms.error());
    }
    if (ms->size() != frames * breakdown.names.size()) {
        return std::unexpected("Bericht: Aufschlüsselung passt nicht zur Zahl der Frames");
    }
    breakdown.ms = *std::move(ms);
    return breakdown;
}

} // namespace

// Liest einen Bericht, den to_json() geschrieben hat. Kennzahlen und Punktzahl im JSON werden
// nicht gelesen, sondern aus den Bildzeiten neu berechnet.
export [[nodiscard]] std::expected<Report, std::string> report_from_json(const json::Value& value) {
    if (value.object() == nullptr) {
        return std::unexpected("Bericht: ein JSON-Objekt erwartet");
    }
    if (const u64 format = u64_of(value, "format"); format != report_format_version) {
        return std::unexpected(std::format("Bericht: Format {} unbekannt (erwartet {})", format,
                                           report_format_version));
    }
    Report report;
    report.engine_version = text_of(value, "engine_version");
    report.preset = text_of(value, "preset");
    report.time_base = text_of(value, "time_base");
    if (const json::Value* settings = value.find("settings")) {
        report.width = u32_of(*settings, "width");
        report.height = u32_of(*settings, "height");
        report.quality = text_of(*settings, "quality");
        report.scene_scale = f64_of(*settings, "scene_scale", 1.0);
        report.view_distance = f64_of(*settings, "view_distance");
    }
    report.startup_ms = f64_of(value, "startup_ms");
    if (const json::Value* rules = value.find("rules")) {
        auto parsed = rules_from_json(*rules);
        if (!parsed) {
            return std::unexpected(parsed.error());
        }
        report.rules = *parsed;
    }
    if (const json::Value* hardware = value.find("hardware")) {
        report.hardware.system.memory_bytes = u64_of(*hardware, "memory_bytes");
        report.hardware.system.os = text_of(*hardware, "os");
        if (const json::Value* cpu = hardware->find("cpu")) {
            report.hardware.system.cpu.model = text_of(*cpu, "model");
            report.hardware.system.cpu.physical_cores = u32_of(*cpu, "physical_cores");
            report.hardware.system.cpu.logical_cores = u32_of(*cpu, "logical_cores");
            if (const json::Value* simd = cpu->find("simd"); simd != nullptr && simd->array()) {
                for (const json::Value& feature : *simd->array()) {
                    if (const std::string* text = feature.string()) {
                        report.hardware.system.cpu.simd_features.push_back(*text);
                    }
                }
            }
        }
        if (const json::Value* gpu = hardware->find("gpu")) {
            report.hardware.gpu = {.name = text_of(*gpu, "name"),
                                   .vendor_id = u32_of(*gpu, "vendor_id"),
                                   .device_id = u32_of(*gpu, "device_id"),
                                   .driver = text_of(*gpu, "driver"),
                                   .api_version = text_of(*gpu, "api_version"),
                                   .memory_bytes = u64_of(*gpu, "memory_bytes")};
        }
    }
    const json::Value* scenes = value.find("scenes");
    if (scenes == nullptr || scenes->array() == nullptr) {
        return std::unexpected("Bericht: scenes fehlt oder ist kein Array");
    }
    for (const json::Value& scene_value : *scenes->array()) {
        SceneResult scene{.scene = text_of(scene_value, "scene"),
                          .runs = {},
                          .load_ms = f64_of(scene_value, "load_ms")};
        const json::Value* runs = scene_value.find("runs");
        if (scene.scene.empty() || runs == nullptr || runs->array() == nullptr) {
            return std::unexpected("Bericht: Szene ohne Namen oder ohne runs");
        }
        for (const json::Value& run_value : *runs->array()) {
            auto frames = numbers_of(run_value.find("frame_ms"), "frame_ms");
            if (!frames) {
                return std::unexpected(frames.error());
            }
            Run run{.frame_ms = *std::move(frames), .cpu = {}, .gpu = {}};
            auto cpu = breakdown_of(run_value.find("cpu"), run.frame_ms.size());
            auto gpu = breakdown_of(run_value.find("gpu"), run.frame_ms.size());
            if (!cpu || !gpu) {
                return std::unexpected(!cpu ? cpu.error() : gpu.error());
            }
            run.cpu = *std::move(cpu);
            run.gpu = *std::move(gpu);
            run.camera_hash = hex_of(run_value, "camera_hash");
            run.terrain_wait_ms = f64_of(run_value, "terrain_wait_ms");
            run.terrain_wait_frames = u32_of(run_value, "terrain_wait_frames");
            run.gpu_memory_bytes = u64_of(run_value, "gpu_memory_bytes");
            run.ram_bytes = u64_of(run_value, "ram_bytes");
            scene.runs.push_back(std::move(run));
        }
        report.scenes.push_back(std::move(scene));
    }
    return report;
}

// Liest einen Bericht aus einer JSON-Datei; Fehler mit Pfad.
export [[nodiscard]] std::expected<Report, std::string> read_report(std::string_view path) {
    const auto text = filesystem::read_text(path);
    if (!text) {
        return std::unexpected(text.error());
    }
    const auto value = json::parse(*text);
    if (!value) {
        return std::unexpected(std::format("{}:{}:{}: {}", path, value.error().line,
                                           value.error().column, value.error().message));
    }
    auto report = report_from_json(*value);
    if (!report) {
        return std::unexpected(std::format("{}: {}", path, report.error()));
    }
    return report;
}

export [[nodiscard]] std::expected<void, std::string>
write_report(std::string_view path, const Report& report, bool detail) {
    return filesystem::write_text(path, json::write(to_json(report, detail)));
}

// Ob alle Läufe einer Szene dieselben Frames gezeichnet haben: „gleich“, „verschieden“ oder „–“,
// wenn keine Prüfsumme gemessen ist (Echtzeit oder alter Bericht).
export [[nodiscard]] std::string_view camera_check(const SceneResult& scene) noexcept {
    if (scene.runs.empty() || scene.runs.front().camera_hash == 0) {
        return "–";
    }
    for (const Run& run : scene.runs) {
        if (run.camera_hash != scene.runs.front().camera_hash) {
            return "verschieden";
        }
    }
    return "gleich";
}

// Zusammenfassung als Markdown: Hardware, Punktzahl und je Szene die Kennzahlen mit Streuung.
export [[nodiscard]] std::string to_markdown(const Report& report) {
    const auto gib = [](u64 bytes) { return static_cast<f64>(bytes) / (1024.0 * 1024.0 * 1024.0); };
    const auto& cpu = report.hardware.system.cpu;
    std::string simd;
    for (const std::string& feature : cpu.simd_features) {
        simd += simd.empty() ? "" : ", ";
        simd += feature;
    }
    std::string text = std::format(
        "# Benchmark: {}\n\n"
        "**Punktzahl: {:.0f}** (10 × geometrisches Mittel der Bilder pro Sekunde)\n\n"
        "| | |\n| --- | --- |\n"
        "| Engine | {} |\n| Einstellungen | {} × {}, {}, Szene in {:.0f} %{} |\n| Zeitbasis | {} "
        "|\n"
        "| Regeln | {} Läufe, {} s Aufwärmen, {} |\n| Start | {:.0f} ms |\n"
        "| CPU | {} ({} Kerne, {} Threads; {}) |\n| RAM | {:.1f} GiB |\n"
        "| GPU | {} ({:.1f} GiB, Treiber {}, Vulkan {}) |\n| System | {} |\n\n",
        report.preset, score(report.scenes, report.rules), report.engine_version, report.width,
        report.height, report.quality, report.scene_scale * 100.0,
        report.view_distance > 0.0 ? std::format(", Sicht {:.0f} m", report.view_distance) : "",
        report.time_base, report.rules.runs, report.rules.warmup_seconds,
        to_string(report.rules.aggregate), report.startup_ms, cpu.model, cpu.physical_cores,
        cpu.logical_cores, simd.empty() ? "kein SIMD erkannt" : simd,
        gib(report.hardware.system.memory_bytes), report.hardware.gpu.name,
        gib(report.hardware.gpu.memory_bytes), report.hardware.gpu.driver,
        report.hardware.gpu.api_version, report.hardware.system.os);
    text += "| Szene | Frames | Laden (ms) | Kamera | VRAM (GiB) |";
    for (const Metric metric : all_metrics) {
        text += std::format(" {} |", metric_name(metric));
    }
    text += "\n| --- | ---: | ---: | --- | ---: |";
    for (usize i = 0; i < all_metrics.size(); ++i) {
        text += " ---: |";
    }
    text += "\n";
    for (const SceneResult& scene : report.scenes) {
        u64 frames = 0;
        u64 gpu_memory = 0;
        for (const Run& run : scene.runs) {
            frames += run.frame_ms.size();
            gpu_memory = std::max(gpu_memory, run.gpu_memory_bytes);
        }
        text += std::format("| {} | {} | {:.0f} | {} | {:.2f} |", scene.scene, frames,
                            scene.load_ms, camera_check(scene), gib(gpu_memory));
        for (const Metric metric : all_metrics) {
            const MetricStats stats = scene_metric(scene, metric, report.rules);
            text += std::format(" {:.2f} ± {:.2f} |", stats.value, stats.spread);
        }
        text += "\n";
    }
    return text;
}

} // namespace benchmark
