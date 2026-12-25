# Entwicklungsprozess: vereinfachter Unified Process

Wir arbeiten nach einem schlanken Unified Process (UP): iterativ und inkrementell, risikogetrieben und
architekturzentriert. Vom klassischen UP übernehmen wir Phasen, Meilensteine und Iterationen; die
umfangreichen Artefakte und Rollen lassen wir weg. Entscheidung: [ADR 0011](adr/0011-unified-process.md).

## Grundsätze

1. **Iterativ und inkrementell:** Jede Iteration liefert etwas Lauffähiges und Getestetes.
2. **Risikogetrieben:** Was das Projekt am ehesten scheitern lässt, kommt zuerst auf den Tisch. Große
   Unbekannte (Voxel-Meshing, C#-Hosting, Netzwerk) prüfen wir früh mit kleinen Durchstichen.
3. **Architekturzentriert:** Bevor wir in die Breite bauen, steht eine ausführbare Architektur, an der
   alle großen Systeme mindestens einmal angedockt haben.
4. **Feature-getrieben:** Statt eines Use-Case-Modells pflegen wir den [Feature-Katalog](features.md).
   Wo Abläufe wichtig sind (Editor, Multiplayer-Sitzung), beschreiben wir sie dort als kurze Szenarien.
5. **Moving Target:** Vision, Feature-Katalog und Roadmap ändern sich. Jedes Review prüft sie und passt
   sie an; Änderungen landen per Pull Request im Repository.
6. **Prinzipien des Entwurfs mit Augenmaß** (Wunsch von viiez, 22.12.2026): SOLID, DRY und KISS
   gelten für Engine, Werkzeuge und Anwendungen. Sie sind Mittel für Code, der sich leicht ändern,
   prüfen und verstehen lässt, kein Selbstzweck. Wo sie sich widersprechen oder mit der Leistung
   kollidieren, entscheidet eine Begründung oder Messung, festgehalten im Review.
   - **Single Responsibility:** eine Aufgabe je Modul, Klasse und Funktion; was mehrere mischt, wird
     geteilt.
   - **Open/Closed:** Neues kommt über die vorhandenen Nahtstellen dazu (Pässe im Render-Graph,
     Komponenten in der Reflection, Importer für Assets), ohne Bestehendes umzubauen.
   - **Liskov:** Jede Implementierung einer Schnittstelle erfüllt deren ganzen Vertrag (Backends der
     RHI, Plattform-Adapter, Null-Geräte); Sonderfälle beim Aufrufer sind ein Befund.
   - **Interface Segregation:** schmale Schnittstellen, die nur anbieten, was ihre Nutzer brauchen.
   - **Dependency Inversion:** Höhere Schichten hängen an Schnittstellen der Engine, nicht an
     Fremdbibliotheken oder Plattformcode; die stecken in Adaptern.
   - **DRY:** Jedes Wissen hat genau eine Quelle, auch über Sprachgrenzen (Formate, Konstanten,
     Layouts zwischen C++, Slang und C#). Zusammengeführt wird, was auseinanderlaufen kann, sonst
     spätestens beim dritten Vorkommen. Zufällig gleicher Code darf getrennt bleiben, wenn eine
     gemeinsame Abstraktion mehr koppelt, als sie spart.
   - **KISS:** die einfachste Lösung, die die Anforderung erfüllt. Keine Abstraktion ohne zweite
     Verwendung, keine Option ohne Nutzer, keine tiefe Vererbung; Komplexität braucht eine
     Anforderung oder Messung als Grund.
   - **Datenorientiert, wo es zählt:** In heißen Pfaden (ECS, Renderer, Voxel, Physik) gehen
     Datenlayout und Cache vor Klassenhierarchien und virtuellen Aufrufen. SOLID gilt dort für die
     Grenzen der Module, nicht für jedes Struct.

## Phasen

```mermaid
flowchart LR
    K["Konzeption<br/>Was bauen wir und warum?"]
    A["Ausarbeitung<br/>Trägt die Architektur?"]
    B["Konstruktion<br/>Features in die Breite"]
    U["Übergabe<br/>Spielbarer Prototyp"]
    K -- "M1: Vision steht" --> A
    A -- "M2: Architektur-Baseline" --> B
    B -- "M3: Engine feature-komplett für den Prototyp" --> U
    U -- "M4: Prototyp spielbar" --> R(("Review:<br/>nächster Zyklus"))
```

| Phase | Ziel | Typische Arbeit | Meilenstein am Ende |
| --- | --- | --- | --- |
| Konzeption (Inception) | Ziel, Rahmen und große Entscheidungen klären | Vision, Feature-Katalog, erste ADRs, Werkzeugwahl | **M1 Vision steht:** Vision und Katalog abgestimmt, Projektgerüst baut auf Linux und Windows |
| Ausarbeitung (Elaboration) | Ausführbare Architektur bauen und die größten Risiken ausräumen | Core, Plattform, RHI, Job-System, ECS, Durchstiche für Voxel, C# und Netzwerk | **M2 Architektur-Baseline:** jedes Kernsystem existiert als dünne, getestete Schicht; keine großen Unbekannten mehr |
| Konstruktion (Construction) | Features in die Breite bauen | Rendering, Editor, Voxel-Terrain, Physik, Audio, Scripting, Multiplayer | **M3 Feature-komplett:** alles, was der Spiel-Prototyp braucht, ist da |
| Übergabe (Transition) | Engine an einem echten Spiel erproben | Spiel-Prototyp, Leistung auf der Ziel-Hardware, Pakete für Linux und Windows | **M4 Prototyp spielbar:** danach beginnt ein neuer Zyklus mit neuer Vision |

Die Phasen überlappen: Auch in der Konstruktion entstehen noch ADRs, und schon in der Ausarbeitung
wird getestet. Die Phase sagt nur, wo der Schwerpunkt liegt.

## Iterationen

Eine Iteration hat **ein klares Ziel** und besteht aus einem oder mehreren kleinen Pull Requests. Sie
ist nicht an feste Wochen gebunden, soll aber in wenigen Abenden machbar sein.

1. **Planen:** Iterationsplan unter `docs/iterations/` anlegen: Ziel, Features aus dem Katalog,
   Risiken, Schritte und Abnahmekriterien. Jedes Ziel ist messbar und steht in einer Tabelle (siehe
   unten). Den Plan stimmen wir im Projekt ab.
2. **Umsetzen:** Ein Pull Request je Schritt des Plans, mit Code, Tests und Doku. CI baut auf Linux
   und Windows. Wird ein Schritt zu groß zum Durchsehen, teilen wir ihn.
3. **Prüfen:** viiez testet auf echter Hardware (RTX 3060 Ti, unter Windows und später auch unter
   Linux) und merged.
4. **Review:** Ergebnis und Erkenntnisse im Iterationsdokument festhalten, dazu ein kurzes
   Architektur-Review (siehe unten). Dann Vision, Roadmap und Feature-Katalog anpassen und neue
   Entscheidungen als ADR aufschreiben.

Die Tabelle der Ziele entsteht mit dem Plan, die letzte Spalte füllt das Review:

| Ziel | Messung | Ergebnis |
| --- | --- | --- |
| Bei schnellem Flug auf dem Referenz-PC in 1080p Hoch dauert kein Frame über 33 ms | Benchmark, Szene Flug, längster Frame | offen |

**Gesamtbudget:** Nach dem letzten Merge einer Iteration, die Code der Laufzeit ändert, läuft der
Benchmark auf dem Referenz-PC und wird mit dem Stand davor verglichen (`--compare`). In R6 lag jede
Iteration für sich im Budget, alle zusammen nicht mehr (TD-102).

### Parallel arbeiten

Mehrere Iterationen laufen in getrennten Threads gleichzeitig, wenn sie sich kaum Dateien teilen
(viiez, 25.12.2026):

1. **Gebiet im Plan:** Jeder Plan nennt seine Module, und kein Modul gehört zu zwei laufenden
   Iterationen. Eine nötige Änderung in fremdem Gebiet kommt als eigener kleiner PR zuerst nach `main`.
2. **Zentrale Listen erst im letzten PR der Iteration:** [features.md](features.md),
   [tech-debt.md](tech-debt.md), [roadmap.md](roadmap.md), die Listen der Iterationen und der ADRs.
   Bis dahin steht alles im Iterationsdokument und auf der Seite des Moduls. Nummern für ADRs und
   Schulden reserviert der Plan. 25 der 26 PRs von 62 bis 87 haben mindestens eine dieser Listen
   geändert, und zwei neue Zeilen am selben Tabellenende ergeben schon einen Konflikt.
3. **Allein läuft,** was fast alles berührt: Umbenennungen, Formatierung, Umbauten im Fundament.
4. **Höchstens drei Threads mit Code gleichzeitig:** Ein PR belegt bis zu 12 Jobs der CI, der freie
   Tarif von GitHub erlaubt [20](https://docs.github.com/en/actions/reference/limits), und viiez testet
   und merged jeden PR. Reviews, Pläne und andere reine Doku zählen nicht mit.
5. **Gemessen wird auf `main`,** ein Merge nach dem anderen. Sonst bleibt offen, welche Änderung die
   Werte bewegt hat.

### Architektur-Review

Am Ende jeder Iteration prüfen wir den Code, der dazugekommen ist, gegen diese Fragen und halten das
Ergebnis im Iterationsdokument fest:

- Stimmen die Abhängigkeiten noch mit der [Architektur](architecture.md) überein (nur nach unten,
  Plattform und RHI getrennt)? Die [Landkarte](modules/README.md) zeigt Abhängigkeiten nach oben rot.
- Stecken alle Fremdbibliotheken hinter Engine-Schnittstellen?
- Sind Schnittstellen schmal und passen sie zu dem, was die nächsten Iterationen brauchen?
  Erfüllen alle Implementierungen einer Schnittstelle deren Vertrag, ohne Sonderfälle beim Aufrufer?
- Ist eine Datei oder Klasse zu groß geworden, oder mischt sie mehrere Aufgaben?
- Steht dasselbe Wissen an mehreren Stellen (kopierter Code, Konstanten, Layouts), die
  auseinanderlaufen können (DRY)?
- Ist etwas komplizierter, als die Anforderung verlangt: Abstraktion ohne zweite Verwendung, Option
  ohne Nutzer, tiefe Vererbung (KISS)?
- Gibt es Abkürzungen, die als technische Schulden ins Register gehören?
- Passen Leistung und Speicherverbrauch zu dem, was wir erwarten? Gibt es offensichtliche Engpässe?
- Stimmt die Doku noch? Stichprobe: Aussagen (Namen, Pfade, Werte) am Code nachprüfen und festhalten,
  wie viele geprüft und wie viele falsch waren.
- Ist ein Fehler wiederholt aufgetreten? Dann die Ursache suchen und die stärkste passende Sicherung
  einbauen: Typ vor Test vor Regel in der Doku.

Am Ende jeder Phase kommt ein größeres Review dazu, das die Architektur als Ganzes betrachtet. Als
Hilfe dafür gibt es einen [Werkzeugkasten](review-methods.md) mit Methoden.

## Technische Schulden

Technische Schulden ersticken wir im Keim. Dafür gelten drei Regeln:

1. **Sichtbar machen:** Jede bewusste Abkürzung und jedes gefundene Problem kommt mit Grund und Plan
   ins [Schuldenregister](tech-debt.md). Ein Kommentar im Code allein reicht nicht.
2. **Früh abbauen oder bewusst akzeptieren:** Schulden, die beim Review auffallen, bauen wir in der
   laufenden oder spätestens der nächsten Iteration ab. Längere Fristen nur, wenn ein späteres Feature
   die Lösung ohnehin bringt. Was gut genug ist, steht getrennt unter „Akzeptiert“ und nennt den
   Auslöser, der es wieder auf die Liste bringt; „bei Bedarf“ reicht nicht.
3. **Nicht anhäufen:** Eine neue Iteration beginnt erst, wenn kein Eintrag mit Frist „jetzt“ offen ist.

## Disziplinen und wo sie im Repository leben

| UP-Disziplin | Bei uns |
| --- | --- |
| Geschäftsmodellierung | entfällt |
| Anforderungen | [vision.md](vision.md), [features.md](features.md) |
| Analyse und Design | [architecture.md](architecture.md), [Module](modules/README.md), [ADRs](adr/README.md) |
| Implementierung | `engine/`, `apps/` |
| Test | `tests/`, CI, Tests auf echter Hardware |
| Verteilung | CI-Builds, später Pakete für Linux und Windows |
| Projektmanagement | [roadmap.md](roadmap.md), [iterations/](iterations/README.md) |
| Konfigurationsmanagement | Git, Pull Requests, vcpkg-Manifest |

## Rollen

| Rolle | Wer | Aufgaben |
| --- | --- | --- |
| Produktverantwortung und Architektur | viiez | Vision und Prioritäten, Entscheidungen, Abnahme, Merge |
| Entwicklung und Doku-Pflege | Claude | Vorschläge, Implementierung, Tests, Doku aktuell halten |
| Test auf Hardware | viiez | Builds auf Linux und Windows ausprobieren, Rückmeldung im PR |

## Definition of Done (pro Pull Request)

- [ ] Baut ohne Warnungen auf Linux (Clang) und Windows (MSVC), CI ist grün.
- [ ] Neue Logik hat Tests, soweit ohne GPU testbar; `--headless` startet weiterhin.
- [ ] Betroffene Doku ist im selben PR aktualisiert: Feature-Status, Architektur, ADR bei Entscheidungen
      (zentrale Listen bei parallelen Iterationen im [letzten PR](#parallel-arbeiten)).
- [ ] Fremdbibliotheken stecken hinter einer Engine-Schnittstelle.
- [ ] Code ist mit `.clang-format` formatiert.
- [ ] Bewusste Abkürzungen stehen im [Schuldenregister](tech-debt.md).
