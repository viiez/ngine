# ngine.shaders

**Aufgabe:** Eingebaute Shader als SPIR-V. Die Quellen sind Slang-Dateien unter
`engine/shaders/`; CMake übersetzt sie beim Bauen mit `slangc` (`ngine_compile_shader()` in
`cmake/NgineShaders.cmake`) und bettet sie ein.

**Schnittstelle:** eine Funktion je Shader und Stufe, z. B. `pbr_vertex()`, `pbr_mesh()`,
`cull_task()`, `taa_compute()`, `fog_integrate_compute()`, `particle_simulate_compute()`. Genau 75
Einträge für Szene, Terrain, Schatten, Auswahl, Bildaufbau, Himmel und Nebel, Vegetation,
Raytracing, Denoiser, Partikel und Kameraeffekte. Die Kommentare nennen die Push Constants.

**Abhängigkeiten:** `core`, `rhi` (Shader-Stufen).

**Fallstricke**

- Die Push Constants eines Shaders müssen zu den Structs im Renderer passen (meist
  `render::detail`); der Compiler prüft das nicht. Tests über lavapipe und die Validation Layers
  finden Abweichungen.
- Hot Reload übersetzt dieselben Dateien zur Laufzeit (`ngine.shader_compiler`).
- Mit rund 7 400 Zeilen Slang ist das Modul der zweitgrößte Teil des Renderers.

**Tests:** keine eigenen; jeder Shader läuft in den Tests des Renderers (`[gpu]`).

## Verlauf

Was bis R6 dazukam, aus der früheren Modultabelle der Architektur (Status: vorhanden).

- Eingebaute Slang-Shader als SPIR-V (Dreieck, Voxel-Test für die RHI, Terrain, Vollbild-Kopie, Testmuster als Compute, PBR mit gemeinsamer Beleuchtung `lighting.slang`, Schatten, Debug-Linien, Tone Mapping, Editor-UI.
- Seit R6.2 TAA `taa.slang`, Bloom `bloom.slang` und Histogramm mit Belichtung `exposure.slang` als Compute.
- Seit R6.3 Zellen der Lichter `clusters.slang` als Compute, Schatten aus dem Atlas in `lighting.slang`); `bindless.slang` für den gemeinsamen Descriptor-Satz.
