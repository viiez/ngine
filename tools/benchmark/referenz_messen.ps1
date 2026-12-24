<#
.SYNOPSIS
Misst den Ist-Stand der Engine auf einem Windows-PC mit dem Paket des Benchmarks (R7.2, Schritt 6).

.DESCRIPTION
Liegt im Ordner des Pakets neben ngine_benchmark.exe und läuft ohne weitere Eingaben, knapp
zwei Stunden:

    powershell -ExecutionPolicy Bypass -File .\referenz_messen.ps1

Reihenfolge und Aufwärmen sind fest, damit Messungen von verschiedenen Tagen vergleichbar sind: Kalt
taktet die Karte höher. Alles landet in einem neuen Ordner messung-<Datum> und am Ende in einer
gleichnamigen ZIP-Datei. Ein gescheiterter Schritt hält die übrigen nicht auf; Strg+C beendet die
Messung und packt, was schon da ist.

Nur einzelne Schritte, etwa 1080p Hoch mit warmer Karte:

    powershell -ExecutionPolicy Bypass -File .\referenz_messen.ps1 -Nur "03*,04*"
#>
param(
    # Ordner mit ngine_benchmark.exe und ngine_bench.exe.
    [string]$Paket = $PSScriptRoot,
    # Namen der Schritte, durch Komma getrennt, * steht für beliebigen Text.
    [string]$Nur = '*'
)

$ErrorActionPreference = 'Stop'

$benchmark = Join-Path $Paket 'ngine_benchmark.exe'
$mikro = Join-Path $Paket 'ngine_bench.exe'
foreach ($datei in $benchmark, $mikro) {
    if (-not (Test-Path $datei)) {
        Write-Host "$datei fehlt. Das Skript gehört in den entpackten Ordner ngine-benchmark-windows."
        exit 2
    }
}

# Name (auch der Dateien), Programm, Schalter, geschätzte Minuten und was der Schritt misst.
$schritte = @(
    @{ Name = '01-server'; Exe = $benchmark; Minuten = 4; Text = 'Server mit 16, 32 und 64 Spielern (ohne Fenster)'
        Schalter = '--server alle' },
    @{ Name = '02-mikro'; Exe = $mikro; Minuten = 2; Text = 'Einzelne Funktionen der CPU (ohne Fenster)'
        Schalter = '' },
    @{ Name = '03-vorheizen'; Exe = $benchmark; Minuten = 3; Text = 'Karte vorheizen, zählt nicht'
        Schalter = '--scenes nacht --warmup 120 --runs 1' },
    @{ Name = '04-1080p-hoch-a'; Exe = $benchmark; Minuten = 8; Text = '1080p Hoch, erster Durchgang'
        Schalter = '--preset "1080p Hoch" --warmup 20' },
    @{ Name = '05-1080p-hoch-b'; Exe = $benchmark; Minuten = 8; Text = '1080p Hoch, zweiter Durchgang'
        Schalter = '--preset "1080p Hoch" --warmup 20' },
    @{ Name = '06-1080p-hoch-detail'; Exe = $benchmark; Minuten = 8; Text = '1080p Hoch mit Zeiten je Teil'
        Schalter = '--preset "1080p Hoch" --warmup 20 --detail' },
    @{ Name = '07-1080p-mittel'; Exe = $benchmark; Minuten = 4; Text = '1080p Mittel'
        Schalter = '--preset "1080p Hoch" --quality mittel --warmup 20 --runs 2 --detail' },
    @{ Name = '08-1080p-ohne-raytracing'; Exe = $benchmark; Minuten = 5; Text = '1080p Hoch ohne Raytracing'
        Schalter = '--preset "1080p Hoch" --no-raytracing --warmup 20 --runs 2 --detail' },
    @{ Name = '09-720p-niedrig'; Exe = $benchmark; Minuten = 4; Text = '720p Niedrig'
        Schalter = '--preset "720p Niedrig" --warmup 20 --detail' },
    @{ Name = '10-1440p-ultra'; Exe = $benchmark; Minuten = 10; Text = '1440p Ultra'
        Schalter = '--preset "1440p Ultra" --warmup 20 --runs 2 --detail' },
    @{ Name = '11-4k-hochskaliert'; Exe = $benchmark; Minuten = 8; Text = '4K Hochskaliert'
        Schalter = '--preset "4K Hochskaliert" --warmup 20 --runs 2 --detail' },
    @{ Name = '12-8k-hochskaliert'; Exe = $benchmark; Minuten = 9; Text = '8K Hochskaliert'
        Schalter = '--preset "8K Hochskaliert" --warmup 20 --runs 1 --detail' },
    @{ Name = '13-stress'; Exe = $benchmark; Minuten = 15; Text = 'Alle Stresstests'
        Schalter = '--stress alle --warmup 20' },
    @{ Name = '14-flug'; Exe = $benchmark; Minuten = 8; Text = 'Schneller Flug, zehnmal, für seltene Ruckler'
        Schalter = '--stress flug --warmup 20 --runs 10 --detail' },
    @{ Name = '15-echtzeit'; Exe = $benchmark; Minuten = 6; Text = 'Tal in Echtzeit, fünfmal, für seltene Ruckler'
        Schalter = '--scenes tal --realtime --warmup 20 --runs 5 --detail' },
    @{ Name = '16-1080p-ultra'; Exe = $benchmark; Minuten = 8; Text = '1080p Ultra'
        Schalter = '--preset "1080p Hoch" --quality ultra --warmup 20 --runs 2 --detail' },
    @{ Name = '17-1440p-hoch-hochskaliert'; Exe = $benchmark; Minuten = 6; Text = '1440p Hoch, hochskaliert'
        Schalter = '--preset "1440p Ultra" --quality hoch --scene-scale 0.67 --warmup 20 --runs 2 --detail' }
)
$schritte = @($schritte | Where-Object {
        $name = $_.Name
        $Nur -split ',' | Where-Object { $name -like $_.Trim() }
    })
if ($schritte.Count -eq 0) {
    Write-Host "Kein Schritt passt zu -Nur `"$Nur`"."
    exit 2
}

# Startet ein Programm im Ordner des Pakets, wartet und liefert die Rückgabe. Ausgaben landen in
# <Name>.log und <Name>.err.log.
function Invoke-Schritt([string]$Exe, [string]$Schalter, [string]$Name) {
    $prozess = Start-Process -FilePath $Exe -ArgumentList $Schalter -WorkingDirectory $Paket `
        -NoNewWindow -Wait -PassThru `
        -RedirectStandardOutput (Join-Path $ordner "$Name.log") `
        -RedirectStandardError (Join-Path $ordner "$Name.err.log")
    return $prozess.ExitCode
}

$kurz = 'messung-' + (Get-Date -Format 'yyyy-MM-dd_HH-mm')
$ordner = Join-Path $Paket $kurz
New-Item -ItemType Directory -Path $ordner | Out-Null

# Aus dem Internet geladene Programme fragen sonst bei jedem Start nach.
try {
    Get-ChildItem -Path $Paket -File | Unblock-File
} catch {
    Write-Host 'Fragt Windows vor dem Start nach, bitte erlauben.'
}

Write-Host 'Kurze Probe, ob alles startet ...'
$probe = Invoke-Schritt $benchmark ('--scenes tal --runs 1 --warmup 1 --step 1 --settle 5 ' +
    "--out `"$kurz/00-probe.json`"") '00-probe'
if ($probe -ne 0) {
    Write-Host "Die Probe ist gescheitert (Rückgabe $probe). Bitte den Ordner $kurz schicken."
    exit 2
}

# Bildschirm und PC wach halten, solange das Skript läuft (ES_CONTINUOUS, ES_SYSTEM_REQUIRED,
# ES_DISPLAY_REQUIRED). Danach gilt wieder die Einstellung von Windows.
try {
    Add-Type -Namespace NGine -Name Wach -MemberDefinition `
        '[DllImport("kernel32.dll")] public static extern uint SetThreadExecutionState(uint flags);'
    [void][NGine.Wach]::SetThreadExecutionState([uint32]2147483651)
} catch {
    Write-Host 'Der PC lässt sich nicht wach halten: Bitte den Ruhezustand für zwei Stunden abschalten.'
}

# Takt, Temperatur und Speicher der Karte, einmal je Sekunde.
$smi = $null
if (Get-Command nvidia-smi -ErrorAction SilentlyContinue) {
    $smi = Start-Process -FilePath nvidia-smi -NoNewWindow -PassThru -ArgumentList `
        ('--query-gpu=timestamp,pstate,clocks.gr,clocks.mem,temperature.gpu,power.draw,' +
            'utilization.gpu,memory.used --format=csv -l 1') `
        -RedirectStandardOutput (Join-Path $ordner 'gpu.csv') `
        -RedirectStandardError (Join-Path $ordner 'gpu.err.log')
}

$minuten = ($schritte | ForEach-Object { $_.Minuten } | Measure-Object -Sum).Sum
Write-Host "Messung läuft, rund $minuten Minuten. Bitte den PC so lange nicht benutzen."
$zeiten = Join-Path $ordner 'schritte.csv'
'schritt;beginn;ende;rueckgabe' | Out-File -FilePath $zeiten -Encoding ascii
$gescheitert = @()
try {
    $nummer = 0
    foreach ($schritt in $schritte) {
        $nummer++
        $name = $schritt.Name
        Write-Host ("[{0}/{1}] {2}, etwa {3} Minuten" -f $nummer, $schritte.Count, $schritt.Text,
            $schritt.Minuten)
        $ausgabe = '--markdown "{0}/{1}.md"' -f $kurz, $name
        if ($schritt.Exe -eq $mikro) {
            $ausgabe += ' --json "{0}/{1}.json"' -f $kurz, $name
        } else {
            $ausgabe += ' --out "{0}/{1}.json"' -f $kurz, $name
        }
        $beginn = Get-Date -Format 'yyyy-MM-dd HH:mm:ss'
        $code = Invoke-Schritt $schritt.Exe ("$($schritt.Schalter) $ausgabe".Trim()) $name
        $ende = Get-Date -Format 'yyyy-MM-dd HH:mm:ss'
        "$name;$beginn;$ende;$code" | Out-File -FilePath $zeiten -Encoding ascii -Append
        if ($code -ne 0) {
            $gescheitert += $name
            Write-Host "    gescheitert (Rückgabe $code), weiter mit dem nächsten Schritt"
        }
    }
} finally {
    if ($smi -and -not $smi.HasExited) {
        Stop-Process -Id $smi.Id
        $smi.WaitForExit()
    }
    try {
        Compress-Archive -Path $ordner -DestinationPath "$ordner.zip"
        Write-Host "Ergebnisse: $ordner.zip"
    } catch {
        Write-Host "Das Packen ist gescheitert ($_). Bitte den Ordner $ordner selbst packen."
    }
}
if ($gescheitert.Count -gt 0) {
    Write-Host "Gescheitert: $($gescheitert -join ', '). Bitte die ZIP-Datei trotzdem schicken."
    exit 1
}
Write-Host 'Fertig, alles gemessen.'
