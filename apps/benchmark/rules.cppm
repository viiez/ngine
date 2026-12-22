module;

#include <algorithm>
#include <cmath>
#include <expected>
#include <format>
#include <numeric>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// Regeln für Läufe und Auswertung des Benchmarks (R7.2): Aufwärmen, Zahl der Läufe, wie Läufe zu
// einem Wert werden und ab wann ein Vergleich eine Änderung meldet. Vorgaben nach dem Plan, alles
// über die Kommandozeile oder eine Datei mit Regeln (JSON) anpassbar.
export module benchmark.rules;

import ngine.core;
import ngine.serialize;

namespace benchmark {

using namespace ngine;

// Wie die Läufe einer Szene zu einem Wert werden.
export enum class Aggregate : u8 {
    // Mittlerer Wert; bei gerader Zahl das Mittel der beiden mittleren. Robust gegen einen
    // Ausreißer.
    Median,
    Mean,
    // Der beste Lauf: höchste Bilder pro Sekunde bzw. kürzeste Bildzeit.
    Best,
};

export struct Rules {
    // Zeit der Szene vor der Messung, damit Caches, Takt und Streaming eingeschwungen sind.
    f64 warmup_seconds = 10.0;
    // Gemessene Läufe je Szene.
    u32 runs = 3;
    Aggregate aggregate = Aggregate::Median;
    // Ein Vergleich meldet eine Änderung, wenn sie relativ über threshold liegt und zugleich über
    // spread_factor mal der Streuung der Läufe (die größere der beiden Berichte).
    f64 threshold = 0.02;
    f64 spread_factor = 2.0;

    friend bool operator==(const Rules&, const Rules&) = default;
};

export [[nodiscard]] std::string_view to_string(Aggregate aggregate) noexcept {
    switch (aggregate) {
    case Aggregate::Median: return "median";
    case Aggregate::Mean: return "mean";
    case Aggregate::Best: return "best";
    }
    return "median";
}

export [[nodiscard]] std::optional<Aggregate> parse_aggregate(std::string_view text) noexcept {
    for (const Aggregate aggregate : {Aggregate::Median, Aggregate::Mean, Aggregate::Best}) {
        if (text == to_string(aggregate)) {
            return aggregate;
        }
    }
    return std::nullopt;
}

// Fasst die Werte der Läufe zusammen. higher_is_better entscheidet, welcher Lauf bei
// Aggregate::Best zählt. Keine Werte: 0.
export [[nodiscard]] f64 aggregate(std::span<const f64> values, Aggregate how,
                                   bool higher_is_better) {
    if (values.empty()) {
        return 0.0;
    }
    switch (how) {
    case Aggregate::Mean:
        return std::accumulate(values.begin(), values.end(), 0.0) / static_cast<f64>(values.size());
    case Aggregate::Best:
        return higher_is_better ? std::ranges::max(values) : std::ranges::min(values);
    case Aggregate::Median: break;
    }
    std::vector<f64> sorted(values.begin(), values.end());
    std::ranges::sort(sorted);
    const usize middle = sorted.size() / 2;
    return sorted.size() % 2 == 1 ? sorted[middle] : (sorted[middle - 1] + sorted[middle]) / 2.0;
}

// Streuung der Läufe als Standardabweichung der Stichprobe (n - 1). Unter zwei Werten: 0.
export [[nodiscard]] f64 spread(std::span<const f64> values) {
    if (values.size() < 2) {
        return 0.0;
    }
    const f64 mean =
        std::accumulate(values.begin(), values.end(), 0.0) / static_cast<f64>(values.size());
    f64 sum = 0.0;
    for (const f64 value : values) {
        sum += (value - mean) * (value - mean);
    }
    return std::sqrt(sum / static_cast<f64>(values.size() - 1));
}

export [[nodiscard]] json::Value to_json(const Rules& rules) {
    json::Value value;
    value["warmup_seconds"] = rules.warmup_seconds;
    value["runs"] = rules.runs;
    value["aggregate"] = to_string(rules.aggregate);
    value["threshold"] = rules.threshold;
    value["spread_factor"] = rules.spread_factor;
    return value;
}

// Liest Regeln; fehlende Felder behalten die Werte aus base, z. B. den Vorgaben oder den Regeln
// eines Berichts. Unbekannte Felder und ungültige Werte sind Fehler, damit sich Tippfehler in
// einer Datei mit Regeln nicht still verlieren.
export [[nodiscard]] std::expected<Rules, std::string> rules_from_json(const json::Value& value,
                                                                       Rules base = {}) {
    const json::Object* object = value.object();
    if (object == nullptr) {
        return std::unexpected("Regeln: ein JSON-Objekt erwartet");
    }
    const auto number = [](const json::Value& field, std::string_view key,
                           f64 min) -> std::expected<f64, std::string> {
        const auto parsed = field.to_f64();
        if (!parsed || !(*parsed >= min)) {
            return std::unexpected(std::format("Regeln: {} muss eine Zahl ab {} sein", key, min));
        }
        return *parsed;
    };
    for (const json::Member& member : *object) {
        if (member.key == "warmup_seconds") {
            const auto seconds = number(member.value, member.key, 0.0);
            if (!seconds) {
                return std::unexpected(seconds.error());
            }
            base.warmup_seconds = *seconds;
        } else if (member.key == "runs") {
            const auto runs = member.value.to_u64();
            if (!runs || *runs < 1 || *runs > 1000) {
                return std::unexpected("Regeln: runs muss eine ganze Zahl von 1 bis 1000 sein");
            }
            base.runs = static_cast<u32>(*runs);
        } else if (member.key == "aggregate") {
            const std::string* text = member.value.string();
            const auto aggregate = text != nullptr ? parse_aggregate(*text) : std::nullopt;
            if (!aggregate) {
                return std::unexpected("Regeln: aggregate muss median, mean oder best sein");
            }
            base.aggregate = *aggregate;
        } else if (member.key == "threshold") {
            const auto threshold = number(member.value, member.key, 0.0);
            if (!threshold) {
                return std::unexpected(threshold.error());
            }
            base.threshold = *threshold;
        } else if (member.key == "spread_factor") {
            const auto factor = number(member.value, member.key, 0.0);
            if (!factor) {
                return std::unexpected(factor.error());
            }
            base.spread_factor = *factor;
        } else {
            return std::unexpected("Regeln: unbekanntes Feld " + member.key);
        }
    }
    return base;
}

} // namespace benchmark
