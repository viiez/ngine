# ngine.meshlet

**Aufgabe:** Meshlets ohne GPU (R3.5, [ADR 0043](../adr/0043-gpu-driven-meshlets.md)): teilt Netze
in Meshlets mit höchstens 64 Eckpunkten und 124 Dreiecken, mit Hüllkugel und Normalenkegel für das
Prüfen auf der GPU. Modelle, Terrain und Vegetation nutzen dasselbe Format.

**Schnittstelle:** `Meshlet`, `Positions` (Eckpunkte beliebiger Art über Stride), `build()` (eigenes
Verfahren, sortiert die Dreiecke um), `compute_bounds()`, `valid()`, `LocalData` und
`local_data()` für Mesh Shader. Beim Kochen ersetzt meshoptimizer (`ngine.cook`) `build()`.

**Abhängigkeiten:** `math`.

**Tests:** `tests/meshlet/` (6 Testfälle, `[meshlet]`).

## Verlauf

Was bis R6 dazukam, aus der früheren Modultabelle der Architektur (Status: vorhanden, ab R3.5).

- Meshlets ohne GPU (R3.5): `Meshlet` mit höchstens 64 Eckpunkten und 124 Dreiecken, Hüllkugel und Normalenkegel; `build()` teilt ein Netz wie einen k-d-Baum und sortiert seine Indizes um, `compute_bounds()`, `valid()`, `local_data()` für Mesh Shader ([ADR 0043](../adr/0043-gpu-driven-meshlets.md)). Genutzt von `ngine.voxel` (Netze der Chunks), `ngine.asset` (Teilnetze), `ngine.cook` (meshoptimizer) und `ngine.render`.
