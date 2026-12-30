# ngine.audio

**Aufgabe:** Audio mit eigenem Mixer (AUD-01, AUD-02, [ADR 0049](../adr/0049-audio-own-mixer-miniaudio.md)):
Klänge und Ströme, Busse mit Lautstärken, 3D-Klang mit Abschwächung, Panorama und Doppler,
Klangsätze und Einmal-Klänge. miniaudio liefert nur Gerät und Dekoder.

**Schnittstelle**

| Partition | Inhalt |
| --- | --- |
| `:components` | `AudioSource` (an einer Entity, auf Wunsch im Raum), `AudioListener` |
| `:system` | `AudioSystem`: gleicht Quellen der Welt mit Stimmen ab, `OneShotParams` für Einmal-Klänge (auch aus C#), `AudioSystemStats` |
| `:engine` | `AudioEngine` mit `AudioOptions` und `DeviceMode`, `PlayParams`, `AudioStats` |
| `:mixer` | `Mixer` (256 Stimmen, 64 hörbar, virtuelle Stimmen, lineares Resampling, Busse, weicher Begrenzer), Befehle und Ereignisse über Warteschlangen |
| `:device` | `AudioDevice` (miniaudio), `NullDevice` (mischt ohne Ausgabe, für Server, Tests und CI) |
| `:decoder`, `:stream` | `decode_sound()`, `StreamDecoder`, `Streamer` (eigener Thread füllt Ströme nach) |
| `:spatial` | `ListenerPose`, `EmitterPose`, `spatialize()` (Abstand in 64 Bit), `equal_power_pan()`, `doppler_pitch()`, `MotionTracker` |
| `:sound` | `Sound`, `SoundSet`, `load_sound_file()`, `register_loaders()` für den Ressourcen-Manager |
| `:queue`, `:types` | `SpscQueue`, `SampleRing`; `AudioBus`, `Rolloff`, `SoundData`, `Voice` (Platz und Generation) |

**Abhängigkeiten:** `math`, `reflect`, `asset`, `world`; privat `filesystem`, `serialize`. miniaudio
nur in den Adaptern.

**Threading:** Drei Threads. Der Hauptthread schickt Befehle; der Mixer läuft im Rückruf des Geräts
und sperrt dort nie, fordert keinen Speicher an und liest nie von der Platte; der `Streamer` füllt
die Ringe der Ströme. Zwischen ihnen liegen Warteschlangen ohne Sperren (ein Schreiber, ein Leser).
`AudioEngine` gehört dem Thread, der sie angelegt hat; der Debug-Build prüft das (`ThreadOwner`,
TD-118).

**Fallstricke**

- Daten einer Stimme gehören dem Hauptthread und müssen leben, bis der Mixer sie als beendet meldet.
- Mehr als 256 Quellen bekommen nicht alle eine Stimme (TD-60); Klänge werden nicht gekocht (TD-56).
- Ohne Gerät (`--headless`, `--no-audio`, CI) mischt das `NullDevice`.

**Tests:** `tests/audio/` (22 Testfälle, `[audio]`, auch unter ThreadSanitizer).

## Im Detail

### Audio

`ngine.audio` mischt selbst und nutzt miniaudio nur für Gerät und Dekodieren
([ADR 0049](../adr/0049-audio-own-mixer-miniaudio.md)). Drei Threads teilen sich die Arbeit; zwischen
ihnen gibt es nur Warteschlangen und Ringpuffer mit einem Schreiber und einem Leser.

```mermaid
flowchart TB
    subgraph main["Hauptthread"]
        sys["AudioSystem<br/>Hörer, Abschwächung, Panning, Doppler"]
        eng["AudioEngine<br/>Stimmen, Busse"]
        res["ResourceManager<br/>Sound, SoundSet"]
        cs["C#: Audio.Play, Footsteps.cs"]
    end
    subgraph streamer["Strom-Thread"]
        dec["StreamDecoder<br/>füllt SampleRing"]
    end
    subgraph device["Thread des Geräts"]
        mix["Mixer<br/>Resampling, Rampen, Busse, Begrenzer"]
    end
    out["miniaudio ma_device<br/>oder NullDevice"]
    cs --> sys
    res --> sys
    sys -->|"Gains, Tonhöhe"| eng
    eng -->|"SpscQueue: Start, Update, Stop, Bus"| mix
    mix -->|"SpscQueue: Finished"| eng
    dec -->|"SampleRing"| mix
    mix --> out
```

- Das `AudioSystem` läuft nach `update_transforms()` und liest die Welt nur; die Prüfsumme der
  Simulation bleibt gleich. Hörer ist die Entity mit `AudioListener` und kleinster Kennung, sonst
  die Kamera der App (`set_fallback_listener()`). Geschwindigkeiten für Doppler kommen aus den
  Lagen zweier Bilder.
- Der Mixer fordert im Rückruf keinen Speicher an, sperrt nicht und liest keine Dateien. Jede
  Änderung von Lautstärke und Tonhöhe läuft als Rampe über einen Block, Start und Stopp blenden
  über mindestens 4 ms. Leerläufe der Ströme, verworfene Befehle und die Last zählt `MixerStats`.
- Ohne Gerät (`--headless`, `--no-audio`, CI, kein Gerät gefunden) mischt das `NullDevice` im
  Takt der Echtzeit; Tests mischen mit `DeviceMode::Manual` blockweise.

## Verlauf

Was bis R6 dazukam, aus der früheren Modultabelle der Architektur (Status: vorhanden, ab R4.5).

- Audio (R4.5, AUD-01, AUD-02): eigener `Mixer` im Thread des Geräts (256 Stimmen, 64 hörbar, virtuelle Stimmen, lineares Resampling, Busse `Master`, `Music`, `Effects`, `Ambient`, `Interface`, Rampen, weicher Begrenzer), Befehle und Meldungen über `SpscQueue` ohne Sperren (`:queue`, `:mixer`); `AudioDevice` mit miniaudio (`miniaudio.cpp`, nur hier und in `miniaudio_impl.cpp` bekannt) oder `NullDevice` im Echtzeit-Takt bzw. blockweise für Tests (`:device`); Dekodieren von WAV, FLAC, MP3 (miniaudio) und Ogg Vorbis (stb_vorbis) (`:decoder`), Ströme ab fünf Sekunden über einen eigenen Thread mit `SampleRing` pro Stimme (`:stream`); Assets `Sound` und `SoundSet` (`.soundset`, zufällige Wahl mit Streuung) mit `register_loaders()` (`:sound`); `AudioEngine` als Fassade mit Stimmen, Bussen und Statistik (`:engine`); Abschwächung, Panning mit gleicher Leistung und Doppler (`:spatial`); Komponenten `AudioSource` und `AudioListener` (`:components`) und `AudioSystem`, das sie pro Bild relativ zum Hörer mischt und Einmal-Klänge spielt (`:system`). `NGINE_WITH_AUDIO=OFF` baut nur das Null-Gerät ([ADR 0049](../adr/0049-audio-own-mixer-miniaudio.md)).
