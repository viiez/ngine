# ngine.filesystem

**Aufgabe:** Dateien und Pfade ohne GPU und Fenster (PLAT-04): lesen, atomar schreiben, Ordner
auflisten, Benutzerordner und Ordner des Programms, dazu das Beobachten von Ordnern für Hot Reload
(PLAT-06). Pfade sind UTF-8-Texte.

**Schnittstelle**

- Dateien: `read_file()`, `read_text()`, `write_file()` und `write_text()` (erst in eine
  temporäre Datei daneben, dann umbenennen), `exists()`, `is_directory()`,
  `create_directories()`, `remove()`, `rename()`, `status()` (Größe, Änderungszeit),
  `list_directory()` (sortiert, auf Wunsch rekursiv).
- Pfade: `join()`, `normalize()`, `relative()` (mit `/`), `parent_path()`, `file_name()`,
  `extension()` (klein, mit Punkt).
- Ordner: `executable_dir()` (TD-12), `user_data_dir()` mit Unterordner der Anwendung.
- `:watcher`: `FileWatcher` mit `FileEvent`; fragt den Ordner in einem Intervall ab (Polling,
  [ADR 0034](../adr/0034-hot-reload-polling-slang-runtime.md)).
- `:platform` (intern): Benutzerordner und Pfad der Programmdatei je Betriebssystem.

**Abhängigkeiten:** `core`.

**Fallstricke**

- `FileWatcher` liest bei jedem Durchlauf alle Einträge unter dem Ordner (TD-31); für einige
  hundert Assets billig, für große Projekte nicht.
- `rename()` ersetzt ein vorhandenes Ziel.
- Mehrere dürfen dieselbe Datei zugleich schreiben: Jeder Aufruf hat eine eigene temporäre Datei
  (`<Name>.<Kennung>.tmp`), und die letzte Fassung gewinnt ganz. Unter Windows kann einer davon einen
  Fehler bekommen, solange ein anderer die Datei gerade ersetzt oder liest. Nach einem Absturz kann
  eine `.tmp` liegen bleiben.

**Tests:** `tests/filesystem/` (14 Testfälle, `[filesystem]`), jeder in einem eigenen Ordner.

## Verlauf

Was bis R6 dazukam, aus der früheren Modultabelle der Architektur (Status: vorhanden).

- Dateien lesen und schreiben (atomar über temporäre Datei), Benutzerordner, Ordner der Programmdatei (`executable_dir()`), Ordner auflisten, Pfade normalisieren, `FileWatcher` über Polling (R2.4, [ADR 0034](../adr/0034-hot-reload-polling-slang-runtime.md)); Pfade als UTF-8, Plattformcode in `platform_linux.cpp`/`platform_windows.cpp`.
