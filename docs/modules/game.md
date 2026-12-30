# ngine.game

**Aufgabe:** Rahmen für ein Spiel ([ADR 0064](../adr/0064-layers-and-module-cut.md)): eine Spielwelt ohne Fenster
und GPU, die Spielfigur, Server, Client und Vorhersage. Was zu einem bestimmten Spiel gehört, bringt das Programm
als `GameContent` mit; zeichnen tut es selbst. Ein dedizierter Server braucht nur dieses Modul.

**Schnittstelle**

| Partition | Inhalt |
| --- | --- |
| `:world` | `GameWorld`: Welt, Spielschleife, Physik, Skripte, Animation, Prefabs in einem Zusammenbau; `GameContent`: was ein Spiel beiträgt; `make_game_types()` |
| `:player` | `PlayerInput`, `Flashlight`, Steuerung aus Aktionen, Kamera (`player_view()`), Graben, `create_figure()`, `register_types()` |
| `:client_session` | `ClientSession`: Client über einer Spielwelt, ein Bild aus `receive()` und `simulate()` |
| `:server_session`, `:players` | `ServerSession`: ein Bild des Servers mit `frame()`; `GameServer` verwaltet die Spieler |
| `:listen_server` | `ListenServer`: Server und eigene Welt im Prozess des Hosts ([ADR 0055](../adr/0055-listen-server-script-worlds-net-events.md)) |
| `:net_client`, `:prediction` | Bausteine der `ClientSession`: Verbindung mit Spiegel, Terrain und Ereignissen; Vorhersage der eigenen Figur ([ADR 0053](../adr/0053-commands-prediction-reconciliation.md)). Bots nutzen `NetClient` allein |
| `:prefabs`, `:model_shapes`, `:terrain_materials`, `:vegetation` | Aus dem Asset-Ordner, mit Hot Reload: Vorlagen, Formen der Physik aus Modellen, Tabellen für Terrain und Pflanzen |
| `:dust`, `:tick_clock` | Staub beim Graben; Takt von 60 Hz ohne Fenster |

**Wie es arbeitet**

- **Ein Spiel** baut `GameWorld` mit seinem `GameContent`: eigene Komponenten (`register_types`), eigene Systeme
  und erzeugte Modelle (`setup`), die Figur neuer Spieler (`spawn_figure`, sonst eine Kapsel ohne Körper) und Aktionen, die
  es auf dem Server selbst auswertet (`on_command`, in der Sandbox das Werfen). Beispiel:
  `sandbox_content()` in `apps/common/playground.cpp`.
- **Ohne Netz** ruft das Programm je Bild `GameWorld::update(dt)` auf: Ressourcen, Skripte, Terrain, feste Schritte zu
  1/60 s, Automaten.
- **Als Server** legt `ServerSession::create()` Transport und Replikation darüber; `frame()` ist genau ein
  fester Schritt.
- **Als Client** verbindet `ClientSession::connect()` (oder `connect_local()` mit einem `ListenServer`). Je Bild erst
  `receive(dt)`, dann die Eingaben, dann `simulate(dt, …)` mit dem Schritt der eigenen Welt. Endet die Sitzung,
  rechnet die Welt wieder selbst: Physik, Automaten und Tageszeit.

**Abhängigkeiten:** alles bis zur Laufzeit außer `render`, `rhi`, `platform` und `shaders`; dazu `script`.

**Threading:** Alles gehört dem Thread der Welt. Systeme laufen auf dem Job-System der Welt; Server- und
Client-Welt eines Listen-Servers teilen sich eines (`GameWorldDesc::jobs`).

**Fallstricke**

- Server und Clients brauchen denselben `GameContent` und dieselben Skripte, sonst passt das Schema der
  Replikation nicht.
- Server und Clients brauchen dieselben Aktionen in derselben Reihenfolge, die Tasten dürfen abweichen.
  Der Server bekommt sie bei `ServerSession::create()` aus der Belegung des Projekts
  (`InputBindings::load()`); Befehle mit anderen Aktionen lehnt er ab und meldet das einmal je Client.
  Wer im laufenden Spiel eine Aktion ergänzt, startet den Server neu.
- Bewegung und Graben gibt es zweimal, in `PlayerController.cs` für den Server und hier für die Vorhersage (Befund
  E3 in [R7.3](../iterations/R7.3-architecture-review.md#befunde)); ändert sich eines, muss das andere folgen. R7.10
  legt sie zusammen.
- `GameWorld::update()` rechnet das Terrain vor der Simulation, Sandbox und Editor mit Fenster danach (E1, R7.10).

**Tests:** `tests/game/` (18 Testfälle, `[game]`: Spielwelt, Inhalt eines Spiels, Vorhersage, Terrain und Tageszeit übers
Netz, Listen-Server, Client-Sitzung), über localhost mit zufälligen Ports.

## Im Detail

### Dedizierter Server (R5.1)

Der Server (`ngine_sandbox --server`) rechnet über
`game::GameWorld` dieselbe Welt wie Sandbox und Editor, nur ohne Renderer und Audio
([ADR 0051](../adr/0051-game-world-dedicated-server.md)).

```mermaid
sequenceDiagram
    participant C as Client
    participant S as GameServer
    participant G as GameWorld
    C->>S: connect
    S->>G: Figur der Szene oder spawn_figure() des Spiels
    S->>G: bind_player(Figur, Aktionen des Clients)
    S->>C: Welcome, dann Possess (zuverlässig): Kennung der Figur
    loop jedes Bild des Clients
        C->>S: Actions (unzuverlässig): Hash der Belegung, Wert und Flanken jeder Aktion
    end
    loop jeder feste Schritt (60 Hz)
        S->>S: Aktionen übernehmen (ActionState::apply), Flanken einmal
        S->>G: steer_players(), update(1/60)
        S->>C: Snapshot alle zwei Schritte (30 Hz)
    end
```

- **Fester Takt:** Ein Bild des Servers ist genau ein fester Schritt; die Uhr (`TickClock`)
  bestimmt nur den Beginn des nächsten, hinkt der Server hinterher, holt er ohne Pause auf. So ist
  der Lauf ohne Clients bitgleich zu `--headless --playground` (`--track` und Prüfsumme der Lagen).
- **Eingabe pro Figur:** Jede Figur hat ein eigenes `ActionState`. Skripte bekommen die Entity,
  deren Skript läuft (`Host.Current` in C#), `Input` liest die für sie gebundenen Aktionen
  (`ScriptSystem::bind_input()`), sonst die allgemeinen. Figuren ohne Skript steuert
  `GameWorld::steer_players()` in C++.
- **Figuren:** Der erste Client bekommt die Figur der Szene, weitere eine neue auf einem Kreis um den
  Startpunkt (`GameContent::spawn_figure`, in der Sandbox aus `prefabs/player.prefab`); geht ein Client,
  verschwindet seine neue Figur, die der Szene bleibt stehen.
- Der Server meldet alle 300 Schritte Spieler, Entities, Körper und Rechenzeit pro Schritt und am
  Ende die Prüfsumme der Lagen.

### Listen-Server und Skripte im Netz (R5.5)

Ein Spieler hostet und spielt mit: Server und Client laufen im selben Prozess
([ADR 0055](../adr/0055-listen-server-script-worlds-net-events.md)).

```mermaid
flowchart LR
    subgraph host["Ein Prozess: Sandbox --host oder Editor"]
        subgraph ls["game::ListenServer"]
            sw["GameWorld (Server)<br/>Skript-Domäne: Server"]
            ss["ServerSession<br/>GameServer, replication::Server"]
        end
        subgraph cl["Client des Hosts"]
            nc["game::NetClient<br/>Spiegel, Terrain, Ereignisse"]
            cw["ModelScene bzw. Welt des Dokuments<br/>Skript-Domäne: Client"]
        end
        rt["eine ScriptRuntime"]
        jobs["ein JobSystem"]
        sw --- ss
        ss <-->|"Paar im Speicher<br/>(CreateSocketPair)"| nc
        nc --> cw
        sw -.- rt
        cw -.- rt
        sw -.- jobs
        cw -.- jobs
    end
    other["ngine_sandbox --client"] <-->|"UDP"| ss
```

- **`game::ServerSession`:** Transport, `replication::Server` und `game::GameServer`; `frame()`
  verarbeitet Nachrichten und Befehle, rechnet einen festen Schritt und schickt mit 30 Hz
  Schnappschüsse. Dedizierter Server, Listen-Server und Tests nutzen sie.
- **`game::ListenServer`:** eigene `GameWorld` (gefüllt von `load`, z. B. mit Spielplatz, Szene oder
  Sicherung des Editors), Session und `transport()` für `NetClient::connect_local()`; `advance(dt)` rechnet
  pro Bild des Hosts bis zu vier Server-Bilder. Auf das Terrain wartet er nur im ersten Bild
  (`GameWorld::set_wait_for_terrain()`), danach lädt es im Hintergrund, sonst stünde das Bild des Hosts
  (TD-117). Figuren und Körper halten an, solange unter ihnen die Form fehlt.
- **Skript-Domänen:** `ScriptRuntime::create_domain(role)` und `select_domain()`; jedes
  `ScriptSystem` wählt vor jedem Aufruf in .NET seine Domäne. Rollen: `Local` alle Klassen,
  `Server` Klassen ohne `[Client]`, `Client` Klassen mit `[Client]` oder `[Everywhere]`. Bauen und
  Hot Reload einmal pro Prozess für alle Domänen.
- **Felder im Netz:** Der Server schreibt die Felder vor jedem Schnappschuss in die Komponenten
  (`store_fields`), der Client sichert sie vor einem Schnappschuss und liest sie danach zurück.
- **Ereignisse:** `Net.Broadcast()`/`Net.Send()` auf dem Server werden zur Nachricht `Event`
  (zuverlässig, an Clients, für die die Entity relevant ist, bzw. an den Besitzer),
  `Audio.Play` zur Nachricht `Sound` (unzuverlässig, Hörweite 50 m). `NetClient::deliver()` stellt
  beide zu, wenn `Mirror::render_tick()` ihren Tick erreicht: Ereignisse als `OnNetEvent` an die
  Skripte der Entity, Klänge an das `AudioSystem`.
- **Editor:** `editor::ListenPlay` legt den `ListenServer` aus `SceneDocument::copy_play_backup()`
  an, leert die Welt des Dokuments (`clear_while_playing()`) und verbindet sie als Spiegel; ein
  zweites, gesperrtes `SceneDocument` über der Server-Welt zeigt Szenenbaum und Inspector auf
  Wunsch dort. Beim Stoppen stellt `end_play()` die Welt bitgenau wieder her.

## Verlauf

- Bis R7.3 in `apps/common` als Module `app.*`: Spielfigur seit R4.3, Prefabs seit R2.5, Spielwelt ohne GPU seit R5.1
  ([ADR 0051](../adr/0051-game-world-dedicated-server.md)), Client seit R5.2, Vorhersage seit R5.3, Server als
  Baustein und Listen-Server seit R5.5.
- Mit dem Umzug nach R7.3 (U4, U5) kam der Inhalt der Sandbox als `GameContent` heraus, und die drei Abläufe des
  Clients (Fenster, ohne Fenster, Editor) wurden zu `ClientSession`.
