# Feature-Katalog

Übersicht aller Features, gruppiert nach Engine-Komponenten. Der Katalog ist Ausgangspunkt für
Planung und Brainstorming und wächst ständig. Iterationspläne verweisen auf die IDs.

**Status:** `fertig` · `in Arbeit` · `geplant` (in der Roadmap eingeordnet) · `Idee` (noch nicht
eingeordnet). **Wann** nennt Iteration oder Reifegrad aus der [Roadmap](roadmap.md).

Neue Ideen kommen zuerst in den [Ideen-Parkplatz](#ideen-parkplatz) und wandern bei einem Review in
eine Komponente.

## Inhalt

[Core](#core) · [Plattform](#plattform) · [Rendering](#rendering) · [Welt und ECS](#welt-und-ecs) ·
[Voxel-Terrain](#voxel-terrain) · [Natur und Atmosphäre](#natur-und-atmosphäre) ·
[Physik](#physik) · [Animation](#animation) · [Audio](#audio) · [Scripting](#scripting) ·
[Netzwerk](#netzwerk) · [Assets](#assets) · [Editor](#editor) · [Spiel-UI](#spiel-ui) ·
[KI und Navigation](#ki-und-navigation) · [Werkzeuge und Build](#werkzeuge-und-build) ·
[Ideen-Parkplatz](#ideen-parkplatz)

## Core

| ID | Feature | Beschreibung | Wann | Status |
| --- | --- | --- | --- | --- |
| CORE-01 | Zahlentypen | `u32`, `f32` usw. aus `ngine.core:types` | A1 | fertig |
| CORE-02 | Logging | Stufen, austauschbare Sinks, Konsole | A1 | fertig |
| CORE-03 | Versionsinfo | Engine-Name und Version aus CMake | A1 | fertig |
| CORE-04 | Prüfungen | `ngine::verify()` bricht mit Meldung, Datei und Zeile ab | A2 | fertig |
| CORE-05 | Job-System | Tasks mit Abhängigkeiten auf allen Kernen: Work-Stealing, `Counter`, `TaskGraph`, `parallel_for` ([ADR 0015](adr/0015-own-job-system.md)); seit R7.4 eigene Schlange für Hintergrundarbeit mit Obergrenze, `run_background()` ([ADR 0066](adr/0066-background-jobs.md)) | A3 / R7.4 | fertig |
| CORE-06 | Speicher | Pool-Allokator für Jobs und Verbuchung je Kategorie (`ngine.memory`); Frame- und Linear-Allokator und Budgets sind seit R7.4 fort, weil sie niemand nutzte | A3 / R7.4 | fertig |
| CORE-07 | Profiling | Tracy-Zonen für CPU (A3) und GPU (pro Pass des Render-Graphs über Zeitstempel, `render::GpuProfiler`, R1.3), Thread-Namen, Plots; seit R7.2 ohne Tracy CPU-Zeit je Abschnitt (jedes ECS-System, Physik, Terrain, Renderer) und Statistik der Bildzeiten, im Benchmark auch die Anforderungen auf dem Heap (R7.4) | A3 / R1.3 / R7.2 | fertig |
| CORE-08 | Reflection | Typinformationen für Editor, Speichern, Netzwerk und C#: `ngine.reflect` mit Builder-API ([ADR 0018](adr/0018-own-reflection.md)); Enums, Arrays und Entity-Verweise folgen bei Bedarf | A4 | fertig |
| CORE-09 | Serialisierung | JSON mit eigenem Parser und Binärformat, beides über Reflection ([ADR 0020](adr/0020-scene-format-json.md)) | A4 | fertig |
| CORE-10 | Mathematik | Eigene Vektoren, Matrizen, Quaternionen und Projektionen in `ngine.math`, gegen GLM getestet; `Affine` mit 64-Bit-Verschiebung ([ADR 0025](adr/0025-own-math-mixed-precision.md)) | R1.1 | fertig |
| CORE-11 | Ereignisse | Lose gekoppelte Nachrichten zwischen Systemen (`events::EventBus` in `ngine.core`, sofort oder gesammelt pro Frame) | R2.2 | fertig |
| CORE-12 | Log-Datei | Sink, der in eine Datei schreibt (`log::FileSink`, der Editor schreibt in den Benutzerordner) | R2.1 | fertig |
| CORE-13 | Prüfung der Threads | `ThreadOwner`: Welt, Ressourcen, Transport, Audio und GPU-Gerät melden im Debug-Build Zugriffe aus dem falschen Thread oder aus einem Job | R7.4 | fertig |
| CORE-14 | Befehlssatz x86-64-v3 | Engine und Jolt bauen mit AVX2, FMA und BMI2; auf einer älteren CPU endet jedes Programm mit einer Meldung ([ADR 0067](adr/0067-x86-64-v3-baseline.md)) | R7.4 | fertig |

## Plattform

| ID | Feature | Beschreibung | Wann | Status |
| --- | --- | --- | --- | --- |
| PLAT-01 | Fenster | Fenster über SDL3, Wayland und X11 unter Linux | A2 | fertig |
| PLAT-02 | Eingabe | Tastatur, Maus, Gamepad, Abbildung auf Aktionen: Tasten nach Scancode (Buchstaben, Ziffern, F1 bis F12, Navigation, Umschalttasten, Klammern, Satzzeichen) mit Loslassen, Texteingabe, Fokus, Maus (Bewegung, relativer Modus, Tasten, Rad, Zeigerform), Zwischenablage; seit R4.1 Gamepads nach dem Xbox-Schema und `ngine.input` mit benannten Aktionen, toter Zone, Belegung als Datei mit Neuladen und Flanken für die feste Simulation | A2 / D1 / R1.3 / R2.1 / R4.1 | fertig |
| PLAT-03 | Headless-Start | Engine läuft ohne Fenster und GPU (Server, Tests); Build ohne SDL3 mit `NGINE_WITH_WINDOW=OFF` | A1 / A2 | fertig |
| PLAT-04 | Dateisystem | Dateien lesen und atomar schreiben, Benutzerordner, UTF-8-Pfade (`ngine.filesystem`, auch ohne Fenster) | A4 | fertig |
| PLAT-05 | Virtuelles Dateisystem | Archive, Mounts, einheitliche Pfade | R2 | Idee |
| PLAT-06 | Hot Reload von Dateien | Änderungen an Shadern und Assets zur Laufzeit erkennen: `FileWatcher` über Polling, Shader über Slang zur Laufzeit (`ngine.shader_compiler`), Modelle und Texturen über den Ressourcen-Manager ([ADR 0034](adr/0034-hot-reload-polling-slang-runtime.md)) | R2.4 | fertig |
| PLAT-07 | Einstellungsdatei | Grafik-, Audio- und Steuerungseinstellungen in einer dokumentierten Datei im Benutzerordner, beim Start gelesen, jeder Wert der Qualitätsstufen einzeln setzbar; so können externe Werkzeuge wie die NVIDIA App (Optimale Einstellungen) oder Spieler sie anpassen. Vermerkt von viiez am 20.12.2026, das Fazit von R7 ordnet sie ein | R7.12 | Idee |
| PLAT-08 | Empfohlene Einstellungen aus der Hardware | Zur Laufzeit Informationen zur Hardware bereitstellen (GPU, Treiber, VRAM, Stufen wie Mesh Shader und Raytracing über Vulkan, dazu CPU-Kerne und Arbeitsspeicher) und daraus selbst empfohlene Einstellungen vorschlagen, z. B. beim ersten Start; ergänzt PLAT-07. Vermerkt von viiez am 20.12.2026, das Fazit von R7 ordnet sie ein. Die Angaben zur Hardware gibt es seit R7.2 (`platform::system_info()`, `rhi::Capabilities`, `Device::memory_budget()`), die Empfehlungen noch nicht | R7.12 | Idee |

## Rendering

| ID | Feature | Beschreibung | Wann | Status |
| --- | --- | --- | --- | --- |
| REND-01 | RHI | Schmale Schnittstelle über Vulkan; später D3D12 und Metal ([ADR 0013](adr/0013-rhi-design.md)); Puffer, Tiefe, Push Constants und indiziertes Zeichnen seit D1 | A2 / D1 | fertig |
| REND-16 | Vertex Pulling | Geometrie über Buffer Device Address statt Vertex-Attribute ([ADR 0022](adr/0022-vertex-pulling-bda.md)); statische Geometrie im GPU-Speicher über `upload()` (R1.2) | D1 / R1.2 | fertig |
| REND-02 | Vulkan-Backend | Vulkan 1.3 (1.4, wo vorhanden), Dynamic Rendering, Synchronization2, volk, VMA, Swapchain | A2 | fertig |
| REND-03 | Mindestanforderung und Feature-Stufen | GPU beim Start gegen [ADR 0017](adr/0017-platform-baseline-feature-tiers.md) prüfen, Fehlendes protokollieren; Mesh Shader und Raytracing erkennen, einschalten und in `Capabilities::features` melden, abschaltbar für Tests | A2 / A3 | fertig |
| REND-04 | Shader mit Slang | Beim Bauen zu SPIR-V kompiliert und eingebettet; Reflection folgt in R1 | A2 | fertig |
| REND-05 | Render-Graph | Passes und Ressourcen deklarieren, Barrieren, Verwerfen und transiente Texturen automatisch (`ngine.render`, [ADR 0026](adr/0026-render-graph-bindless.md)) | R1.2 | fertig |
| REND-06 | Bindless | Texturen und Sampler über Indizes in einem Descriptor-Satz statt Sätzen pro Draw ([ADR 0026](adr/0026-render-graph-bindless.md)) | R1.2 | fertig |
| REND-07 | PBR-Materialien | glTF Metallic-Roughness mit GGX, Smith und Schlick; Materialien als Feld im GPU-Speicher mit bindlosen Texturen (`MaterialStore`, [ADR 0027](adr/0027-gltf-assets-material-store.md)); Alpha-Maske und unsortiertes Überblenden | R1.3 | fertig |
| REND-08 | Kamera | Komponente `Camera` mit umgekehrter Tiefe und unendlicher Ferne, kamerarelativ über `WorldTransform`; freie Steuerung in der Sandbox | R1.3 | fertig |
| REND-09 | Licht und Schatten | Lichter als Komponenten (`DirectionalLight`, `PointLight`, `SpotLight`); Sonne mit vier Cascaded Shadow Maps, eingerastet gegen Flimmern; Punkt- und Spotlichter aus einer Liste im GPU-Speicher ([ADR 0028](adr/0028-lights-cascaded-shadows.md)). Seit R6.3 werfen ausgewählte Spot- und Punktlichter (`cast_shadows`) Schatten aus einem Atlas mit Budget je Qualitätsstufe und Vorrang (`shadow_priority`, sonst nach Größe auf dem Bild), Netze können sich mit `MeshRenderer::cast_shadows` heraushalten, und Lichter flackern als Darstellung (`flicker`) aus der Zeit der Welt ([ADR 0058](adr/0058-froxel-grid-shadow-atlas.md)) | R1.4 / R6.3 | fertig |
| REND-10 | GPU-Culling | Frustum- und Occlusion-Culling auf der GPU: Meshlets gegen Stumpf, Normalenkegel und Hi-Z in zwei Phasen (R3.5, [ADR 0043](adr/0043-gpu-driven-meshlets.md)) | R3 | fertig |
| REND-11 | Post-Processing | Tone Mapping (Khronos PBR Neutral, Belichtung aus der Kamera, R1.3); seit R6.2 Bloom aus einer Kette verkleinerter Bilder, automatische Belichtung aus einem Histogramm auf der GPU mit Grenzen in Blendenstufen pro Szene und Farbkorrektur über eine Tabelle 32³, eingestellt über die Komponente `PostProcess` der Kamera ([ADR 0057](adr/0057-taa-motion-vectors-post-chain.md)) | R1.3 / R6.2 | fertig |
| REND-12 | Globale Beleuchtung | Indirektes Licht für veränderbare Welten über ein Gitter aus Probes in Kaskaden um die Kamera (nach DDGI): Strahlen per Ray Query, Licht am Treffer aus Sonne mit Schattenstrahl, Himmel, Emission und den Probes selbst (mehrere Sprünge über die Bilder), Bestrahlung und Abstand oktaedrisch je Probe, Test nach Tschebyschow gegen Lecks, Probes in Geometrie ohne Licht; Verdeckung (AO) nach dem Vorwärts-Pass per Strahl oder im Bildraum. Ohne Raytracing Umgebungslicht aus dem Himmel und Verdeckung im Bildraum. Schalter `global_illumination`, `ambient_occlusion`, Prüfansichten, Gitter und Strahlen je Qualitätsstufe (Sandbox `--no-gi`, `--no-ao`, `--show-indirect`, `--show-occlusion`, Fenster „Rendering“; R6.6, [ADR 0061](adr/0061-raytracing-rhi-global-illumination.md)) | R6.6 | fertig |
| REND-13 | Mesh Shader | GPU-getriebene Geometrie mit Meshlets und Culling auf der GPU, wo die Stufe vorhanden ist; sonst Vertex-Pipeline mit Compute-Culling (R3.5, [ADR 0043](adr/0043-gpu-driven-meshlets.md)) | R3 | fertig |
| REND-14 | Raytracing | Beschleunigungsstrukturen in der RHI (BLAS, TLAS, Bau mit Arbeitsspeicher), nur Ray Queries. BLAS je Teilnetz, je Chunk der Stufen 0 und 1 und je verformter Figur, gebaut mit Budget je Bild nach Abstand, alte Fassung bis zum Bau; TLAS jedes Bild per Compute aus der Instanztabelle bis `ray_distance`. Weiche Schatten der Sonne per Strahl mit Kaskaden dahinter, AO und GI (REND-12) per Strahl, Alpha-Masken in Strahlen. Ohne die Stufe, mit `--baseline` oder `--no-raytracing` Kaskaden und Verfahren im Bildraum (R6.6, [ADR 0061](adr/0061-raytracing-rhi-global-illumination.md)) | R6.6 | fertig |
| REND-15 | Debug-Zeichnen | Linien, Boxen, Kugeln und Achsenkreuze in der Welt (`Renderer::debug()`, R1.4); Text in der Welt über `DebugDraw::text()`, im Editor über die Zeichenliste der UI gezeichnet (R2.3) | R1.4 / R2.3 | fertig |
| REND-18 | Clustered Shading | Lichter per Compute-Pass in Zellen des Sichtstumpfs (Froxel, exponentiell in der Tiefe) als Bitmaske je Zelle; der Vorwärts-Pass liest pro Pixel nur die Lichter seiner Zelle. Gitter je Qualitätsstufe, abschaltbar (`Renderer::clustered_lights`, `--no-clusters`), Wärmekarte der Lichter je Pixel (`--show-lights`) ([ADR 0058](adr/0058-froxel-grid-shadow-atlas.md)) | R6.3 | fertig |
| REND-17 | Kantenglättung und Qualitätsstufen | Temporale Kantenglättung (TAA) mit Jitter, Bewegungsvektoren für Kamera, bewegte und verformte Netze und Terrain, Begrenzung auf die Nachbarschaft und Nachschärfen, abschaltbar (`Renderer::temporal_aa`, `--no-taa`, Fenster „Rendering“ im Editor; R6.2, [ADR 0057](adr/0057-taa-motion-vectors-post-chain.md)); Qualitätsstufen Niedrig, Mittel, Hoch, Ultra für alle Effekte: seit R6.1 `render::Quality` und `RenderSettings` mit Schatten und Prüfung auf Verdeckung, `Renderer::apply_settings()`, `ngine_sandbox --quality` ([ADR 0056](adr/0056-persistent-instances-anchor-quality-levels.md)), seit R6.2 mit TAA, Nachschärfen, Bloom und Belichtung, in R6.3 bis R6.8 um jeden neuen Effekt ergänzt (gemessen auf allen vier Stufen im Review von R6) | R6.1 bis R6.8 | fertig |
| REND-19 | Hochskalieren und dynamische Auflösung | Szene in `resolution_scale` mal der Größe des Ziels (Stufe Niedrig 67 %, Mittel 85 %), temporales Hochskalieren im TAA (TAAU: 3 × 3 Pixel der Szene je Pixel des Ziels mit Jitter, mehr Schritte des Jitters), Nachbearbeitung in der Größe des Ziels; dynamische Auflösung nach einem Ziel für die GPU-Zeit (`dynamic_resolution`, `gpu_target_ms`). Dazu ein Denoiser für Verdeckung und indirektes Licht in der Auflösung der Szene (TD-89, TD-90). Sandbox `--resolution`, `--dynamic-resolution`, `--no-denoise`, Fenster „Rendering“; FSR, DLSS oder XeSS später als Adapter an derselben Stelle (R6.7, [ADR 0062](adr/0062-denoiser-upscaling-impostors.md)) | R6.7 | fertig |
| REND-20 | Impostors | Ferne Bäume und Büsche mit eingebauter Form ab `impostor_distance` (Stufen 40 bis 130 m) als Ansichten aus einem Atlas (8 × 8 Ansichten der oberen Halbkugel, halb-oktaedrisch, Grundfarbe und Normale mit Tiefe), beim Anlegen der Pflanzentabelle auf der CPU gebacken; Übergang mit wanderndem Rauschen über das TAA (TD-77). Sandbox `--no-impostors` (R6.7, [ADR 0062](adr/0062-denoiser-upscaling-impostors.md)) | R6.7 | fertig |
| REND-21 | GPU-Partikel | Emitter als Komponente `ParticleEmitter` (reflektiert, repliziert; Form, Rate und Ausbruch, Bewegung mit Wind und Unruhe, Farbe und Größe über das Leben, Selbstleuchten, Licht). Simulation, Licht (Sonne, Lichter der Zelle, Himmel, Nebel), Sortieren nach 1 024 Fächern der Tiefe und ein indirekter Draw auf der GPU, weich an Geometrie, Flipbooks aus dem Code; feste Bereiche je Emitter in einem Puffer mit Budget je Qualitätsstufe (4 096 bis 32 768), neue Partikel nach der Zeit der Welt, damit alle Clients dasselbe Feuer sehen. Lagerfeuer und Fackeln als Prefabs, Staub beim Graben. Sandbox `--no-particles`, `--no-soft-particles`, `--particle-budget`, Fenster „Rendering“ (R6.8, [ADR 0063](adr/0063-gpu-particles-decals-light-masks-camera-effects.md)) | R6.8 | fertig |
| REND-22 | Decals | Komponente `Decal` (reflektiert, repliziert): Box mit Form aus einem eingebauten Atlas (Blut, Tropfen, Fußabdruck, Zeichen, Brandfleck), projiziert auf Netze und Terrain in Grundfarbe und Roughness, ausgeblendet nach Neigung; bis zu 64 je Bild in eigenen Bits der Froxel-Zellen. Sandbox `--no-decals` (R6.8, [ADR 0063](adr/0063-gpu-particles-decals-light-masks-camera-effects.md)) | R6.8 | fertig |
| REND-23 | Lichtmasken | Masken für Spotlichter (`SpotLight::cookie`: Taschenlampe, Fenster, Blätter, oder eigene Textur) und Lichtprofile aus IES-Dateien (LM-63, Typ C) für Spot- und Punktlichter, auch im Nebel und auf Partikeln; die Taschenlampe der Spielfigur hat ein Muster. Sandbox `--no-light-masks` (R6.8, [ADR 0063](adr/0063-gpu-particles-decals-light-masks-camera-effects.md)) | R6.8 | fertig |
| REND-24 | Kameraeffekte | Tiefenschärfe und Bewegungsunschärfe (aus den Bewegungsvektoren) als Compute-Pässe nach dem TAA, Vignette, Filmkorn, chromatische Aberration und Linsenschmutz im Tone Mapping, Linsenreflexe (Lens Flare im Bildraum wie in Unreal und Unitys HDRP: skalierte Geisterbilder und Ring aus einer Stufe des Bloom); Felder in `PostProcess`, aus Skripten steuerbar (Skript `Danger`). Sandbox `--no-camera-effects`, `--danger`, `--lens-flare` (R6.8, [ADR 0063](adr/0063-gpu-particles-decals-light-masks-camera-effects.md)) | R6.8 | fertig |
| REND-25 | Spiegelungen | Spiegelungen im Bildraum (SSR) und per Strahl für nasse Flächen, Wasser und Metall; mit Wasser (NAT-07) | später | Idee |
| REND-26 | Durchscheinen | Licht von hinten durch Blätter, Gras und Haut (einfaches Subsurface Scattering) | später (in R6.8 nicht umgesetzt) | Idee |

## Welt und ECS

| ID | Feature | Beschreibung | Wann | Status |
| --- | --- | --- | --- | --- |
| WORLD-01 | ECS | flecs hinter `World`, `Entity` und `Query`; Systeme über `Schedule` auf dem Job-System ([ADR 0019](adr/0019-systems-on-job-system.md)) | A4 | fertig |
| WORLD-02 | Entity-API | Bequeme Schicht im Stil von GameObjects (`entity.set(...)`, `get<T>()`, `name()`); in C# `Entity` mit `ref T Get<T>()`, `Set`, `Remove`, Eltern, Namen und `World.Query` über die Chunks ([ADR 0047](adr/0047-script-components-bindings-hot-reload.md)) | A4 / R4.4 | fertig |
| WORLD-03 | Hierarchie | Eltern-Kind-Beziehungen (A4); `Transform` und `WorldTransform`, Propagation Eltern vor Kindern mit `update_transforms()` (R1.1), nur für geänderte Teilbäume (R2.3) | A4 / R1.1 / R2.3 | fertig |
| WORLD-04 | Prefabs | Vorlagen als `.prefab`-Datei, Instanzen in der Welt voll ausgebaut, in Szenen als Kennung mit Überschreibungen auf Feldebene; geänderte Vorlagen ziehen alle Instanzen nach (Hot Reload), im Editor anlegen, übernehmen, aufbrechen und aus dem Asset-Browser ziehen ([ADR 0037](adr/0037-prefabs-field-overrides.md)); seit R4.4 entfernte Knoten und Komponenten und verschachtelte Instanzen ([ADR 0048](adr/0048-prefab-removals-nested-instances.md)) | R2.5 / R4.4 | fertig |
| WORLD-05 | Szenen speichern und laden | JSON über Reflection, Hierarchie bleibt erhalten (A4); binär als `.nscene` mit Typtabelle (R2.5) | A4 / R2.5 | fertig |
| WORLD-06 | 64-Bit-Weltpositionen | Große Welten ohne Zittern: Positionen in 64 Bit, gezeichnet relativ zur Kamera ([ADR 0012](adr/0012-64bit-world-coordinates.md)); `--far` zeigt es | R1.1 | fertig |
| WORLD-07 | Welt-Partitionierung | Räumliche Aufteilung für Sichtbarkeit und Streaming; R3.3: Baum von Chunks in Stufen, ausgeglichen, um mehrere Beobachter ([ADR 0041](adr/0041-lod-octree-surface-nets-streaming.md)) | R3 | fertig |
| WORLD-08 | Streaming | Welt-Teile nach Kameraposition laden und entladen; R3.3: Terrain lädt um `TerrainObserver` im Job-System mit Budget, Übernahme in einem Schritt, Speicher begrenzt; Renderer lädt neue Netze mit Budget pro Frame und tauscht sie auf einmal; R3.4: Änderungen überleben Entladen und Neuladen | R3 | fertig |
| WORLD-09 | Befehlspuffer | Strukturänderungen aus Systemen heraus sammeln und nach dem Schedule in fester Reihenfolge ausführen (`Commands`, [ADR 0044](adr/0044-game-loop-phases-fixed-step-commands.md)) | R4.1 | fertig |
| WORLD-10 | Phasen für Systeme | Systeme in Phasen (feste Simulation, Bild, Nachbereitung) und mit expliziter Reihenfolge, Spielschleife mit festem Zeitschritt und Interpolation (`Simulation`, [ADR 0044](adr/0044-game-loop-phases-fixed-step-commands.md)) | R4.1 | fertig |

## Voxel-Terrain

| ID | Feature | Beschreibung | Wann | Status |
| --- | --- | --- | --- | --- |
| VOX-01 | Dichtefeld | Dichte (8 Bit, Abstand) und Material pro Sample ([ADR 0021](adr/0021-surface-nets-8bit-density.md)); D1: ein Gitter; R3.1: Chunks mit 32³ Samples zu 0,5 m, leere und volle Chunks als ein Wert ([ADR 0038](adr/0038-terrain-chunks-shared-geometry.md)) | D1 / R3 | fertig |
| VOX-02 | Meshing | Surface Nets ([ADR 0021](adr/0021-surface-nets-8bit-density.md)); D1: ein Chunk; R3.1: nahtlose Chunk-Grenzen über eine Randschicht der Nachbarn, Meshing im Job-System; R3.3: `LodMesher` über Stufen des LOD-Baums | D1 / R3 | fertig |
| VOX-03 | Bearbeiten zur Laufzeit | Abbauen, Auftragen, Glätten, ohne Ruckler; D1: Kugel-Pinsel und Strahltest, Neu-Meshing im selben Frame; R3.1: Pinsel und Strahltest über Chunk-Grenzen, nur betroffene Chunks neu gemesht; R3.4: Ebnen und Bemalen, Pinsel auf endlosen Terrains über Deltas, Strahltest über alle Stufen | D1 / R3 | fertig |
| VOX-04 | LOD | Gröbere Chunks in der Ferne ohne Risse; R3.3: Surface Nets über Stufengrenzen mit Nahtpolygonen, Test ohne offene Kanten ([ADR 0041](adr/0041-lod-octree-surface-nets-streaming.md)) | R3 | fertig |
| VOX-05 | Prozedurale Welt | Grundwelt aus Rauschen und Regeln; R3.2: eigenes deterministisches Rauschen und Generator mit Hügeln, Felswänden und Schichten, bitgleich auf Linux und Windows ([ADR 0039](adr/0039-deterministic-noise-rule-generator.md)); R3.3: grobe Stufen und endloses Terrain mit Streaming | R3 | fertig |
| VOX-06 | Deltas | Nur Änderungen speichern und übertragen; R3.4: Deltas pro Chunk der Stufe 0 gegenüber der Grundwelt, als Lauflängen mit Varints kodiert, fließen in alle Stufen ein, überleben das Entladen und liegen als Regionen-Dateien neben der Szene ([ADR 0042](adr/0042-terrain-deltas-region-files.md)); R5.4: übertragen als ganze Deltas pro Chunk vom Server (NET-06), grobe Stufen über einen Index ([ADR 0054](adr/0054-terrain-deltas-over-network.md)) | R3 / R5 | fertig |
| VOX-07 | Materialien | Mehrere Materialien pro Oberfläche mit Übergängen (Triplanar); R3.2: Gewichte je Eckpunkt mit Palette pro Chunk, Tabelle mit Texturen, triplanar im Shader ([ADR 0040](adr/0040-terrain-materials-weights-triplanar.md)); R4.3: Materialtabelle als Asset (`terrain/default.terrain-materials`) mit Reibung, Rückprall und Schritten, Fenster im Editor, Hot Reload, Texturen gekocht als KTX2 ([ADR 0046](adr/0046-terrain-collision-character-virtual.md)); mehr als acht Materialien pro Chunk bei Bedarf (TD-38) | R3 / R4.3 | fertig |
| VOX-08 | Kollision | Physik-Formen aus den Voxeln: `MeshShape` pro Chunk der Stufe 0 aus dem Netz, in Jobs gebaut, nur um Körper, Figuren und Beobachter, Einfrieren ohne Form, Ersetzen nach dem Graben, Material pro Dreieck ([ADR 0046](adr/0046-terrain-collision-character-virtual.md)) | R4.3 | fertig |
| VOX-09 | Höhlen und Überhänge | Echte 3D-Strukturen statt Höhenkarte; R3.2: Überhänge an steilen Stellen, Tunnel und Kavernen aus 3D-Rauschen | R3 | fertig |
| VOX-10 | Statik | Einstürzende Strukturen ohne Halt | später | Idee |

## Natur und Atmosphäre

Aus der Spielidee abgeleitet: faszinierende Natur mit Horror-Elementen.

| ID | Feature | Beschreibung | Wann | Status |
| --- | --- | --- | --- | --- |
| NAT-01 | Vegetation | Büsche und Bäume je Chunk aus Material, Neigung, Dichtefeld und Startwert verteilt, bitgleich auf allen Plattformen und ohne Netzverkehr (`voxel::place_plants()`, Prüfsumme), in Jobs der Welt bis Stufe 2; Graben nimmt sie mit. Arten als Asset `terrain/default.vegetation` (Busch, Laubbaum, Nadelbaum mit eingebauten Formen oder Modell), `Vegetation` am Terrain mit Dichte und Lichtung. Gezeichnet als Instanzen mit Meshlets, Ausblenden in der Ferne, Schatten nur in der Nähe; Gras als Halme im Vertex-Shader aus den Netzen der Chunks in der Nähe; Stämme als Kapseln in der Kollision der Stufe 0. Weiten und Dichten je Qualitätsstufe, abschaltbar (`--no-vegetation`, `--no-grass`) ([ADR 0060](adr/0060-vegetation-deterministic-distribution.md)) | R6.5 | fertig |
| NAT-02 | Wind | Globale Komponente `Wind` (Richtung, Stärke, Böen), repliziert und gespeichert; Böen als Rauschen, das mit dem Wind zieht, Biegung von Gras, Büschen und Bäumen im Shader mit Bewegungsvektoren; der Nebel zieht mit demselben Wind. Abschaltbar (`--no-wind`), Stärke mit `--wind` ([ADR 0060](adr/0060-vegetation-deterministic-distribution.md)) | R6.5 | fertig |
| NAT-03 | Tag-Nacht-Wechsel | Uhr als globale Komponente `TimeOfDay` (Uhrzeit, Tempo, Tag im Jahr, Breite), die der Server im festen Schritt zählt und repliziert; Clients glätten sie im Takt der Interpolation (`TimeOfDayFollower`). Sonne und Mond sind `DirectionalLight` mit `Celestial` und folgen der Uhr, nie beide zugleich; Skripte lesen die Uhrzeit (Laterne geht abends an). Sandbox `--time`, `--timelapse`, `--night` ([ADR 0059](adr/0059-atmosphere-time-of-day-volumetric-fog.md)) | R6.4 | fertig |
| NAT-04 | Himmel und Atmosphäre | Atmosphäre nach Hillaire aus Tabellen (Durchlässigkeit, Mehrfachstreuung, Himmelsansicht, Luftperspektive 32³), Himmel mit Sonne, Mond und Sternen, Umgebungslicht aus dem Himmel als sphärische Harmonische statt fester Farben; Werte der Luft in der Komponente `Atmosphere`; abschaltbar (`Renderer::sky`, `--no-sky`) ([ADR 0059](adr/0059-atmosphere-time-of-day-volumetric-fog.md)) | R6.4 | fertig |
| NAT-05 | Volumetrischer Nebel | Nebel in einem Froxel-Gitter (Hoch 160 × 90 × 64, je Stufe gröber oder feiner): Dichte aus Höhe, Nebel der Nacht und Schwaden im Wind, Streuung von Sonne und Mond mit Kaskaden und von lokalen Lichtern mit Schatten aus dem Atlas, über Bilder geglättet und auf die Nachbarzellen begrenzt (bewegte Lichter ziehen keine Schlieren); Vorwärts-, Terrain- und Durchsichtiges lesen ihn mit. Abschaltbar (`Renderer::fog`, `--no-fog`), Dichte zum Prüfen mit `--fog` ([ADR 0059](adr/0059-atmosphere-time-of-day-volumetric-fog.md)) | R6.4 | fertig |
| NAT-06 | Wetter | Regen, Sturm, Wolken | später | Idee |
| NAT-07 | Wasser | Flüsse, Seen; eigener Reifegrad nach dem Review (R7), zusammen mit Spiegelungen (REND-25). Das Datenformat im Voxel-Terrain (Füllstand je Sample, Deltas, Netz) legt schon die Iteration zum Voxel-Terrain in R7 fest | Format R7, sonst nach R7 | geplant |

## Physik

| ID | Feature | Beschreibung | Wann | Status |
| --- | --- | --- | --- | --- |
| PHYS-01 | Physik-Welt | Jolt hinter `PhysicsWorld` mit Positionen in doppelter Genauigkeit, auf dem Job-System, Schritt als Stufe der festen Simulation, reproduzierbar im selben Build ([ADR 0045](adr/0045-physics-jolt-double-precision.md)) | R4.2 | fertig |
| PHYS-02 | Starre Körper | Kollision und Dynamik: Komponenten `RigidBody` und `Collider` (Kugel, Quader, Kapsel, konvexe Hülle und Dreiecksnetz aus Modellen), unbewegt, kinematisch und dynamisch, Kontakte und Auslöser über den `EventBus`, Kollisionsformen im Editor | R4.2 | fertig |
| PHYS-03 | Character Controller | Bewegung von Spielfiguren: `CharacterController` und `CharacterMotion` über Jolts `CharacterVirtual`, Hänge, Stufen, Springen, Ducken, Schieben, Ereignisse `CharacterLanded` und `CharacterStep`; Steuerung mit Ich- und Schulterkamera und Graben in `apps/common` ([ADR 0046](adr/0046-terrain-collision-character-virtual.md)) | R4.3 | fertig |
| PHYS-04 | Raycasts und Abfragen | Für Gameplay, Bauen, KI: Strahl (nächster und alle Treffer), Form, Überlappung, mit Ebenen, Sensoren und ausgenommener Entity | R4.2 | fertig |

## Animation

| ID | Feature | Beschreibung | Wann | Status |
| --- | --- | --- | --- | --- |
| ANIM-01 | Skelett-Animation | Skins und Clips aus glTF, lineares Skinning mit vier Einflüssen im Compute-Pass, beide Zeichenpfade ([ADR 0050](adr/0050-animation-gpu-skinning.md)) | R4.6 | fertig |
| ANIM-02 | Blending | Zustandsautomat als `.animgraph` mit Hot Reload, 1D-Blend, weiche Übergänge, Ereignisse in Zuständen, Steuerung aus C# | R4.6 | fertig |
| ANIM-03 | Inverse Kinematik | Füße auf unebenem Terrain | später | Idee |

## Audio

| ID | Feature | Beschreibung | Wann | Status |
| --- | --- | --- | --- | --- |
| AUD-01 | Audio-Gerät | miniaudio hinter `AudioDevice` (Gerät und Dekodieren), eigener Mixer mit Bussen und Strömen, Null-Gerät ohne Soundkarte ([ADR 0049](adr/0049-audio-own-mixer-miniaudio.md)) | R4.5 | fertig |
| AUD-02 | 3D-Klang | Positionierung, Abschwächung, Panning, Doppler über `AudioSource` und `AudioListener`; Klangsätze, Schritte nach dem Material des Bodens | R4.5 | fertig |
| AUD-03 | Hall und Verdeckung | Räume und Wände beeinflussen den Klang, wichtig für Horror | später | Idee |

## Scripting

| ID | Feature | Beschreibung | Wann | Status |
| --- | --- | --- | --- | --- |
| SCR-01 | .NET-Hosting | Eingebettetes .NET 10 über hostfxr, Aufrufe in beide Richtungen über Funktionszeiger ([ADR 0023](adr/0023-dotnet-hosting-hostfxr.md)) | D2 / R4.4 | fertig |
| SCR-02 | Bindings | Aus der Reflection erzeugte C#-Structs und -Enums (`ngine_bindgen`, Komponenten der Anwendung zur Laufzeit), Prüfung der Anordnung beim Start; Eingabe, Physik, Terrain und Ereignisse über eine Tabelle von Hand ([ADR 0047](adr/0047-script-components-bindings-hot-reload.md)) | R4.4 | fertig |
| SCR-03 | Skript-Komponenten | Jede Klasse, die von `NGine.Script` erbt, ist ein Typ der Registry: Felder im Inspector, in Szenen, Prefabs und im Spielmodus; `Start`, `FixedUpdate`, `Update`, `Stop` und Ereignisse der Physik; fehlende Klassen bleiben als JSON erhalten | R4.4 | fertig |
| SCR-04 | Hot Reload | `dotnet build` im Hintergrund beim Speichern einer `.cs`-Datei, Neuladen im laufenden Spiel mit Feldwerten, Fehler mit Datei und Zeile im Fenster „Scripts“, ohne SDK die letzte DLL aus dem Cache | D2 / R4.4 | fertig |
| SCR-05 | Skripte im Netz | R5.5: Skript-Domänen mit Rollen in einer Laufzeit; ohne Attribut nur auf dem Server, `[Client]` nur auf Clients, `[Everywhere]` auf beiden (`Net.Role`); `[Replicated]` und `[Local]` für Felder in den Schnappschüssen, auf Clients nur lesbar mit Warnung; `Net.Broadcast()`, `Net.Send()` und `OnNetEvent`; `Input.For(figur)` ([ADR 0055](adr/0055-listen-server-script-worlds-net-events.md)) | R5.5 | fertig |

## Netzwerk

| ID | Feature | Beschreibung | Wann | Status |
| --- | --- | --- | --- | --- |
| NET-01 | Transport | GameNetworkingSockets hinter `Transport` ([ADR 0024](adr/0024-networking-gns-snapshots.md)); R5.2: simulierte Verzögerung und Verlust (`Transport::simulate()`, `--net-sim`), Ping, Verlust und Datenraten in den Statistiken | D3 / R5 | fertig |
| NET-02 | Dedizierter Server | Headless-Build ohne Grafik (`ngine_sandbox --server`); R5.1: rechnet über `game::GameWorld` den Spielplatz oder eine Szene mit Terrain, Physik, Skripten und Automaten im festen Takt, eine Figur pro Client, gesteuert von dessen Aktionen ([ADR 0051](adr/0051-game-world-dedicated-server.md)) | D3 / R5 | fertig |
| NET-03 | Listen-Server | Ein Spieler hostet; R5.5: Server und Client im selben Prozess über ein Paar im Speicher (`Transport::connect_local`), `game::ListenServer` mit eigener Welt und gemeinsamem Job-System, `ngine_sandbox --host [port]` (auch `--headless`), im Editor „Play as listen server“ mit Ansicht der Server-Welt; Ereignisse und Einmal-Klänge vom Server im Takt der Interpolation ([ADR 0055](adr/0055-listen-server-script-worlds-net-events.md)) | R5 | fertig |
| NET-04 | Replikation | Geänderte Komponenten an Clients senden; in D3 volle Schnappschüsse über die Reflection, seit R5.1 auch Aktionen der Spieler zum Server und die Figur zum Client (`replication:input`); R5.2: Markierung in der Reflection, Deltas gegen den bestätigten Stand, quantisierte Transforms, Relevanz und Budget pro Client, Interpolation, Client mit Fenster und Fenster „Network“, `--bots` ([ADR 0052](adr/0052-replication-deltas-relevance.md)) | D3 / R5 | fertig |
| NET-05 | Vorhersage | Client-seitige Vorhersage und Korrektur; R5.3: nummerierte Befehle pro festem Schritt mit Warteschlange auf dem Server, Vorhersage der eigenen Figur mit der Physik im Modus `remote`, Abgleich ab 1 cm oder 5 cm/s mit Neurechnen, Glättung, Korrekturen nach Ursache im Fenster „Network“ ([ADR 0053](adr/0053-commands-prediction-reconciliation.md)) | R5 | fertig |
| NET-06 | Voxel-Synchronisation | Terrain-Änderungen effizient verteilen; R5.4: Graben als Aktion im Befehl, der Server gräbt aus seiner Figur und verteilt die geänderten Deltas zuverlässig mit Bestätigung, in 150 m sofort und sonst nach Abstand mit 128 KB/s, Beitritt mit „Umgebung vollständig“, eigener Pinsel sofort bis zur Bestätigung ([ADR 0054](adr/0054-terrain-deltas-over-network.md)) | R5 | fertig |

## Assets

| ID | Feature | Beschreibung | Wann | Status |
| --- | --- | --- | --- | --- |
| ASSET-01 | glTF-Import | `.gltf` und `.glb` über fastgltf in CPU-Daten (`ngine.asset`): Meshes, Materialien, Bilder, Hierarchie; Modelle als Entities ([ADR 0027](adr/0027-gltf-assets-material-store.md)) | R1.3 | fertig |
| ASSET-02 | Texturen | Quellbilder über stb_image mit Mip-Stufen (R1.3, ab R2.4 auf der CPU); gekocht als KTX2 mit Basis Universal (UASTC), geladen als BC7 oder RGBA8 je nach GPU (R2.5, [ADR 0036](adr/0036-cooked-assets-ktx2-cache.md)) | R1.3 / R2.5 | fertig |
| ASSET-03 | Asset-Pipeline | glTF zu gekochten Modellen mit MikkTSpace-Tangenten und KTX2-Texturen in einem Cache, neu gekocht nur bei geänderten Quellen; im Editor beim Laden, mit „Cook all“ (seit R3.4 im Hintergrund mit Fortschritt und Abbrechen) oder mit `ngine_cook` ([ADR 0036](adr/0036-cooked-assets-ktx2-cache.md)) | R2.5 | fertig |
| ASSET-04 | Ressourcen-Manager | Handles mit Referenzzählung, Laden im Hintergrund über das Job-System, Entladen ungenutzter Ressourcen, Neuladen samt Abhängigkeiten; Uploads über eine eigene Transfer-Queue ([ADR 0033](adr/0033-asset-ids-meta-resource-manager.md), [ADR 0035](adr/0035-transfer-queue-concurrent-sharing.md)) | R2.4 | fertig |
| ASSET-05 | Asset-IDs | Stabile 64-Bit-Kennungen in `.meta`-Dateien neben den Quellen, `AssetRef` für Teile eines Assets; `MeshRenderer` verweist darüber, Szenen mit Modellen sind vollständig speicherbar ([ADR 0033](adr/0033-asset-ids-meta-resource-manager.md)) | R2.4 | fertig |

## Editor

| ID | Feature | Beschreibung | Wann | Status |
| --- | --- | --- | --- | --- |
| EDIT-01 | Editor-Gerüst | Eigene Anwendung mit Dear ImGui und Docking (`apps/editor/`, `ngine.editor_ui`, [ADR 0029](adr/0029-editor-imgui-over-rhi.md)) | R2.1 | fertig |
| EDIT-02 | Viewport | Szene im Editor rendern, Kamera steuern (Textur, die dem Fenster folgt; freie Kamera wie in der Sandbox) | R2.1 | fertig |
| EDIT-03 | Szenenbaum | Entities und Hierarchie; Auswahl auch per Klick im Viewport (ID-Puffer), Umbenennen, Umhängen per Ziehen | R2.2 | fertig |
| EDIT-04 | Inspector | Komponenten über Reflection bearbeiten; Felder allein aus der Reflection mit Enums, Bereichen und Hinweisen (Farbe, Rotation, Winkel), `ngine.edit` | R2.2 | fertig |
| EDIT-05 | Gizmos | Verschieben, Drehen, Skalieren, lokal und global, mit Raster und Undo; Treffertests über Strahlen in `ngine.edit` ([ADR 0031](adr/0031-gizmos-own-math-ui-draw-list.md)) | R2.3 | fertig |
| EDIT-06 | Spielen im Editor | Spiel im Editor starten, pausieren und stoppen; die Welt kommt bitgenau zurück ([ADR 0032](adr/0032-play-in-editor-binary-snapshot.md)). C#-Skripte laufen im Spielmodus mit, ihre Felder zeigt und ändert der Inspector während des Spielens (R4.4) | R2.3 / R4.4 | fertig |
| EDIT-07 | Undo und Redo | Alle Editor-Aktionen umkehrbar; Befehle mit reflektierten Werten ([ADR 0030](adr/0030-undo-commands-reflected-values.md)) | R2.2 | fertig |
| EDIT-08 | Voxel-Werkzeuge | Terrain im Editor formen und bemalen; R3.4: Abtragen, Auftragen, Glätten, Ebnen und Bemalen mit Radius, Stärke und Material, Kreis als Vorschau auf dem Terrain, ein Strich ein Schritt im Verlauf mit Undo und Redo über Deltas | R3 | fertig |
| EDIT-09 | Asset-Browser | Assets finden (Liste mit Filter) und Modelle ins Viewport ziehen (Undo-Schritt); seit R2.5 auch Prefabs ziehen und alle Modelle kochen; Vorschaubilder und Import fremder Formate folgen später | R2.4 / R2.5 | in Arbeit |
| EDIT-10 | Log-Konsole | Log-Sink, der im Editor anzeigt (`log::RingSink`, `editor_ui::LogConsole` mit Filter nach Stufe und Text) | R2.1 | fertig |

## Spiel-UI

| ID | Feature | Beschreibung | Wann | Status |
| --- | --- | --- | --- | --- |
| UI-01 | HUD und Menüs | Oberfläche im Spiel, getrennt vom Editor (z. B. RmlUi); Bibliothek und Zeitpunkt entscheidet das Review nach R6 (R7) | R7 | Idee |
| UI-02 | Text | Schriften, Unicode, Umlaute | R7 | geplant |

## KI und Navigation

| ID | Feature | Beschreibung | Wann | Status |
| --- | --- | --- | --- | --- |
| AI-01 | Navigation | Navigationsnetze auf veränderbarem Terrain | später | Idee |
| AI-02 | Verhalten | Verhaltensbäume oder Utility-KI | später | Idee |

## Werkzeuge und Build

| ID | Feature | Beschreibung | Wann | Status |
| --- | --- | --- | --- | --- |
| TOOL-01 | CMake mit Modulen | Presets für Linux und Windows | A1 | fertig |
| TOOL-02 | CI | Bauen und testen auf Linux und Windows | A1 | fertig |
| TOOL-03 | Tests | Catch2 | A1 | fertig |
| TOOL-04 | Doku im Repository | Docs as Code, ADRs, Mermaid | K1 | fertig |
| TOOL-05 | Doku-Prüfung in CI | Kaputte Links und fehlende Seiten der Module prüfen, auch bei PRs nur mit Doku | R7.1 | fertig |
| TOOL-06 | Formatierung in CI | clang-format prüfen | A2 | geplant |
| TOOL-07 | Pakete | Installierbare Builds für Linux und Windows | Übergabe | geplant |
| TOOL-08 | GPU-Tests in CI | Vulkan-Tests und Sandbox mit Fenster über lavapipe und Xvfb, auch ohne optionale Stufen (`--baseline`) | A2 | fertig |
| TOOL-09 | Benchmark | Eigener, reproduzierbarer Benchmark ähnlich denen von Unigine: feste Szenen mit Kameraflug, Qualitätsstufen und Auflösung wählbar, Bilder pro Sekunde, Zeiten je System und Pass, Punktzahl, Bericht zum Vergleichen; als eigenständiges Paket zum Herunterladen. Seit R7.2 Schritt 2: `ngine_benchmark` mit drei Szenen (Tal am Tag, Nacht im Nebel, Höhle mit Raytracing), Vorgaben von 720p bis 8K, fester Zeitbasis oder Echtzeit, Bericht und `--compare`; seit Schritt 3 acht Stresstests (Objekte, Lichter, Pflanzen, Sichtweite, Körper, Figuren, Graben, Flug) mit Kosten je Stufe; seit Schritt 4 Server mit bis zu 64 Bots (Zeit je Tick, Bandbreite je Spieler) und `ngine_bench` mit Mikrobenchmarks der CPU-Systeme; seit Schritt 5 Pakete für Windows und Linux aus der CI, die ohne Entwicklungsumgebung laufen, und ein nächtlicher Trend; seit dem Umzug nach R7.3 das Spielen als Host mit Skripten, Klang und Bots (`--host`); Ist-Stand auf dem Referenz-PC in [R7.2](iterations/R7.2-benchmark.md#schritt-6-ist-stand) | R7.2 | fertig |
| TOOL-10 | Schnelle CI | Rückmeldung zu einem PR in kurzer Zeit: Doku-PRs ohne Bauen, ThreadSanitizer einmal pro PR und mehrfach nachts, Fensterläufe parallel im Release-Build, Caches für vcpkg und Kompilate | R7.1 | in Arbeit |
| TOOL-11 | Sanitizer und statische Analyse | AddressSanitizer und UndefinedBehaviorSanitizer neben ThreadSanitizer, clang-tidy, Abdeckung der Tests, Fuzzing von Netz, Serialisierung und Assets | R7.1 | fertig |

## Ideen-Parkplatz

Ungeordnete Ideen für Brainstorming. Beim nächsten Review entscheiden wir, ob sie in eine Komponente
wandern, und mit welchem Status.

- Perspektivische Rätsel wie in Superliminal: Objekte ändern ihre Größe je nach Blickwinkel
- Unzuverlässige Wahrnehmung für Horror: Dinge verändern sich, wenn man nicht hinsieht
- Dunkelheit als Spielmechanik: Lichtquellen sind Ressourcen
- Prozedurale Vegetation, die auf Jahreszeiten reagiert
- Replays durch deterministische Simulation
