# ngine.render

**Aufgabe:** Zeichnet die Welt über die RHI: Render-Graph mit automatischen Barrieren, GPU-getriebenes
Zeichnen mit Meshlets, Licht und Schatten, Himmel, Vegetation, Raytracing und globale Beleuchtung,
Partikel, Nachbearbeitung und Hochskalieren. Kennt nie Vulkan, nur `ngine.rhi`
([ADR 0026](../adr/0026-render-graph-bindless.md), [ADR 0043](../adr/0043-gpu-driven-meshlets.md)).

**Schnittstelle** (24 exportierte Partitionen, eine interne)

| Bereich | Partitionen und wichtigste Typen |
| --- | --- |
| Rahmen | `:graph` (`RenderGraph`, `PassBuilder`, `PassContext`, `Plan` mit Barrieren und Lebensdauern), `:pool` (`TexturePool` für transiente Texturen), `:profiler` (`GpuProfiler`, Zeiten je Pass) |
| Renderer | `:renderer` (`Renderer` mit `add_passes()`, `apply_settings()`, `reload_shaders()`, `request_pick()`, `stats()`; `Lighting`, `GpuFrame`, `RenderStats`, `GpuModel`), `:settings` (`RenderSettings`, Qualitätsstufen) |
| Komponenten | `:components` (`Camera`, `PostProcess`, `MeshRenderer`, `DirectionalLight`, `PointLight`, `SpotLight`, `ParticleEmitter`, `Decal`; in der Reflection registriert) |
| Daten auf der GPU | `:geometry` (`RangeAllocator`, `GeometryBuffer`), `:meshes` (`MeshStore`), `:materials` (`MaterialStore`), `:instances` (`InstanceTable`), `:culling` (`GpuMeshlet`, `GpuInstance`, `GpuView`), `:terrain` (`TerrainMeshes`) |
| Licht | `:lights` (`LightList`, `GpuLight`), `:shadows` (Kaskaden), `:local_shadows` (Schatten-Atlas), `:clusters` (Froxel-Gitter) |
| Welt | `:sky` (`TimeOfDay`, `Atmosphere`), `:vegetation` (`Wind`, `PlantModel`), `:impostors`, `:raytracing` (`RayTable`, `ProbeCascade`), `:effects` (`ParticleAllocator`, `GpuDecal`, `IesProfile`) |
| Bild | `:post` (`DynamicResolution`), `:debug_draw` (`DebugDraw`) |

`:renderer_detail` ist intern (1 590 Zeilen): `RendererCore` mit allen Pipelines, Puffern und
Push-Constant-Structs, die die Passes in `*_pass.cpp` teilen.

**Abhängigkeiten:** `core`, `math`, `rhi`, `reflect`, `world` (Kamera und Komponenten), `asset`
(Modelle), `meshlet`, `animation` (Skinning); privat `profile`, `shaders`, `filesystem`.

**Threading:** Wie die RHI nur ein Thread zugleich, in der Regel der Hauptthread nach
`Schedule::run()`. Einzige Ausnahme: Impostors werden als Job im `JobSystem` der Ressourcen gebacken
(`impostor_pass.cpp`), ohne `JobSystem` sofort.

**Fallstricke**

- Der Renderer ist mit 64 Dateien und rund einem Fünftel des Codes das größte Modul;
  `renderer_detail.cppm` und `renderer.cpp` sind die größten Dateien der Engine (siehe
  [Landkarte](README.md)). Neue Passes gehören in eine eigene `*_pass.cpp`, nicht in `renderer.cpp`.
- Die Stufe Hoch hält das Budget von 8 ms auf dem Spielplatz nicht (TD-102); offen sind außerdem
  TD-95, TD-98 und TD-101. Alle vier kommen in R7.6.
- Jede optionale Stufe (Mesh Shader, Raytracing) hat einen Rückfallpfad; Tests mit
  `disabled_features`, die Sandbox mit `--baseline`.
- Materialien gehen erst nach dem Sammeln der Instanzen auf die GPU (`MaterialStore::flush()` in
  `Renderer::add_passes()`): Eine neue Tabelle der Vegetation legt ihre Materialien beim Sammeln an.
  Wer beim Sammeln Daten anlegt, die Draws desselben Frames lesen, lädt sie danach hoch; Speicher von
  VMA ist nicht genullt, der Fehler zeigt sich oft erst in wiederverwendetem Speicher (R7.2).
- Die TLAS wird in jedem Bild mit Raytracing gebaut, auch ohne Instanzen (dann mit einem leeren
  Platz): Probes, Schatten und Verdeckung verfolgen sie immer, und die ersten Bilder einer Szene haben
  noch keine Netze, weil das Terrain noch lädt (R7.2).
- Shader liegen in `ngine::shaders` (Slang), Push Constants höchstens 128 Bytes und gleich aufgebaut
  wie das Struct in `renderer_detail.cppm`.

**Tests:** `tests/render/` (168 Testfälle, davon 50 mit `[gpu]`; ohne Vulkan-Treiber übersprungen, in
der CI über lavapipe).

## Im Detail

### Geometrie und Puffer

Pipelines haben keine Vertex-Attribute. Der Vertex-Shader liest seine Eckpunkte selbst über die
Geräteadresse eines `Buffer` (Vertex Pulling, [ADR 0022](../adr/0022-vertex-pulling-bda.md)); die
Adresse und kleine Daten pro Draw kommen über Push Constants (128 Bytes pro Pipeline). Indizes
bleiben ein gebundener Indexpuffer mit 32 Bit.

```mermaid
flowchart LR
    cpu["CPU: Netz<br/>voxel::Mesh"] -->|"upload()"| staging["Staging-Ring"]
    staging -->|"Kopie vor der<br/>nächsten Abgabe"| vb["Buffer (Gpu)<br/>Eckpunkte"]
    staging --> ib["Buffer (Gpu)<br/>Indizes"]
    vb -->|"device_address()"| push["Push Constants<br/>Matrix, Licht, Adresse"]
    push --> vs["Vertex-Shader<br/>vertices[SV_VertexID]"]
    ib -->|"bind_index_buffer"| vs
```

Seit R3.1 haben Netze keine eigenen Puffer mehr (TD-23, [ADR 0038](../adr/0038-terrain-chunks-shared-geometry.md)):
Der `GeometryBuffer` des Renderers hält Blöcke zu 32 MiB (Storage und Index), ein `RangeAllocator`
pro Block vergibt Bereiche nach first fit und verschmilzt freie Nachbarn. Modelle (`MeshStore`) und
Terrain-Chunks (`TerrainMeshes`) bekommen je einen Bereich für Eckpunkte und einen für Indizes; ein
Draw nutzt die Geräteadresse des Bereichs und `first_index` im Indexpuffer des Blocks. Freigegebene
Bereiche werden erst `frames_in_flight + 2` Frames später wieder vergeben, damit weder ein Frame im
Flug noch eine Kopie auf der Transfer-Queue sie noch liest (`upload_async()` mit Offset). Seit R3.3
lädt `TerrainMeshes` neue Fassungen höchstens `upload_budget` Bytes pro Frame (8 MiB, mindestens ein
Netz) vorab in eigene Bereiche und tauscht die Draws eines Terrains erst, wenn alle da sind; so
bleibt die Übernahme des Streamings auch über mehrere Frames ohne Risse.

Statische Geometrie liegt im GPU-Speicher (`MemoryUsage::Gpu`) und wird über `Device::upload()`
gefüllt: Die Daten landen in einem Staging-Ring, die Kopien in einem eigenen Command Buffer, der vor
der nächsten Abgabe auf derselben Queue läuft. Barrieren davor und danach sorgen dafür, dass frühere
Frames mit dem Puffer fertig sind und spätere die neuen Daten sehen; die CPU wartet nie.
`MemoryUsage::CpuWrite` bleibt für Daten, die die CPU jeden Frame schreibt; davon hält man einen
Puffer pro Frame im Flug (`Frame::index`).

### Render-Graph, Barrieren und Bindless

Die RHI setzt keine Barrieren von selbst und merkt sich keine Zustände. Wer aufzeichnet, beschreibt
Übergänge mit `ResourceState` vorher und nachher; das Vulkan-Backend übersetzt sie in Stufen,
Zugriffe und Layouts ([ADR 0026](../adr/0026-render-graph-bindless.md)). Im Renderer übernimmt das der
Render-Graph:

```mermaid
flowchart LR
    decl["Frame deklariert<br/>import_texture, create_texture,<br/>add_pass(setup, execute)"] --> compile["compile()<br/>ohne GPU"]
    compile --> plan["Plan<br/>Passes, Barrieren,<br/>Lebensdauer, Verwendungen"]
    plan --> exec["execute()<br/>Barrieren und Passes<br/>in die CommandList"]
    pool["TexturePool<br/>transiente Texturen"] --> exec
```

- `compile()` verwirft Passes ohne Abnehmer (nur Schreiben auf Ressourcen, die niemand braucht),
  setzt vor jedem Pass die nötigen Barrieren (Zustandswechsel und jedes Schreiben nach einem
  Schreiben) und am Ende die Endzustände importierter Ressourcen, z. B. `Present` für den
  Backbuffer.
- Transiente Texturen beschreibt man nur mit Größe und Format; die Verwendungen folgen aus den
  Zuständen. Der `TexturePool` gibt dieselbe Textur im nächsten Frame wieder aus.
- Shader erreichen Texturen und Sampler über einen bindlosen Descriptor-Satz (`bindless.slang`):
  Satz 0 mit Texturen zum Lesen, Samplern und Storage-Texturen. Die Indizes vergibt die RHI beim
  Erzeugen (`sampled_index()`, `storage_index()`, `Sampler::index()`).

### Welt zeichnen: Kamera, Meshes, Materialien

Der `Renderer` zeichnet, was in der Welt steht (REND-07, REND-08, REND-11). Gezeichnet wird von der
ersten aktiven `Camera` aus, mit umgekehrter Tiefe und unendlich fernem Horizont
(`perspective_reverse_z()`, Tiefentest „größer“). Jede Entity mit `MeshRenderer` und
`WorldTransform` wird ein Draw pro Teilnetz; ihre Matrix entsteht relativ zur Kamera in 64 Bit
([ADR 0012](../adr/0012-64bit-world-coordinates.md)).

```mermaid
flowchart LR
    gltf["glTF-Datei + .meta"] -->|"ResourceManager::load&lt;GpuModel&gt;(id)<br/>im Hintergrund: load_gltf(), mip_chain()"| model["asset::Model<br/>CPU-Daten"]
    model -->|"update(): upload_model()<br/>upload_async()"| stores["GpuModel<br/>in MeshStore, MaterialStore"]
    model -->|"spawn_model()"| world["Welt<br/>Transform, MeshRenderer (AssetRef)"]
    world --> renderer["Renderer::add_passes()"]
    stores -->|"Handle, wenn Upload fertig"| renderer
    renderer --> fwd["Pass Vorwärts<br/>PBR in HDR (RGBA16Float) + Tiefe"]
    fwd --> tone["Pass Tone Mapping<br/>PBR Neutral in das Ziel"]
```

- Seit R2.4 verweisen `MeshRenderer` über `AssetRef` auf ein Modell und einen Teil davon. Der
  Renderer fragt den Ressourcen-Manager (`set_resources()`) nach dem `GpuModel`, hält es über ein
  Handle und lässt es los, wenn es zwei Frames nicht gezeichnet wurde. Ein Modell, das noch lädt
  oder dessen Uploads noch laufen, zählt als `stats().waiting` und wird nicht gezeichnet.
  Programme, die Modelle selbst erzeugen (Standardszene), melden sie mit `ResourceManager::add()`
  unter einer festen Kennung (`generated_id()`) an ([ADR 0033](../adr/0033-asset-ids-meta-resource-manager.md)).
- Push Constants eines Draws: Modellmatrix in drei Zeilen, die Adressen der Eckpunkte, der
  Frame-Daten (Kamera, Sonne, Himmel- und Bodenfarbe; ein Puffer pro Frame im Flug) und des
  Materialfelds sowie der Index des Materials. Texturen und Sampler stehen als bindlose Indizes im
  Material ([ADR 0027](../adr/0027-gltf-assets-material-store.md)).
- Umgebungslicht aus Himmel- und Bodenfarbe (`Renderer::lighting`), diffus entlang der Normale und
  glänzend entlang der Spiegelung; bildbasiertes Licht kommt mit dem Himmel in R3. Sonne und
  weitere Lichter siehe unten.
- Undurchsichtige Materialien zuerst, Alpha-Maske über `discard`, durchsichtige danach ohne
  Sortierung (TD-20). Vier Pipelines: mit und ohne Überblenden, mit und ohne Rückseiten.
- GPU-Zonen: Der `GpuProfiler` schreibt vor und nach jedem Pass des Graphs einen Zeitstempel; die
  Werte kommen über `Frame::timestamps`, wenn der Platz unter den Frames im Flug wieder dran ist,
  und gehen über `ngine.profile` an Tracy.

### Licht, Schatten und Debug-Zeichnen

Lichter sind Komponenten (REND-09, [ADR 0028](../adr/0028-lights-cascaded-shadows.md)) und leuchten
entlang der lokalen -z-Achse. `collect_lights()` macht daraus pro Frame die Sonne (erstes aktives
`DirectionalLight`) und eine Liste aller übrigen Lichter, kamerarelativ in einem Puffer pro Frame
im Flug. Vor dem Vorwärts-Pass zeichnen vier Pässe die Schattenkarten der Sonne.

```mermaid
flowchart LR
    world["Welt"] -->|"collect_lights()"| list["Sonne + Lichtliste"]
    world -->|"fit_cascades()"| cascades["4 Kaskaden<br/>Kugel, auf Texel eingerastet"]
    cascades --> shadow["Pässe Schatten<br/>nur Tiefe, D32"]
    shadow --> fwd["Pass Vorwärts<br/>PCF über Gather, Lichtliste,<br/>Debug-Linien"]
    list --> fwd
    debug["DebugDraw<br/>Linien in 64 Bit"] -->|"prepare_lines()"| fwd
```

- `fit_cascades()` (`:shadows`) ist reine Rechnung: Aufteilung des Stumpfs, kleinste Kugel um
  jeden Ausschnitt, Einrasten des Mittelpunkts in 64 Bit, Matrix von kamerarelativen
  Weltkoordinaten in den Raum der Schattenkarte. Werfer prüft `Cascade::may_cast()` über
  Hüllkugeln; durchsichtige Materialien werfen keine Schatten.
- Der Vorwärts-Pass wählt die Kaskade nach der Entfernung entlang der Blickrichtung, filtert mit
  PCF und geht am Ende jeder Kaskade weich in die nächste über. `Renderer::show_cascades` färbt
  die Kaskaden zur Prüfung ein. `ShadowSettings` steuert Entfernung, Auflösung und Versatz.
- `DebugDraw` (`Renderer::debug()`, REND-15) sammelt Linien, Quader, Kugeln und Achsenkreuze für
  einen Frame. Der Renderer schneidet sie an der nahen Ebene ab und zeichnet sie im Vorwärts-Pass
  mit Tiefentest; der Vertex-Shader zieht jede Linie zu einem Rechteck fester Pixelbreite auf.
  Linien mit `on_top` (`top_lines()`, R4.6) zeichnet er danach ohne Tiefentest über allem, z. B.
  Skelette in einer Figur.
  Texte in der Welt (`DebugDraw::text()`, R2.3) zeichnet der Renderer nicht, weil die Engine keine
  Schrift hat: Die Anwendung liest `texts()` vor `add_passes()` und zeichnet sie mit ihrer UI (der
  Editor über die Zeichenliste von ImGui); `add_passes()` leert beide Listen.
- Die Szenen-Shader teilen ihre Datenstrukturen über `scene.slang` (Eckpunkt, Material, Licht,
  Frame, Push Constants).

### GPU-getriebenes Zeichnen

Seit R3.5 zeichnet der Renderer jedes Netz als Instanz aus Meshlets
([ADR 0043](../adr/0043-gpu-driven-meshlets.md)). Die CPU sammelt nur Instanzen (Teilnetze der
MeshRenderer, Chunks der Terrains) und ordnet ihre Meshlets in Gruppen zu 32; welche Meshlets
gezeichnet werden, entscheidet die GPU.

```mermaid
flowchart LR
    cpu["CPU: Instanzen,<br/>Gruppen, Sichten"] --> clear["Zähler leeren"]
    clear --> cull1["Prüfen Phase 1<br/>Stumpf, Kegel,<br/>Hi-Z des letzten Frames"]
    cull1 --> shadow["Schatten<br/>(4 Kaskaden)"]
    shadow --> fwd1["Vorwärts Phase 1"]
    fwd1 --> hiz["Hi-Z aus der Tiefe"]
    hiz --> cull2["Prüfen Phase 2<br/>gegen das neue Hi-Z"]
    cull2 --> fwd2["Vorwärts Phase 2<br/>+ Durchsichtiges sortiert"]
    fwd2 --> taa["TAA"]
    taa --> bloom["Bloom<br/>abwärts, aufwärts"]
    taa --> hist["Histogramm,<br/>Belichtung"]
    bloom --> tone["Tone Mapping<br/>+ LUT"]
    hist --> tone
```

- Mit Mesh Shadern prüft ein Task-Shader je Gruppe und startet je sichtbarem Meshlet einen
  Mesh-Shader; das Prüfen steckt im Draw selbst. Ohne die Stufe schreibt ein Compute-Shader je
  sichtbarem Meshlet einen indirekten Draw, gezeichnet mit `draw_indexed_indirect_count()` je
  Kategorie und Geometrieblock. Beide Pfade lesen dieselben Puffer und dieselben Shader-Funktionen.
- Kategorien: Terrain, undurchsichtig, maskiert, je einseitig und doppelseitig; jede hat ihre
  Pipelines für Vorwärts, Schatten und Auswahl. Durchsichtiges zeichnet die CPU sortiert.
- Zwei Hi-Z-Pyramiden wechseln sich ab. Phase 2 zeichnet nur, was Phase 1 als verdeckt verworfen
  hat und jetzt sichtbar ist; so fehlt nach schnellen Drehungen nichts.

### Bildaufbau (R6.2)

Nach dem Vorwärts-Pass baut eine Kette aus Compute-Passes das Bild
([ADR 0057](../adr/0057-taa-motion-vectors-post-chain.md)). Jeder Pass hat eine eigene GPU-Zone, das
Fenster „Rendering“ des Editors zeigt ihre Kosten.

- **Bewegungsvektoren:** Der Vorwärts-Pass schreibt neben HDR ein zweites Farbziel `RG16Float` mit
  der Verschiebung in UV vom letzten zum jetzigen Bild. Dafür trägt jede `GpuInstance` ihre Lage des
  letzten Bildes und die Adresse ihrer Eckpunkte des letzten Bildes (Skinning hält dafür einen Bereich
  mehr), der `GpuFrame` die Sicht des letzten Bildes ohne Jitter. Terrain bewegt sich nur mit der
  Kamera; der Himmel bekommt seine Bewegung im TAA aus den Matrizen.
- **Jitter:** Die Projektion verschiebt sich je Bild um einen Wert aus der Halton-Folge (2, 3) mit
  acht Phasen; Prüfen und Zeichnen sehen dieselbe Matrix. Ohne TAA gibt es keinen Jitter.
- **TAA:** Verlauf in zwei RGBA16F-Texturen im Wechsel, Bewegung von der nächsten Tiefe aus 3×3,
  Verlauf über Catmull-Rom gelesen und in YCoCg auf die Nachbarschaft begrenzt, 10 % neues Bild,
  Schärfen danach im Tone Mapping. Nach einem Schnitt, neuer Größe oder abgeschaltetem TAA beginnt
  der Verlauf neu.
- **Bloom:** Kette aus halber Auflösung abwärts (13 Taps, erste Stufe mit Karis-Mittel gegen
  Glühwürmchen) und aufwärts (Zelt), Stufen je Qualität, Mischung im Tone Mapping.
- **Belichtung:** Histogramm der Helligkeit in 256 Fächern (log2 von −10 bis +10), Mittel zwischen
  50 % und 95 %, Anpassung in der Log-Skala; der Wert bleibt auf der GPU und ist auf die Grenzen der
  Kamera begrenzt (`PostProcess::exposure_min`, `exposure_max`), damit die Nacht dunkel bleibt.
- **Farbkorrektur:** Kontrast, Sättigung, Temperatur, Tönung und Farbfilter der Kamera rechnet die
  CPU in eine 3D-LUT (32³), das Tone Mapping liest sie nach PBR Neutral. Ohne Änderung entfällt sie.

### Lichter im Dunkeln (R6.3)

Viele Lichter und Schatten von Spot- und Punktlichtern
([ADR 0058](../adr/0058-froxel-grid-shadow-atlas.md)). Die Rechnungen ohne GPU stehen in den
Partitionen `:clusters` (Zellen, Test Licht gegen Zelle, `assign_lights()` als Vorbild des Shaders)
und `:local_shadows` (Auswahl, Kacheln, Matrizen, Flackern), die Pässe in `lights_pass.cpp`.

```mermaid
flowchart LR
    world["Welt"] -->|"collect_lights(world, origin, Zeit)<br/>Flackern"| list["Lichtliste<br/>+ Bewerber für Schatten"]
    list -->|"select_shadow_lights()<br/>Budget, Vorrang"| tiles["Kacheln im Atlas<br/>GpuShadowView"]
    tiles --> cull["Prüfen<br/>ein Job je Kachel"]
    cull --> atlas["Pass Schatten (Lichter)<br/>Atlas D32, Scissor je Kachel"]
    list --> bins["Pass Lichter einsortieren<br/>Compute, Bitmaske je Zelle"]
    atlas --> fwd["Vorwärts<br/>Zelle des Pixels, PCF im Atlas"]
    bins --> fwd
```

- **Zellen:** `ClusterGrid` (Vorgabe 32 × 18 × 48, 0,1 bis 500 m, je Qualitätsstufe) teilt den
  Stumpf gleichmäßig im Bild und exponentiell in der Tiefe. Der Compute-Pass prüft je Zelle alle
  Lichter (Kugel gegen Quader, Spot zusätzlich Kegel gegen Hüllkugel) und schreibt
  `cluster_words` (8) Wörter. `GpuFrame` trägt Gitter, Parameter der Schichten und die Adresse der
  Masken; `shade()` bekommt die Lage des Pixels und geht die gesetzten Bits durch, und zwar die
  Vereinigung über die Welle (`WaveActiveBitOr`), damit alle Pixel einer Welle dieselben Lichter
  lesen. Ohne Zellen
  (`Renderer::clustered_lights` aus) geht es wie bisher alle Lichter durch;
  `show_light_count` färbt das Bild nach der Zahl der Lichter je Pixel.
- **Atlas:** Bewerber sind Lichter mit `cast_shadows`; `select_shadow_lights()` nimmt die mit
  `shadow_priority` zuerst, dann die größten auf dem Bild, bis zum Budget (`LocalShadowSettings`,
  Stufe Hoch 8 Spots und 2 Punktlichter). Spots bekommen eine Kachel von einem Viertel, Punktlichter
  sechs von einem Achtel. Jede Kachel ist ein Job der GPU-getriebenen Prüfung hinter den sieben
  festen (`first_local_job`) mit eigenem `GpuView`; der Pass zeichnet alle Kacheln in einen Atlas
  und setzt je Kachel den Scissor. `GpuLight::spot.z` nennt den ersten Blick des Lichts im Puffer
  `GpuFrame::shadow_views`, in dem auch die Kaskaden stehen; Punktlichter wählen im Shader die
  Seite nach der größten Achse.
- **Netze ohne Schatten:** `MeshRenderer::cast_shadows` setzt `instance_no_shadow`; Blicke mit
  `view_shadow` (Kaskaden und Kacheln) lassen solche Instanzen aus.
- **Flackern:** `flicker_factor()` aus der Zeit der Welt und `flicker_phase()` aus dem Ort.
  `Renderer::world_time` gibt die Zeit vor (Clients: gezeichnete Zeit des Servers), sonst zählt der
  Renderer selbst.
- **Zufall am Ort:** Phase des Flackerns und Seed der Partikel kommen aus `place_cell()`. Das Raster
  wiederholt sich alle 2 048 m, damit ein Ausschnitt der Welt fern vom Ursprung genauso aussieht
  (Bildvergleich mit `--far`).
- **Mittelwerte der GPU-Zeiten:** `GpuProfiler` mittelt seit R6.3 über den ganzen Lauf
  (`average_pass_times()`, `average_pass_report()`); die Sandbox gibt beides am Ende aus.

### Himmel, Tag-Nacht und Nebel (R6.4)

Atmosphäre, Uhr und Nebel ([ADR 0059](../adr/0059-atmosphere-time-of-day-volumetric-fog.md)).
Komponenten und Rechnungen ohne GPU stehen in der Partition `:sky` (`sky.cpp`), die Pässe in
`sky_pass.cpp`, die Shader in `sky.slang` (gemeinsame Rechnungen), `atmosphere.slang` und
`fog.slang`.

```mermaid
flowchart LR
    server["Server: GameWorld<br/>System Tageszeit (fest)"] -->|"Schnappschuss<br/>global"| mirror["Client: Mirror"]
    mirror -->|"TimeOfDayFollower<br/>render_tick()"| clock["TimeOfDay"]
    clock -->|"apply_time_of_day()"| lights["Sonne und Mond<br/>DirectionalLight + Celestial"]
    clock --> prepare["prepare_sky()<br/>GpuSky je Frame im Flug"]
    prepare --> tables["Tabellen, Ansicht,<br/>Luftperspektive, SH"]
    prepare --> fog["Nebel streuen,<br/>glätten, integrieren"]
    tables --> draw["Himmel, Vorwärts,<br/>Terrain"]
    fog --> draw
```

- **Komponenten:** `TimeOfDay`, `Atmosphere` und `Celestial` sind reflektiert und repliziert;
  `TimeOfDay` und `Atmosphere` stehen in `app::global_components()`. Ohne beide zeichnet der
  Renderer wie vor R6.4 (`Lighting`).
- **Uhr:** `GameWorld` zählt im festen Schritt, außer `set_clock(false)` (Clients mit Vorhersage).
  `TimeOfDayFollower::follow()` in `NetClient::deliver()` erkennt einen neuen Wert des Servers
  daran, dass er nicht der zuletzt geschriebene ist, und rechnet ab dem Tick des Schnappschusses
  mit dem Tempo weiter. `apply_time_of_day()` läuft im Abschnitt Bild der Spielschleife, im
  Editor und im Benchmark in jedem Bild vor `update_transforms()`.
- **Daten für die GPU:** `GpuSky` (352 Bytes, je Frame im Flug ein Puffer, Adresse in
  `GpuFrame::sky`) trägt Planet, Streuung, Sonne und Mond mit Licht am Ort der Kamera, Drehung der
  Sterne, Nebel (Dichte, Höhe, Rauschen, Gitter), bindlose Indizes der Tabellen und die Adresse der
  neun Koeffizienten. Der Puffer wird immer geschrieben, auch ohne Himmel, damit lavapipe beim
  Auswerten beider Zweige gültige Zeiger liest.
- **Tabellen:** `RendererCore` hält Durchlässigkeit, Mehrfachstreuung, Himmelsansicht (RGBA16F)
  und die 3D-Texturen der Luftperspektive und des Nebels (Streuung des Bilds, zwei geglättete im
  Wechsel, eine integriert). Die ersten beiden rechnet er nur neu, wenn sich die Werte der Luft ändern
  (`table_source`). Ein Sampler wiederholt in u (Azimut der Himmelsansicht).
- **Pässe:** „Atmosphäre (Tabellen)“, „Himmel (Ansicht)“, „Luftperspektive“, „Umgebungslicht“,
  „Nebel streuen“, „Nebel glätten“ (nur mit `fog_temporal`; Verlauf begrenzt auf die
  Nachbarzellen), „Nebel integrieren“ nach dem Einsortieren der Lichter, „Himmel“ vor dem
  Vorwärts-Pass; `sky_pass_names` und `is_sky_pass()` für Fenster und Messungen.
- **Schwaden:** `fog_noise_offset()` verankert das Rauschen in der Welt und schiebt es mit
  `Atmosphere::fog_wind`; der Versatz rastet auf eine Periode des Rauschens ein (256 Schwaden),
  damit `f32` im Shader reicht. Sterne erscheinen, sobald die Sonne 6 Grad unter dem Horizont
  steht, und kommen zum Licht des Himmels dazu.
- **Lesen:** `hemisphere()` nimmt die Koeffizienten, wenn `sky_ambient_sh` gesetzt ist;
  `apply_atmosphere()` legt Luftperspektive und Nebel über die Farbe einer Fläche. Texel k des
  integrierten Nebels hält den Weg bis zum Ende seiner Schicht (`fog_lookup_w()`).

### Vegetation und Wind (R6.5)

Pflanzen und Wind ([ADR 0060](../adr/0060-vegetation-deterministic-distribution.md)). Die Verteilung
steht in `ngine.voxel:vegetation`, die Arten und die Komponente in `ngine.world:vegetation`, Wind,
Formen und Rechnungen ohne GPU in `ngine.render:vegetation` (`vegetation.cpp`), das Zeichnen in
`vegetation_pass.cpp`, die Shader in `wind.slang` und `grass.slang`.

```mermaid
flowchart LR
    asset["terrain/standard.vegetation<br/>VegetationLibrary"] -->|"TerrainUpdate::vegetation"| update["update_terrains()"]
    comp["Vegetation am Terrain"] --> update
    update -->|"place_plants()<br/>Jobs, Stufe 0 bis 2"| plants["TerrainData::plants<br/>ChunkPlants mit Version"]
    plants -->|"start_build()<br/>Jobs"| physics["Kollision Stufe 0<br/>Netz + Kapseln"]
    plants -->|"collect_vegetation()"| table["InstanceTable<br/>Wind, Ausblenden"]
    meshes["drawn_chunks<br/>Stufe 0 und 1"] --> grass["Pass Gras<br/>Halme im Vertex-Shader"]
    wind["Wind (global)"] -->|"wind_frame()"| frame["GpuFrame::wind"]
    frame --> table
    frame --> grass
```

- **Verteilung:** `place_plants()` liest nur den Chunk und seine Nachbarn derselben Stufe in +x,
  +y und +z (`ChunkStore::find()`), rechnet nach ADR 0039 und liefert `Plant` mit Fußpunkt in
  Voxeln relativ zum Terrain. `update_terrains()` rechnet in `update_plants()` die Chunks mit neuem
  Netz bis Stufe 2 über `parallel_for`, alle neu bei geänderter `PlantSource` (Vegetation,
  Startwert, Tabelle). `TerrainStats` zählt Pflanzen, Chunks und Zeit.
- **Arten:** `VegetationTable` mit `GrassDesc` und `VegetationKind` (Form oder Modell, Raster,
  Dichte, Materialien, Neigung, Gruppen, Größe, Stufe, Höhe, Stamm, Ausschlag, Farben), als JSON
  über die Reflection; `AssetType::Vegetation` für `.vegetation`. `app.vegetation`
  (`VegetationLibrary`) lädt `terrain/standard.vegetation` mit Hot Reload; `GameWorld` und die
  Szenen mit Renderer geben die Tabelle in `TerrainUpdate::vegetation` mit (sonst gilt
  `standard_vegetation()`).
- **Instanzen:** `RendererCore::plant_set()` baut je Tabelle die Formen (`build_plant_model()`,
  Teilnetze Stamm und Krone) und Materialien und gibt sie nach 120 Frames ohne Nutzung frei.
  `collect_vegetation()` geht über die gezeichneten Chunks (`drawn_chunks` aus dem Terrain-Pass)
  und setzt je Pflanze eine Instanz mit eigenem Schlüssel (Bit 62). Die Pflanzen kommen aus dem
  gezeigten Netz (`TerrainChunkGpu::plants`, Kopie aus der Welt), damit sie beim Tausch der Netze
  mit ihnen wechseln; `GpuInstance::offset` trägt
  Ausschlag, Höhe, Phase und Reichweite des Winds, `palette` Beginn und Ende des Ausblendens. Flags
  `instance_wind` und `instance_fade` in `:culling` und `driven.slang`; `cull.slang` vergrößert die
  Kugel der Meshlets um die Reichweite und lässt dort den Kegeltest aus.
- **Gras:** `collect_vegetation()` legt je Chunk der Stufen 0 und 1 im Bild einen `GrassDraw` an
  (Push Constants `GrassPush`, Werte je Tabelle in `GpuGrass`), `draw_grass()` zeichnet im Pass
  „Gras“ (`grass_pass_name`) nach dem Vorwärts-Pass mit `draw(Dreiecke × 9, Plätze)`.
- **Wind:** `render::Wind` ist reflektiert, repliziert und steht in `app::global_components()`.
  `wind_frame()` rechnet Richtung, Stärke und den Versatz des Felds (kamerarelativ, eingerastet auf
  acht Böen, Zeit auf 600 s) für diesen und den letzten Frame; `wind_bend()` und `wind_gust()` sind
  die Rechnungen des Shaders für Tests. `sky_pass.cpp` nimmt `wind_velocity()` als Wind des Nebels.
- **Stämme:** `jolt_terrain.cpp` baut für Chunks der Stufe 0 mit Pflanzen ein
  `StaticCompoundShape` aus dem Netz und je Stamm einer Kapsel (`TrunkCollider`, 0,3 m im Boden);
  `sync_terrains()` baut neu, wenn sich die Version des Netzes oder der Pflanzen ändert.
  `TerrainChunkShape::trunks` zählt sie.

### Raytracing und globale Beleuchtung (R6.6)

Mit der Stufe `Features::ray_tracing` schießen Shader Strahlen über Ray Queries
([ADR 0061](../adr/0061-raytracing-rhi-global-illumination.md)). Die RHI kennt Beschleunigungsstrukturen,
`ngine.render:raytracing` (`raytracing.cpp`) verwaltet die BLAS ohne GPU, `raytracing_pass.cpp`
baut Strukturen und Probes, `occlusion_pass.cpp` rechnet die Verdeckung. Shader: `raytracing.slang`
(Instanzen der TLAS), `rt.slang` (Strahlen, Treffer, Alpha), `gi.slang` (Probes lesen),
`probes.slang` (Probes rechnen), `occlusion.slang` und die Varianten `pbr_rt`, `terrain_rt`,
`grass_rt`, `occlusion_rt` mit `NGINE_RAY_QUERY`.

```mermaid
flowchart LR
    table["InstanceTable<br/>Platz + RayGeometry"] -->|"take_ray_changes()"| rays["RayTable<br/>BLAS je Teilnetz,<br/>Chunk, Figur"]
    rays -->|"take_builds(blas_budget)"| blas["Pass Strukturen:<br/>build_blas()"]
    rays -->|"GpuRayRecord<br/>(geänderte Plätze)"| fill["raytracing.slang<br/>AccelerationInstance je Platz"]
    gpu["GpuInstance<br/>(GPU)"] --> fill
    blas --> tlas["build_tlas()"]
    fill --> tlas
    tlas --> probes["Probes<br/>Strahlen + aktualisieren"]
    tlas --> forward["Vorwärts<br/>weiche Schatten,<br/>Licht aus Probes"]
    probes --> forward
    forward --> ao["Verdeckung<br/>Strahlen oder Bildraum"]
    ao --> apply["Verdeckung auftragen"]
```

- **Geometrie:** `InstanceTable::set()` nimmt je Instanz eine `RayGeometry` (Kennung der BLAS,
  Dreiecke, Maske, Art, Vorrang, Alpha-Test, jedes Bild neu). Netze bekommen sie in
  `RendererCore::mesh_ray()` (Kennung aus Fassung und Teil; Durchsichtiges nur mit
  `ray_mask_shadow`), Chunks der Stufen 0 und 1 in `terrain_pass.cpp` (Kennung aus Chunk und
  Fassung), Figuren mit Skin jedes Bild (`FastBuild`). Instanzen weiter als `ray_distance` haben
  keine.
- **BLAS:** `prepare_rays()` übergibt geänderte Plätze an `RayTable::bind()`. `take_builds()`
  liefert verformte BLAS und nach Vorrang so viele neue, bis `blas_budget` Dreiecke erreicht sind.
  Bis dahin zeigt ein Platz die alte Fassung (`ray_record_stale`). `end_frame()` gibt ungenutzte
  BLAS nach einigen Bildern frei. Geänderte `GpuRayRecord` gehen je Frame im Flug in einen Puffer.
- **TLAS:** Der Pass „Strukturen (Raytracing)“ baut die BLAS, schreibt mit `raytracing.slang` je
  Platz eine `AccelerationInstance` (Lage aus der `GpuInstance` relativ zum Anker; leere Plätze auf
  eine winzige BLAS weit unten mit Maske `ray_mask_none`) und baut die TLAS. `GpuFrame` trägt
  `tlas`, `ray_records`, `ray_instances`, `ray_materials`, `ray_params` und `ray_options`.
- **Schatten:** `sun_visibility()` in `lighting.slang`: `soft_shadow_rays` Strahlen
  (`ray_options.z`), geschichtet im Kegel der Sonne, bis `soft_shadow_distance`, dahinter und am Rand der TLAS die Kaskaden. Die Kaskaden bleiben, auch für
  den Nebel.
- **Probes:** `probe_cascades()` rastet die Kaskaden auf das Gitter der Welt (Probes in der Mitte
  der Zellen), `probe_storage()` legt sie ringförmig ab, `probe_update()` wählt je Bild einen Teil.
  „Probes (Strahlen)“ schießt `gi_rays` Strahlen je Probe auf einer gedrehten Fibonacci-Kugel,
  „Probes (aktualisieren)“ mischt Bestrahlung (`RGBA16Float`, 8 × 8) und Abstand (`RG16Float`,
  12 × 12) und klassifiziert Probes in Geometrie. `gi.slang` liest sie mit Gewichten nach Richtung
  und Tschebyschow.
- **Verdeckung:** Der Vorwärts-Pass schreibt den Anteil des Umgebungslichts in Alpha des HDR-Ziels
  (`frame_ambient_alpha`). Danach rechnet „Verdeckung (Strahlen)“ bzw. „Verdeckung (Bildraum)“ die
  Verdeckung mit der Tiefe entlang der Blickrichtung (`RG16Float`), „Verdeckung auftragen“ glättet
  im Bild, mischt mit dem Verlauf (`RendererCore::occlusion_history`, zwei Texturen im Wechsel,
  über die Bewegungsvektoren) und zieht ab; Durchsichtiges kommt danach.
- **Rückfall:** Ohne Stufe, mit `disabled_features`, `Renderer::ray_tracing = false` oder auf
  Stufe Niedrig gibt es keine TLAS: Kaskaden, Verdeckung im Bildraum, Umgebungslicht des Himmels.
  Die Varianten `*_rt` gibt es nur auf Geräten mit der Stufe.
- **Messen:** `ray_pass_names` und `is_ray_pass()` nennen die Pässe; `RenderStats` zählt
  Instanzen, BLAS, Bauten, alte Fassungen und Probes. Sandbox und Editor zeigen sie.

### Ruhiges Bild und Auflösung (R6.7)

Ein Denoiser filtert Verdeckung und indirektes Licht, das TAA skaliert die Szene auf die Größe des
Ziels hoch, und ferne Pflanzen sind Impostors
([ADR 0062](../adr/0062-denoiser-upscaling-impostors.md)).

```mermaid
flowchart LR
    settings["resolution_scale<br/>DynamicResolution(gpu_time)"] --> extent["scene_extent()<br/>FrameInfo::extent"]
    extent --> forward["Vorwärts, Gras, Impostors<br/>HDR + Bewegung (RGBA16F)"]
    forward --> ao["Verdeckung<br/>(roh)"]
    forward --> motion["Entrauschen (Bewegung)<br/>Kacheln 8 × 8"]
    forward --> temporal["Entrauschen (Verlauf)<br/>denoise_history_a/b"]
    ao --> temporal
    motion --> temporal
    temporal --> filter["Entrauschen (Filter)<br/>À-trous, letzte Stufe trägt auf"]
    filter --> taa["TAA / TAAU<br/>FrameInfo::output_extent"]
    taa --> post["Bloom, Belichtung,<br/>Tone Mapping"]
```

- **Größen:** `FrameInfo::extent` ist die Größe der Szene, `FrameInfo::output_extent` die des
  Ziels. Mit TAA rechnet `add_passes()` die Szene in `scene_extent(output, scale)`; den Faktor gibt
  `resolution_scale` oder mit `dynamic_resolution` `DynamicResolution::update()` aus `gpu_time`
  (die Anwendung setzt sie aus `GpuProfiler::total_ms()`). Der Jitter hat
  `upscale_jitter_phases()` Schritte. `TaaPush::input_size` nennt dem TAA die Größe der Szene;
  `post_pass.cpp` legt Verlauf, Bloom und Belichtung in die Größe des Ziels. Die Auswahl rechnet
  Pixel des Ziels in die der Szene um. `RenderStats::scene_width`, `scene_height` und
  `resolution_scale` zeigen die Größe.
- **Denoiser:** `RayFrame::denoise` (mit Pipelines und `Renderer::denoise`) schaltet in
  `add_occlusion_passes()` auf `add_denoise_passes()` um; ohne gilt der Weg aus R6.6.
  `RayFrame::ambient_pass()` sagt, ob der Vorwärts-Pass den Anteil des Umgebungslichts in Alpha
  schreibt (Verdeckung oder entrauschtes indirektes Licht). Die Vorwärts-Pässe legen die Leuchtdichte
  der Bestrahlung aus den Probes (`g_indirect_signal` in `lighting.slang`) in z und w der Bewegung
  ab. Verläufe: `RendererCore::denoise_history_a` (Signal, Länge, Moment der Verdeckung) und
  `denoise_history_b` (Abstand, Normale, Moment des Lichts), je zwei im Wechsel
  (`RGBA16Float`), neu bei neuer Größe. Die Bewegungsvektoren sind ohne Jitter;
  `dn_previous_unjittered()` in `denoise.slang` zieht den Jitter des Bilds ab, die Pixel des
  Verlaufs liegen um den des letzten Bilds (`GpuFrame::jitter.zw`) daneben. Der Filter liest die
  Länge des Verlaufs (`DenoisePush::history_a`) und lässt weite Abstände bei langem Verlauf aus.
  `RenderStats::denoised` zeigt, ob entrauscht wurde.
- **Probes:** `probe_ray_direction()` in `probes.slang` schichtet die Strahlen; den Versatz je
  Bild trägt die Drehung der Probes in `w` (`stratified_offset()`), den Versatz je Probe ihre
  Stelle im Raster der Welt (`ProbeAt::key`).
- **Impostors:** `RendererCore::update_impostors()` startet je Art mit eingebauter Form, die
  Impostors braucht, das Backen eines Atlas im JobSystem der Ressourcen
  (`ResourceManager::jobs()`; ohne JobSystem sofort): ein Job für Form und `begin_impostor()`, je
  Ansicht einer mit `bake_impostor_view()`, je Textur einer für `asset::mip_chain()`. Zustand in
  `detail::ImpostorBake` (geteilt mit den Jobs, `baked` als Freigabe); `finish_impostor()` lädt
  fertige Atlanten mit `add_texture_async()` hoch und trägt sie nach dem Upload in `PlantKindGpu`
  ein. `RenderStats::impostor_atlases` und `impostor_baking` zählen fertige und entstehende. `vegetation_pass.cpp` setzt für diese Arten das Ende
  der Netze auf `impostor_distance` und sammelt je Chunk, der so weit reicht, einen Puffer mit
  `GpuImpostorPlant` (`collect_impostor_chunk()`, neu nur bei neuer Fassung);
  `write_impostor_kinds()` schreibt Atlas und Grenzen je Art. Der Pass „Impostors“ läuft mit dem
  Gras nach dem Vorwärts-Pass (`draw_impostors()`, sechs Eckpunkte je Pflanze, `impostor.slang`
  bzw. `impostor_rt.slang`). `RenderStats::impostor_plants` und `impostor_chunks` zählen.
- **Ausblenden:** `fade_noise()` in `driven.slang` wandert mit der Nummer des Bilds
  (`ray_options.y`, nur mit TAA), damit das TAA Übergänge glättet.

### Feuer, Spuren und Kamera (R6.8)

GPU-Partikel, Decals, Lichtmasken und Kameraeffekte
([ADR 0063](../adr/0063-gpu-particles-decals-light-masks-camera-effects.md)).

```mermaid
flowchart LR
    emitters["ParticleEmitter<br/>prepare_particles()"] --> sim["Partikel (Simulation)<br/>leeren, je Emitter simulieren,<br/>Fächer, sortieren"]
    decals["Decal<br/>collect_decals()"] --> cells["Lichter einsortieren<br/>Masken der Lichter + Decals"]
    masks["SpotLight.cookie, ies<br/>resolve_light_masks()"] --> lights["GpuLight<br/>Index der Maske in w"]
    lights --> cells
    cells --> fwd["Vorwärts, Terrain<br/>apply_decals(), light_mask()"]
    cells --> sim
    fwd --> draw["Partikel<br/>draw_indexed_indirect_count"]
    sim --> draw
    draw --> taa["TAA / TAAU"]
    taa --> camera["add_camera_passes()<br/>Tiefenschärfe, Bewegungsunschärfe"]
    camera --> post["Bloom, Belichtung,<br/>Tone Mapping mit Kameraeffekten"]
```

- **Partikel:** `RendererCore::prepare_particles()` sammelt die Emitter (die nächsten 64), gibt
  jedem neuen einen Bereich aus dem `ParticleAllocator` (Platz für eine Lebensdauer seiner Rate,
  höchstens ein Viertel des Budgets; ändert sich der Bedarf deutlich, ein neuer Bereich) und hält
  je Emitter einen `detail::EmitterState` (Bereich, erzeugte Partikel, nächster Platz, Seed, ob er
  zuletzt an war). Neue Partikel je Bild: `particles_emitted(rate, Zeit der Welt)` minus die bisher
  erzeugten, beim Angehen dazu `burst`. `detail::GpuEmitter` (160 Bytes) geht in einen Puffer je
  Frame im Flug. Der Puffer der Partikel (`detail::GpuParticle`, 96 Bytes), der Puffer der
  Sortierung (Fächer, Zähler, Liste, sortierte Plätze) und der indirekte Befehl bleiben über die
  Bilder; die Indizes der Rechtecke stehen fest. `add_particle_passes()` hängt nach dem
  Vorwärts-Pass zwei Pässe ein: „Partikel (Simulation)“ (Compute: `particle_clear`, je Emitter
  `particle_simulate`, `particle_prefix` mit einem Thread, `particle_scatter`, Barrieren
  dazwischen) und „Partikel“ (Grafik ohne Tiefe, `BlendMode::Premultiplied`,
  `draw_indexed_indirect_count`). Verschiebt sich der Anker der Instanzen, verschiebt die
  Simulation alle Lagen. Licht von Emittern mit `light_intensity` sammelt `collect_lights()` als
  flackernde Punktlichter.
- **Decals:** `collect_decals()` nimmt die Decals im Sichtstumpf (Kugel um die Box), die nächsten
  `max_decals` (64), als `GpuDecal` (Zeilen der Abbildung in die Box, Achse und Grenze der Neigung,
  Kachel, Roughness, Drehung, Farbe) in einen Puffer je Frame im Flug. Der Pass der Zellen schreibt
  nach den `cluster_words` der Lichter `decal_words` (2) je Zelle (`ClusterPush::decals`);
  `GpuFrame::decals`, `decal_flags` und `effects` (Zahl, Atlas, Sampler) nennen sie den Shadern.
  `apply_decals()` in `lighting.slang` mischt vor dem Licht in Grundfarbe und Roughness;
  `pbr.slang` lässt Instanzen mit `instance_wind`, `instance_fade` oder `instance_no_decals`
  (verformte Figuren) und Durchsichtiges aus, `terrain.slang` nimmt alle.
- **Lichtmasken:** `collect_lights()` hält in `LightList::masks` die Lichter mit Maske oder Profil;
  `resolve_light_masks()` sucht die Texturen (eingebaute Masken, `ColorTexture` und
  `LightProfileTexture` über den Ressourcen-Manager) und schreibt ihre bindlosen Indizes mit
  `light_mask_bits()` in `GpuLight::direction.w` (Maske eines Spots) und `spot.w` (Profil);
  `no_light_mask` heißt ohne. `light_mask()` in `lighting.slang` nutzen Vorwärts-Pass, Terrain,
  Partikel und Nebel (`fog.slang`).
- **Kameraeffekte:** `post_frame()` übernimmt die Felder aus `PostProcess`, wenn
  `Renderer::camera_effects` an ist. `add_camera_passes()` hängt nach dem TAA bis zu zwei
  Compute-Pässe in der Größe des Ziels ein (`camera.slang`, `detail::CameraPush`); Aberration,
  Linsenschmutz (Textur aus `make_lens_dirt()`, nur mit Bloom), Vignette und Korn rechnet
  `tonemap.slang` (`TonemapPush` 96 Bytes). Linsenreflexe: Nach Bloom und Belichtung liest der
  Pass „Linsenreflexe“ (`flare.slang`, `detail::FlarePush`) die Stufe des Bloom in einem Viertel
  der Größe und schreibt Geisterbilder und Ring in ein eigenes Ziel, das das Tone Mapping addiert;
  `lens_flare_scale()` und `lens_flare_ghost()` beschreiben die Geister wie der Shader (um die
  Bildmitte skalierte Kopien), `lens_flare_threshold` und `lens_flare_cap` Schwelle und Obergrenze. `RenderStats::depth_of_field`,
  `motion_blur` und `lens_flare` zeigen, ob die Pässe liefen.
- **Eingebaute Texturen:** `create_effect_textures()` legt Flipbooks, Atlas der Decals,
  Linsenschmutz und Lichtmasken an, wenn der erste Effekt sie braucht; `Renderer::create()` bleibt
  so schnell wie vorher.

## Verlauf

Was bis R6 dazukam, aus der früheren Modultabelle der Architektur (Status: vorhanden, ab R1.2).

- Renderer (Laufzeit-Schicht, kennt die RHI, nie Vulkan): `RenderGraph` mit Passes, importierten und transienten Ressourcen, Plan ohne GPU (`compile()`), `TexturePool` ([ADR 0026](../adr/0026-render-graph-bindless.md)); `GpuProfiler` mit einer GPU-Zone pro Pass (seit R4.6 auch ohne Tracy mit Zeiten je Pass, `pass_times()`, `grouped_pass_times()`, `pass_report()`, TD-45); Komponenten `Camera`, `MeshRenderer` (Verweise über `AssetRef`, R2.4), `DirectionalLight`, `PointLight` und `SpotLight`, `MeshStore`, `MaterialStore`, gemeinsame Geometriepuffer (`GeometryBuffer` mit `RangeAllocator`, R3.1, TD-23), `TerrainMeshes`, `Renderer` (Schatten der Sonne über Kaskaden, PBR vorwärts mit Lichtliste in ein HDR-Ziel, Terrain mit PBR, Schatten und Auswahl seit R3.1, seit R3.2 mit Materialtabelle `TerrainMaterial` und triplanaren Texturen über `set_terrain_materials()`, Tone Mapping, Debug-Linien, Auswahl per Klick über einen ID-Puffer, Kamera von außen über `camera_override`, Modelle über den Ressourcen-Manager, `reload_shaders()`), `GpuModel`, `upload_model()`, `register_loaders()` (seit R2.5 mit `ModelLoading`: erst aus dem Cache, dann kochen, dann aus den Quellen; BC7-Texturen, wo die GPU sie kann), Lader für einzelne Texturen `ColorTexture` (sRGB) und `DataTexture` (linear, R3.2) und `spawn_model()` ([ADR 0027](../adr/0027-gltf-assets-material-store.md), [ADR 0028](../adr/0028-lights-cascaded-shadows.md)). Das Innenleben (Zustand `RendererCore` hinter `Renderer::Impl`, Draws) steht seit R3.2 in der internen Partition `:renderer_detail`, verteilt auf `renderer.cpp`, `pipelines.cpp`, `passes.cpp`, `terrain_pass.cpp` und `textures.cpp` (TD-36).
- Seit R3.5 GPU-getrieben ([ADR 0043](../adr/0043-gpu-driven-meshlets.md)): Meshlet-Daten in `MeshStore` und `TerrainMeshes`, Partition `:culling` (`GpuMeshlet`, `GpuInstance`, `GpuView`, `frustum_planes()`, `pack_meshlets()`, Größe des Hi-Z), Instanzen und Gruppen, Prüfen und Hi-Z in `driven.cpp`, Mesh-Shader-Pfad und Rückfallpfad mit indirekten Draws (`use_mesh_shaders`, `occlusion_culling`), Statistik der GPU in `RenderStats`; der `TexturePool` gibt Texturen nach ihrem letzten Pass zurück (TD-16).
- Seit R4.3 Aussehen des Terrains aus der Materialtabelle der Welt (`terrain_materials_from()`) und Texturen aus Bilddateien gekocht aus dem Cache (`ModelLoading::cook_image`).
- Seit R4.6 Skinning auf der GPU (`skinning.cpp`, Shader `skinning.slang`): Netze mit Skin und einem Animator mit Pose verformt ein Compute-Pass vor allen anderen in eigene Bereiche des `GeometryBuffer` (einer je Instanz und Frame im Flug), `set_animation()`, Zähler `skinned` und `skinned_vertices` in `RenderStats`.
- Seit R6.1 dauerhafte Instanzen (`InstanceTable` in `:instances`, feste Plätze, Änderungen je Frame im Flug, Gruppen nur bei neuer Struktur, Lage relativ zum Anker `next_anchor()` mit `GpuFrame::anchor_offset`), durchsichtige Netze als Kategorien `Blend` im GPU-getriebenen Weg (`draw_blend()`, je Teilnetz sortiert, Schatten mit Alpha-Maske) und Qualitätsstufen (`Quality`, `RenderSettings` in `:settings`, `apply_settings()`) ([ADR 0056](../adr/0056-persistent-instances-anchor-quality-levels.md)).
- Seit R6.2 Bildaufbau ([ADR 0057](../adr/0057-taa-motion-vectors-post-chain.md)): Bewegungsvektoren als zweites Farbziel des Vorwärts-Passes (`GpuInstance` mit Lage und Eckpunkten des letzten Bildes, `GpuFrame` mit Sicht des letzten Bildes und Jitter), TAA, Bloom und automatische Belichtung als Compute-Passes in `post_pass.cpp`, Farbkorrektur über eine 3D-LUT im Tone Mapping, Partition `:post` (Jitter nach Halton, Belichtung aus EV, LUT ohne GPU, Namen der Passes), Komponente `PostProcess` an der Kamera und Schalter `temporal_aa`, `sharpen`, `bloom`, `bloom_levels`, `auto_exposure`, `show_motion` am `Renderer`.
- Seit R6.3 Lichter im Dunkeln ([ADR 0058](../adr/0058-froxel-grid-shadow-atlas.md)): Partition `:clusters` (`ClusterGrid`, Zellen, `light_touches()`, `assign_lights()`), Partition `:local_shadows` (`GpuShadowView`, `LocalShadowSettings`, Kacheln im Atlas, `select_shadow_lights()`, Matrizen, `flicker_factor()`), Pässe „Lichter einsortieren“ und „Schatten (Lichter)“ in `lights_pass.cpp`, Felder `cast_shadows`, `shadow_priority` und `flicker` an `PointLight` und `SpotLight`, `MeshRenderer::cast_shadows`, Schalter `clustered_lights`, `show_light_count`, `local_shadows` und `world_time` am `Renderer`, Mittelwerte im `GpuProfiler`.
- Seit R6.4 Himmel, Tag-Nacht und Nebel ([ADR 0059](../adr/0059-atmosphere-time-of-day-volumetric-fog.md)): Partition `:sky` (Komponenten `TimeOfDay`, `Atmosphere`, `Celestial`, Sonne und Mond, `apply_time_of_day()`, `create_sky()`, `set_time_of_day()`, `TimeOfDayFollower`, Nebel und sphärische Harmonische ohne GPU), Pässe der Atmosphäre und des Nebels in `sky_pass.cpp`, Schalter `sky`, `fog`, `fog_cells`, `fog_temporal`, `fog_local_lights` am `Renderer`.
- Seit R6.5 Vegetation und Wind ([ADR 0060](../adr/0060-vegetation-deterministic-distribution.md)): Partition `:vegetation` (Komponente `Wind`, `wind_frame()`, `wind_bend()`, `build_plant_model()`, `plant_distance()`, `grass_slots()`), Instanzen der Pflanzen und Pass „Gras“ in `vegetation_pass.cpp`, Flags `instance_wind` und `instance_fade`, Schalter `vegetation`, `grass`, `wind` mit Weiten und Dichten am `Renderer`, seit R6.6 Pflanzen in Blöcken je Chunk (`InstanceTable::keep_block()`, `begin_block()`, `end_block()`; TD-70).
- Seit R6.6 Raytracing und globale Beleuchtung ([ADR 0061](../adr/0061-raytracing-rhi-global-illumination.md)): Partition `:raytracing` (`RayTable` mit BLAS je Teilnetz, Chunk und Figur, Budget und alten Fassungen, `GpuRayRecord`, Masken, Rechnungen der Probes ohne GPU, `ray_pass_names`, `is_ray_pass()`), Strukturen, TLAS und Probes in `raytracing_pass.cpp`, Verdeckung in `occlusion_pass.cpp`, Shader `rt.slang`, `raytracing.slang`, `gi.slang`, `probes.slang`, `occlusion.slang` und die Varianten `*_rt.slang`, Schalter `ray_tracing`, `ray_distance`, `blas_budget`, `soft_shadows`, `soft_shadow_distance`, `soft_shadow_rays`, `sun_angle`, `ambient_occlusion`, `ao_*`, `global_illumination`, `gi_*`, `show_occlusion`, `show_indirect` am `Renderer`, Zähler in `RenderStats`.
- Seit R6.7 ruhiges Bild und Auflösung ([ADR 0062](../adr/0062-denoiser-upscaling-impostors.md)): Denoiser für Verdeckung und indirektes Licht (`denoise.slang`, Pässe in `occlusion_pass.cpp`, `denoise_pass_names`, `is_denoise_pass()`), geschichtete Strahlen der Probes (`stratified_direction()`, `stratified_offset()`), Hochskalieren im TAA mit `scene_extent()`, `upscale_jitter_phases()` und `DynamicResolution` in `:post`, Partition `:impostors` (`bake_impostor()`, schrittweise mit `begin_impostor()` und `bake_impostor_view()`, `ImpostorAtlas`, halb-oktaedrische Richtungen) mit Backen in Jobs und Pass „Impostors“ in `impostor_pass.cpp` und `impostor.slang`, Schalter `denoise`, `denoise_passes`, `denoise_history`, `resolution_scale`, `dynamic_resolution`, `gpu_target_ms`, `min_resolution_scale`, `gpu_time`, `impostors`, `impostor_distance` am `Renderer`.
- Seit R6.8 Feuer, Spuren und Kamera ([ADR 0063](../adr/0063-gpu-particles-decals-light-masks-camera-effects.md)): Komponenten `ParticleEmitter` und `Decal` (repliziert), `SpotLight::cookie`, `cookie_texture` und `ies`, `PointLight::ies`, Felder der Kameraeffekte in `PostProcess`; Partition `:effects` (Flipbooks, Atlas der Decals, Lichtmasken, Linsenschmutz, `ParticleAllocator`, `particles_emitted()`, Fächer der Tiefe, `GpuDecal`, `parse_ies()`, `bake_ies()`, `circle_of_confusion()`, Namen der Pässe), Partikel in `particle_pass.cpp` und `particles.slang`, Decals, Lichtmasken und Kameraeffekte in `effects_pass.cpp`, `lighting.slang` und `camera.slang`, Lader `LightProfileTexture` für `.ies`-Dateien (darum hängt `ngine.render` an `ngine.filesystem`), Schalter `particles`, `particle_budget`, `soft_particles`, `decals`, `light_masks`, `camera_effects`, `dof_samples`, `motion_blur_samples` am `Renderer`.
