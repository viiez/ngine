module;

#include <expected>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

export module ngine.scene:prefab;

import ngine.core;
import ngine.reflect;
import ngine.serialize;
import ngine.world;

// Prefabs (WORLD-04, ADR 0037): Vorlagen für Teilbäume aus Entities als Datei, Instanzen davon
// in Szenen mit Überschreibungen. Eine Prefab-Datei hat das Format einer Szene mit genau einer
// Wurzel:
//
//   { "format": "ngine.prefab", "version": 2,
//     "entities": [ { "id": 1, "components": { ... } }, { "id": 2, "parent": 1, ... },
//                   { "id": 3, "parent": 1, "prefab": 42, "overrides": [ ... ] } ] }
//
// Die IDs der Datei sind die Knoten der Vorlage. Ein Knoten mit "prefab" ist eine verschachtelte
// Instanz einer anderen Vorlage mit eigenen Überschreibungen (seit Version 2, R4.4); er hat keine
// Kinder in der Datei. In der Welt ist eine Instanz voll ausgebaut: jede Entity trägt PrefabNode
// mit ihrem Knoten, die Wurzel zusätzlich PrefabInstance mit der Kennung der Vorlage (Asset), die
// Wurzel einer verschachtelten Instanz außerdem den Knoten im äußeren Prefab (nested). Szenen
// speichern von einer Instanz nur die Kennung und die Abweichungen von der Vorlage
// (Überschreibungen: Felder, entfernte Knoten und Komponenten, Überschreibungen verschachtelter
// Instanzen); ändert sich die Vorlage, ziehen alle Instanzen nach und behalten sie.
export namespace ngine::scene {

inline constexpr std::string_view prefab_format = "ngine.prefab";
inline constexpr i64 prefab_version = 2;

// Wurzel einer Prefab-Instanz. Nur zur Laufzeit: Szenen speichern sie als "prefab" an der Entity.
struct PrefabInstance {
    u64 prefab = 0;
    // Knoten im äußeren Prefab, wenn die Instanz dort verschachtelt ist; 0 sonst.
    u32 nested = 0;
};

// Knoten der Vorlage, den eine Entity einer Instanz darstellt (ID in der Prefab-Datei).
struct PrefabNode {
    u32 node = 0;
};

// Überschreibungen einer Instanz, deren Vorlage beim Laden fehlte, als JSON-Text. Szenen speichern
// sie unverändert zurück, damit nichts verloren geht.
struct PrefabOverrides {
    std::string json;
};

// Komponenten, deren Typ beim Laden unbekannt war (z. B. ein Skript, dessen Klasse fehlt), als
// JSON-Objekt (Name → Werte). Szenen und Prefabs speichern sie unverändert zurück; taucht der Typ
// später auf, übernimmt adopt_unknown_components() die Werte.
struct UnknownComponents {
    std::string json;
};

// Eine Vorlage im Speicher: Knoten in der Reihenfolge der Datei, Eltern vor Kindern, der erste
// ist die Wurzel. components ist ein JSON-Objekt wie in Szenen.
struct Prefab {
    struct Node {
        u32 id = 0;
        // Index des Elternknotens in nodes; nichts bei der Wurzel.
        std::optional<usize> parent;
        json::Value components{json::Object{}};
        // Verschachtelte Instanz: Kennung ihrer Vorlage und ihre Überschreibungen (Format wie
        // prefab_overrides()); components bleibt dann leer.
        u64 prefab = 0;
        json::Value overrides{json::Array{}};
    };
    std::vector<Node> nodes;

    [[nodiscard]] const Node* find(u32 id) const noexcept {
        for (const Node& node : nodes) {
            if (node.id == id) {
                return &node;
            }
        }
        return nullptr;
    }
};

[[nodiscard]] Result<Prefab> parse_prefab(std::string_view text);
[[nodiscard]] Result<Prefab> load_prefab_file(std::string_view path);
[[nodiscard]] std::string write_prefab(const Prefab& prefab);

// Vorlage zu einer Kennung, nullptr wenn es sie nicht gibt.
using PrefabLookup = std::function<const Prefab*(u64 prefab)>;

// Knoten, die make_prefab() aus dem Teilbaum unter root macht, in seiner Reihenfolge. Instanzen
// darin werden verschachtelte Knoten (ohne ihre Kinder), wenn prefabs ihre Vorlage kennt; sonst
// aufgelöst. Ist root selbst eine Instanz, behalten ihre Knoten ihre IDs, neue zählen danach.
struct PrefabLayoutNode {
    u64 entity = 0;
    u32 node = 0;
    std::optional<usize> parent;
    bool nested = false;
};
[[nodiscard]] std::vector<PrefabLayoutNode> prefab_layout(const world::World& world, u64 root,
                                                          const PrefabLookup& prefabs = {});

// Vorlage aus dem Teilbaum unter root (Knoten wie prefab_layout()). Die Wurzel kommt in den
// Ursprung (Position 0; Drehung und Größe bleiben).
[[nodiscard]] Prefab make_prefab(const world::World& world, u64 root,
                                 const PrefabLookup& prefabs = {});

// Reflektierte, nicht transiente Komponenten einer Entity als JSON-Objekt (Name → Werte), in der
// Reihenfolge der Registrierung.
[[nodiscard]] json::Value components_to_json(const world::World& world, u64 entity);
// Setzt die Werte aus UnknownComponents, deren Typ es inzwischen gibt; Anzahl der Komponenten.
usize adopt_unknown_components(world::World& world);
// Setzt Komponenten aus einem JSON-Objekt; Teilobjekte ändern nur die genannten Felder.
// Unbekannte Komponenten bleiben als UnknownComponents erhalten. context steht in Meldungen.
[[nodiscard]] Result<void> components_from_json(world::World& world, u64 entity,
                                                const json::Value& components,
                                                std::string_view context);

// Wurzel der Instanz, zu der entity gehört (entity selbst oder ein Vorfahr mit PrefabInstance),
// 0 wenn sie zu keiner gehört.
[[nodiscard]] u64 instance_root(const world::World& world, u64 entity);
// Entities einer Instanz mit ihren Knoten, Eltern vor Kindern, ohne verschachtelte Instanzen.
[[nodiscard]] std::vector<std::pair<u32, u64>> instance_nodes(const world::World& world, u64 root);
// Wurzeln der in der Instanz unter root verschachtelten Instanzen mit ihren Knoten.
[[nodiscard]] std::vector<std::pair<u32, u64>> nested_instances(const world::World& world,
                                                                u64 root);

// Überschreibungen der Instanz unter root gegenüber prefab als JSON-Array, ein Eintrag pro Knoten:
//   { "node": 2, "components": { "PointLight": { "color": ... } } }  abweichende Felder und
//                                                                      neue Komponenten
//   { "node": 2, "removed_components": ["Lantern"] }                 entfernte Komponenten
//   { "node": 3, "removed": true }                                   entfernter Knoten mit Kindern
//   { "node": 4, "overrides": [ ... ] }                              verschachtelte Instanz mit
//                                                                      eigenen Überschreibungen
// Leeres Array ohne Abweichungen. prefabs braucht es für verschachtelte Instanzen.
[[nodiscard]] json::Value prefab_overrides(const world::World& world, u64 root,
                                           const Prefab& prefab, const PrefabLookup& prefabs = {});

// Legt eine Instanz unter parent (0: Wurzel) an und wendet overrides an (Format wie
// prefab_overrides(); nullptr: keine). Verschachtelte Instanzen löst prefabs auf; ohne Vorlage
// bleibt von ihnen die Wurzel mit den Überschreibungen als Text.
[[nodiscard]] Result<world::Entity> instantiate(world::World& world, const Prefab& prefab,
                                                u64 prefab_id,
                                                const json::Value* overrides = nullptr,
                                                u64 parent = 0, const PrefabLookup& prefabs = {});

// Bringt alle Instanzen von prefab_id von before auf after: Werte der Vorlage ändern sich,
// Überschreibungen bleiben, neue Knoten kommen dazu, weggefallene verschwinden. Entities, die es
// weiter gibt, behalten ihre Kennung; verschachtelte Instanzen entstehen neu, wenn sich ihr
// Eintrag in der Vorlage ändert. Liefert die Zahl der Instanzen.
usize update_instances(world::World& world, u64 prefab_id, const Prefab& before,
                       const Prefab& after, const PrefabLookup& prefabs = {});

// Bricht eine Instanz auf: Die Entities bleiben, wie sie sind, die Verknüpfung mit der Vorlage
// (PrefabInstance, PrefabNode) verschwindet. Verschachtelte Instanzen bleiben eigene Instanzen.
void unpack_instance(world::World& world, u64 root);

// Registriert, was Szenen und Prefabs brauchen: PrefabInstance, PrefabNode, PrefabOverrides,
// UnknownComponents und die Typen des Terrains und der Welt. Wer Szenen oder Prefabs lädt,
// speichert oder anlegt, ruft sie vorher auf.
void register_types(reflect::TypeRegistry& types);

} // namespace ngine::scene

namespace ngine::scene {

// Wie instantiate(), aber mit einer schon angelegten, leeren Entity als Wurzel (0: neu anlegen).
// Szenen laden so Instanzen an der Stelle, die ihr Eintrag in der Datei hat.
[[nodiscard]] Result<world::Entity> instantiate_at(world::World& world, const Prefab& prefab,
                                                   u64 prefab_id, const json::Value* overrides,
                                                   u64 parent, u64 root,
                                                   const PrefabLookup& prefabs = {}, u32 depth = 0);

} // namespace ngine::scene
