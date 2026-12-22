// ngine_benchmark (R7.2): misst Szenen nach Vorgaben und schreibt einen Bericht; vergleicht zwei
// Berichte. Bis Schritt 2 der Iteration kann das Programm nur vergleichen:
//
//   ngine_benchmark --compare <vorher.json> <nachher.json> [Regeln] [--out <datei.md>]
//
// Regeln für den Vergleich: die des Berichts <nachher.json>, darüber eine Datei mit Regeln und
// darüber die Schalter:
//   --rules <datei.json>       Regeln als JSON (Felder wie im Bericht unter „rules“)
//   --aggregate <art>          median, mean oder best: wie die Läufe einer Szene zusammengehen
//   --threshold <anteil>       relative Schwelle einer Änderung, z. B. 0.02 für 2 %
//   --spread-factor <faktor>   Vielfaches der Streuung der Läufe, über dem eine Änderung zählt
//
// Rückgabe wie bei diff: 0 ohne Verschlechterung, 1 mit Verschlechterung, 2 bei Fehlern.

#include <cstdio>
#include <exception>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

import ngine.core;
import ngine.filesystem;
import ngine.serialize;
import app.command_line;
import benchmark.compare;
import benchmark.report;
import benchmark.rules;

namespace {

using namespace ngine;

constexpr int exit_worse = 1;
constexpr int exit_error = 2;

struct Options {
    std::vector<std::string> compare;
    std::optional<std::string> rules_file;
    std::optional<std::string> aggregate;
    std::optional<f64> threshold;
    std::optional<f64> spread_factor;
    std::optional<std::string> out;
    bool help = false;
};

void print_usage() {
    std::fputs("Aufruf: ngine_benchmark --compare <vorher.json> <nachher.json> [--rules <datei>]\n"
               "        [--aggregate median|mean|best] [--threshold <anteil>]\n"
               "        [--spread-factor <faktor>] [--out <datei.md>]\n",
               stdout);
}

// Regeln des Berichts, darüber die Datei, darüber die Schalter.
std::optional<benchmark::Rules> resolve_rules(const Options& options, benchmark::Rules rules) {
    if (options.rules_file) {
        const auto text = filesystem::read_text(*options.rules_file);
        if (!text) {
            log::error("Regeln nicht lesbar: {}", text.error());
            return std::nullopt;
        }
        const auto value = json::parse(*text);
        if (!value) {
            log::error("{}:{}: {}", *options.rules_file, value.error().line, value.error().message);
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
    rules.threshold = options.threshold.value_or(rules.threshold);
    rules.spread_factor = options.spread_factor.value_or(rules.spread_factor);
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

int run(std::span<char*> args) {
    Options options;
    app::CommandLine command_line;
    command_line.values("--compare", 2, [&](std::span<const std::string_view> values) {
        options.compare.assign(values.begin(), values.end());
        return true;
    });
    command_line.value("--rules", options.rules_file);
    command_line.value("--aggregate", options.aggregate);
    command_line.value("--threshold", options.threshold);
    command_line.value("--spread-factor", options.spread_factor);
    command_line.value("--out", options.out);
    command_line.flag("--help", options.help);
    const auto problems = command_line.parse(args);
    for (const std::string& problem : problems) {
        log::error("{}", problem);
    }
    if (options.help || !problems.empty() || options.compare.empty()) {
        print_usage();
        return options.help ? 0 : exit_error;
    }
    return run_compare(options);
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
