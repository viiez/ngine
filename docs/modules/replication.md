# ngine.replication

**Aufgabe:** Replikation der server-autoritativen Welt ([ADR 0007](../adr/0007-server-authoritative-multiplayer.md),
[ADR 0052](../adr/0052-replication-deltas-relevance.md)): Schnappschüsse als Delta gegen den
bestätigten Stand je Client, Spiegel der Welt auf dem Client, Eingaben als Befehle mit Vorhersage
und Abgleich ([ADR 0053](../adr/0053-commands-prediction-reconciliation.md)), Terrain-Deltas übers
Netz ([ADR 0054](../adr/0054-terrain-deltas-over-network.md)) und Ereignisse von Skripten
([ADR 0055](../adr/0055-listen-server-script-worlds-net-events.md)).

**Schnittstelle**

| Partition | Inhalt |
| --- | --- |
| `:schema` | `Schema` aus den markierten Komponenten der Reflection, `SchemaComponent` mit Teilen als Einheit der Deltas, `Codec` |
| `:snapshot` | `SnapshotEncoder` für viele Clients, `Mirror` (Spiegel auf dem Client), `Replicated` (Kennung auf dem Server), Begrüßung mit Protokoll und Hash des Schemas, Bestätigungen |
| `:session` | `Server` und `Client` über `net::Transport` mit `ClientState`, `ClientStats`; Nutzdaten der Anwendung laufen mit |
| `:input` | `Command` je festem Schritt, `CommandQueue` auf dem Server, `limit_command()`; Nachrichten für Besitz, Stand der eigenen Figur, `NetEvent`, `NetSound` |
| `:prediction` | `Predictor` mit `PredictedState`, `PredictionSettings`, `PredictionStats`, `position_error()` |
| `:terrain` | `TerrainSender` (merkt sich je Client den letzten Stand jedes Chunks), `TerrainReceiver`, `encode_terrain()`, `decode_terrain()` |
| `:wire` | Bausteine der Leitung: Varints, Lage und Drehung kompakt (kleinste drei Komponenten), Einträge als Unterschied zur Basis |

**Abhängigkeiten:** `math`, `reflect`, `world`, `net`, `input`, `serialize`.

**Threading:** `SnapshotEncoder` und `Mirror` gehören dem Thread der Welt.

**Fallstricke**

- Alles, was ankommt, ist Eingabe von außen. Die Dekoder prüfen Art, Länge, Prüfsumme der Belegung,
  endliche Werte, Koordinaten und jedes Delta; neue Nachrichten müssen das ebenso tun. Fuzzing ab
  R7.1, Review der Sicherheit in R7.10. Der `Mirror` prüft auch, was erst über mehrere Einträge
  sichtbar wird: doppelte Entities und Elternketten mit Zyklus lehnt er ab, bevor er die Welt
  ändert (Fund des Fuzzings, R7.1).
- Was Clients selbst rechnen können (Uhr, Vegetation, Partikel), geht nicht übers Netz; TD-75 ist
  ein Rest davon.
- `Transport::send()` kann ablehnen (volle Warteschlange, zu große Nachricht). Wer sich merkt, was ein
  Client schon hat, tut das erst nach `true`, wie der `TerrainSender`.
- Server und Client brauchen dasselbe Schema; die Begrüßung lehnt einen anderen Hash ab.

**Tests:** `tests/replication/` (33 Testfälle, `[replication]`), dazu Server und Client in
`tests/app/` und in der CI mit zwei Prozessen.

## Im Detail

### Netzwerk

`ngine.net` und `ngine.replication` laufen ohne Fenster und GPU, damit der dedizierte Server
dieselbe Engine nutzt ([ADR 0007](../adr/0007-server-authoritative-multiplayer.md),
[ADR 0024](../adr/0024-networking-gns-snapshots.md)). Nur `engine/net/transport_gns.cpp` kennt
GameNetworkingSockets.

```mermaid
sequenceDiagram
    participant C as Client (replication::Client)
    participant T as Transport (UDP)
    participant S as Server (replication::Server)
    C->>T: connect("host:27020")
    T->>S: event::Connected
    S->>C: Welcome (zuverlässig): Protokoll, Hash des Schemas
    C->>C: Hash prüfen, sonst trennen
    loop jeder Tick (30 Hz)
        S->>S: capture: Stand jeder replizierten Entity
        S->>C: Snapshot (unzuverlässig): Delta gegen den bestätigten Stand, nur Relevantes
        C->>C: Mirror::apply: Basis + Delta, anlegen, setzen, entfernen, umhängen
        C->>S: Ack (Tick)
        C->>S: Commands (neueste drei Befehle, je fester Schritt)
        S->>C: Owner: letzter Befehl, Länge der Warteschlange, Stand der Figur
        C->>C: Predictor: vergleichen, bei Abweichung neu rechnen und glätten
        S->>C: Terrain (zuverlässig): geänderte Deltas, Bestätigung des letzten Befehls
        C->>C: TerrainReceiver: Deltas setzen, vorhergesagte Pinsel abgleichen
    end
```

- **Vorhersage (R5.3, [ADR 0053](../adr/0053-commands-prediction-reconciliation.md)):** Der Client
  schickt pro festem Schritt einen nummerierten Befehl (Blick und Aktionen) und rechnet seine Figur
  mit der Physik im Modus `remote` selbst voraus (`game::PlayerPrediction`). Der Server arbeitet
  die Befehle über eine `CommandQueue` mit zwei Befehlen Puffer ab und meldet nach jedem
  Schnappschuss den Stand der Figur (`Owner`); der Client stellt danach seinen Takt um höchstens
  ±5 % nach. Weicht der Stand um mehr als 1 cm oder 5 cm/s ab, übernimmt der `Predictor` ihn und
  rechnet die späteren Befehle neu; den Sprung baut `Interpolated::offset` mit 60 ms
  Halbwertszeit ab.

- **Terrain (R5.4, [ADR 0054](../adr/0054-terrain-deltas-over-network.md)):** Gegraben wird über
  die Aktion `dig` im Befehl; der Server wirft den Strahl aus dem Auge seiner Figur
  (`game::figure_dig_target()`, `game::DigTimer`). Mit jedem Schnappschuss vergleicht
  `TerrainSender` die Momentaufnahme der Deltas jedes Terrains mit der vorigen und schickt jedem
  Client die geänderten Chunks: in 150 m um seine Figur sofort (höchstens 64 KB je Nachricht), den
  Rest nach Abstand mit 128 KB/s, dazu einmal „Umgebung vollständig“. Der Client setzt sie mit
  `TerrainReceiver` in sein Terrain; seine eigenen Pinsel wendet die Vorhersage sofort an und gleicht
  sie mit der Bestätigung in der Nachricht ab. Bis die Umgebung vollständig ist, rechnet er seine
  Figur nicht voraus.

- Ein `Transport` ist Server (`listen`), Client (`connect`) oder beides. `poll()` liefert
  Verbindungs- und Nachrichtenereignisse; Rückrufe der Bibliothek laufen nur darin, im Thread des
  Aufrufers. Port 0 wählt einen zufälligen freien Port. `Transport::simulate()` stellt
  Verzögerung und Verlust für den ganzen Prozess ein (`--net-sim`, Tests).
- Was repliziert wird, sagt die Reflection ([ADR 0052](../adr/0052-replication-deltas-relevance.md)):
  `replicated()` am Typ, `local()` an Feldern, die nicht mitgehen, `Hint::Entity` an Feldern mit
  einer Entity-Kennung. `Schema` sammelt die markierten Typen; Server und Client vergleichen
  seinen Hash. Repliziert wird jede Entity mit einer markierten Komponente.
- Der Server liest pro Tick einmal die Welt (`SnapshotEncoder::capture()`) und kodiert für jeden
  Client gegen den Stand, den dieser zuletzt bestätigt hat (Ring von 32 Ständen auf beiden
  Seiten). Deltas gehen pro Teil (Feld, beim `Transform` Position, Drehung, Skalierung); der
  `Transform` ist quantisiert (Millimeter, 15 Bit je Drehungskomponente).
- Relevant ist pro Client, was höchstens 150 m von seiner Figur liegt (`Server::set_focus()`),
  dazu Globales (`Server::set_global()`, Entities ohne Lage). Über 40 m nur jeder dritte Tick; pro
  Schnappschuss höchstens 64 KB/s geteilt durch 30, der Rest wartet nach Vorrang.
- Der Client hält eine Zuordnung von Server-Kennungen zu eigenen Entities (`Mirror`). Eigene
  Entities des Clients (Kamera, UI) bleiben unberührt; gespiegelte tragen
  `Replicated::server_id`. `Mirror::interpolate()` zeichnet Transforms 100 ms in der
  Vergangenheit und rechnet bei fehlenden Ständen höchstens 100 ms weiter.
- Die Sandbox mit `--client` ist ein Client mit Fenster (`ModelScene::create_client()`): leere
  Welt, die der Spiegel füllt, Automaten folgen den replizierten Parametern
  (`AnimatorParameters`, `ParameterSync::Follow`), Kamera und Blick rechnet der Client selbst.
  F3 zeigt das Fenster „Network“. `--bots n` startet n Clients ohne Fenster in einem Prozess.

## Verlauf

Was bis R6 dazukam, aus der früheren Modultabelle der Architektur (Status: vorhanden, Ausbau R5).

- Replikation der Welt: `Schema` aus den markierten Komponenten der Reflection, Schnappschüsse als Delta gegen den bestätigten Stand mit Relevanz und Budget pro Client (`SnapshotEncoder`), Spiegel mit Interpolation auf dem Client (`Mirror`), `Server` und `Client` über einem `Transport` ([ADR 0024](../adr/0024-networking-gns-snapshots.md), [ADR 0052](../adr/0052-replication-deltas-relevance.md)).
- Seit R5.1 Nachrichten des Spiels in `:input`: seine Figur (`encode_possess()`), seit R5.3 nummerierte Befehle pro festem Schritt (`Command`, `encode_commands()`, geprüft über `ActionMap::hash()` und `limit_command()`), die Warteschlange des Servers (`CommandQueue`) und der Stand des Besitzers (`OwnerState`, `encode_owner()`); `:prediction` mit `Predictor` (Ring der Befehle, Abgleich, Neurechnen über Rückrufe, Versatz der Darstellung) und `Mirror::set_predicted()` für die eigene Figur ([ADR 0053](../adr/0053-commands-prediction-reconciliation.md)).
- Seit R5.4 `:terrain` mit der Nachricht `Terrain` (`encode_terrain()`), `TerrainSender` (Zeiger pro Client und Chunk, Vorrang nach Abstand, Budget, „Umgebung vollständig“) und `TerrainReceiver` (Deltas über `world::restore_terrain()`, vorhergesagte Pinsel bis zur Bestätigung, [ADR 0054](../adr/0054-terrain-deltas-over-network.md)); Kodierung der Schnappschüsse in `encoder.cpp` und `mirror.cpp`, gemeinsame Bausteine in `:wire` (nicht exportiert).
