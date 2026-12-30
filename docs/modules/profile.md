# ngine.profile

**Aufgabe:** Profiling über Zonen, Frame-Marken, Plots, Nachrichten und GPU-Zeitleisten (CORE-07).
Dahinter steckt Tracy ([ADR 0016](../adr/0016-profiling-macros.md)); ohne `NGINE_WITH_TRACY`
sind alle Aufrufe leer (`profile_null.cpp`). Seit R7.2 dazu, unabhängig von Tracy, die Messung für
den Benchmark (TOOL-09): CPU-Zeit je Abschnitt und die Statistik der Bildzeiten.

**Schnittstelle**

- Makros in `<ngine/profile.hpp>`, einer der beiden eigenen Header-Dateien (die andere ist `vk.hpp` im
  Vulkan-Backend), weil Module keine Makros exportieren: `NGINE_PROFILE_ZONE(name)`, `NGINE_PROFILE_ZONE_COLOR(name, farbe)`. Sie legen die
  statische `SourceLocation` an und erzeugen eine `Zone`. `NGINE_PROFILE_SECTION(name)` misst die
  CPU-Zeit eines Abschnitts, `NGINE_PROFILE_SYSTEM(name)` setzt Zone und Abschnitt zugleich.
- `:sections` (R7.2): benannte Abschnitte (`register_section()`, höchstens `max_sections` = 256,
  danach alle in `overflow_section` „(others)“), Messung an und aus (`set_sections_enabled()`,
  Vorgabe aus), `SectionScope` misst bis zum Ende des Blocks. Die Zeiten summieren sich über alle
  Threads; `take_section_times()` liest Zeit und Aufrufe je Abschnitt und setzt sie zurück, einmal
  je Frame. Mit `set_allocation_counter()` (R7.4) kommen die Anforderungen auf dem Heap dazu, die der
  Thread im Abschnitt stellt; zählen kann sie nur der Benchmark, weil er `operator new` ersetzt.
  Gesetzt an jedem ECS-System (unter seinem Namen, in `Schedule`), an Physik
  (`PhysicsWorld::step`, `sync`, `write_back`, `characters`, `sync_terrains`), Terrain
  (`terrain::update_terrains`), Renderer (`Renderer::add_passes`, `RenderGraph::execute`) und
  Replikation (`Server::send_snapshot`, `Mirror::apply`).
- `:frames` (R7.2): `summarize_frame_times()` liefert `FrameTimeSummary` (Bilder pro Sekunde als
  Frames durch Zeit, 1 %- und 0,1 %-Low als Mittel der langsamsten Frames, Perzentile 50, 95, 99,
  99,9 der Bildzeit, längster Frame); `percentile()` und `percentile_of_sorted()` (linear zwischen
  den Rängen interpoliert), `slowest_mean_of_sorted()`, `slowest_frames()`. Die Sandbox nimmt
  `percentile()` statt ihrer fünf eigenen Kopien.
- Funktionen: `set_thread_name()`, `frame_mark()`, `plot()`, `message()`.
- GPU: `gpu_context()`, `gpu_zone_begin()`, `gpu_zone_end()`, `gpu_time()` (nachgereichte
  Zeitstempel) und `gpu_calibration()` zum Abgleich der Uhren (TD-22). Gefüllt vom `GpuProfiler`
  des Renderers.

**Abhängigkeiten:** `core`; Tracy nur in `profile_tracy.cpp`.

**Fallstricke**

- Namen für `plot()` und Zonen müssen statisch leben; Texte für GPU-Zonen werden kopiert.
- Die Zeiten je Pass, die der Benchmark ausgibt, kommen nicht von Tracy, sondern aus dem
  `GpuProfiler` des Renderers.
- Abschnitte dürfen sich schachteln (das System läuft in `Simulation::fixed_step`); ihre Zeiten
  sind deshalb keine Teile einer Summe. Ein System, das sich mit `parallel_for` aufteilt, zählt
  die Zeit des aufrufenden Threads vom Anfang bis zum Ende, nicht die Summe seiner Stücke.
- Aufwand (R7.2, Release, Clang 20, VM mit 4 Kernen): ausgeschaltet 2,4 ns je Abschnitt,
  eingeschaltet 80 bis 100 ns (zwei Mal `steady_clock`, zwei atomare Additionen). Bei 50
  Abschnitten je Frame sind das 5 µs, bei 300 Bildern pro Sekunde 0,15 % der Bildzeit; Ziel ist
  unter 1 %.

**Tests:** `tests/profile/` (12 Testfälle, `[profile]`): Aufrufe laufen mit und ohne Tracy;
Statistik der Bildzeiten gegen Hand-Werte; Abschnitte zählen je Frame, über Threads und nur
eingeschaltet, samt Anforderungen auf dem Heap und mit Überlauf in „(others)“. Seit R7.2 auch unter ThreadSanitizer.

## Verlauf

Was bis R6 dazukam, aus der früheren Modultabelle der Architektur (Status: vorhanden).

- Profiling-Zonen, Frame-Marken, Plots, GPU-Zeitleisten mit nachgereichten Zeitstempeln; Adapter für Tracy, Makros in `<ngine/profile.hpp>` ([ADR 0016](../adr/0016-profiling-macros.md)).
