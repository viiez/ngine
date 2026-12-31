# 0066: Hintergrundarbeit bekommt eine eigene Schlange im Job-System

- **Status:** angenommen; ersetzt aus [ADR 0015](0015-own-job-system.md) nur den Plan eigener Threads für
  Streaming und E/A
- **Datum:** 2026-12-26; `wait()` und Obergrenze präzisiert mit der Umsetzung am 2026-12-30
  ([R7.4](../iterations/R7.4-foundation.md), J2 und J5), Vorrang des Hauptthreads ergänzt am 2026-12-31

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
  finden, und höchstens eine einstellbare Zahl von ihnen gleichzeitig (`background_limit`, ohne Angabe die Hälfte,
  aufgerundet). Ab zwei Workern bleibt so immer einer für das Bild.
- **`wait()` hilft bei Arbeit am Bild und bei den Hintergrundjobs des erwarteten Zählers,** nie bei fremdem
  Hintergrund. Das Zweite ist nötig, damit es ohne Worker und bei erreichter Obergrenze keine Verklemmung gibt.
  Beliebigen Hintergrund mitzunehmen, hätte im Nachbau 135 statt 2 ms gekostet, weil 200 fremde Jobs davor lagen.
- **Wartet jemand außerhalb des Hintergrunds auf Hintergrundjobs, ruht die Obergrenze** (Laden beim Start, Beenden,
  Tests). Dann gibt es kein Bild, für das ein Worker frei bleiben müsste.
- **Wer im selben Bild wartet, startet die Arbeit als Arbeit am Bild.** Das betrifft etwa den
  dedizierten Server, der auf Terrain und Kollision wartet.
- **Danach nutzen Sandbox und Editor alle Kerne,** wie Server und Benchmark.
- **Der Hauptthread hat Vorrang vor den Workern, und wer wartet, schläft.** Ohne beides nimmt Windows dem
  Hauptthread den Kern für bis zu eine Zeitscheibe weg, sobald alle Kerne belegt sind.

## Konsequenzen

- Ein Bild wartet höchstens auf seine eigene Arbeit, nicht mehr auf fremdes Meshing. Erst damit lohnt es sich,
  Schleifen des Renderers auf Jobs zu verteilen. Gemessen mit drei Workern, acht Hintergrundjobs zu 3 ms und einem
  `parallel_for` über 64 mal 20 µs: Median 0,71 statt 1,39 ms, p99 0,84 statt 1,47 ms (ohne Hintergrund 0,45 und
  0,59 ms).
- Hält das Bild die Kerne besetzt, schafft der Hintergrund weniger: 617 statt 898 Jobs je Sekunde in derselben
  Messung, mit zwei Workern 313 statt 613.
- Ein laufender Hintergrundjob wird nicht unterbrochen. Lange Arbeit bleibt deshalb in Stücken von wenigen
  Millisekunden und reiht sich danach hinten neu ein, wie das Meshing. Ausnahme ist das Kochen: Ein Modell ist ein
  Job und belegt so lange einen Platz.
- Unter dauernder Last hinkt das Terrain eher nach als das Bild. Der Stresstest mit schnellem Flug misst beides.
- Vorrang und Schlafen, gemessen auf einem Notebook (i7-13620H, 16 Threads, Windows 11), 15 Worker, Host mit 1, 4 und 8
  Spielern, rund 11 000 Bilder je Zeile. Das Gerät wechselte zwischen zwei Leistungsstufen, belastbar sind deshalb nur
  große Unterschiede:

  | Hauptthread | Bilder mit Hauptthread über 12 ms | längstes | längste Pause in `wait()` |
  | --- | --- | --- | --- |
  | gleicher Rang, `yield()` (vorher; zwei Läufe) | 28 und 33 | 33 ms | 2 ms |
  | gleicher Rang, schläft | 65 | 36 ms | 6 ms |
  | Vorrang, `yield()` | 14 | 28 ms | 24,5 ms |
  | **Vorrang, schläft** | 10 | 22 ms | 6 ms |

  Im schnellen Flug verschwinden die Bilder mit einem Hauptthread über 8 ms mit dem Vorrang ganz (vorher 13 und 19 von
  12 600). Schlafen allein hilft nicht, aber mit Vorrang gibt `yield()` den Kern am längsten weg.
- Unter Linux gibt es den Vorrang nicht, weil er besondere Rechte bräuchte. Ob er dort fehlt, ist nicht gemessen.
- Weniger Worker entlasten den Hauptthread weiter, dafür hinkt das Terrain nach: mit 9 statt 15 Workern im schnellen
  Flug 1,5 statt 2,0 ms im Median und 10,8 statt 7,9 m Rückstand. Es bleibt bei allen Kernen; mit den Schleifen des
  Renderers (R7.6) wird neu gemessen.
- Mehr Fälle im heikelsten Code der Engine: Stresstests und ThreadSanitizer decken beide Arten und die
  Obergrenze ab.

## Erwogene Alternativen

- **Eigene Threads für Hintergrundarbeit** (Plan aus ADR 0015): einfache Trennung, aber zusammen mehr Threads als
  Kerne; das Betriebssystem entscheidet dann, wer das Bild aufhält. Ohne Bilder im Leerlauf (Server, Kochen)
  blieben die Worker ungenutzt.
- **Worker mit niedrigerer Priorität statt Vorrang für den Hauptthread:** gleich gut gemessen, aber dann verdrängen
  andere Programme die Worker, auf die das Bild wartet.
- **Prioritäten für jeden Job:** mehr Stufen, als wir brauchen. Heute gibt es genau zwei Arten von Arbeit.
- **Fibers:** lösen das Warten in Jobs, nicht den Vorrang; die Gründe aus ADR 0015 gelten weiter.
