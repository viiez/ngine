NGine Benchmark
===============

Misst die Engine NGine: Szenen und Stresstests mit der Grafikkarte, einen Server mit simulierten
Spielern und einzelne Funktionen der CPU. Der Ordner ist vollständig: Entpacken genügt, es wird
nichts installiert und nichts ins Internet geschickt.

Voraussetzungen
---------------

Windows 10 oder 11 (64 Bit) oder Linux ab Ubuntu 24.04. Für Szenen und Stresstests eine
Grafikkarte mit Vulkan 1.3 und aktuellem Treiber; Mesh Shader und Raytracing nutzt der Benchmark,
wenn es sie gibt. Server und CPU-Funktionen brauchen keine Grafikkarte.

Starten
-------

In einem Terminal in diesem Ordner, unter Windows mit „.\ngine_benchmark.exe“, unter Linux mit
„./ngine_benchmark“:

  ngine_benchmark                          alle Szenen in 1080p High, dauert einige Minuten
  ngine_benchmark --list                   Vorgaben, Szenen, Stresstests und Server zeigen
  ngine_benchmark --preset "1440p Ultra"   andere Vorgabe
  ngine_benchmark --stress all             Lasten in Stufen steigern statt der Szenen
  ngine_benchmark --server all             Server mit simulierten Spielern, ohne Grafikkarte
  ngine_benchmark --help                   alle Schalter
  ngine_bench                              einzelne Funktionen der CPU

Der Bericht steht danach im Terminal und als benchmark.json im selben Ordner; mit --out <datei.json>
und --markdown <datei.md> landet er woanders und zusätzlich als lesbare Tabelle. Zwei Berichte
vergleicht

  ngine_benchmark --compare vorher.json nachher.json

Unter Windows misst measure_reference.ps1 alles nacheinander und packt die Berichte in eine ZIP-Datei,
knapp zwei Stunden ohne Eingaben:

  powershell -ExecutionPolicy Bypass -File .\measure_reference.ps1

Für vergleichbare Werte: Netzbetrieb, andere Programme schließen, Treiber und Einstellungen der
Grafikkarte zwischen den Messungen nicht ändern.

Anpassen
--------

Vorgaben, Szenen und Stresstests sind Textdateien unter assets/benchmark/. Neue oder geänderte
Dateien gelten beim nächsten Start.

Die Lizenzen der verwendeten Bibliotheken stehen im Ordner licenses.
