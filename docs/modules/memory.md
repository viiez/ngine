# ngine.memory

**Aufgabe:** Pool für Objekte gleicher Größe und Verbuchung von Speicher je Kategorie (CORE-06).
Gewöhnlicher Speicher kommt vom globalen Heap: Null Anforderungen je Bild sind kein Ziel, sie dürfen nur nicht mit
der Zahl der Entities wachsen (Regel zum Speicher in der [Architektur](../architecture.md)). GPU-Speicher verwaltet VMA
in der RHI.

**Schnittstelle**

| Partition | Inhalt |
| --- | --- |
| `:pool` | `PoolAllocator` (Blöcke fester Größe mit Freiliste, O(1), erbt von `std::pmr::memory_resource`), `ObjectPool<T>` darüber |
| `:usage` | `Category`, `Stats` (aktuell, Spitze, Zahl der Anforderungen), `stats()`, `record_allocation()` und `record_deallocation()` (threadsicher) |
| `:align` | `align_up()`, `is_power_of_two()` |

**Abhängigkeiten:** `core`.

**Wer es nutzt:** `jobs` legt seine Jobs in einen `ObjectPool` je Thread; `world` verbucht, was flecs anfordert. Die
Sandbox zeigt die Verbuchung in Tracy.

**Fallstricke**

- `PoolAllocator` ist nicht threadsicher und gibt Speicher erst im Destruktor zurück.
- `stats()` kennt nur, was jemand verbucht. Alle Anforderungen auf dem Heap zählt nur der Benchmark
  ([apps.md](apps.md#benchmark-r72)).

**Tests:** `tests/memory/` (5 Testfälle, `[memory]`, auch unter ThreadSanitizer).

## Verlauf

Was bis R6 dazukam, aus der früheren Modultabelle der Architektur (Status: vorhanden).

- CPU-Allokatoren als `std::pmr::memory_resource` (`LinearAllocator`, `FrameAllocator`, `PoolAllocator`, `ObjectPool`) und Budget pro Kategorie.
- Seit R7.4 ohne `LinearAllocator`, `FrameAllocator`, `TrackingResource` und Budgets: Außer Tests und einer Demo nutzte sie niemand (TD-119).
