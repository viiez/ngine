# ngine.physics

**Aufgabe:** Physik mit Jolt in doppelter Genauigkeit ([ADR 0045](../adr/0045-physics-jolt-double-precision.md)),
gerechnet auf dem Job-System der Engine: starre Körper, Spielfiguren, Abfragen, Kontakte und
Kollision mit dem Terrain ([ADR 0046](../adr/0046-terrain-collision-character-virtual.md)).

**Schnittstelle**

| Partition | Inhalt |
| --- | --- |
| `:components` | `RigidBody` mit `MotionType`, `Collider` mit `ShapeType`, `PhysicsLayer` und `layers_collide()`, `CharacterController`, `CharacterMotion` (transient), Ereignisse `CharacterLanded`, `CharacterStep` |
| `:physics_world` | `PhysicsWorld` mit `PhysicsSettings`, `StepStats`; Abfragen `raycast()`, `shape_cast()`, `overlap()` mit `QueryFilter`; Ereignisse `ContactBegan`, `ContactEnded`, `TriggerEntered`, `TriggerLeft`; `CharacterSnapshot` für die Vorhersage; `add_to()` hängt den Schritt an die Simulation; `checksum()` |
| `:jolt` (intern) | Adapter: Umwandlungen, Formen, Datensätze der Körper, Terrain und Figuren; aufgeteilt auf `jolt_world.cpp`, `jolt_terrain.cpp`, `jolt_characters.cpp`, `jolt_queries.cpp` |

**Wie es arbeitet:** Die Welt ist die Quelle der Wahrheit (`RigidBody`, `Collider`, `Transform`);
die Physik-Welt gleicht sich vor jedem Schritt ab, legt Körper in der Reihenfolge der Kennungen an
(bitgleich mit 1 wie mit 16 Threads) und schreibt danach Lage und Geschwindigkeit zurück. Formen
des Terrains entstehen in Jobs aus den Netzen der Chunks der Stufe 0 im Radius um Körper, Figuren
und Beobachter; ein Körper ohne Form unter sich bleibt eingefroren.

**Abhängigkeiten:** `math`, `reflect`, `jobs`, `world`. Jolt nur im Adapter.

**Threading:** Läuft im Hauptthread nach den Systemen der festen Phase; Jolt verteilt seine Arbeit
selbst auf das Job-System. Formen des Terrains entstehen im Hintergrund, mit
`wait_for_terrain` als Arbeit am Bild. Ereignisse kommen nach dem Schritt im Hauptthread über den `EventBus`.

**Fallstricke**

- Jolt muss mit demselben Befehlssatz und unter Linux mit demselben Compiler gebaut sein wie die Engine, sonst ist
  `DVec3` auf beiden Seiten verschieden ([ADR 0067](../adr/0067-x86-64-v3-baseline.md)). Das regelt der Overlay-Port.
- Keine Compounds, keine bewegten Eltern unbewegter Körper (TD-49); Kollision mit dem Terrain nur
  in Chunks der Stufe 0 im Radius (TD-50).
- Hat ein Elternteil auf einer Achse die Skalierung 0, behalten Körper und Figuren darunter ihre
  lokale Lage (einmal als Warnung im Log).
- `cmake/tsan.supp` unterdrückt nur Zusicherungen in Jolts Debug-Build.

**Tests:** `tests/physics/` (28 Testfälle, `[physics]`, auch unter ThreadSanitizer).

## Verlauf

Was bis R6 dazukam, aus der früheren Modultabelle der Architektur (Status: vorhanden, ab R4.2).

- Physik (R4.2, PHYS-01, PHYS-02, PHYS-04): Jolt in doppelter Genauigkeit hinter `PhysicsWorld` (nur die interne Partition `ngine.physics:jolt` und die Dateien `jolt_world.cpp`, `jolt_characters.cpp`, `jolt_terrain.cpp`, `jolt_queries.cpp` kennen Jolt, seit R5.1), Komponenten `RigidBody` und `Collider` (Kugel, Quader, Kapsel, konvexe Hülle, Dreiecksnetz über eine `ShapeSource`) in der Reflection, feste Ebenen mit `layers_collide()`; Abgleich mit der Welt vor jedem Schritt und Rückschrieb in `Transform` und `RigidBody`, Schritt als Stufe der festen Simulation (`add_to()`), Jolts Jobs auf `ngine.jobs`; Abfragen `raycast()`, `raycast_all()`, `shape_cast()`, `overlap()` mit `QueryFilter`; Ereignisse `ContactBegan`, `ContactEnded`, `TriggerEntered`, `TriggerLeft` sortiert über den `EventBus`; `checksum()` für Tests ([ADR 0045](../adr/0045-physics-jolt-double-precision.md)).
- Seit R4.3 (VOX-08, PHYS-03) Kollision des Terrains aus den Netzen der Chunks der Stufe 0 um Anker, gebaut in Jobs, mit Einfrieren ohne Form (`PhysicsSettings::terrain_radius`, `wait_for_terrain`, `is_frozen()`, `terrain_shapes()`), Material pro Dreieck mit Reibung aus der Tabelle (`set_terrain_materials()`, `RayHit::material`), Spielfiguren über `CharacterController` und `CharacterMotion` (Jolts `CharacterVirtual` nur im Adapter) mit den Ereignissen `CharacterLanded` und `CharacterStep` ([ADR 0046](../adr/0046-terrain-collision-character-virtual.md)).
- Seit R5.3 Modus für Clients (`PhysicsSettings::remote`: nur Figuren mit `Predicted` bewegen sich, alles andere folgt kinematisch seinem Transform) und eine Figur einzeln lesen, setzen und rechnen (`CharacterSnapshot`, `character_snapshot()`, `set_character()`, `step_character()` ohne Ereignisse, [ADR 0053](../adr/0053-commands-prediction-reconciliation.md)).
- Seit R6.5 Stämme der Pflanzen als Kapseln in den Formen der Stufe 0 (Verbund aus Netz und Kapseln, `TerrainChunkShape::trunks`, [ADR 0060](../adr/0060-vegetation-deterministic-distribution.md)).
