# 0066: Hintergrundarbeit bekommt eine eigene Schlange im Job-System

- **Status:** angenommen; ersetzt aus [ADR 0015](0015-own-job-system.md) nur den Plan eigener Threads für
  Streaming und E/A
- **Datum:** 2026-12-26

## Kontext

Das Job-System kennt nur eine Art Arbeit. Meshing, Laden von Assets und das Backen der Impostors liegen in
denselben Schlangen wie Systeme und `parallel_for` eines Bildes. Wartet der Hauptthread auf eine kurze
Schleife, kann er dabei einen langen fremden Job übernehmen, und das Bild wartet mit. ADR 0015 plante für
lange Aufgaben eigene Threads; gebaut wurden sie nie. Sandbox und Editor umgehen das mit nur zwei Workern und
lassen damit die meisten Kerne liegen. Im Nachbau wird Arbeit am Bild unter Last 1,7- bis 1,9-mal schneller,
wenn Hintergrundarbeit eine eigene Schlange hat (Befunde L5, L6 in
[R7.3](../iterations/R7.3-architecture-review.md)).

## Entscheidung

- **Zwei Arten Arbeit:** `run()` und `parallel_for()` für das Bild, `run_background()` für alles, worauf kein Bild
  wartet. Was ein Hintergrundjob startet, ist wieder Hintergrund.
- **Eine gemeinsame Schlange für den Hintergrund.** Worker nehmen daraus erst, wenn sie keine Arbeit am Bild
  finden, und höchstens eine einstellbare Zahl von ihnen gleichzeitig. So bleibt immer ein Worker für das Bild.
- **`wait()` hilft nur bei Arbeit am Bild.** Wartet es auf Hintergrundarbeit (Beenden, Tests, ein Modell, das
  sofort gebraucht wird), hilft es auch dort. Das ist nötig, damit es ohne Worker und bei erreichter Obergrenze
  keine Verklemmung gibt.
- **Danach nutzen Sandbox und Editor alle Kerne,** wie Server und Benchmark.

## Konsequenzen

- Ein Bild wartet höchstens auf seine eigene Arbeit, nicht mehr auf fremdes Meshing. Erst damit lohnt es sich,
  Schleifen des Renderers auf Jobs zu verteilen.
- Ein laufender Hintergrundjob wird nicht unterbrochen. Lange Arbeit bleibt deshalb in Stücken von wenigen
  Millisekunden.
- Unter dauernder Last hinkt das Terrain eher nach als das Bild. Der Stresstest mit schnellem Flug misst beides.
- Mehr Fälle im heikelsten Code der Engine: Stresstests und ThreadSanitizer decken beide Arten und die
  Obergrenze ab.

## Erwogene Alternativen

- **Eigene Threads für Hintergrundarbeit** (Plan aus ADR 0015): einfache Trennung, aber zusammen mehr Threads als
  Kerne; das Betriebssystem entscheidet dann, wer das Bild aufhält. Ohne Bilder im Leerlauf (Server, Kochen)
  blieben die Worker ungenutzt.
- **Prioritäten für jeden Job:** mehr Stufen, als wir brauchen. Heute gibt es genau zwei Arten von Arbeit.
- **Fibers:** lösen das Warten in Jobs, nicht den Vorrang; die Gründe aus ADR 0015 gelten weiter.
