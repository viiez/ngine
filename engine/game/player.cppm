module;

#include <optional>
#include <span>

// Spielfigur (R4.3): Steuerung aus den Aktionen, Kamera in Ich- und Schulterperspektive und Graben
// mit dem Pinsel aus R3.4. Die Bewegung selbst rechnet die Physik (physics::CharacterController);
// hier entstehen nur die Wünsche (CharacterMotion) und die Kamera. Auf Server und im Spiel ohne
// Netz steuert seit R4.4 das Skript PlayerController, ohne Skripte und in der Vorhersage dieser
// Code.
export module ngine.game:player;

import ngine.core;
import ngine.input;
import ngine.math;
import ngine.physics;
import ngine.reflect;
import ngine.world;
import ngine.voxel;

export namespace ngine::game {

enum class CameraView : u8 { FirstPerson, Shoulder };

// Markiert die Figur, die der Spieler steuert, und hält ihren Blick. Gehört zur Szene (Prefab
// prefabs/player.prefab); yaw und pitch sind der Blick beim Speichern.
struct PlayerInput {
    // Blick um die Hochachse und nach oben (+) bzw. unten, im Bogenmaß.
    f32 yaw = 0.0f;
    f32 pitch = 0.0f;
    CameraView view = CameraView::FirstPerson;
    // Augenhöhe über dem Fußpunkt, stehend; geduckt im selben Verhältnis wie die Kapsel.
    f32 eye_height = 1.6f;
    // Schulterkamera: Abstand hinter und neben dem Auge.
    f32 shoulder_distance = 3.0f;
    f32 shoulder_side = 0.5f;
    // Graben: Radius des Pinsels und Reichweite in Metern.
    f32 dig_radius = 0.8f;
    f32 dig_reach = 6.0f;
    // Empfindlichkeit des Blicks (Bogenmaß pro Pixel der Maus).
    f32 look_speed = 0.0025f;
};

// Taschenlampe einer Spielfigur (R6.3): gehört an ein Kind der Figur mit SpotLight. Sie hängt
// neben dem Auge und folgt dem Blick nach oben und unten (aim_flashlights()); die Drehung um die
// Hochachse erbt sie von der Figur. An und aus schaltet das Skript Taschenlampe über
// SpotLight::active, das mit der Figur repliziert ist.
struct Flashlight {
    // Höhe über dem Fußpunkt (stehend; geduckt im selben Verhältnis wie die Kapsel), nach rechts
    // und nach vorn in Metern.
    f32 height = 1.35f;
    f32 side = 0.3f;
    f32 forward = 0.4f;
};

// Registriert die Komponenten der Spielfigur.
void register_types(reflect::TypeRegistry& types);

// Eingaben eines Bildes für die Figur, unabhängig von der Plattformschicht.
struct PlayerControls {
    // Rechts (+) und vor (+), -1 bis 1.
    f32 right = 0.0f;
    f32 forward = 0.0f;
    // Drehung seit dem letzten Bild in Pixeln der Maus (der Stick liefert dasselbe Maß).
    f32 look_x = 0.0f;
    f32 look_y = 0.0f;
    bool run = false;
    bool crouch = false;
    // Flanken dieses Bildes.
    bool jump = false;
    bool switch_view = false;
    // Gehalten.
    bool dig = false;
};

// Liest die Aktionen move, look, fast, crouch, jump, camera und dig (Belegung in
// assets/input/default.input).
PlayerControls player_controls(const input::ActionState& actions);

// Dasselbe aus den Werten eines Befehls (R5.3) in der Reihenfolge der Belegung map. Ein Befehl hat
// keine Mausbewegung, der Blick steht in ihm selbst.
PlayerControls player_controls(const input::ActionMap& map,
                               std::span<const input::ActionValue> values);

// Erste Figur mit PlayerInput und CharacterController (kleinste Kennung), sonst eine leere Entity.
world::Entity find_player(world::World& world);

// Spielfigur ohne Körper: Kapsel mit CharacterController, PlayerInput und TerrainObserver.
world::Entity create_figure(world::World& world, math::DVec3 position, f32 yaw = 0.0f);

// Blickrichtung aus yaw und pitch (−z ist vorn).
math::Quat view_rotation(const PlayerInput& player);

// Überträgt die Eingaben eines Bildes auf die Figur: Blick, Drehung um die Hochachse, Wünsche an
// die Physik. Springen bleibt gesetzt, bis die Physik es im nächsten festen Schritt verbraucht.
void apply_controls(world::Entity player, const PlayerControls& controls);

// Nur die Wünsche an die Physik aus Blickrichtung yaw und controls, ohne Blick und Drehung zu
// ändern (Vorhersage, R5.3: beim Neurechnen gemerkter Befehle).
void apply_motion(world::Entity player, f32 yaw, const PlayerControls& controls);

// Richtet die Taschenlampen aller Figuren nach ihrem Blick aus (R6.3): Lage neben dem Auge,
// Neigung nach pitch. Server und Clients rechnen es selbst aus PlayerInput, auch für fremde
// Figuren; so folgt der Kegel der eigenen Figur ohne Verzögerung durch das Netz. Vor
// update_transforms() aufrufen.
void aim_flashlights(world::World& world);

// Lage der Kamera einer Figur.
struct PlayerView {
    math::DVec3 position{0.0, 0.0, 0.0};
    math::Quat rotation{0.0f, 0.0f, 0.0f, 1.0f};
    // Auge der Figur (Ausgang für Strahlen wie das Graben).
    math::DVec3 eye{0.0, 0.0, 0.0};
};

// Kamera aus der gezeichneten Lage der Figur (WorldTransform, interpoliert). Die Schulterkamera
// rückt vor Wänden heran.
PlayerView player_view(world::Entity player, const physics::PhysicsWorld& physics);

// Was das Graben treffen würde: Punkt auf einem Terrain entlang des Blicks aus dem Auge.
struct DigTarget {
    world::Entity terrain;
    math::DVec3 point{0.0, 0.0, 0.0};
};

std::optional<DigTarget> dig_target(world::World& world, world::Entity player,
                                    const PlayerView& view, const physics::PhysicsWorld& physics);

// Ziel des Grabens wie im Skript PlayerController (R5.4): Strahl aus dem Auge der Figur (Transform,
// nicht die gezeichnete Lage) in ihrem Blick, so lang wie dig_reach. So graben Server und
// Vorhersage des Clients nach demselben Befehl an derselben Stelle; die Kamera zählt nicht.
std::optional<DigTarget> figure_dig_target(world::World& world, world::Entity player,
                                           const physics::PhysicsWorld& physics);

// Pinsel am Ziel: Kugel mit dig_radius abtragen (oder mit add Erde auftragen).
voxel::Brush dig_brush(const DigTarget& target, const PlayerInput& input, bool add);

// Trägt am Ziel eine Kugel ab (oder mit add auf).
void dig(const DigTarget& target, const PlayerInput& input, bool add);

// Takt des Grabens bei gehaltener Taste, wie DigPause im Skript PlayerController: nach einem
// Pinselstrich pause Sekunden nichts. Gezählt wird in f32 wie im Skript, damit Server und
// Vorhersage im selben Befehl graben (R5.4).
struct DigTimer {
    f32 pause = 0.15f;
    f32 cooldown = 0.0f;

    // Einmal pro Bild bzw. festem Schritt: ob jetzt gegraben werden darf.
    [[nodiscard]] bool ready(f32 dt, bool down);
    // Nach einem Pinselstrich, der etwas getroffen hat.
    void used() {
        cooldown = pause;
    }
};

} // namespace ngine::game
