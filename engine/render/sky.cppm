module;

#include <array>
#include <numbers>
#include <optional>
#include <string_view>

// Himmel, Tag-Nacht und Nebel (R6.4, NAT-03, NAT-04, NAT-05, ADR 0059): Tageszeit und Atmosphäre
// als Komponenten der Welt, Stand von Sonne und Mond, Licht der beiden durch die Luft, Dichte des
// Nebels und Umgebungslicht als sphärische Harmonische. Alles hier rechnet ohne GPU, damit der
// Server die Uhr führen kann und Tests die Rechnungen prüfen; die Tabellen der Atmosphäre und den
// Nebel im Froxel-Gitter rechnen Compute-Shader (atmosphere.slang, fog.slang) mit denselben
// Formeln.
export module ngine.render:sky;

import ngine.core;
import ngine.math;
import ngine.world;
import :components;
import :clusters;

export namespace ngine::render {

// Uhrzeit der Welt (NAT-03). Eine globale Komponente: Der Server zählt sie im festen Schritt
// weiter (advance_time_of_day()) und repliziert sie an alle Clients, die zwischen den
// Schnappschüssen glätten. Sonne und Mond folgen ihr über apply_time_of_day().
struct TimeOfDay {
    // Uhrzeit in Stunden, [0, 24).
    f64 hours = 10.0;
    // Wie schnell die Uhr läuft: Spielsekunden je echter Sekunde. 0 steht still, 1 ist Echtzeit,
    // 1440 ein Tag in einer Minute (Zeitraffer).
    f32 speed = 0.0f;
    // Tag im Jahr (1 bis 365) für die Höhe der Sonne über das Jahr; 172 ist Sommeranfang.
    u32 day_of_year = 172;
    // Geographische Breite im Bogenmaß (Norden positiv).
    f32 latitude = 50.0f * std::numbers::pi_v<f32> / 180.0f;
    // Drehung der Himmelsrichtungen um die Hochachse im Bogenmaß: 0 heißt Norden bei -z, Osten bei
    // +x.
    f32 north = 0.0f;
};

// Luft, Licht von Sonne und Mond und Nebel einer Szene (NAT-04, NAT-05). Ohne die Komponente
// zeichnet der Renderer wie vor R6.4: Himmel als Farbe, Umgebungslicht aus Lighting.
// Streukoeffizienten in 1/Mm (je 1000 km) wie bei Hillaire (2020), Höhen in km.
struct Atmosphere {
    // Stärke und Farbe von Sonne und Mond über der Atmosphäre (wie DirectionalLight::intensity).
    f32 sun_intensity = 3.0f;
    math::Vec3 sun_color{1.0f, 1.0f, 1.0f};
    f32 moon_intensity = 0.05f;
    math::Vec3 moon_color{0.75f, 0.85f, 1.0f};
    // Helligkeit der Sterne (Strahldichte der hellsten), sichtbar, sobald die Sonne gut unter dem
    // Horizont steht.
    f32 star_brightness = 0.5f;
    // Mindestens so viel Umgebungslicht (Strahldichte aus allen Richtungen), damit die Nacht nicht
    // ganz schwarz wird; die Grenze steht in der Szene.
    f32 min_ambient = 0.0005f;

    // Planet und Luft.
    f32 planet_radius = 6360.0f;
    f32 atmosphere_height = 100.0f;
    math::Vec3 rayleigh_scattering{5.802f, 13.558f, 33.1f};
    f32 rayleigh_height = 8.0f;
    f32 mie_scattering = 3.996f;
    f32 mie_absorption = 4.4f;
    f32 mie_height = 1.2f;
    // Vorwärtsstreuung des Dunsts (Henyey-Greenstein), 0 gleichmäßig, gegen 1 stark nach vorn.
    f32 mie_anisotropy = 0.8f;
    math::Vec3 ozone_absorption{0.650f, 1.881f, 0.085f};
    math::Vec3 ground_albedo{0.3f, 0.3f, 0.3f};
    // Höhe der Welt (y in Metern), die auf Meereshöhe liegt.
    f32 sea_level = 0.0f;
    // Luftperspektive auf ferne Flächen (Dunst über Kilometer).
    bool aerial_perspective = true;

    // Volumetrischer Nebel im Froxel-Gitter (NAT-05). Dichte als Extinktion je Meter unterhalb
    // von fog_height; darüber fällt sie mit fog_falloff je Meter exponentiell ab.
    bool fog = true;
    f32 fog_density = 0.004f;
    f32 fog_height = 0.0f;
    f32 fog_falloff = 0.05f;
    // Zusätzlicher Nebel in der Nacht und am Morgen: Faktor auf die Dichte um 6:30 Uhr (0 aus); er
    // wächst ab 20 Uhr und ist gegen 10 Uhr fort (morning_fog_factor()).
    f32 morning_fog = 4.0f;
    // Anteil des Rauschens an der Dichte (0 gleichmäßig, 1 Schwaden) und Größe der Schwaden in
    // Metern; der Wind schiebt sie (Meter je Sekunde, eine leichte Brise).
    f32 fog_noise = 0.75f;
    f32 fog_noise_size = 24.0f;
    math::Vec3 fog_wind{2.0f, 0.0f, 1.0f};
    // Farbe der Streuung (Albedo) und Vorwärtsstreuung im Nebel (Henyey-Greenstein).
    math::Vec3 fog_albedo{0.9f, 0.9f, 0.9f};
    f32 fog_anisotropy = 0.5f;
    // Tiefe des Froxel-Gitters in Metern; dahinter rechnet der Nebel ohne Schatten weiter.
    f32 fog_distance = 300.0f;
};

// Welcher Himmelskörper ein DirectionalLight ist: apply_time_of_day() setzt seine Richtung,
// Farbe, Stärke und active. Das erste aktive DirectionalLight wirft die Schatten; tagsüber ist das
// die Sonne, nachts der Mond.
enum class CelestialBody : u8 { Sun, Moon };
struct Celestial {
    CelestialBody body = CelestialBody::Sun;
};

inline constexpr f64 hours_per_day = 24.0;

// Uhrzeit auf [0, 24) gebracht.
[[nodiscard]] f64 wrap_hours(f64 hours) noexcept;
// Zählt die Uhr um seconds echte Sekunden weiter (mit speed); über Mitternacht folgt der nächste
// Tag im Jahr.
void advance_time_of_day(TimeOfDay& time, f64 seconds) noexcept;
// Uhrzeit aus Text: "18:30", "6" oder "6.5" (Stunden). Nichts bei Unsinn.
[[nodiscard]] std::optional<f64> parse_time_of_day(std::string_view text) noexcept;

// Richtung zur Sonne und zum Mond in der Welt (normiert, y oben). Der Mond steht der Sonne
// gegenüber, etwas versetzt (keine Mondphasen in R6.4).
[[nodiscard]] math::Vec3 sun_direction(const TimeOfDay& time) noexcept;
[[nodiscard]] math::Vec3 moon_direction(const TimeOfDay& time) noexcept;
// Drehung vom Raum der Sterne in die Welt (Spalten), für den Sternenhimmel.
[[nodiscard]] math::Mat3 star_rotation(const TimeOfDay& time) noexcept;

// Durchlässigkeit der Atmosphäre vom Punkt in altitude km über dem Meer in Richtung direction
// bis ins All (0 bis 1 je Farbe), ohne den Boden: Richtungen unter dem Horizont zählen wie der
// Horizont. Dieselbe Rechnung wie die Tabelle der Durchlässigkeit in atmosphere.slang.
[[nodiscard]] math::Vec3 atmosphere_transmittance(const Atmosphere& atmosphere, f32 altitude,
                                                  math::Vec3 direction) noexcept;

// Licht von Sonne und Mond am Boden für eine Uhrzeit.
struct SkyLights {
    math::Vec3 to_sun{0.0f, 1.0f, 0.0f};
    math::Vec3 to_moon{0.0f, -1.0f, 0.0f};
    // Farbe mal Stärke nach dem Weg durch die Luft, mit Ausblenden am Horizont.
    math::Vec3 sun_radiance;
    math::Vec3 moon_radiance;
    // Welches der beiden Lichter aktiv ist; nie beide, damit der Schatten eindeutig ist.
    bool sun_active = false;
    bool moon_active = false;
};
[[nodiscard]] SkyLights sky_lights(const TimeOfDay& time, const Atmosphere& atmosphere,
                                   f32 altitude = 0.0f) noexcept;

// Setzt alle DirectionalLight mit Celestial nach der ersten TimeOfDay und Atmosphere der Welt
// (beide an derselben oder an verschiedenen Entities). Ohne beide passiert nichts. Läuft auf
// jedem Rechner, der zeichnet, und auf dem Server.
void apply_time_of_day(world::World& world);

// Legt einen Himmel an: Entity „Himmel“ mit time und atmosphere, dazu „Sonne“ und „Mond“ als
// DirectionalLight mit Celestial, gleich nach der Uhr ausgerichtet. Liefert den Himmel.
world::Entity create_sky(world::World& world, const TimeOfDay& time = {},
                         const Atmosphere& atmosphere = {});

// Stellt die Uhr der ersten TimeOfDay der Welt (Uhrzeit und/oder Tempo), z. B. für --time und
// --timelapse, und richtet Sonne und Mond gleich danach aus. false ohne TimeOfDay.
bool set_time_of_day(world::World& world, std::optional<f64> hours, std::optional<f32> speed = {});

// Glättet die Tageszeit auf einem Client (R6.4): Der Server schickt die Uhr mit jedem
// Schnappschuss; dazwischen und im Takt der gezeichneten Zeit (Mirror::render_tick()) rechnet der
// Client sie mit speed weiter, damit Sonne und Schatten nicht im Takt der Schnappschüsse springen.
// Einmal pro Bild nach Mirror::interpolate(). Ein neuer Wert vom Server ist einer, der nicht der
// zuletzt geschriebene ist; er gilt für den Tick last_tick.
class TimeOfDayFollower {
public:
    // tick_rate: Ticks des Servers pro Sekunde.
    void follow(world::World& world, u32 last_tick, f64 render_tick, f64 tick_rate);
    // Vergisst den Stand, z. B. nach dem Trennen.
    void reset() noexcept;

private:
    bool known_ = false;
    f64 written_ = 0.0;
    f64 server_hours_ = 0.0;
    u32 server_tick_ = 0;
};

// Die erste Tageszeit und Atmosphäre der Welt, wenn es sie gibt.
struct SkySetup {
    TimeOfDay time;
    Atmosphere atmosphere;
};
[[nodiscard]] std::optional<SkySetup> find_sky(world::World& world);

// Anteil des Nebels der Nacht zur Uhrzeit (0 bis 1): wächst ab 20 Uhr, am größten um 6:30 Uhr,
// gegen 10 Uhr fort.
[[nodiscard]] f32 morning_fog_factor(f64 hours) noexcept;
// Dichte des Nebels ohne Rauschen auf Höhe height (y in Metern) zur Uhrzeit hours.
[[nodiscard]] f32 fog_density(const Atmosphere& atmosphere, f64 hours, f32 height) noexcept;
// Optische Tiefe des Nebels ohne Rauschen auf einem geraden Weg von height über length Meter mit
// Steigung dir_y (y der normierten Richtung), geschlossen gerechnet wie in fog.slang hinter dem
// Gitter.
[[nodiscard]] f32 fog_optical_depth(const Atmosphere& atmosphere, f64 hours, f32 height, f32 dir_y,
                                    f32 length) noexcept;
// Versatz des Rauschens im Nebel (Sky::fog_noise.xyz in scene.slang): Der Shader liest das Rauschen
// an kamerarelativ + Versatz. Er rastet auf eine Periode des Rauschens ein (256 Schwaden), damit
// f32 reicht; die Schwaden bleiben in der Welt verankert und ziehen mit fog_wind (time in s).
[[nodiscard]] math::Vec3 fog_noise_offset(const Atmosphere& atmosphere, math::DVec3 camera,
                                          f64 time) noexcept;
// Henyey-Greenstein mit Anisotropie g für den Kosinus zwischen Licht- und Blickrichtung.
[[nodiscard]] f32 henyey_greenstein(f32 cos_theta, f32 g) noexcept;

// Gitter des Nebels (dieselbe Einteilung wie die Lichter, :clusters), nahe Grenze 1 m, ferne
// fog_distance.
[[nodiscard]] ClusterGrid fog_grid(u32 x, u32 y, u32 z, f32 distance) noexcept;
// Koordinate w (0 bis 1) für das Lesen des integrierten Nebels in einer Tiefe: Texel k hält den
// Nebel bis zum Ende seiner Schicht.
[[nodiscard]] f32 fog_lookup_w(const ClusterGrid& grid, f32 depth) noexcept;

// Sphärische Harmonische bis Grad 2 (neun Koeffizienten je Farbe) für das Umgebungslicht aus
// dem Himmel. sh_basis() wertet die Basis in einer Richtung aus; irradiance_sh() faltet
// Koeffizienten der Strahldichte zur Bestrahlung (Ramamoorthi und Hanrahan 2001); sh_evaluate()
// liest einen Wert in einer Richtung. Dieselben Rechnungen in atmosphere.slang und sky.slang.
using Sh9 = std::array<math::Vec3, 9>;
[[nodiscard]] std::array<f32, 9> sh_basis(math::Vec3 direction) noexcept;
[[nodiscard]] Sh9 irradiance_sh(const Sh9& radiance) noexcept;
[[nodiscard]] math::Vec3 sh_evaluate(const Sh9& coefficients, math::Vec3 direction) noexcept;

// Namen der Pässe von Himmel und Nebel im Render-Graph und in den GPU-Zeiten (Fenster
// „Rendering“ des Editors).
inline constexpr std::array<std::string_view, 8> sky_pass_names{
    "Atmosphäre (Tabellen)", "Himmel (Ansicht)", "Luftperspektive",   "Umgebungslicht",
    "Nebel streuen",         "Nebel glätten",    "Nebel integrieren", "Himmel"};
[[nodiscard]] bool is_sky_pass(std::string_view name);

} // namespace ngine::render
