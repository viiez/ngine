# ngine.net

**Aufgabe:** Netzwerk-Transport ([ADR 0024](../adr/0024-networking-gns-snapshots.md)): Verbindungen
mit zuverlässigen und unzuverlässigen Nachrichten über UDP, mit Fragmentierung und Verschlüsselung.
Dahinter steckt GameNetworkingSockets. Was über das Netz geht, entscheidet `ngine.replication`.

**Schnittstelle:** `Transport` mit `create()`, `listen(port)` (Port 0 wählt einen freien; mit
`ListenOn::Localhost` nur für denselben Rechner),
`connect("adresse:port")`, `connect_local()` (Verbindung im Speicher für den Listen-Server, R5.5),
`send()` mit `Delivery`, `disconnect()`, `poll(events)` einmal je Bild, `connections()`, `stats()`
mit `ConnectionStats`; `simulate()` mit `NetworkConditions` für Latenz und Verlust (TD-14);
`Event` als Variante (verbunden, getrennt, Nachricht).

**Abhängigkeiten:** `core`, privat `profile`. GameNetworkingSockets nur in `transport_gns.cpp`.

**Threading:** Alle Transporte eines Prozesses gehören dem Thread, der den ersten angelegt hat; der
Debug-Build prüft das (`ThreadOwner`, TD-118). Mehrere Transporte im selben Prozess sind
erlaubt (Listen-Server, Tests), aber alle im selben Thread: `poll()` ruft die Rückrufe der Bibliothek
für den ganzen Prozess auf, also auch für die anderen Transporte.

**Fallstricke**

- Höchstens 512 KiB je Nachricht (`max_message_size`); `send()` weist größere mit einer Fehlermeldung ab
  und liefert `false`.
- Alles, was ankommt, ist ungeprüfte Eingabe von außen; prüfen muss die Replikation (Fuzzing ab
  R7.1, Review der Sicherheit in R7.10).
- Netztests nutzen nur localhost mit zufälligen Ports.
- GameNetworkingSockets ist ohne RTTI gebaut: Unter UBSan läuft `transport_gns.cpp` deshalb ohne
  die vptr-Prüfung, sonst meldet sie jeden Aufruf in die Bibliothek (R7.1).

**Tests:** `tests/net/` (4 Testfälle, `[net]`); das meiste prüfen die Tests der Replikation und von
`ngine.game`.

## Verlauf

Was bis R6 dazukam, aus der früheren Modultabelle der Architektur (Status: vorhanden, Durchstich D3).

- Netzwerk-Transport: `Transport` mit Verbindungen, zuverlässigen und unzuverlässigen Nachrichten über UDP; Adapter für GameNetworkingSockets in `transport_gns.cpp` ([ADR 0024](../adr/0024-networking-gns-snapshots.md)).
