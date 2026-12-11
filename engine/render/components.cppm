module;

#include <numbers>

export module ngine.render:components;

import ngine.core;
import ngine.math;
import ngine.reflect;
import ngine.rhi;
import ngine.asset;

export namespace ngine::render {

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
};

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
};

// Registriert Camera, PostProcess, MeshRenderer und die Lichter in der Reflection (nach
// world::register_types()).
void register_types(reflect::TypeRegistry& types);

} // namespace ngine::render
