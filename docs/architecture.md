# Architektur

NGine ist in Schichten gebaut. Jede Schicht darf nur Schichten unter sich benutzen, nie umgekehrt.
Jedes System ist ein C++-Modul (`ngine.<system>`) mit eigenem CMake-Ziel (`ngine::<system>`).

## Schichten

```mermaid
flowchart TB
    Game["Spiel<br/>Gameplay-Code in C++ und C#"]
    Tools["Werkzeuge<br/>Editor, Asset-Pipeline"]
    World["Welt<br/>ECS, Szene, Voxel-Terrain, Scripting"]
    Runtime["Laufzeit-Systeme<br/>Rendering, Physik, Audio, Animation, Netzwerk"]
    Res["Ressourcen<br/>Ressourcen-Manager, Streaming"]
    Core["Core<br/>Typen, Log, Speicher, Jobs, Reflection"]
    Plat["Plattform und RHI<br/>Fenster, Eingabe, Dateien, Vulkan"]
    Game --> Tools --> World --> Runtime --> Res --> Core --> Plat
```

Die Pfeile zeigen „darf benutzen“. Die Werkzeuge stehen über der Welt, weil der Editor die Welt
bearbeitet; das Spiel nutzt die Werkzeuge nur im Editor-Build.

## Module heute

| Modul | CMake-Ziel | Inhalt | Status |
| --- | --- | --- | --- |
| `ngine.core` | `ngine::core` | Partitionen `types`, `log` (Sinks für Konsole, Datei `FileSink` und Ringpuffer `RingSink`), `check`, `version`, `events` (`EventBus` mit Abonnements, sofort oder gesammelt zugestellt); interne Partition `console` stellt die Windows-Konsole auf UTF-8 und öffnet Log-Dateien mit UTF-8-Pfad (`console_windows.cpp`/`console_posix.cpp`) | vorhanden |
| `ngine.math` | `ngine::math` | Eigene Mathematik: `Vec3`, `DVec3`, `Mat4`, `Quat` …, Projektionen und Blickmatrix nach den Konventionen der Engine, `Affine` mit 64-Bit-Verschiebung und `decompose()` ([ADR 0025](adr/0025-own-math-mixed-precision.md)), Strahlen und Schnitte für Treffertests (`:ray`, R2.3) | vorhanden |
| `ngine.memory` | `ngine::memory` | CPU-Allokatoren als `std::pmr::memory_resource` (`LinearAllocator`, `FrameAllocator`, `PoolAllocator`, `ObjectPool`) und Budget pro Kategorie | vorhanden |
| `ngine.jobs` | `ngine::jobs` | Job-System mit Work-Stealing, `Counter`, `TaskGraph`, `parallel_for` ([ADR 0015](adr/0015-own-job-system.md)) | vorhanden |
| `ngine.profile` | `ngine::profile` | Profiling-Zonen, Frame-Marken, Plots, GPU-Zeitleisten mit nachgereichten Zeitstempeln; Adapter für Tracy, Makros in `<ngine/profile.hpp>` ([ADR 0016](adr/0016-profiling-macros.md)) | vorhanden |
| `ngine.filesystem` | `ngine::filesystem` | Dateien lesen und schreiben (atomar über temporäre Datei), Benutzerordner, Ordner der Programmdatei (`executable_dir()`), Ordner auflisten, Pfade normalisieren, `FileWatcher` über Polling (R2.4, [ADR 0034](adr/0034-hot-reload-polling-slang-runtime.md)); Pfade als UTF-8, Plattformcode in `platform_linux.cpp`/`platform_windows.cpp` | vorhanden |
| `ngine.reflect` | `ngine::reflect` | Typinformationen (`TypeRegistry`, `TypeInfo` mit Index der Registrierung, Felder mit Bereich und Hinweis für den Editor, Enums mit Namen, `TypeOps`, Merkmal `transient` für berechnete Komponenten) über eine Builder-API ([ADR 0018](adr/0018-own-reflection.md)) | vorhanden |
| `ngine.serialize` | `ngine::serialize` | JSON (`json::Value`, `parse`, `write`), Binärformat (`BinaryWriter`/`BinaryReader`) und beides für reflektierte Typen ([ADR 0020](adr/0020-scene-format-json.md)) | vorhanden |
| `ngine.world` | `ngine::world` | ECS-Adapter für flecs: `World`, `Entity`, `Query`, Hierarchie, `Schedule` für Systeme ([ADR 0019](adr/0019-systems-on-job-system.md)), Szenen speichern und laden (JSON oder binär `.nscene`, R2.5), Prefabs mit Instanzen und Überschreibungen (`:prefab`, [ADR 0037](adr/0037-prefabs-field-overrides.md); seit R4.4 entfernte Knoten und Komponenten, verschachtelte Instanzen mit `nested_instances()` und `prefab_layout()`, [ADR 0048](adr/0048-prefab-removals-nested-instances.md)); `Transform`, `WorldTransform` und `update_transforms()` nur für geänderte Teilbäume ([ADR 0025](adr/0025-own-math-mixed-precision.md)), `world_affine()`; Terrain als Komponente (`:terrain`, R3.1: Beschreibung `Terrain` in der Szene, Laufzeitdaten in der transienten `TerrainState`, `update_terrains()` erzeugt und meshet in Jobs; seit R3.2 Form `Procedural` mit Startwert, `generator_desc()`; seit R3.3 endlose Terrains mit `streaming`, `view_distance` und `detail`, Beobachter über die Komponente `TerrainObserver` und `TerrainUpdate`; seit R3.4 Deltas in `TerrainData`, `edit_terrain()`, `raycast_terrain()`, `restore_terrain()`, `terrain_deltas()`/`set_terrain_deltas()` und Regionen-Dateien neben der Szene über `Terrain::deltas`, `save_terrain_deltas()`, `load_terrain_deltas()`); seit R4.1 Phasen für Systeme (`Phase::Fixed`, `Frame`, `Late`, `SystemOptions::after`), `Time` als Wert der Welt (`World::time()`), Befehlspuffer `Commands` als erster Parameter eines Systems (`:commands`) und die Spielschleife `Simulation` mit festem Zeitschritt, Pause, Zeitlupe, Einzelschritt und Interpolation für Entities mit `Interpolated` (`:simulation`, [ADR 0044](adr/0044-game-loop-phases-fixed-step-commands.md); seit R5.3 mit Versatz der Darstellung `Interpolated::offset`); seit R4.2 Stufen nach den Systemen jedes festen Schritts (`Simulation::add_fixed_stage()`, z. B. die Physik) und Zeiten in `SimulationStats`; seit R4.3 die Materialtabelle des Terrains (`:terrain_materials`: `TerrainMaterials`, `standard_terrain_materials()`, Lesen und Schreiben als JSON über die Reflection); seit R6.5 Vegetation (`:vegetation`: Komponente `Vegetation`, `VegetationTable` mit `VegetationKind` und `GrassDesc`, `standard_vegetation()`, `plant_rules()`, `plant_desc()`, Lesen und Schreiben als JSON; Pflanzen je Chunk in `TerrainData::plants` mit `PlantSource`, Tabelle über `TerrainUpdate::vegetation`, [ADR 0060](adr/0060-vegetation-deterministic-distribution.md)); Speicher von flecs im Budget `Category::World` | vorhanden |
| `ngine.asset` | `ngine::asset` | Ressourcen-Schicht: `load_gltf()` liefert `Model` (Meshes mit festem Eckpunktformat, Materialien nach Metallic-Roughness, Texturen, Bilder, Knoten) in reinen CPU-Daten, `decode_image()` RGBA8, Normalen, Tangenten und Kugeln erzeugen, Mip-Ketten auf der CPU (`mip_chain()`); Adapter `gltf_fastgltf.cpp` und `image_stb.cpp` ([ADR 0027](adr/0027-gltf-assets-material-store.md)). Seit R2.4 `AssetId`, `AssetRef` und `AssetDatabase` mit `.meta`-Dateien (`:database`), `ResourceManager` mit `Handle<T>`, Laden im Hintergrund über `ngine.jobs` (seit R6.7 auch für andere Nutzer über `jobs()`) und Neuladen samt Abhängigkeiten (`:resources`, [ADR 0033](adr/0033-asset-ids-meta-resource-manager.md)). Seit R2.5 gekochte Modelle (`:cooked`: Binärformat, `AssetCache` mit Stempeln der Quellen, `decode_ktx2()` nach BC7 oder RGBA8, Adapter `ktx_libktx.cpp`), Lader mit Bereitschaft (`ready`, TD-30), Assets der Art `Prefab` ([ADR 0036](adr/0036-cooked-assets-ktx2-cache.md)); seit R4.3 die Art `TerrainMaterials` (`.terrain-materials`) und gekochte Einzeltexturen (`CookedImage`, `AssetCache::load_texture()`/`store_texture()`, `ImageCooker`); seit R4.6 Skins, Clips und Gewichte (`SkinVertex`, `Skin`, `Animation` im `Model`, gekochtes Format Version 3), Abtasten und Paletten ohne GPU (`:skin`: `sample_channel()`, `node_matrices()`, `skin_palette()`, `fit_skinned_meshlets()` vergrößert die Hüllen der Meshlets auf alle Posen der Clips) und die Art `AnimGraph` (`.animgraph`); seit R6.5 die Art `Vegetation` (`.vegetation`) | vorhanden (ab R1.3) |
| `ngine.cook` | `ngine::cook` | Asset-Pipeline: glTF zu gekochten Modellen (`cook_model()`, `cook_all()`, `model_cooker()` für den Lader des Renderers), Tangenten nach MikkTSpace (`tangents_mikktspace.cpp`), Bilder zu KTX2 mit Basis Universal (`encode_ktx2()`, Adapter `ktx_encode.cpp`), Kochen im Hintergrund über `ngine.jobs` mit Fortschritt (`BackgroundCook`, R3.4), Einzeltexturen zu KTX2 mit BC7 (`cook_image()`, `image_cooker()`, R4.3); nur Editor, Werkzeug `ngine_cook` und Tests linken es ([ADR 0036](adr/0036-cooked-assets-ktx2-cache.md)) | vorhanden (ab R2.5) |
| `ngine.meshlet` | `ngine::meshlet` | Meshlets ohne GPU (R3.5): `Meshlet` mit höchstens 64 Eckpunkten und 124 Dreiecken, Hüllkugel und Normalenkegel; `build()` teilt ein Netz wie einen k-d-Baum und sortiert seine Indizes um, `compute_bounds()`, `valid()`, `local_data()` für Mesh Shader ([ADR 0043](adr/0043-gpu-driven-meshlets.md)). Genutzt von `ngine.voxel` (Netze der Chunks), `ngine.asset` (Teilnetze), `ngine.cook` (meshoptimizer) und `ngine.render` | vorhanden (ab R3.5) |
| `ngine.voxel` | `ngine::voxel` | Voxel-Terrain ohne GPU (Vektoren aus `ngine.math`): Dichtefeld (`Grid`, 8-Bit-Dichte und Material), Surface Nets (`Mesher`), Pinsel und Strahltest ([ADR 0021](adr/0021-surface-nets-8bit-density.md)); seit R3.1 Chunks (`:chunk`: `ChunkCoord`, `Chunk` mit einheitlichem Wert, `ChunkStore` mit Vormerkung geänderter Chunks, `gather()` mit Randschicht), nahtloses Meshing einzelner Chunks (`Mesher::build_chunk()`) und Meshing und Füllen über `ngine.jobs` (`:meshing`), Pinsel und Strahltest auf dem `ChunkStore` ([ADR 0038](adr/0038-terrain-chunks-shared-geometry.md)); seit R3.2 deterministisches Rauschen (`:noise`: Simplex 2D/3D, fBm, Ridged) und der Generator aus Regeln (`:generator`: `Generator`, `generate_chunks()` in Jobs, `checksum()`), Gewichte der Materialien je Eckpunkt mit Palette pro Netz ([ADR 0039](adr/0039-deterministic-noise-rule-generator.md), [ADR 0040](adr/0040-terrain-materials-weights-triplanar.md)); seit R3.3 LOD (`:lod`: `LodLayout`, `select_lod()`, `LodMesher` und `mesh_leaves()` über Stufengrenzen) und Streaming (`:streaming`: `Streamer` mit Jobs, Budget und Übernahme in einem Schritt, [ADR 0041](adr/0041-lod-octree-surface-nets-streaming.md)); seit R3.4 Deltas gegenüber der Grundwelt (`:delta`: `ChunkDelta`, `TerrainDeltas` mit Momentaufnahmen, `apply_deltas()` für alle Stufen, Regionen-Dateien), Pinsel Ebnen und Bemalen, Strahltest über das `LodLayout` ([ADR 0042](adr/0042-terrain-deltas-region-files.md)); seit R5.4 der Index der groben Stufen (`CoarseDeltas`, mit der Tabelle als `DeltaState` geteilt, TD-41, [ADR 0054](adr/0054-terrain-deltas-over-network.md)); seit R6.5 die Verteilung der Pflanzen (`:vegetation`: `PlantRule`, `PlantDesc`, `Plant`, `place_plants()` aus den Samples eines Chunks und seiner Nachbarn, `checksum()`, [ADR 0060](adr/0060-vegetation-deterministic-distribution.md)) | vorhanden (ab D1) |
| `ngine.physics` | `ngine::physics` | Physik (R4.2, PHYS-01, PHYS-02, PHYS-04): Jolt in doppelter Genauigkeit hinter `PhysicsWorld` (nur die interne Partition `ngine.physics:jolt` und die Dateien `jolt_world.cpp`, `jolt_characters.cpp`, `jolt_terrain.cpp`, `jolt_queries.cpp` kennen Jolt, seit R5.1), Komponenten `RigidBody` und `Collider` (Kugel, Quader, Kapsel, konvexe Hülle, Dreiecksnetz über eine `ShapeSource`) in der Reflection, feste Ebenen mit `layers_collide()`; Abgleich mit der Welt vor jedem Schritt und Rückschrieb in `Transform` und `RigidBody`, Schritt als Stufe der festen Simulation (`add_to()`), Jolts Jobs auf `ngine.jobs`; Abfragen `raycast()`, `raycast_all()`, `shape_cast()`, `overlap()` mit `QueryFilter`; Ereignisse `ContactBegan`, `ContactEnded`, `TriggerEntered`, `TriggerLeft` sortiert über den `EventBus`; `checksum()` für Tests ([ADR 0045](adr/0045-physics-jolt-double-precision.md)). Seit R4.3 (VOX-08, PHYS-03) Kollision des Terrains aus den Netzen der Chunks der Stufe 0 um Anker, gebaut in Jobs, mit Einfrieren ohne Form (`PhysicsSettings::terrain_radius`, `wait_for_terrain`, `is_frozen()`, `terrain_shapes()`), Material pro Dreieck mit Reibung aus der Tabelle (`set_terrain_materials()`, `RayHit::material`), Spielfiguren über `CharacterController` und `CharacterMotion` (Jolts `CharacterVirtual` nur im Adapter) mit den Ereignissen `CharacterLanded` und `CharacterStep` ([ADR 0046](adr/0046-terrain-collision-character-virtual.md)). Seit R5.3 Modus für Clients (`PhysicsSettings::remote`: nur Figuren mit `Predicted` bewegen sich, alles andere folgt kinematisch seinem Transform) und eine Figur einzeln lesen, setzen und rechnen (`CharacterSnapshot`, `character_snapshot()`, `set_character()`, `step_character()` ohne Ereignisse, [ADR 0053](adr/0053-commands-prediction-reconciliation.md)). Seit R6.5 Stämme der Pflanzen als Kapseln in den Formen der Stufe 0 (Verbund aus Netz und Kapseln, `TerrainChunkShape::trunks`, [ADR 0060](adr/0060-vegetation-deterministic-distribution.md)) | vorhanden (ab R4.2) |
| `ngine.audio` | `ngine::audio` | Audio (R4.5, AUD-01, AUD-02): eigener `Mixer` im Thread des Geräts (256 Stimmen, 64 hörbar, virtuelle Stimmen, lineares Resampling, Busse `Master`, `Music`, `Effects`, `Ambient`, `Interface`, Rampen, weicher Begrenzer), Befehle und Meldungen über `SpscQueue` ohne Sperren (`:queue`, `:mixer`); `AudioDevice` mit miniaudio (`miniaudio.cpp`, nur hier und in `miniaudio_impl.cpp` bekannt) oder `NullDevice` im Echtzeit-Takt bzw. blockweise für Tests (`:device`); Dekodieren von WAV, FLAC, MP3 (miniaudio) und Ogg Vorbis (stb_vorbis) (`:decoder`), Ströme ab fünf Sekunden über einen eigenen Thread mit `SampleRing` pro Stimme (`:stream`); Assets `Sound` und `SoundSet` (`.soundset`, zufällige Wahl mit Streuung) mit `register_loaders()` (`:sound`); `AudioEngine` als Fassade mit Stimmen, Bussen und Statistik (`:engine`); Abschwächung, Panning mit gleicher Leistung und Doppler (`:spatial`); Komponenten `AudioSource` und `AudioListener` (`:components`) und `AudioSystem`, das sie pro Bild relativ zum Hörer mischt und Einmal-Klänge spielt (`:system`). `NGINE_WITH_AUDIO=OFF` baut nur das Null-Gerät ([ADR 0049](adr/0049-audio-own-mixer-miniaudio.md)) | vorhanden (ab R4.5) |
| `ngine.animation` | `ngine::animation` | Animation (R4.6, ANIM-01, ANIM-02): Skelett und Clips eines Modells als Ressource `Rig` mit `register_loaders()` (aus dem Cache oder glTF), `Pose`, `sample()`, `blend()` (nlerp), `palette()` als 3×4-Matrizen `JointMatrix` (`:rig`); Automat als Asset `AnimGraph` (`.animgraph`, JSON mit Parametern `float`, `bool`, `trigger`, Zuständen mit Clip oder 1D-Blend und Ereignissen, Übergängen mit Bedingungen, Dauer und `after_end`, `parse_anim_graph()`, `register_graph_loader()`, `:graph`); `StateMachine` ohne Welt und Sperren mit weicher Überblendung und eingefrorener Pose bei Übergängen mitten in einer Überblendung (`:machine`); Komponente `Animator` mit `PoseMode` `Visible`, `Always`, `Never` und Ereignis `AnimationEvent` (`:components`); `AnimationSystem` rechnet Automaten, Posen und Paletten pro Bild in Jobs, schickt Ereignisse sortiert über den `EventBus` und schreibt nichts in die Welt (`:system`, [ADR 0050](adr/0050-animation-gpu-skinning.md)) | vorhanden (ab R4.6) |
| `ngine.script` | `ngine::script` | C#-Scripting: `ScriptRuntime` (`:runtime`) startet .NET 10 über hostfxr, lädt Skripte in einen entladbaren Kontext, Aufrufe in beide Richtungen ([ADR 0023](adr/0023-dotnet-hosting-hostfxr.md)); Plattformcode in `native_linux.cpp`/`native_windows.cpp`, verwalteter Teil `NGine.Scripting` unter `engine/script/managed/`. Seit R4.4 C#-Bindings aus der Reflection (`:bindings`, Werkzeug `ngine_bindgen`, Prüfung der Anordnung beim Start), die Tabelle `NativeApi` für Welt, Eingabe, Physik und Terrain, Skript-Klassen als Typen der Registry mit Umzug beim Neuladen, Lauf als feste Stufe vor der Physik und als Stufe des Bildes, Ereignisse der Physik (seit R4.6 auch Parameter, Zustand und Ereignisse der Animation); `ScriptSystem` (`:system`) baut `assets/skripte` mit `dotnet build` im Hintergrund (`ScriptBuilder`, Meldungen als `Diagnostic`), beobachtet den Ordner und lädt neu ([ADR 0047](adr/0047-script-components-bindings-hot-reload.md)). Seit R5.5 ist jedes `ScriptSystem` eine Domäne der Laufzeit mit Rolle (`Local`, `Server`, `Client`), Ereignisse vom Server als `OnNetEvent`, `Input.For()` und Warnung beim Schreiben replizierter Komponenten auf Clients ([ADR 0055](adr/0055-listen-server-script-worlds-net-events.md)) | vorhanden (ab D2) |
| `ngine.net` | `ngine::net` | Netzwerk-Transport: `Transport` mit Verbindungen, zuverlässigen und unzuverlässigen Nachrichten über UDP; Adapter für GameNetworkingSockets in `transport_gns.cpp` ([ADR 0024](adr/0024-networking-gns-snapshots.md)) | vorhanden (Durchstich D3) |
| `ngine.replication` | `ngine::replication` | Replikation der Welt: `Schema` aus den markierten Komponenten der Reflection, Schnappschüsse als Delta gegen den bestätigten Stand mit Relevanz und Budget pro Client (`SnapshotEncoder`), Spiegel mit Interpolation auf dem Client (`Mirror`), `Server` und `Client` über einem `Transport` ([ADR 0024](adr/0024-networking-gns-snapshots.md), [ADR 0052](adr/0052-replication-deltas-relevance.md)); seit R5.1 Nachrichten des Spiels in `:input`: seine Figur (`encode_possess()`), seit R5.3 nummerierte Befehle pro festem Schritt (`Command`, `encode_commands()`, geprüft über `ActionMap::hash()` und `limit_command()`), die Warteschlange des Servers (`CommandQueue`) und der Stand des Besitzers (`OwnerState`, `encode_owner()`); `:prediction` mit `Predictor` (Ring der Befehle, Abgleich, Neurechnen über Rückrufe, Versatz der Darstellung) und `Mirror::set_predicted()` für die eigene Figur ([ADR 0053](adr/0053-commands-prediction-reconciliation.md)); seit R5.4 `:terrain` mit der Nachricht `Terrain` (`encode_terrain()`), `TerrainSender` (Zeiger pro Client und Chunk, Vorrang nach Abstand, Budget, „Umgebung vollständig“) und `TerrainReceiver` (Deltas über `world::restore_terrain()`, vorhergesagte Pinsel bis zur Bestätigung, [ADR 0054](adr/0054-terrain-deltas-over-network.md)); Kodierung der Schnappschüsse in `encoder.cpp` und `mirror.cpp`, gemeinsame Bausteine in `:wire` (nicht exportiert) | vorhanden (Ausbau R5) |
| `ngine.platform` | `ngine::platform` | Fenster und Ereignisse über SDL3 (Tasten nach Scancode mit Loslassen, Texteingabe, Fokus, Maus mit relativem Modus und Zeigerform, Zwischenablage, Bildschirmskalierung, Rückruf zum Zeichnen beim Ziehen des Fensters; seit R4.1 Gamepads nach dem Xbox-Schema von SDL3 mit Anstecken, Abziehen, Tasten, Sticks und Triggern); seit R4.4 externe Programme mit gesammelter Ausgabe (`:process`, `run_process()`, Adapter `process_posix.cpp` und `process_windows.cpp`). Ohne `NGINE_WITH_WINDOW` baut es ohne SDL3 nur die Typen der Ereignisse (`window_null.cpp`, `Window::create()` meldet einen Fehler) | vorhanden |
| `ngine.input` | `ngine::input` | Eingabe als Aktionen (R4.1, PLAT-02): `ActionMap` bildet Tasten, Maustasten, Mausachsen, Gamepad-Tasten und -Achsen auf benannte Aktionen ab (`Button`, `Axis`, `Axis2`, tote Zone, Empfindlichkeit, Begrenzung, Raten pro Sekunde), Belegung als JSON über die Reflection (`assets/eingabe/standard.input`, Assets der Art `Input`), `ActionState` mit Wert und Flanken pro Bild und gesammelten Flanken für die feste Simulation (`fixed()`, `end_fixed_step()`); braucht nur die Ereignistypen von `ngine.platform`, kein Fenster | vorhanden (ab R4.1) |
| `ngine.rhi` | `ngine::rhi` | API-unabhängige Schnittstelle: Device, Texture (Verwendungen, bindlose Indizes), Buffer (Geräteadresse, GPU- oder CPU-Speicher), Sampler (mit Anisotropie), Shader, Grafik-Pipeline (Tiefenvergleich, Tiefenversatz, Überblenden, auch nur mit Tiefe) und Compute-Pipeline, CommandList mit Barrieren über `ResourceState`, Scissor, Push Constants, Zeichnen, Dispatch und Zeitstempeln; `upload()` über Staging, für Texturen mit Mip-Stufen von der GPU; `upload_async()` mit `UploadTicket` über eine eigene Transfer-Queue, wo es eine gibt (R2.4, [ADR 0035](adr/0035-transfer-queue-concurrent-sharing.md)), auch für blockkomprimierte Texturen (BC7, `Capabilities::bc_compression`, R2.5); Rücklesen über Puffer im Speicher `CpuRead` (`copy_texture_to_buffer()`, `Buffer::read()`); Zeitstempel der GPU ohne Warten (`calibrated_timestamp()`); `Capabilities` mit den optionalen `Features` der GPU ([ADR 0026](adr/0026-render-graph-bindless.md)); seit R6.2 ein zweites Farbziel je Pass (`RenderingDesc::second_color`, `GraphicsPipelineDesc::second_color_format`) und das Format `RG16Float` für Bewegungsvektoren; seit R6.4 3D-Texturen (`TextureDesc::depth`, eine Stufe, Lesen und Storage, bindlos als `Texture3D` und `RWTexture3D` auf denselben Bindungen); seit R6.6 Beschleunigungsstrukturen für Ray Queries ([ADR 0061](adr/0061-raytracing-rhi-global-illumination.md)): `AccelerationStructure` (Bottom, Top) mit Geräteadresse, `BlasTriangles`, `AccelerationInstance` (64 Bytes) mit `instance_*`-Schaltern, `Device::blas_sizes()`, `tlas_sizes()`, `create_acceleration_structure()`, `CommandList::build_blas()`, `build_tlas()`, `acceleration_barrier()`, Zustand `AccelerationInput` und `Capabilities::acceleration_scratch_alignment`; seit R6.8 `BlendMode::Premultiplied` (vormultipliziertes Alpha für Partikel) | vorhanden |
| `ngine.rhi.vulkan` | `ngine::rhi_vulkan` | Vulkan-Backend (Pflicht 1.3, optional 1.4, Mesh Shader, Raytracing; [ADR 0017](adr/0017-platform-baseline-feature-tiers.md)) mit volk und VMA; exportierte Partition `requirements` (Auswertung der Anforderungen, ohne GPU testbar) und `headless_surface()` für Tests, interne Partitionen `common`, `context` (Timeline, Löschliste, bindloser Satz), `instance`, `physical_device`, `resources`, `command_list`, `upload`, `swapchain`; seit R6.2 ist `independentBlend` Pflicht (Farbziele mit eigenem Überblenden), seit R6.3 Wellen-Operationen (Subgroup Arithmetic) im Fragment-Shader; seit R6.6 verlangt die Stufe Raytracing `VK_KHR_acceleration_structure`, `VK_KHR_ray_query` und `shaderInt64` und schaltet sie ein, Strukturen in `resources` und Bau in `command_list` | vorhanden |
| `ngine.render` | `ngine::render` | Renderer (Laufzeit-Schicht, kennt die RHI, nie Vulkan): `RenderGraph` mit Passes, importierten und transienten Ressourcen, Plan ohne GPU (`compile()`), `TexturePool` ([ADR 0026](adr/0026-render-graph-bindless.md)); `GpuProfiler` mit einer GPU-Zone pro Pass (seit R4.6 auch ohne Tracy mit Zeiten je Pass, `pass_times()`, `grouped_pass_times()`, `pass_report()`, TD-45); Komponenten `Camera`, `MeshRenderer` (Verweise über `AssetRef`, R2.4), `DirectionalLight`, `PointLight` und `SpotLight`, `MeshStore`, `MaterialStore`, gemeinsame Geometriepuffer (`GeometryBuffer` mit `RangeAllocator`, R3.1, TD-23), `TerrainMeshes`, `Renderer` (Schatten der Sonne über Kaskaden, PBR vorwärts mit Lichtliste in ein HDR-Ziel, Terrain mit PBR, Schatten und Auswahl seit R3.1, seit R3.2 mit Materialtabelle `TerrainMaterial` und triplanaren Texturen über `set_terrain_materials()`, Tone Mapping, Debug-Linien, Auswahl per Klick über einen ID-Puffer, Kamera von außen über `camera_override`, Modelle über den Ressourcen-Manager, `reload_shaders()`), `GpuModel`, `upload_model()`, `register_loaders()` (seit R2.5 mit `ModelLoading`: erst aus dem Cache, dann kochen, dann aus den Quellen; BC7-Texturen, wo die GPU sie kann), Lader für einzelne Texturen `ColorTexture` (sRGB) und `DataTexture` (linear, R3.2) und `spawn_model()` ([ADR 0027](adr/0027-gltf-assets-material-store.md), [ADR 0028](adr/0028-lights-cascaded-shadows.md)). Das Innenleben (Zustand `RendererCore` hinter `Renderer::Impl`, Draws) steht seit R3.2 in der internen Partition `:renderer_detail`, verteilt auf `renderer.cpp`, `pipelines.cpp`, `passes.cpp`, `terrain_pass.cpp` und `textures.cpp` (TD-36). Seit R3.5 GPU-getrieben ([ADR 0043](adr/0043-gpu-driven-meshlets.md)): Meshlet-Daten in `MeshStore` und `TerrainMeshes`, Partition `:culling` (`GpuMeshlet`, `GpuInstance`, `GpuView`, `frustum_planes()`, `pack_meshlets()`, Größe des Hi-Z), Instanzen und Gruppen, Prüfen und Hi-Z in `driven.cpp`, Mesh-Shader-Pfad und Rückfallpfad mit indirekten Draws (`use_mesh_shaders`, `occlusion_culling`), Statistik der GPU in `RenderStats`; der `TexturePool` gibt Texturen nach ihrem letzten Pass zurück (TD-16); seit R4.3 Aussehen des Terrains aus der Materialtabelle der Welt (`terrain_materials_from()`) und Texturen aus Bilddateien gekocht aus dem Cache (`ModelLoading::cook_image`); seit R4.6 Skinning auf der GPU (`skinning.cpp`, Shader `skinning.slang`): Netze mit Skin und einem Animator mit Pose verformt ein Compute-Pass vor allen anderen in eigene Bereiche des `GeometryBuffer` (einer je Instanz und Frame im Flug), `set_animation()`, Zähler `skinned` und `skinned_vertices` in `RenderStats`; seit R6.1 dauerhafte Instanzen (`InstanceTable` in `:instances`, feste Plätze, Änderungen je Frame im Flug, Gruppen nur bei neuer Struktur, Lage relativ zum Anker `next_anchor()` mit `GpuFrame::anchor_offset`), durchsichtige Netze als Kategorien `Blend` im GPU-getriebenen Weg (`draw_blend()`, je Teilnetz sortiert, Schatten mit Alpha-Maske) und Qualitätsstufen (`Quality`, `RenderSettings` in `:settings`, `apply_settings()`) ([ADR 0056](adr/0056-persistent-instances-anchor-quality-levels.md)); seit R6.2 Bildaufbau ([ADR 0057](adr/0057-taa-motion-vectors-post-chain.md)): Bewegungsvektoren als zweites Farbziel des Vorwärts-Passes (`GpuInstance` mit Lage und Eckpunkten des letzten Bildes, `GpuFrame` mit Sicht des letzten Bildes und Jitter), TAA, Bloom und automatische Belichtung als Compute-Passes in `post_pass.cpp`, Farbkorrektur über eine 3D-LUT im Tone Mapping, Partition `:post` (Jitter nach Halton, Belichtung aus EV, LUT ohne GPU, Namen der Passes), Komponente `PostProcess` an der Kamera und Schalter `temporal_aa`, `sharpen`, `bloom`, `bloom_levels`, `auto_exposure`, `show_motion` am `Renderer`; seit R6.3 Lichter im Dunkeln ([ADR 0058](adr/0058-froxel-grid-shadow-atlas.md)): Partition `:clusters` (`ClusterGrid`, Zellen, `light_touches()`, `assign_lights()`), Partition `:local_shadows` (`GpuShadowView`, `LocalShadowSettings`, Kacheln im Atlas, `select_shadow_lights()`, Matrizen, `flicker_factor()`), Pässe „Lichter einsortieren“ und „Schatten (Lichter)“ in `lights_pass.cpp`, Felder `cast_shadows`, `shadow_priority` und `flicker` an `PointLight` und `SpotLight`, `MeshRenderer::cast_shadows`, Schalter `clustered_lights`, `show_light_count`, `local_shadows` und `world_time` am `Renderer`, Mittelwerte im `GpuProfiler`; seit R6.4 Himmel, Tag-Nacht und Nebel ([ADR 0059](adr/0059-atmosphere-time-of-day-volumetric-fog.md)): Partition `:sky` (Komponenten `TimeOfDay`, `Atmosphere`, `Celestial`, Sonne und Mond, `apply_time_of_day()`, `create_sky()`, `set_time_of_day()`, `TimeOfDayFollower`, Nebel und sphärische Harmonische ohne GPU), Pässe der Atmosphäre und des Nebels in `sky_pass.cpp`, Schalter `sky`, `fog`, `fog_cells`, `fog_temporal`, `fog_local_lights` am `Renderer`; seit R6.5 Vegetation und Wind ([ADR 0060](adr/0060-vegetation-deterministic-distribution.md)): Partition `:vegetation` (Komponente `Wind`, `wind_frame()`, `wind_bend()`, `build_plant_model()`, `plant_distance()`, `grass_slots()`), Instanzen der Pflanzen und Pass „Gras“ in `vegetation_pass.cpp`, Flags `instance_wind` und `instance_fade`, Schalter `vegetation`, `grass`, `wind` mit Weiten und Dichten am `Renderer`, seit R6.6 Pflanzen in Blöcken je Chunk (`InstanceTable::keep_block()`, `begin_block()`, `end_block()`; TD-70); seit R6.6 Raytracing und globale Beleuchtung ([ADR 0061](adr/0061-raytracing-rhi-global-illumination.md)): Partition `:raytracing` (`RayTable` mit BLAS je Teilnetz, Chunk und Figur, Budget und alten Fassungen, `GpuRayRecord`, Masken, Rechnungen der Probes ohne GPU, `ray_pass_names`, `is_ray_pass()`), Strukturen, TLAS und Probes in `raytracing_pass.cpp`, Verdeckung in `occlusion_pass.cpp`, Shader `rt.slang`, `raytracing.slang`, `gi.slang`, `probes.slang`, `occlusion.slang` und die Varianten `*_rt.slang`, Schalter `ray_tracing`, `ray_distance`, `blas_budget`, `soft_shadows`, `soft_shadow_distance`, `soft_shadow_rays`, `sun_angle`, `ambient_occlusion`, `ao_*`, `global_illumination`, `gi_*`, `show_occlusion`, `show_indirect` am `Renderer`, Zähler in `RenderStats`; seit R6.7 ruhiges Bild und Auflösung ([ADR 0062](adr/0062-denoiser-upscaling-impostors.md)): Denoiser für Verdeckung und indirektes Licht (`denoise.slang`, Pässe in `occlusion_pass.cpp`, `denoise_pass_names`, `is_denoise_pass()`), geschichtete Strahlen der Probes (`stratified_direction()`, `stratified_offset()`), Hochskalieren im TAA mit `scene_extent()`, `upscale_jitter_phases()` und `DynamicResolution` in `:post`, Partition `:impostors` (`bake_impostor()`, schrittweise mit `begin_impostor()` und `bake_impostor_view()`, `ImpostorAtlas`, halb-oktaedrische Richtungen) mit Backen in Jobs und Pass „Impostors“ in `impostor_pass.cpp` und `impostor.slang`, Schalter `denoise`, `denoise_passes`, `denoise_history`, `resolution_scale`, `dynamic_resolution`, `gpu_target_ms`, `min_resolution_scale`, `gpu_time`, `impostors`, `impostor_distance` am `Renderer`; seit R6.8 Feuer, Spuren und Kamera ([ADR 0063](adr/0063-gpu-particles-decals-light-masks-camera-effects.md)): Komponenten `ParticleEmitter` und `Decal` (repliziert), `SpotLight::cookie`, `cookie_texture` und `ies`, `PointLight::ies`, Felder der Kameraeffekte in `PostProcess`; Partition `:effects` (Flipbooks, Atlas der Decals, Lichtmasken, Linsenschmutz, `ParticleAllocator`, `particles_emitted()`, Fächer der Tiefe, `GpuDecal`, `parse_ies()`, `bake_ies()`, `circle_of_confusion()`, Namen der Pässe), Partikel in `particle_pass.cpp` und `particles.slang`, Decals, Lichtmasken und Kameraeffekte in `effects_pass.cpp`, `lighting.slang` und `camera.slang`, Lader `LightProfileTexture` für `.ies`-Dateien (darum hängt `ngine.render` an `ngine.filesystem`), Schalter `particles`, `particle_budget`, `soft_particles`, `decals`, `light_masks`, `camera_effects`, `dof_samples`, `motion_blur_samples` am `Renderer` | vorhanden (ab R1.2) |
| `ngine.shaders` | `ngine::shaders` | Eingebaute Slang-Shader als SPIR-V (Dreieck, Voxel-Test für die RHI, Terrain, Vollbild-Kopie, Testmuster als Compute, PBR mit gemeinsamer Beleuchtung `lighting.slang`, Schatten, Debug-Linien, Tone Mapping, Editor-UI; seit R6.2 TAA `taa.slang`, Bloom `bloom.slang` und Histogramm mit Belichtung `exposure.slang` als Compute; seit R6.3 Zellen der Lichter `clusters.slang` als Compute, Schatten aus dem Atlas in `lighting.slang`); `bindless.slang` für den gemeinsamen Descriptor-Satz | vorhanden |
| `ngine.shader_compiler` | `ngine::shader_compiler` | Slang-Shader zur Laufzeit nach SPIR-V übersetzen (`Compiler`, Hot Reload); Adapter für die Slang-Bibliothek in `compiler.cpp`; nur Editor und Tests linken es ([ADR 0034](adr/0034-hot-reload-polling-slang-runtime.md)) | vorhanden (ab R2.4) |
| `ngine.editor_ui` | `ngine::editor_ui` | Editor-UI: Adapter für Dear ImGui mit Docking (`:context`, `:widgets`; nur `context.cpp` und `widgets.cpp` kennen ImGui), Zeichenliste in Engine-Typen (`:draw`), `UiRenderer` als Pass im Render-Graph über die RHI (`:pass`), Log-Konsole (`:console`) und Viewport-Größe (`:viewport`), Zeichnen von Linien, Formen und Text in die Zeichenliste eines Fensters (R2.3); ohne Fenster und GPU testbar ([ADR 0029](adr/0029-editor-imgui-over-rhi.md)) | vorhanden (ab R2.1) |
| `ngine.edit` | `ngine::edit` | Editor-Logik ohne UI und GPU: `SceneDocument` mit stabilen Entity-Kennungen, Verlauf (`CommandStack`) und Datei, Befehle mit reflektierten Werten (`:commands`), Auswahl, Modelle für Szenenbaum und Inspector; Ereignisse über `events::EventBus` ([ADR 0030](adr/0030-undo-commands-reflected-values.md)); Gizmos und `ViewCamera` (`:gizmo`, [ADR 0031](adr/0031-gizmos-own-math-ui-draw-list.md)), Spielen über eine Sicherung im Dokument ([ADR 0032](adr/0032-play-in-editor-binary-snapshot.md)), Einfügen von Teilbäumen (`insert_entities()`, R2.4), Prefabs verknüpfen, aufbrechen und einfügen (`:prefabs`, R2.5), Terrain-Pinsel mit Befehlen über Deltas, ein Strich ein Schritt im Verlauf (`:terrain`: `TerrainBrushTool`, `terrain_edit()`, R3.4) | vorhanden (ab R2.2) |

Die Durchstiche D1 bis D3 haben die geplanten Module der Ausarbeitung angelegt. In R1 kommen
`ngine.math` (R1.1), der Renderer `ngine.render` (ab R1.2) und `ngine.asset` (R1.3) dazu, in R2
`ngine.editor_ui` (R2.1) und `ngine.edit` (R2.2) für den Editor, `ngine.shader_compiler` (R2.4) für Hot Reload und `ngine.cook` (R2.5) für die Asset-Pipeline.

```mermaid
flowchart BT
    core["ngine.core"]
    memory["ngine.memory"]
    jobs["ngine.jobs"]
    profile["ngine.profile<br/>(Tracy)"]
    platform["ngine.platform<br/>(SDL3)"]
    input["ngine.input"]
    input --> platform
    input --> serialize
    common --> input
    rhi["ngine.rhi"]
    vulkan["ngine.rhi.vulkan<br/>(volk, VMA)"]
    shaders["ngine.shaders<br/>(Slang)"]
    fs["ngine.filesystem"]
    reflect["ngine.reflect"]
    serialize["ngine.serialize"]
    world["ngine.world<br/>(flecs)"]
    physics["ngine.physics<br/>(Jolt)"]
    physics --> world
    physics --> jobs
    common --> physics
    animation["ngine.animation"]
    animation --> asset
    animation --> world
    animation --> jobs
    render --> animation
    script --> animation
    common --> animation
    audio["ngine.audio<br/>(miniaudio, stb_vorbis)"]
    audio --> world
    audio --> asset
    common --> audio
    script --> audio
    voxel["ngine.voxel"]
    meshlet["ngine.meshlet"]
    script["ngine.script<br/>(.NET über hostfxr)"]
    net["ngine.net<br/>(GameNetworkingSockets)"]
    replication["ngine.replication"]
    sandbox["Sandbox"]
    editor["Editor"]
    common["apps/common<br/>(GameWorld, Standardszene)"]
    editor_ui["ngine.editor_ui<br/>(Dear ImGui)"]
    edit["ngine.edit"]
    math["ngine.math"]
    render["ngine.render"]
    asset["ngine.asset<br/>(fastgltf, stb_image, KTX-Software)"]
    cook["ngine.cook<br/>(KTX-Software, MikkTSpace, meshoptimizer)"]
    cook --> asset
    cook --> jobs
    editor --> cook
    math --> core
    asset --> math
    asset --> fs
    asset --> jobs
    shader_compiler["ngine.shader_compiler<br/>(Slang)"]
    shader_compiler --> rhi
    editor --> shader_compiler
    render --> asset
    render --> world
    render --> shaders
    render --> fs
    world --> math
    voxel --> math
    voxel --> meshlet
    meshlet --> math
    asset --> meshlet
    voxel --> jobs
    world --> voxel
    fs --> core
    reflect --> core
    serialize --> reflect
    world --> serialize
    world --> jobs
    world --> fs
    memory --> core
    jobs --> memory
    jobs --> profile
    profile --> core
    platform --> core
    rhi --> core
    vulkan --> rhi
    shaders --> rhi
    render --> rhi
    sandbox --> render
    sandbox --> platform
    sandbox --> vulkan
    sandbox --> shaders
    sandbox --> world
    voxel --> core
    sandbox --> voxel
    script --> core
    sandbox --> script
    net --> core
    replication --> net
    replication --> world
    sandbox --> replication
    editor_ui --> render
    sandbox --> common
    editor --> common
    common --> render
    editor --> editor_ui
    editor --> edit
    edit --> world
    editor --> platform
    editor --> vulkan
```

Plattform und RHI kennen sich nicht. Sandbox und Editor verbinden sie: Sie übergeben der RHI eine
`SurfaceDesc`, deren Funktionen das Fenster bereitstellt ([ADR 0013](adr/0013-rhi-design.md)).
Ebenso kennen sich Plattform und Editor-UI nicht; der Editor übersetzt Ereignisse des Fensters in
Eingaben der UI (`apps/editor/input.cppm`).

### Feature-Stufen der GPU

Beim Start prüft das Vulkan-Backend jede GPU gegen die Mindestanforderung und erkennt die optionalen
Stufen ([ADR 0017](adr/0017-platform-baseline-feature-tiers.md)). Der Renderer fragt
`device.capabilities().features` ab und wählt danach seinen Pfad; Vulkan-Typen sieht er dabei nicht.

```mermaid
flowchart LR
    query["physical_device.cpp<br/>Vulkan abfragen"] --> support["DeviceSupport<br/>(einfache Daten)"]
    support --> evaluate["evaluate_device()<br/>:requirements"]
    evaluate -->|"fehlt etwas"| skip["GPU übersprungen,<br/>Log nennt das Fehlende"]
    evaluate -->|"genügt"| caps["Capabilities::features<br/>mesh_shader, ray_tracing"]
    caps --> renderer["Renderer wählt<br/>Pfad oder Rückfallpfad"]
```

`DeviceDesc::disabled_features` schaltet Stufen ab, auch wenn die GPU sie kann. So laufen Tests und
die Sandbox (`--baseline`) auf jeder Hardware auch über die Rückfallpfade.

### Geometrie und Puffer

Pipelines haben keine Vertex-Attribute. Der Vertex-Shader liest seine Eckpunkte selbst über die
Geräteadresse eines `Buffer` (Vertex Pulling, [ADR 0022](adr/0022-vertex-pulling-bda.md)); die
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

Seit R3.1 haben Netze keine eigenen Puffer mehr (TD-23, [ADR 0038](adr/0038-terrain-chunks-shared-geometry.md)):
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
Zugriffe und Layouts ([ADR 0026](adr/0026-render-graph-bindless.md)). Im Renderer übernimmt das der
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
([ADR 0012](adr/0012-64bit-world-coordinates.md)).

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
  unter einer festen Kennung (`generated_id()`) an ([ADR 0033](adr/0033-asset-ids-meta-resource-manager.md)).
- Push Constants eines Draws: Modellmatrix in drei Zeilen, die Adressen der Eckpunkte, der
  Frame-Daten (Kamera, Sonne, Himmel- und Bodenfarbe; ein Puffer pro Frame im Flug) und des
  Materialfelds sowie der Index des Materials. Texturen und Sampler stehen als bindlose Indizes im
  Material ([ADR 0027](adr/0027-gltf-assets-material-store.md)).
- Umgebungslicht aus Himmel- und Bodenfarbe (`Renderer::lighting`), diffus entlang der Normale und
  glänzend entlang der Spiegelung; bildbasiertes Licht kommt mit dem Himmel in R3. Sonne und
  weitere Lichter siehe unten.
- Undurchsichtige Materialien zuerst, Alpha-Maske über `discard`, durchsichtige danach ohne
  Sortierung (TD-20). Vier Pipelines: mit und ohne Überblenden, mit und ohne Rückseiten.
- GPU-Zonen: Der `GpuProfiler` schreibt vor und nach jedem Pass des Graphs einen Zeitstempel; die
  Werte kommen über `Frame::timestamps`, wenn der Platz unter den Frames im Flug wieder dran ist,
  und gehen über `ngine.profile` an Tracy.

### Licht, Schatten und Debug-Zeichnen

Lichter sind Komponenten (REND-09, [ADR 0028](adr/0028-lights-cascaded-shadows.md)) und leuchten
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

### Editor und Editor-UI

Der Editor ist eine eigene Anwendung ([ADR 0029](adr/0029-editor-imgui-over-rhi.md)). Jeder Frame
baut zuerst die UI, dann zeichnet der Render-Graph die Szene in die Viewport-Textur und die UI in
den Backbuffer:

```mermaid
flowchart LR
    events["platform::Window<br/>Ereignisse"] --> input["editor.input<br/>(Tasten, Maus, Zeiger)"]
    input --> ctx["editor_ui::Context<br/>(ImGui)"]
    input --> fly["FlyInput<br/>(rechte Maustaste im Viewport)"]
    ctx --> panels["Fenster: Viewport, Szene, Inspector,<br/>Konsole, Statistik, Menü"]
    panels --> list["UiDrawData"]
    panels --> doc["edit::SceneDocument<br/>Befehle, Verlauf"]
    doc --> scene
    fly --> scene["ModelScene<br/>(apps/common, Modus Editor)"]
    scene --> rpass["Renderer::add_passes()<br/>in die Viewport-Textur"]
    rpass -- "Pixel aus dem ID-Puffer" --> panels
    rpass --> upass["UiRenderer::add_pass()<br/>in den Backbuffer"]
    list --> upass
```

- Die Viewport-Textur (`RGBA8Srgb`, RenderTarget und Sampled) wird importiert: neu angelegt im
  Zustand Undefined, danach ShaderRead am Anfang und Ende jedes Frames. Der UI-Pass liest sie im
  Zustand ShaderRead; die Barriere setzt der Graph.
- Die Größe folgt dem Fenster mit einem Frame Verzug (`editor_ui::ViewportSize`): Die Zeichenliste
  eines Frames zeigt auf die Textur, die beim Aufbau der UI galt.
- Texturen der UI selbst (Schriftatlas) legt der `UiRenderer` als `TextureHost` an; die Kennung ist
  der bindlose Index plus eins.
- Die Konsole liest einen `log::RingSink`, der vor allem anderen eingetragen wird; dazu schreibt
  ein `log::FileSink` nach `editor.log` im Benutzerordner. Lage und Andocken der Fenster speichert
  ImGui in `editor.ini` daneben.
- **Dokument und Verlauf** (R2.2, [ADR 0030](adr/0030-undo-commands-reflected-values.md)): Alle
  Änderungen der Fenster laufen als Befehle über `edit::SceneDocument::execute()`. Befehle kennen
  Entities nur über stabile `EntityId`s und halten Werte als Bytes im Binärformat der Reflection.
  Solange ein Eingabefeld aktiv ist, verschmelzen Änderungen desselben Feldes; danach versiegelt
  die Hauptschleife den Verlauf.
- **Ereignisse:** Dokument und Auswahl melden `EntityChanged`, `DocumentReset`, `DirtyChanged` und
  `SelectionChanged` über einen `events::EventBus`. Die Fenster kennen sich nicht; die Auswahl
  prüft sich nach Änderungen selbst, der Fenstertitel folgt `dirty()`.
- **Inspector aus der Reflection:** `edit::inspect()` liefert Zeilen mit Art des Eingabefelds,
  Zahlentyp und Bereich; das Fenster zeichnet sie und gibt neue Werte über `edit::commit()`
  zurück. Kein Code pro Komponente.
- **Auswahl per Klick:** Der Editor fragt beim Renderer ein Pixel an (`request_pick()`). Im
  nächsten Frame zeichnet ein Pass alle Meshes mit dem unteren Teil ihrer Entity-Kennung in eine
  transiente `R32Uint`-Textur, ein zweiter kopiert das Pixel in einen Rücklesepuffer des Frames im
  Flug. Ist derselbe Platz wieder an der Reihe, ist die GPU fertig; `take_pick()` liefert die
  Entity (`World::entity_from_index()`).
- **Kamera des Editors** gehört nicht zur Szene: `ModelScene` im Modus `Editor` setzt
  `Renderer::camera_override`, damit gespeicherte Szenen keine Editor-Kamera enthalten. Szenen aus
  Dateien haben bis R2.4 keine Meshes; Hilfslinien (`editor.overlay`) zeigen Raster, Lichter und
  die Auswahl, dazu Namen als Text in der Welt.
- **Gizmos** (R2.3, [ADR 0031](adr/0031-gizmos-own-math-ui-draw-list.md)): `edit::Gizmo` prüft
  Treffer über Strahlen aus `edit::ViewCamera` (gleiche Projektion wie der Renderer) gegen Achsen,
  Ringe und eine Kugel in der Mitte und setzt beim Ziehen `Transform` über einen
  zusammenfassenden Befehl; die Hauptschleife versiegelt den Verlauf erst nach dem Loslassen.
  `editor.viewport_tools` projiziert die Form und zeichnet sie über die Zeichenliste der UI über
  das Viewport-Bild, also immer über der Szene. Klicks auf den Gizmo gehen nicht an die Auswahl.
- **Spielen** (R2.3, [ADR 0032](adr/0032-play-in-editor-binary-snapshot.md)):
  `SceneDocument::begin_play()` sichert die Welt im Binärformat und sperrt das Dokument
  (`read_only()`), die Hauptschleife ruft `ModelScene::simulate()` auf (Schedule mit dem System
  „Kreisbahnen“), `end_play()` stellt die Welt mit denselben Kennungen im Dokument und in derselben
  Reihenfolge wieder her. Der Verlauf gilt danach weiter.
- **Aufteilung des Editors:** `main.cpp` hält Schleife, Eingaben und Fenster, `editor.menu` Menü,
  Dialoge, Kurzbefehle und `PlayControls`, `editor.viewport_tools` die Werkzeuge des Viewports.

### Lebensdauer von GPU-Ressourcen

Jede Abgabe an die Queue signalisiert den nächsten Wert eines Timeline Semaphores. Daran hängen
die Frames im Flug (ein Frame wartet auf den Wert seines Vorgängers mit demselben Platz), der
Staging-Speicher und die Löschliste: Zerstört der Aufrufer eine Ressource, gibt das Backend sie und
ihren bindlosen Index erst frei, wenn die GPU alle Abgaben bis dahin abgearbeitet hat. Die
Präsentation deckt die Timeline nicht ab. Mit `VK_EXT_swapchain_maintenance1` bekommt deshalb
jede Präsentation eine Fence; eine alte Swapchain kommt nach einem Neuaufbau erst in die
Löschliste, wenn alle Präsentationen an sie fertig sind. Ohne die Extension wartet sie dort zwei
Abgaben länger. `vkDeviceWaitIdle` gibt es nur noch beim Beenden.

## Regeln

- **Abhängigkeiten nur nach unten.** Ein Modul darf kein Modul einer höheren Schicht importieren.
- **Fremdbibliotheken nur in Adaptern** ([ADR 0009](adr/0009-third-party-behind-interfaces.md)). Ein
  Adapter bindet die Bibliothek im globalen Modulfragment ein und exportiert nur Engine-Typen.
- **Headless zuerst.** Alles unterhalb des Renderings muss ohne Fenster und GPU laufen, weil der
  dedizierte Server so startet ([ADR 0007](adr/0007-server-authoritative-multiplayer.md)).
- **Daten im ECS.** Spielzustand lebt in ECS-Komponenten, damit Speichern, Netzwerk und Editor ihn
  einheitlich behandeln ([ADR 0003](adr/0003-ecs-flecs.md)).
- **Plattformcode nur in der Plattformschicht.** Keine `#ifdef _WIN32` außerhalb von Adaptern.
- **Große Module teilen.** Was nur das Modul selbst braucht, steht in internen Partitionen
  (`module ngine.<system>:<teil>;` ohne `export`). CMake führt sie in einem privaten
  `CXX_MODULES`-File-Set; außerhalb des Moduls sind sie unsichtbar. Eine Datei soll eine Aufgabe haben.

## Verzeichnisse

| Pfad | Inhalt |
| --- | --- |
| `engine/<system>/` | Ein Engine-System |
| `apps/sandbox/` | Testanwendung, an der jede Iteration sichtbar wird; seit R6.1 Schalter in `sandbox.options` (über `app::CommandLine`), Modus mit Fenster in `sandbox.windowed`, `main.cpp` wählt nur den Modus |
| `apps/editor/` | Editor (ab R2.1) |
| `apps/common/` | Gemeinsamer Code von Sandbox und Editor: Zusammenbau der Simulation ohne GPU (`app.game_world`, R5.1, auch für `--headless` und Server), Standardszene mit Renderer, Audio und Kamera darüber (`app.model_scene`, seit R6.1 mit den Partitionen `:camera` für `FreeCamera` und `:content` für den Zusammenbau der Standardszene), Physik und Spielplatz (`app.physics`), Spielfigur mit Steuerung, Kamera und Graben (`app.player`, R4.3; seit R6.3 mit der Komponente `Flashlight` und `aim_flashlights()`), Vorhersage der eigenen Figur als Client (`app.prediction`, R5.3), Server als Baustein (`app.game_server`: `GameServer`, `ServerSession`, `ListenServer`, R5.5; seit R6.1 je Klasse eine Partition `:players`, `:session`, `:listen` und `:shared` für Typen und Skripte der Clients), Lesen der Kommandozeile (`app.command_line`, R6.1) und Client mit Spiegel, Terrain, Ereignissen und Client-Skripten (`app.net_client`, R5.5), Materialtabelle des Terrains mit Hot Reload (`app.terrain_materials`, R4.3), Tabelle der Pflanzen mit Hot Reload (`app.vegetation`, R6.5), Staubwolken beim Graben (`app.dust`, R6.8), Start der Laufzeit für Skripte (`app.scripting`, R4.4), Prefabs, Eingabe |
| `tests/<system>/` | Catch2-Tests, gespiegelt zur Engine |
| `cmake/` | Gemeinsame CMake-Funktionen |
| `docs/` | Diese Dokumentation |

## Speicher

CPU-Speicher, der häufig oder in großen Mengen angefordert wird, kommt aus den Allokatoren von
`ngine.memory`. Sie erben von `std::pmr::memory_resource`, damit Standardcontainer wie
`std::pmr::vector` sie direkt nutzen können.

| Allokator | Lebensdauer | Threads |
| --- | --- | --- |
| `LinearAllocator` | bis `reset()` oder `rewind()` | ein Thread |
| `FrameAllocator` | ein Frame, ein Bereich pro Frame im Flug | Anfordern lock-frei aus allen Threads |
| `PoolAllocator`, `ObjectPool<T>` | einzeln freigebbar, feste Blockgröße | ein Thread |
| `TrackingResource` | wie der darunterliegende Allokator | wie der darunterliegende Allokator |

Jeder Allokator verbucht seinen Speicher in einer `memory::Category`. Pro Kategorie gibt es
aktuellen Verbrauch, Spitze und ein optionales Budget, dessen Überschreitung das Log meldet. GPU-Speicher
verwaltet weiterhin VMA in der RHI.

## Jobs

Parallele Arbeit läuft über `ngine.jobs` ([ADR 0015](adr/0015-own-job-system.md)). Die Anwendung
erzeugt ein `JobSystem`; es startet einen Worker pro Kern minus eins.

```mermaid
flowchart LR
    subgraph main["Erzeugender Thread"]
        d0["Deque 0"]
    end
    subgraph w1["Worker 1"]
        d1["Deque 1"]
    end
    subgraph w2["Worker 2"]
        d2["Deque 2"]
    end
    ext["Andere Threads"] --> inj["Gemeinsame Warteschlange"]
    d0 -. stehlen .-> d1
    d1 -. stehlen .-> d2
    d2 -. stehlen .-> d0
    inj --> w1
    inj --> w2
```

- `run(f, &counter)` legt einen Job in die Deque des aufrufenden Threads; `wait(counter)` arbeitet
  Jobs ab, bis der Zähler null ist.
- `TaskGraph` beschreibt Aufgaben mit Vorgängern und kann jeden Frame erneut laufen.
- `parallel_for(count, grain, f)` teilt einen Bereich auf.
- Jobs sollen kurz sein und nicht auf E/A warten. Ein Funktionsobjekt darf höchstens 80 Bytes groß
  sein; größere Daten übergibt man per Zeiger.

## Welt

Spielzustand lebt in `ngine.world` ([ADR 0003](adr/0003-ecs-flecs.md)). Dahinter steckt flecs;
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
  ([ADR 0018](adr/0018-own-reflection.md)). Die Welt meldet sie beim ersten Gebrauch bei flecs an
  und gibt flecs die Konstruktoren, Kopier- und Verschiebefunktionen aus dem `TypeInfo`.
  Anzeigenamen sind die Komponente `world::Name`; `world::register_types()` registriert sie.
- **Entities** sind Griffe aus Welt und 64-Bit-Kennung. Kennungen tragen eine Generation, alte
  Griffe werden nach `destroy()` nicht wieder lebendig.
- **Hierarchie** über die `ChildOf`-Beziehung von flecs: ein Elternteil pro Entity, Kinder
  verschwinden mit dem Elternteil.
- **Transforms** ([ADR 0025](adr/0025-own-math-mixed-precision.md)): `Transform` ist die Lage
  relativ zum Elternteil mit 64-Bit-Position und wird gespeichert. `WorldTransform` (ein
  `math::Affine`) kommt über `World::require()` automatisch dazu, ist `transient` und wird von
  `update_transforms()` nach `Schedule::run()` berechnet: eine Abfrage mit Cascade besucht Eltern
  vor Kindern. Seit R2.3 nur geänderte Teilbäume (`World::for_each_parent_first_changed()`): Die
  Änderungserkennung von flecs meldet Tabellen, deren `Transform` geschrieben wurde oder die neue,
  umgehängte oder gelöschte Entities haben; flecs sieht keine Änderung beim Elternteil, deshalb
  merkt sich der Durchlauf die geschriebenen Bereiche von `WorldTransform` und rechnet Kinder
  neu, deren Elternteil darin liegt. Wer `Transform` über `get_mut()` ändert, ruft danach
  `modified()`; `set()`, Befehle und Systeme im Schedule tun das von selbst. `world_affine()`
  rechnet die Weltlage einer einzelnen Entity direkt aus den Transforms der Vorfahren.
- **Abfragen** (`world.query<const A, B>()`) merken sich ihre Tabellen. Strukturänderungen in
  `each()` werden aufgeschoben und nach der Schleife ausgeführt.
- **Systeme** plant `Schedule` ([ADR 0019](adr/0019-systems-on-job-system.md)): Aus `const`
  ergeben sich Lese- und Schreibzugriffe, Systeme ohne Konflikt laufen parallel. Vor dem Lauf
  sammelt der Hauptthread die Chunks; in Jobs ruft niemand flecs auf. Während der Systeme sind
  Änderungen über die Welt verboten.
- **Szenen** sind JSON ([ADR 0020](adr/0020-scene-format-json.md)) mit Datei-IDs, Eltern und
  Komponenten nach Namen. Unbekannte Komponenten und Felder werden übersprungen, Komponenten mit
  `transient` gar nicht erst geschrieben.

Eine Welt gehört einem Thread. Die Registry muss die Welt überleben und darf nach dem Start nicht
mehr wachsen.

### Kamerarelatives Zeichnen

Weltpositionen sind 64 Bit ([ADR 0012](adr/0012-64bit-world-coordinates.md)); die GPU rechnet in
32 Bit. Die Grenze liegt in `math::Affine::relative_to(kamera)`: Die Differenz zwischen Objekt und
Kamera entsteht in 64 Bit, erst das kleine Ergebnis wird gerundet. Die Blickmatrix enthält nur die
Drehung der Kamera.

```mermaid
flowchart LR
    t["Transform<br/>DVec3, Quat, Vec3"] --> u["update_transforms()"]
    u --> w["WorldTransform<br/>Mat3 + DVec3"]
    w --> r["relative_to(Kamera)<br/>Differenz in 64 Bit"]
    cam["Kamera<br/>DVec3, Quat"] --> r
    r --> m["Mat4 in 32 Bit<br/>für die GPU"]
```

## GPU-getriebenes Zeichnen

Seit R3.5 zeichnet der Renderer jedes Netz als Instanz aus Meshlets
([ADR 0043](adr/0043-gpu-driven-meshlets.md)). Die CPU sammelt nur Instanzen (Teilnetze der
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
([ADR 0057](adr/0057-taa-motion-vectors-post-chain.md)). Jeder Pass hat eine eigene GPU-Zone, das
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
([ADR 0058](adr/0058-froxel-grid-shadow-atlas.md)). Die Rechnungen ohne GPU stehen in den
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
- **Mittelwerte der GPU-Zeiten:** `GpuProfiler` mittelt seit R6.3 über den ganzen Lauf
  (`average_pass_times()`, `average_pass_report()`); die Sandbox gibt beides am Ende aus.

### Himmel, Tag-Nacht und Nebel (R6.4)

Atmosphäre, Uhr und Nebel ([ADR 0059](adr/0059-atmosphere-time-of-day-volumetric-fog.md)).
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
  Editor in jedem Bild und in der Voxel-Demo vor `update_transforms()`.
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

Pflanzen und Wind ([ADR 0060](adr/0060-vegetation-deterministic-distribution.md)). Die Verteilung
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
([ADR 0061](adr/0061-raytracing-rhi-global-illumination.md)). Die RHI kennt Beschleunigungsstrukturen,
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
([ADR 0062](adr/0062-denoiser-upscaling-impostors.md)).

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
([ADR 0063](adr/0063-gpu-particles-decals-light-masks-camera-effects.md)).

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

## Voxel-Terrain

`ngine.voxel` hält das Terrain als Dichtefeld und erzeugt daraus Netze
([ADR 0005](adr/0005-smooth-voxel-terrain.md), [ADR 0021](adr/0021-surface-nets-8bit-density.md),
[ADR 0038](adr/0038-terrain-chunks-shared-geometry.md)). Es kennt weder GPU noch Welt, damit der
Server Terrain halten und bearbeiten kann. `ngine.world` macht daraus eine Komponente,
`ngine.render` zeichnet sie.

```mermaid
flowchart LR
    terrain["world::Terrain<br/>Beschreibung (Szene)"] --> update["update_terrains()"]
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
- Der `Generator` (R3.2, [ADR 0039](adr/0039-deterministic-noise-rule-generator.md)) füllt Chunks
  aus Regeln: Höhe aus verzerrten Hügeln und Felsrücken mit Terrassen, Überhänge aus 3D-Rauschen an
  steilen Stellen, Tunnel und Kavernen, Schichten Gras, Erde, Fels und Sand. Er rechnet nur mit
  exakt festgelegten Operationen in `f64` (ohne FMA), damit derselbe Startwert überall bitgleiche
  Chunks ergibt; ein Test prüft die Prüfsumme unter Linux und Windows. 3D-Werte liegen auf einem
  globalen Gitter mit Abstand 4 Samples und werden interpoliert.
- Materialien (R3.2, [ADR 0040](adr/0040-terrain-materials-weights-triplanar.md)): Jeder Eckpunkt
  trägt acht Gewichte zu je 8 Bit für die Palette seines Netzes. Der Terrain-Shader liest jedes
  Material triplanar aus der Tabelle `GpuTerrainMaterial` und mischt nach den Gewichten.
- LOD und Streaming (R3.3, [ADR 0041](adr/0041-lod-octree-surface-nets-streaming.md)): Ein
  endloses Terrain (`Terrain::streaming`) hält einen Baum von Chunks; ein Chunk der Stufe n deckt
  32·2ⁿ Voxel mit 32³ Samples ab. `select_lod()` wählt die Blätter um alle Beobachter (Entities mit
  `TerrainObserver` und `TerrainUpdate::observers`), 2:1 ausgeglichen. Der `Streamer` erzeugt
  fehlende Chunks und ihre Netze im Job-System und übernimmt eine Auswahl erst, wenn alle da sind;
  der `LodMesher` schließt die Grenzen zwischen Stufen mit Nahtpolygonen. Terrains fester Größe nutzen
  weiter `mesh_chunks()`.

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
- Deltas (R3.4, [ADR 0042](adr/0042-terrain-deltas-region-files.md)): Pinsel ändern Samples der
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

## Scripting

`ngine.script` bettet .NET 10 ein ([ADR 0006](adr/0006-csharp-scripting-dotnet.md),
[ADR 0023](adr/0023-dotnet-hosting-hostfxr.md)). Nur `engine/script/runtime.cpp` kennt hostfxr.

```mermaid
sequenceDiagram
    participant E as Engine (C++)
    participant F as hostfxr
    participant H as NGine.Host (C#)
    participant S as Skripte (entladbarer Kontext)
    E->>F: initialize_for_runtime_config
    E->>F: load_assembly(NGine.Scripting)
    E->>F: get_function_pointer(Initialize, LoadScripts, ...)
    E->>H: Initialize(NativeApi)
    E->>H: LoadScripts(pfad)
    H->>S: aus Speicherstrom laden, IScript erzeugen
    E->>H: Update(dt, Positionen)
    H->>S: Update(Frame)
    S->>E: Log über NativeApi
    E->>H: UnloadScripts
    H-->>E: 1 = Kontext freigegeben
```

- Es gibt höchstens eine Laufzeit pro Prozess; .NET lässt sich nicht entladen. Neu geladen werden
  nur die Skripte.
- Aufrufe laufen über Funktionszeiger (`[UnmanagedCallersOnly]` bzw. `delegate* unmanaged`), ohne
  Marshalling: Texte sind UTF-8 mit Länge, gemeinsame Daten blittable Structs.
- Die Assemblies baut `cmake/NgineDotnet.cmake` mit dem .NET-SDK nach `build/<preset>/dotnet/`.
  Ohne SDK baut der C++-Teil weiter, und `ScriptRuntime::create()` meldet die fehlende Assembly.

Seit R4.4 sind Skripte Komponenten ([ADR 0047](adr/0047-script-components-bindings-hot-reload.md)):

```mermaid
flowchart LR
    cs["assets/skripte/*.cs"] -->|"FileWatcher"| sys["ScriptSystem"]
    sys -->|"dotnet build (Thread)"| dll["assets/.cache/skripte/Skripte.dll"]
    dll -->|"store_fields → unload → load"| rt["ScriptRuntime"]
    rt -->|"Klassen und Felder"| reg["TypeRegistry<br/>(zusammengesetzte Typen)"]
    reg --> world["World: Komponente je Skript"]
    world -->|"Werte beim Anlegen, load_fields"| obj["C#-Objekte<br/>(Tabelle Entity → Objekt)"]
    obj -->|"ref T Get&lt;T&gt;()"| world
    obj -->|"Create, Remove, Destroy"| cmd["Befehlspuffer"]
```

- `ngine_bindgen` schreibt beim Bauen `Components.g.cs` für die Typen der Engine; Typen der
  Anwendung schreibt die Engine beim Start als `Komponenten.g.cs` in den Cache. Beim Laden
  vergleicht die Engine Größe und Offsets mit der Reflection.
- `FixedUpdate` läuft als feste Stufe vor der Physik, `Update` nach den Systemen von
  `Phase::Frame`; Ereignisse der Physik gehen vor dem nächsten `FixedUpdate` an die Skripte.
- Ändert sich das Layout einer Klasse, wird der alte Typ ausgemustert und die Komponenten ziehen
  über JSON um. Fehlende Klassen bleiben als `UnknownComponents` an der Entity.

- Seit R4.5 erreichen Skripte das Audio über `NativeApi` (`Audio.Play`, `PlaySource`,
  Lautstärke der Busse, `Terrains.FootstepSound`); `Schritte.cs` spielt bei `OnStep` und
  `OnLanded` den Klangsatz des Bodens.

- Seit R4.6 setzen Skripte Parameter der Animation (`entity.SetAnimFloat()`, `SetAnimBool()`,
  `SetAnimTrigger()`, `GetAnimState()`, gesucht an der Entity und ihren Nachkommen) und bekommen
  Ereignisse der Clips als `OnAnimEvent(name, animator)` vor `Update`, an der Entity mit dem
  Animator und ihren Vorfahren. `Schritte.cs` spielt dann die Schritte aus den Fußereignissen.

## Animation

`ngine.animation` rechnet auf der CPU, der Renderer verformt auf der GPU
([ADR 0050](adr/0050-animation-gpu-skinning.md)). Die Physik bewegt die Figur, die Animation folgt
(keine Root Motion); nichts davon ändert die Welt, die Prüfsumme der Simulation bleibt.

```mermaid
flowchart LR
    cs["C#: SetAnimFloat, OnAnimEvent"] --> sys
    graph_file[".animgraph<br/>(Hot Reload)"] --> res
    gltf["glTF / Cache<br/>Skin, Clips"] --> res
    res["ResourceManager<br/>Rig, AnimGraph"] --> sys
    sys["AnimationSystem<br/>Automaten, Posen, Paletten in Jobs<br/>(nach der Simulation des Bildes)"]
    sys -->|"AnimationEvent über EventBus"| cs
    sys -->|"Palette je Netz"| skin
    skin["Renderer: Compute-Pass Skinning<br/>Bereich je Instanz und Frame im Flug"] --> passes["Culling, Schatten, Vorwärts, ID-Puffer<br/>(Mesh Shader oder indirekt)"]
```

- Posen rechnet das System nur, wo sie jemand braucht: `PoseMode::Visible` nur mit Renderer,
  `Always` auch auf Server und mit `--headless`, `Never` nie. Der Automat läuft immer.
- Die Hüllkugeln der Meshlets eines Netzes mit Skin umschließen alle Posen der Clips (beim Kochen
  bzw. beim Bauen der Meshlets), die Instanz nimmt ihre Vereinigung. So bleibt das Culling ohne
  Pose auf der CPU richtig.

## Audio

`ngine.audio` mischt selbst und nutzt miniaudio nur für Gerät und Dekodieren
([ADR 0049](adr/0049-audio-own-mixer-miniaudio.md)). Drei Threads teilen sich die Arbeit; zwischen
ihnen gibt es nur Warteschlangen und Ringpuffer mit einem Schreiber und einem Leser.

```mermaid
flowchart TB
    subgraph main["Hauptthread"]
        sys["AudioSystem<br/>Hörer, Abschwächung, Panning, Doppler"]
        eng["AudioEngine<br/>Stimmen, Busse"]
        res["ResourceManager<br/>Sound, SoundSet"]
        cs["C#: Audio.Play, Schritte.cs"]
    end
    subgraph streamer["Strom-Thread"]
        dec["StreamDecoder<br/>füllt SampleRing"]
    end
    subgraph device["Thread des Geräts"]
        mix["Mixer<br/>Resampling, Rampen, Busse, Begrenzer"]
    end
    out["miniaudio ma_device<br/>oder NullDevice"]
    cs --> sys
    res --> sys
    sys -->|"Gains, Tonhöhe"| eng
    eng -->|"SpscQueue: Start, Update, Stop, Bus"| mix
    mix -->|"SpscQueue: Finished"| eng
    dec -->|"SampleRing"| mix
    mix --> out
```

- Das `AudioSystem` läuft nach `update_transforms()` und liest die Welt nur; die Prüfsumme der
  Simulation bleibt gleich. Hörer ist die Entity mit `AudioListener` und kleinster Kennung, sonst
  die Kamera der App (`set_fallback_listener()`). Geschwindigkeiten für Doppler kommen aus den
  Lagen zweier Bilder.
- Der Mixer fordert im Rückruf keinen Speicher an, sperrt nicht und liest keine Dateien. Jede
  Änderung von Lautstärke und Tonhöhe läuft als Rampe über einen Block, Start und Stopp blenden
  über mindestens 4 ms. Leerläufe der Ströme, verworfene Befehle und die Last zählt `MixerStats`.
- Ohne Gerät (`--headless`, `--no-audio`, CI, kein Gerät gefunden) mischt das `NullDevice` im
  Takt der Echtzeit; Tests mischen mit `DeviceMode::Manual` blockweise.

## Netzwerk

`ngine.net` und `ngine.replication` laufen ohne Fenster und GPU, damit der dedizierte Server
dieselbe Engine nutzt ([ADR 0007](adr/0007-server-authoritative-multiplayer.md),
[ADR 0024](adr/0024-networking-gns-snapshots.md)). Nur `engine/net/transport_gns.cpp` kennt
GameNetworkingSockets.

```mermaid
sequenceDiagram
    participant C as Client (replication::Client)
    participant T as Transport (UDP)
    participant S as Server (replication::Server)
    C->>T: connect("host:27020")
    T->>S: event::Connected
    S->>C: Welcome (zuverlässig): Protokoll, Hash des Schemas
    C->>C: Hash prüfen, sonst trennen
    loop jeder Tick (30 Hz)
        S->>S: capture: Stand jeder replizierten Entity
        S->>C: Snapshot (unzuverlässig): Delta gegen den bestätigten Stand, nur Relevantes
        C->>C: Mirror::apply: Basis + Delta, anlegen, setzen, entfernen, umhängen
        C->>S: Ack (Tick)
        C->>S: Commands (neueste drei Befehle, je fester Schritt)
        S->>C: Owner: letzter Befehl, Länge der Warteschlange, Stand der Figur
        C->>C: Predictor: vergleichen, bei Abweichung neu rechnen und glätten
        S->>C: Terrain (zuverlässig): geänderte Deltas, Bestätigung des letzten Befehls
        C->>C: TerrainReceiver: Deltas setzen, vorhergesagte Pinsel abgleichen
    end
```

- **Vorhersage (R5.3, [ADR 0053](adr/0053-commands-prediction-reconciliation.md)):** Der Client
  schickt pro festem Schritt einen nummerierten Befehl (Blick und Aktionen) und rechnet seine Figur
  mit der Physik im Modus `remote` selbst voraus (`app::PlayerPrediction`). Der Server arbeitet
  die Befehle über eine `CommandQueue` mit zwei Befehlen Puffer ab und meldet nach jedem
  Schnappschuss den Stand der Figur (`Owner`); der Client stellt danach seinen Takt um höchstens
  ±5 % nach. Weicht der Stand um mehr als 1 cm oder 5 cm/s ab, übernimmt der `Predictor` ihn und
  rechnet die späteren Befehle neu; den Sprung baut `Interpolated::offset` mit 60 ms
  Halbwertszeit ab.

- **Terrain (R5.4, [ADR 0054](adr/0054-terrain-deltas-over-network.md)):** Gegraben wird über
  die Aktion `dig` im Befehl; der Server wirft den Strahl aus dem Auge seiner Figur
  (`app::figure_dig_target()`, `app::DigTimer`). Mit jedem Schnappschuss vergleicht
  `TerrainSender` die Momentaufnahme der Deltas jedes Terrains mit der vorigen und schickt jedem
  Client die geänderten Chunks: in 150 m um seine Figur sofort, den Rest nach Abstand mit 128 KB/s,
  dazu einmal „Umgebung vollständig“. Der Client setzt sie mit `TerrainReceiver` in sein Terrain;
  seine eigenen Pinsel wendet die Vorhersage sofort an und gleicht sie mit der Bestätigung in der
  Nachricht ab. Bis die Umgebung vollständig ist, rechnet er seine Figur nicht voraus.

- Ein `Transport` ist Server (`listen`), Client (`connect`) oder beides. `poll()` liefert
  Verbindungs- und Nachrichtenereignisse; Rückrufe der Bibliothek laufen nur darin, im Thread des
  Aufrufers. Port 0 wählt einen zufälligen freien Port. `Transport::simulate()` stellt
  Verzögerung und Verlust für den ganzen Prozess ein (`--net-sim`, Tests).
- Was repliziert wird, sagt die Reflection ([ADR 0052](adr/0052-replication-deltas-relevance.md)):
  `replicated()` am Typ, `local()` an Feldern, die nicht mitgehen, `Hint::Entity` an Feldern mit
  einer Entity-Kennung. `Schema` sammelt die markierten Typen; Server und Client vergleichen
  seinen Hash. Repliziert wird jede Entity mit einer markierten Komponente.
- Der Server liest pro Tick einmal die Welt (`SnapshotEncoder::capture()`) und kodiert für jeden
  Client gegen den Stand, den dieser zuletzt bestätigt hat (Ring von 32 Ständen auf beiden
  Seiten). Deltas gehen pro Teil (Feld, beim `Transform` Position, Drehung, Skalierung); der
  `Transform` ist quantisiert (Millimeter, 15 Bit je Drehungskomponente).
- Relevant ist pro Client, was höchstens 150 m von seiner Figur liegt (`Server::set_focus()`),
  dazu Globales (`Server::set_global()`, Entities ohne Lage). Über 40 m nur jeder dritte Tick; pro
  Schnappschuss höchstens 64 KB/s geteilt durch 30, der Rest wartet nach Vorrang.
- Der Client hält eine Zuordnung von Server-Kennungen zu eigenen Entities (`Mirror`). Eigene
  Entities des Clients (Kamera, UI) bleiben unberührt; gespiegelte tragen
  `Replicated::server_id`. `Mirror::interpolate()` zeichnet Transforms 100 ms in der
  Vergangenheit und rechnet bei fehlenden Ständen höchstens 100 ms weiter.
- Die Sandbox mit `--client` ist ein Client mit Fenster (`ModelScene::create_client()`): leere
  Welt, die der Spiegel füllt, Automaten folgen den replizierten Parametern
  (`AnimatorParameters`, `ParameterSync::Follow`), Kamera und Blick rechnet der Client selbst.
  F3 zeigt das Fenster „Netzwerk“. `--bots n` startet n Clients ohne Fenster in einem Prozess.

### Dedizierter Server (R5.1)

Der Server (`ngine_sandbox --server`, seit R5.5 `app::GameServer` in `apps/common/game_server.cppm`) rechnet über
`app::GameWorld` dieselbe Welt wie Sandbox und Editor, nur ohne Renderer und Audio
([ADR 0051](adr/0051-game-world-dedicated-server.md)).

```mermaid
sequenceDiagram
    participant C as Client
    participant S as GameServer
    participant G as GameWorld
    C->>S: connect
    S->>G: Figur der Szene oder spawn_figure() aus dem Prefab
    S->>G: bind_player(Figur, Aktionen des Clients)
    S->>C: Welcome, dann Possess (zuverlässig): Kennung der Figur
    loop jedes Bild des Clients
        C->>S: Actions (unzuverlässig): Hash der Belegung, Wert und Flanken jeder Aktion
    end
    loop jeder feste Schritt (60 Hz)
        S->>S: Aktionen übernehmen (ActionState::apply), Flanken einmal
        S->>G: steer_players(), update(1/60)
        S->>C: Snapshot alle zwei Schritte (30 Hz)
    end
```

- **Fester Takt:** Ein Bild des Servers ist genau ein fester Schritt; die Uhr (`TickClock`)
  bestimmt nur den Beginn des nächsten, hinkt der Server hinterher, holt er ohne Pause auf. So ist
  der Lauf ohne Clients bitgleich zu `--headless --playground` (`--track` und Prüfsumme der Lagen).
- **Eingabe pro Figur:** Jede Figur hat ein eigenes `ActionState`. Skripte bekommen die Entity,
  deren Skript läuft (`Host.Current` in C#), `Input` liest die für sie gebundenen Aktionen
  (`ScriptSystem::bind_input()`), sonst die allgemeinen. Figuren ohne Skript steuert
  `GameWorld::steer_players()` in C++.
- **Figuren:** Der erste Client bekommt die Figur der Szene, weitere eine neue aus
  `prefabs/spielfigur.prefab` auf einem Kreis um den Startpunkt; geht ein Client, verschwindet
  seine neue Figur, die der Szene bleibt stehen.
- Der Server meldet alle 300 Schritte Spieler, Entities, Körper und Rechenzeit pro Schritt und am
  Ende die Prüfsumme der Lagen.

### Listen-Server und Skripte im Netz (R5.5)

Ein Spieler hostet und spielt mit: Server und Client laufen im selben Prozess
([ADR 0055](adr/0055-listen-server-script-worlds-net-events.md)).

```mermaid
flowchart LR
    subgraph host["Ein Prozess: Sandbox --host oder Editor"]
        subgraph ls["app::ListenServer"]
            sw["GameWorld (Server)<br/>Skript-Domäne: Server"]
            ss["ServerSession<br/>GameServer, replication::Server"]
        end
        subgraph cl["Client des Hosts"]
            nc["app::NetClient<br/>Spiegel, Terrain, Ereignisse"]
            cw["ModelScene bzw. Welt des Dokuments<br/>Skript-Domäne: Client"]
        end
        rt["eine ScriptRuntime"]
        jobs["ein JobSystem"]
        sw --- ss
        ss <-->|"Paar im Speicher<br/>(CreateSocketPair)"| nc
        nc --> cw
        sw -.- rt
        cw -.- rt
        sw -.- jobs
        cw -.- jobs
    end
    other["ngine_sandbox --client"] <-->|"UDP"| ss
```

- **`app::ServerSession`:** Transport, `replication::Server` und `app::GameServer`; `frame()`
  verarbeitet Nachrichten und Befehle, rechnet einen festen Schritt und schickt mit 30 Hz
  Schnappschüsse. Dedizierter Server, Listen-Server und Tests nutzen sie.
- **`app::ListenServer`:** eigene `GameWorld` (aus `load`, z. B. Spielplatz, Szene oder Sicherung
  des Editors), Session und `transport()` für `NetClient::connect_local()`; `advance(dt)` rechnet
  pro Bild des Hosts bis zu vier Server-Bilder.
- **Skript-Domänen:** `ScriptRuntime::create_domain(role)` und `select_domain()`; jedes
  `ScriptSystem` wählt vor jedem Aufruf in .NET seine Domäne. Rollen: `Local` alle Klassen,
  `Server` Klassen ohne `[Client]`, `Client` Klassen mit `[Client]` oder `[Everywhere]`. Bauen und
  Hot Reload einmal pro Prozess für alle Domänen.
- **Felder im Netz:** Der Server schreibt die Felder vor jedem Schnappschuss in die Komponenten
  (`store_fields`), der Client sichert sie vor einem Schnappschuss und liest sie danach zurück.
- **Ereignisse:** `Net.Broadcast()`/`Net.Send()` auf dem Server werden zur Nachricht `Event`
  (zuverlässig, an Clients, für die die Entity relevant ist, bzw. an den Besitzer),
  `Audio.Play` zur Nachricht `Sound` (unzuverlässig, Hörweite 50 m). `NetClient::deliver()` stellt
  beide zu, wenn `Mirror::render_tick()` ihren Tick erreicht: Ereignisse als `OnNetEvent` an die
  Skripte der Entity, Klänge an das `AudioSystem`.
- **Editor:** `editor::ListenPlay` legt den `ListenServer` aus `SceneDocument::copy_play_backup()`
  an, leert die Welt des Dokuments (`clear_while_playing()`) und verbindet sie als Spiegel; ein
  zweites, gesperrtes `SceneDocument` über der Server-Welt zeigt Szenenbaum und Inspector auf
  Wunsch dort. Beim Stoppen stellt `end_play()` die Welt bitgenau wieder her.
