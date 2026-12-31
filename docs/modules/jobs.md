# ngine.jobs

**Aufgabe:** Parallele Arbeit auf allen Kernen (CORE-05, [ADR 0015](../adr/0015-own-job-system.md)):
Jobs mit Work-Stealing, Zähler zum Warten, Graphen von Aufgaben und `parallel_for`. Systeme der
Welt laufen darauf ([ADR 0019](../adr/0019-systems-on-job-system.md)).

Es gibt zwei Arten Arbeit ([ADR 0066](../adr/0066-background-jobs.md)): **Arbeit am Bild**, auf die
jemand im selben Bild wartet, und **Hintergrund** wie Laden, Streaming und Backen.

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
    bg["Hintergrund: eine Schlange,<br/>der Reihe nach"] -->|"nur ohne Arbeit am Bild,<br/>höchstens background_limit zugleich"| w1
    bg --> w2
```

**Schnittstelle**

| Partition | Inhalt |
| --- | --- |
| `:system` | `JobSystem` (`JobSystemDesc::worker_count`, ohne Angabe ein Worker je Kern minus eins; `background_limit`, ohne Angabe die Hälfte davon, aufgerundet), `run(f, &counter)`, `run_background(f, &counter)`, `wait(counter)`, `parallel_for(count, grain, f)`; `Counter` |
| `:graph` | `TaskGraph`: Aufgaben mit Vorgängern, kann jedes Bild erneut laufen |
| `:function` | `JobFunction`: Funktionsobjekt ohne Heap, höchstens `job_function_capacity` (80) Bytes |
| `:deque` | `WorkStealingDeque` (Chase-Lev) |

- `run()` legt einen Job in die Deque des aufrufenden Threads; Threads, die weder Worker sind noch
  das System erzeugt haben, legen in die gemeinsame Warteschlange.
- `run_background()` legt einen Job in die eine Schlange für den Hintergrund. Was ein
  Hintergrundjob startet, ist wieder Hintergrund, auch mit `run()`, `parallel_for()` und `TaskGraph`.
- `wait()` arbeitet selbst Jobs ab, bis der Zähler null ist: Arbeit am Bild und die Hintergrundjobs
  dieses Zählers, nie fremden Hintergrund. Wartet ein Thread außerhalb des Hintergrunds auf
  Hintergrundjobs, ruht so lange die Obergrenze (Laden beim Start, Beenden).
- Findet `wait()` nichts, sucht es kurz weiter und schläft dann, bis der Zähler null ist oder neue
  Arbeit kommt. Es gibt den Kern nicht mit `yield()` ab: Unter Windows bekommt der Thread ihn dann
  erst nach bis zu einer Zeitscheibe zurück (gemessen bis 24,5 ms), auch wenn der letzte Job gleich
  fertig ist.
- Mit einem Worker je Kern konkurriert der Hauptthread mit ihnen um die Kerne. Die Programme geben ihm
  deshalb Vorrang (`platform::prioritize_this_thread()` in `main()`), sonst verdrängt Windows ihn mitten im
  Bild. Messung in [ADR 0066](../adr/0066-background-jobs.md#konsequenzen).
- Schlafende Threads wachen über Zähler auf, Worker über `epoch_`, Wartende über `waiting_epoch_`.
  Zwei sind nötig, weil ein Wartender fremden Hintergrund nicht nehmen darf: Weckte `signal()` ihn
  statt eines Workers, bliebe der Job liegen.
- `parallel_for()` halbiert den Bereich rekursiv, damit sich die Teile beim Stehlen verteilen.

**Abhängigkeiten:** `core`, privat `memory` und `profile`.

**Fallstricke**

- Jobs sollen kurz sein und nicht auf E/A warten. Größere Daten als 80 Bytes per Zeiger übergeben.
- Ein laufender Hintergrundjob wird nicht unterbrochen: höchstens wenige Millisekunden rechnen, dann
  mit `run()` neu einreihen (Vorbild `Streamer::mesh_slice()`). Sonst fehlt der Kern dem Bild, und
  andere Hintergrundarbeit wie die Kollision unter der Spielfigur kommt nicht an die Reihe.
- Wer im selben Bild auf seine Jobs wartet, startet sie mit `run()`, auch wenn sie sonst
  Hintergrund sind (`Streamer::start()`, `PhysicsWorld` mit `wait_for_terrain`).
- `wait()` in einem Job kann einen Job übernehmen, der selbst wartet, und so weiter; eine feste
  Tiefe gibt es nicht (gemessen bis 427 Ebenen, 66 KiB Stack). In Jobs deshalb keine großen Felder
  auf dem Stack.
- Schlafende Worker zu wecken, kostet Zeit: rund 28 µs, bis `parallel_for()` verteilt rechnet
  (Container mit 4 Kernen). Schleifen in dieser Größenordnung rechnet man besser direkt.
- Wirft ein Job, endet das Programm, auch im Teil von `parallel_for()`, den der Aufrufer rechnet.
- `parallel_for()` hält die Funktion per Referenz; sie lebt bis zum Ende des Aufrufs, weil er wartet.
- Ein Job liegt im Pool des Threads, der ihn angelegt hat, und kehrt dorthin zurück.

**Tests:** `tests/jobs/` (26 Testfälle, `[jobs]`, auch unter ThreadSanitizer): Deque, Jobs, Graph,
Hintergrund mit 0, 1 und vielen Workern. Messungen: `ngine_bench "[jobs]"`, auch ein Bild unter
Hintergrundlast.

**Wer im Hintergrund rechnet**

| Arbeit | Ort | Stückgröße |
| --- | --- | --- |
| Terrain: Auswahl der Stufen, Erzeugen, Meshing | `voxel::Streamer` | ein Chunk bzw. rund 2 ms Meshing |
| Kollision des Terrains | `PhysicsWorld::Impl::start_build()` | ein Chunk |
| Laden von Assets | `asset::ResourceManager` | ein Asset |
| Backen der Impostors | `render`, `impostor_pass.cpp` | eine Ansicht |
| Kochen im Editor | `cook::BackgroundCook` | ein Modell, immer nur eines |

## Verlauf

Was bis R6 dazukam, aus der früheren Modultabelle der Architektur (Status: vorhanden).

- Job-System mit Work-Stealing, `Counter`, `TaskGraph`, `parallel_for` ([ADR 0015](../adr/0015-own-job-system.md)).
- Seit R7.4 eigene Schlange für Hintergrundarbeit (`run_background()`, [ADR 0066](../adr/0066-background-jobs.md)).
