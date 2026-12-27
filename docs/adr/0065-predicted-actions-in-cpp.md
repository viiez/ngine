# 0065: Was der Client vorhersagt, rechnet C++; C# stellt es ein

- **Status:** angenommen; ersetzt aus [ADR 0053](0053-commands-prediction-reconciliation.md) nur, dass auf
  dem Server das Skript steuert
- **Datum:** 2026-12-26

## Kontext

Bewegung und Graben der Spielfigur gibt es zweimal: auf dem Server in `PlayerController.cs`, auf dem Client
für die Vorhersage in C++. Beide müssen Befehl für Befehl dasselbe tun, sonst korrigiert der Server den
Client laufend. Sie laufen schon auseinander: `DigPause` ist je Prefab einstellbar, die Vorhersage rechnet
fest mit 0,15 s. Der Prototyp schreibt seine Logik in C#, dort kämen Ausdauer, Last und Fähigkeiten dazu
(Befund E3 in [R7.3](../iterations/R7.3-architecture-review.md)). ADR 0053 hatte die Steuerung in C++ auf beiden
Seiten verworfen, damit das Skript die Bewegung behält.

## Entscheidung

viiez, 25.12.2026: Die Bewegung rechnet einmal in C++, C# stellt sie ein. Daraus folgt die Regel:

- **Vorhergesagtes steht einmal in C++** und läuft auf Server und Client gleich, heute Bewegung und Graben.
  `PlayerController.cs` gibt beides ab und behält Blick, Animation und Wirkung.
- **C# stellt über Felder replizierter Komponenten ein,** z. B. das Tempo in `CharacterController` oder die
  Pause beim Graben in `PlayerInput`. Der Client rechnet mit denselben Werten.
- **C# reagiert über Ereignisse,** z. B. auf einen Pinselstrich, der etwas getroffen hat (Staub, Beute).
- **Zustand, der sich jeden Schritt ändert und die Bewegung beeinflusst** (z. B. Ausdauer), gehört zum Zustand
  der Figur, den der Server mit `Owner` schickt und den die Vorhersage neu rechnet. C# setzt nur dessen
  Werte wie Verbrauch und Erholung. Er entsteht, wenn der Prototyp ihn braucht.
- **Alles andere bleibt C# auf dem Server** und erscheint beim Spieler nach einer Rundlaufzeit.

## Konsequenzen

- Eine Regel, eine Stelle: Vorhersage und Server können bei Bewegung und Graben nicht mehr auseinanderlaufen.
- Tempo, Sprunghöhe oder Sperren ändert ein Skript ohne C++. Eine neue Bewegungsart (Klettern, Schwimmen)
  braucht C++ und einen Neubau.
- Ändert C# einen Wert, erfährt der Client das eine halbe Rundlaufzeit später; das kostet höchstens eine kurze
  Korrektur je Änderung.
- Der Server spart je Figur und Schritt den Aufruf des Skripts für die Bewegung.

## Erwogene Alternativen

- **Weiter doppelt, mit Tests auf Gleichheit:** Jede neue Fähigkeit wäre zweimal zu schreiben, und der Test
  findet nur, was er prüft.
- **Dasselbe Skript auf Server und Client vorhersagen** (`[Everywhere]`): eine Quelle, ganz in C#. Eine Korrektur
  rechnet aber rund 15 Schritte neu (150 ms Latenz); dafür müsste der Zustand jedes beteiligten Skripts
  gespeichert und zurückgesetzt werden, und ein Skript dürfte dabei nichts anderes in der Welt ändern.
- **Keine Vorhersage beim Graben:** einfacher, aber der Spieler sähe seinen Eingriff erst nach der Rundlaufzeit;
  R5.4 hat genau das abgestellt.
