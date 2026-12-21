# ngine.shader_compiler

**Aufgabe:** Slang-Shader zur Laufzeit nach SPIR-V übersetzen, für Hot Reload
([ADR 0034](../adr/0034-hot-reload-polling-slang-runtime.md)). Der Renderer lädt geänderte Shader
neu und behält bei Fehlern den alten Stand.

**Schnittstelle:** `Compiler::create()` lädt die Slang-Bibliothek (einige hundert Millisekunden),
`compile(pfad, einstieg, stufe)` liefert SPIR-V mit denselben Optionen wie beim Bauen oder die
Meldungen von Slang mit Datei und Zeile. Jeder Aufruf liest die Dateien neu.

**Abhängigkeiten:** `rhi` (Stufen); privat `filesystem`. Die Slang-Bibliothek nur in `compiler.cpp`.

**Tests:** `tests/shader_compiler/` (3 Testfälle).

## Verlauf

Was bis R6 dazukam, aus der früheren Modultabelle der Architektur (Status: vorhanden, ab R2.4).

- Slang-Shader zur Laufzeit nach SPIR-V übersetzen (`Compiler`, Hot Reload); Adapter für die Slang-Bibliothek in `compiler.cpp`; nur Editor und Tests linken es ([ADR 0034](../adr/0034-hot-reload-polling-slang-runtime.md)).
