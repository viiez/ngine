# 0067: x86-64-v3 als Mindest-Befehlssatz, Prüfung beim Start

- **Status:** angenommen; ersetzt aus [ADR 0045](0045-physics-jolt-double-precision.md) die Entscheidung, dass Jolt
  nur mit SSE2 rechnet, und ergänzt [ADR 0039](0039-deterministic-noise-rule-generator.md) um die Schalter
- **Datum:** 2026-12-30

## Kontext

Die Engine baut bisher für jede x86-64-CPU, also mit SSE2 von 2003. Heiße Schleifen in Struct of Arrays sind mit AVX2
gut doppelt so schnell (Messung im [Plan von R7.4](../iterations/R7.4-foundation.md#was-avx2-bringt)). viiez hat am
21.12.2026 entschieden, x86-64-v3 vorauszusetzen
([Plan von R7](../iterations/R7-review-and-evaluation.md#zur-abstimmung), Block E). Offen waren die Folgen:

- **Bitgleichheit:** Clang und GCC ziehen `a * b + c` zu FMA zusammen, sobald der Befehlssatz es erlaubt. Das ändert
  Ergebnisse.
- **Jolt** wählt den Aufbau seiner Typen nach dem Befehlssatz dessen, der seine Header einbindet. Bibliothek und
  Adapter müssen also gleich gebaut sein.
- **Ältere CPUs:** Ohne Vorkehrung endet das Programm dort wortlos mit „Illegal instruction“, meist schon in einem
  Konstruktor vor `main()`.

## Entscheidung

- **x86-64-v3 für alle eigenen Ziele,** fest beim Bauen: `-march=x86-64-v3 -mavx2` bzw. `/arch:AVX2`, gesetzt im
  obersten `CMakeLists.txt`. Eine Auswahl zur Laufzeit gibt es nicht; AVX-512 nur gezielt, wenn eine Messung es
  rechtfertigt. Andere Bibliotheken als Jolt bleiben, wie vcpkg sie baut.
- **Kein FMA aus Ausdrücken:** `-ffp-contract=off` für die ganze Engine statt für vier Dateien. Kleine Funktionen aus
  `ngine.math` übersetzt jede Datei selbst, und der Linker behält nur eine Fassung; ein Schalter je Datei schützt
  deshalb nicht. Wer FMA will, schreibt es hin.
- **Jolt mit demselben Befehlssatz und demselben Compiler.** Der Overlay-Port schaltet alles bis AVX2 und FMA ein und
  baut unter Linux mit Clang. vcpkg nähme sonst GCC, und mit AVX übergeben GCC und Clang `DVec3` verschieden: Die
  Physik stürzt beim ersten Aufruf ab. Unter Windows setzt Jolt seine Schalter nur mit dem Generator von Visual
  Studio; der Port gibt die Plattform deshalb mit Ninja selbst an. `jolt.cppm` bricht den Bau ab, wenn die Schalter
  der Engine nicht passen.
- **Prüfung vor allen Konstruktoren** (`engine/cpu_check`): Fehlt etwas, endet das Programm mit einer Meldung, die den
  Befehlssatz nennt. Die Datei ist als einzige für jede x86-64-CPU übersetzt und benutzt weder Module noch
  Standardbibliothek. Sie läuft unter Linux aus `.preinit_array`, unter Windows aus `.CRT$XI*`. Jolt ist auf beiden
  Plattformen statisch gebunden, damit seine Konstruktoren erst danach laufen. Jedes Programm bindet sie mit
  `ngine_check_cpu_at_start()`.

## Konsequenzen

- Voraussetzung ist Intel ab Haswell (2013) oder AMD ab Zen (2017). Einige Pentium und Celeron danach können kein AVX2.
  Manche virtuelle Maschine bietet es erst mit durchgereichter CPU an.
- Struct of Arrays lohnt sich in heißen Schleifen doppelt. Vorhandener Code wird nur wenig schneller.
- Die Prüfsummen von Generator und Vegetation bleiben gleich, ohne dass jemand an Schalter je Datei denken muss.
- Prüfsummen der Physik gelten ohnehin nur im selben Build und ändern sich.
- Mit GCC lässt sich die Engine nur noch bauen, wenn man den Port anpasst; CMake sagt das. Die CI baut nur mit Clang
  und MSVC.
- Mit anderen Schaltern gebaute Moduldateien meldet Clang nur zum Teil: anderes `-mavx2` ja, anderes `-march` nein.
  Deshalb steht beides da.

## Erwogene Alternativen

- **x86-64-v2** (SSE4.2): läuft auf CPUs ab etwa 2009, bringt den Schleifen aber fast nichts.
- **Auswahl zur Laufzeit** je Funktion: läuft überall, verdoppelt aber jede heiße Schleife und verhindert, dass der
  Compiler sie mit ihrer Umgebung verschmilzt.
- **FMA überall zulassen:** nur bei `inverse(Mat4)` messbar schneller (12,8 statt 15,3 ns), dafür hängen Ergebnisse vom
  Compiler ab.
- **Prüfung am Anfang von `main()`:** zu spät. Konstruktoren globaler Variablen laufen davor und enthalten schon AVX2.
