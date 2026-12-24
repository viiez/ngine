// ngine_benchmark (R7.2): misst Szenen nach Vorgaben und Server mit simulierten Spielern, schreibt
// einen Bericht und vergleicht zwei Berichte. Ein eigenständiges Programm wie die Benchmarks von
// Unigine: Szenen und Vorgaben sind Dateien unter assets/benchmark/, neue brauchen keinen neuen
// Build. Einzelne Funktionen der CPU misst ngine_bench (micro/).
//
//   ngine_benchmark [Vorgabe] [Szenen] [Stresstests] [Server] [Regeln] [--realtime] [--headless]
//                   [--detail] [--out <bericht.json>] [--markdown <bericht.md>]
//   ngine_benchmark --list
//   ngine_benchmark --compare <vorher.json> <nachher.json> [Regeln] [--out <datei.md>]
//
// Vorgabe: --preset <name> (Vorgabe „1080p Hoch“), darüber frei --width, --height, --quality
// (niedrig, mittel, hoch, ultra) und --scene-scale (0.25 bis 1, Anteil vor dem Hochskalieren).
// Szenen: --scenes <a,b,…> (Namen der Dateien ohne .json), sonst alle; mit --stress oder --server
// nur die, die --scenes nennt.
// Stresstests: --stress <a,b,…> oder --stress alle steigern je eine Last in Stufen
// (benchmark.stress). Sie zählen nicht zur Punktzahl.
// Server: --server <a,b,…> oder --server alle misst Server mit Bots (benchmark.server_run), vor den
// Szenen. Ohne Szenen und Stresstests braucht das weder GPU noch Fenster.
// Regeln: die Vorgaben (bzw. beim Vergleich die des Berichts <nachher.json>), darüber eine Datei
// mit Regeln und darüber die Schalter:
//   --rules <datei.json>       Regeln als JSON (Felder wie im Bericht unter „rules“)
//   --warmup <sekunden>        Aufwärmen vor dem ersten Lauf
//   --runs <zahl>              Läufe je Szene
//   --aggregate <art>          median, mean oder best: wie die Läufe einer Szene zusammengehen
//   --threshold <anteil>       relative Schwelle einer Änderung, z. B. 0.02 für 2 %
//   --spread-factor <faktor>   Vielfaches der Streuung der Läufe, über dem eine Änderung zählt
// --realtime: Szene folgt der Uhr statt 1/60 s je Frame. --headless: ohne Fenster.
// --detail: Zeiten je Abschnitt der CPU und Pass der GPU für jeden Frame in den Bericht.
// --baseline: ohne Mesh Shader und Raytracing (Rückfallpfade); --no-mesh-shaders und
// --no-raytracing schalten nur eines davon ab.
// Zum Prüfen, nicht zum Vergleichen (verändern, was gemessen wird; der Bericht nennt sie):
//   --step <sekunden>   Schritt der festen Zeitbasis statt 1/60 s (größer: weniger Frames)
//   --view <meter>      Sichtweite des Terrains in allen Szenen und Stresstests
//   --stages <zahl>     nur die ersten Stufen jedes Stresstests und Servers
//   --seconds <s>       höchstens so lange Läufe der Stresstests und Server
//   --settle <frames>   Frames zum Einschwingen vor jedem Lauf statt 30 (Server: 120)
//   --validation        mit Validation Layers
//
// Rückgabe wie bei diff: 0 ohne Verschlechterung bzw. nach einer Messung, 1 mit Verschlechterung,
// 2 bei Fehlern (auch Fehler der Validation Layers).

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <exception>
#include <format>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

import ngine.asset;
import ngine.core;
import ngine.filesystem;
import ngine.platform;
import ngine.render;
import ngine.rhi;
import ngine.rhi.vulkan;
import ngine.serialize;
import app.command_line;
import app.paths;
import benchmark.compare;
import benchmark.display;
import benchmark.presets;
import benchmark.report;
import benchmark.rules;
import benchmark.runner;
import benchmark.scene;
import benchmark.schedule;
import benchmark.server;
import benchmark.server_run;
import benchmark.stress;

namespace {

using namespace ngine;

constexpr int exit_worse = 1;
constexpr int exit_error = 2;

struct Options {
    // Vergleich
    std::vector<std::string> compare;
    // Messung
    std::optional<std::string> preset;
    std::optional<u32> width;
    std::optional<u32> height;
    std::optional<std::string> quality;
    std::optional<f64> scene_scale;
    std::optional<std::string> scenes;
    std::optional<std::string> stress;
    std::optional<std::string> server;
    std::optional<std::string> markdown;
    bool realtime = false;
    bool headless = false;
    bool detail = false;
    bool baseline = false;
    bool no_mesh_shaders = false;
    bool no_raytracing = false;
    bool list = false;
    std::optional<f64> step;
    std::optional<f64> view;
    std::optional<u32> stages;
    std::optional<f64> seconds;
    std::optional<u32> settle;
    bool validation = false;
    // Regeln
    std::optional<std::string> rules_file;
    std::optional<f64> warmup;
    std::optional<u32> runs;
    std::optional<std::string> aggregate;
    std::optional<f64> threshold;
    std::optional<f64> spread_factor;
    std::optional<std::string> out;
    bool help = false;
};

void print_usage() {
    std::fputs("Aufruf: ngine_benchmark [--preset <name>] [--width <px>] [--height <px>]\n"
               "        [--quality niedrig|mittel|hoch|ultra] [--scene-scale <0.25..1>]\n"
               "        [--scenes <a,b,...>] [--stress alle|<a,b,...>] [--server alle|<a,b,...>]\n"
               "        [--realtime] [--headless] [--detail]\n"
               "        [--baseline] [--no-mesh-shaders] [--no-raytracing]\n"
               "        [--step <s>] [--view <m>] [--stages <n>] [--seconds <s>] [--settle <n>]\n"
               "        [--validation]\n"
               "        [Regeln] [--out <bericht.json>] [--markdown <bericht.md>]\n"
               "    oder ngine_benchmark --list\n"
               "    oder ngine_benchmark --compare <vorher.json> <nachher.json> [Regeln]\n"
               "        [--out <datei.md>]\n"
               "Regeln: [--rules <datei>] [--warmup <s>] [--runs <n>]\n"
               "        [--aggregate median|mean|best] [--threshold <anteil>]\n"
               "        [--spread-factor <faktor>]\n",
               stdout);
}

std::optional<json::Value> read_json(std::string_view path) {
    const auto text = filesystem::read_text(path);
    if (!text) {
        log::error("{}", text.error());
        return std::nullopt;
    }
    auto value = json::parse(*text);
    if (!value) {
        log::error("{}:{}:{}: {}", path, value.error().line, value.error().column,
                   value.error().message);
        return std::nullopt;
    }
    return *std::move(value);
}

// Regeln aus rules, darüber die Datei, darüber die Schalter.
std::optional<benchmark::Rules> resolve_rules(const Options& options, benchmark::Rules rules) {
    if (options.rules_file) {
        const auto value = read_json(*options.rules_file);
        if (!value) {
            return std::nullopt;
        }
        const auto parsed = benchmark::rules_from_json(*value, rules);
        if (!parsed) {
            log::error("{}: {}", *options.rules_file, parsed.error());
            return std::nullopt;
        }
        rules = *parsed;
    }
    if (options.aggregate) {
        const auto aggregate = benchmark::parse_aggregate(*options.aggregate);
        if (!aggregate) {
            log::error("--aggregate erwartet median, mean oder best");
            return std::nullopt;
        }
        rules.aggregate = *aggregate;
    }
    rules.warmup_seconds = options.warmup.value_or(rules.warmup_seconds);
    rules.runs = options.runs.value_or(rules.runs);
    rules.threshold = options.threshold.value_or(rules.threshold);
    rules.spread_factor = options.spread_factor.value_or(rules.spread_factor);
    // Gleiche Prüfung wie beim Lesen einer Datei mit Regeln.
    if (const auto checked = benchmark::rules_from_json(benchmark::to_json(rules)); !checked) {
        log::error("Regeln: {}", checked.error());
        return std::nullopt;
    }
    return rules;
}

int run_compare(const Options& options) {
    const auto base = benchmark::read_report(options.compare[0]);
    const auto current = benchmark::read_report(options.compare[1]);
    if (!base || !current) {
        log::error("Bericht nicht lesbar: {}", !base ? base.error() : current.error());
        return exit_error;
    }
    const auto rules = resolve_rules(options, current->rules);
    if (!rules) {
        return exit_error;
    }
    const benchmark::Comparison comparison = benchmark::compare(*base, *current, *rules);
    const std::string text = benchmark::to_markdown(comparison);
    std::fputs(text.c_str(), stdout);
    if (options.out) {
        if (const auto written = filesystem::write_text(*options.out, text); !written) {
            log::error("{}", written.error());
            return exit_error;
        }
    }
    return comparison.count(benchmark::Change::Worse) > 0 ? exit_worse : 0;
}

// Szene, Stresstest oder Server: Name (Datei ohne .json) und Pfad.
struct SceneFile {
    std::string name;
    std::string path;
};

// Ordner assets/benchmark mit Vorgaben, Szenen, Stresstests und Servern, nach Namen sortiert.
struct BenchmarkFiles {
    std::string assets;
    std::vector<benchmark::Preset> presets;
    std::vector<SceneFile> scenes;
    std::vector<SceneFile> stress;
    std::vector<SceneFile> servers;
};

std::optional<std::vector<SceneFile>> find_scenes(const std::string& folder) {
    const auto entries = filesystem::list_directory(folder);
    if (!entries) {
        log::error("{}", entries.error());
        return std::nullopt;
    }
    std::vector<SceneFile> scenes;
    scenes.reserve(entries->size());
    for (const filesystem::FileEntry& entry : *entries) {
        if (!entry.directory && filesystem::extension(entry.path) == ".json") {
            std::string name = filesystem::file_name(entry.path);
            name.resize(name.size() - std::string_view{".json"}.size());
            scenes.push_back(
                {.name = std::move(name), .path = filesystem::join(folder, entry.path)});
        }
    }
    return scenes;
}

std::optional<BenchmarkFiles> find_files() {
    const auto root = app::find_upwards("assets", "benchmark/vorgaben.json");
    if (!root) {
        log::error("Kein Asset-Ordner mit benchmark/vorgaben.json gefunden");
        return std::nullopt;
    }
    BenchmarkFiles files{.assets = *root, .presets = {}, .scenes = {}, .stress = {}, .servers = {}};
    const auto presets = read_json(*root + "/benchmark/vorgaben.json");
    if (!presets) {
        return std::nullopt;
    }
    auto parsed = benchmark::parse_presets(*presets);
    if (!parsed) {
        log::error("benchmark/vorgaben.json: {}", parsed.error());
        return std::nullopt;
    }
    files.presets = *std::move(parsed);
    auto scenes = find_scenes(*root + "/benchmark/szenen");
    auto stress = find_scenes(*root + "/benchmark/stress");
    auto servers = find_scenes(*root + "/benchmark/server");
    if (!scenes || !stress || !servers) {
        return std::nullopt;
    }
    files.scenes = *std::move(scenes);
    files.stress = *std::move(stress);
    files.servers = *std::move(servers);
    return files;
}

int run_list() {
    const auto files = find_files();
    if (!files) {
        return exit_error;
    }
    std::string text = "Vorgaben:\n";
    for (const benchmark::Preset& preset : files->presets) {
        text += std::format("  {:<18} {} × {}, {}{}\n", preset.name, preset.width, preset.height,
                            preset.quality,
                            preset.scene_scale < 1.0
                                ? std::format(", Szene in {:.0f} %", preset.scene_scale * 100.0)
                                : std::string{});
    }
    text += "Szenen:\n";
    for (const SceneFile& scene : files->scenes) {
        text += std::format("  {}\n", scene.name);
    }
    text += "Stresstests:\n";
    for (const SceneFile& stress : files->stress) {
        text += std::format("  {}\n", stress.name);
    }
    text += "Server:\n";
    for (const SceneFile& server : files->servers) {
        text += std::format("  {}\n", server.name);
    }
    std::fputs(text.c_str(), stdout);
    return 0;
}

// Vorgabe nach Namen, darüber die freien Schalter.
std::optional<benchmark::Preset> resolve_preset(const Options& options,
                                                const BenchmarkFiles& files) {
    const std::string name = options.preset.value_or("1080p Hoch");
    const auto found = std::ranges::find(files.presets, name, &benchmark::Preset::name);
    if (found == files.presets.end()) {
        log::error("Vorgabe „{}“ unbekannt (--list zeigt alle)", name);
        return std::nullopt;
    }
    benchmark::Preset preset = *found;
    const bool custom = options.width || options.height || options.quality || options.scene_scale;
    preset.width = options.width.value_or(preset.width);
    preset.height = options.height.value_or(preset.height);
    preset.quality = options.quality.value_or(preset.quality);
    preset.scene_scale = options.scene_scale.value_or(preset.scene_scale);
    if (custom) {
        preset.name =
            std::format("Eigene ({} × {}, {})", preset.width, preset.height, preset.quality);
    }
    if (preset.width < 64 || preset.height < 64 || preset.width > 16384 || preset.height > 16384) {
        log::error("Auflösung {} × {} außerhalb von 64 bis 16384", preset.width, preset.height);
        return std::nullopt;
    }
    if (!(preset.scene_scale >= 0.25 && preset.scene_scale <= 1.0)) {
        log::error("--scene-scale muss zwischen 0.25 und 1 liegen");
        return std::nullopt;
    }
    return preset;
}

// Die Dateien aus files, die names nennt (Komma getrennt).
std::optional<std::vector<SceneFile>> select_files(std::string_view names,
                                                   const std::vector<SceneFile>& files) {
    std::vector<SceneFile> selected;
    while (!names.empty()) {
        const auto comma = names.find(',');
        const std::string_view name = names.substr(0, comma);
        names = comma == std::string_view::npos ? std::string_view{} : names.substr(comma + 1);
        const auto found = std::ranges::find(files, name, &SceneFile::name);
        if (found == files.end()) {
            log::error("„{}“ unbekannt (--list zeigt alle)", name);
            return std::nullopt;
        }
        selected.push_back(*found);
    }
    return selected;
}

// Was mit der GPU gemessen wird: Szenen nach --scenes, danach Stresstests nach --stress; ohne
// Auswahl (auch --server) alle Szenen.
std::optional<std::vector<SceneFile>> select_scenes(const Options& options,
                                                    const BenchmarkFiles& files) {
    std::optional<std::vector<SceneFile>> scenes =
        options.scenes                     ? select_files(*options.scenes, files.scenes)
        : options.stress || options.server ? std::vector<SceneFile>{}
                                           : files.scenes;
    const auto stress = !options.stress            ? std::vector<SceneFile>{}
                        : options.stress == "alle" ? files.stress
                                                   : select_files(*options.stress, files.stress);
    if (!scenes || !stress) {
        return std::nullopt;
    }
    scenes->insert(scenes->end(), stress->begin(), stress->end());
    return scenes;
}

// Schalter zum Prüfen: weniger Stufen, kürzere Läufe.
void shorten(benchmark::StressDesc& stress, const Options& options) {
    if (options.stages) {
        stress.stages.resize(std::min<usize>(stress.stages.size(), *options.stages));
    }
    stress.seconds = std::min(stress.seconds, options.seconds.value_or(stress.seconds));
}

// Liest eine Szene oder einen Stresstest mit den Schaltern zum Prüfen.
std::optional<benchmark::SceneDesc> read_scene(const SceneFile& file, const Options& options) {
    const auto value = read_json(file.path);
    if (!value) {
        return std::nullopt;
    }
    auto desc = benchmark::parse_scene(*value);
    if (!desc) {
        log::error("{}: {}", file.path, desc.error());
        return std::nullopt;
    }
    if (options.view) {
        static_cast<void>(benchmark::override_view_distance(*desc, *options.view));
    }
    if (desc->stress) {
        shorten(*desc->stress, options);
    }
    return *std::move(desc);
}

std::optional<benchmark::ServerDesc> read_server(const SceneFile& file, const Options& options) {
    const auto value = read_json(file.path);
    if (!value) {
        return std::nullopt;
    }
    auto desc = benchmark::parse_server(*value);
    if (!desc) {
        log::error("{}: {}", file.path, desc.error());
        return std::nullopt;
    }
    shorten(desc->stress, options);
    return *std::move(desc);
}

benchmark::Hardware hardware_of(const rhi::Capabilities& capabilities) {
    return {.system = platform::system_info(),
            .gpu = {.name = capabilities.device_name,
                    .vendor_id = capabilities.vendor_id,
                    .device_id = capabilities.device_id,
                    .driver = capabilities.driver,
                    .api_version = capabilities.api_version,
                    .memory_bytes = capabilities.device_local_bytes}};
}

// Schalter mit Zahlen im erlaubten Bereich?
bool check_ranges(const Options& options) {
    if (options.step && !(*options.step > 0.0 && *options.step <= 60.0)) {
        log::error("--step muss zwischen 0 und 60 Sekunden liegen");
        return false;
    }
    if (options.view && !(*options.view >= 100.0 && *options.view <= 100000.0)) {
        log::error("--view muss zwischen 100 und 100000 m liegen");
        return false;
    }
    if (options.seconds && !(*options.seconds >= 0.1)) {
        log::error("--seconds muss mindestens 0.1 sein");
        return false;
    }
    if (options.stages == 0u || options.settle == 0u) {
        log::error("--stages und --settle müssen mindestens 1 sein");
        return false;
    }
    return true;
}

// Alles, was ein Aufruf misst, vor dem Start gelesen: Ein Fehler in der letzten Szene soll nicht
// nach Minuten kommen.
struct Plan {
    std::vector<SceneFile> scenes;
    std::vector<benchmark::SceneDesc> scene_descs;
    std::vector<SceneFile> servers;
    std::vector<benchmark::ServerDesc> server_descs;
};

std::optional<Plan> make_plan(const Options& options, const BenchmarkFiles& files) {
    auto scenes = select_scenes(options, files);
    auto servers = !options.server            ? std::vector<SceneFile>{}
                   : options.server == "alle" ? files.servers
                                              : select_files(*options.server, files.servers);
    if (!scenes || !servers) {
        return std::nullopt;
    }
    if (scenes->empty() && servers->empty()) {
        log::error("Nichts zu messen: Keine Szene, kein Stresstest und kein Server gewählt");
        return std::nullopt;
    }
    Plan plan{.scenes = *std::move(scenes),
              .scene_descs = {},
              .servers = *std::move(servers),
              .server_descs = {}};
    plan.scene_descs.reserve(plan.scenes.size());
    for (const SceneFile& scene : plan.scenes) {
        auto desc = read_scene(scene, options);
        if (!desc) {
            return std::nullopt;
        }
        plan.scene_descs.push_back(*std::move(desc));
    }
    plan.server_descs.reserve(plan.servers.size());
    for (const SceneFile& server : plan.servers) {
        auto desc = read_server(server, options);
        if (!desc) {
            return std::nullopt;
        }
        plan.server_descs.push_back(*std::move(desc));
    }
    return plan;
}

using Clock = std::chrono::steady_clock;

f64 ms_since(Clock::time_point start) {
    return std::chrono::duration<f64, std::milli>(Clock::now() - start).count();
}

// Misst die Server des Plans in den Bericht; ohne GPU und Fenster.
bool measure_servers(const Options& options, const Plan& plan, const asset::AssetDatabase* database,
                     const asset::AssetCache* cache, benchmark::Report& report) {
    benchmark::ServerRunConfig config{.database = database, .cache = cache, .rules = report.rules};
    config.settle_ticks = options.settle.value_or(config.settle_ticks);
    for (usize i = 0; i < plan.servers.size(); ++i) {
        // Eigener Name im Bericht: Ein Stresstest darf heißen wie ein Server.
        const std::string name = "server-" + plan.servers[i].name;
        auto result = benchmark::run_server(name, plan.server_descs[i], config);
        if (!result) {
            log::error("{}: {}", name, result.error());
            return false;
        }
        report.stress.push_back(*std::move(result));
    }
    return true;
}

// Misst die Szenen und Stresstests des Plans in den Bericht.
bool measure_scenes(const Options& options, const Plan& plan, const benchmark::Preset& preset,
                    render::Quality quality, const asset::AssetDatabase* database,
                    const asset::AssetCache* cache, benchmark::Report& report) {
    const auto started = Clock::now();
    // Fenster (außer --headless) und Device; immer ohne VSync, die Bildrate ist offen.
    std::unique_ptr<benchmark::Display> display;
    if (!options.headless) {
        auto created = benchmark::Display::create(std::min(preset.width, 1600u),
                                                  std::min(preset.height, 900u));
        if (!created) {
            log::error("Kein Fenster ({}); weiter mit --headless", created.error());
        } else {
            display = *std::move(created);
        }
    }
    rhi::DeviceDesc device_desc{
        .application_name = "NGine Benchmark",
        .enable_validation = options.validation,
        .vsync = false,
        .surface = display ? std::optional{display->surface()} : std::nullopt,
        .disabled_features = {.mesh_shader = options.baseline || options.no_mesh_shaders,
                              .ray_tracing = options.baseline || options.no_raytracing},
    };
#ifndef NDEBUG
    device_desc.enable_validation = true;
#endif
    auto device = rhi::vulkan::create_device(device_desc);
    if (!device) {
        log::error("{}", device.error());
        return false;
    }
    if (display) {
        if (auto gpu = display->create_gpu(**device); !gpu) {
            log::error("{}", gpu.error());
            return false;
        }
    }

    const benchmark::FixedStep fixed{options.step.value_or(benchmark::FixedStep::default_step)};
    const benchmark::Realtime realtime;
    const benchmark::TimeBase& time_base =
        options.realtime ? static_cast<const benchmark::TimeBase&>(realtime) : fixed;
    benchmark::RunConfig config{.extent = {preset.width, preset.height},
                                .settings = render::quality_settings(quality),
                                .rules = report.rules,
                                .time_base = &time_base,
                                .detail = options.detail,
                                .database = database,
                                .cache = cache};
    // Feste Auflösung der Szene: Die dynamische würde die Arbeit je Frame ändern.
    config.settings.resolution_scale = static_cast<f32>(preset.scene_scale);
    config.settings.dynamic_resolution = false;
    config.settle_frames = options.settle.value_or(config.settle_frames);

    report.preset = preset.name;
    report.time_base = options.step && !options.realtime
                           ? std::format("{}, {} s je Frame", time_base.name(), *options.step)
                           : std::string{time_base.name()};
    report.width = preset.width;
    report.height = preset.height;
    report.quality = std::string{render::quality_name(quality)};
    report.scene_scale = preset.scene_scale;
    report.view_distance = options.view.value_or(0.0);
    report.hardware = hardware_of((*device)->capabilities());
    report.startup_ms += ms_since(started);
    log::info("Benchmark: {} auf {} ({}), {} Szenen und Stresstests, Zeitbasis {}", report.preset,
              report.hardware.gpu.name, report.hardware.gpu.driver, plan.scenes.size(),
              report.time_base);

    bool ok = true;
    for (usize i = 0; i < plan.scenes.size(); ++i) {
        const std::string& name = plan.scenes[i].name;
        const benchmark::SceneDesc& desc = plan.scene_descs[i];
        const auto& stress = desc.stress;
        config.time_base =
            stress && benchmark::follows_clock(stress->kind) ? &realtime : &time_base;
        auto result = benchmark::run_scene(**device, display.get(), name, desc, config);
        if (!result) {
            log::error("{}: {}", name, result.error());
            ok = false;
            break;
        }
        if (stress) {
            report.stress.push_back(benchmark::split_stages(*std::move(result), desc.title, *stress,
                                                            config.rules.runs));
        } else {
            report.scenes.push_back(*std::move(result));
        }
    }
    report.assets_from_source =
        render::model_load_counts().source + render::texture_load_counts().source;
    if (report.assets_from_source > 0) {
        log::warn("{} Modelle und Texturen kamen aus den Quellen statt gekocht aus dem Cache: "
                  "Texturen brauchen so viermal so viel Speicher. Vorher ngine_cook ausführen.",
                  report.assets_from_source);
    }
    if (const auto errors = (*device)->validation_errors(); errors > 0) {
        log::error("Die Validation Layers haben {} Fehler gemeldet", errors);
        ok = false;
    }
    if (display) {
        display->release_gpu();
    }
    return ok;
}

int run_measure(const Options& options) {
    const auto started = Clock::now();
    const auto files = find_files();
    if (!files) {
        return exit_error;
    }
    const auto preset = resolve_preset(options, *files);
    const auto rules = resolve_rules(options, benchmark::Rules{});
    if (!preset || !rules || !check_ranges(options)) {
        return exit_error;
    }
    const auto quality = render::parse_quality(preset->quality);
    if (!quality) {
        log::error("Qualitätsstufe „{}“ unbekannt (niedrig, mittel, hoch, ultra)", preset->quality);
        return exit_error;
    }
    const auto plan = make_plan(options, *files);
    if (!plan) {
        return exit_error;
    }
    std::optional<asset::AssetDatabase> database;
    if (auto opened = asset::AssetDatabase::open(files->assets)) {
        database.emplace(*std::move(opened));
    } else {
        log::warn("Asset-Ordner {} lässt sich nicht öffnen: {}", files->assets, opened.error());
    }
    const asset::AssetDatabase* const assets = database ? &*database : nullptr;
    // Gekochte Assets wie im fertigen Spiel; das Paket bringt sie mit.
    const asset::AssetCache cooked{asset::default_cache_dir(files->assets)};

    benchmark::Report report;
    report.engine_version = benchmark::version_text(NGINE_BENCHMARK_COMMIT);
    report.preset = "Server";
    report.rules = *rules;
    report.hardware.system = platform::system_info();
    report.startup_ms = ms_since(started);
    // Server zuerst: Dann laufen noch weder Fenster noch Treiber der GPU mit.
    bool ok = measure_servers(options, *plan, assets, &cooked, report);
    if (!plan->scenes.empty()) {
        ok = measure_scenes(options, *plan, *preset, *quality, assets, &cooked, report) && ok;
    }

    const std::string text = benchmark::to_markdown(report);
    std::fputs(text.c_str(), stdout);
    const std::string out = options.out.value_or("benchmark.json");
    if (const auto written = benchmark::write_report(out, report, options.detail); !written) {
        log::error("{}", written.error());
        return exit_error;
    }
    log::info("Bericht gespeichert: {}", out);
    if (options.markdown) {
        if (const auto written = filesystem::write_text(*options.markdown, text); !written) {
            log::error("{}", written.error());
            return exit_error;
        }
    }
    return ok ? 0 : exit_error;
}

int run(std::span<char*> args) {
    Options options;
    app::CommandLine command_line;
    command_line.values("--compare", 2, [&](std::span<const std::string_view> values) {
        options.compare.assign(values.begin(), values.end());
        return true;
    });
    command_line.value("--preset", options.preset);
    command_line.value("--width", options.width);
    command_line.value("--height", options.height);
    command_line.value("--quality", options.quality);
    command_line.value("--scene-scale", options.scene_scale);
    command_line.value("--scenes", options.scenes);
    command_line.value("--stress", options.stress);
    command_line.value("--server", options.server);
    command_line.value("--markdown", options.markdown);
    command_line.flag("--realtime", options.realtime);
    command_line.flag("--headless", options.headless);
    command_line.flag("--detail", options.detail);
    command_line.flag("--baseline", options.baseline);
    command_line.flag("--no-mesh-shaders", options.no_mesh_shaders);
    command_line.flag("--no-raytracing", options.no_raytracing);
    command_line.flag("--list", options.list);
    command_line.value("--step", options.step);
    command_line.value("--view", options.view);
    command_line.value("--stages", options.stages);
    command_line.value("--seconds", options.seconds);
    command_line.value("--settle", options.settle);
    command_line.flag("--validation", options.validation);
    command_line.value("--rules", options.rules_file);
    command_line.value("--warmup", options.warmup);
    command_line.value("--runs", options.runs);
    command_line.value("--aggregate", options.aggregate);
    command_line.value("--threshold", options.threshold);
    command_line.value("--spread-factor", options.spread_factor);
    command_line.value("--out", options.out);
    command_line.flag("--help", options.help);
    const auto problems = command_line.parse(args);
    for (const std::string& problem : problems) {
        log::error("{}", problem);
    }
    if (options.help || !problems.empty()) {
        print_usage();
        return options.help ? 0 : exit_error;
    }
    if (options.list) {
        return run_list();
    }
    return options.compare.empty() ? run_measure(options) : run_compare(options);
}

} // namespace

int main(int argc, char** argv) {
    // Ausnahmen (z. B. kein Speicher) enden mit Meldung statt mit std::terminate.
    try {
        return run(std::span{argv, static_cast<usize>(argc)});
    } catch (const std::exception& error) {
        log::error("Abbruch: {}", error.what());
    }
    return exit_error;
}
