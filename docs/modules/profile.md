# ngine.profile

**Aufgabe:** Profiling über Zonen, Frame-Marken, Plots, Nachrichten und GPU-Zeitleisten (CORE-07).
Dahinter steckt Tracy ([ADR 0016](../adr/0016-profiling-macros.md)); ohne `NGINE_WITH_TRACY`
sind alle Aufrufe leer (`profile_null.cpp`).

**Schnittstelle**

- Makros in `<ngine/profile.hpp>`, der einzigen eigenen Header-Datei, weil Module keine Makros
  exportieren: `NGINE_PROFILE_ZONE(name)`, `NGINE_PROFILE_ZONE_COLOR(name, farbe)`. Sie legen die
  statische `SourceLocation` an und erzeugen eine `Zone`.
- Funktionen: `set_thread_name()`, `frame_mark()`, `plot()`, `message()`.
- GPU: `gpu_context()`, `gpu_zone_begin()`, `gpu_zone_end()`, `gpu_time()` (nachgereichte
  Zeitstempel) und `gpu_calibration()` zum Abgleich der Uhren (TD-22). Gefüllt vom `GpuProfiler`
  des Renderers.

**Abhängigkeiten:** `core`; Tracy nur in `profile_tracy.cpp`.

**Fallstricke**

- Namen für `plot()` und Zonen müssen statisch leben; Texte für GPU-Zonen werden kopiert.
- Die Zeiten je Pass, die der Benchmark ausgibt, kommen nicht von Tracy, sondern aus dem
  `GpuProfiler` des Renderers.

**Tests:** `tests/profile/` (1 Testfall, `[profile]`): Aufrufe laufen mit und ohne Tracy.

## Verlauf

Was bis R6 dazukam, aus der früheren Modultabelle der Architektur (Status: vorhanden).

- Profiling-Zonen, Frame-Marken, Plots, GPU-Zeitleisten mit nachgereichten Zeitstempeln; Adapter für Tracy, Makros in `<ngine/profile.hpp>` ([ADR 0016](../adr/0016-profiling-macros.md)).
