module;

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <expected>
#include <format>
#include <numeric>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <tuple>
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
import benchmark.stress;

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

// Ein Wert je Name (Abschnitt der CPU oder Pass der GPU) für jeden Frame eines Laufs: Zeiten in ms
// oder Anforderungen auf dem Heap. Zeilen sind Frames: values[frame * names.size() + spalte].
export struct Breakdown {
    std::vector<std::string> names;
    std::vector<f64> values;

    [[nodiscard]] bool empty() const noexcept {
        return names.empty() || values.empty();
    }
    [[nodiscard]] std::span<const f64> frame(usize index) const noexcept {
        return std::span{values}.subspan(index * names.size(), names.size());
    }
};

// Netz und Takt eines Laufs des Server-Benchmarks. Bandbreiten in Bytes pro Sekunde laut Transport,
// also mit Köpfen und Verschlüsselung.
export struct NetLoad {
    // Vom Server zu einem Spieler: Mittel über Spieler und Sekunden, höchster Wert einer Sekunde.
    f64 to_player = 0.0;
    f64 to_player_peak = 0.0;
    f64 from_player = 0.0;
    // Replizierte Entities.
    f64 entities = 0.0;
    // Anteil der Ticks, die nicht rechtzeitig begannen, weil Server und Bots zusammen länger als
    // 1/60 s brauchten. Dann vergeht im Spiel weniger Zeit als auf der Uhr, und die Bandbreiten
    // sind zu niedrig.
    f64 late = 0.0;
};

export struct Run {
    // Bildzeit jedes gemessenen Frames in ms auf der Uhr der GPU (frame_time() in
    // benchmark.record), ohne Aufwärmen. Beim Server die Dauer jedes Ticks auf der CPU.
    std::vector<f64> frame_ms;
    // Rechenzeit des Hauptthreads je Frame in ms, ohne Warten auf GPU und Terrain (leer in alten
    // Berichten).
    std::vector<f64> main_thread_ms;
    // Leer, wenn nicht gemessen; sonst ein Eintrag je Frame wie frame_ms.
    Breakdown cpu;
    Breakdown gpu;
    // Anforderungen auf dem Heap (operator new und flecs) je Frame über alle Threads, dazu je
    // Abschnitt (ohne flecs). Leer, wenn nicht gezählt.
    std::vector<f64> allocations;
    Breakdown section_allocations;
    // Prüfsumme der Kamera über alle Frames (hash_pose()): gleich, wenn zwei Läufe dieselben
    // Frames gezeichnet haben; 0, wenn nicht gemessen.
    u64 camera_hash = 0;
    // Summe der Zeit, die der Zeichner auf das Terrain gewartet hat (nur feste Zeitbasis), und
    // wie viele Frames gewartet haben. In frame_ms steckt davon nichts, was die GPU stillstand.
    f64 terrain_wait_ms = 0.0;
    u32 terrain_wait_frames = 0;
    // Stresstests: was von der Last ankam (reached_unit()).
    f64 reached = 0.0;
    // Größter Rückstand des Terrains hinter der Kamera in Metern (voxel::StreamStats::lag), ohne
    // die Zeit, bis seine Netze auf der GPU sind.
    f64 terrain_lag_m = 0.0;
    // Höchster belegter Grafikspeicher im Lauf und belegter Arbeitsspeicher am Ende (0 =
    // unbekannt).
    u64 gpu_memory_bytes = 0;
    u64 ram_bytes = 0;
    // Nur beim Server-Benchmark.
    std::optional<NetLoad> net;
};

export struct SceneResult {
    std::string scene;
    std::vector<Run> runs;
    // Laden der Szene bis zum ersten fertigen Frame (Welt, Terrain, Eingriffe, Assets).
    f64 load_ms = 0.0;
};

// Eine Stufe eines Stresstests; result heißt „<Test>/<Last>“ und hat die Läufe dieser Stufe.
export struct StressStage {
    f64 load = 0.0;
    SceneResult result;
};

export struct StressResult {
    std::string name;
    std::string title;
    StressDesc desc;
    f64 load_ms = 0.0;
    std::vector<StressStage> stages;
};

// Teilt die Läufe eines Stresstests auf seine Stufen auf: runs_per_stage hintereinander je Stufe.
export [[nodiscard]] StressResult split_stages(SceneResult measured, std::string title,
                                               const StressDesc& desc, u32 runs_per_stage) {
    verify(measured.runs.size() == desc.stages.size() * runs_per_stage,
           "split_stages: runs do not match the stages");
    StressResult result{.name = std::move(measured.scene),
                        .title = std::move(title),
                        .desc = desc,
                        .load_ms = measured.load_ms,
                        .stages = {}};
    result.stages.reserve(desc.stages.size());
    auto run = measured.runs.begin();
    for (const f64 load : desc.stages) {
        SceneResult stage{.scene = std::format("{}/{}", result.name, load_text(load)), .runs = {}};
        for (u32 i = 0; i < runs_per_stage; ++i) {
            stage.runs.push_back(std::move(*run++));
        }
        result.stages.push_back({.load = load, .result = std::move(stage)});
    }
    return result;
}

// Version der Engine samt Commit, wie sie im Bericht steht.
export [[nodiscard]] std::string version_text(std::string_view commit) {
    return std::format("{}.{}.{} ({})", engine_version.major, engine_version.minor,
                       engine_version.patch, commit);
}

export struct Report {
    std::string engine_version;
    // Vorgabe (z. B. „1080p High“) und Zeitbasis („fixed“ oder „realtime“).
    std::string preset;
    std::string time_base;
    // Einstellungen der Vorgabe oder der freien Wahl.
    u32 width = 0;
    u32 height = 0;
    std::string quality;
    f64 scene_scale = 1.0;
    // Sichtweite des Terrains in Metern, wenn sie die Szenen überschreibt (--view), sonst 0.
    f64 view_distance = 0.0;
    // Modelle und Texturen, die aus den Quellen kamen statt gekocht aus dem Cache (Texturen dann
    // unkomprimiert). Messungen zum Vergleichen brauchen 0.
    u32 assets_from_source = 0;
    // Start der App bis Gerät und Renderer bereit sind.
    f64 startup_ms = 0.0;
    Rules rules;
    Hardware hardware;
    std::vector<SceneResult> scenes;
    // Stresstests und Server.
    std::vector<StressResult> stress;
};

// Szenen und Stufen der Stresstests hintereinander, wie sie ein Vergleich gegenüberstellt.
export [[nodiscard]] std::vector<const SceneResult*> comparable_results(const Report& report) {
    std::vector<const SceneResult*> results;
    results.reserve(report.scenes.size());
    for (const SceneResult& scene : report.scenes) {
        results.push_back(&scene);
    }
    for (const StressResult& stress : report.stress) {
        for (const StressStage& stage : stress.stages) {
            results.push_back(&stage.result);
        }
    }
    return results;
}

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

} // namespace

// CPU, Speicher und Betriebssystem.
export [[nodiscard]] json::Value to_json(const platform::SystemInfo& system) {
    json::Value value;
    json::Value& cpu = value["cpu"];
    cpu["model"] = system.cpu.model;
    cpu["physical_cores"] = system.cpu.physical_cores;
    cpu["logical_cores"] = system.cpu.logical_cores;
    cpu["simd"] = strings(system.cpu.simd_features);
    value["memory_bytes"] = system.memory_bytes;
    value["os"] = system.os;
    return value;
}

namespace {

json::Value hardware_json(const Hardware& hardware) {
    json::Value value = to_json(hardware.system);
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

// Median der Spalte column über alle Frames; 0 ohne Frames.
export [[nodiscard]] f64 breakdown_median(const Breakdown& breakdown, usize column) {
    std::vector<f64> values;
    for (usize i = column; i < breakdown.values.size(); i += breakdown.names.size()) {
        values.push_back(breakdown.values[i]);
    }
    return aggregate(values, Aggregate::Median, false);
}

namespace {

// Median je Name über alle Frames als Objekt Name → ms.
json::Value median_breakdown(const Breakdown& breakdown) {
    json::Value object{json::Object{}};
    for (usize i = 0; i < breakdown.names.size(); ++i) {
        object[breakdown.names[i]] = breakdown_median(breakdown, i);
    }
    return object;
}

// Felder von NetLoad mit ihrem Namen im JSON.
struct NetField {
    std::string_view key;
    f64 NetLoad::* value;
};
constexpr std::array net_fields{
    NetField{"to_player_bytes_per_second", &NetLoad::to_player},
    NetField{"to_player_peak_bytes_per_second", &NetLoad::to_player_peak},
    NetField{"from_player_bytes_per_second", &NetLoad::from_player},
    NetField{"entities", &NetLoad::entities},
    NetField{"late", &NetLoad::late},
};

json::Value scene_json(const SceneResult& scene, const Rules& rules, bool detail) {
    json::Value scene_value;
    scene_value["scene"] = scene.scene;
    scene_value["load_ms"] = scene.load_ms;
    json::Value& metrics = scene_value["metrics"];
    for (const Metric metric : all_metrics) {
        const MetricStats stats = scene_metric(scene, metric, rules);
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
        run_value["terrain_lag_m"] = run.terrain_lag_m;
        run_value["reached"] = run.reached;
        run_value["gpu_memory_bytes"] = run.gpu_memory_bytes;
        run_value["ram_bytes"] = run.ram_bytes;
        if (run.net) {
            json::Value& net = run_value["net"];
            for (const NetField& field : net_fields) {
                net[field.key] = (*run.net).*field.value;
            }
        }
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
        if (!run.main_thread_ms.empty()) {
            run_value["main_thread_ms"] = numbers(run.main_thread_ms);
        }
        const std::array<std::pair<std::string_view, const Breakdown*>, 2> parts{
            {{"cpu", &run.cpu}, {"gpu", &run.gpu}}};
        for (const auto& [key, breakdown] : parts) {
            if (breakdown->empty()) {
                continue;
            }
            run_value[std::format("{}_median_ms", key)] = median_breakdown(*breakdown);
            if (detail) {
                json::Value& part = run_value[key];
                part["names"] = strings(breakdown->names);
                part["ms"] = numbers(breakdown->values);
            }
        }
        if (!run.allocations.empty()) {
            run_value["allocations"] = numbers(run.allocations);
        }
        if (!run.section_allocations.empty()) {
            // Eine Zahl je Abschnitt genügt: Gefragt ist, was dauernd anfordert.
            run_value["section_allocations_median"] = median_breakdown(run.section_allocations);
        }
        runs.push_back(std::move(run_value));
    }
    return scene_value;
}

json::Value stress_json(const StressResult& stress, const Rules& rules, bool detail) {
    json::Value value;
    value["name"] = stress.name;
    value["title"] = stress.title;
    value["load_ms"] = stress.load_ms;
    value["stress"] = to_json(stress.desc);
    json::Value& stages = value["stages"];
    stages = json::Value{json::Array{}};
    for (const StressStage& stage : stress.stages) {
        json::Value stage_value = scene_json(stage.result, rules, detail);
        stage_value["load"] = stage.load;
        stages.push_back(std::move(stage_value));
    }
    return value;
}

} // namespace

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
    settings["assets_from_source"] = report.assets_from_source;
    value["startup_ms"] = report.startup_ms;
    value["rules"] = to_json(report.rules);
    value["hardware"] = hardware_json(report.hardware);
    value["score"] = score(report.scenes, report.rules);
    json::Value& scenes = value["scenes"];
    scenes = json::Value{json::Array{}};
    for (const SceneResult& scene : report.scenes) {
        scenes.push_back(scene_json(scene, report.rules, detail));
    }
    if (!report.stress.empty()) {
        json::Value& stress = value["stress"];
        stress = json::Value{json::Array{}};
        for (const StressResult& result : report.stress) {
            stress.push_back(stress_json(result, report.rules, detail));
        }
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
        return std::unexpected(std::format("Report: {} is missing or not an array", what));
    }
    std::vector<f64> numbers;
    numbers.reserve(array->size());
    for (const json::Value& element : *array) {
        const auto number = element.to_f64();
        if (!number) {
            return std::unexpected(
                std::format("Report: {} contains something other than numbers", what));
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
        return std::unexpected("Report: breakdown without names");
    }
    for (const json::Value& name : *name_array) {
        const std::string* text = name.string();
        if (text == nullptr) {
            return std::unexpected("Report: names contains something other than text");
        }
        breakdown.names.push_back(*text);
    }
    auto ms = numbers_of(value->find("ms"), "Breakdown");
    if (!ms) {
        return std::unexpected(ms.error());
    }
    if (ms->size() != frames * breakdown.names.size()) {
        return std::unexpected("Report: breakdown does not match the number of frames");
    }
    breakdown.values = *std::move(ms);
    return breakdown;
}

std::expected<SceneResult, std::string> scene_from_json(const json::Value& scene_value) {
    SceneResult scene{.scene = text_of(scene_value, "scene"),
                      .runs = {},
                      .load_ms = f64_of(scene_value, "load_ms")};
    const json::Value* runs = scene_value.find("runs");
    if (scene.scene.empty() || runs == nullptr || runs->array() == nullptr) {
        return std::unexpected("Report: scene without a name or without runs");
    }
    for (const json::Value& run_value : *runs->array()) {
        auto frames = numbers_of(run_value.find("frame_ms"), "frame_ms");
        if (!frames) {
            return std::unexpected(frames.error());
        }
        Run run{.frame_ms = *std::move(frames), .main_thread_ms = {}, .cpu = {}, .gpu = {}};
        if (const json::Value* main_thread = run_value.find("main_thread_ms")) {
            auto times = numbers_of(main_thread, "main_thread_ms");
            if (!times) {
                return std::unexpected(times.error());
            }
            run.main_thread_ms = *std::move(times);
        }
        if (const json::Value* counts = run_value.find("allocations")) {
            auto allocations = numbers_of(counts, "allocations");
            if (!allocations) {
                return std::unexpected(allocations.error());
            }
            run.allocations = *std::move(allocations);
        }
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
        run.terrain_lag_m = f64_of(run_value, "terrain_lag_m");
        run.reached = f64_of(run_value, "reached");
        run.gpu_memory_bytes = u64_of(run_value, "gpu_memory_bytes");
        run.ram_bytes = u64_of(run_value, "ram_bytes");
        if (const json::Value* net = run_value.find("net")) {
            NetLoad& load = run.net.emplace();
            for (const NetField& field : net_fields) {
                load.*field.value = f64_of(*net, field.key);
            }
        }
        scene.runs.push_back(std::move(run));
    }
    return scene;
}

std::expected<StressResult, std::string> stress_from_json(const json::Value& value) {
    const json::Value* desc_value = value.find("stress");
    auto desc = desc_value != nullptr
                    ? parse_stress(*desc_value)
                    : std::expected<StressDesc, std::string>{std::unexpected("stress is missing")};
    if (!desc) {
        return std::unexpected("Report: " + desc.error());
    }
    StressResult result{.name = text_of(value, "name"),
                        .title = text_of(value, "title"),
                        .desc = *std::move(desc),
                        .load_ms = f64_of(value, "load_ms"),
                        .stages = {}};
    const json::Value* stages = value.find("stages");
    if (stages == nullptr || stages->array() == nullptr) {
        return std::unexpected("Report: stress test without stages");
    }
    for (const json::Value& stage_value : *stages->array()) {
        auto stage = scene_from_json(stage_value);
        if (!stage) {
            return std::unexpected(stage.error());
        }
        result.stages.push_back({.load = f64_of(stage_value, "load"), .result = *std::move(stage)});
    }
    return result;
}

} // namespace

// Liest einen Bericht, den to_json() geschrieben hat. Kennzahlen und Punktzahl im JSON werden
// nicht gelesen, sondern aus den Bildzeiten neu berechnet.
export [[nodiscard]] std::expected<Report, std::string> report_from_json(const json::Value& value) {
    if (value.object() == nullptr) {
        return std::unexpected("Report: expected a JSON object");
    }
    if (const u64 format = u64_of(value, "format"); format != report_format_version) {
        return std::unexpected(
            std::format("Report: unknown format {} (expected {})", format, report_format_version));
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
        report.assets_from_source = u32_of(*settings, "assets_from_source");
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
        return std::unexpected("Report: scenes is missing or not an array");
    }
    for (const json::Value& scene_value : *scenes->array()) {
        auto scene = scene_from_json(scene_value);
        if (!scene) {
            return std::unexpected(scene.error());
        }
        report.scenes.push_back(*std::move(scene));
    }
    if (const json::Value* stress = value.find("stress")) {
        if (stress->array() == nullptr) {
            return std::unexpected("Report: stress is not an array");
        }
        for (const json::Value& stress_value : *stress->array()) {
            auto result = stress_from_json(stress_value);
            if (!result) {
                return std::unexpected(result.error());
            }
            report.stress.push_back(*std::move(result));
        }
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
            return "different";
        }
    }
    return "unchanged";
}

// Kosten einer Stufe über alle Läufe, zusammengefasst nach den Regeln.
export struct StageCost {
    // Bildzeit: Median und 99. Perzentil, in ms.
    f64 p50_ms = 0.0;
    f64 p99_ms = 0.0;
    f64 max_ms = 0.0;
    // Mediane: Rechenzeit des Hauptthreads, Summe aller Pässe, teuerster Pass und Abschnitt.
    f64 main_thread_ms = 0.0;
    // 99. Perzentil: In einem Spiel rechnet nur jeder zweite bis fünfte Frame einen festen Schritt,
    // der Median zeigt ihn nicht.
    f64 main_thread_p99_ms = 0.0;
    f64 gpu_ms = 0.0;
    std::string top_pass;
    f64 top_pass_ms = 0.0;
    std::string top_section;
    f64 top_section_ms = 0.0;
    // Teuerster Abschnitt im längsten Frame aller Läufe: woher ein Ruckler kommt.
    std::string longest_section;
    f64 longest_section_ms = 0.0;
    f64 reached = 0.0;
    f64 terrain_lag_m = 0.0;
    u64 gpu_memory_bytes = 0;
    // Median der Anforderungen auf dem Heap je Frame.
    f64 allocations = 0.0;
    // Nur beim Server.
    NetLoad net;
};

namespace {

// Größte Spalte nach ihrem Median über alle Läufe.
std::pair<std::string, f64> top_column(std::span<const Run> runs, Breakdown Run::* breakdown,
                                       const Rules& rules) {
    std::pair<std::string, f64> top;
    if (runs.empty()) {
        return top;
    }
    for (const std::string& name : (runs.front().*breakdown).names) {
        std::vector<f64> medians;
        for (const Run& run : runs) {
            const Breakdown& times = run.*breakdown;
            const auto found = std::ranges::find(times.names, name);
            medians.push_back(
                found != times.names.end()
                    ? breakdown_median(times, static_cast<usize>(found - times.names.begin()))
                    : 0.0);
        }
        if (const f64 ms = aggregate(medians, rules.aggregate, false); ms > top.second) {
            top = {name, ms};
        }
    }
    return top;
}

// Teuerster Abschnitt im längsten Frame aller Läufe; leer ohne Zeiten je Frame.
std::pair<std::string, f64> longest_frame_section(std::span<const Run> runs) {
    std::pair<std::string, f64> top;
    f64 longest = 0.0;
    for (const Run& run : runs) {
        const auto frame = std::ranges::max_element(run.frame_ms);
        if (frame == run.frame_ms.end() || *frame <= longest ||
            run.cpu.values.size() != run.frame_ms.size() * run.cpu.names.size() ||
            run.cpu.empty()) {
            continue;
        }
        longest = *frame;
        const auto times = run.cpu.frame(static_cast<usize>(frame - run.frame_ms.begin()));
        const auto section = std::ranges::max_element(times);
        top = {run.cpu.names[static_cast<usize>(section - times.begin())], *section};
    }
    return top;
}

} // namespace

export [[nodiscard]] StageCost stage_cost(const StressStage& stage, const Rules& rules) {
    const std::vector<Run>& runs = stage.result.runs;
    const auto over_runs = [&](auto&& value_of) {
        std::vector<f64> values;
        values.reserve(runs.size());
        for (const Run& run : runs) {
            values.push_back(value_of(run));
        }
        return aggregate(values, rules.aggregate, false);
    };
    StageCost cost{.p50_ms = scene_metric(stage.result, Metric::P50Ms, rules).value,
                   .p99_ms = scene_metric(stage.result, Metric::P99Ms, rules).value,
                   .max_ms = scene_metric(stage.result, Metric::MaxMs, rules).value};
    cost.main_thread_ms = over_runs(
        [](const Run& run) { return aggregate(run.main_thread_ms, Aggregate::Median, false); });
    cost.main_thread_p99_ms = over_runs(
        [](const Run& run) { return profile::summarize_frame_times(run.main_thread_ms).p99_ms; });
    cost.gpu_ms = over_runs([](const Run& run) {
        std::vector<f64> sums;
        sums.reserve(run.frame_ms.size());
        for (usize frame = 0; !run.gpu.empty() && frame < run.frame_ms.size(); ++frame) {
            const auto passes = run.gpu.frame(frame);
            sums.push_back(std::accumulate(passes.begin(), passes.end(), 0.0));
        }
        return aggregate(sums, Aggregate::Median, false);
    });
    std::tie(cost.top_pass, cost.top_pass_ms) = top_column(runs, &Run::gpu, rules);
    std::tie(cost.top_section, cost.top_section_ms) = top_column(runs, &Run::cpu, rules);
    std::tie(cost.longest_section, cost.longest_section_ms) = longest_frame_section(runs);
    cost.allocations = over_runs(
        [](const Run& run) { return aggregate(run.allocations, Aggregate::Median, false); });
    cost.reached = over_runs([](const Run& run) { return run.reached; });
    cost.terrain_lag_m = over_runs([](const Run& run) { return run.terrain_lag_m; });
    for (const Run& run : runs) {
        cost.gpu_memory_bytes = std::max(cost.gpu_memory_bytes, run.gpu_memory_bytes);
    }
    for (const NetField& field : net_fields) {
        cost.net.*field.value =
            over_runs([&](const Run& run) { return run.net ? (*run.net).*field.value : 0.0; });
    }
    return cost;
}

namespace {

std::string named_time(const std::string& name, f64 ms) {
    return name.empty() ? std::string{"–"} : std::format("{} {:.2f}", name, ms);
}

// Kurve eines Stresstests mit GPU.
std::string scene_table(const StressDesc& desc, std::span<const f64> loads,
                        std::span<const StageCost> costs) {
    // Nur dort bewegt sich die Kamera so weit, dass Terrain nachlädt.
    const bool loads_terrain = desc.kind == StressKind::Flight;
    const bool clocked = follows_clock(desc.kind);
    std::string text = std::format(
        "| {} | {} | p50 (ms) | p99 (ms) | max (ms) | Main thread (ms) |{} GPU (ms) | most "
        "expensive "
        "pass | most expensive section |{}{} Heap requests | VRAM (GiB) |\n"
        "| ---: | ---: | ---: | ---: | ---: | ---: |{} ---: | --- | --- |{}{} ---: | ---: |\n",
        load_unit(desc.kind), reached_unit(desc.kind), clocked ? " Main thread p99 (ms) |" : "",
        clocked ? " in the longest frame |" : "", loads_terrain ? " terrain lag (m) |" : "",
        clocked ? " ---: |" : "", clocked ? " --- |" : "", loads_terrain ? " ---: |" : "");
    for (usize i = 0; i < costs.size(); ++i) {
        const StageCost& cost = costs[i];
        text += std::format(
            "| {} | {:.0f} | {:.2f} | {:.2f} | {:.2f} | {:.2f} |{} {:.2f} | {} | {} |{}{} {:.0f} | "
            "{:.2f} |\n",
            load_text(loads[i]), cost.reached, cost.p50_ms, cost.p99_ms, cost.max_ms,
            cost.main_thread_ms,
            clocked ? std::format(" {:.2f} |", cost.main_thread_p99_ms) : std::string{},
            cost.gpu_ms, named_time(cost.top_pass, cost.top_pass_ms),
            named_time(cost.top_section, cost.top_section_ms),
            clocked ? " " + named_time(cost.longest_section, cost.longest_section_ms) + " |"
                    : std::string{},
            loads_terrain ? std::format(" {:.1f} |", cost.terrain_lag_m) : std::string{},
            cost.allocations, static_cast<f64>(cost.gpu_memory_bytes) / (1024.0 * 1024.0 * 1024.0));
    }
    return text;
}

// Kurve des Servers: Dauer der Ticks und Bandbreite je Spieler.
std::string server_table(const StressDesc& desc, std::span<const f64> loads,
                         std::span<const StageCost> costs) {
    std::string text = std::format(
        "| {} | {} | p50 (ms) | p99 (ms) | max (ms) | most expensive section | in the longest tick "
        "| Entities | to the player (KiB/s) | at most (KiB/s) | from the player (KiB/s) | late "
        "ticks | Heap requests |\n"
        "| ---: | ---: | ---: | ---: | ---: | --- | --- | ---: | ---: | ---: | ---: | ---: | ---: "
        "|\n",
        load_unit(desc.kind), reached_unit(desc.kind));
    for (usize i = 0; i < costs.size(); ++i) {
        const StageCost& cost = costs[i];
        text += std::format(
            "| {} | {:.0f} | {:.2f} | {:.2f} | {:.2f} | {} | {} | {:.0f} | {:.1f} | "
            "{:.1f} | {:.1f} | {:.0f} % | {:.0f} |\n",
            load_text(loads[i]), cost.reached, cost.p50_ms, cost.p99_ms, cost.max_ms,
            named_time(cost.top_section, cost.top_section_ms),
            named_time(cost.longest_section, cost.longest_section_ms), cost.net.entities,
            cost.net.to_player / 1024.0, cost.net.to_player_peak / 1024.0,
            cost.net.from_player / 1024.0, cost.net.late * 100.0, cost.allocations);
    }
    return text;
}

} // namespace

// Ein Stresstest als Markdown: wie viel Last das Budget trägt, dann die Kurve als Tabelle. Im
// Budget muss der Median bleiben, bei Tests nach der Uhr der längste Frame: Dort geht es um
// Ruckler.
export [[nodiscard]] std::string to_markdown(const StressResult& stress, const Rules& rules) {
    const StressDesc& desc = stress.desc;
    const std::string_view unit = load_unit(desc.kind);
    std::vector<StageCost> costs;
    std::vector<f64> loads;
    std::vector<f64> frame_ms;
    const bool clocked = follows_clock(desc.kind);
    for (const StressStage& stage : stress.stages) {
        costs.push_back(stage_cost(stage, rules));
        loads.push_back(stage.load);
        frame_ms.push_back(clocked ? costs.back().max_ms : costs.back().p50_ms);
    }
    const BudgetLoad held = load_within_budget(loads, frame_ms, desc.budget_ms);
    const bool server = desc.kind == StressKind::Players;
    const std::string_view limited = server    ? "in the longest tick"
                                     : clocked ? "in the longest frame"
                                               : "in the median";
    std::string text = std::format("## Stress test: {} ({})\n\n",
                                   stress.title.empty() ? stress.name : stress.title, stress.name);
    if (held.held) {
        text += std::format("All stages stay {} below {} ms.", limited, desc.budget_ms);
    } else if (held.load > 0.0) {
        text += std::format("{} ms {} is enough for about {} {}.", desc.budget_ms, limited,
                            load_text(held.load >= 10.0 ? std::round(held.load) : held.load), unit);
    } else {
        text += std::format("Even the first stage needs {} over {} ms.", limited, desc.budget_ms);
    }
    if (desc.goal > 0.0) {
        text += std::format(" Target: {} {}.", load_text(desc.goal), goal_unit(desc.kind));
    }
    if (clocked) {
        text += " This test always follows the clock.";
    }
    text += "\n\n";
    text += server ? server_table(desc, loads, costs) : scene_table(desc, loads, costs);
    return text;
}

// Zusammenfassung als Markdown: Hardware, Punktzahl und je Szene die Kennzahlen mit Streuung.
f64 gib(u64 bytes) {
    return static_cast<f64>(bytes) / (1024.0 * 1024.0 * 1024.0);
}

// Zeilen für CPU, RAM und System in der Tabelle am Anfang eines Berichts.
export [[nodiscard]] std::string system_rows(const platform::SystemInfo& system) {
    std::string simd;
    for (const std::string& feature : system.cpu.simd_features) {
        simd += simd.empty() ? "" : ", ";
        simd += feature;
    }
    return std::format("| System | {} |\n"
                       "| CPU | {} ({} cores, {} threads; {}) |\n"
                       "| RAM | {:.1f} GiB |\n",
                       system.os, system.cpu.model, system.cpu.physical_cores,
                       system.cpu.logical_cores, simd.empty() ? "no SIMD detected" : simd,
                       gib(system.memory_bytes));
}

export [[nodiscard]] std::string to_markdown(const Report& report) {
    std::string text = std::format("# Benchmark: {}\n\n", report.preset);
    if (!report.scenes.empty()) {
        text += std::format("**Score: {:.0f}** (10 × geometric mean of the frames per second)\n\n",
                            score(report.scenes, report.rules));
    }
    text += std::format("| | |\n| --- | --- |\n| Engine | {} |\n", report.engine_version);
    // Ein Lauf nur mit dem Server hat weder Bild noch GPU.
    const GpuInfo& gpu = report.hardware.gpu;
    if (report.width > 0) {
        text += std::format(
            "| Settings | {} × {}, {}, scene at {:.0f} %{}{} |\n"
            "| Time base | {} |\n",
            report.width, report.height, report.quality, report.scene_scale * 100.0,
            report.view_distance > 0.0 ? std::format(", view {:.0f} m", report.view_distance) : "",
            report.assets_from_source > 0
                ? std::format(", {} assets from their sources instead of cooked",
                              report.assets_from_source)
                : "",
            report.time_base);
    }
    text += std::format("| Rules | {} runs, {} s warmup, {} |\n| Start | {:.0f} ms |\n{}",
                        report.rules.runs, report.rules.warmup_seconds,
                        to_string(report.rules.aggregate), report.startup_ms,
                        system_rows(report.hardware.system));
    if (!gpu.name.empty()) {
        text += std::format("| GPU | {} ({:.1f} GiB, driver {}, Vulkan {}) |\n", gpu.name,
                            gib(gpu.memory_bytes), gpu.driver, gpu.api_version);
    }
    text += "\n";
    for (const StressResult& stress : report.stress) {
        text += to_markdown(stress, report.rules) + "\n";
    }
    if (report.scenes.empty()) {
        return text;
    }
    text += "| Scene | Frames | Load (ms) | Camera | VRAM (GiB) | Heap requests |";
    for (const Metric metric : all_metrics) {
        text += std::format(" {} |", metric_name(metric));
    }
    text += "\n| --- | ---: | ---: | --- | ---: | ---: |";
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
        std::vector<f64> allocations;
        allocations.reserve(scene.runs.size());
        for (const Run& run : scene.runs) {
            allocations.push_back(aggregate(run.allocations, Aggregate::Median, false));
        }
        text += std::format("| {} | {} | {:.0f} | {} | {:.2f} | {:.0f} |", scene.scene, frames,
                            scene.load_ms, camera_check(scene), gib(gpu_memory),
                            aggregate(allocations, report.rules.aggregate, false));
        for (const Metric metric : all_metrics) {
            const MetricStats stats = scene_metric(scene, metric, report.rules);
            text += std::format(" {:.2f} ± {:.2f} |", stats.value, stats.spread);
        }
        text += "\n";
    }
    return text;
}

} // namespace benchmark
