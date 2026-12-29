module;

#include <string_view>
#include <vector>

// Inhalt der Sandbox (R7.3, E2), den auch Editor und Benchmark nutzen: der Spielplatz (R4.2: Rampe,
// Kistenstapel, Würfe, Regen aus vielen Körpern; seit R4.3 auf dem endlosen Terrain mit einer
// Spielfigur), die Spielfigur und die Kreisbahnen der Lichter. Er kommt als GameContent in die
// Spielwelt; GameWorld, Server und Client kennen ihn nicht. Alles entsteht ohne GPU, damit
// --headless dieselbe Welt rechnet.
export module app.playground;

import ngine.core;
import ngine.asset;
import ngine.game;
import ngine.jobs;
import ngine.math;
import ngine.terrain;
import ngine.world;

namespace app {

using namespace ngine;
using namespace ngine::game;
using math::DVec3;
using math::Vec3;

} // namespace app

export namespace app {

// Kreisbahn um center mit Auf und Ab, z. B. für die Lichter der Standardszene. Das System
// „Circular orbits“ zählt time weiter und setzt daraus Transform; time gehört zum Zustand,
// damit Spielen im Editor und Stoppen ihn mit der Welt sichern und wiederherstellen.
struct Orbit {
    // Mittelpunkt der Bahn auf der untersten Höhe.
    DVec3 center{0.0, 0.0, 0.0};
    f32 radius_x = 1.0f;
    f32 radius_z = 1.0f;
    // Hub des Auf und Ab in Metern.
    f32 bob = 0.0f;
    // Winkelgeschwindigkeit der Bahn und des Auf und Ab im Bogenmaß pro Sekunde.
    f32 speed = 0.4f;
    f32 bob_speed = 0.9f;
    // Startwinkel.
    f32 phase = 0.0f;
    // Zeit auf der Bahn in Sekunden.
    f32 time = 0.0f;
};

// Ort auf der Bahn zur Zeit orbit.time.
DVec3 orbit_position(const Orbit& orbit);

// Was die Sandbox zur Spielwelt beiträgt: Orbit mit seinem System, das Modell des Spielplatzes
// für die Formen der Physik, die Spielfigur (prefabs/player.prefab, ohne Asset-Ordner
// add_player()) und das Werfen von Kugeln auf dem Server (Aktion throw).
GameContent sandbox_content();

// Kennung des erzeugten Modells des Spielplatzes.
constexpr asset::AssetId playground_id = asset::generated_id("app.physics.playground");

// Meshes und Materialien im Modell des Spielplatzes.
enum PlaygroundMesh : u8 {
    playground_ground,
    playground_box,
    playground_ball,
    playground_ramp,
    playground_platform,
    playground_figure
};

// Erzeugtes Modell des Spielplatzes: Boden, Kiste, Kugel, Rampe, Ebene, Figur.
asset::Model playground_model();
asset::AssetRef playground_ref(PlaygroundMesh mesh);

// Eine Kiste zu 1 m an position.
world::Entity add_box(world::World& world, DVec3 position, std::string_view name = {});
// Eine Kugel, die mit velocity losfliegt.
world::Entity add_ball(world::World& world, DVec3 position, Vec3 velocity);
// Wirft eine Kugel aus dem Auge in Blickrichtung.
void throw_ball(world::World& world, DVec3 eye, math::Quat view);

// Terrain des Spielplatzes (R4.3): endlos mit festem Startwert, Hügel, Felsen und Höhlen. Die
// Sichtweite ist kleiner als im Benchmark, damit der Start schnell bleibt.
terrain::Terrain playground_terrain();

// Radius der Lichtung ohne Bäume um den Startpunkt der Figur (R6.5) in Metern.
constexpr f32 playground_clearing = 55.0f;

// Lage der Dinge auf dem Spielplatz, wie build_playground() sie ausgerechnet hat.
struct PlaygroundLayout {
    world::Entity terrain;
    // Mitte der Oberseite der Ebene mit den Türmen.
    DVec3 platform{0.0, 0.0, 0.0};
    // Fußpunkt der Spielfigur.
    DVec3 spawn{0.0, 0.0, 0.0};
    // Lose Kisten auf dem Terrain (zum Graben).
    std::vector<world::Entity> loose_boxes;
    // Fußpunkt einer Laterne neben dem Start (R4.4, Prefab prefabs/lantern.prefab).
    DVec3 lantern{0.0, 0.0, 0.0};
};

// Klänge des Spielplatzes aus dem Asset-Ordner: Radio und Wind (R4.5) und ein Summen, das um
// die Ebene kreist. Ohne Datenbank oder ohne die Klänge entsteht nichts.
void add_playground_audio(world::World& world, const PlaygroundLayout& layout,
                          const asset::AssetDatabase* database);

// Spielfigur aus Code: create_figure() mit Körper und Taschenlampe als Kindern. Dasselbe steht im
// Prefab prefabs/player.prefab, das Szenen verwenden.
world::Entity add_player(world::World& world, DVec3 position, f32 yaw = 0.0f);

// Spielplatz um origin (R4.2, seit R4.3 auf dem Terrain): Himmel mit Sonne und Mond (R6.4),
// endloses Terrain, eine Ebene am Hang mit einer Rampe als Dreiecksnetz, einem Stapel aus 20
// Kisten (vier Türme zu fünf), einem schiefen Turm aus sechs Kisten und drei Kugeln oben auf
// der Rampe, dazu lose Kisten im Gelände, seit R6.5 Wind, Gras und Wald mit einer Lichtung um
// den Startpunkt. Ohne GPU; die Meshes kommen aus playground_model(). Die Ebene sucht sich die
// flachste Stelle in der Nähe von origin; dafür entstehen die Chunks um origin hier schon
// (bitgleich überall, ADR 0039). Die Spielfigur legt add_player() bzw. das Prefab an der Stelle
// spawn an.
PlaygroundLayout build_playground(world::World& world, DVec3 origin, jobs::JobSystem& jobs);

// Wo der Spielplatz steht, nachdem load_playground() ihn angelegt hat.
struct PlaygroundInfo {
    // Fußpunkt der Figur aus der Szene (oder aus Code).
    DVec3 spawn{0.0, 0.0, 0.0};
    // Aus scenes/playground.json statt aus Code.
    bool from_scene = false;
};

// Spielplatz (R4.2, R4.3) in einer noch leeren Welt: aus der Szene scenes/playground.json, wenn
// es sie im Asset-Ordner gibt, sonst aus Code (build_playground()) mit Figur, Laterne und
// Klängen. origin verschiebt alles, auch die Szene (R7.2; bis dahin entstand der Spielplatz
// fern vom Ursprung immer aus Code und war ein anderer). extra_bodies weitere Körper regnen für
// Messungen herab (--bodies).
PlaygroundInfo load_playground(GameWorld& game, DVec3 origin = {}, u32 extra_bodies = 0);

} // namespace app
