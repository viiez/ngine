module;

#include <expected>
#include <format>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// Ergebnis der Mikrobenchmarks (R7.2, ngine_bench): mittlere Dauer je Messung mit Vertrauensbereich
// und der Rechner, auf dem sie lief. Als JSON für den nächtlichen Trend, als Markdown zum Lesen.
export module benchmark.micro;

import ngine.core;
import ngine.filesystem;
import ngine.platform;
import ngine.serialize;
import benchmark.report;

namespace benchmark {

using namespace ngine;

export inline constexpr std::string_view micro_format = "ngine.bench";
export inline constexpr u32 micro_format_version = 1;

// Eine Messung. Zeiten in Nanosekunden für einen Durchlauf; was ein Durchlauf umfasst (etwa 1.000
// Entities), sagt der Name.
export struct MicroResult {
    std::string group;
    std::string name;
    f64 mean_ns = 0.0;
    // Bereich, in dem der Mittelwert mit 95 % Wahrscheinlichkeit liegt (Bootstrap von Catch2).
    f64 low_ns = 0.0;
    f64 high_ns = 0.0;
    f64 deviation_ns = 0.0;
    u32 samples = 0;
};

export struct MicroReport {
    std::string engine_version;
    platform::SystemInfo system;
    std::vector<MicroResult> results;
};

// Dauer mit drei gültigen Stellen in der passenden Einheit, z. B. "4.21 µs".
export [[nodiscard]] std::string duration_text(f64 ns) {
    struct Unit {
        f64 ns;
        std::string_view name;
    };
    Unit unit{1.0, "ns"};
    for (const Unit larger : {Unit{1e3, "µs"}, Unit{1e6, "ms"}, Unit{1e9, "s"}}) {
        // Ab 999,5 rundet die kleinere Einheit auf 1000.
        unit = ns >= larger.ns * 0.9995 ? larger : unit;
    }
    const f64 value = ns / unit.ns;
    const int digits = value >= 99.95 ? 0 : value >= 9.995 ? 1 : 2;
    return std::format("{:.{}f} {}", value, digits, unit.name);
}

export [[nodiscard]] json::Value to_json(const MicroReport& report) {
    json::Value value;
    value["format"] = micro_format;
    value["version"] = micro_format_version;
    value["engine_version"] = report.engine_version;
    value["hardware"] = to_json(report.system);
    json::Value& results = value["results"];
    results = json::Value{json::Array{}};
    for (const MicroResult& result : report.results) {
        json::Value entry;
        entry["group"] = result.group;
        entry["name"] = result.name;
        entry["mean_ns"] = result.mean_ns;
        entry["low_ns"] = result.low_ns;
        entry["high_ns"] = result.high_ns;
        entry["deviation_ns"] = result.deviation_ns;
        entry["samples"] = result.samples;
        results.push_back(std::move(entry));
    }
    return value;
}

export [[nodiscard]] std::string to_markdown(const MicroReport& report) {
    std::string text = std::format("# Microbenchmarks\n\n"
                                   "| | |\n"
                                   "| --- | --- |\n"
                                   "| Engine | {} |\n"
                                   "{}\n"
                                   "| Group | Measurement | Mean | 95 % | Spread |\n"
                                   "| --- | --- | ---: | ---: | ---: |\n",
                                   report.engine_version, system_rows(report.system));
    for (const MicroResult& result : report.results) {
        text +=
            std::format("| {} | {} | {} | {} to {} | {:.1f} % |\n", result.group, result.name,
                        duration_text(result.mean_ns), duration_text(result.low_ns),
                        duration_text(result.high_ns),
                        result.mean_ns > 0.0 ? result.deviation_ns / result.mean_ns * 100.0 : 0.0);
    }
    return text;
}

export [[nodiscard]] std::expected<void, std::string> write_micro(std::string_view path,
                                                                  const MicroReport& report) {
    return filesystem::write_text(path, json::write(to_json(report)));
}

} // namespace benchmark
