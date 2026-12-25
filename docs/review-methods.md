# Werkzeugkasten für Reviews und Refactoring

Eine Hilfe, keine Pflicht: Der [Prozess](process.md) bestimmt, wie wir arbeiten. Hier stehen bekannte
Methoden, zu denen Claude und die Agenten greifen, wenn sie passen. Ein fester Fachbegriff (Anker)
ruft bei einem Sprachmodell die ganze Methode ab und spart eine lange Anweisung. Die Idee und die mit
\* markierten Begriffe stammen aus dem Katalog
[Semantic Anchors](https://llm-coding.github.io/Semantic-Anchors/) (Hinweis von viiez, 25.12.2026).

Ein Anker ist kein Beleg: Ein Befund zählt mit Stelle im Code, Messung oder Quelle.

## Für alle

| Wofür | Werkzeug |
| --- | --- |
| Ziel messbar machen | **Quality Attribute Scenario**\*, z. B. „Bei schnellem Flug auf dem Referenz-PC in 1080p Hoch dauert kein Frame über 33 ms“ |
| Entscheidungen gegen Ziele abwägen | **ATAM**\* ohne Workshop: Welche Entscheidung nützt einem Ziel und schadet einem anderen? |
| Schnittstellen beurteilen | **Deep Modules**\* (Ousterhout): deutlich einfacher als das, was sie verstecken |
| Aufteilung beurteilen | **Cohesion Criteria**\* und **Code Smells**\* beim Namen nennen statt „unübersichtlich“ |
| Etwas entfernen | **Chesterton’s Fence**\*: erst den Grund suchen (`git log -S`, ADR, Schulden), dann entfernen |
| Größerer Umbau | **Mikado Method**\*: versuchen, notieren, was bricht, zurücksetzen, zuerst die Voraussetzungen erledigen |
| Doku prüfen | Aussagen (Namen, Pfade, Werte) am Code nachprüfen und die falschen zählen; bei Abweichung ändert sich die Doku |
| Fehler nicht wiederholen | **Five Whys**\*, dann die stärkste passende Sicherung (**Poka-Yoke**\*): Typ vor Test vor Regel in der Doku |

## Je Agent

Jeder Agent bekommt nur die Zeile seiner Rolle mit. Die Rollen stehen im
[Plan von R7](iterations/R7-review-und-evaluation.md#zur-abstimmung).

| Agent | Anker |
| --- | --- |
| Software-Architektur und Engineering | ATAM\*, Deep Modules\*, Cohesion Criteria\*, Hexagonal Architecture\*, SOLID\*, Test Seam\* |
| Game Engine | Game Engine Architecture (Gregory), Data-Oriented Design (Acton), Fix Your Timestep (Fiedler), Frame Graph (O’Donnell) |
| Algorithmen und Datenstrukturen | Amortized vs. Worst-Case Analysis, Property-Based Testing\* |
| Sicherheit | STRIDE\*, Principle of Least Privilege\*, CWE Top 25, Parse, don’t validate |
| GPU und Grafik | Real-Time Rendering (Akenine-Möller), GPU-Driven Rendering (Haar, Aaltonen), [Peak-Performance-Percentage Method](https://developer.nvidia.com/blog/the-peak-performance-analysis-method-for-optimizing-any-gpu-workload/) (Bavoil) |
| Low-Level-Leistung | Data-Oriented Design (Acton), [Top-down Microarchitecture Analysis](https://www.intel.com/content/www/us/en/docs/vtune-profiler/cookbook/current/top-down-microarchitecture-analysis-method.html) (Yasin), Roofline Model |
| Nebenläufigkeit | C++ Memory Model (happens-before), Linearizability, False Sharing, Design by Contract\* |

Ob die Anker Reviews besser machen, ist [nicht gemessen](https://llm-coding.github.io/Semantic-Anchors/evaluation-report.html),
nur dass Modelle sie erkennen. Was bei uns nichts bringt, fliegt raus.
