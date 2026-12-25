module;

#include <expected>
#include <format>
#include <optional>
#include <string>
#include <string_view>

// Server-Benchmark als Daten (R7.2): welche Szene der Server ohne GPU lädt und mit wie vielen
// simulierten Spielern er sie in Stufen rechnet. Eine Datei je Test unter assets/benchmark/server:
//
//   {
//     "format": "ngine.benchmark-server",
//     "version": 1,
//     "title": "Server with playground",
//     "scene": "scenes/playground.json",
//     "stress": {"kind": "players", "stages": [16, 32, 64], "goal": 64, "budget_ms": 16.67,
//                "seconds": 20}
//   }
//
// "scene" steht relativ zum Asset-Ordner. "stress" hat dasselbe Format wie bei den Stresstests
// (benchmark.stress), Bericht und Vergleich sind dieselben: Bildzeit ist hier die Dauer eines
// Ticks, das Budget ein fester Schritt zu 1/60 s. Die Messung macht benchmark.server_run.
export module benchmark.server;

import ngine.core;
import ngine.serialize;
import benchmark.stress;

namespace benchmark {

using namespace ngine;

export inline constexpr std::string_view server_file_format = "ngine.benchmark-server";
export inline constexpr i64 server_file_version = 1;

export struct ServerDesc {
    std::string title;
    std::string scene;
    // kind ist Players, stages sind ganze Zahlen ab 1.
    StressDesc stress;
};

// Höchstens so viele Spieler je Stufe: Alle Bots laufen im Prozess des Servers.
export inline constexpr f64 max_players = 1024.0;

export [[nodiscard]] std::expected<ServerDesc, std::string> parse_server(const json::Value& value) {
    const json::Object* object = value.object();
    if (object == nullptr) {
        return std::unexpected("Server: ein JSON-Objekt erwartet");
    }
    ServerDesc desc;
    bool has_format = false;
    bool has_version = false;
    bool has_stress = false;
    for (const json::Member& member : *object) {
        const std::string* text = member.value.string();
        if (member.key == "format") {
            has_format = text != nullptr && *text == server_file_format;
        } else if (member.key == "version") {
            has_version = member.value.to_i64() == server_file_version;
        } else if (member.key == "title" && text != nullptr) {
            desc.title = *text;
        } else if (member.key == "scene" && text != nullptr) {
            desc.scene = *text;
        } else if (member.key == "stress") {
            auto parsed = parse_stress(member.value);
            if (!parsed) {
                return std::unexpected("Server: " + parsed.error());
            }
            desc.stress = *std::move(parsed);
            has_stress = true;
        } else {
            return std::unexpected("Server: Feld unbekannt oder kein Text: " + member.key);
        }
    }
    if (!has_format || !has_version) {
        return std::unexpected(std::format("Server: format {} und version {} erwartet",
                                           server_file_format, server_file_version));
    }
    if (desc.scene.empty() || !has_stress) {
        return std::unexpected("Server: scene und stress fehlen");
    }
    if (desc.stress.kind != StressKind::Players) {
        return std::unexpected("Server: kind muss players sein");
    }
    for (const f64 players : desc.stress.stages) {
        if (players < 1.0 || players > max_players ||
            players != static_cast<f64>(static_cast<u32>(players))) {
            return std::unexpected(
                std::format("Server: stages braucht ganze Zahlen von 1 bis {:.0f}", max_players));
        }
    }
    return desc;
}

} // namespace benchmark
