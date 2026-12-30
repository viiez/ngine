# ngine.voxel

**Aufgabe:** Glattes Voxel-Terrain ohne GPU und ohne Welt ([ADR 0005](../adr/0005-smooth-voxel-terrain.md)):
Dichtefeld in Chunks, Netze mit Surface Nets ([ADR 0021](../adr/0021-surface-nets-8bit-density.md)),
prozeduraler Generator, LOD-Baum mit Streaming, Pinsel, Deltas mit Regionen-Dateien und die
Verteilung der Vegetation. Der Server hält und bearbeitet Terrain damit; `ngine.terrain` macht daraus
eine Komponente, `ngine.render` zeichnet sie.

**Schnittstelle**

| Partition | Inhalt |
| --- | --- |
| `:grid` | `Sample` (Abstand in 8 Bit, 1/32 Voxel je Schritt, positiv innen, und `Material`, 0 ist Luft), `Grid`, `Box`, `fill()` |
| `:chunk` | `ChunkCoord` mit Stufe, `Chunk` (32³ Samples, einheitliche Chunks halten einen Wert), `ChunkStore`, `gather()` mit Randschicht der Nachbarn |
| `:mesh`, `:meshing` | `Vertex` (32 Bytes), `Mesh`, `Mesher`; `mesh_chunk()`, `mesh_chunks()` parallel |
| `:generator`, `:noise` | `Generator` (reine Funktion aus Startwert und Lage, [ADR 0039](../adr/0039-deterministic-noise-rule-generator.md)), `GeneratorDesc`, Simplex-Rauschen, `fbm()`, `ridged()`, `checksum()` |
| `:lod`, `:streaming` | `LodDesc`, `select_lod()`, `LodLayout`, `LodMesher`, `Streamer` mit `StreamDesc` ([ADR 0041](../adr/0041-lod-octree-surface-nets-streaming.md)) |
| `:edit` | `Brush` (Abtragen, Auftragen, Glätten), `apply()`, `raycast()` |
| `:delta` | `ChunkDelta` (lauflängenkodiert), `TerrainDeltas`, Index für grobe Stufen (TD-41), Regionen-Dateien `.ndelta` ([ADR 0042](../adr/0042-terrain-deltas-region-files.md)) |
| `:vegetation` | `PlantRule`, `PlantDesc`, `place_plants()` je Chunk, bitgleich ([ADR 0060](../adr/0060-vegetation-deterministic-distribution.md)) |

**Maße:** ein Voxel 0,5 m, ein Chunk 32³ Samples (16 m); Chunk-Koordinaten `i32`,
Sample-Koordinaten `i64`, Lage in Metern als `DVec3`.

**Abhängigkeiten:** `math`, `meshlet`, `jobs`.

**Threading:** `ChunkStore` und `Streamer` gehören einem Thread. Jobs erzeugen und meshen in
eigene Chunks bzw. mit eigenem `Mesher`; der Generator braucht als reine Funktion keine Sperre.
Die Jobs des Streamers laufen im Hintergrund ([ADR 0066](../adr/0066-background-jobs.md)), mit
`wait` als Arbeit am Bild; das Meshing reiht sich nach rund 2 ms neu ein.
Der Streamer tauscht Chunks und Netze erst, wenn alle Netze einer Auswahl fertig sind, damit kein
Frame Risse zeigt.

**Fallstricke**

- Generator, Rauschen und Vegetation sind bitgleich auf allen Plattformen: nur `f64` mit
  Grundrechenarten und `sqrt`, keine anderen Funktionen aus `<cmath>`, keine FMA (die ganze Engine
  baut mit `-ffp-contract=off`, [ADR 0067](../adr/0067-x86-64-v3-baseline.md)). Ändert sich ein
  Ergebnis absichtlich, ändert sich die Prüfsumme in `tests/voxel/generator_tests.cpp` mit.
- Wasser soll in den Daten eines Samples Platz finden; das legt R7.7 fest (Plan von R7).

**Tests:** `tests/voxel/` (49 Testfälle, `[voxel]`, auch unter ThreadSanitizer), mit Prüfsummen.

## Im Detail

### Voxel-Terrain

`ngine.voxel` hält das Terrain als Dichtefeld und erzeugt daraus Netze
([ADR 0005](../adr/0005-smooth-voxel-terrain.md), [ADR 0021](../adr/0021-surface-nets-8bit-density.md),
[ADR 0038](../adr/0038-terrain-chunks-shared-geometry.md)). Es kennt weder GPU noch Welt, damit der
Server Terrain halten und bearbeiten kann. `ngine.terrain` macht daraus eine Komponente,
`ngine.render` zeichnet sie.

```mermaid
flowchart LR
    terrain["terrain::Terrain<br/>Beschreibung (Szene)"] --> update["update_terrains()"]
    gen["Generator<br/>Rauschen und Regeln, Startwert"] -->|"generate_chunks()<br/>Jobs"| store
    update --> gen
    store["ChunkStore<br/>Chunks mit 32³ Samples"]
    brush["apply(Brush)<br/>Abtragen, Auftragen, Glätten"] --> store
    store -->|"take_changes()"| update
    update -->|"mesh_chunks()<br/>Jobs: gather() + build_chunk()"| meshes["TerrainData::meshes<br/>Netz und Version pro Chunk"]
    store --> ray["raycast()<br/>Maus, Werkzeuge"]
    meshes --> gpu["render::TerrainMeshes<br/>Bereiche im GeometryBuffer"]
    gpu --> pass["Terrain-Pass<br/>triplanar, PBR, Schatten, ID-Puffer"]
    mats["TerrainMaterial-Tabelle<br/>Texturen über ResourceManager"] --> pass
```

- Ein `Sample` speichert den Abstand zur Oberfläche in 8 Bit (positiv innen, 1/32 Voxel pro
  Schritt) und ein Material (0 ist Luft). Ein Voxel misst 0,5 m.
- Ein `Chunk` besitzt 32³ Samples (16 m); Chunk-Koordinaten sind `i32`, Sample-Koordinaten `i64`,
  die Lage in Metern kommt als `DVec3` aus `chunk_position()`. Leere und volle Chunks halten nur
  einen Wert (`compact()`), Samples außerhalb aller Chunks haben den Wert `outside` des Stores.
- Nahtlos: `gather()` kopiert einen Chunk mit einer Randschicht von je 2 Samples aus den Nachbarn
  in ein Gitter mit 36³ Samples. `Mesher::build_chunk()` legt Eckpunkte in allen Zellen ab, die
  Vierecke berühren, erzeugt Vierecke aber nur für Kanten, die an eigenen Samples beginnen. So
  entsteht jedes Viereck genau einmal, Eckpunkte an der Grenze liegen in beiden Chunks gleich.
- Der Store merkt sich, welche Chunks ein geändertes Sample lesen, auch solche, die es noch nicht
  gibt; am Rand des Terrains entstehen so die Netze, die das Terrain wie einen Block schließen.
- `mesh_chunks()` meshet über `parallel_for`, je Job ein eigener `Mesher` mit eigenem Gitter. Das
  Terrain nutzt nur die Position der Entity; Drehung und Skalierung wirken nicht.
- Der `Generator` (R3.2, [ADR 0039](../adr/0039-deterministic-noise-rule-generator.md)) füllt Chunks
  aus Regeln: Höhe aus verzerrten Hügeln und Felsrücken mit Terrassen, Überhänge aus 3D-Rauschen an
  steilen Stellen, Tunnel und Kavernen, Schichten Gras, Erde, Fels und Sand. Er rechnet nur mit
  exakt festgelegten Operationen in `f64` (ohne FMA), damit derselbe Startwert überall bitgleiche
  Chunks ergibt; ein Test prüft die Prüfsumme unter Linux und Windows. 3D-Werte liegen auf einem
  globalen Gitter mit Abstand 4 Samples und werden interpoliert.
- Materialien (R3.2, [ADR 0040](../adr/0040-terrain-materials-weights-triplanar.md)): Jeder Eckpunkt
  trägt acht Gewichte zu je 8 Bit für die Palette seines Netzes. Der Terrain-Shader liest jedes
  Material triplanar aus der Tabelle `GpuTerrainMaterial` und mischt nach den Gewichten.
- LOD und Streaming (R3.3, [ADR 0041](../adr/0041-lod-octree-surface-nets-streaming.md)): Ein
  endloses Terrain (`Terrain::streaming`) hält einen Baum von Chunks; ein Chunk der Stufe n deckt
  32·2ⁿ Voxel mit 32³ Samples ab. `select_lod()` wählt die Blätter um alle Beobachter (Entities mit
  `TerrainObserver` und `TerrainUpdate::observers`), 2:1 ausgeglichen. Der `Streamer` erzeugt
  fehlende Chunks und ihre Netze im Job-System und übernimmt eine Auswahl erst, wenn alle da sind;
  der `LodMesher` schließt die Grenzen zwischen Stufen mit Nahtpolygonen. Terrains fester Größe nutzen
  weiter `mesh_chunks()`. Ob das Terrain mitkommt, sagt `StreamStats::lag` (R7.2): der größte Abstand
  eines Beobachters zu der Stelle, für die die gezeigte Auswahl gilt, in Voxeln. `idle()` taugt dafür
  nicht: Wer sich bewegt, löst alle `reselect_distance` eine neue Auswahl aus.

```mermaid
sequenceDiagram
    participant W as update_terrains()
    participant S as Streamer
    participant J as Job-System
    participant C as ChunkStore
    W->>S: update(Beobachter in Voxeln), einmal pro Frame
    S->>J: select_lod()
    S->>J: Generator::fill() nach Abstand (höchstens max_generating)
    J-->>S: fertige Chunks (eigene Kopien)
    S->>J: planen: neue Blätter, geänderte Nachbarschaften
    S->>J: LodMesher über ChunkMap (Stufe 0 aus dem Spiegel)
    J-->>S: Netze
    S->>C: Übernahme: Chunks tauschen, alte Blätter weg
    S-->>W: StreamChanges (Netze, entfernte Blätter)
```

- Laufzeitdaten (Chunks, Netze) liegen in der transienten Komponente `TerrainState` und werden
  nicht gespeichert; nach dem Laden entsteht das Terrain neu aus der Beschreibung und seinen
  Deltas.
- Deltas (R3.4, [ADR 0042](../adr/0042-terrain-deltas-region-files.md)): Pinsel ändern Samples der
  Stufe 0. `TerrainDeltas` hält pro Chunk der Stufe 0 die Abweichung von der Grundwelt als
  unveränderliches `ChunkDelta` (Lauflängen mit Varints). Jobs bekommen eine Momentaufnahme der
  Tabelle, der Hauptthread kopiert beim Schreiben. Beim Erzeugen rechnet `apply_deltas()` sie in
  jede Stufe ein: grobe Chunks übernehmen geänderte Samples, die auf ihrem Raster liegen. Nach
  einem Pinsel erzeugt der `Streamer` betroffene grobe Blätter neu (`invalidate()`), Chunks, die
  gerade erzeugt werden, gelten bei der Übernahme als veraltet und werden nachgebaut.
- Gespeichert werden nur die Deltas, als Regionen-Dateien (16³ Chunks je Datei) im Ordner
  `<Szene>.terrain` neben der Szene; `Terrain::deltas` nennt den Ordner. Im Editor sind Pinsel
  Befehle mit den Deltas vorher und nachher; Spielen, Löschen und Undo behalten sie über die
  Sicherung im Dokument.

```mermaid
flowchart LR
    brush["Pinsel<br/>edit_terrain()"] --> deltas["TerrainDeltas<br/>(Stufe 0)"]
    deltas -->|"Momentaufnahme"| jobs["Jobs: fill() + apply_deltas()<br/>jede Stufe"]
    deltas -->|"Speichern"| files["welt.terrain/<br/>r.x.y.z.ndelta"]
    files -->|"Laden"| deltas
    brush -->|"invalidate()"| stream["Streamer: grobe<br/>Blätter neu"]
    deltas -->|"DeltaChange"| undo["Befehl im Verlauf<br/>(Editor)"]
```

## Verlauf

Was bis R6 dazukam, aus der früheren Modultabelle der Architektur (Status: vorhanden, ab D1).

- Voxel-Terrain ohne GPU (Vektoren aus `ngine.math`): Dichtefeld (`Grid`, 8-Bit-Dichte und Material), Surface Nets (`Mesher`), Pinsel und Strahltest ([ADR 0021](../adr/0021-surface-nets-8bit-density.md)).
- Seit R3.1 Chunks (`:chunk`: `ChunkCoord`, `Chunk` mit einheitlichem Wert, `ChunkStore` mit Vormerkung geänderter Chunks, `gather()` mit Randschicht), nahtloses Meshing einzelner Chunks (`Mesher::build_chunk()`) und Meshing und Füllen über `ngine.jobs` (`:meshing`), Pinsel und Strahltest auf dem `ChunkStore` ([ADR 0038](../adr/0038-terrain-chunks-shared-geometry.md)).
- Seit R3.2 deterministisches Rauschen (`:noise`: Simplex 2D/3D, fBm, Ridged) und der Generator aus Regeln (`:generator`: `Generator`, `generate_chunks()` in Jobs, `checksum()`), Gewichte der Materialien je Eckpunkt mit Palette pro Netz ([ADR 0039](../adr/0039-deterministic-noise-rule-generator.md), [ADR 0040](../adr/0040-terrain-materials-weights-triplanar.md)).
- Seit R3.3 LOD (`:lod`: `LodLayout`, `select_lod()`, `LodMesher` und `mesh_leaves()` über Stufengrenzen) und Streaming (`:streaming`: `Streamer` mit Jobs, Budget und Übernahme in einem Schritt, [ADR 0041](../adr/0041-lod-octree-surface-nets-streaming.md)).
- Seit R3.4 Deltas gegenüber der Grundwelt (`:delta`: `ChunkDelta`, `TerrainDeltas` mit Momentaufnahmen, `apply_deltas()` für alle Stufen, Regionen-Dateien), Pinsel Ebnen und Bemalen, Strahltest über das `LodLayout` ([ADR 0042](../adr/0042-terrain-deltas-region-files.md)).
- Seit R5.4 der Index der groben Stufen (`CoarseDeltas`, mit der Tabelle als `DeltaState` geteilt, TD-41, [ADR 0054](../adr/0054-terrain-deltas-over-network.md)).
- Seit R6.5 die Verteilung der Pflanzen (`:vegetation`: `PlantRule`, `PlantDesc`, `Plant`, `place_plants()` aus den Samples eines Chunks und seiner Nachbarn, `checksum()`, [ADR 0060](../adr/0060-vegetation-deterministic-distribution.md)).
