# ngine.script

**Aufgabe:** C#-Scripting ([ADR 0006](../adr/0006-csharp-scripting-dotnet.md)): .NET 10 im Prozess
über hostfxr ([ADR 0023](../adr/0023-dotnet-hosting-hostfxr.md)), Skript-Komponenten mit
Bindungen, die aus der Reflection entstehen, Bauen mit `dotnet build` und Hot Reload
([ADR 0047](../adr/0047-script-components-bindings-hot-reload.md)), getrennte Skript-Welten für
Server und Client im selben Prozess (R5.5).

**Schnittstelle**

| Partition | Inhalt |
| --- | --- |
| `:runtime` | `ScriptRuntime` (höchstens eine je Prozess; .NET lässt sich nicht entladen), `RuntimeDesc`, `Position`, `ScriptNet`; Skripte in einem entladbaren Kontext |
| `:system` | `ScriptSystem` (bauen, laden, neu laden, ausführen) mit `ScriptSystemDesc`, `ScriptStatus`; `ScriptBuilder` baut in einem eigenen Thread; `Diagnostic`, `parse_diagnostics()` |
| `:bindings` | `generate_bindings()`: C#-Quelltext für alle Structs und Enums der Registry; Felder in PascalCase |
| `:world_api`, `:game_api`, `:script_api` (intern) | Tabellen von Funktionszeigern für C#: Welt in Blöcken (`NativeChunk`), Eingabe, Physik, Audio, Animation, Netz, Ereignisse; Skript-Typen in der Registry |
| `:native` (intern) | Bibliotheken laden, hostfxr finden; je eine Umsetzung für Linux und Windows |

Dazu `engine/script/managed/` (C#-Seite `NGine.Scripting`) und `bindgen/` (Werkzeug, das die
Bindungen beim Bauen erzeugt).

**Abhängigkeiten:** `reflect`, `world`, `input`, `physics`, `math`, `audio`, `animation`; privat
`serialize`, `filesystem`, `platform`. Das Werkzeug `ngine_bindgen` hängt zusätzlich am Renderer.

**Threading:** Skripte laufen im Thread der Welt; das ist der, der die Laufzeit gestartet hat. Jeder
Zugriff auf die Engine aus einem anderen Thread wirft eine Ausnahme, also auch nach einem `await`
und in `Task.Run`; nur `Log` geht überall. Fehler, die dort niemand fängt, stehen im Log. Gebaut wird
im Hintergrund.

**Fallstricke**

- Referenzen aus `ref T Get<T>()` gelten nur innerhalb eines Aufrufs (TD-53).
- Strukturänderungen aus Skripten gehen über einen Befehlspuffer (`apply_script_commands()`).
- Ohne .NET-SDK schaltet sich `NGINE_WITH_DOTNET` ab und `[script]`-Tests werden übersprungen;
  die CI verlangt sie mit `NGINE_REQUIRE_DOTNET`.

**Tests:** `tests/script/` (17 Testfälle, `[script]`) mit eigenen Test-Skripten.

## Im Detail

### Scripting

`ngine.script` bettet .NET 10 ein ([ADR 0006](../adr/0006-csharp-scripting-dotnet.md),
[ADR 0023](../adr/0023-dotnet-hosting-hostfxr.md)). Nur `engine/script/runtime.cpp` kennt hostfxr.

```mermaid
sequenceDiagram
    participant E as Engine (C++)
    participant F as hostfxr
    participant H as NGine.Host (C#)
    participant S as Skripte (entladbarer Kontext)
    E->>F: initialize_for_runtime_config
    E->>F: load_assembly(NGine.Scripting)
    E->>F: get_function_pointer(Initialize, LoadScripts, ...)
    E->>H: Initialize(NativeApi)
    E->>H: LoadScripts(pfad)
    H->>S: aus Speicherstrom laden, IScript erzeugen
    E->>H: Update(dt, Positionen)
    H->>S: Update(Frame)
    S->>E: Log über NativeApi
    E->>H: UnloadScripts
    H-->>E: 1 = Kontext freigegeben
```

- Es gibt höchstens eine Laufzeit pro Prozess; .NET lässt sich nicht entladen. Neu geladen werden
  nur die Skripte.
- Aufrufe laufen über Funktionszeiger (`[UnmanagedCallersOnly]` bzw. `delegate* unmanaged`), ohne
  Marshalling: Texte sind UTF-8 mit Länge, gemeinsame Daten blittable Structs.
- Die Assemblies baut `cmake/NgineDotnet.cmake` mit dem .NET-SDK nach `build/<preset>/dotnet/`.
  Ohne SDK baut der C++-Teil weiter, und `ScriptRuntime::create()` meldet die fehlende Assembly.

Seit R4.4 sind Skripte Komponenten ([ADR 0047](../adr/0047-script-components-bindings-hot-reload.md)):

```mermaid
flowchart LR
    cs["assets/scripts/*.cs"] -->|"FileWatcher"| sys["ScriptSystem"]
    sys -->|"dotnet build (Thread)"| dll["assets/.cache/scripts/Scripts.dll"]
    dll -->|"store_fields → unload → load"| rt["ScriptRuntime"]
    rt -->|"Klassen und Felder"| reg["TypeRegistry<br/>(zusammengesetzte Typen)"]
    reg --> world["World: Komponente je Skript"]
    world -->|"Werte beim Anlegen, load_fields"| obj["C#-Objekte<br/>(Tabelle Entity → Objekt)"]
    obj -->|"ref T Get&lt;T&gt;()"| world
    obj -->|"Create, Remove, Destroy"| cmd["Befehlspuffer"]
```

- `ngine_bindgen` schreibt beim Bauen `Components.g.cs` für die Typen der Engine; Typen der
  Anwendung schreibt die Engine beim Start als `AppComponents.g.cs` in den Cache. Beim Laden
  vergleicht die Engine Größe und Offsets mit der Reflection.
- `FixedUpdate` läuft als feste Stufe vor der Physik, `Update` nach den Systemen von
  `Phase::Frame`; Ereignisse der Physik gehen vor dem nächsten `FixedUpdate` an die Skripte.
- Ändert sich das Layout einer Klasse, wird der alte Typ ausgemustert und die Komponenten ziehen
  über JSON um. Fehlende Klassen bleiben als `UnknownComponents` an der Entity.

- Seit R4.5 erreichen Skripte das Audio über `NativeApi` (`Audio.Play`, `PlaySource`,
  Lautstärke der Busse, `Terrains.FootstepSound`); `Footsteps.cs` spielt bei `OnStep` und
  `OnLanded` den Klangsatz des Bodens.

- Seit R4.6 setzen Skripte Parameter der Animation (`entity.SetAnimFloat()`, `SetAnimBool()`,
  `SetAnimTrigger()`, `GetAnimState()`, gesucht an der Entity und ihren Nachkommen) und bekommen
  Ereignisse der Clips als `OnAnimEvent(name, animator)` vor `Update`, an der Entity mit dem
  Animator und ihren Vorfahren. `Footsteps.cs` spielt dann die Schritte aus den Fußereignissen.

## Verlauf

Was bis R6 dazukam, aus der früheren Modultabelle der Architektur (Status: vorhanden, ab D2).

- C#-Scripting: `ScriptRuntime` (`:runtime`) startet .NET 10 über hostfxr, lädt Skripte in einen entladbaren Kontext, Aufrufe in beide Richtungen ([ADR 0023](../adr/0023-dotnet-hosting-hostfxr.md)); Plattformcode in `native_linux.cpp`/`native_windows.cpp`, verwalteter Teil `NGine.Scripting` unter `engine/script/managed/`.
- Seit R4.4 C#-Bindings aus der Reflection (`:bindings`, Werkzeug `ngine_bindgen`, Prüfung der Anordnung beim Start), die Tabelle `NativeApi` für Welt, Eingabe, Physik und Terrain, Skript-Klassen als Typen der Registry mit Umzug beim Neuladen, Lauf als feste Stufe vor der Physik und als Stufe des Bildes, Ereignisse der Physik (seit R4.6 auch Parameter, Zustand und Ereignisse der Animation); `ScriptSystem` (`:system`) baut `assets/scripts` mit `dotnet build` im Hintergrund (`ScriptBuilder`, Meldungen als `Diagnostic`), beobachtet den Ordner und lädt neu ([ADR 0047](../adr/0047-script-components-bindings-hot-reload.md)).
- Seit R5.5 ist jedes `ScriptSystem` eine Domäne der Laufzeit mit Rolle (`Local`, `Server`, `Client`), Ereignisse vom Server als `OnNetEvent`, `Input.For()` und Warnung beim Schreiben replizierter Komponenten auf Clients ([ADR 0055](../adr/0055-listen-server-script-worlds-net-events.md)).
