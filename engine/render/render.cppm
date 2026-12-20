// Renderer der Engine (Laufzeit-Schicht). Er kennt nur die RHI, nie die Grafik-API dahinter
// (ADR 0004, ADR 0026).
//   :pool        transiente Texturen, über Frames hinweg wiederverwendet
//   :profiler    GPU-Zonen in Tracy über Zeitstempel
//   :graph       Render-Graph: Passes, Ressourcen, Barrieren
//   :components  Camera, MeshRenderer und Lichter für die Welt
//   :lights      Lichter der Welt als Liste für die GPU
//   :shadows     Kaskaden der Schatten: Aufteilung, Einpassen, Einrasten
//   :debug_draw  Linien, Boxen und Kugeln zur Fehlersuche
//   :materials   Materialien, Texturen und Sampler (MaterialStore)
//   :geometry    gemeinsame Geometriepuffer mit Verwaltung freier Bereiche (TD-23)
//   :meshes      Geometrie auf der GPU (MeshStore)
//   :culling     Daten und Rechnungen für das GPU-getriebene Zeichnen mit Meshlets (R3.5)
//   :instances   Instanzen dauerhaft auf der GPU: feste Plätze, Änderungen je Frame-Platz, Anker
//                (R6.1, TD-46)
//   :terrain     Netze der Chunks aller Terrains auf der GPU (R3.1), Materialtabelle (R3.2)
//   :settings    Qualitätsstufen und ihre Werte (R6.1)
//   :post        Bildaufbau ohne GPU: Jitter, Belichtung, Farbtabelle (R6.2), Größe der Szene und
//                dynamische Auflösung (R6.7)
//   :clusters    Froxel-Gitter der Lichter: Schichten, Zellen, Prüfung von Licht und Zelle (R6.3)
//   :local_shadows Schatten der Spot- und Punktlichter im Atlas: Auswahl, Kacheln, Matrizen;
//                Flackern der Lichter (R6.3)
//   :sky         Tageszeit, Atmosphäre und Nebel als Komponenten; Stand von Sonne und Mond, Licht
//                durch die Luft, Dichte des Nebels, sphärische Harmonische (R6.4)
//   :vegetation  Wind als Komponente und seine Rechnungen, eingebaute Formen der Pflanzen, Plätze
//                der Halme (R6.5)
//   :raytracing  BLAS je Geometrie mit Budget, Einträge der TLAS je Instanz, Gitter der Probes für
//                indirektes Licht (R6.6)
//   :impostors   Ansichten ferner Pflanzen in einer Atlas-Textur, gebacken auf der CPU (R6.7)
//   :effects     Partikel-Emitter, Decals, Lichtmasken (Cookies, IES) und Kameraeffekte: Rechnungen
//                und eingebaute Texturen ohne GPU (R6.8)
//   :renderer    zeichnet die Welt: Schatten, PBR vorwärts in ein HDR-Ziel, Tone Mapping; seit R3.1
//                auch Terrain aus Chunks, seit R3.2 mit Materialien und Texturen, seit R3.5
//                GPU-getrieben mit Meshlets und Hi-Z
// Dazu die interne Partition :renderer_detail mit dem Innenleben des Renderers, nur für
// renderer.cpp, pipelines.cpp, passes.cpp, terrain_pass.cpp, textures.cpp und models.cpp (TD-36).
export module ngine.render;

export import :pool;
export import :profiler;
export import :graph;
export import :components;
export import :lights;
export import :shadows;
export import :debug_draw;
export import :materials;
export import :geometry;
export import :meshes;
export import :culling;
export import :instances;
export import :terrain;
export import :settings;
// Jitter der TAA, Belichtung und Farbtabelle ohne GPU (R6.2).
export import :post;
// Lichter im Dunkeln (R6.3).
export import :clusters;
export import :local_shadows;
// Himmel, Tag-Nacht und Nebel (R6.4).
export import :sky;
// Vegetation und Wind (R6.5).
export import :vegetation;
// Raytracing und globale Beleuchtung (R6.6).
export import :raytracing;
// Impostors ferner Pflanzen (R6.7).
export import :impostors;
// Feuer, Spuren und Kamera (R6.8).
export import :effects;
export import :renderer;
