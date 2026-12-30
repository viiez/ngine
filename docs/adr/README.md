# Architekturentscheidungen (ADRs)

Jede Entscheidung, die schwer rückgängig zu machen ist, bekommt ein kurzes Dokument: Kontext,
Entscheidung, Konsequenzen und erwogene Alternativen. ADRs werden nicht gelöscht; eine überholte
Entscheidung bekommt den Status `ersetzt durch NNNN`.

Neue ADRs: [Vorlage](template.md) kopieren, nächste freie Nummer vergeben, im selben PR wie der
betroffene Code einreichen.

| Nr. | Entscheidung | Status |
| --- | --- | --- |
| [0001](0001-docs-as-code.md) | Dokumentation als Code im Repository | angenommen |
| [0002](0002-cpp23-modules-cmake-vcpkg.md) | C++23 mit Modulen, CMake und vcpkg | angenommen, CMake-Version ersetzt durch 0017 |
| [0003](0003-ecs-flecs.md) | Objektmodell: ECS mit flecs und Entity-API | angenommen |
| [0004](0004-vulkan-rhi-feature-tiers.md) | Vulkan 1.3 hinter einer RHI, Feature-Stufen, Slang | teilweise ersetzt durch 0014 und 0017 |
| [0005](0005-smooth-voxel-terrain.md) | Glattes Voxel-Terrain mit Dichtefeld | angenommen |
| [0006](0006-csharp-scripting-dotnet.md) | Scripting in C# über eingebettetes .NET | angenommen |
| [0007](0007-server-authoritative-multiplayer.md) | Server-autoritativer Multiplayer, Headless-Start | angenommen |
| [0008](0008-linux-first-clang.md) | Linux als Hauptplattform, Clang als Hauptcompiler | angenommen, Compiler-Version ersetzt durch 0017 |
| [0009](0009-third-party-behind-interfaces.md) | Fremdbibliotheken nur hinter Engine-Schnittstellen | angenommen |
| [0010](0010-own-logger.md) | Eigener Logger statt spdlog | angenommen |
| [0011](0011-unified-process.md) | Vereinfachter Unified Process | angenommen |
| [0012](0012-64bit-world-coordinates.md) | 64-Bit-Weltkoordinaten, kamerarelatives Rendering | angenommen |
| [0013](0013-rhi-design.md) | Aufbau der RHI: abstrakte Klassen, Backend-Fabrik, SurfaceDesc | angenommen |
| [0014](0014-modern-gpu-baseline.md) | Moderne GPU als Mindestanforderung: Vulkan 1.4, Mesh Shader, Raytracing | ersetzt durch 0017 |
| [0015](0015-own-job-system.md) | Eigenes Job-System mit Work-Stealing, ohne Fibers | angenommen, ergänzt durch 0066 |
| [0016](0016-profiling-macros.md) | Profiling mit Tracy über Makros in einem Header | angenommen |
| [0017](0017-platform-baseline-feature-tiers.md) | Plattform-Baseline Ubuntu 24.04, Vulkan 1.3 mit optionalen Feature-Stufen | angenommen, ergänzt durch 0061 |
| [0018](0018-own-reflection.md) | Eigene Reflection mit Builder-API, flecs nur als Speicher | angenommen |
| [0019](0019-systems-on-job-system.md) | Systeme auf dem eigenen Job-System statt der Pipeline von flecs | angenommen |
| [0020](0020-scene-format-json.md) | Szenen als JSON mit eigenem Parser | angenommen |
| [0021](0021-surface-nets-8bit-density.md) | Surface Nets und 8-Bit-Dichte für das Voxel-Terrain | angenommen |
| [0022](0022-vertex-pulling-bda.md) | Geometrie per Vertex Pulling über Buffer Device Address | angenommen |
| [0023](0023-dotnet-hosting-hostfxr.md) | .NET über hostfxr hosten, Skripte in entladbarem Kontext | angenommen |
| [0024](0024-networking-gns-snapshots.md) | Netzwerk über GameNetworkingSockets, Replikation per Schnappschuss über die Reflection | angenommen |
| [0025](0025-own-math-mixed-precision.md) | Eigene Mathematik in `ngine.math`, Weltlage mit gemischter Genauigkeit | angenommen |
| [0026](0026-render-graph-bindless.md) | Render-Graph über explizite Zustände, ein bindloser Descriptor-Satz | angenommen |
| [0027](0027-gltf-assets-material-store.md) | glTF über fastgltf, Bilder über stb_image, Materialien als Feld im GPU-Speicher | angenommen |
| [0028](0028-lights-cascaded-shadows.md) | Lichter als Komponenten, Cascaded Shadow Maps mit eingerasteten Kugeln, Lichtliste vorwärts | angenommen, ergänzt durch 0058, 0059 und 0061 |
| [0029](0029-editor-imgui-over-rhi.md) | Editor als eigene Anwendung, Dear ImGui hinter `ngine.editor_ui`, gezeichnet über die RHI | angenommen |
| [0030](0030-undo-commands-reflected-values.md) | Undo über Befehle mit reflektierten Werten und stabilen Entity-Kennungen | angenommen |
| [0031](0031-gizmos-own-math-ui-draw-list.md) | Gizmos selbst gebaut, Treffertests über Strahlen, gezeichnet über die Zeichenliste der UI | angenommen |
| [0032](0032-play-in-editor-binary-snapshot.md) | Spielen im Editor über eine binäre Sicherung der Welt im Dokument | angenommen |
| [0033](0033-asset-ids-meta-resource-manager.md) | Asset-IDs in `.meta`-Dateien, Ressourcen-Manager mit Handles und Laden im Hintergrund | angenommen |
| [0034](0034-hot-reload-polling-slang-runtime.md) | Hot Reload über Polling und Slang zur Laufzeit | angenommen |
| [0035](0035-transfer-queue-concurrent-sharing.md) | Uploads im Hintergrund über eine Transfer-Queue mit gemeinsam genutzten Ressourcen | angenommen |
| [0036](0036-cooked-assets-ktx2-cache.md) | Gekochte Modelle mit KTX2 und Basis Universal in einem Cache neben den Quellen | angenommen |
| [0037](0037-prefabs-field-overrides.md) | Prefabs als Dateien, Instanzen voll ausgebaut mit Überschreibungen auf Feldebene | angenommen, ergänzt durch 0048 |
| [0038](0038-terrain-chunks-shared-geometry.md) | Terrain aus Chunks mit Randschicht, Terrain als Komponente, gemeinsame Geometriepuffer | angenommen |
| [0039](0039-deterministic-noise-rule-generator.md) | Eigenes deterministisches Rauschen in `f64` ohne FMA und ein Generator aus Regeln, Prüfsumme in beiden CI-Läufen | angenommen, ergänzt durch 0060 |
| [0040](0040-terrain-materials-weights-triplanar.md) | Terrain-Materialien als Gewichte je Eckpunkt mit Palette pro Chunk, triplanar im Shader | angenommen |
| [0041](0041-lod-octree-surface-nets-streaming.md) | LOD als ausgeglichener Baum von Chunks, Surface Nets über Stufengrenzen, Streaming mit Übernahme in einem Schritt | angenommen |
| [0042](0042-terrain-deltas-region-files.md) | Terrain-Änderungen als Deltas pro Chunk der Stufe 0, kodiert als Lauflängen, gespeichert in Regionen-Dateien neben der Szene | angenommen |
| [0043](0043-gpu-driven-meshlets.md) | GPU-getriebenes Zeichnen: Meshlets, Culling gegen Stumpf, Kegel und Hi-Z in zwei Phasen, Mesh Shader mit Rückfallpfad über indirekte Draws | angenommen, ergänzt durch 0060 und 0061 |
| [0044](0044-game-loop-phases-fixed-step-commands.md) | Spielschleife mit Phasen, festem Zeitschritt, Interpolation nur für `Interpolated` und Befehlspuffer in fester Reihenfolge | angenommen |
| [0045](0045-physics-jolt-double-precision.md) | Physik mit Jolt in doppelter Genauigkeit über einen eigenen Overlay-Port, die Welt als Quelle der Wahrheit, reproduzierbar im selben Build | angenommen |
| [0046](0046-terrain-collision-character-virtual.md) | Terrain-Kollision als `MeshShape` pro Chunk um Anker mit Einfrieren, Spielfigur mit Jolts `CharacterVirtual`, Materialtabelle als Asset mit Reibung pro Dreieck | angenommen, ergänzt durch 0060 |
| [0047](0047-script-components-bindings-hot-reload.md) | Skript-Klassen als Komponententypen der Registry, C#-Bindings aus der Reflection mit Prüfung beim Start, Hot Reload über `dotnet build` im Hintergrund | angenommen |
| [0048](0048-prefab-removals-nested-instances.md) | Prefabs mit entfernten Knoten und Komponenten und verschachtelten Instanzen, Prefab-Format Version 2 | angenommen |
| [0049](0049-audio-own-mixer-miniaudio.md) | Audio mit eigenem Mixer im Thread des Geräts über miniaudio (nur Gerät und Dekodieren), Befehle ohne Sperren, Ströme in eigenem Thread, Räumlichkeit im Hauptthread | angenommen |
| [0050](0050-animation-gpu-skinning.md) | Animation mit Automaten als `.animgraph`, `AnimationSystem` in Jobs ohne Schreiben in die Welt, `PoseMode` je Animator, lineares Skinning im Compute-Pass in Bereiche des `GeometryBuffer` | angenommen |
| [0051](0051-game-world-dedicated-server.md) | Ein Zusammenbau der Simulation ohne GPU (`app::GameWorld`) für Sandbox, Editor, `--headless` und Server; Eingabe pro Figur auch für Skripte; Server im festen Takt von einem Schritt pro Bild | angenommen |
| [0052](0052-replication-deltas-relevance.md) | Replikation über Markierung in der Reflection (`replicated()`, `local()`, `Hint::Entity`) und `Schema` mit Hash; Delta pro Teil gegen den bestätigten Stand, Relevanz 150 m mit Abstufung und Budget pro Client, Interpolation 100 ms | angenommen |
| [0053](0053-commands-prediction-reconciliation.md) | Nummerierte Befehle (`Commands`, neueste drei) mit `CommandQueue` auf dem Server und Takt des Clients nach ihrer Länge; Physik auf dem Client im Modus `remote`, `Predictor` mit Abgleich ab 1 cm oder 5 cm/s, Glättung über `Interpolated::offset` | angenommen, ergänzt durch 0065 |
| [0054](0054-terrain-deltas-over-network.md) | Terrain übers Netz: Graben als Aktion im Befehl, ganze Deltas pro Chunk in der zuverlässigen Nachricht `Terrain` mit Bestätigung, Relevanz sofort und Rest nach Abstand mit 128 KB/s, vorhergesagter Pinsel bis zur Bestätigung, Index der groben Stufen (TD-41) | angenommen |
| [0055](0055-listen-server-script-worlds-net-events.md) | Listen-Server über ein Paar im Speicher (`Transport::connect_local`), Server als Baustein in `apps/common`; Skript-Domänen mit Rollen (`[Client]`, `[Everywhere]`) in einer Laufzeit, `[Replicated]`/`[Local]`; Ereignisse und Einmal-Klänge vom Server im Takt der Interpolation, Protokoll 5 | angenommen |
| [0056](0056-persistent-instances-anchor-quality-levels.md) | Dauerhafte Instanzen in `InstanceTable` mit Änderungen je Frame im Flug und Gruppen nur bei neuer Struktur, Lage relativ zu einem Anker; Durchsichtiges als eigene Kategorien im GPU-getriebenen Weg, je Teilnetz sortiert, mit Schatten; Qualitätsstufen in `RenderSettings` | angenommen, ergänzt durch 0061 |
| [0057](0057-taa-motion-vectors-post-chain.md) | TAA mit Bewegungsvektoren als zweites Farbziel des Vorwärts-Passes und Lage des letzten Frames je Instanz; Bloom, automatische Belichtung ganz auf der GPU und Farbkorrektur über eine Tabelle als Kette von Compute-Pässen; `PostProcess` als Komponente der Kamera | angenommen, ergänzt durch 0062 und 0063 |
| [0058](0058-froxel-grid-shadow-atlas.md) | Froxel-Gitter mit Bitmaske der Lichter je Zelle aus einem Compute-Pass, Vorwärts-Pass liest nur die Zelle; Schatten von Spot- und Punktlichtern in einem Atlas mit fester Aufteilung, Budget je Stufe und Vorrang; Flackern als Darstellung aus der Zeit der Welt (ergänzt 0028) | angenommen, ergänzt durch 0059 und 0063 |
| [0059](0059-atmosphere-time-of-day-volumetric-fog.md) | Atmosphäre nach Hillaire aus vier Tabellen, Umgebungslicht als sphärische Harmonische; `TimeOfDay` und `Atmosphere` als globale, replizierte Komponenten, Uhr auf dem Server, Clients glätten im Takt der Interpolation; volumetrischer Nebel in einem eigenen Froxel-Gitter mit Schatten und lokalen Lichtern; 3D-Texturen in der RHI (ergänzt 0028 und 0058) | angenommen, ergänzt durch 0060 und 0063 |
| [0060](0060-vegetation-deterministic-distribution.md) | Pflanzen je Chunk als reine Funktion der Samples nach den Regeln von ADR 0039 (Prüfsumme), in Jobs der Welt bis Stufe 2, nicht übertragen; Arten als Asset `.vegetation`; Bäume und Büsche als Instanzen mit Meshlets, Wind und Ausblenden, Gras im Vertex-Shader aus den Netzen; `Wind` als globale Komponente mit ziehenden Böen; Stämme als Kapseln in der Kollision der Stufe 0 (ergänzt 0039, 0043, 0046 und 0059) | angenommen, ergänzt durch 0062 |
| [0061](0061-raytracing-rhi-global-illumination.md) | Nur Ray Queries; Beschleunigungsstrukturen in der RHI; BLAS je Teilnetz, Chunk der Stufen 0 und 1 und verformter Figur mit Budget je Bild und alter Fassung bis zum Bau; TLAS jedes Bild per Compute aus der Instanztabelle; weiche Schatten der Sonne per Strahl mit Kaskaden dahinter, Verdeckung nach dem Vorwärts-Pass (per Strahl oder im Bildraum), indirektes Licht über Probes in Kaskaden (nach DDGI); Alpha-Masken in Strahlen; Rückfall ohne die Stufe (ergänzt 0017, 0028, 0043 und 0056) | angenommen, ergänzt durch 0062 |
| [0062](0062-denoiser-upscaling-impostors.md) | Ein Denoiser nach SVGF für Verdeckung und indirektes Licht (Verlauf über Bewegungsvektoren mit Abstand und Normale, kurz und begrenzt bei Bewegung in der Nähe, Filter nach À-trous), indirektes Licht als Verhältnis der Leuchtdichte aus dem Bewegungsziel; geschichtete Strahlen der Probes; Hochskalieren im TAA (TAAU) mit dynamischer Auflösung nach der GPU-Zeit; Impostors der eingebauten Pflanzen als halb-oktaedrischer Atlas, beim Anlegen der Pflanzentabelle gebacken (ergänzt 0057, 0060 und 0061) | angenommen |
| [0063](0063-gpu-particles-decals-light-masks-camera-effects.md) | GPU-Partikel in einem festen Puffer mit Bereichen je Emitter, Erzeugung aus der Zeit der Welt (nur der Emitter wird repliziert), Sortieren nach Tiefe in Fächern, Licht je Partikel und Licht des Emitters; Decals als Kästen in eigener Bitmaske der Froxel-Zellen, im Vorwärts-Pass auf Albedo und Rauheit; Lichtmasken (Cookies, IES-Profile) als Schichten in Texturen der Spotlichter, auch im Nebel; Kameraeffekte als Compute-Pässe aus `PostProcess` (ergänzt 0057, 0058 und 0059) | angenommen |
| [0064](0064-layers-and-module-cut.md) | Acht Schichten mit Core ganz unten und dem ECS unter der Laufzeit; `world` wird in ECS, `terrain` und `scene` geteilt, `ngine.game` als Rahmen für Spiele ohne Renderer; die CI prüft die Importe | angenommen |
| [0065](0065-predicted-actions-in-cpp.md) | Was der Client vorhersagt (Bewegung, Graben), rechnet einmal C++ auf Server und Client; C# stellt es über replizierte Felder ein und reagiert auf Ereignisse (ergänzt 0053) | angenommen |
| [0066](0066-background-jobs.md) | Hintergrundarbeit in eigener Schlange des Job-Systems (`run_background()`) mit Obergrenze, `wait()` hilft nur bei Arbeit am Bild (ergänzt 0015) | angenommen |
| [0067](0067-x86-64-v3-baseline.md) | Engine und Jolt bauen mit x86-64-v3 (AVX2, FMA, BMI2); der Compiler fasst nie von selbst zu FMA zusammen, und jedes Programm prüft die CPU vor `main()` (ergänzt 0039 und 0045) | angenommen |
