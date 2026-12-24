<#
.SYNOPSIS
Misst den Ist-Stand der Engine auf einem Windows-PC mit dem Paket des Benchmarks (R7.2, Schritt 6).

.DESCRIPTION
Liegt im Ordner des Pakets neben ngine_benchmark.exe und läuft ohne weitere Eingaben, knapp
zwei Stunden:

    powershell -ExecutionPolicy Bypass -File .\measure_reference.ps1

Reihenfolge und Aufwärmen sind fest, damit Messungen von verschiedenen Tagen vergleichbar sind: Kalt
taktet die Karte höher. Alles landet in einem neuen Ordner measurement-<Datum> und am Ende in einer
gleichnamigen ZIP-Datei. Ein gescheiterter Schritt hält die übrigen nicht auf; Strg+C beendet die
Messung und packt, was schon da ist.

Nur einzelne Schritte, etwa 1080p Hoch mit warmer Karte:

    powershell -ExecutionPolicy Bypass -File .\measure_reference.ps1 -Only "03*,04*"
#>
param(
    # Ordner mit ngine_benchmark.exe und ngine_bench.exe.
    [string]$Package = $PSScriptRoot,
    # Namen der Schritte, durch Komma getrennt, * steht für beliebigen Text.
    [string]$Only = '*'
)

$ErrorActionPreference = 'Stop'

$benchmark = Join-Path $Package 'ngine_benchmark.exe'
$micro = Join-Path $Package 'ngine_bench.exe'
foreach ($file in $benchmark, $micro) {
    if (-not (Test-Path $file)) {
        Write-Host "$file fehlt. Das Skript gehört in den entpackten Ordner ngine-benchmark-windows."
        exit 2
    }
}

# Name (auch der Dateien), Programm, Schalter, geschätzte Minuten und was der Schritt misst.
$steps = @(
    @{ Name = '01-server'; Exe = $benchmark; Minutes = 4; Text = 'Server mit 16, 32 und 64 Spielern (ohne Fenster)'
        Arguments = '--server alle' },
    @{ Name = '02-micro'; Exe = $micro; Minutes = 2; Text = 'Einzelne Funktionen der CPU (ohne Fenster)'
        Arguments = '' },
    @{ Name = '03-preheat'; Exe = $benchmark; Minutes = 3; Text = 'Karte vorheizen, zählt nicht'
        Arguments = '--scenes nacht --warmup 120 --runs 1' },
    @{ Name = '04-1080p-high-a'; Exe = $benchmark; Minutes = 8; Text = '1080p Hoch, erster Durchgang'
        Arguments = '--preset "1080p Hoch" --warmup 20' },
    @{ Name = '05-1080p-high-b'; Exe = $benchmark; Minutes = 8; Text = '1080p Hoch, zweiter Durchgang'
        Arguments = '--preset "1080p Hoch" --warmup 20' },
    @{ Name = '06-1080p-high-detail'; Exe = $benchmark; Minutes = 8; Text = '1080p Hoch mit Zeiten je Teil'
        Arguments = '--preset "1080p Hoch" --warmup 20 --detail' },
    @{ Name = '07-1080p-medium'; Exe = $benchmark; Minutes = 4; Text = '1080p Mittel'
        Arguments = '--preset "1080p Hoch" --quality mittel --warmup 20 --runs 2 --detail' },
    @{ Name = '08-1080p-no-raytracing'; Exe = $benchmark; Minutes = 5; Text = '1080p Hoch ohne Raytracing'
        Arguments = '--preset "1080p Hoch" --no-raytracing --warmup 20 --runs 2 --detail' },
    @{ Name = '09-720p-low'; Exe = $benchmark; Minutes = 4; Text = '720p Niedrig'
        Arguments = '--preset "720p Niedrig" --warmup 20 --detail' },
    @{ Name = '10-1440p-ultra'; Exe = $benchmark; Minutes = 10; Text = '1440p Ultra'
        Arguments = '--preset "1440p Ultra" --warmup 20 --runs 2 --detail' },
    @{ Name = '11-4k-upscaled'; Exe = $benchmark; Minutes = 8; Text = '4K Hochskaliert'
        Arguments = '--preset "4K Hochskaliert" --warmup 20 --runs 2 --detail' },
    @{ Name = '12-8k-upscaled'; Exe = $benchmark; Minutes = 9; Text = '8K Hochskaliert'
        Arguments = '--preset "8K Hochskaliert" --warmup 20 --runs 1 --detail' },
    @{ Name = '13-stress'; Exe = $benchmark; Minutes = 15; Text = 'Alle Stresstests'
        Arguments = '--stress alle --warmup 20' },
    @{ Name = '14-flight'; Exe = $benchmark; Minutes = 8; Text = 'Schneller Flug, zehnmal, für seltene Ruckler'
        Arguments = '--stress flug --warmup 20 --runs 10 --detail' },
    @{ Name = '15-realtime'; Exe = $benchmark; Minutes = 6; Text = 'Tal in Echtzeit, fünfmal, für seltene Ruckler'
        Arguments = '--scenes tal --realtime --warmup 20 --runs 5 --detail' },
    @{ Name = '16-1080p-ultra'; Exe = $benchmark; Minutes = 8; Text = '1080p Ultra'
        Arguments = '--preset "1080p Hoch" --quality ultra --warmup 20 --runs 2 --detail' },
    @{ Name = '17-1440p-high-upscaled'; Exe = $benchmark; Minutes = 6; Text = '1440p Hoch, hochskaliert'
        Arguments = '--preset "1440p Ultra" --quality hoch --scene-scale 0.67 --warmup 20 --runs 2 --detail' }
)
$steps = @($steps | Where-Object {
        $name = $_.Name
        $Only -split ',' | Where-Object { $name -like $_.Trim() }
    })
if ($steps.Count -eq 0) {
    Write-Host "Kein Schritt passt zu -Only `"$Only`"."
    exit 2
}

# Startet ein Programm im Ordner des Pakets, wartet und liefert die Rückgabe. Ausgaben landen in
# <Name>.log und <Name>.err.log.
function Invoke-Step([string]$Exe, [string]$Arguments, [string]$Name) {
    $process = Start-Process -FilePath $Exe -ArgumentList $Arguments -WorkingDirectory $Package `
        -NoNewWindow -Wait -PassThru `
        -RedirectStandardOutput (Join-Path $folder "$Name.log") `
        -RedirectStandardError (Join-Path $folder "$Name.err.log")
    return $process.ExitCode
}

$label = 'measurement-' + (Get-Date -Format 'yyyy-MM-dd_HH-mm')
$folder = Join-Path $Package $label
New-Item -ItemType Directory -Path $folder | Out-Null

# Aus dem Internet geladene Programme fragen sonst bei jedem Start nach.
try {
    Get-ChildItem -Path $Package -File | Unblock-File
} catch {
    Write-Host 'Fragt Windows vor dem Start nach, bitte erlauben.'
}

Write-Host 'Kurze Probe, ob alles startet ...'
$probe = Invoke-Step $benchmark ('--scenes tal --runs 1 --warmup 1 --step 1 --settle 5 ' +
    "--out `"$label/00-probe.json`"") '00-probe'
if ($probe -ne 0) {
    Write-Host "Die Probe ist gescheitert (Rückgabe $probe). Bitte den Ordner $label schicken."
    exit 2
}

# Bildschirm und PC wach halten, solange das Skript läuft (ES_CONTINUOUS, ES_SYSTEM_REQUIRED,
# ES_DISPLAY_REQUIRED). Danach gilt wieder die Einstellung von Windows.
try {
    Add-Type -Namespace NGine -Name Awake -MemberDefinition `
        '[DllImport("kernel32.dll")] public static extern uint SetThreadExecutionState(uint flags);'
    [void][NGine.Awake]::SetThreadExecutionState([uint32]2147483651)
} catch {
    Write-Host 'Der PC lässt sich nicht wach halten: Bitte den Ruhezustand für zwei Stunden abschalten.'
}

# Takt, Temperatur und Speicher der Karte, einmal je Sekunde.
$smi = $null
if (Get-Command nvidia-smi -ErrorAction SilentlyContinue) {
    $smi = Start-Process -FilePath nvidia-smi -NoNewWindow -PassThru -ArgumentList `
        ('--query-gpu=timestamp,pstate,clocks.gr,clocks.mem,temperature.gpu,power.draw,' +
            'utilization.gpu,memory.used --format=csv -l 1') `
        -RedirectStandardOutput (Join-Path $folder 'gpu.csv') `
        -RedirectStandardError (Join-Path $folder 'gpu.err.log')
}

$minutes = ($steps | ForEach-Object { $_.Minutes } | Measure-Object -Sum).Sum
Write-Host "Messung läuft, rund $minutes Minuten. Bitte den PC so lange nicht benutzen."
$times = Join-Path $folder 'steps.csv'
'step;begin;end;exit_code' | Out-File -FilePath $times -Encoding ascii
$failed = @()
try {
    $number = 0
    foreach ($step in $steps) {
        $number++
        $name = $step.Name
        Write-Host ("[{0}/{1}] {2}, etwa {3} Minuten" -f $number, $steps.Count, $step.Text,
            $step.Minutes)
        $output = '--markdown "{0}/{1}.md"' -f $label, $name
        if ($step.Exe -eq $micro) {
            $output += ' --json "{0}/{1}.json"' -f $label, $name
        } else {
            $output += ' --out "{0}/{1}.json"' -f $label, $name
        }
        $begin = Get-Date -Format 'yyyy-MM-dd HH:mm:ss'
        $code = Invoke-Step $step.Exe ("$($step.Arguments) $output".Trim()) $name
        $end = Get-Date -Format 'yyyy-MM-dd HH:mm:ss'
        "$name;$begin;$end;$code" | Out-File -FilePath $times -Encoding ascii -Append
        if ($code -ne 0) {
            $failed += $name
            Write-Host "    gescheitert (Rückgabe $code), weiter mit dem nächsten Schritt"
        }
    }
} finally {
    if ($smi -and -not $smi.HasExited) {
        Stop-Process -Id $smi.Id
        $smi.WaitForExit()
    }
    try {
        Compress-Archive -Path $folder -DestinationPath "$folder.zip"
        Write-Host "Ergebnisse: $folder.zip"
    } catch {
        Write-Host "Das Packen ist gescheitert ($_). Bitte den Ordner $folder selbst packen."
    }
}
if ($failed.Count -gt 0) {
    Write-Host "Gescheitert: $($failed -join ', '). Bitte die ZIP-Datei trotzdem schicken."
    exit 1
}
Write-Host 'Fertig, alles gemessen.'
