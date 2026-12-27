# ngine.memory

**Aufgabe:** CPU-Allokatoren für Speicher, der häufig oder in großen Mengen angefordert wird, mit
Verbuchung je Kategorie und Budget (CORE-06). Die Allokatoren erben von
`std::pmr::memory_resource`, damit Standardcontainer wie `std::pmr::vector` sie direkt nutzen.
GPU-Speicher verwaltet VMA in der RHI.

**Schnittstelle**

| Allokator | Lebensdauer | Threads |
| --- | --- | --- |
| `LinearAllocator` | bis `reset()` oder `rewind()` | ein Thread |
| `FrameAllocator` | ein Frame, ein Bereich pro Frame im Flug (`next_frame()`) | Anfordern lock-frei aus allen Threads |
| `PoolAllocator`, `ObjectPool<T>` | einzeln freigebbar, feste Blockgröße, O(1) | ein Thread |
| `TrackingResource` | wie der darunterliegende Allokator | wie der darunterliegende Allokator |

Dazu `:budget` mit `Category`, `Stats` (aktuell, Spitze), `set_budget()` (das Log warnt einmal
bei Überschreitung), `record_allocation()` und `record_deallocation()` (threadsicher), sowie
`:align` mit `align_up()` und `alignment_padding()`.

**Abhängigkeiten:** `core`.

**Fallstricke**

- Im Code der Engine nutzen heute nur `jobs` (`ObjectPool`) und `world` (Verbuchung) dieses Modul. Die übrigen
  Allokatoren haben außer Tests und einer Demo keinen Nutzer; R7.4 entscheidet, was bleibt (TD-119).
- `LinearAllocator` und `PoolAllocator` sind nicht threadsicher.
- Speicher aus einem `FrameAllocator` ist nach `frames_in_flight` Aufrufen von `next_frame()`
  wieder vergeben; Zeiger darauf dürfen nicht länger leben.

**Tests:** `tests/memory/` (12 Testfälle, `[memory]`, auch unter ThreadSanitizer).

## Im Detail

### Speicher

Für CPU-Speicher, der häufig oder in großen Mengen angefordert wird, gibt es die Allokatoren von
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

## Verlauf

Was bis R6 dazukam, aus der früheren Modultabelle der Architektur (Status: vorhanden).

- CPU-Allokatoren als `std::pmr::memory_resource` (`LinearAllocator`, `FrameAllocator`, `PoolAllocator`, `ObjectPool`) und Budget pro Kategorie.
