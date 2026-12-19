using System;
using System.Collections.Generic;
using NGine;

namespace Spiel;

// Gefahr (R6.8, REND-24): Je näher eine Spielfigur dieser Entity kommt, desto unschärfer und
// körniger wird das Bild aller Kameras, die Ränder dunkeln ab und die Farben laufen auseinander
// (PostProcess: Tiefenschärfe, Filmkorn, Vignette, chromatische Aberration). Ab Radius beginnt
// die Gefahr, innerhalb von Kern wirkt sie voll; das Bild folgt mit Tempo. Mehrere Zonen: Die
// stärkste zählt. Was die Kamera ohne Gefahr hatte, merkt sich das Skript und stellt es beim
// Stoppen wieder her.
// Kameras sind nicht repliziert: Läuft das Skript im Netz auf dem Server, sehen Clients davon
// nichts (TD-97).
public class Gefahr : Script
{
    [Range(0, 50)] public float Radius = 8.0f;
    [Range(0, 20)] public float Kern = 2.0f;
    // Wie schnell das Bild der Gefahr folgt (1/s).
    [Range(0, 20)] public float Tempo = 1.5f;
    // Stärken bei voller Gefahr: Radius der Unschärfe (Anteil der Bildhöhe), scharf nur bis
    // Schärfe Meter, Korn, Vignette und Aberration (0 bis 1).
    [Range(0, 0.05)] public float Unschaerfe = 0.012f;
    [Range(0.1, 20)] public float Schaerfe = 1.5f;
    [Range(0, 1)] public float Korn = 0.6f;
    [Range(0, 1)] public float Vignette = 0.75f;
    [Range(0, 1)] public float Aberration = 0.7f;

    // Alle laufenden Zonen; die erste setzt die Kameras für alle.
    private static readonly List<Gefahr> running = new();
    // PostProcess jeder Kamera ohne Gefahr.
    private static readonly Dictionary<ulong, PostProcess> calm = new();

    private float level;

    // Stärke dieser Zone (0 bis 1), geglättet.
    public float Level => level;

    public override void Start()
    {
        running.Add(this);
    }

    public override void Stop()
    {
        running.Remove(this);
        if (running.Count == 0)
        {
            Restore();
        }
    }

    public override void Update()
    {
        float target = Threat();
        level += (target - level) * MathF.Min(Tempo * Time.Delta, 1.0f);
        if (running.Count == 0 || running[0] != this)
        {
            return;
        }
        Gefahr strongest = this;
        foreach (Gefahr zone in running)
        {
            if (zone.level > strongest.level)
            {
                strongest = zone;
            }
        }
        strongest.Apply();
    }

    // 1 im Kern, 0 ab Radius, dazwischen weich; die nächste Spielfigur zählt.
    private float Threat()
    {
        DVec3 position = Read<Transform>().Position;
        double nearest = double.MaxValue;
        foreach (var player in World.Query<PlayerInput, Transform>())
        {
            nearest = Math.Min(nearest, (player.Item2.Position - position).Length);
        }
        if (nearest == double.MaxValue || Radius <= Kern)
        {
            return 0.0f;
        }
        float t = Math.Clamp((float)((Radius - nearest) / (Radius - Kern)), 0.0f, 1.0f);
        return t * t * (3.0f - 2.0f * t);
    }

    private void Apply()
    {
        float t = level;
        foreach (var row in World.Query<Camera, PostProcess>())
        {
            ulong id = row.Entity.Id;
            if (!calm.TryGetValue(id, out PostProcess baseline))
            {
                baseline = row.Item2;
                calm[id] = baseline;
            }
            ref PostProcess post = ref row.Item2;
            post.DofBlur = baseline.DofBlur + t * Unschaerfe;
            post.FocusDistance = t > 0.0f ? Schaerfe : baseline.FocusDistance;
            post.FocusRange = t > 0.0f ? Schaerfe * 0.5f : baseline.FocusRange;
            post.FilmGrain = MathF.Max(baseline.FilmGrain, t * Korn);
            post.Vignette = MathF.Max(baseline.Vignette, t * Vignette);
            post.ChromaticAberration = MathF.Max(baseline.ChromaticAberration, t * Aberration);
        }
    }

    private static void Restore()
    {
        // Beim Entladen ist keine Welt mehr gebunden, keine Kamera lebt: nichts wiederherzustellen.
        bool any = false;
        foreach (ulong id in calm.Keys)
        {
            any |= new Entity(id).Alive;
        }
        if (any)
        {
            foreach (var row in World.Query<Camera, PostProcess>())
            {
                if (calm.TryGetValue(row.Entity.Id, out PostProcess baseline))
                {
                    row.Item2 = baseline;
                }
            }
        }
        calm.Clear();
    }
}
