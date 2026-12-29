# ngine.scene

**Aufgabe:** Welten als Datei speichern und laden (WORLD-05) und Vorlagen für Teilbäume mit
Überschreibungen je Feld (Prefabs, WORLD-04). Bis R7.3 lag beides in `ngine.world`
([ADR 0064](../adr/0064-layers-and-module-cut.md)).

**Schnittstelle**

| Partition | Inhalt |
| --- | --- |
| `:file` | `save_scene()`, `load_scene()` als JSON ([ADR 0020](../adr/0020-scene-format-json.md)) und binär (`.nscene`), `save_scene_file()` wählt nach der Endung |
| `:prefab` | `Prefab`, `PrefabInstance`, Überschreibungen je Feld, verschachtelte Instanzen, `instantiate()`, `update_instances()`, `unpack_instance()` ([ADR 0037](../adr/0037-prefabs-field-overrides.md), [ADR 0048](../adr/0048-prefab-removals-nested-instances.md)); `UnknownComponents` hält Komponenten unbekannter Typen; `register_types()` |

Wer Szenen oder Prefabs lädt, speichert oder anlegt, ruft vorher `scene::register_types()` auf; es
registriert auch die Typen des Terrains und der Welt. Das Modul exportiert `ngine.world` und
`ngine.serialize` mit.

**Wie es arbeitet**

- **Szenen** speichern Datei-IDs, Eltern und Komponenten nach Namen. Eltern stehen vor ihren Kindern,
  Komponenten in der Reihenfolge der Registrierung: Dieselbe Welt ergibt immer denselben Text.
- **Unbekanntes** geht nicht verloren: Komponenten ohne bekannten Typ bleiben als `UnknownComponents`
  an der Entity und werden wieder gespeichert, bis `adopt_unknown_components()` sie übernimmt.
  Komponenten mit `transient` werden nicht geschrieben.
- **Prefab-Instanzen** sind in der Welt voll ausgebaut. In der Datei steht nur die Kennung der Vorlage
  mit den Abweichungen; ändert sich die Vorlage, zieht `update_instances()` alle nach.
- **Terrain:** `save_scene_file()` und `load_scene_file()` schreiben und lesen auch die Änderungen am
  Terrain, die in einem Ordner neben der Szene liegen ([ADR 0042](../adr/0042-terrain-deltas-region-files.md)).

**Abhängigkeiten:** `world`, `reflect`, `serialize`; privat `math`, `filesystem`.

**Threading:** Wie die Welt, auf der es arbeitet: ein Thread, nicht während Systeme laufen.

**Fallstricke**

- Die IDs in der Datei gelten nur dort; sie sind keine dauerhaften Kennungen von Entities (TD-121).
- Bei einem Fehler bleibt das bis dahin Geladene in der Welt.
- `.nscene` ist schneller zu laden, gilt aber nur für einen Build mit denselben Komponenten.
- Fehlt eine Vorlage, bleibt von der Instanz die Wurzel mit den Überschreibungen als Text.

**Tests:** `tests/scene/` (20 Testfälle, `[scene]`, auch unter ThreadSanitizer).

## Verlauf

- Szenen als JSON seit A4, seit R2.5 auch binär. Prefabs mit Instanzen und Überschreibungen seit R2.5
  ([ADR 0037](../adr/0037-prefabs-field-overrides.md)).
- Seit R4.4 entfernte Knoten und Komponenten, verschachtelte Instanzen mit `nested_instances()` und
  `prefab_layout()` ([ADR 0048](../adr/0048-prefab-removals-nested-instances.md)).
- Nach R7.3 aus `ngine.world` herausgelöst; aus `world::save_scene()` wurde `scene::save_scene()`.
