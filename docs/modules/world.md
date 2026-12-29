# ngine.world

**Aufgabe:** Spielzustand im ECS ([ADR 0003](../adr/0003-ecs-flecs.md)) mit Hierarchie, Transforms,
Systemen auf dem Job-System, Spielschleife mit festem Schritt, Szenen und Prefabs. Dazu das
Voxel-Terrain als Komponente samt Streaming, Bearbeiten, Deltas und Vegetation. flecs bindet nur
`world.cpp` ein.

**Schnittstelle**

| Partition | Inhalt |
| --- | --- |
| `:ecs` | `World` (besitzt Entities und Komponenten), `Entity` (Welt und 64-Bit-Kennung mit Generation), `Query`, `ComponentId`, `ComponentVisitor`, `HierarchyVisitor`, `Time` |
| `:components` | `Name`, `register_types()` für das ECS; Terrain und Szenen haben `register_terrain_types()` und `register_scene_types()` |
| `:transform` | `Transform` (relativ zum Elternteil, Position in 64 Bit), `WorldTransform` (`math::Affine`, transient), `update_transforms()`, `world_affine()` |
| `:schedule` | `Schedule` mit `Phase` und `SystemOptions` ([ADR 0019](../adr/0019-systems-on-job-system.md)); misst seit R7.2 die CPU-Zeit jedes Systems unter seinem Namen (`profile::SectionScope`, für den Benchmark) |
| `:commands` | `Commands`: Strukturänderungen aus Systemen, ausgeführt nach `Schedule::run()` (WORLD-09) |
| `:simulation` | `Simulation`: Spielschleife mit festem Schritt, Phasen und Interpolation (`Interpolated`, [ADR 0044](../adr/0044-game-loop-phases-fixed-step-commands.md)) |
| `:scene` | `save_scene()`, `load_scene()` als JSON ([ADR 0020](../adr/0020-scene-format-json.md)) und binär (`.nscene`), `save_scene_file()` wählt nach der Endung |
| `:prefab` | `Prefab`, `PrefabInstance`, Überschreibungen je Feld, verschachtelte Instanzen, `instantiate()`, `update_instances()`, `unpack_instance()` ([ADR 0037](../adr/0037-prefabs-field-overrides.md), [ADR 0048](../adr/0048-prefab-removals-nested-instances.md)); `UnknownComponents` hält Komponenten unbekannter Typen |
| `:terrain` | `Terrain` (Komponente, gespeichert wird nur die Beschreibung), `TerrainObserver`, `TerrainState` (transient), `update_terrains()` mit Streaming ([ADR 0038](../adr/0038-terrain-chunks-shared-geometry.md), [ADR 0041](../adr/0041-lod-octree-surface-nets-streaming.md)), `raycast_terrain()`, `edit_terrain()`, Deltas und Regionen-Dateien ([ADR 0042](../adr/0042-terrain-deltas-region-files.md)) |
| `:terrain_materials` | `TerrainMaterial` (Aussehen, Oberfläche für die Physik, Klang), Tabelle aus Datei |
| `:vegetation` | `Vegetation`, Pflanzenarten und Gras, Tabelle aus Datei ([ADR 0060](../adr/0060-vegetation-deterministic-distribution.md)) |

**Wie es arbeitet**

- **Komponenten** sind Structs aus der Reflection; die Welt meldet sie beim ersten Gebrauch bei
  flecs an und gibt flecs Konstruktoren, Kopier- und Verschiebefunktionen aus dem `TypeInfo`.
- **Hierarchie** über `ChildOf` von flecs: ein Elternteil je Entity, Kinder verschwinden mit ihm.
- **Transforms:** `WorldTransform` kommt mit `Transform` (`require<WorldTransform>()` in der
  Reflection) und wird nach
  `Schedule::run()` von `update_transforms()` berechnet, Eltern vor Kindern und seit R2.3 nur für
  geänderte Teilbäume (Änderungserkennung von flecs je Tabelle).
- **Abfragen** merken sich ihre Tabellen; Strukturänderungen in `each()` werden aufgeschoben.
- **Systeme:** Aus `const` ergeben sich Lese- und Schreibzugriffe, Systeme ohne Konflikt laufen
  parallel. Vor dem Lauf sammelt der Hauptthread die Chunks; in Jobs ruft niemand flecs auf.
- **Szenen** speichern Datei-IDs, Eltern und Komponenten nach Namen. Unbekannte Komponenten und
  Felder werden übersprungen, Komponenten mit `transient` nicht geschrieben.

**Abhängigkeiten:** `math`, `reflect`, `jobs`, `serialize`, `voxel`; privat `filesystem`, `memory`.
Fünf Laufzeit-Systeme hängen an `world` (siehe [Landkarte](README.md#auffälligkeiten)).

**Threading:** Eine Welt gehört einem Thread. Während der Systeme sind Änderungen über die Welt
verboten; Systeme ändern nur ihre Komponenten. Die Registry muss die Welt überleben und darf nach
dem Start nicht wachsen.

**Fallstricke**

- Wer `Transform` über `get_mut()` ändert, ruft danach `modified()`; `set()`, Befehle und Systeme
  im Schedule tun das selbst.
- `WorldTransform` geht mit `Transform`: Wer `Transform` entfernt, nimmt die Entity aus der Kette, und
  ihre Kinder folgen dem nächsten Vorfahren mit `Transform`.
- Terrain-Änderungen sind nicht neu zu erzeugen. `load_terrain_deltas()` überspringt beschädigte
  Regionen mit einem Fehler im Log und scheitert nur, wenn eine Datei nicht zu lesen ist; dann lädt
  auch die Szene nicht. `save_terrain_deltas()` überschreibt oder löscht nie eine Datei, die es nicht
  lesen kann, sondern benennt sie in `.damaged` um.
- `update_transforms()` rechnet geänderte Teilbäume in einem Thread (TD-29).
- Das Modul mischt das ECS mit Szene, Prefabs, Terrain und Vegetation: Mit rund 5 700 Zeilen ist
  es das zweitgrößte. Nach R7.3 wird es geteilt ([ADR 0064](../adr/0064-layers-and-module-cut.md)).

**Tests:** `tests/world/` (65 Testfälle, `[world]`, auch unter ThreadSanitizer).

## Im Detail

### ECS, Systeme und Szenen

Spielzustand lebt in `ngine.world` ([ADR 0003](../adr/0003-ecs-flecs.md)). Dahinter steckt flecs;
nur `engine/world/world.cpp` bindet die Bibliothek ein.

```mermaid
flowchart LR
    types["reflect::TypeRegistry<br/>beim Start gefüllt"] --> world["World<br/>(flecs-Welt)"]
    world --> entity["Entity<br/>set, get, set_parent"]
    world --> query["Query&lt;const A, B&gt;<br/>each()"]
    world --> schedule["Schedule<br/>Systeme als TaskGraph"]
    world --> scene["save_scene / load_scene<br/>JSON über ngine.serialize"]
    schedule --> jobs["ngine.jobs"]
```

- **Komponenten** sind Structs, die in der Reflection registriert sind
  ([ADR 0018](../adr/0018-own-reflection.md)). Die Welt meldet sie beim ersten Gebrauch bei flecs an
  und gibt flecs die Konstruktoren, Kopier- und Verschiebefunktionen aus dem `TypeInfo`.
  Anzeigenamen sind die Komponente `world::Name`; `world::register_types()` registriert sie.
  Alle `register_types()` der Engine registrieren mit, was sie aus Modulen darunter brauchen. Wer
  Szenen oder Prefabs lädt oder speichert, ruft `world::register_scene_types()` auf.
- **Entities** sind Griffe aus Welt und 64-Bit-Kennung. Kennungen tragen eine Generation, alte
  Griffe werden nach `destroy()` nicht wieder lebendig.
- **Hierarchie** über die `ChildOf`-Beziehung von flecs: ein Elternteil pro Entity, Kinder
  verschwinden mit dem Elternteil.
- **Transforms** ([ADR 0025](../adr/0025-own-math-mixed-precision.md)): `Transform` ist die Lage
  relativ zum Elternteil mit 64-Bit-Position und wird gespeichert. `WorldTransform` (ein
  `math::Affine`) kommt über die Angabe `require<WorldTransform>()` in der Reflection automatisch
  dazu, ist `transient` und wird von `update_transforms()` nach `Schedule::run()` berechnet: eine Abfrage mit Cascade besucht Eltern
  vor Kindern. Seit R2.3 nur geänderte Teilbäume (`World::for_each_parent_first_changed()`): Die
  Änderungserkennung von flecs meldet Tabellen, deren `Transform` geschrieben wurde oder die neue,
  umgehängte oder gelöschte Entities haben; flecs sieht keine Änderung beim Elternteil, deshalb
  merkt sich der Durchlauf die geschriebenen Bereiche von `WorldTransform` und rechnet Kinder
  neu, deren Elternteil darin liegt. Wer `Transform` über `get_mut()` ändert, ruft danach
  `modified()`; `set()`, Befehle und Systeme im Schedule tun das von selbst. `world_affine()`
  rechnet die Weltlage einer einzelnen Entity direkt aus den Transforms der Vorfahren.
- **Abfragen** (`world.query<const A, B>()`) merken sich ihre Tabellen. Strukturänderungen in
  `each()` werden aufgeschoben und nach der Schleife ausgeführt.
- **Systeme** plant `Schedule` ([ADR 0019](../adr/0019-systems-on-job-system.md)): Aus `const`
  ergeben sich Lese- und Schreibzugriffe, Systeme ohne Konflikt laufen parallel. Vor dem Lauf
  sammelt der Hauptthread die Chunks; in Jobs ruft niemand flecs auf. Während der Systeme sind
  Änderungen über die Welt verboten.
- **Szenen** sind JSON ([ADR 0020](../adr/0020-scene-format-json.md)) mit Datei-IDs, Eltern und
  Komponenten nach Namen. Unbekannte Komponenten und Felder werden übersprungen, Komponenten mit
  `transient` gar nicht erst geschrieben.

Eine Welt gehört einem Thread. Die Registry muss die Welt überleben und darf nach dem Start nicht
mehr wachsen.

## Verlauf

Was bis R6 dazukam, aus der früheren Modultabelle der Architektur (Status: vorhanden).

- ECS-Adapter für flecs: `World`, `Entity`, `Query`, Hierarchie, `Schedule` für Systeme ([ADR 0019](../adr/0019-systems-on-job-system.md)), Szenen speichern und laden (JSON oder binär `.nscene`, R2.5), Prefabs mit Instanzen und Überschreibungen (`:prefab`, [ADR 0037](../adr/0037-prefabs-field-overrides.md).
- Seit R4.4 entfernte Knoten und Komponenten, verschachtelte Instanzen mit `nested_instances()` und `prefab_layout()`, [ADR 0048](../adr/0048-prefab-removals-nested-instances.md)); `Transform`, `WorldTransform` und `update_transforms()` nur für geänderte Teilbäume ([ADR 0025](../adr/0025-own-math-mixed-precision.md)), `world_affine()`; Terrain als Komponente (`:terrain`, R3.1: Beschreibung `Terrain` in der Szene, Laufzeitdaten in der transienten `TerrainState`, `update_terrains()` erzeugt und meshet in Jobs.
- Seit R3.2 Form `Procedural` mit Startwert, `generator_desc()`.
- Seit R3.3 endlose Terrains mit `streaming`, `view_distance` und `detail`, Beobachter über die Komponente `TerrainObserver` und `TerrainUpdate`.
- Seit R3.4 Deltas in `TerrainData`, `edit_terrain()`, `raycast_terrain()`, `restore_terrain()`, `terrain_deltas()`/`set_terrain_deltas()` und Regionen-Dateien neben der Szene über `Terrain::deltas`, `save_terrain_deltas()`, `load_terrain_deltas()`).
- Seit R4.1 Phasen für Systeme (`Phase::Fixed`, `Frame`, `Late`, `SystemOptions::after`), `Time` als Wert der Welt (`World::time()`), Befehlspuffer `Commands` als erster Parameter eines Systems (`:commands`) und die Spielschleife `Simulation` mit festem Zeitschritt, Pause, Zeitlupe, Einzelschritt und Interpolation für Entities mit `Interpolated` (`:simulation`, [ADR 0044](../adr/0044-game-loop-phases-fixed-step-commands.md).
- Seit R5.3 mit Versatz der Darstellung `Interpolated::offset`).
- Seit R4.2 Stufen nach den Systemen jedes festen Schritts (`Simulation::add_fixed_stage()`, z. B. die Physik) und Zeiten in `SimulationStats`.
- Seit R4.3 die Materialtabelle des Terrains (`:terrain_materials`: `TerrainMaterials`, `standard_terrain_materials()`, Lesen und Schreiben als JSON über die Reflection).
- Seit R6.5 Vegetation (`:vegetation`: Komponente `Vegetation`, `VegetationTable` mit `VegetationKind` und `GrassDesc`, `standard_vegetation()`, `plant_rules()`, `plant_desc()`, Lesen und Schreiben als JSON; Pflanzen je Chunk in `TerrainData::plants` mit `PlantSource`, Tabelle über `TerrainUpdate::vegetation`, [ADR 0060](../adr/0060-vegetation-deterministic-distribution.md)); Speicher von flecs im Budget `Category::World`.
