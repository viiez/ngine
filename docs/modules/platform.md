# ngine.platform

**Aufgabe:** Plattform-Adapter: Fenster und Ereignisse über SDL3 (PLAT-01), das Starten von
Prozessen und Angaben zu Hardware und Betriebssystem. Ohne SDL3 (`NGINE_WITH_WINDOW=OFF`) baut das Modul trotzdem; `Window::create()` liefert
dann einen Fehler, damit Server und Tests ohne Fenster laufen (PLAT-03).

**Schnittstelle**

| Partition | Inhalt |
| --- | --- |
| `:window` | `Window` mit `WindowDesc` und `Extent`; Ereignisse als `Event` (Variante): Tasten nach Scancode (`Key`), Texteingabe, Fokus, Maus mit relativem Modus, `Cursor`, Gamepad (`GamepadButton`, `GamepadAxis` nach dem Xbox-Schema) |
| `:process` | `run_process(programm, argumente, ordner)` mit `ProcessResult` (Exit-Code, Ausgabe); wartet auf das Programm, nicht auf Prozesse, die es zurücklässt; nutzt das Skriptsystem zum Bauen mit `dotnet` |
| `:system` | `system_info()` mit `SystemInfo` (seit R7.2): `CpuInfo` (Modell, Kerne, Threads, SIMD-Befehlssätze aus `simd_feature_names`: sse4.2, avx, avx2, avx512f, neon, sve), Arbeitsspeicher, Name und Version des Betriebssystems. Für den Bericht des Benchmarks und später die empfohlenen Einstellungen (PLAT-08); die GPU beschreibt `rhi::Capabilities`. Dazu `process_memory()` mit `ProcessMemory`: belegter Arbeitsspeicher des Prozesses jetzt und an der Spitze (Linux `VmRSS` und `VmHWM` aus `/proc/self/status`, Windows `GetProcessMemoryInfo()`). `prioritize_this_thread()` gibt dem Hauptthread Vorrang vor den Workern (seit R7.4, nur unter Windows; Linux verlangt dafür besondere Rechte) |

**Abhängigkeiten:** `core`; SDL3 nur in `window_sdl.cpp`, ohne SDL3 `window_null.cpp`. Angaben
zur Hardware unter Linux aus `/proc/cpuinfo`, `/proc/meminfo`, `/etc/os-release` und `uname()`
(`system_linux.cpp`, die Auswertung der Texte in `system_text.cpp`), unter Windows aus der
Registry, `GetLogicalProcessorInformationEx()`, `IsProcessorFeaturePresent()` und
`GlobalMemoryStatusEx()`, `SetThreadPriority()` und `GetProcessMemoryInfo()` aus `psapi` (`system_windows.cpp`).

**Threading:** Ein `Window` und seine Ereignisse gehören dem Hauptthread; SDL verlangt es so. `run_process()`,
`system_info()` und `process_memory()` haben keinen gemeinsamen Zustand und dürfen aus jedem Thread gerufen werden;
`run_process()` blockiert ihn.

**Fallstricke**

- Plattformcode gehört nur hierher und in andere Adapter; kein `#ifdef _WIN32` außerhalb.
- `platform` kennt keine Vulkan-Typen: `Window::create_vulkan_surface()` nimmt die Instanz als
  `void*` und gibt die Oberfläche als Zahl zurück; die RHI legt damit ihre Swapchain an.
- Linke und rechte Umschalttaste (ebenso Strg, Alt, Enter) haben dieselbe `Key`-Kennung. `HeldKeys`
  zählt sie: Das Fenster meldet sie erst als losgelassen, wenn keine mehr gehalten ist.
- Windows nennt in der Registry auch Windows 11 „Windows 10“; `system_info()` erkennt es am Build
  ab 22000. Der Arbeitsspeicher ist der nutzbare (Linux `MemTotal`, Windows `ullTotalPhys`), etwas
  weniger als eingebaut.
- In Containern und VMs nennt `/proc/cpuinfo` die CPU des Wirts; Kerne zählen dann alle des Wirts,
  die der Prozess sieht.

**Tests:** `tests/platform/` (11 Testfälle, `[platform]`): Prozesse; Auswertung von `cpuinfo`
(x86 und ARM), `meminfo`, `os-release` und `/proc/self/status` gegen Beispiele; `system_info()`
und `process_memory()` des laufenden Rechners sind plausibel. Das Fenster prüft nur die CI
mit Xvfb.

## Verlauf

Was bis R6 dazukam, aus der früheren Modultabelle der Architektur (Status: vorhanden).

- Fenster und Ereignisse über SDL3 (Tasten nach Scancode mit Loslassen, Texteingabe, Fokus, Maus mit relativem Modus und Zeigerform, Zwischenablage, Bildschirmskalierung, Rückruf zum Zeichnen beim Ziehen des Fensters.
- Seit R4.1 Gamepads nach dem Xbox-Schema von SDL3 mit Anstecken, Abziehen, Tasten, Sticks und Triggern).
- Seit R4.4 externe Programme mit gesammelter Ausgabe (`:process`, `run_process()`, Adapter `process_posix.cpp` und `process_windows.cpp`). Ohne `NGINE_WITH_WINDOW` baut es ohne SDL3 nur die Typen der Ereignisse (`window_null.cpp`, `Window::create()` meldet einen Fehler).
