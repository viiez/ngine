# Entwicklungsumgebung einrichten

Schritt für Schritt von einem frischen System bis zur laufenden Sandbox in VS Code, für Ubuntu 24.04
(gilt genauso für Linux Mint 22) und Windows 11. Die Kurzfassung steht in der [README](../README.md).
Unter Linux kommt alles aus den offiziellen Paketquellen von Ubuntu 24.04, der Baseline nach
[ADR 0017](adr/0017-platform-baseline-feature-tiers.md).

Was wir brauchen und woher es kommt:

| Werkzeug | Linux | Windows |
| --- | --- | --- |
| C++-Compiler | Clang 20 (`clang-20`, neuere gehen auch) | MSVC aus Visual Studio (aktuelle Version) |
| CMake 3.28+ und Ninja | `cmake`, `ninja-build` | winget (oder in Visual Studio enthalten) |
| vcpkg | Git-Klon im Home-Verzeichnis | Git-Klon unter `C:\dev\vcpkg` |
| SDL3, volk, Vulkan-Header, VMA, Slang, Tracy, flecs, Catch2 | holt vcpkg beim ersten Konfigurieren | holt vcpkg beim ersten Konfigurieren |
| .NET-SDK 10 (C#-Scripting) | `dotnet-sdk-10.0` | winget (`Microsoft.DotNet.SDK.10`) |
| Vulkan-Treiber | Mesa 24 oder neuer (`mesa-vulkan-drivers`) | Grafiktreiber (NVIDIA, AMD, Intel) |
| Validation Layers | `vulkan-validationlayers` | Vulkan SDK von LunarG |
| Editor | VS Code mit CMake Tools und clangd | VS Code mit CMake Tools und C/C++ |

Slang (`slangc`) muss nicht separat installiert werden; vcpkg bringt es mit.

## Ubuntu 24.04 und Linux Mint 22

Alle Befehle im Terminal. Linux Mint 22 basiert auf Ubuntu 24.04 und nutzt dieselben Pakete.

### 1. Grundpakete und CMake

```sh
sudo apt update
sudo apt install git curl zip unzip tar pkg-config python3 gdb cmake ninja-build
cmake --version      # 3.28 oder neuer
```

`curl`, `zip`, `unzip`, `tar` und `pkg-config` braucht vcpkg, `gdb` den Debugger in VS Code.

### 2. Clang 20

```sh
sudo apt install clang-20 clang-tools-20 clangd-20 libstdc++-14-dev
clang++-20 --version
```

- `clang-tools-20` enthält `clang-scan-deps`, ohne das CMake keine C++-Module bauen kann.
- `clangd-20` ist der Sprachserver für VS Code (Autovervollständigung, Fehler im Editor).
- `libstdc++-14-dev` liefert die Standardbibliothek; die Version 13, die Ubuntu sonst nimmt, kann
  Clang mit `std::expected` nicht übersetzen.
- Das Standard-Clang von Ubuntu 24.04 (`clang`, Version 18) ist zu alt. CMake bricht dann mit einer
  Meldung ab.

### 3. Vulkan-Treiber und Werkzeuge

```sh
sudo apt install mesa-vulkan-drivers vulkan-tools vulkan-validationlayers
vulkaninfo --summary
vkcube
```

`vulkaninfo --summary` listet die GPUs mit ihrer `apiVersion` und der Mesa-Version (`driverInfo`).
NGine braucht Vulkan 1.3 ([ADR 0017](adr/0017-platform-baseline-feature-tiers.md)); das liefert Mesa
24 oder neuer auf Intel-Grafik ab Gen9 (z. B. UHD 620) und auf AMD-GPUs. Mesh Shader und Raytracing
sind optional: Fehlen sie, wie bei der Intel-Grafik des Notebooks, läuft die Engine ohne sie. Im Log
steht beim Start, welche Stufen aktiv sind („Optionale Stufen: …“).

Neben der echten GPU zeigt `vulkaninfo` oft „llvmpipe“, den Software-Renderer aus
`mesa-vulkan-drivers`. Die Engine nimmt ihn nur, wenn keine echte GPU passt. `vkcube` öffnet ein
Fenster mit einem drehenden Würfel. Klappt das, funktioniert Vulkan.

### 3b. .NET-SDK für C#-Scripting

```sh
sudo apt install dotnet-sdk-10.0
dotnet --version      # 10.0.x
```

Das SDK baut die C#-Assemblies (`NGine.Scripting`, Skripte); die Engine startet zur Laufzeit die
.NET-Laufzeit aus `/usr/lib/dotnet`. Ohne SDK baut die Engine trotzdem, nur ohne C#.

### 4. Bibliotheken für SDL3

vcpkg baut SDL3 selbst und braucht dafür die Entwicklerpakete von X11 und Wayland:

```sh
sudo apt install libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxi-dev libxfixes-dev \
  libxss-dev libxft-dev libxkbcommon-dev libwayland-dev libegl1-mesa-dev
```

### 5. vcpkg

```sh
git clone https://github.com/microsoft/vcpkg ~/vcpkg
~/vcpkg/bootstrap-vcpkg.sh -disableMetrics
echo 'export VCPKG_ROOT="$HOME/vcpkg"' >> ~/.profile
```

Danach **einmal ab- und wieder anmelden**, damit `VCPKG_ROOT` überall gesetzt ist, auch in VS Code,
wenn es aus dem Startmenü kommt. Prüfen mit `echo $VCPKG_ROOT`.

### 6. Repository und Pull Request holen

```sh
mkdir -p ~/dev && cd ~/dev
git clone https://github.com/viiez/ngine.git
cd ngine
git switch claude/a2-window-triangle     # Branch von PR #3
```

Mit der GitHub-CLI geht es auch so: `gh pr checkout 3`. Ein später aktualisierter PR kommt mit
`git pull` nach.

### 7. Einmal im Terminal bauen

Bevor VS Code dazukommt, lohnt sich ein Lauf im Terminal: Fehlt etwas, ist die Meldung hier am
klarsten.

```sh
cmake --preset linux-clang-debug
cmake --build --preset linux-clang-debug
ctest --preset linux-clang-debug
./build/linux-clang-debug/apps/sandbox/ngine_sandbox
```

Der erste `cmake --preset`-Aufruf dauert lange (etwa 10 bis 30 Minuten), weil vcpkg alle Bibliotheken
baut. Danach liegen sie im Cache unter `~/.cache/vcpkg` und jeder weitere Lauf ist schnell.

Weiter mit [VS Code](#vs-code-einrichten).

## Windows 11

Die Befehle laufen in PowerShell oder in der Eingabeaufforderung. `winget` ist in Windows 11 enthalten.

### 1. Git

```powershell
winget install --id Git.Git -e
```

### 2. Visual Studio mit MSVC

```powershell
winget install --id Microsoft.VisualStudio.Community -e
```

Danach den **Visual Studio Installer** öffnen, bei Visual Studio auf „Ändern“ klicken und die Workload
**„Desktopentwicklung mit C++“** auswählen. Sie enthält den MSVC-Compiler, das Windows SDK, CMake und
Ninja. Mehr ist nicht nötig. Statt der Community-Edition reichen auch die „Build Tools für Visual
Studio“ mit derselben Workload, wenn die IDE nicht gebraucht wird.

### 3. CMake und Ninja (aktuelle Versionen)

Visual Studio bringt beide mit, aber nur in der Developer-Konsole und nicht immer in der neuesten
Version. Systemweit installieren:

```powershell
winget install --id Kitware.CMake -e
winget install --id Ninja-build.Ninja -e
```

Neues Terminal öffnen und prüfen: `cmake --version` (3.28 oder neuer), `ninja --version`.

### 4. Grafiktreiber und Vulkan SDK

1. Aktuellen NVIDIA-Treiber installieren (GeForce Experience/NVIDIA App oder nvidia.com). Er enthält
   den Vulkan-Treiber.
2. Vulkan SDK für die Validation Layers und Werkzeuge:

   ```powershell
   winget install --id KhronosGroup.VulkanSDK -e
   ```

   Alternativ den Installer von [vulkan.lunarg.com](https://vulkan.lunarg.com/sdk/home) nehmen. Von den
   optionalen Komponenten wird keine gebraucht.
3. Neues Terminal öffnen und prüfen: `vulkaninfo --summary` zeigt die RTX 3060 Ti, `vkcube` einen
   drehenden Würfel.

### 4b. .NET-SDK für C#-Scripting

```powershell
winget install --id Microsoft.DotNet.SDK.10 -e
```

Danach ein neues Terminal öffnen und mit `dotnet --version` prüfen (10.0.x).

### 5. vcpkg

Kurzer Pfad, weil vcpkg tief verschachtelte Build-Verzeichnisse anlegt:

```powershell
git clone https://github.com/microsoft/vcpkg C:\dev\vcpkg
C:\dev\vcpkg\bootstrap-vcpkg.bat -disableMetrics
setx VCPKG_ROOT C:\dev\vcpkg
```

`setx` wirkt erst in neu geöffneten Terminals und Programmen.

**Achtung:** Visual Studio bringt ein eigenes vcpkg mit und setzt `VCPKG_ROOT` in seiner
Developer-Konsole darauf. Dieses vcpkg kann mit der festen `builtin-baseline` in unserer `vcpkg.json`
nichts anfangen. Wer in einer Developer-Konsole arbeitet, prüft mit `echo %VCPKG_ROOT%` und setzt bei
Bedarf `set VCPKG_ROOT=C:\dev\vcpkg`.

### 6. Repository und Pull Request holen

```powershell
cd C:\dev
git clone https://github.com/viiez/ngine.git
cd ngine
git switch claude/a2-window-triangle
```

### 7. Einmal in der Developer-Konsole bauen

Im Startmenü **„x64 Native Tools Command Prompt for VS“** öffnen (nicht die x86-Variante), dann:

```bat
set VCPKG_ROOT=C:\dev\vcpkg
cd C:\dev\ngine
cmake --preset windows-msvc-debug
cmake --build --preset windows-msvc-debug
ctest --preset windows-msvc-debug
build\windows-msvc-debug\apps\sandbox\ngine_sandbox.exe
```

Auch hier dauert der erste Konfigurationslauf lange, weil vcpkg die Bibliotheken baut.

## VS Code einrichten

### 1. VS Code und Erweiterungen

VS Code installieren (Linux: `.deb` von [code.visualstudio.com](https://code.visualstudio.com) oder
`sudo apt install code` nach Einrichtung der Microsoft-Paketquelle; Windows:
`winget install --id Microsoft.VisualStudioCode -e`).

Dann den Ordner `ngine` öffnen. VS Code schlägt die Erweiterungen aus `.vscode/extensions.json` vor
(„Empfohlene Erweiterungen installieren“). Sonst von Hand in der Erweiterungsansicht suchen:

| Erweiterung | Wofür | Linux | Windows |
| --- | --- | --- | --- |
| CMake Tools (`ms-vscode.cmake-tools`) | Presets wählen, bauen, testen, starten | ja | ja |
| clangd (`llvm-vs-code-extensions.vscode-clangd`) | Sprachserver, versteht C++-Module | ja | nein |
| C/C++ (`ms-vscode.cpptools`) | Debugger; unter Windows auch IntelliSense | ja (nur Debugger) | ja |
| Slang (`shader-slang.slang-language-extension`) | Syntax und Fehler in `.slang`-Shadern | ja | ja |
| Markdown Mermaid (`bierner.markdown-mermaid`) | Diagramme in der Markdown-Vorschau | optional | optional |

### 2. Benutzereinstellungen

`.vscode/settings.json` ist nicht im Repository, weil die Einstellungen vom Rechner abhängen. Mit
„Preferences: Open Workspace Settings (JSON)“ anlegen.

**Linux:**

```json
{
  "cmake.useCMakePresets": "always",
  "cmake.configureOnOpen": true,
  "clangd.path": "clangd-20",
  "clangd.arguments": [
    "--compile-commands-dir=${workspaceFolder}/build/linux-clang-debug",
    "--experimental-modules-support",
    "--header-insertion=never",
    "--background-index"
  ],
  "C_Cpp.intelliSenseEngine": "disabled",
  "editor.formatOnSave": true
}
```

`C_Cpp.intelliSenseEngine` schaltet IntelliSense der C/C++-Erweiterung ab, damit es nicht mit clangd
streitet; ihr Debugger bleibt nutzbar. clangd liest `compile_commands.json` aus dem Build-Verzeichnis,
das CMake dank der Presets automatisch schreibt. Die Modul-Unterstützung von clangd ist noch
experimentell: Nach größeren Änderungen hilft „clangd: Restart language server“.

**Windows:**

```json
{
  "cmake.useCMakePresets": "always",
  "cmake.configureOnOpen": true,
  "cmake.configureEnvironment": { "VCPKG_ROOT": "C:\\dev\\vcpkg" },
  "C_Cpp.default.configurationProvider": "ms-vscode.cmake-tools",
  "editor.formatOnSave": true
}
```

CMake Tools richtet die MSVC-Umgebung für die Windows-Presets selbst ein; VS Code muss also nicht aus
der Developer-Konsole gestartet werden. `cmake.configureEnvironment` stellt sicher, dass unser vcpkg
genommen wird und nicht das von Visual Studio. Falls clangd installiert wurde, die Erweiterung für
diesen Workspace deaktivieren.

### 3. Konfigurieren, bauen, testen, starten

CMake Tools zeigt seine Bedienelemente in der Statusleiste und in der CMake-Ansicht links.

1. **Preset wählen:** Befehlspalette (`Strg+Umschalt+P`) → „CMake: Select Configure Preset“ →
   „Linux, Clang, Debug“ bzw. „Windows, MSVC, Debug“. CMake konfiguriert danach automatisch; die
   Ausgabe steht im Panel „Output“ → „CMake/Build“.
2. **Bauen:** `F7` oder „CMake: Build“.
3. **Testen:** „CMake: Run Tests“ oder die Testansicht (Reagenzglas-Symbol) links. Dort erscheinen die
   Catch2-Tests einzeln.
4. **Startziel wählen:** „CMake: Set Launch/Debug Target“ → `ngine_sandbox`.
5. **Starten ohne Debugger:** `Umschalt+F5` (CMake Tools) bzw. „CMake: Run Without Debugging“.
6. **Debuggen:** Run-and-Debug-Ansicht → „Sandbox (Linux, gdb)“ bzw. „Sandbox (Windows, MSVC)“ → `F5`.
   Die Konfigurationen stehen in `.vscode/launch.json`; Programmargumente wie `--no-vsync` kommen dort
   in `args`.

## Sanitizer, Fuzzing und Analyse (Linux, seit R7.1)

Dieselben Prüfungen wie in der CI, lokal unter Linux mit Clang 20. Für clang-tidy und die Abdeckung
zusätzlich `sudo apt install clang-tidy-20 llvm-20`.

```sh
# AddressSanitizer und UndefinedBehaviorSanitizer: alle Tests ohne GPU und ohne Skripte
cmake --preset linux-clang-asan && cmake --build --preset linux-clang-asan
ctest --preset linux-clang-asan --parallel 4

# Fuzzing (Netzpakete, Serialisierung, Assets) auf demselben Build, hier 60 Sekunden je Ziel;
# Funde landen in build/linux-clang-asan/fuzz/funde/
tools/fuzz/laufen.sh build/linux-clang-asan 60
# Einen Fund nachstellen; behoben wandert er nach tests/fuzz/regression/<ziel>/ und läuft dann
# mit ctest als Regressionstest
build/linux-clang-asan/tests/fuzz/ngine_fuzz_net build/linux-clang-asan/fuzz/funde/net-crash-…

# clang-tidy (Regeln in .clang-tidy) auf einem fertigen Build, alles oder nur eine Liste von Dateien
# (große Dateien brauchen bis 8 GB; es laufen nur so viele zugleich, wie in den Speicher passen)
tools/analyse/clang_tidy.sh build/linux-clang-asan
# Wie im PR: nur die geänderten Dateien, Funde in geänderten Zeilen brechen
git diff --name-only origin/main > /tmp/geaendert.txt
tools/analyse/clang_tidy.sh build/linux-clang-asan /tmp/geaendert.txt
python3 tools/analyse/neue_funde.py build/linux-clang-asan/clang-tidy-funde.txt origin/main

# Abdeckung je Modul
cmake --preset linux-clang-coverage && cmake --build --preset linux-clang-coverage
ctest --preset linux-clang-coverage --parallel 4
llvm-profdata-20 merge -sparse build/linux-clang-coverage/profile/*.profraw -o cov.profdata
llvm-cov-20 export -summary-only -instr-profile=cov.profdata \
    -ignore-filename-regex='(vcpkg_installed|/tests/|/build/)' \
    build/linux-clang-coverage/tests/ngine_tests > abdeckung.json
python3 tools/analyse/abdeckung.py abdeckung.json
```

Das Test-Preset und `tools/fuzz/laufen.sh` setzen die Optionen der Sanitizer selbst, samt
Unterdrückungen für Fehler in Fremdbibliotheken (`cmake/asan.supp`, `cmake/lsan.supp`, TD-104).
Wer ein Testprogramm oder einen Fund direkt startet, setzt sie von Hand:

```sh
export ASAN_OPTIONS=suppressions=$PWD/cmake/asan.supp LSAN_OPTIONS=suppressions=$PWD/cmake/lsan.supp
```

ThreadSanitizer hat sein eigenes Preset `linux-clang-tsan` (siehe [CLAUDE.md](../CLAUDE.md)).

## PR #3 testen: was prüfen?

Ziel von A2 ist ein Fenster mit einem farbigen Dreieck auf beiden Rechnern ohne Validierungsfehler.

1. **Tests:** `ctest` meldet alle Tests als bestanden. Die beiden Vulkan-Tests laufen auf der echten GPU.
2. **Sandbox (Debug):** Ein Fenster „NGine Sandbox“ mit dunkelblauem Hintergrund und einem Dreieck mit
   Farbverlauf (Spitze oben). Im Log stehen GPU-Name, Vulkan-Version und „Vulkan Validation Layers
   aktiv“.
3. **Fenstergröße ändern und maximieren:** Das Dreieck skaliert mit, ohne Flackern oder Fehler im Log.
4. **Minimieren und wiederherstellen:** Kein Absturz, kein Dauerfeuer von Meldungen.
5. **Beenden:** `Esc` oder Fenster schließen. Am Ende stehen „Beendet“ und keine Zeile „Die Validation
   Layers haben … Fehler gemeldet“. Der Exit-Code ist 0 (`echo $?` bzw. `echo %ERRORLEVEL%`).
6. **Ohne VSync:** `ngine_sandbox --no-vsync --frames 2000` läuft deutlich schneller durch.
7. **Ohne Fenster:** `ngine_sandbox --headless` startet und beendet sich sofort.
8. **Release:** Dasselbe mit dem Preset `linux-clang-release` bzw. `windows-msvc-release`.

Bei Problemen hilft die komplette Konsolenausgabe von Konfigurieren, Bauen oder Sandbox am meisten.

## A3 testen: Job-System und Tracy

1. **Tests:** `ctest` meldet alle Tests als bestanden, auch `[jobs]` und `[memory]`.
2. **Job-Demo:** `ngine_sandbox --jobs-demo` rechnet 120 Frames erst mit einem Thread, dann mit allen
   Kernen, und meldet die Zeit pro Frame und die Beschleunigung. Mit `--frames <n>` läuft sie länger.
   Im Release-Build sind die Zahlen aussagekräftiger als im Debug-Build.
3. **Tracy:** Den Profiler in derselben Version wie der Client (0.14.1) von den
   [Tracy-Releases](https://github.com/wolfpld/tracy/releases) holen und starten. Die Datei ist
   nicht signiert, deshalb blockiert Windows sie oft: im SmartScreen-Dialog „Weitere Informationen“
   und „Trotzdem ausführen“ wählen oder den Profiler mit `vcpkg install tracy[gui-tools]` selbst
   bauen. Dann `ngine_sandbox --jobs-demo --frames 300` starten und im Profiler „Connect“ wählen.
   Die Demo rechnet zuerst nur auf dem Hauptthread; die Worker erscheinen erst in der zweiten Hälfte
   des Laufs. Zu sehen sind
   „Hauptthread“ und „Worker 1“ bis „Worker n“ mit den Zonen „Job“, „Dichte erzeugen“ und
   „Oberfläche suchen“, die Frames und der Plot „Frame-Speicher (Bytes)“. Auch die Sandbox mit
   Fenster setzt Frame-Marken.
4. **Ohne Tracy bauen:** `-DNGINE_WITH_TRACY=OFF` beim Konfigurieren; danach läuft alles wie vorher.

## A4 testen: Welt, Szenen und Speicher in Tracy

1. **Tests:** `ctest` meldet alle Tests als bestanden, auch `[reflect]`, `[serialize]`,
   `[filesystem]` und `[world]`.
2. **Szenen-Demo:** `ngine_sandbox --scene-demo` baut ein Sonnensystem mit gut 2000 Entities
   (Planeten, Monde, Asteroiden als Kinder), lässt zwei Systeme 120 Frames lang parallel laufen,
   speichert die Szene und lädt sie in eine neue Welt. Am Ende steht „Szene geladen: … gleich dem
   Original“. Die Datei liegt unter `~/.local/share/NGine/sandbox.scene.json` bzw.
   `%APPDATA%\NGine\sandbox.scene.json`; mit `--scene <pfad>` an einer anderen Stelle. Ein Blick
   hinein zeigt das Format.
3. **Tracy:** `ngine_sandbox --scene-demo --frames 2000` und im Profiler verbinden. Zu sehen sind
   die Zonen „Schedule“ und „System“ auf mehreren Threads und die Plots „Speicher Welt (Bytes)“ usw.
   für jede Kategorie, auch bei `--jobs-demo` und der Sandbox mit Fenster.

## D1 testen: Voxel-Terrain

1. **Tests:** `ctest` meldet alle Tests als bestanden, auch `[voxel]` und den neuen GPU-Test
   „Vulkan zeichnet indiziert mit Tiefe, Puffern und Push Constants“.
2. **Voxel-Demo:** `ngine_sandbox --voxel-demo` zeigt einen grünen Hügel auf einer Ebene, um den
   die Kamera kreist. Linke Maustaste gedrückt halten trägt an der Mausposition ab (darunter
   kommt braune Erde zum Vorschein), rechte trägt grauen Fels auf, die mittlere glättet. Das
   Mausrad zoomt, die Leertaste hält die Kamera an. Alle drei Sekunden steht im Log, wie viele
   Dreiecke das Netz hat und wie lange das Meshing dauert.
3. **Ohne optionale Stufen:** `ngine_sandbox --voxel-demo --baseline` sieht genauso aus.
4. **Ohne GPU und offscreen:** `ngine_sandbox --voxel-demo --headless` misst das Meshing für 32³,
   64³ und 128³ Voxel; `ngine_sandbox --voxel-demo --image hügel.ppm` speichert ein Bild nach 60
   automatischen Änderungen.
5. **Tracy (optional):** Die Zonen „VoxelScene::remesh“, „voxel::Mesher::build“ und
   „VoxelScene::upload“ zeigen, wie viel Zeit eine Änderung kostet.

## D2 testen: C#-Skripte

1. **Tests:** `ctest` meldet auch die `[script]`-Tests als bestanden. Fehlt .NET, werden sie
   übersprungen; dann `dotnet --version` prüfen.
2. **Skript-Demo:** `ngine_sandbox --script-demo` startet .NET (Pfad zu hostfxr steht im Log), lädt
   `Sandbox.Scripts.dll` und zeigt „Hallo aus C#: Orbit startet“ in derselben Konsole wie die
   C++-Ausgaben. Danach entlädt sie die Skripte, lädt sie neu und meldet die Kosten eines Aufrufs
   in beide Richtungen.
3. **Eigenes Skript (optional):** In `apps/sandbox/scripts/Orbit.cs` die Logzeile in `Start()`
   ändern, neu bauen und die Demo starten.

## D3 testen: Server und Client

1. **Tests:** `ctest` meldet die `[net]`- und `[replication]`-Tests als bestanden. Sie nutzen nur
   localhost.
2. **Demo in einem Prozess:** `ngine_sandbox --net-demo` startet Server und Client, lässt sie drei
   Sekunden laufen und meldet am Ende „Server und Client stimmen überein“, dazu die Größe eines
   Schnappschusses.
3. **Zwei Prozesse:** In einem Terminal `ngine_sandbox --server`, in einem zweiten
   `ngine_sandbox --client 127.0.0.1`. Der Client meldet jede Sekunde, wie viele Entities er
   spiegelt; der Server alle fünf Sekunden Ping und Datenrate. Server mit Strg+C beenden. Seit R5.1
   rechnet der Server den Spielplatz (siehe [R5.1 testen](#r51-testen-server-mit-spielwelt)).
4. **Zwei Rechner (optional):** Auf dem einen `--server`, auf dem anderen
   `--client <IP des Servers>`. Die Firewall muss UDP-Port 27020 durchlassen (Linux z. B.
   `sudo ufw allow 27020/udp`; Windows fragt beim ersten Start).

## R4.1 testen: Spielschleife und Eingabe

1. **Tests:** `ctest` meldet auch `[input]`, `[commands]` und `[simulation]` als bestanden.
2. **Ohne Fenster:** `ngine_sandbox --headless --frames 600` rechnet die Welt der Szenen-Demo über
   die Spielschleife und meldet am Ende „600 feste Schritte (10.00 s simuliert)“.
3. **Gleich schnell bei jeder Bildrate:** `ngine_sandbox` einmal mit VSync (60 oder 144 Hz) und einmal
   mit `--no-vsync` starten. Die acht Lichter kreisen gleich schnell und gleiten ohne Ruckeln.
4. **Gamepad:** Ein Gamepad anstecken (Xbox, PlayStation oder ein anderes, das SDL3 kennt); im Log
   steht „Gamepad angesteckt: …“. Linker Stick fliegt, rechter dreht, Schultertasten hoch und
   runter, rechter Trigger schneller. Tastatur und Maus fliegen wie bisher.
5. **Belegung im laufenden Betrieb:** `assets/eingabe/standard.input` ändern, z. B. bei `move` den
   Eintrag `Key.W` durch `Key.Up` ersetzen, und speichern. Im Log steht „Eingabe: Belegung neu
   geladen“, die Pfeiltaste fliegt sofort vorwärts.
6. **Editor:** Spielen (F5), „Pause“ ankreuzen, „Schritt“ drücken: Die Lichter rücken genau einen
   Schritt weiter. Stoppen stellt die Welt wieder her.
7. **Kürzel der Pinsel:** Im Editor ein Terrain einfügen und auswählen, ins Bild klicken. B schaltet
   den Pinsel um, 1 bis 5 wählen den Modus, `[` und `]` (auf der deutschen Tastatur Ü und +)
   ändern den Radius.

## R5.2 testen: Replikation

Der Server schickt seit R5.2 Deltas gegen den bestätigten Stand, nur aus der Umgebung der Figur.
Die Sandbox mit `--client` öffnet ein Fenster und zeigt die Welt des Servers.

1. **Tests:** `ctest` meldet die `[replication]`-Tests als bestanden, darunter einen Client, der bei
   100 ms Verzögerung und rund 19 % Verlust zur Welt des Servers heilt.
2. **Server:** `ngine_sandbox --server --scene szenen/spielplatz.json --bodies 500`: 500 Kisten
   und Kugeln regnen beim Start etwa 14 m hinter der Startposition der Figur herab und schlafen
   danach ein. Das Log meldet alle fünf Sekunden pro Client Datenrate, Größe der Schnappschüsse
   und wartende Entities.
3. **Client mit Fenster:** `ngine_sandbox --client 127.0.0.1`. Der Spielplatz erscheint, wie ihn
   der Server rechnet; Maus und WASD steuern die eigene Figur (in R5.2 noch um die Latenz
   verzögert). Die Maus bleibt gefangen. Die linke Maustaste wirft Kugeln, die der Server anlegt
   und alle Clients sehen. Graben (rechte Maustaste) ignoriert der Server bis R5.4, weil die
   Löcher sonst bei keinem Client ankämen. F3 öffnet das Fenster „Netzwerk“ mit Ping, Verlust,
   Datenraten und dem Puffer der Interpolation (um 3 Ticks).
4. **Zwei Clients:** Einen zweiten Client starten. Beide sehen die Figur des anderen flüssig laufen
   und die Kisten fallen.
5. **Schlechtes Netz:** Einen Client mit `--net-sim 150 5` starten. Fremde Figuren und Kisten
   bleiben flüssig; im Fenster „Netzwerk“ steigen Ping und Verlust, „ohne Basis“ zählt hin und
   wieder hoch.
6. **Bots:** `ngine_sandbox --bots 8 --client 127.0.0.1 --frames 1800`. Am Ende meldet das Log
   „Bots: 8 Clients, Schnappschüsse im Mittel … KB/s“; der Wert bleibt unter dem Budget von
   64 KB/s pro Client, und der Server meldet seine Zeit pro Bild.
7. **Ohne Fenster:** `ngine_sandbox --client 127.0.0.1 --headless --frames 600` verhält sich wie
   der Client aus R5.1 und schreibt alle drei Sekunden eine Zeile „Netz: …“ ins Log.

## R5.1 testen: Server mit Spielwelt

Der Server rechnet seit R5.1 den Spielplatz statt der Kugeln aus D3. Alles läuft ohne Fenster;
für Skripte braucht es das .NET-SDK wie in R4.4.

1. **Tests:** `ctest` meldet auch `[game]` (zwei Figuren mit eigenen Aktionen, gleiche Prüfsumme
   zweimal) und die neuen `[replication]`-Tests als bestanden; unter ThreadSanitizer
   (`linux-clang-tsan`) ebenso, die Physik rechnet dort jetzt auf den Workern. Dafür
   `TSAN_OPTIONS=suppressions=$PWD/cmake/tsan.supp` setzen; die Datei blendet nur Zusicherungen in
   Jolts Debug-Build aus.
2. **Server und `--headless` rechnen gleich:** Nacheinander
   `ngine_sandbox --headless --playground --frames 600` und
   `ngine_sandbox --server --scene szenen/spielplatz.json --track --frames 600` starten. Beide
   melden am Ende dieselbe „Prüfsumme der Lagen“ (im Container `bcc711a5673b8211`). `--track` lässt die
   Figur der Szene dieselbe Spur laufen wie `--headless` und rechnet ohne Warten.
3. **Server mit Spielwelt:** In einem Terminal `ngine_sandbox --server --scene szenen/spielplatz.json`.
   Das Log meldet die Szene und nach dem ersten Bild (es wartet auf Terrain und Kollision)
   „Server bereit auf Port 27020 … Skripte laufen“, danach alle fünf Sekunden Entities, Körper,
   Figuren und die Rechenzeit eines Bildes.
4. **Client steuert eine Figur:** In einem zweiten Terminal `ngine_sandbox --client 127.0.0.1
   --frames 600`. Der Server meldet „Client … steuert Spielfigur“, der Client „steuere Figur …“.
   Der Client schickt dieselbe Spur wie `--headless` (laufen, springen, graben) und meldet am
   Ende, wie weit seine Figur auf dem Server gelaufen ist (mehr als 1 m, sonst Fehler).
5. **Zweiter Client:** Während der erste läuft, einen zweiten starten. Der Server legt eine neue
   Figur aus `prefabs/spielfigur.prefab` an („Client … steuert Spieler …“); wenn der zweite Client
   endet, meldet der Server „hat das Spiel verlassen“, und die Figur verschwindet.
6. **Alles kochen:** Im Editor „Assets > Alles kochen“: Das Log nennt neben den Modellen auch die
   Texturen des Terrains („Gekocht: terrain/… (sRGB)“), beim zweiten Mal sind alle aktuell.

## R6.8 testen: Feuer, Spuren und Kamera

Am besten im Release-Build (`cmake --preset windows-msvc-release` bzw. `linux-clang-release`). Auf
dem Spielplatz brennen ein Lagerfeuer (auf der Plattform zwischen Rampe und Kistenstapel) und zwei
Fackeln, Blut klebt an der Seite der untersten Kiste des Stapels und tropft zum Feuer, Fußspuren
führen von der Plattform auf das Terrain, ein Zeichen ist neben der Rampe in die Plattform geritzt. Die
Zeile „Szene: …“ nennt Partikel (Emitter und Plätze), Decals und Lichter mit Maske.

1. **Feuer in der Nacht (Abnahme):** `ngine_sandbox --playground --night --fog 0.03`. Zum
   Lagerfeuer laufen: Flammen züngeln, Funken steigen auf und verglühen, Rauch zieht mit dem Wind
   und steht im Nebel, das Feuer und die Fackeln beleuchten Boden und Kisten und flackern. Funken
   und Flammen verschwinden hinter Kisten und dem Rand der Plattform, wo sie dahinter liegen, und
   schneiden nicht hart in den Boden (weich). Mit `--no-particles` sind Feuer und Licht weg. Bitte
   ein Bildschirmfoto vom Feuer in den Thread.
2. **Blut und Spuren (Abnahme):** Am Tag (`ngine_sandbox --playground`) zum Kistenstapel: Blut an
   der Seite der untersten Kiste, Tropfen über die Plattform, Fußabdrücke von der Plattform auf das
   Terrain. Die Abdrücke folgen dem Terrain und erscheinen nicht auf Gras, Pflanzen oder der
   Spielfigur. Den Stapel umstoßen: Das Blut bleibt an seiner Kiste. Mit `--no-decals` ist alles
   weg. Bitte ein Bildschirmfoto in den Thread.
3. **Taschenlampe mit Muster (Abnahme):** `ngine_sandbox --playground --night --flashlight --fog
   0.03`. Der Kegel zeigt einen hellen Kern, Ringe und etwas Schmutz, auch im Nebel. Dicht vor
   einer Kiste oder mit Blick auf den Boden rauscht die Spitze des Kegels im Nebel kaum. Mit
   `--no-light-masks` ein glatter Kegel wie in R6.3.
4. **Gefahr (Abnahme):** Auf dem Spielplatz (Nacht oder Tag) zum geritzten Zeichen laufen: Ab etwa
   7 m wird das Bild langsam unscharf (vorn und hinten, scharf nur in der Nähe), körnig, an den
   Rändern dunkel und farbig verschoben; im Kreis voll, beim Weggehen klingt es ab. Ohne Skripte
   (`--no-scripts`) passiert nichts. `--danger 1` zeigt die volle Stärke von Anfang an, auch für
   Bilder; mit `--no-camera-effects` sind alle Effekte aus.
5. **Linsenreflexe:** `ngine_sandbox --playground --night --lens-flare 1` und auf das Lagerfeuer
   oder eine Fackel schauen, dann am Tag (`--time 7:00 --lens-flare 1`) in Richtung Sonne: Auf der
   Geraden durch die Bildmitte erscheinen blasse Geisterbilder, um die Mitte ein schwacher Ring;
   sie wandern beim Drehen gegenläufig mit. Dicht vor dem Lagerfeuer liegt nur ein schwacher
   Schleier über dem Bild, das Feuer bleibt gut zu sehen. Die Taschenlampe auf dem Boden und der
   Himmel werfen keine. Im Editor `lens_flare` an einer Testkamera ziehen (siehe Punkt 9). Bitte sagen, ob Stärke
   und Schwelle passen, und ein Bildschirmfoto in den Thread.
6. **Staub beim Graben:** Mit der Spielfigur graben (rechte Maustaste): Bei jedem Strich wirbelt
   eine kleine Staubwolke auf und legt sich nach drei Sekunden.
7. **Zwei Clients (Abnahme):** `ngine_sandbox --server --scene szenen/spielplatz.json --night` und
   zweimal `ngine_sandbox --client 127.0.0.1`. Beide Clients nebeneinander auf das Lagerfeuer
   schauen: Flammen, Funken und Rauch sehen gleich aus (dieselben Funken zur selben Zeit). Gräbt
   ein Client, sieht der andere den Staub an derselben Stelle.
8. **Kosten je Pass (Abnahme):** Läufe mit je 3 000 Frames auf dem Spielplatz in der Nacht, mit
   Blick auf das Feuer, Figur still: `ngine_sandbox --playground --night --no-vsync --size 1920 1080
   --frames 3000`, dann mit `--danger 1 --lens-flare 1`, mit `--no-particles --no-decals
   --no-light-masks` und mit `--quality niedrig`. Bitte die Summe aus der Kopfzeile, die Zeilen
   „Partikel (Simulation)“, „Partikel“, „Tiefenschärfe“, „Bewegungsunschärfe“, „Linsenreflexe“,
   „Vorwärts“, „Lichter einsortieren“ und „Tone Mapping“ und die letzte Zeile „Szene: …“ in den
   Thread.
9. **Editor:** Im Fenster „Rendering“ (Menü „Ansicht“) der Abschnitt „Feuer, Spuren und Kamera“:
   Partikel, Budget, weiches Ausblenden, Decals, Lichtmasken, Kameraeffekte und ihre Proben lassen
   sich ändern; unten stehen die Kosten der Pässe. Im Inspector an „Flammen“ (Lagerfeuer) Rate,
   Farbe und Größe ziehen. Für die Kameraeffekte braucht es eine Testkamera, der Spielplatz enthält
   keine (die Sandbox legt ihre beim Start an, die des Editors gehört nicht zur Szene): Rechtsklick
   auf die freie Fläche im Fenster „Szene“, „Neue Entity“, dann im Inspector über „Komponente
   hinzufügen“ `Camera` und `PostProcess` (und `Transform`, falls es fehlt). Der Editor übernimmt die
   Effekte der ersten aktiven Kamera der Szene, nicht ihren Blickwinkel; die Felder von `PostProcess`
   ziehen. Die Szene danach nicht speichern: Die CI vergleicht `szenen/spielplatz.json` mit dem Code.

## R6.7 testen: Ruhiges Bild und Auflösung

Am besten im Release-Build (`cmake --preset windows-msvc-release` bzw. `linux-clang-release`).
Ein Denoiser filtert Verdeckung und indirektes Licht (`--no-denoise` zeigt den Weg aus R6.6), die
Stufen Niedrig und Mittel rechnen die Szene mit 67 % bzw. 85 % der Fenstergröße und das TAA skaliert
hoch (`--resolution 0.5` setzt den Faktor, `--dynamic-resolution 33.3` lässt ihn einem Ziel von
33,3 ms folgen), und ferne Bäume und Büsche sind Impostors (`--no-impostors` zum Vergleich). Die
Zeile „Szene: …“ nennt „entrauscht“, die Größe der Szene und die Impostors.

1. **Indirektes Licht (Abnahme):** `ngine_sandbox --playground --time 16 --show-indirect`. Zur
   Rampe laufen und auf ihre Schattenseite schauen: Die Fläche ist glatt und steht still, auch beim
   langsamen Drehen der Kamera. Dasselbe mit `--no-denoise` zeigt das Korn aus R6.6. Bitte je ein
   Bildschirmfoto mit und ohne `--no-denoise` von derselben Stelle in den Thread.
2. **Schlieren (Abnahme):** `ngine_sandbox --playground --show-occlusion --animators 8`. Mit der
   Figur über die Kisten und um die Puppen laufen: Hinter Beinen und Figur bleiben keine dunklen
   Abdrücke stehen, Ecken an Kisten und Bäumen bleiben dunkel. Dasselbe mit `--no-denoise` zeigt
   die Schlieren aus R6.6. Bitte je ein Bildschirmfoto mit und ohne in den Thread.
3. **Intel-UHD (Abnahme):** Auf dem Notebook
   `ngine_sandbox --playground --quality niedrig --size 1280 720 --no-vsync --frames 3000`, dann
   dasselbe mit `--dynamic-resolution 33.3`. Bitte die Kopfzeile „GPU im Mittel über … Frames“ und
   die letzte Zeile „Szene: …“ (Größe der Szene) in den Thread. Abnahme: 30 Bilder pro Sekunde
   (GPU unter 33 ms), mit dynamischer Auflösung auch, wenn die feste Stufe es nicht schafft.
4. **Wald bis zum Horizont (Abnahme):** `ngine_sandbox --voxel-demo --flight --no-vsync --size
   1920 1080` und dasselbe mit `--no-impostors`, jeweils mit dem Bericht am Ende (Frame-Zeiten,
   „Impostors … bis …“). Abnahme: kein Einbruch auf dem Flug, der Wald reicht bis zur Weite der
   Pflanzen. Beim Hinsehen: Bäume ab 90 m (Hoch) sind Impostors; der Wechsel ist beim Fliegen kaum
   zu sehen, kein Springen und kein Flackern. Die Atlanten entstehen in den ersten Sekunden im
   Hintergrund („Atlanten der Impostors im Bau“ in der Zeile „Voxel-Terrain: …“), bis dahin sind die
   Pflanzen Netze; der längste Frame im Bericht zeigt, ob es dabei ruckelt.
5. **Kosten je Pass (Abnahme):** Läufe mit je 3 000 Frames auf dem Spielplatz, Figur still:
   `ngine_sandbox --playground --no-vsync --size 1920 1080 --frames 3000`, dann mit
   `--no-denoise`, mit `--resolution 0.67` und mit `--quality niedrig`. Bitte die Summe aus der
   Kopfzeile und die Zeilen „Entrauschen (Bewegung)“, „Entrauschen (Verlauf)“, „Entrauschen
   (Filter)“, „Verdeckung …“, „TAA“, „Impostors“ und „Vorwärts“ in den Thread.
6. **Editor:** Im Fenster „Rendering“ (Menü „Ansicht“) der Abschnitt „Ruhiges Bild und
   Auflösung“: Denoiser, Stufen, Länge des Verlaufs, Auflösung, dynamische Auflösung mit Ziel und
   Untergrenze, Impostors und ihre Entfernung lassen sich ändern; unten stehen die Kosten der Pässe.
   Ein Klick in den Viewport wählt auch mit kleinerer Auflösung das richtige Objekt.

## R6.6 testen: Raytracing und globale Beleuchtung

Am besten im Release-Build (`cmake --preset windows-msvc-release` bzw. `linux-clang-release`).
Raytracing braucht eine GPU mit der Stufe „Raytracing“; beim Start steht im Log „Optionale Stufen:
Mesh Shader, Raytracing“. Dann gibt es weiche Schatten der Sonne, Verdeckung per Strahl und
indirektes Licht aus Probes um die Kamera. `--no-raytracing` zeigt den Rückfall mit Mesh Shadern,
`--baseline` den ohne beide Stufen; `--no-soft-shadows`, `--no-ao` und `--no-gi` schalten einzeln
ab, `--show-indirect` zeigt nur das diffuse Umgebungslicht (Probes bzw. Himmel),
`--show-occlusion` nur die Verdeckung. Die Zeile „Szene: …“ nennt Instanzen der TLAS, BLAS,
Bauten, wartende Aufträge und Probes, am Ende jedes Laufs steht „GPU im Mittel über … Frames“.

1. **Messung (Abnahme):** Läufe mit je 3 000 Frames auf dem Spielplatz, Figur nicht bewegen:
   - mit Raytracing: `ngine_sandbox --playground --no-vsync --size 1920 1080 --frames 3000`
   - Rückfall: wie davor mit `--no-raytracing`, und noch einmal mit `--baseline`
   - Stufe Ultra: wie der erste mit `--quality ultra`

   Aus den Berichten bitte die Summe aus der Kopfzeile und die Zeilen „Strukturen (Raytracing)“,
   „Probes (Strahlen)“, „Probes (aktualisieren)“, „Verdeckung (Strahlen)“ bzw. „Verdeckung
   (Bildraum)“, „Verdeckung auftragen“, „Schatten“ und „Vorwärts“ in den Thread kopieren, dazu die
   letzte Zeile „Szene: …“. Dann der Flug mit und ohne Raytracing:
   `ngine_sandbox --voxel-demo --flight --no-vsync --size 1920 1080` und dasselbe mit
   `--no-raytracing`, jeweils mit dem Bericht am Ende (Frame-Zeiten, „Raytracing: …“ mit BLAS je
   Frame und Speicher). Abnahme: Der Flug bleibt mit Raytracing flüssig.
2. **Weiche Schatten:** `ngine_sandbox --playground --time 16`. Die Schatten von Bäumen, Kisten
   und Türmen sind am Fuß scharf und werden mit dem Abstand zum Werfer weicher. Mit
   `--no-soft-shadows` sind sie überall gleich hart (Kaskaden). Mit V (Schulterkamera) wirft die
   Figur einen weichen Schatten. Beim Drehen der Kamera kein Flimmern und kein grobes Rauschen in
   den Halbschatten; ein feines Korn, das TAA glättet, ist erwartet.
3. **Höhle mit Öffnung (Abnahme):** `ngine_sandbox --playground --time 12`. An einen Hang laufen
   und mit der rechten Maustaste einen Gang waagerecht in den Hang graben, einige Meter tief, dann
   in den Gang gehen und ihn zu einer Kammer erweitern. Am Eingang fällt Sonne auf den Boden. Von
   dort aus sollen Wände und Decke der Kammer in der Nähe des Eingangs leicht aufgehellt sein,
   tiefer im Berg wird es dunkel. Nach einer Änderung (weiter graben, Loch in die Decke) passt sich
   das Licht innerhalb einer knappen Sekunde an. Dasselbe mit `--show-indirect`: Nur das indirekte
   Licht ist zu sehen, hell am Eingang, dunkel hinten. Zum Vergleich mit `--baseline` (oder
   `--no-gi`): Die Kammer ist überall gleich hell vom Himmel, nur die Verdeckung dunkelt Ecken ab.
   Bitte je ein Bildschirmfoto mit und ohne `--baseline` von derselben Stelle in den Thread.
4. **Verdeckung:** `ngine_sandbox --playground --show-occlusion`. Ecken zwischen Kisten und Boden,
   Fugen der Türme und der Fuß der Bäume sind dunkel, freie Flächen weiß. Mit `--baseline` sieht es
   ähnlich aus (im Bildraum, an den Bildrändern schwächer).
5. **Graben ohne Ruckler (Abnahme):** `ngine_sandbox --playground --time 16`. Neben einem Baum
   oder unter einer Kiste mehrmals schnell hintereinander graben, auch mit gedrückter Taste.
   Kein Hänger beim Graben; der Schatten der Grube folgt nach wenigen Bildern. Im Editor (Menü
   „Ansicht“, „Rendering“, Abschnitt „Raytracing und globale Beleuchtung“) stehen beim Spielen die
   gebauten und wartenden BLAS; „wartend“ geht nach dem Graben schnell auf 0 zurück.
6. **Taschenlampe und Nacht:** `ngine_sandbox --playground --night --flashlight`. Die Taschenlampe
   leuchtet wie bisher mit Schatten, hellt aber nichts indirekt auf (TD-83). Nachts dürfen Höhlen
   und Wald nicht heller sein als mit `--no-gi`.
7. **Stufen und Editor:** `--quality niedrig` schaltet Raytracing ab (wie `--no-raytracing`),
   `--quality mittel` rechnet weniger Probes und kürzere Strahlen. Im Fenster „Rendering“ lassen
   sich Raytracing, weiche Schatten, Verdeckung und Probes umschalten, Weiten, Budget und Strahlen
   ziehen und die Prüfansichten zeigen; unten stehen die Kosten der Pässe.

## R6.5 testen: Vegetation und Wind

Am besten im Release-Build (`cmake --preset windows-msvc-release` bzw. `linux-clang-release`).
Spielplatz und Voxel-Demo haben jetzt Pflanzen (Komponente `Vegetation` am Terrain, Arten aus
`assets/terrain/standard.vegetation`) und Wind (Komponente `Wind` am „Himmel“). Um den Start des
Spielplatzes liegt eine Lichtung von 55 m ohne Bäume und Büsche, Gras wächst auch dort.
`--no-vegetation` und `--no-grass` schalten das Zeichnen ab (Stämme bleiben in der Kollision),
`--no-wind` hält alles still, `--wind 12` stellt die Stärke in m/s ein (Vorgabe gut 2 m/s). Am
Ende jedes Laufs steht der Bericht „GPU im Mittel über … Frames“, die Zeile „Szene: …“ nennt die
Zahl der Pflanzen.

1. **Messung (Abnahme):** Läufe mit je 3 000 Frames auf dem Spielplatz, Figur nicht bewegen:
   - mit Vegetation: `ngine_sandbox --playground --no-vsync --size 1920 1080 --frames 3000`
   - wie vor R6.5: wie davor mit `--no-vegetation --no-grass`
   - Stufe Niedrig: wie der erste mit `--quality niedrig`

   Aus den Berichten bitte die Summe aus der Kopfzeile und die Zeilen „Vorwärts“, „Vorwärts (Phase
   2)“, „Gras“, „Terrain“, „Schatten (Sonne)“ und „Prüfen“ in den Thread kopieren. Dazu der Flug:
   `ngine_sandbox --voxel-demo --flight --no-vsync --size 1920 1080` (4 km mit 80 m/s), mit dem
   Bericht am Ende (Frame-Zeiten, „Pflanzen“). Abnahme: flüssig auf dem ganzen Flug.
2. **Wiese und Wald:** `ngine_sandbox --playground`. Um die Lichtung wachsen Gras, Büsche in
   Gruppen und Wald aus Laub- und Nadelbäumen; an steilen Hängen und auf Fels steht nichts, auf
   Sand am Wasser auch nichts. In der Ferne dünnt das Gras aus und Bäume blenden ohne harte Kante
   aus (ab 200 m), Schatten werfen nur die Bäume in der Nähe (bis 80 m). Mit der Maus in die Ferne
   schauen: kein Flackern, keine springenden Bäume beim Drehen.
3. **Wind:** Ein paar Sekunden auf eine Wiese schauen. Gras und Bäume biegen sich nach Osten und
   etwas nach Süden, Böen laufen als hellere und dunklere Wellen über das Gras. Mit `--wind 15`
   biegen sich die Bäume deutlich, mit `--no-wind` steht alles still. Die Schwaden des Nebels
   (`--time 6:30`) ziehen in dieselbe Richtung. Beim Drehen der Kamera darf das Gras nicht
   verschmieren (Bewegungsvektoren mit Wind).
4. **Durchs Gras und an Stämme:** Mit der Figur (WASD) von der Lichtung in den Wald laufen. Sie
   läuft durchs Gras und Büsche ohne Widerstand und bleibt an jedem Stamm hängen, auch beim
   Springen; mit V (Schulterkamera) ist zu sehen, dass sie den Stamm nicht durchdringt.
5. **Graben:** Mit der Figur vor einen Baum oder in eine Wiese stellen und graben (rechte
   Maustaste). Wo das Terrain wegfällt, verschwinden Gras, Büsche und Bäume; auf dem Boden der
   Grube wächst nichts Neues, solange sie steil ist. Danach an die Stelle laufen, wo der Baum
   stand: kein Hindernis mehr.
6. **Zwei Clients:** `ngine_sandbox --server --scene szenen/spielplatz.json` und zweimal
   `ngine_sandbox --client 127.0.0.1`. Beide Clients nebeneinander: dieselben Bäume an denselben
   Stellen, die Böen laufen gleich. Ein Client gräbt neben einem Baum: Der Baum verschwindet bei
   beiden, und keine Figur bleibt dort mehr hängen.
7. **Stufen und Rückfall:** `--quality niedrig` zeichnet die Hälfte der Bäume bis 160 m und Gras
   bis 25 m; `--baseline` (ohne Mesh Shader) sieht gleich aus. Im Editor (Menü „Ansicht“,
   „Rendering“, Abschnitt „Vegetation und Wind“) lassen sich Pflanzen, Gras und Wind umschalten und
   Weiten und Dichten ziehen; dort stehen die Zahlen der Pflanzen und Halme und die Kosten des
   Passes „Gras“. Im Inspector am Terrain `Vegetation` ändern (Dichte, Startwert): Die Pflanzen
   wachsen neu. `assets/terrain/standard.vegetation` im Editor offen lassen und in einem Texteditor
   die Höhe des Laubbaums ändern: Die Bäume wachsen nach dem Speichern neu.

## R6.4 testen: Himmel, Tag-Nacht und Nebel

Am besten im Release-Build (`cmake --preset windows-msvc-release` bzw. `linux-clang-release`).
Spielplatz und Voxel-Demo haben jetzt einen Himmel (Entity „Himmel“ mit `TimeOfDay` und
`Atmosphere`, dazu „Sonne“ und „Mond“); die Standardszene ohne Schalter bleibt ohne und zeigt den
Rückfall. `--time 6:30` stellt die Uhr, `--timelapse` lässt einen Tag in einer Minute vergehen
(`--timelapse 360`: vier Minuten), `--night` stellt 0:30 Uhr, `--fog 0.03` macht den Nebel
dichter, `--no-fog` und `--no-sky` schalten ab. Am Ende jedes Laufs steht der Bericht „GPU im
Mittel über … Frames“.

1. **Messung:** Drei Läufe mit je 3 000 Frames auf dem Spielplatz, Figur nicht bewegen:
   - mit Himmel und Nebel: `ngine_sandbox --playground --time 6:30 --no-vsync --size 1920 1080 --frames 3000`
   - ohne Nebel: wie davor mit `--no-fog`
   - wie vor R6.4: wie davor mit `--no-sky`

   Aus den Berichten bitte die Zeilen „Atmosphäre (Tabellen)“, „Himmel (Ansicht)“,
   „Luftperspektive“, „Umgebungslicht“, „Nebel streuen“, „Nebel glätten“, „Nebel integrieren“,
   „Himmel“, „Vorwärts“ und „Vorwärts (Phase 2)“ samt der Summe aus der Kopfzeile in den Thread
   kopieren, dazu einen Lauf mit `--quality niedrig` (mit Nebel). Die Zahl der Zellen steht am Ende
   der Zeile „Szene: …“ („Nebel: 921600 Zellen“) und im Fenster „Rendering“ des Editors.
2. **Ein Tag im Zeitraffer:** `ngine_sandbox --playground --timelapse`. Eine Minute zusehen: Die
   Sonne geht im Westen unter, der Horizont färbt sich, die Schatten werden lang und verschwinden
   ohne Sprung, nachts leuchten Mond und Sterne, und es bleibt dunkel. Die Sterne kommen in der
   Dämmerung, wenn die Sonne gut unter dem Horizont steht (gegen 21 Uhr), und bleiben auch neben
   dem Mond sichtbar; mit `--night` und der Maus nach oben schauen. Am Morgen geht die Sonne im
   Osten auf. Die Helligkeit des Bildes ändert sich nirgends ruckartig. Die Laterne geht um 20 Uhr
   von selbst an und um 6:30 Uhr aus. Dasselbe in der Voxel-Demo:
   `ngine_sandbox --voxel-demo --timelapse`; ferne Hügel verblassen im Dunst.
3. **Nebel am Morgen:** `ngine_sandbox --playground --time 6:30` und
   `ngine_sandbox --voxel-demo --time 6:30`. In den Senken liegt Nebel. Seine Schwaden ziehen mit
   einer leichten Brise (gut 2 m/s) nach Osten und etwas nach Süden: am besten ein paar Sekunden
   still auf eine Stelle schauen, z. B. auf den Übergang zum Himmel; mit `--fog 0.02` deutlicher.
   Mit `--time 12` ist er fast fort. Gegen die Sonne leuchtet er heller.
4. **Taschenlampe im Nebel:** `ngine_sandbox --playground --night --flashlight --fog 0.03`. Der
   Kegel der Taschenlampe ist in der Luft zu sehen, vor allem beim Blick quer zum Strahl und mit V
   (Schulterkamera); die Laterne hat einen Schein im Nebel. Die Maus schnell hin und her bewegen:
   Der Kegel folgt, ohne Schlieren im Nebel dahinter zu ziehen. Ohne `--fog` ist der Nebel nachts
   dünner, aber der Schein bleibt sichtbar.
5. **Zwei Clients:** `ngine_sandbox --server --scene szenen/spielplatz.json --timelapse` und
   zweimal `ngine_sandbox --client 127.0.0.1`. Beide Clients nebeneinander: Sonne, Schatten und
   Himmel stehen gleich und laufen gleichmäßig weiter, ohne Ruckeln im Takt der Schnappschüsse.
   Mit `--server … --night` sind beide Clients in der Nacht.
6. **Stufen und Rückfall:** `--quality niedrig` rechnet den Nebel mit gröberem Gitter (80 × 45 ×
   32 statt 160 × 90 × 64), das Bild ist etwas weicher; `--baseline` (ohne Mesh Shader) sieht
   gleich aus. Im Editor (Menü „Ansicht“, „Rendering“, Abschnitt „Himmel und Nebel“) lassen sich
   Himmel, Nebel, Glätten über Bilder, Lichter im Nebel und die Zellen umschalten; unten stehen die
   Kosten der Pässe. Im Inspector an „Himmel“ die Uhrzeit ziehen: Sonne, Schatten und Himmel
   folgen sofort.

## R6.3 testen: Lichter im Dunkeln

Am besten im Release-Build (`cmake --preset windows-msvc-release` bzw. `linux-clang-release`).
`--night` stellt seit R6.4 die Uhr auf 0:30 (Szenen ohne Himmel dunkeln Sonne und Himmel ab).
Am Ende jedes Laufs stehen in der Konsole zwei Berichte der GPU: der letzte Frame und neu das
Mittel über den ganzen Lauf („GPU im Mittel über … Frames“).

1. **Messung (Abnahme):** Drei Läufe mit je 3 000 Frames, Figur nicht bewegen:
   - Stand vor R6.3 mit 32 Lichtern (alle Lichter je Pixel, keine lokalen Schatten):
     `ngine_sandbox --playground --night --lights 32 --no-clusters --no-local-shadows --no-vsync --size 1920 1080 --frames 3000`
   - 256 Lichter mit Zellen: `ngine_sandbox --playground --night --lights 256 --no-vsync --size 1920 1080 --frames 3000`
   - 256 Lichter ohne Zellen zum Vergleich: wie davor mit `--no-clusters`.

   `--lights` stellt ein Feld aus Punktlichtern vor die Figur, zusammen mit den Lichtern der Szene
   höchstens 256 (das Log nennt die Zahl). Aus den Berichten „GPU im Mittel“ bitte die Zeilen mit
   „Vorwärts“, „Vorwärts (Phase 2)“, „Lichter einsortieren“ und „Schatten (Lichter)“ in den Thread
   kopieren. Abnahme: Vorwärts mit 256 Lichtern und Zellen höchstens so teuer wie mit 32 ohne.
2. **Zellen sehen:** `ngine_sandbox --playground --night --lights 256 --show-lights`. Das Bild
   färbt sich nach der Zahl der Lichter je Pixel (blau wenige, rot ab 32); um jedes Licht ein Fleck,
   kein Rechteck über das ganze Bild.
3. **Taschenlampe:** `ngine_sandbox --playground --night`. T schaltet die Taschenlampe an und aus
   (am Gamepad Steuerkreuz hoch). Der Kegel folgt dem Blick nach oben und unten, auch geduckt.
   Kisten, Kugeln und die Spaziergänger werfen Schatten in den Kegel; mit V (Schulterkamera) wirft
   auch die eigene Figur einen auf den Boden davor. Die Schatten haben keine Streifen
   („Akne“) und lösen sich nicht von den Kisten ab.
4. **Laterne:** Zur Laterne gehen (F schaltet sie). Sie flackert leicht, Kisten und Figuren in
   ihrer Nähe werfen Schatten rundum. Glas und Pfahl werfen keinen, weil das Licht direkt auf dem
   Pfahl sitzt (sonst läge ein dunkles Quadrat unter der Laterne). Mit `--no-local-shadows` sind
   alle lokalen Schatten weg, sonst sieht alles gleich aus. `--flashlight` schaltet die
   Taschenlampe gleich beim Start an.
5. **Zwei Clients:** `ngine_sandbox --server --scene szenen/spielplatz.json --night` und zweimal
   `ngine_sandbox --client 127.0.0.1` (seit R6.4 gibt der Server die Uhr vor). Ein Client schaltet seine Taschenlampe an: Der andere
   sieht den Kegel samt Schatten und wie er dem Blick folgt. Beide Clients nebeneinander stellen:
   Die Laterne flackert in beiden gleich, obwohl der Server ihr Licht nur beim Schalten ändert.
6. **Stufen und Rückfall:** `--quality niedrig` (gröbere Zellen, Atlas 2 048², weniger Schatten)
   und `--baseline` (ohne Mesh Shader) zeigen dieselben Schatten, `--quality niedrig` etwas
   weicher. Im Editor (Menü „Ansicht“, „Rendering“) lassen sich Zellen, Wärmekarte, lokale Schatten
   und die Budgets umschalten; unten stehen die Kosten der Pässe der Lichter.

## R6.2 testen: Bildaufbau

Am besten im Release-Build (`cmake --preset windows-msvc-release` bzw. `linux-clang-release`).

1. **Flug:** `ngine_sandbox --voxel-demo --flight --no-vsync --size 1920 1080`. Kanten und
   Felswände flimmern nicht, das Bild bleibt scharf. Den Bericht am Ende in den Thread kopieren; er
   nennt die GPU-Zeiten der neuen Pässe (TAA, Bloom abwärts und aufwärts, Histogramm, Belichtung,
   Tone Mapping). Zum Vergleich denselben Lauf mit `--no-post` (Bild wie vor R6.2) und mit
   `--no-taa`. Steht unter „Pässe“ wieder ein einzelner Wert um 20 ms wie in R6.1, bitte notieren.
2. **Spielplatz:** `ngine_sandbox --playground`. Hinter laufenden Figuren und geworfenen Kugeln
   (linke Maustaste) bleiben keine Schlieren, auch nicht beim Drehen der Kamera. Die Laterne (F)
   und die Leuchtkugeln strahlen leicht. In eine Grube graben (rechte Maustaste) und hineinspringen:
   Die Belichtung wird in rund einer Sekunde heller, beim Herausklettern wieder dunkler.
3. **Editor:** Menü „Ansicht“, „Rendering“. TAA aus- und einschalten (die Kanten flimmern bzw.
   nicht), Nachschärfen, Bloom, Stufen, automatische Belichtung, „Bewegungsvektoren zeigen“ (beim
   Fliegen der Kamera färbt sich das Bild, stehende Dinge sind grau). Unten stehen die Kosten der
   Pässe.
4. **Nacht bleibt Nacht:** Im Editor eine Entity „Kamera“ mit `Camera` und `PostProcess` anlegen
   und die Sonne im Inspector auf Intensität 0,05 stellen. Mit `exposure_max` 2 wird es etwas
   heller, mit 0 bleibt es dunkel. `saturation` 0 macht das Bild grau, `temperature` wärmer.
5. **Stufen und Rückfall:** `--quality niedrig` (weniger Stufen im Bloom) und `--baseline` sehen
   sonst gleich aus.

## R6.1 testen: Instanzen, Durchsichtiges und Qualitätsstufen

Am besten im Release-Build (`cmake --preset windows-msvc-release` bzw. `linux-clang-release`).

1. **Messlauf:** `ngine_sandbox --voxel-demo --flight --no-vsync --size 1920 1080`. Nach dem Flug
   steht in der Konsole ein Bericht mit Bildzeiten, Pässen im 99. Perzentil und der neuen Zeile
   „Instanzen geschrieben im Mittel … je Frame, Gruppen neu in … Frames“. Den ganzen Bericht in
   den Thread kopieren; zum Vergleich denselben Lauf einmal mit `main` vor R6.1 (dort ohne
   `--size`, das Fenster auf 1920 × 1080 ziehen).
2. **Ruhende Körper:** `ngine_sandbox --playground --bodies 2000`. Die Konsole zeigt alle drei
   Sekunden „Szene: … Instanzen (… geändert, … geschrieben)“. Liegen die Körper still, ist
   „geschrieben“ fast 0.
3. **Stufen:** `ngine_sandbox --voxel-demo --quality niedrig` und `--quality ultra`: Die Schatten
   werden unscharf bzw. schärfer, sonst sieht alles gleich aus.
4. **Ohne Mesh Shader:** dieselben Schritte mit `--baseline` sehen genauso aus.

## R5 testen: Szenario des Reifegrads

Ein Durchgang durch alles, was R5 gebracht hat; er schließt den Reifegrad ab. Alles läuft auf einem
Rechner mit mehreren Fenstern (mit zwei Rechnern statt `127.0.0.1` die Adresse des Servers). Jeder
Prozess bekommt eine eigene Konsole; fragt die Windows-Firewall, zulassen. Tasten: W/A/S/D laufen,
Leertaste springen, rechte Maustaste graben, F Laterne, F3 Fenster „Netzwerk“.

1. **Dedizierter Server:** `ngine_sandbox --server`, dann `ngine_sandbox --client 127.0.0.1` und
   `ngine_sandbox --client 127.0.0.1 --net-sim 150 5`.
2. **Figuren und Schritte:** In beiden Clients laufen beide Figuren animiert, auch beim Springen.
   Läuft die Figur des einen Clients, hört man im anderen ihre Schritte.
3. **Vorhersage:** Im Client mit `--net-sim` läuft die eigene Figur ohne Verzögerung los; nur die
   fremde Figur ist etwas hinterher.
4. **Grube und Kiste:** Unter einer Kiste graben: Sie fällt in beiden Clients.
5. **Laterne:** An der Laterne F drücken: Das Licht geht in beiden Clients an oder aus, in Hörweite
   klickt es.
6. **Später Beitritt:** Nach ein paar Minuten einen dritten Client starten. Er sieht Gruben, die
   gefallene Kiste, den Zustand der Laterne und beide Figuren.
7. **Listen-Server aus dem Editor:** Szene öffnen, Menü „Spiel“, „Spielen als Listen-Server“,
   dann Clients mit `ngine_sandbox --client 127.0.0.1` (einer gern mit `--net-sim 150 5`). Schritte
   2 bis 6 wiederholen. „Spiel“, „Welt des Servers zeigen“ schaltet Szenenbaum und Inspector auf
   die Welt des Servers. Nach „Stoppen“ ist die Szene wie vorher.

Bekannt und kein Befund: Der Start im Editor hängt kurz (TD-69), die Laterne flackert (bis R6.3: TD-67), im
Debug-Build gibt es ab und zu kleine Korrekturen der eigenen Figur.

## R4 testen: Szenario des Reifegrads

Ein Durchgang durch alles, was R4 gebracht hat, im Release-Build mit .NET-SDK und Gamepad. Er
schließt den Reifegrad ab; Einzelheiten zu jedem Schritt stehen unter R4.1 bis R4.6.

1. **Tests:** `ctest` ist grün, unter ThreadSanitizer (`linux-clang-tsan`) ebenso.
2. **Editor:** `ngine_editor` starten, `szenen/spielplatz.json` öffnen, Spielen (F5) und ins Bild
   klicken. Die Puppe steht atmend auf der Ebene, Radio und Wind sind zu hören.
3. **Laufen und Höhle:** Mit W/A/S/D und Shift über das Terrain laufen, mit V in die
   Schulterperspektive. Gehen und Laufen gehen ohne Sprung ineinander über, jeder Schritt klingt
   nach dem Boden. In eine Höhle steigen, ohne durch den Boden zu fallen.
4. **Graben:** Zurück zur Ebene, mit der rechten Maustaste unter einer losen Kiste graben: Sie
   fällt in die Grube.
5. **Laterne:** Zur Laterne laufen, F drücken: Das Licht geht aus und wieder an.
6. **Klang:** Vom Radio weggehen, bis es still ist; das kreisende Summen zieht mit Doppler vorbei.
7. **Skript ändern:** Bei laufendem Spiel in `assets/skripte/Laterne.cs` den Text in `Log.Info`
   ändern und speichern. Nach rund zwei Sekunden meldet das Log den Bau, das Spiel lief weiter, F
   zeigt den neuen Text.
8. **Stoppen:** Stoppen (F5 bzw. „Stopp“): Kisten, Figur, Laterne und Terrain sind wie vor dem
   Spielen, die Grube ist weg.
9. **Gamepad in der Sandbox:** `ngine_sandbox --playground` mit Gamepad: linker Stick laufen,
   rechter schauen, A springen, linker Trigger gräbt, Y schaltet die Laterne.
10. **Ohne Fenster:** `ngine_sandbox --headless --playground` endet ohne Fehler und meldet die
    „Prüfsumme der Lagen“ (bis R4.6 `cf2714dafd651cda` im Container, seit R5.1 mit der Szene
    `bcc711a5673b8211`; auf dem PC zwei Läufe gleich).

## R4.6 testen: Animation

1. **Tests:** `ctest` meldet die `[animation]`-Fälle (Import, gekochtes Format, Hüllen der
   Meshlets, Abtasten, Mischen, Automat, `AnimationSystem` mit Hot Reload und in Jobs), den
   `[script]`-Fall „Scripts drive an animator and get its clip events“ und den GPU-Fall „GPU
   skinning bends a mesh the same on both drawing paths“ als bestanden. Unter ThreadSanitizer
   laufen die `[animation]`-Fälle ohne Meldung.
2. **Spielplatz:** `ngine_sandbox --playground`, mit V in die Schulterperspektive. Die Figur ist
   eine Gliederpuppe: Im Stand atmet sie leicht, mit W geht sie, mit Shift rennt sie; die Beine
   gleiten zwischen Gehen und Laufen ohne Sprung. Leertaste springt (Abdruck, Fallen, Landen),
   Strg duckt (Ducken, im Gehen Schleichen). Auf der Ebene gehen bzw. rennen zwei Puppen im Kreis,
   eine dritte steht.
3. **Schritte:** Jeder Schritt klingt, wenn ein Fuß aufsetzt (beim Rennen öfter und lauter); im
   Stand und beim Auslaufen unter 0,5 m/s klingt nichts. Die Spaziergänger klingen ebenso.
4. **Ohne Mesh Shader:** `ngine_sandbox --playground --baseline` zeigt dieselben Bewegungen.
5. **Editor:** `szenen/spielplatz.json` öffnen, Menü „Ansicht“, „Animation“. Die Spielfigur oder
   eine Puppe wählen: Das Fenster zeigt den Zustand „Boden“ und die Parameter. Ohne zu spielen
   `Tempo` auf 4 ziehen: Die Puppe geht auf der Stelle; `Springen` auslösen: Sie springt und landet.
   „Skelette zeigen“ zeichnet die Knochen in Orange über der Figur. Spielen (F5): Die Werte kommen aus den
   Skripten; Stoppen setzt die Automaten zurück. Das Statistikfenster zeigt die GPU-Zeiten je Pass
   mit „Skinning“.
6. **Hot Reload:** Bei laufendem Spiel in `assets/figuren/spielfigur.animgraph` z. B. die Dauer
   eines Übergangs oder `speed` eines Zustands ändern und speichern: Die Figuren übernehmen es
   sofort und behalten ihre Parameter. Ein Tippfehler meldet sich im Log, der alte Stand läuft
   weiter.
7. **Ohne Fenster:** `ngine_sandbox --headless --playground` meldet „Animation: 1 Animatoren, 1 mit
   Automat, 0 mit Pose, … Ereignisse“ und dieselbe „Prüfsumme der Lagen“ wie vor R4.6.
8. **Messung:** Im Release-Build `ngine_sandbox --headless --animators 200` (Zeit des
   `AnimationSystem` im Hauptthread und in Jobs, Speicher der Paletten) und
   `ngine_sandbox --playground --animators 200` (GPU-Zeiten im Log, Pass „Skinning“). Die Zahlen
   gehören ins Iterationsdokument.
9. **Eigene Figur:** `python3 tools/figur/erzeugen.py` erzeugt Puppe und Automat neu (die
   `.meta`-Dateien bleiben).

## R4.5 testen: Audio

Unter Linux braucht der Build `libasound2-dev` und `libpulse-dev` nicht (miniaudio lädt die
Bibliotheken zur Laufzeit), aber zum Hören einen Audio-Server (PipeWire oder PulseAudio). Ohne
Gerät läuft alles mit dem Null-Gerät und einer Warnung im Log.

1. **Tests:** `ctest` meldet die `[audio]`-Fälle (Abschwächung, Panning, Doppler, Warteschlangen,
   Mixer mit Bussen, Schleifen und virtuellen Stimmen, Ströme, Klangsätze, `AudioSystem`) als
   bestanden, dazu die neuen `[script]`-Fälle für Klänge aus C# und Schritte. Unter
   ThreadSanitizer (`linux-clang-tsan`) laufen die `[audio]`-Fälle ohne Meldung.
2. **Spielplatz:** `ngine_sandbox --playground`. Das Log meldet „Audio: … mit 48000 Hz“ und den
   Namen des Geräts. Auf der Ebene steht ein Radio (kleine Kiste), das in Schleife spielt: Beim
   Weggehen wird es leiser, beim Drehen wandert es zwischen links und rechts. Leiser Wind liegt
   überall gleich laut. Ein Summen kreist um die Ebene; wenn es vorbeizieht, sinkt die Tonhöhe
   hörbar (Doppler).
3. **Schritte:** Mit der Figur über Gras, Fels, Erde und Sand laufen, rennen (Shift) und springen:
   Jeder Schritt klingt nach dem Boden, zehn Schritte klingen nicht gleich, Rennen ist lauter.
   Auf der Ebene und auf Kisten klingen sie nach Holz. Im Flugmodus (F4) bleibt die Figur still.
4. **Kein Knacken:** Im Flugmodus schnell über das Terrain fliegen, während das Radio streamt.
   Es darf nicht knacken oder aussetzen.
5. **Editor:** `szenen/spielplatz.json` öffnen, Menü „Ansicht“, „Audio“. Ohne Spielen ist es still.
   Spielen (F5): Radio, Wind und Summen setzen ein. Im Fenster „Audio“ die Busse ändern, z. B.
   „Atmosphäre“ auf 0 (Wind weg) oder „Effekte“ stumm (Radio, Summen und Schritte weg); „Leerläufe
   der Ströme“ und „verworfene Befehle“ bleiben bei 0, die Last bleibt klein. „Reichweiten im
   Viewport“ zeigt um jede Quelle innen `min_distance` (gelb) und außen `max_distance` (blau).
   Stoppen beendet alle Klänge mit kurzer Blende. Das Radio auswählen: Der Inspector zeigt
   „AudioSource“ mit Klang, Bus, Lautstärke, Reichweiten und Kurve. Im Fenster
   „Terrain-Materialien“ hat jedes Material das Feld „Schritte“ für einen Klang oder Klangsatz.
6. **Hot Reload:** Im Editor bei laufendem Spiel `assets/klaenge/welt/summen.wav` durch eine andere WAV-Datei
   ersetzen (Name und `.meta` bleiben): Das Summen beginnt sofort mit dem neuen Klang neu.
7. **Ohne Gerät und stumm:** `ngine_sandbox --playground --no-audio` läuft mit dem Null-Gerät,
   `--mute` mit Gerät, aber stumm. `ngine_sandbox --headless --playground` meldet dieselbe
   „Prüfsumme der Lagen“ wie vor R4.5.
8. **Messung:** Im Release-Build `ngine_sandbox --audio-voices 500` (mit Gerät) bzw. mit
   `--headless` (Null-Gerät). 500 geortete Quellen kreisen zehn Sekunden um den Hörer; das Log
   meldet Median und 99. Perzentil des `AudioSystem` pro Bild, die Last des Mixers und die
   Leerläufe. Die Zahlen gehören ins Iterationsdokument.
9. **Eigene Klänge:** `python3 tools/klaenge/erzeugen.py` erzeugt die Klänge unter
   `assets/klaenge` neu (gleiches Ergebnis, die `.meta`-Dateien bleiben). Eine Datei durch eine
   echte Aufnahme ersetzen (Name und `.meta` behalten), dann gilt sie überall.

## R4.4 testen: C#-Scripting

Voraussetzung ist das .NET-SDK 10 (`dotnet --version`). Ohne SDK läuft die Engine mit der zuletzt
gebauten Assembly aus `assets/.cache/skripte`, sonst ohne Skripte; die Figur steuert dann C++.

1. **Tests:** `ctest` meldet auch die neuen `[script]`-Fälle (Bindings, Skript-Komponenten,
   Eingabe und Physik, Bau im Hintergrund mit Neuladen, Spielskripte) und `[platform]` (externe
   Programme) als bestanden. Der Fall mit dem Bau dauert einige Sekunden.
2. **Spielplatz:** `ngine_sandbox --playground`. Das Log meldet „Skripte in … s gebaut“; die Figur
   läuft wie in R4.3, jetzt gesteuert von `assets/skripte/Spielersteuerung.cs`. Zur Laterne neben
   der Ebene laufen und F drücken (am Gamepad Y bzw. Dreieck): Das Licht geht aus und wieder an und
   flackert leicht.
3. **Hot Reload:** Bei laufendem Spielplatz in `Laterne.cs` die Logzeile in `Update` ändern, z. B.
   `"an"` durch `"leuchtet"` ersetzen, und speichern. Nach rund zwei Sekunden steht im Log
   „Skripte in … s gebaut“, das Spiel lief durchgehend weiter, und F meldet den neuen Text. Ein
   neues öffentliches Feld (z. B. `public int Test = 3;`) erscheint nach dem Speichern im
   Inspector des Editors mit dem Standardwert; geänderte Standardwerte bestehender Felder gelten
   nicht für Laternen, die schon einen Wert haben, denn die Komponente ist die Quelle der Wahrheit.
   Einen Fehler einbauen (z. B. ein Semikolon löschen): Das Log zeigt Datei, Zeile und Fehlercode,
   die alten Skripte laufen weiter.
4. **Editor:** `szenen/spielplatz.json` öffnen, Menü „Ansicht“, „Skripte“: Das Fenster zeigt den
   Zustand des Baus, Fehler mit Datei und Zeile und die geladenen Klassen. Die Laterne auswählen:
   Der Inspector zeigt „Laterne“ mit `An`, `Flackern` (Schieber) und `Reichweite`. Spielen (F5),
   F drücken: Im Inspector springt `An` mit. `Flackern` im Inspector ändern, dann die Datei wie in
   Schritt 3 speichern: Der Wert aus dem Inspector bleibt. Stoppen stellt alles wieder her.
   Ohne zu spielen `An` ausschalten: Das Licht geht sofort aus (`OnValidate`).
   „Komponente hinzufügen“ bietet die Skript-Klassen an wie jede Komponente.
5. **Ohne Skripte:** `ngine_sandbox --playground --no-scripts` steuert die Figur mit dem Rückfall in
   C++; `--headless --playground` mit und ohne `--no-scripts` ergibt dieselbe „Prüfsumme der Lagen“.
6. **Prefabs (Schritt 5):** Im Editor im Spielplatz bei der Laterne das Kind „Pfahl“ löschen und
   an der Laterne die Komponente „Laterne“ entfernen, speichern und die Szene neu öffnen: Pfahl
   und Skript bleiben weg. Zwei Laternen unter eine leere Entity hängen, eine davon im Inspector
   ändern, die Entity auswählen und „Prefab“, „Als Prefab speichern“: Die neue Vorlage enthält
   die Laternen als verschachtelte Instanzen. `prefabs/laterne.prefab` im Editor ändern (z. B.
   über „Änderungen in Vorlage übernehmen“): Auch die Laternen in der neuen Vorlage ziehen nach.
7. **Messung:** Im Release-Build `ngine_sandbox --scripts 10000`. Das Log meldet die Zeit des
   ersten Bildes und den Median und das 99. Perzentil von `Update` für 10 000 Skripte pro Bild. Die
   Zahlen gehören ins Iterationsdokument.

## R4.3 testen: Terrain-Kollision und Spielfigur

1. **Tests:** `ctest` meldet auch die neuen Fälle in `[physics]` (Terrain, Figur, Materialien),
   `[world]` (Materialtabelle) und `[cook]` (Einzeltexturen) als bestanden.
2. **Spielplatz:** `ngine_sandbox --playground` startet auf dem endlosen Terrain vor einer Ebene
   mit Türmen, Rampe und Kugeln, die Maus ist gefangen. W/A/S/D laufen, Maus schaut, Shift rennt,
   Leertaste springt, Strg duckt, V wechselt zwischen Ich- und Schulterperspektive. Die rechte
   Maustaste gräbt dort, wo die Bildmitte das Terrain trifft (bis 6 m), mit Shift trägt sie auf.
   Die linke Maustaste wirft eine Kugel. Am Gamepad: linker Stick laufen, rechter schauen, A bzw.
   Kreuz springen, B bzw. Kreis ducken, Klick auf den rechten Stick wechselt die Kamera, linker
   Trigger gräbt. Hänge hinauf, über Stufen, gegen die Kisten laufen (sie werden geschoben), unter
   einer losen Kiste graben (sie fällt in die Grube), in eine Höhle steigen.
3. **Flugmodus:** F4 schaltet in den Flugmodus aus R3 (rechte Maustaste halten zum Drehen); die
   Figur bleibt stehen. Noch einmal F4 kehrt zur Figur zurück.
4. **Formen sehen:** F3 zeigt die Formen der Chunks als graue Würfel (gelb im Bau), die Kapsel der
   Figur (grün auf dem Boden, orange in der Luft) und die Körper wie in R4.2. Weit laufen: Neue
   Chunks bekommen Formen, bevor die Figur sie erreicht; niemand fällt durch den Boden. Das Log
   meldet alle drei Sekunden „Terrain-Kollision: … Formen …“ und Zustand und Material der Figur.
5. **Materialtabelle:** `assets/terrain/standard.terrain-materials` ändern, z. B. bei „Gras“ die
   Farbe auf Rot oder `friction` auf 0, und speichern. Im Log steht „Terrain-Materialien neu
   geladen“; das Terrain wird sofort rot bzw. Kisten rutschen auf Gras.
6. **Editor:** `szenen/spielplatz.json` öffnen, Spielen (F5), ins Bild klicken: Die Maus ist
   gefangen und steuert die Figur wie in der Sandbox; Esc gibt sie frei, F4 schaltet in den
   Flugmodus. Stoppen stellt die Welt wieder her. Menü „Ansicht“, „Terrain-Materialien“: Material
   wählen, Farbe oder Reibung ändern (gilt sofort), „Hinzufügen“ legt ein neues an, das danach der
   Pinsel „Auftragen“ bzw. „Bemalen“ anbietet; „Speichern“ schreibt die Datei. Beim ersten Laden
   kocht der Editor die Texturen des Terrains in den Cache (`assets/.cache/*.ntex`).
7. **Ohne Fenster:** `ngine_sandbox --headless --playground` lässt die Figur 10 s eine feste Spur
   laufen und unter einer Kiste graben und meldet Formen, Figuren und die „Prüfsumme der Lagen“.
   Zwei Läufe mit demselben Build ergeben dieselbe Summe.
8. **Messung:** Im Release-Build `ngine_sandbox --headless --playground --characters 100 --frames
   600`. Das Log meldet die Zeit der Figuren (Median, 99. Perzentil, pro Figur), die Formen mit
   ihrem Speicher und den Schritt der Physik. Dazu im Spielplatz mit Fenster aus dem Log die Bauzeit
   der Formen („Terrain-Kollision: … ms Bau“). Die Zahlen gehören ins Iterationsdokument.

## R4.2 testen: Physik mit Jolt

1. **Tests:** `ctest` meldet auch `[physics]` als bestanden, unter ThreadSanitizer ebenso.
2. **Spielplatz:** `ngine_sandbox --playground` zeigt einen Boden mit einer Rampe, vier Türmen aus
   Kisten, einem schiefen Turm, der nach dem Start umfällt, und drei Kugeln. Die linke Maustaste
   (am Gamepad X bzw. Quadrat) wirft eine Kugel in Blickrichtung. F3 zeigt die Kollisionsformen:
   grün wach, blau schlafend, grau unbewegt. Eine kleine rote Kugel mit Normale zeigt, was der
   Strahl aus der Bildmitte trifft.
3. **Weit weg vom Ursprung:** `ngine_sandbox --playground --far` baut denselben Spielplatz 10 000 km
   vom Ursprung entfernt. Die Kisten liegen genauso ruhig wie am Ursprung und zittern nicht.
4. **Ohne Fenster:** `ngine_sandbox --headless --playground` rechnet 300 Schritte und meldet am Ende
   eine „Prüfsumme der Lagen“. Zwei Läufe mit demselben Build ergeben dieselbe Summe.
5. **Messung:** Im Release-Build `ngine_sandbox --headless --playground --bodies 2000 --frames 600`.
   Das Log meldet den Schritt der Physik (Median und 99. Perzentil), Abgleich, Rückschrieb und
   `update_transforms()`. Die Zahlen gehören ins Iterationsdokument.
6. **Editor:** Im Menü „Physik“ die „Kollisionsformen“ einschalten. Eine Entity mit `RigidBody` und
   `Collider` anlegen (oder die Szene des Spielplatzes laden), Spielen (F5): Die Körper fallen.
   Stoppen stellt die Welt bitgenau wieder her; zweimal Spielen ergibt dasselbe Bild.

Aktuelle Validation Layers lassen sich auch über vcpkg bauen, wenn die Pakete des Systems zu alt
sind: beim Konfigurieren `-DVCPKG_MANIFEST_FEATURES=validation` angeben und `VK_ADD_LAYER_PATH` auf
`build/<preset>/vcpkg_installed/<triplet>/share/vulkan/explicit_layer.d` setzen (unter Windows auf
`.../bin`). Die CI macht das unter Linux so.

## Häufige Probleme

| Meldung | Ursache und Lösung |
| --- | --- |
| `Could not find toolchain file: /scripts/buildsystems/vcpkg.cmake` | `VCPKG_ROOT` ist nicht gesetzt. Linux: ab- und anmelden; Windows: neues Terminal oder `cmake.configureEnvironment`. Danach das Build-Verzeichnis löschen. |
| `CMAKE_CXX_COMPILER ... clang++-20 not found` | `clang-20` installieren. Anderes Clang (ab 20) über ein eigenes Preset in `CMakeUserPresets.json`. |
| `NGine braucht Clang 20 oder neuer` | Ein zu altes Clang wurde gefunden, etwa das Standard-Clang 18 von Ubuntu. `clang-20` installieren, Build-Verzeichnis löschen. |
| `clang-scan-deps` nicht gefunden | `clang-tools-23` installieren. |
| Fehler in `<expected>` | `libstdc++-14-dev` fehlt. |
| vcpkg: „builtin-baseline … requires a git clone“ | Das vcpkg von Visual Studio wird benutzt. `VCPKG_ROOT` auf `C:\dev\vcpkg` setzen. |
| `Keine GPU erfüllt die Mindestanforderung` | Treiber zu alt oder GPU ohne Vulkan 1.3. Das Log nennt pro GPU, was fehlt. Treiber aktualisieren (Linux: Mesa 24 oder neuer). |
| `Layer VK_LAYER_KHRONOS_validation uses API version 1.3 which is older …` | Nur eine Warnung: Die Validation Layers von Ubuntu 24.04 kennen Vulkan 1.4 noch nicht. Sie prüfen trotzdem. |
| „Vulkan Validation Layers sind nicht installiert“ | Nur eine Warnung. Linux: `vulkan-validationlayers`; Windows: Vulkan SDK. |
| clangd zeigt Fehler bei `import ngine.…` | Einmal bauen, damit die Moduldateien existieren, dann „clangd: Restart language server“. |
| Nach einem Preset- oder Werkzeugwechsel seltsame Fehler | „CMake: Delete Cache and Reconfigure“ oder `build/<preset>` löschen. |
