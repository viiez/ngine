# ngine.jobs

**Aufgabe:** Parallele Arbeit auf allen Kernen (CORE-05, [ADR 0015](../adr/0015-own-job-system.md)):
Jobs mit Work-Stealing, Zähler zum Warten, Graphen von Aufgaben und `parallel_for`. Systeme der
Welt laufen darauf ([ADR 0019](../adr/0019-systems-on-job-system.md)).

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

**Schnittstelle**

| Partition | Inhalt |
| --- | --- |
| `:system` | `JobSystem` (`JobSystemDesc::worker_count`, ohne Angabe ein Worker je Kern minus eins), `run(f, &counter)`, `wait(counter)`, `parallel_for(count, grain, f)`; `Counter` |
| `:graph` | `TaskGraph`: Aufgaben mit Vorgängern, kann jedes Bild erneut laufen |
| `:function` | `JobFunction`: Funktionsobjekt ohne Heap, höchstens `job_function_capacity` (80) Bytes |
| `:deque` | `WorkStealingDeque` (Chase-Lev) |

- `run()` legt einen Job in die Deque des aufrufenden Threads; Threads, die weder Worker sind noch
  das System erzeugt haben, legen in die gemeinsame Warteschlange.
- `wait()` arbeitet selbst Jobs ab, bis der Zähler null ist. Schlafende Worker wachen über einen
  Zähler (`epoch_`) auf, wenn neue Arbeit kommt.
- `parallel_for()` halbiert den Bereich rekursiv, damit sich die Teile beim Stehlen verteilen.

**Abhängigkeiten:** `core`, privat `memory` und `profile`.

**Fallstricke**

- Jobs sollen kurz sein und nicht auf E/A warten. Größere Daten als 80 Bytes per Zeiger übergeben.
- `parallel_for()` hält die Funktion per Referenz; sie lebt bis zum Ende des Aufrufs, weil er wartet.
- Ein Job liegt im Pool des Threads, der ihn angelegt hat, und kehrt dorthin zurück.

**Tests:** `tests/jobs/` (15 Testfälle, `[jobs]`, auch unter ThreadSanitizer): Deque, Jobs, Graph.

## Im Detail

### Jobs

Parallele Arbeit läuft über `ngine.jobs` ([ADR 0015](../adr/0015-own-job-system.md)). Die Anwendung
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

## Verlauf

Was bis R6 dazukam, aus der früheren Modultabelle der Architektur (Status: vorhanden).

- Job-System mit Work-Stealing, `Counter`, `TaskGraph`, `parallel_for` ([ADR 0015](../adr/0015-own-job-system.md)).
