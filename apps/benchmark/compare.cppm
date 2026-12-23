module;

#include <algorithm>
#include <cmath>
#include <format>
#include <string>
#include <string_view>
#include <vector>

// Vergleich zweier Berichte (R7.2, --compare): je Szene und Kennzahl die Änderung, bewertet nach
// den Regeln. Eine Änderung zählt nur, wenn sie über der relativen Schwelle und über der Streuung
// der Läufe liegt; so meldet der Vergleich zweier Läufe desselben Builds nichts.
export module benchmark.compare;

import ngine.core;
import benchmark.report;
import benchmark.rules;

namespace benchmark {

using namespace ngine;

export enum class Change : u8 {
    // Innerhalb von Schwelle oder Streuung.
    None,
    Better,
    Worse,
};

export struct MetricComparison {
    std::string scene;
    Metric metric = Metric::AverageFps;
    f64 base = 0.0;
    f64 current = 0.0;
    // (current - base) / base; 0, wenn base 0 ist.
    f64 relative = 0.0;
    // Die größere Streuung der beiden Berichte.
    f64 spread = 0.0;
    Change change = Change::None;
};

export struct Comparison {
    Rules rules;
    std::vector<MetricComparison> metrics;
    f64 base_score = 0.0;
    f64 current_score = 0.0;
    // Szenen, die nur in einem der beiden Berichte stehen.
    std::vector<std::string> unmatched_scenes;

    [[nodiscard]] usize count(Change change) const noexcept {
        return static_cast<usize>(std::ranges::count(metrics, change, &MetricComparison::change));
    }
};

// Bewertet eine Kennzahl: Änderung über rules.threshold (relativ) und über rules.spread_factor ×
// spread (absolut).
export [[nodiscard]] Change classify(Metric metric, f64 base, f64 current, f64 spread,
                                     const Rules& rules) noexcept {
    const f64 delta = current - base;
    const f64 relative = base != 0.0 ? delta / base : 0.0;
    if (std::abs(relative) <= rules.threshold || std::abs(delta) <= rules.spread_factor * spread) {
        return Change::None;
    }
    return (delta > 0.0) == higher_is_better(metric) ? Change::Better : Change::Worse;
}

// Vergleicht current mit base nach rules (z. B. den Regeln von current oder denen der
// Kommandozeile). Szenen und Stufen der Stresstests werden über ihren Namen zugeordnet; Punktzahlen
// nur über die Szenen beider Berichte, damit eine neue Szene die Punktzahl nicht verschiebt.
export [[nodiscard]] Comparison compare(const Report& base, const Report& current,
                                        const Rules& rules) {
    Comparison result{.rules = rules};
    std::vector<SceneResult> base_common;
    std::vector<SceneResult> current_common;
    const std::vector<const SceneResult*> base_results = comparable_results(base);
    const std::vector<const SceneResult*> current_results = comparable_results(current);
    for (usize i = 0; i < current_results.size(); ++i) {
        const SceneResult& scene = *current_results[i];
        const auto match = std::ranges::find(base_results, scene.scene, &SceneResult::scene);
        if (match == base_results.end()) {
            result.unmatched_scenes.push_back(scene.scene);
            continue;
        }
        const SceneResult& before_scene = **match;
        // Die Szenen stehen vorn; Stufen der Stresstests zählen nicht zur Punktzahl.
        if (i < current.scenes.size()) {
            base_common.push_back(before_scene);
            current_common.push_back(scene);
        }
        for (const Metric metric : all_metrics) {
            const MetricStats before = scene_metric(before_scene, metric, rules);
            const MetricStats after = scene_metric(scene, metric, rules);
            const f64 spread = std::max(before.spread, after.spread);
            result.metrics.push_back({
                .scene = scene.scene,
                .metric = metric,
                .base = before.value,
                .current = after.value,
                .relative = before.value != 0.0 ? (after.value - before.value) / before.value : 0.0,
                .spread = spread,
                .change = classify(metric, before.value, after.value, spread, rules),
            });
        }
    }
    for (const SceneResult* scene : base_results) {
        if (std::ranges::find(current_results, scene->scene, &SceneResult::scene) ==
            current_results.end()) {
            result.unmatched_scenes.push_back(scene->scene);
        }
    }
    result.base_score = score(base_common, rules);
    result.current_score = score(current_common, rules);
    return result;
}

// Als Markdown: Punktzahl und eine Zeile je Szene und Kennzahl, Änderungen markiert.
export [[nodiscard]] std::string to_markdown(const Comparison& comparison) {
    const auto mark = [](Change change) -> std::string_view {
        switch (change) {
        case Change::Better: return "besser";
        case Change::Worse: return "**schlechter**";
        case Change::None: break;
        }
        return "–";
    };
    std::string text = std::format(
        "# Vergleich\n\nPunktzahl {:.0f} → {:.0f}; {} besser, {} schlechter (Schwelle {:.1f} %, "
        "{:.1f} × Streuung, {} der Läufe)\n\n"
        "| Szene | Kennzahl | vorher | nachher | Änderung | Streuung | Bewertung |\n"
        "| --- | --- | ---: | ---: | ---: | ---: | --- |\n",
        comparison.base_score, comparison.current_score, comparison.count(Change::Better),
        comparison.count(Change::Worse), comparison.rules.threshold * 100.0,
        comparison.rules.spread_factor, to_string(comparison.rules.aggregate));
    for (const MetricComparison& entry : comparison.metrics) {
        text += std::format("| {} | {} | {:.2f} | {:.2f} | {:+.1f} % | {:.2f} | {} |\n",
                            entry.scene, metric_name(entry.metric), entry.base, entry.current,
                            entry.relative * 100.0, entry.spread, mark(entry.change));
    }
    if (!comparison.unmatched_scenes.empty()) {
        text += "\nNur in einem der Berichte:";
        for (const std::string& scene : comparison.unmatched_scenes) {
            text += ' ';
            text += scene;
        }
        text += "\n";
    }
    return text;
}

} // namespace benchmark
