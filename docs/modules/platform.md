# ngine.platform

**Aufgabe:** Plattform-Adapter: Fenster und Ereignisse über SDL3 (PLAT-01) und das Starten von
Prozessen. Ohne SDL3 (`NGINE_WITH_WINDOW=OFF`) baut das Modul trotzdem; `Window::create()` liefert
dann einen Fehler, damit Server und Tests ohne Fenster laufen (PLAT-03).

**Schnittstelle**

| Partition | Inhalt |
| --- | --- |
| `:window` | `Window` mit `WindowDesc` und `Extent`; Ereignisse als `Event` (Variante): Tasten nach Scancode (`Key`), Texteingabe, Fokus, Maus mit relativem Modus, `Cursor`, Gamepad (`GamepadButton`, `GamepadAxis` nach dem Xbox-Schema) |
| `:process` | `run_process(programm, argumente, ordner)` mit `ProcessResult` (Exit-Code, Ausgabe); nutzt das Skriptsystem zum Bauen mit `dotnet` |

**Abhängigkeiten:** `core`; SDL3 nur in `window_sdl.cpp`, ohne SDL3 `window_null.cpp`.

**Fallstricke**

- Plattformcode gehört nur hierher und in andere Adapter; kein `#ifdef _WIN32` außerhalb.
- `platform` kennt keine Vulkan-Typen: `Window::create_vulkan_surface()` nimmt die Instanz als
  `void*` und gibt die Oberfläche als Zahl zurück; die RHI legt damit ihre Swapchain an.

**Tests:** `tests/platform/` (1 Testfall, `[platform]`, Prozesse). Das Fenster prüft nur die CI
mit Xvfb.

## Verlauf

Was bis R6 dazukam, aus der früheren Modultabelle der Architektur (Status: vorhanden).

- Fenster und Ereignisse über SDL3 (Tasten nach Scancode mit Loslassen, Texteingabe, Fokus, Maus mit relativem Modus und Zeigerform, Zwischenablage, Bildschirmskalierung, Rückruf zum Zeichnen beim Ziehen des Fensters.
- Seit R4.1 Gamepads nach dem Xbox-Schema von SDL3 mit Anstecken, Abziehen, Tasten, Sticks und Triggern).
- Seit R4.4 externe Programme mit gesammelter Ausgabe (`:process`, `run_process()`, Adapter `process_posix.cpp` und `process_windows.cpp`). Ohne `NGINE_WITH_WINDOW` baut es ohne SDL3 nur die Typen der Ereignisse (`window_null.cpp`, `Window::create()` meldet einen Fehler).
