# ngine.edit

**Aufgabe:** Logik des Editors ohne UI und ohne GPU ([ADR 0030](../adr/0030-undo-commands-reflected-values.md)):
Dokument mit stabilen Kennungen, Verlauf mit umkehrbaren Befehlen auf reflektierten Werten,
Auswahl, Szenenbaum, Inspector, Gizmos ([ADR 0031](../adr/0031-gizmos-own-math-ui-draw-list.md)),
Prefabs und Voxel-Werkzeuge. Alles ist ohne Fenster testbar; `ngine.editor_ui` und
`apps/editor` zeigen es nur an.

**Schnittstelle**

| Partition | Inhalt |
| --- | --- |
| `:document` | `SceneDocument` (Welt, stabile `EntityId`, Verlauf, Pfad, Spielen im Editor über einen binären Schnappschuss, [ADR 0032](../adr/0032-play-in-editor-binary-snapshot.md)), `Command`, `CommandStack`, `EntitySnapshot`; Ereignisse `EntityChanged`, `DirtyChanged`, `PlayStateChanged` |
| `:commands` | `FieldPath` und `resolve()`, Befehle `set_field()`, `rename()`, `reparent()` (Weltlage bleibt), `create_entity()`, `destroy_entity()`, `insert_entities()`, `add_component()`, `remove_component()`, `group()` |
| `:inspector` | `InspectorRow`, `inspect()`, `addable_components()`, `commit()` mit Klemmen auf den Bereich, Drehung in Grad |
| `:tree` | `build_tree()`, `display_name()`, `can_reparent()` |
| `:selection` | `Selection` (nicht im Verlauf), Ereignis `SelectionChanged` |
| `:gizmo` | `Gizmo` mit `ViewCamera`, `GizmoInput`, `GizmoSnap`, `GizmoShape` zum Zeichnen |
| `:prefabs` | `link_prefab()`, `unpack_prefab()`, `prefab_snapshot()` |
| `:terrain` | `TerrainBrushTool` mit `TerrainBrushSettings`, `terrain_edit()` als Befehl |

**Abhängigkeiten:** `math`, `reflect`, `world`; privat `serialize`.

**Threading:** ein Thread, der der Welt.

**Fallstricke**

- Befehle verweisen über `EntityId`, nicht über Kennungen der Welt; nur so überstehen sie Löschen
  und Wiederherstellen.
- Unter ein Elternteil mit einer Skalierung von 0 lässt sich nichts mit Weltlage umhängen
  (`reparent()` meldet einen Fehler); verschieben lässt sich ein Kind darunter auch nicht.
- Nachziehen geänderter Prefabs ändert die Welt außerhalb des Verlaufs (TD-33).

**Tests:** `tests/edit/` (40 Testfälle, `[edit]`).

## Verlauf

Was bis R6 dazukam, aus der früheren Modultabelle der Architektur (Status: vorhanden, ab R2.2).

- Editor-Logik ohne UI und GPU: `SceneDocument` mit stabilen Entity-Kennungen, Verlauf (`CommandStack`) und Datei, Befehle mit reflektierten Werten (`:commands`), Auswahl, Modelle für Szenenbaum und Inspector; Ereignisse über `events::EventBus` ([ADR 0030](../adr/0030-undo-commands-reflected-values.md)); Gizmos und `ViewCamera` (`:gizmo`, [ADR 0031](../adr/0031-gizmos-own-math-ui-draw-list.md)), Spielen über eine Sicherung im Dokument ([ADR 0032](../adr/0032-play-in-editor-binary-snapshot.md)), Einfügen von Teilbäumen (`insert_entities()`, R2.4), Prefabs verknüpfen, aufbrechen und einfügen (`:prefabs`, R2.5), Terrain-Pinsel mit Befehlen über Deltas, ein Strich ein Schritt im Verlauf (`:terrain`: `TerrainBrushTool`, `terrain_edit()`, R3.4).
