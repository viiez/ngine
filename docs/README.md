# NGine-Dokumentation

Die Dokumentation liegt als Markdown im Repository und ändert sich im selben Pull Request wie der Code
(Docs as Code, siehe [ADR 0001](adr/0001-docs-as-code.md)). Was hier steht, gilt; Planungsnotizen
außerhalb des Repositorys sind nur Vorarbeit.

| Dokument | Inhalt | Wann aktualisieren |
| --- | --- | --- |
| [Vision](vision.md) | Ziel, Leitprinzipien, Rahmenbedingungen, Spielidee | Bei jedem Phasen- oder Iterations-Review, wenn sich Ziele verschieben |
| [Entwicklungsumgebung](setup.md) | Einrichtung von Linux, Windows und VS Code Schritt für Schritt | Wenn sich Werkzeuge, Abhängigkeiten oder Build-Schritte ändern |
| [Technische Schulden](tech-debt.md) | Register bekannter Schulden mit Grund und Plan | Bei jedem Architektur-Review und wenn eine Abkürzung dazukommt oder abgebaut ist |
| [Prozess](process.md) | Vereinfachter Unified Process: Phasen, Iterationen, Definition of Done | Wenn wir die Arbeitsweise ändern |
| [Werkzeugkasten](review-methods.md) | Methoden für Reviews und Refactoring, Fachbegriffe (Anker) je Agent | Wenn ein Review zeigt, dass eine Methode hilft oder nicht |
| [Roadmap](roadmap.md) | Phasen, Meilensteine, Iterationen, Reifegrade | Bei jeder Iterationsplanung und jedem Review |
| [Feature-Katalog](features.md) | Alle Features nach Engine-Komponente, mit Status | Wenn ein Feature dazukommt, sich ändert oder fertig wird |
| [Architektur](architecture.md) | Überblick: Schichten, Regeln, Verzeichnisse, Querschnittsthemen | Wenn ein Modul dazukommt oder sich Schichten und Regeln ändern |
| [Module](modules/README.md) | Landkarte (aus dem Code erzeugt) und eine Seite je Modul: Aufgabe, Schnittstelle, Threading, Fallstricke, Entwurf | Wenn sich ein Modul oder seine Schnittstelle ändert; Landkarte mit `tools/module_map/generate.py` |
| [Fremdbibliotheken](third-party.md) | Eingesetzte und geplante Bibliotheken mit Begründung | Wenn eine Bibliothek dazukommt oder ersetzt wird |
| [Entscheidungen (ADRs)](adr/README.md) | Architekturentscheidungen mit Kontext und Alternativen | Bei jeder Entscheidung, die schwer rückgängig zu machen ist |
| [Iterationen](iterations/README.md) | Plan und Review jeder Iteration | Zu Beginn und am Ende jeder Iteration |

Diagramme schreiben wir als [Mermaid](https://mermaid.js.org/) direkt in Markdown; GitHub stellt sie dar.
