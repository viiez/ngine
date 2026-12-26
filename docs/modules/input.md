# ngine.input

**Aufgabe:** Eingabe als benannte Aktionen (R4.1, PLAT-02): Eine Belegung bildet Tasten,
Maustasten, Mausachsen und Gamepad auf Aktionen wie `move`, `look` oder `jump` ab. Spielcode und
Skripte fragen nur Aktionen ab, nie Tasten.

**Schnittstelle**

- `ActionMap`: alle Aktionen mit ihren Quellen, aus einer JSON-Datei (`assets/input/default.input`)
  oder `ActionMap::standard()`. `Action` mit `ActionKind` und mehreren `Binding`s (Quellen wie
  `Key.W`, `Mouse.Left`, `Mouse.X`, `Gamepad.LeftX`); `source_names()` listet alle gültigen Namen.
- `ActionState`: Zustand aller Aktionen pro Bild mit `ActionValue` (Wert und Flanken). Läuft ohne
  Fenster: Tests und der Server füttern Ereignisse direkt.
- `register_types()` für die Reflection (die Datei wird über sie gelesen).

**Abhängigkeiten:** `core`, `platform` (Ereignisse), `reflect`; privat `filesystem` und `serialize`.

**Fallstricke**

- Mehrere Quellen einer Achse addieren sich; zwei gedrückte Tasten derselben Aktion zählen nicht
  doppelt.
- Eine neue Belegung zur Laufzeit lässt gehaltene Tasten gehalten.
- Im Netz gehen die Aktionen nach ihrem Index an den Server: `ActionMap::hash()` muss auf beiden Seiten
  gleich sein ([apps.md](apps.md)).
- Aktionen gehen über das Netz als Eingaben der Clients (`ngine.replication`), nicht als Tasten.

**Tests:** `tests/input/` (9 Testfälle, `[input]`), auch mit der Belegung aus den Assets.

## Verlauf

Was bis R6 dazukam, aus der früheren Modultabelle der Architektur (Status: vorhanden, ab R4.1).

- Eingabe als Aktionen (R4.1, PLAT-02): `ActionMap` bildet Tasten, Maustasten, Mausachsen, Gamepad-Tasten und -Achsen auf benannte Aktionen ab (`Button`, `Axis`, `Axis2`, tote Zone, Empfindlichkeit, Begrenzung, Raten pro Sekunde), Belegung als JSON über die Reflection (`assets/input/default.input`, Assets der Art `Input`), `ActionState` mit Wert und Flanken pro Bild und gesammelten Flanken für die feste Simulation (`fixed()`, `end_fixed_step()`); braucht nur die Ereignistypen von `ngine.platform`, kein Fenster.
