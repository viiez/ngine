module;

#include <algorithm>
#include <array>
#include <cmath>
#include <expected>
#include <format>
#include <numbers>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// Stresstest als Daten (R7.2): eine Szene des Benchmarks (benchmark.scene) mit dem Zusatz
// "stress", die eine Last in Stufen steigert. Jede Stufe misst dieselben Sekunden des Flugs, so
// entsteht eine Kurve der Kosten über die Last.
//
//   "stress": {
//     "kind": "lights",
//     "stages": [0, 64, 128, 256],
//     "goal": 1024,
//     "budget_ms": 8,
//     "seconds": 5,
//     "spacing": 3
//   }
//
// Was eine Last ist, sagt StressKind. "goal" ist das Ziel für die Engine (Abstimmung von R7,
// Block D), 0 heißt keins; bei Pflanzen zählt es die gezeichneten, nicht den Faktor; "budget_ms"
// die Bildzeit, die bis dahin halten soll (Median, bei Tests nach der Uhr der längste Frame). Die
// Last selbst legt benchmark.workload an; hier stehen Beschreibung, Aufstellung und Auswertung,
// ohne GPU.
export module benchmark.stress;

import ngine.core;
import ngine.math;
import ngine.serialize;

namespace benchmark {

using namespace ngine;
using math::DVec3;

export enum class StressKind : u8 {
    // Netze mit eigener Entity im Bild.
    Objects,
    // Punktlichter ohne Schatten.
    Lights,
    // Faktor auf die Dichte der Bäume und Büsche; erreicht wird die Zahl der gezeichneten.
    Plants,
    // Sichtweite des Terrains in Metern.
    View,
    // Fallende Körper der Physik.
    Bodies,
    // Animierte Figuren mit Skinning.
    Figures,
    // Eingriffe ins Terrain je Sekunde.
    Digging,
    // Geschwindigkeit der Kamera auf dem Flug in m/s.
    Flight,
    // Spieler auf einem Server ohne GPU (benchmark.server); nicht in einer Szene.
    Players,
    // Spieler in einem Spiel, das der Rechner selbst hostet und zeichnet (benchmark.host_run);
    // nicht
    // in einer Szene.
    Hosting,
};

export struct StressDesc {
    StressKind kind = StressKind::Objects;
    // Lasten, steigend.
    std::vector<f64> stages;
    // Ziel für die Last, 0: keins.
    f64 goal = 0.0;
    f64 budget_ms = 8.0;
    // Gemessene Zeit je Stufe und Lauf in Sekunden der Szene.
    f64 seconds = 5.0;
    // Abstand in Metern, in dem Objekte, Lichter, Körper und Figuren stehen.
    f64 spacing = 1.5;

    friend bool operator==(const StressDesc&, const StressDesc&) = default;
};

namespace {

struct KindInfo {
    StressKind kind;
    // Name in der Datei.
    std::string_view name;
    // Einheit der Last und dessen, was davon ankam.
    std::string_view unit;
    std::string_view reached;
    // Das Ziel zählt, was ankam, statt der eingestellten Last.
    bool goal_is_reached;
    // Folgt der Uhr: Nachladen und Umbauen des Terrains sind hier gerade das, was gemessen wird.
    // Im Budget muss dann der längste Frame bleiben, sonst der Median.
    bool realtime;
};

constexpr std::array kinds{
    KindInfo{StressKind::Objects, "objects", "objects", "instances", false, false},
    KindInfo{StressKind::Lights, "lights", "lights", "lights in the image", false, false},
    KindInfo{StressKind::Plants, "plants", "× density", "plants in the image", true, false},
    KindInfo{StressKind::View, "view", "m view", "chunks in the image", false, false},
    KindInfo{StressKind::Bodies, "bodies", "bodies", "moving bodies", false, false},
    KindInfo{StressKind::Figures, "figures", "figures", "deformed meshes", false, false},
    KindInfo{StressKind::Digging, "digging", "edits/s", "edits", false, true},
    KindInfo{StressKind::Flight, "flight", "m/s", "chunks in the image", false, true},
    KindInfo{StressKind::Players, "players", "players", "in motion", false, true},
    KindInfo{StressKind::Hosting, "hosting", "players", "in the game", false, true},
};

const KindInfo& info_of(StressKind kind) {
    return *std::ranges::find(kinds, kind, &KindInfo::kind);
}

} // namespace

export [[nodiscard]] std::string_view to_string(StressKind kind) {
    return info_of(kind).name;
}
export [[nodiscard]] std::optional<StressKind> parse_stress_kind(std::string_view text) {
    const auto found = std::ranges::find(kinds, text, &KindInfo::name);
    return found != kinds.end() ? std::optional{found->kind} : std::nullopt;
}
// Einheit der Last, z. B. „Lichter“.
export [[nodiscard]] std::string_view load_unit(StressKind kind) {
    return info_of(kind).unit;
}
// Was RunRecorder::note_reached() für diese Art zählt, z. B. „Pflanzen im Bild“.
export [[nodiscard]] std::string_view reached_unit(StressKind kind) {
    return info_of(kind).reached;
}
// Einheit des Ziels: die der Last oder dessen, was ankam.
export [[nodiscard]] std::string_view goal_unit(StressKind kind) {
    const KindInfo& info = info_of(kind);
    return info.goal_is_reached ? info.reached : info.unit;
}
// Ob der Test der Uhr folgt statt einem festen Schritt je Frame.
export [[nodiscard]] bool follows_clock(StressKind kind) {
    return info_of(kind).realtime;
}

// Last als Text ohne überflüssige Stellen: 256, 0.5.
export [[nodiscard]] std::string load_text(f64 load) {
    return load == std::floor(load) ? std::format("{:.0f}", load) : std::format("{:.2f}", load);
}

// Höchstens so viele Stufen; so bleibt ein Test unter ein paar Minuten.
export inline constexpr usize max_stages = 16;

// Liest den Abschnitt "stress" einer Szene. Unbekannte Felder sind Fehler, damit ein Tippfehler
// nicht still die Vorgabe misst.
export [[nodiscard]] std::expected<StressDesc, std::string> parse_stress(const json::Value& value) {
    const json::Object* object = value.object();
    if (object == nullptr) {
        return std::unexpected("stress: expected a JSON object");
    }
    StressDesc desc;
    bool has_kind = false;
    for (const json::Member& member : *object) {
        if (member.key == "kind") {
            const std::string* text = member.value.string();
            const auto kind = text != nullptr ? parse_stress_kind(*text) : std::nullopt;
            if (!kind) {
                std::string names;
                for (const KindInfo& info : kinds) {
                    names += names.empty() ? "" : ", ";
                    names += info.name;
                }
                return std::unexpected("stress: kind must be one of " + names);
            }
            desc.kind = *kind;
            has_kind = true;
        } else if (member.key == "stages") {
            const json::Array* stages = member.value.array();
            if (stages == nullptr || stages->empty() || stages->size() > max_stages) {
                return std::unexpected(
                    std::format("stress: stages needs 1 to {} numbers", max_stages));
            }
            for (const json::Value& stage : *stages) {
                const auto load = stage.to_f64();
                const f64 previous = desc.stages.empty() ? -1.0 : desc.stages.back();
                if (!load || !std::isfinite(*load) || *load < 0.0 || *load <= previous) {
                    return std::unexpected("stress: stages must increase from 0");
                }
                desc.stages.push_back(*load);
            }
        } else {
            struct Field {
                std::string_view key;
                f64 StressDesc::* target;
                f64 min;
                f64 max;
            };
            constexpr std::array fields{
                Field{"goal", &StressDesc::goal, 0.0, 1e9},
                Field{"budget_ms", &StressDesc::budget_ms, 0.1, 1000.0},
                Field{"seconds", &StressDesc::seconds, 0.1, 600.0},
                Field{"spacing", &StressDesc::spacing, 0.1, 100.0},
            };
            const auto field = std::ranges::find(fields, member.key, &Field::key);
            if (field == fields.end()) {
                return std::unexpected("stress: unknown field " + member.key);
            }
            const auto number = member.value.to_f64();
            if (!number || !(*number >= field->min && *number <= field->max)) {
                return std::unexpected(std::format("stress: {} must be a number from {} to {}",
                                                   field->key, field->min, field->max));
            }
            desc.*(field->target) = *number;
        }
    }
    if (!has_kind || desc.stages.empty()) {
        return std::unexpected("stress: kind and stages are missing");
    }
    return desc;
}

export [[nodiscard]] json::Value to_json(const StressDesc& desc) {
    json::Value value;
    value["kind"] = to_string(desc.kind);
    json::Value& stages = value["stages"];
    stages = json::Value{json::Array{}};
    for (const f64 load : desc.stages) {
        stages.push_back(load);
    }
    value["goal"] = desc.goal;
    value["budget_ms"] = desc.budget_ms;
    value["seconds"] = desc.seconds;
    value["spacing"] = desc.spacing;
    return value;
}

// Platz index von count auf einem Quadrat um den Ursprung, Zeile für Zeile (x, z in Metern).
export [[nodiscard]] DVec3 grid_offset(u32 index, u32 count, f64 spacing) {
    const auto side = std::max(1u, static_cast<u32>(std::ceil(std::sqrt(static_cast<f64>(count)))));
    const u32 row = index / side;
    const u32 column = index % side;
    const f64 middle = static_cast<f64>(side - 1) * 0.5;
    return {(static_cast<f64>(column) - middle) * spacing, 0.0,
            (static_cast<f64>(row) - middle) * spacing};
}

// Stelle des Eingriffs index auf einer Kreisfläche um den Ursprung (x, z in Metern): Spirale im
// goldenen Winkel über cycle Stellen, dann von vorn. Aufeinanderfolgende Eingriffe liegen weit
// auseinander und treffen verschiedene Chunks.
export [[nodiscard]] DVec3 dig_offset(u32 index, f64 radius, u32 cycle = 256) {
    const u32 place = index % cycle;
    const f64 distance =
        radius * std::sqrt((static_cast<f64>(place) + 0.5) / static_cast<f64>(cycle));
    constexpr f64 golden_angle = std::numbers::pi * (3.0 - 2.2360679774997896964);
    const f64 angle = golden_angle * static_cast<f64>(place);
    return {distance * std::cos(angle), 0.0, distance * std::sin(angle)};
}

// Wie viel Last das Budget trägt: die Stelle, an der die Kurve cost_ms über loads das Budget zum
// ersten Mal übersteigt, zwischen den Stufen geradlinig. Hält es über alle Stufen, steht held auf
// true und load auf der letzten.
export struct BudgetLoad {
    f64 load = 0.0;
    bool held = false;
};
export [[nodiscard]] BudgetLoad load_within_budget(std::span<const f64> loads,
                                                   std::span<const f64> cost_ms, f64 budget_ms) {
    verify(loads.size() == cost_ms.size(), "load_within_budget: one value per load");
    for (usize i = 0; i < loads.size(); ++i) {
        if (cost_ms[i] <= budget_ms) {
            continue;
        }
        if (i == 0) {
            return {};
        }
        const f64 share = (budget_ms - cost_ms[i - 1]) / (cost_ms[i] - cost_ms[i - 1]);
        return {.load = loads[i - 1] + (loads[i] - loads[i - 1]) * share};
    }
    return {.load = loads.empty() ? 0.0 : loads.back(), .held = !loads.empty()};
}

} // namespace benchmark
