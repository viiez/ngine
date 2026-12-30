module;

#include <expected>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// Simulation der Spielwelt ohne Fenster und GPU (R5.1, TD-64): Welt, Spielschleife, Physik mit
// Terrain-Kollision, Skripte, Automaten der Animation, Prefabs und die Materialtabelle des
// Terrains. Sandbox und Editor legen in ModelScene Renderer, Audio und Kamera darüber,
// `--headless --playground` und der dedizierte Server nutzen sie direkt. So rechnen alle dieselbe
// Welt auf demselben Weg, und die Stufen des Netzwerks hängen sich an einer Stelle ein.
//
// Bis R4.6 bauten ModelScene und sandbox/playground.cppm das je für sich zusammen. Seit R7.3 (E2)
// kennt sie keinen Inhalt mehr: Was zu einem bestimmten Spiel gehört, kommt als GameContent herein,
// für Sandbox, Editor und Benchmark aus app.playground.
export module ngine.game:world;

import ngine.core;
import ngine.animation;
import ngine.asset;
import ngine.audio;
import ngine.input;
import ngine.jobs;
import ngine.math;
import ngine.physics;
import ngine.reflect;
import ngine.script;
import ngine.world;
import :dust;
import :model_shapes;
import :player;
import :prefabs;
import :terrain_materials;
import :vegetation;

export namespace ngine::game {

class GameWorld;

// Was ein Spiel zur Spielwelt beiträgt; alles darf fehlen.
struct GameContent {
    // Eigene Komponenten. Server und Clients brauchen dieselben, sonst passt das Schema der
    // Replikation nicht.
    std::function<void(reflect::TypeRegistry&)> register_types;
    // Einmal, sobald die Spielwelt steht: eigene Systeme und erzeugte Modelle.
    std::function<void(GameWorld&)> setup;
    // Neue Spielfigur mit den Füßen an einer Stelle, auf dem Server für jeden weiteren Spieler.
    // Ohne Angabe create_figure().
    std::function<world::Entity(GameWorld&, math::DVec3)> spawn_figure;
    // Nur auf dem Server, je Befehl eines Spielers und vor dem festen Schritt: Aktionen, die das
    // Spiel selbst auswertet. Blick und Aktionen der Figur stehen dann schon.
    std::function<void(GameWorld&, world::Entity, const input::ActionState&)> on_command;
};

// Alle Typen, die Szenen eines Spiels enthalten können (Skripte kommen danach). Server und Clients
// melden sie in derselben Reihenfolge an; die Reihenfolge bestimmt auch, wie Szenen gespeichert
// werden.
reflect::TypeRegistry make_game_types(const GameContent& content);

// Wie die Welt ihre Skripte bekommt (R4.4).
struct ScriptOptions {
    // Mit dem .NET-SDK bauen; sonst nur die Assembly aus dem Cache.
    bool build = true;
    // Bei geänderten .cs-Dateien neu bauen und laden (Hot Reload).
    bool watch = true;
    // Auf den ersten Bau warten (ohne Fenster, damit die Skripte ab dem ersten Bild laufen).
    bool wait = false;
    // Skripte laufen sofort (Spiel, Server); sonst erst nach scripts()->set_active() (Editor).
    bool active = true;
    // Welche Klassen laufen (R5.5): ohne Netz alle, auf dem Server die ohne [Client], auf dem
    // Client die mit [Client] oder [Everywhere].
    script::ScriptRole role = script::ScriptRole::Local;
};

struct GameWorldDesc {
    // Was das Spiel beiträgt.
    GameContent content;
    // Asset-Ordner; darf fehlen und muss sonst die Welt überleben.
    const asset::AssetDatabase* database = nullptr;
    // Cache gekochter Modelle (Formen der Physik, Rigs); darf fehlen und muss sonst die Welt
    // überleben.
    const asset::AssetCache* cache = nullptr;
    // Worker des Job-Systems; ohne Angabe so viele, wie der Rechner Kerne hat.
    std::optional<u32> worker_count;
    // Fremdes Job-System, das die Welt überleben muss (R5.5: Server- und Client-Welt eines
    // Listen-Servers teilen sich die Worker); worker_count gilt dann nicht.
    jobs::JobSystem* jobs = nullptr;
    // Die Physik wartet auf die Formen der Chunks und das Terrain auf seine Netze, damit das
    // Ergebnis nicht von der Zahl der Threads abhängt (ohne Fenster und auf dem Server). Nach
    // Pinseln wartet keiner von beiden: Bis die neuen Formen und groben Stufen fertig sind, gelten
    // die alten (R5.4, sonst hält jeder Pinsel den Server an).
    bool deterministic = false;
};

class GameWorld {
public:
    explicit GameWorld(GameWorldDesc desc = {});

    ~GameWorld();

    GameWorld(const GameWorld&) = delete;
    GameWorld& operator=(const GameWorld&) = delete;

    // Skripte aus assets/scripts (R4.4): bauen, laden, bei Änderungen neu laden. runtime muss die
    // Welt überleben. Sie sehen die Welt, actions (alle Skripte, für die keine eigenen Aktionen
    // gebunden sind, siehe bind_player()), die Physik und die Animation. Ohne Asset-Ordner oder
    // Projekt bleibt es bei einer Warnung.
    void enable_scripts(script::ScriptRuntime& runtime, input::ActionState* actions,
                        ScriptOptions options = {});
    [[nodiscard]] script::ScriptSystem* scripts() noexcept {
        return scripts_.get();
    }
    // Ob Skripte geladen sind und laufen.
    [[nodiscard]] bool scripts_running() const noexcept {
        return scripts_ && scripts_->active() && scripts_->runtime().scripts_loaded();
    }
    // Allgemeine Aktionen der Skripte umbinden (z. B. im Flugmodus keine); die Flanken der
    // Aktionen aus enable_scripts() gibt die Welt weiter frei.
    void bind_script_actions(const input::ActionState* actions);
    // Audio und Materialtabelle für die Skripte (R4.5); nullptr löst es.
    void bind_audio(audio::AudioSystem* audio, audio::AudioEngine* engine);

    // Ob diese Welt die Uhr der Tageszeit zählt (R6.4): Server und Spiel ohne Netz ja, Clients
    // nein (sie folgen dem Server).
    void set_clock(bool clock) noexcept {
        clock_ = clock;
    }

    // Staubwolke an einer Stelle, an der gegraben wurde (R6.8); entsteht im nächsten Bild.
    void puff_dust(math::DVec3 point) {
        dust_.add(point);
    }

    // Ob ein laufendes Skript PlayerController die Figur steuert.
    [[nodiscard]] bool scripted_player(world::Entity player);

    // Eigene Aktionen für eine Figur (R5.1, Spieler auf dem Server): Ihre Skripte lesen actions,
    // ohne Skripte steuert steer_players() sie damit. actions muss gebunden bleiben, bis
    // unbind_player() sie löst; Flanken gibt die Welt nach jedem festen Schritt frei.
    void bind_player(world::Entity figure, input::ActionState& actions);
    void unbind_player(world::Entity figure);
    // Figuren mit eigenen Aktionen, die kein Skript steuert: Steuerung in C++ wie bis R4.3.
    void steer_players();

    // Vorhersage auf dem Client (R5.3): before läuft in jedem festen Schritt nach den Skripten
    // und vor der Physik, after nach dem ganzen Schritt. Leere Funktionen lösen die Haken.
    void set_fixed_hooks(std::function<void()> before, std::function<void()> after);

    // Neue Spielfigur an position (GameContent::spawn_figure).
    world::Entity spawn_figure(math::DVec3 position, std::string_view name = {});

    // Prefab aus dem Asset-Ordner (z. B. prefabs/lantern.prefab) an position; leer, wenn es das
    // Prefab nicht gibt oder es sich nicht anlegen lässt.
    world::Entity spawn_prefab(std::string_view path, math::DVec3 position);

    // Szene aus einer Datei: path relativ zum Asset-Ordner (z. B. scenes/playground.json) oder als
    // Pfad im Dateisystem. Liefert die Zahl der Einträge.
    [[nodiscard]] std::expected<usize, std::string> load_scene(std::string_view path);

    // Ob update() auf alle Netze des Terrains wartet; am Anfang wie deterministic. Der
    // Listen-Server schaltet es nach seinem ersten Bild ab, denn das Warten stünde im Bild des
    // Hosts. Figuren und Körper halten an, solange unter ihnen die Form fehlt; auf nahe Formen
    // wartet die Physik weiter.
    void set_wait_for_terrain(bool wait) noexcept {
        wait_for_terrain_ = wait;
    }

    // Ein Bild ohne Fenster (--headless, Server): Transforms, Terrain (wartend, siehe
    // set_wait_for_terrain()), feste Schritte der Spielschleife, fertig geladene Ressourcen und die
    // Automaten der Animation. Liefert die Zahl der festen Schritte.
    u32 update(f64 dt);

    // Nach der Simulation des Bildes: Automaten, Posen und Paletten (R4.6). Pause und Zeitlupe
    // der Spielschleife gelten auch hier.
    void update_animation(f64 dt);

    // Kennung eines Assets im Asset-Ordner, 0 ohne Datenbank oder wenn es fehlt.
    [[nodiscard]] asset::AssetId asset_id(std::string_view path) const;

    [[nodiscard]] const GameContent& content() const noexcept {
        return content_;
    }
    [[nodiscard]] reflect::TypeRegistry& types() noexcept {
        return types_;
    }
    [[nodiscard]] world::World& world() noexcept {
        return world_;
    }
    [[nodiscard]] jobs::JobSystem& jobs() noexcept {
        return *jobs_;
    }
    [[nodiscard]] asset::ResourceManager& resources() noexcept {
        return *resources_;
    }
    [[nodiscard]] const asset::AssetDatabase* database() const noexcept {
        return database_;
    }
    [[nodiscard]] PrefabLibrary& prefabs() noexcept {
        return prefabs_;
    }
    [[nodiscard]] world::Simulation& simulation() noexcept {
        return simulation_;
    }
    [[nodiscard]] physics::PhysicsWorld& physics() noexcept {
        return physics_;
    }
    [[nodiscard]] ModelShapes& shapes() noexcept {
        return shapes_;
    }
    [[nodiscard]] events::EventBus& events() noexcept {
        return events_;
    }
    [[nodiscard]] animation::AnimationSystem& animation() noexcept {
        return *animation_;
    }
    [[nodiscard]] TerrainMaterialLibrary& terrain_materials() noexcept {
        return terrain_materials_;
    }
    // Pflanzenarten der Terrains (R6.5); update_terrains() nimmt sie mit.
    [[nodiscard]] VegetationLibrary& vegetation() noexcept {
        return vegetation_;
    }
    [[nodiscard]] const VegetationLibrary& vegetation() const noexcept {
        return vegetation_;
    }
    // Gibt die Tabelle an die Physik (nach TerrainMaterialLibrary::set() oder poll()).
    void apply_terrain_materials() {
        physics_.set_terrain_materials(terrain_materials_.table());
    }

private:
    struct PlayerSlot {
        u64 figure = 0;
        input::ActionState* actions = nullptr;
        // Graben ohne Skript (R5.4), wie DigPause im Skript.
        DigTimer dig;
    };

    // Graben der Figuren mit eigenen Aktionen, die kein Skript steuert (R5.4): wie das Skript
    // PlayerController nach den festen Schritten eines Bildes, mit fast auftragen.
    void dig_players(f32 dt);

    GameContent content_;
    reflect::TypeRegistry types_;
    world::World world_;
    std::unique_ptr<jobs::JobSystem> own_jobs_;
    jobs::JobSystem* jobs_;
    // Nach den Jobs angelegt, deshalb vor ihnen zerstört: Laufende Ladevorgänge müssen fertig sein.
    std::unique_ptr<asset::ResourceManager> resources_;
    PrefabLibrary prefabs_;
    world::Simulation simulation_;
    ModelShapes shapes_;
    physics::PhysicsWorld physics_;
    const asset::AssetDatabase* database_ = nullptr;
    TerrainMaterialLibrary terrain_materials_;
    VegetationLibrary vegetation_;
    bool wait_for_terrain_ = false;
    // Zählt die Uhr der Tageszeit (R6.4); Clients nicht.
    bool clock_ = true;
    input::ActionState* actions_ = nullptr;
    std::vector<PlayerSlot> players_;
    // Staub beim Graben ohne Skript (R6.8).
    DustPuffs dust_;
    std::function<void()> before_physics_;
    std::function<void()> after_step_;
    // Ereignisse der Physik für die Skripte; nach Welt und Physik angelegt, damit die Skripte vor
    // ihnen gehen.
    events::EventBus events_;
    // Hält Rigs und Automaten aus resources_; die Skripte verweisen darauf.
    std::unique_ptr<animation::AnimationSystem> animation_;
    std::unique_ptr<script::ScriptSystem> scripts_;
};

} // namespace ngine::game
