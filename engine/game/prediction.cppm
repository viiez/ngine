module;

#include <chrono>
#include <cstddef>
#include <deque>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <utility>

// Vorhersage der eigenen Figur auf dem Client (R5.3, NET-05, ADR 0053). Hängt sich in die feste
// Simulation einer GameWorld, deren Physik im Modus remote rechnet:
//
// - Vor der Physik wird aus den Aktionen (fixed_values()) und dem Blick der Figur ein nummerierter
//   Befehl, und apply_motion() setzt daraus die Wünsche an die Physik, wie auf dem Server das
//   Skript PlayerController (ohne .NET derselbe C++-Code).
// - Nach dem Schritt merkt sich replication::Predictor Befehl und Zustand; die neuesten drei
// Befehle
//   gehen an den Server.
// - Meldet der Server den Stand nach einem Befehl (OwnerState), vergleicht der Predictor und
// rechnet
//   bei Abweichung ab dort mit PhysicsWorld::step_character() neu. Den Sprung in der Darstellung
//   baut ein Versatz in world::Interpolated weich ab.
// - Nach der Länge der Warteschlange beim Server stellt die Vorhersage den Takt ihrer festen
//   Schritte um bis zu ±5 % nach.
// - Die Parameter der Animation der eigenen Figur setzt der Client selbst (wie das Skript).
// - Seit R5.4 gräbt die Vorhersage nach jedem Schritt mit dig wie der Server (DigTimer,
//   figure_dig_target()) und hält den Pinsel über replication::TerrainReceiver vorhergesagt, bis
//   der Server den Befehl bestätigt. Solange die Deltas um die Figur nicht vollständig da sind,
//   wartet die Vorhersage.
//
// Sandbox mit Fenster, Client ohne Fenster und Tests nutzen sie gleich.
export module ngine.game:prediction;

import ngine.core;
import ngine.input;
import ngine.physics;
import ngine.replication;
import :player;
import :world;

export namespace ngine::game {

// Grenze des Blicks nach oben und unten, wie auf dem Server.
constexpr f32 max_pitch = 1.55f;

struct PredictionSettings {
    replication::PredictionSettings predictor;
    // Halbwertszeit, mit der eine Korrektur in der Darstellung abklingt (s).
    f32 smoothing_half_life = 0.06f;
    // Größere Sprünge setzt die Darstellung sofort (m).
    f32 snap_distance = 2.0f;
    // So viele Befehle sollen beim Server warten.
    f32 target_queue = 2.0f;
    // Größte Abweichung des Takts vom Normalen.
    f32 max_rate_change = 0.05f;
};

// Korrekturen nach Ursache (R5.3, Abnahme): Bodies, wenn die Figur auf Client oder Server kurz
// vorher einen beweglichen Körper oder eine andere Figur berührte (Kisten, Kugeln: erwartet, weil
// fremde Körper auf dem Client in der Vergangenheit stehen); sonst Air, wenn sie auf einer Seite in
// der Luft war; sonst Free. Free sollte nahe null sein, sonst rechnen Client und Server
// verschieden. Bis die Figur auf beiden Seiten zum ersten Mal steht (Laden der Welt, Fallen auf
// den Boden), zählt jede Korrektur als loading und nicht pro Minute.
struct CorrectionCounts {
    u64 free = 0;
    u64 bodies = 0;
    u64 air = 0;
    u64 loading = 0;
};

struct PredictionReport {
    replication::PredictionStats predictor;
    // Korrekturen in der letzten Minute, insgesamt und nach Ursache.
    u32 corrections_per_minute = 0;
    CorrectionCounts minute;
    // Alle Korrekturen nach Ursache.
    CorrectionCounts causes;
    // Befehle, die beim Server zuletzt warteten, und deren gleitendes Mittel.
    u32 server_queue = 0;
    f32 server_queue_average = 0.0f;
    // Takt der festen Schritte (1 normal).
    f32 rate = 1.0f;
    // Länge des Versatzes der Darstellung (m).
    f32 smoothing = 0.0f;
    // Gesendete Befehle.
    u64 commands = 0;
    // Zeit des letzten Neurechnens (ms).
    f64 replay_ms = 0.0;
    // Vorhergesagte Pinselstriche (R5.4).
    u64 digs = 0;
    // Die Vorhersage wartet auf die Deltas um die Figur (R5.4).
    bool waiting_for_terrain = false;
};

// Eine Zeile für das Log.
std::string describe_prediction(const PredictionReport& report);

class PlayerPrediction {
public:
    using Send = std::function<void(std::span<const std::byte>)>;

    // game und actions müssen die Vorhersage überleben. send schickt eine Nachricht des Spiels an
    // den Server (unzuverlässig). Die Physik von game rechnet ab jetzt im Modus remote.
    PlayerPrediction(GameWorld& game, input::ActionState& actions, Send send,
                     PredictionSettings settings = {});
    ~PlayerPrediction();
    PlayerPrediction(const PlayerPrediction&) = delete;
    PlayerPrediction& operator=(const PlayerPrediction&) = delete;

    // Deltas des Terrains vom Server (R5.4): Graben wird darüber vorhergesagt, und die Vorhersage
    // wartet, bis die Umgebung der Figur vollständig ist. nullptr: Graben nur lokal, kein Warten.
    void set_terrain(replication::TerrainReceiver* terrain) noexcept {
        terrain_ = terrain;
    }

    // Einmal pro Bild vor der Simulation: die eigene Figur in der Welt des Clients (lokale
    // Kennung, 0 solange unbekannt) und ihre Kennung auf dem Server.
    void set_figure(u64 local, u64 server_id, replication::Mirror& mirror);

    // Einmal pro Bild: Blick und Kamera aus den Aktionen, wie im Spiel (Maus, Stick).
    void look(const input::ActionState& actions);

    // Nachricht des Servers zur eigenen Figur.
    void handle_owner(const replication::OwnerState& owner);

    // Einmal pro Bild nach der Simulation: Versatz abbauen, Animation der eigenen Figur.
    void update(f32 dt);

    [[nodiscard]] u64 figure() const noexcept {
        return figure_;
    }
    // Die Umgebung der Figur ist da (oder es gibt kein Terrain bzw. keinen Empfänger).
    [[nodiscard]] bool terrain_ready();
    // Die eigene Figur ist bekannt und lebt (der Spiegel kann sie zwischen zwei Bildern beenden).
    [[nodiscard]] bool own_alive() const {
        return figure_ != 0 && game_->world().alive(figure_);
    }
    [[nodiscard]] PredictionReport report();

private:
    static physics::CharacterSnapshot to_snapshot(const replication::PredictedState& state);
    static replication::PredictedState to_state(const physics::CharacterSnapshot& snapshot);

    enum class Cause : u8 { Free, Bodies, Air, Loading };

    static void count(CorrectionCounts& counts, Cause cause);

    // Ursache einer Korrektur nach Befehl number: Berührung in den 15 Schritten davor (Client)
    // oder im Stand des Servers, sonst Luft auf einer Seite, sonst frei.
    [[nodiscard]] Cause classify(u32 number, const replication::PredictedState& server,
                                 const std::optional<replication::PredictedState>& mine) const;

    // Wünsche an die Physik aus einem Befehl; Kamera und Graben zählen hier nicht.
    void apply(const replication::Command& command);

    replication::PredictedState replay(const replication::Command& command, f32 dt);

    void before_physics();

    void after_step();

    // Graben wie auf dem Server nach dem Schritt des Befehls (R5.4): mit dig im Takt der
    // DigPause, mit fast auftragen. Ohne Empfänger gräbt es nur lokal.
    void predict_dig(const replication::Command& command);

    GameWorld* game_;
    replication::TerrainReceiver* terrain_ = nullptr;
    DigTimer dig_timer_;
    u64 digs_ = 0;
    input::ActionState* actions_;
    Send send_;
    PredictionSettings settings_;
    replication::Predictor predictor_;
    u64 figure_ = 0;
    u64 animated_ = 0;
    u32 next_number_ = 1;
    std::optional<replication::Command> pending_;
    std::deque<replication::Command> outgoing_;
    u32 server_queue_ = 0;
    f32 queue_average_ = 2.0f;
    f32 rate_ = 1.0f;
    f32 smoothing_ = 0.0f;
    f32 tempo_ = 0.0f;
    u64 commands_ = 0;
    f64 replay_ms_ = 0.0;
    std::deque<std::pair<std::chrono::steady_clock::time_point, Cause>> corrections_;
    CorrectionCounts causes_;
    std::deque<std::pair<u32, bool>> contacts_;
    u32 free_logged_ = 0;
    bool settled_ = false;
};

} // namespace ngine::game
