# ngine.terrain

**Aufgabe:** Voxel-Terrain in der Welt: die Komponente `Terrain` mit Streaming, Strahltest, Bearbeiten
und Deltas, dazu die Materialtabelle und die Vegetation. Chunks, Netze und Generator rechnet
[`ngine.voxel`](voxel.md), das weder Welt noch GPU kennt; dort steht auch der Ablauf im Detail. Bis R7.3
lag das Modul in `ngine.world` ([ADR 0064](../adr/0064-layers-and-module-cut.md)).

**Schnittstelle**

| Partition | Inhalt |
| --- | --- |
| `:component` | `Terrain` (Komponente, gespeichert wird nur die Beschreibung), `TerrainObserver`, `TerrainState` (transient), `update_terrains()` mit Streaming ([ADR 0038](../adr/0038-terrain-chunks-shared-geometry.md), [ADR 0041](../adr/0041-lod-octree-surface-nets-streaming.md)), `raycast_terrain()`, `edit_terrain()`, Deltas und Regionen-Dateien ([ADR 0042](../adr/0042-terrain-deltas-region-files.md)) |
| `:materials` | `TerrainMaterial` (Aussehen, Oberfläche für die Physik, Klang), Tabelle aus Datei |
| `:vegetation` | `Vegetation`, Pflanzenarten und Gras, Tabelle aus Datei ([ADR 0060](../adr/0060-vegetation-deterministic-distribution.md)) |

`terrain::register_types()` registriert alle Typen des Terrains und die der Welt. Das Modul exportiert
`ngine.world` und `ngine.voxel` mit.

**Wie es arbeitet**

- Die Szene speichert nur die Beschreibung (`Terrain`); Chunks, Netze und Pflanzen liegen zur Laufzeit in
  `TerrainState` und entstehen aus Beschreibung und Deltas neu.
- `update_terrains()` läuft einmal pro Bild im Hauptthread und verteilt Erzeugen und Meshen auf Jobs. Was
  geladen ist, folgt den Beobachtern (`TerrainObserver`) und der Sichtweite.
- `Terrain` und `TerrainObserver` bringen `Transform` mit (`require<Transform>()` in der Reflection).

**Abhängigkeiten:** `world`, `voxel`, `math`, `reflect`, `jobs`; privat `filesystem`, `serialize`.

**Threading:** Alle Funktionen gehören in den Thread der Welt. Jobs arbeiten nur auf den Daten eines
Terrains, während `update_terrains()` wartet oder im Hintergrund auf eigenen Kopien.

**Fallstricke**

- Terrain-Änderungen sind nicht neu zu erzeugen. `load_terrain_deltas()` überspringt beschädigte
  Regionen mit einem Fehler im Log und scheitert nur, wenn eine Datei nicht zu lesen ist; dann lädt
  auch die Szene nicht. `save_terrain_deltas()` überschreibt oder löscht nie eine Datei, die es nicht
  lesen kann, sondern benennt sie in `.damaged` um. Lässt sich der Ordner nicht auflisten, scheitert
  das Speichern, denn alte Regionen kämen beim Laden zurück.
- Ein Terrain nutzt nur die Position seiner Entity; Drehung und Skalierung wirken nicht.

**Tests:** `tests/terrain/` (11 Testfälle, `[terrain]`, auch unter ThreadSanitizer).

## Verlauf

- Seit R3.1 Terrain als Komponente: Beschreibung `Terrain` in der Szene, Laufzeitdaten in der transienten
  `TerrainState`, `update_terrains()` erzeugt und meshet in Jobs.
- Seit R3.2 Form `Procedural` mit Startwert, `generator_desc()`.
- Seit R3.3 endlose Terrains mit `streaming`, `view_distance` und `detail`, Beobachter über die Komponente `TerrainObserver` und `TerrainUpdate`.
- Seit R3.4 Deltas in `TerrainData`, `edit_terrain()`, `raycast_terrain()`, `restore_terrain()`, `terrain_deltas()`/`set_terrain_deltas()` und Regionen-Dateien neben der Szene über `Terrain::deltas`, `save_terrain_deltas()`, `load_terrain_deltas()`.
- Seit R4.3 die Materialtabelle des Terrains (`:materials`: `TerrainMaterials`, `standard_terrain_materials()`, Lesen und Schreiben als JSON über die Reflection).
- Seit R6.5 Vegetation (`:vegetation`: Komponente `Vegetation`, `VegetationTable` mit `VegetationKind` und `GrassDesc`, `standard_vegetation()`, `plant_rules()`, `plant_desc()`, Lesen und Schreiben als JSON; Pflanzen je Chunk in `TerrainData::plants` mit `PlantSource`, Tabelle über `TerrainUpdate::vegetation`, [ADR 0060](../adr/0060-vegetation-deterministic-distribution.md)).
- Nach R7.3 aus `ngine.world` herausgelöst; aus `world::Terrain` wurde `terrain::Terrain`.
