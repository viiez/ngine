# ngine.core

**Aufgabe:** Grundbausteine, die jedes andere Modul nutzt: Zahlentypen, Logging, Prüfungen,
Versionsinfo und Ereignisse. Core hängt von keinem anderen Modul ab und ist die unterste Schicht.

**Schnittstelle**

| Partition | Inhalt |
| --- | --- |
| `:types` | `u8` … `u64`, `i8` … `i64`, `f32`, `f64`, `usize`, `isize` |
| `:log` | `log::Level`, `Sink` mit `ConsoleSink`, `FileSink` (CORE-12) und `RingSink` (Konsole des Editors), `add_sink()`, `set_level()` und `parse_level()`, `log::info()` usw. mit `std::format` ([ADR 0010](../adr/0010-own-logger.md)) |
| `:check` | `verify(bedingung, text)`: Fatal ins Log und Abbruch, auch im Release-Build; `log_unhandled_exceptions()` für `main()`: Eine Ausnahme, die niemand fängt, steht im Log, bevor das Programm abbricht |
| `:result` | `Result<T>`: Ergebnis oder lesbare Fehlermeldung (`std::expected<T, std::string>`), für alles, was zur Laufzeit scheitern darf |
| `:thread` | `ThreadOwner`: Ein Objekt merkt sich seinen Thread und meldet mit `check()` Zugriffe aus einem anderen oder aus einem Job (nur Debug-Build, `thread_checks`); `set_thread_violation_handler()` für Tests, `JobScope` nur für das Job-System |
| `:version` | Name und Version der Engine aus CMake (`version.cppm.in`) |
| `:events` | `events::EventBus` mit `subscribe<E>()`, `publish()` sofort oder `enqueue()` und `dispatch()` gesammelt; `Subscription` meldet beim Zerstören ab (CORE-11) |
| `:hash` | `Fnv1a`: Prüfsumme mit 64 Bit für kurze Texte und Kennungen, gleich auf allen Plattformen. `ngine.voxel` rechnet seine selbst ([ADR 0039](../adr/0039-deterministic-noise-rule-generator.md)) |
| `:console` (intern) | Konsole auf UTF-8, Datei öffnen; je eine Umsetzung für POSIX und Windows |

**Abhängigkeiten:** keine.

**Daneben:** `engine/cpu_check` ist kein Teil des Moduls, sondern eine einzelne Objektdatei, die jedes Programm mit
`ngine_check_cpu_at_start()` bindet. Sie beendet es vor allen Konstruktoren mit einer Meldung, wenn der CPU AVX2, FMA
oder BMI2 fehlen ([ADR 0067](../adr/0067-x86-64-v3-baseline.md)). Neue Programme müssen die Funktion aufrufen.

**Threading**

- Log: Alle Funktionen dürfen aus jedem Thread gerufen werden. `write()` hält einen globalen Mutex,
  solange die Sinks schreiben; die Stufe prüft `enabled()` vorher ohne Sperre.
- `RingSink` ist für sich threadsicher (Zustand hinter einem Pimpl mit Mutex).
- Ein `EventBus` gehört einem Thread. `Subscription` darf den Bus überleben. Ein Empfänger darf sich
  abmelden, während er läuft; zerstört wird er erst nach dem Zustellen.
- Welche Regel für welches Objekt gilt, steht auf der Seite des Moduls. Im Debug-Build geprüft sind
  `World`, `ResourceManager`, `Transport`, `AudioEngine` und das Vulkan-`Device` (TD-118): Ein
  Verstoß beendet das Programm wie `verify()` und nennt das Objekt. Auch der Besitzer selbst darf
  nicht zugreifen, solange er beim Warten einen Job ausführt.

**Fallstricke**

- Ein Sink darf in `write()` nicht selbst loggen: Der Mutex ist nicht rekursiv.
- `FileSink` übergibt jede Zeile sofort dem Betriebssystem, damit sie einen Absturz des Programms
  übersteht. Schreibt schon eine andere Instanz in die Datei, schlägt `create()` fehl (Linux
  `flock()`, Windows `_SH_DENYWR`).
- Jede Meldung sperrt den globalen Mutex. In heißen Schleifen nicht loggen, auch nicht auf Stufe
  Debug, wenn sie eingeschaltet ist.
- Schwere Header wie `<mutex>` gehören nicht in die Schnittstelle (MSVC bricht beim Import ab,
  R2.1); deshalb der Pimpl in `RingSink` und `EventBus`.

**Tests:** `tests/core/` (19 Testfälle, `[core]`): Log mit Sinks und Datei, Ereignisse, Typen.

## Verlauf

Was bis R6 dazukam, aus der früheren Modultabelle der Architektur (Status: vorhanden).

- Partitionen `types`, `log` (Sinks für Konsole, Datei `FileSink` und Ringpuffer `RingSink`), `check`, `version`, `events` (`EventBus` mit Abonnements, sofort oder gesammelt zugestellt); interne Partition `console` stellt die Windows-Konsole auf UTF-8 und öffnet Log-Dateien mit UTF-8-Pfad (`console_windows.cpp`/`console_posix.cpp`).
