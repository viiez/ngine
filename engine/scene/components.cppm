module;

#include <numbers>

// Komponenten, die beschreiben, was eine Szene zeigt: Kamera, Netze, Lichter, Partikel, Decals,
// Wind (die Uhr und die Luft stehen in :sky). Der Renderer liest sie; Server und Skripte brauchen
// sie auch ohne ihn.
export module ngine.scene:components;

import ngine.core;
import ngine.math;
import ngine.reflect;
import ngine.asset;

export namespace ngine::scene {

// Kamera als Komponente (REND-08). Lage und Blickrichtung kommen aus WorldTransform: Die Kamera
// blickt entlang ihrer lokalen -z-Achse, +y ist oben. Gezeichnet wird von der ersten aktiven
// Kamera aus, mit umgekehrter Tiefe und unendlich fernem Horizont.
struct Camera {
    // Senkrechter Öffnungswinkel im Bogenmaß.
    f32 fov_y = 60.0f * std::numbers::pi_v<f32> / 180.0f;
    // Nahe Ebene in Metern; eine ferne gibt es nicht.
    f32 near_plane = 0.05f;
    // Faktor auf das HDR-Bild vor dem Tone Mapping.
    f32 exposure = 1.0f;
    bool active = true;
};

// Nachbearbeitung einer Kamera (R6.2, REND-11): automatische Belichtung, Bloom und Farbkorrektur.
// Gehört an die Entity der Kamera und wird mit der Szene gespeichert. Ohne die Komponente zeichnet
// der Renderer ohne automatische Belichtung, ohne Bloom und ohne Farbkorrektur; die Belichtung der
// Kamera gilt dann allein. Mit ihr ist Camera::exposure ein Faktor auf die automatische.
struct PostProcess {
    // Automatische Belichtung aus dem Histogramm, begrenzt auf [exposure_min, exposure_max] in
    // Blendenstufen (EV, 0 = Faktor 1): So wird eine Grube heller, die Nacht aber nicht zum Tag.
    // Die Korrektur verschiebt das Ziel in EV (positiv heller); ohne sie sieht Tageslicht aus wie
    // mit Faktor 1.
    bool auto_exposure = true;
    f32 exposure_min = -2.0f;
    f32 exposure_max = 2.0f;
    f32 exposure_compensation = 0.0f;
    // Wie schnell sich die Belichtung anpasst (1 / Sekunden).
    f32 adaptation_speed = 1.5f;
    // Anteil des Bloom am Bild (0 schaltet ihn ab).
    f32 bloom_intensity = 0.04f;
    // Farbkorrektur nach dem Tone Mapping: Kontrast und Sättigung (1 = unverändert), Farbtemperatur
    // (negativ kühler, positiv wärmer) und Tönung (negativ grüner, positiv magenta), Filterfarbe.
    f32 contrast = 1.0f;
    f32 saturation = 1.0f;
    f32 temperature = 0.0f;
    f32 tint = 0.0f;
    math::Vec3 color_filter{1.0f, 1.0f, 1.0f};
    // Kameraeffekte (R6.8, REND-24), alle aus bei 0. Tiefenschärfe: scharf um focus_distance
    // (Meter) ± focus_range, davor und dahinter unscharf bis zum Radius dof_blur (Anteil der
    // Bildhöhe, z. B. 0,01). Bewegungsunschärfe: Anteil der Zeit eines Bilds, in dem der
    // Verschluss offen ist (0 bis 1), entlang der Bewegungsvektoren. Vignette (0 bis 1) dunkelt
    // die Ränder, Filmkorn (0 bis 1) rauscht in den dunklen Tönen, chromatische Aberration (0 bis
    // 1) verschiebt Rot und Blau zum Rand hin, Linsenschmutz (0 bis 1) lässt helles Licht im Bloom
    // auf Flecken der Linse aufleuchten. Linsenreflexe (0 bis 1): helle Stellen spiegeln sich als
    // Geisterbilder durch die Bildmitte und als Ring um sie (Lens Flare, nur mit Bloom).
    f32 focus_distance = 10.0f;
    f32 focus_range = 4.0f;
    f32 dof_blur = 0.0f;
    f32 motion_blur = 0.0f;
    f32 vignette = 0.0f;
    f32 film_grain = 0.0f;
    f32 chromatic_aberration = 0.0f;
    f32 lens_dirt = 0.0f;
    f32 lens_flare = 0.0f;
};

// Zeichnet ein Mesh an der Lage von WorldTransform. Seit R2.4 verweist die Komponente über
// Asset-Kennungen (ADR 0033): mesh ist das Mesh mit diesem Index im Modell mit dieser Kennung (eine
// glTF-Datei oder ein erzeugtes Modell wie die Standardszene). Jedes Teilnetz bringt sein Material
// mit; material ersetzt es, wenn gesetzt, durch das Material mit diesem Index eines Modells. Der
// Renderer lädt Modelle über den Ressourcen-Manager, sobald eine Komponente sie braucht; bis dahin
// zeichnet er nichts. Szenen speichern die Komponente.
struct MeshRenderer {
    asset::AssetRef mesh;
    asset::AssetRef material;
    // Wirft Schatten (Sonne und lokale Lichter). Aus für Leuchtkörper, in denen ein Licht sitzt,
    // damit sie dessen Schatten nicht ganz verdecken (R6.3).
    bool cast_shadows = true;
};

// Lichter (REND-09), angelehnt an glTF KHR_lights_punctual. Lage und Richtung kommen aus
// WorldTransform: Lichter leuchten entlang ihrer lokalen -z-Achse. Die Stärke ist eine Zahl ohne
// feste Einheit, abgestimmt auf die Belichtung der Kamera (1 = Sonne bei Belichtung 1 knapp
// unter Weiß).

// Paralleles Licht aus unendlicher Ferne. Das erste aktive ist die Sonne und wirft Schatten über
// Cascaded Shadow Maps (wenn cast_shadows); weitere leuchten ohne Schatten.
struct DirectionalLight {
    math::Vec3 color{1.0f, 1.0f, 1.0f};
    f32 intensity = 3.0f;
    bool cast_shadows = true;
    bool active = true;
};

// Punktlicht: Abfall mit dem Quadrat der Entfernung, am Rand der Reichweite weich auf null.
// Reichweite 0 heißt unbegrenzt. Seit R6.3 mit Schatten (cast_shadows, sechs Kacheln im Atlas)
// und Flackern als Darstellung (flicker: Anteil, um den die Stärke schwankt; der Renderer rechnet
// es aus der Zeit der Welt und dem Ort des Lichts, ohne dass jemand intensity schreibt).
struct PointLight {
    math::Vec3 color{1.0f, 1.0f, 1.0f};
    f32 intensity = 10.0f;
    f32 range = 10.0f;
    bool active = true;
    // Schatten im Atlas, wenn das Budget der Qualitätsstufe reicht (R6.3); shadow_priority geht
    // vor allen anderen (z. B. die Taschenlampe).
    bool cast_shadows = false;
    bool shadow_priority = false;
    f32 flicker = 0.0f;
    // Lichtprofil (R6.8, REND-23): Verteilung nach einer IES-Datei (Asset), um die lokale -z-Achse.
    asset::AssetRef ies;
};

// Muster einer Lichtmaske (R6.8, REND-23): eingebaute Texturen, die ein Spotlicht in seinen Kegel
// projiziert. Taschenlampe: heller Kern, Ringe des Reflektors und ein dunkler Fleck in der Mitte;
// Fenster: Sprossen; Blätter: Licht durch ein Blätterdach.
enum class LightCookie : u8 { None, Flashlight, Window, Leaves };
inline constexpr u32 light_cookie_count = 4;

// Spotlicht: wie ein Punktlicht, aber auf einen Kegel um -z begrenzt. Innerhalb von inner_angle
// volle Stärke, bis outer_angle (halber Öffnungswinkel, Bogenmaß) weich auf null.
struct SpotLight {
    math::Vec3 color{1.0f, 1.0f, 1.0f};
    f32 intensity = 10.0f;
    f32 range = 10.0f;
    f32 inner_angle = 0.0f;
    f32 outer_angle = std::numbers::pi_v<f32> / 4.0f;
    bool active = true;
    // Wie bei PointLight (R6.3): Schatten in einer Kachel des Atlas, Vorrang, Flackern.
    bool cast_shadows = false;
    bool shadow_priority = false;
    f32 flicker = 0.0f;
    // Lichtmaske (R6.8): eingebautes Muster oder ein Bild (Asset, geht vor) über den Kegel bis
    // outer_angle, farbig möglich; Lichtprofil wie bei PointLight. Beides wirkt auch im Nebel.
    LightCookie cookie = LightCookie::None;
    asset::AssetRef cookie_texture;
    asset::AssetRef ies;
};

// Form der Partikel eines Emitters (R6.8, REND-21): je eine Folge von 16 Bildern (Flipbook) im
// eingebauten Atlas. Glut ist ein weicher Punkt, Funken werden entlang ihrer Bewegung gestreckt.
enum class ParticleShape : u8 { Glow, Flame, Smoke, Spark, Dust };
inline constexpr u32 particle_shape_count = 5;

// Emitter von GPU-Partikeln (R6.8, REND-21) an der Lage von WorldTransform; er sprüht entlang
// seiner lokalen +y-Achse. Die Partikel selbst sind Darstellung: Sie entstehen und leben nur auf
// der GPU, aus der Zeit der Welt und dem Ort des Emitters, so sehen alle Clients dasselbe Feuer,
// ohne dass ein Partikel über das Netz geht. Repliziert wird der Emitter.
struct ParticleEmitter {
    bool active = true;
    ParticleShape shape = ParticleShape::Glow;
    // Partikel je Sekunde; burst einmalig beim Erscheinen des Emitters (Staub beim Graben).
    f32 rate = 20.0f;
    u32 burst = 0;
    // Lebensdauer in Sekunden und ihre Streuung (Anteil, 0 bis 1).
    f32 lifetime = 2.0f;
    f32 lifetime_spread = 0.3f;
    // Startgeschwindigkeit (m/s) mit Streuung (Anteil), Öffnungswinkel des Kegels um +y (halber
    // Winkel, Bogenmaß), Radius der Kugel, in der Partikel entstehen (m).
    f32 speed = 1.0f;
    f32 speed_spread = 0.3f;
    f32 spread_angle = 0.3f;
    f32 radius = 0.1f;
    // Größe am Anfang und am Ende des Lebens (Kantenlänge in m), Drehung (rad/s, zufällig in beide
    // Richtungen).
    f32 size_start = 0.2f;
    f32 size_end = 0.4f;
    f32 spin = 0.5f;
    // Farbe (linear) und Deckung am Anfang und am Ende des Lebens, dazwischen linear. Ein- und
    // Ausblenden der Deckung über den Anteil des Lebens am Anfang bzw. Ende.
    math::Vec3 color_start{1.0f, 1.0f, 1.0f};
    f32 alpha_start = 1.0f;
    math::Vec3 color_end{1.0f, 1.0f, 1.0f};
    f32 alpha_end = 1.0f;
    f32 fade_in = 0.1f;
    f32 fade_out = 0.3f;
    // Selbstleuchten (Faktor auf die Farbe; Feuer und Funken), sonst beleuchtet von Sonne,
    // Lichtern und Himmel. additive: Licht kommt dazu, ohne zu verdecken (Feuer, Funken).
    f32 emissive = 0.0f;
    bool additive = false;
    // Schwerkraft in m/s² (negativ: steigt auf, Rauch), Luftwiderstand (1/s), Anteil des Winds der
    // Welt, Unruhe (m/s, Wirbel).
    f32 gravity = 0.0f;
    f32 drag = 0.5f;
    f32 wind = 1.0f;
    f32 turbulence = 0.2f;
    // Weich an Geometrie: Auf diesem Abstand (m) blendet ein Partikel vor einer Fläche aus.
    f32 soft_distance = 0.3f;
    // Licht (Feuer, Glut): Punktlicht an der Lage des Emitters mit Flackern, 0 ohne.
    math::Vec3 light_color{1.0f, 0.55f, 0.25f};
    f32 light_intensity = 0.0f;
    f32 light_range = 8.0f;
    f32 light_flicker = 0.3f;
};

// Form eines Decals (R6.8, REND-22) im eingebauten Atlas.
enum class DecalShape : u8 { Blood, BloodDrops, Footprint, Symbol, Scorch };
inline constexpr u32 decal_shape_count = 5;

// Decal (R6.8, REND-22): projiziert ein Bild aus dem Atlas in einer Box auf Netze und Terrain. Die
// Box ist size groß (Meter, mit der Skalierung von WorldTransform) und projiziert entlang ihrer
// lokalen -y-Achse; Flächen, deren Normale weiter als angle_fade von +y abweicht, bekommen nichts.
struct Decal {
    bool active = true;
    DecalShape shape = DecalShape::Blood;
    math::Vec3 size{1.0f, 0.5f, 1.0f};
    // Farbe (linear, Faktor auf das Bild) und Deckung.
    math::Vec3 color{1.0f, 1.0f, 1.0f};
    f32 opacity = 1.0f;
    // Roughness der Fläche unter dem Decal (Blut glänzt), negativ: unverändert.
    f32 roughness = -1.0f;
    // Grenze des Winkels zwischen Normale und +y (Bogenmaß), ab dem das Decal ausblendet.
    f32 angle_fade = 1.2f;
    // Drehung des Bilds um die Achse der Projektion (Bogenmaß).
    f32 rotation = 0.0f;
};

// Wind der Welt (NAT-02). Eine globale Komponente wie TimeOfDay, repliziert und in der Szene
// gespeichert: Alle Rechner sehen dieselben Böen, weil das Feld nur aus Ort und Zeit der Welt
// folgt. Pflanzen biegen sich danach, und der Nebel zieht mit ihm (statt Atmosphere::fog_wind).
struct Wind {
    // Richtung, in die der Wind weht (x, z; y zählt nicht).
    math::Vec3 direction{2.0f, 0.0f, 1.0f};
    // Mittlere Geschwindigkeit in m/s (mit der Richtung wie Atmosphere::fog_wind vor R6.5).
    f32 speed = 2.236f;
    // Anteil der Böen 0 bis 1: Die Stärke schwankt zwischen (1 − gusts) und (1 + gusts) mal speed.
    f32 gusts = 0.6f;
    // Größe der Böen in Metern; sie ziehen mit dem Wind. Das Feld wiederholt sich nach wind_cells
    // Böen (200 m), das teilt runde Entfernungen wie die 9 984 km von --far.
    f32 gust_size = 25.0f;
};

// Registriert alle Typen, die eine Szene enthalten kann: die Komponenten aus :components und :sky,
// Prefabs (PrefabInstance, PrefabNode, PrefabOverrides, UnknownComponents) und die Typen des
// Terrains und der Welt. Wer Szenen oder Prefabs lädt, speichert oder anlegt, ruft sie vorher auf.
void register_types(reflect::TypeRegistry& types);

} // namespace ngine::scene
