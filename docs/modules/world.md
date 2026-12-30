# ngine.world

**Aufgabe:** Spielzustand im ECS ([ADR 0003](../adr/0003-ecs-flecs.md)) mit Hierarchie, Transforms,
Systemen auf dem Job-System und Spielschleife mit festem Schritt. flecs bindet nur `world.cpp` ein.
Terrain steht in [`ngine.terrain`](terrain.md), Szenen und Prefabs in [`ngine.scene`](scene.md).

**Schnittstelle**

| Partition | Inhalt |
| --- | --- |
| `:ecs` | `World` (besitzt Entities und Komponenten), `Entity` (Welt und 64-Bit-Kennung mit Generation), `Query`, `ComponentId`, `ComponentVisitor`, `HierarchyVisitor`, `Time` |
| `:components` | `Name`, `register_types()` |
| `:transform` | `Transform` (relativ zum Elternteil, Position in 64 Bit), `WorldTransform` (`math::Affine`, transient), `update_transforms()`, `world_affine()` |
| `:schedule` | `Schedule` mit `Phase` und `SystemOptions` ([ADR 0019](../adr/0019-systems-on-job-system.md)); misst seit R7.2 die CPU-Zeit jedes Systems unter seinem Namen (`profile::SectionScope`, für den Benchmark) |
| `:commands` | `Commands`: Strukturänderungen aus Systemen, ausgeführt nach `Schedule::run()` (WORLD-09) |
| `:simulation` | `Simulation`: Spielschleife mit festem Schritt, Phasen und Interpolation (`Interpolated`, [ADR 0044](../adr/0044-game-loop-phases-fixed-step-commands.md)) |

**Wie es arbeitet**

- **Komponenten** sind Structs aus der Reflection; die Welt meldet sie beim ersten Gebrauch bei
  flecs an und gibt flecs Konstruktoren, Kopier- und Verschiebefunktionen aus dem `TypeInfo`.
- **Hierarchie** über `ChildOf` von flecs: ein Elternteil je Entity, Kinder verschwinden mit ihm.
- **Transforms:** `WorldTransform` kommt mit `Transform` (`require<WorldTransform>()` in der
  Reflection) und wird nach `Schedule::run()` von `update_transforms()` berechnet, Eltern vor
  Kindern und seit R2.3 nur für geänderte Teilbäume (Änderungserkennung von flecs je Tabelle).
- **Abfragen** merken sich ihre Tabellen; Strukturänderungen in `each()` werden aufgeschoben.
- **Systeme:** Aus `const` ergeben sich Lese- und Schreibzugriffe, Systeme ohne Konflikt laufen
  parallel. Vor dem Lauf sammelt der Hauptthread die Chunks; in Jobs ruft niemand flecs auf.

**Abhängigkeiten:** `math`, `reflect`, `jobs`; privat `memory`. Fünf Laufzeit-Systeme hängen an `world` (siehe [Landkarte](README.md#auffälligkeiten)).

**Threading:** Eine Welt gehört dem Thread, der sie angelegt hat; Zugriffe aus einem anderen oder aus
einem Job beenden den Debug-Build mit einer Meldung (`ThreadOwner`, TD-118). Während der Systeme sind Änderungen über die Welt
verboten; Systeme ändern nur ihre Komponenten. Die Registry muss die Welt überleben und darf nach
dem Start nicht wachsen.

**Fallstricke**

- Wer `Transform` über `get_mut()` ändert, ruft danach `modified()`; `set()`, Befehle und Systeme
  im Schedule tun das selbst.
- `WorldTransform` geht mit `Transform`: Wer `Transform` entfernt, nimmt die Entity aus der Kette, und
  ihre Kinder folgen dem nächsten Vorfahren mit `Transform`.
- `update_transforms()` rechnet geänderte Teilbäume in einem Thread (TD-29).

**Tests:** `tests/world/` (34 Testfälle, `[world]`, auch unter ThreadSanitizer).

## Im Detail

### ECS und Systeme

Spielzustand lebt in `ngine.world` ([ADR 0003](../adr/0003-ecs-flecs.md)). Dahinter steckt flecs;
nur `engine/world/world.cpp` bindet die Bibliothek ein.

```mermaid
flowchart LR
    types["reflect::TypeRegistry<br/>beim Start gefüllt"] --> world["World<br/>(flecs-Welt)"]
    world --> entity["Entity<br/>set, get, set_parent"]
    world --> query["Query&lt;const A, B&gt;<br/>each()"]
    world --> schedule["Schedule<br/>Systeme als TaskGraph"]
    schedule --> jobs["ngine.jobs"]
```

- **Komponenten** sind Structs, die in der Reflection registriert sind
  ([ADR 0018](../adr/0018-own-reflection.md)). Die Welt meldet sie beim ersten Gebrauch bei flecs an
  und gibt flecs die Konstruktoren, Kopier- und Verschiebefunktionen aus dem `TypeInfo`.
  Anzeigenamen sind die Komponente `world::Name`; `world::register_types()` registriert sie.
  Alle `register_types()` der Engine registrieren mit, was sie aus Modulen darunter brauchen. Wer
  Szenen oder Prefabs lädt oder speichert, ruft `scene::register_types()` auf.
- **Entities** sind Griffe aus Welt und 64-Bit-Kennung. Kennungen tragen eine Generation, alte
  Griffe werden nach `destroy()` nicht wieder lebendig.
- **Hierarchie** über die `ChildOf`-Beziehung von flecs: ein Elternteil pro Entity, Kinder
  verschwinden mit dem Elternteil.
- **Transforms** ([ADR 0025](../adr/0025-own-math-mixed-precision.md)): `Transform` ist die Lage
  relativ zum Elternteil mit 64-Bit-Position und wird gespeichert. `WorldTransform` (ein
  `math::Affine`) kommt über die Angabe `require<WorldTransform>()` in der Reflection automatisch
  dazu, ist `transient` und wird von `update_transforms()` nach `Schedule::run()` berechnet: eine
  Abfrage mit Cascade besucht Eltern vor Kindern. Seit R2.3 nur geänderte Teilbäume (`World::for_each_parent_first_changed()`): Die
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

Eine Welt gehört einem Thread. Die Registry muss die Welt überleben und darf nach dem Start nicht
mehr wachsen.

## Verlauf

Was bis R6 dazukam, aus der früheren Modultabelle der Architektur (Status: vorhanden).

- ECS-Adapter für flecs: `World`, `Entity`, `Query`, Hierarchie, `Schedule` für Systeme ([ADR 0019](../adr/0019-systems-on-job-system.md)).
- `Transform`, `WorldTransform` und `update_transforms()` nur für geänderte Teilbäume ([ADR 0025](../adr/0025-own-math-mixed-precision.md)); `world_affine()`.
- Seit R4.1 Phasen für Systeme (`Phase::Fixed`, `Frame`, `Late`, `SystemOptions::after`), `Time` als Wert der Welt (`World::time()`), Befehlspuffer `Commands` als erster Parameter eines Systems (`:commands`) und die Spielschleife `Simulation` mit festem Zeitschritt, Pause, Zeitlupe, Einzelschritt und Interpolation für Entities mit `Interpolated` (`:simulation`, [ADR 0044](../adr/0044-game-loop-phases-fixed-step-commands.md).
- Seit R5.3 mit Versatz der Darstellung `Interpolated::offset`).
- Seit R4.2 Stufen nach den Systemen jedes festen Schritts (`Simulation::add_fixed_stage()`, z. B. die Physik) und Zeiten in `SimulationStats`.
- Seit R6.5 Speicher von flecs im Budget `Category::World`.
- Nach R7.3 stehen Szenen und Prefabs in [`ngine.scene`](scene.md), Terrain und Vegetation in
  [`ngine.terrain`](terrain.md).
