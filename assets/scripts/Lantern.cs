using System.Collections.Generic;
using NGine;

namespace GameScripts;

// Laterne (R4.4): Die Aktion light (F, am Gamepad Y bzw. Dreieck) schaltet das Punktlicht der
// nächsten Laterne in Reichweite (Reach) der Spielfigur an und aus; an flackert es leicht. Das
// Licht ist die Laterne selbst oder ein Kind mit PointLight (prefabs/lantern.prefab: „Light“).
// Im Netz (R5.5) läuft sie auf dem Server: Sie fragt die Taste jeder Figur in Reichweite ab
// (Input.For), das Licht sehen alle mit dem nächsten Schnappschuss, der Klick kommt als Einmal-Klang.
// Seit R6.3 (TD-67) flackert der Renderer: Das Skript setzt nur PointLight.Flicker und Active, wenn
// sich etwas ändert. Jeder Client rechnet das Flackern aus der Zeit der Welt und der Lage des
// Lichts, so sehen alle dasselbe, ohne dass der Server jedes Bild eine Helligkeit schickt.
// Seit R6.4 liest sie die Tageszeit (TimeOfDay): Mit Automatic geht sie abends an und morgens
// aus; dazwischen schaltet light weiter von Hand.
public class Lantern : Script
{
    public bool On = true;
    [Range(0, 1)] public float Flicker = 0.15f;
    // Abstand zur Spielfigur, ab dem light wirkt, in Metern.
    [Range(0, 20)] public float Reach = 4.0f;
    // Klang beim Schalten (0: still).
    [Asset] public ulong Click;
    // Nach der Uhr schalten (R6.4): an ab Evening, aus ab Morning (Uhrzeit in Stunden).
    public bool Automatic = true;
    [Range(0, 24)] public float Evening = 20.0f;
    [Range(0, 24)] public float Morning = 6.5f;

    // Alle laufenden Laternen, damit ein Druck nur die nächste schaltet.
    private static readonly List<Lantern> running = new();

    private Entity light;
    // Ob nach der Uhr gerade Nacht ist; null ohne Tageszeit in der Welt.
    private bool? night;

    public override void Start()
    {
        running.Add(this);
        light = FindLight(Entity);
        night = Night();
        if (Automatic && night.HasValue)
        {
            On = night.Value;
        }
        Apply(light);
    }

    public override void Update()
    {
        // Nur beim Wechsel von Tag und Nacht, damit die Hand dazwischen gilt.
        bool? now = Night();
        if (Automatic && now.HasValue && now != night)
        {
            Switch(now.Value);
        }
        night = now;
        if (PressedNearby())
        {
            Switch(!On);
        }
    }

    // Im Editor außerhalb des Spiels: Das Licht folgt den Feldern On und Flicker.
    public override void OnValidate()
    {
        Apply(FindLight(Entity));
    }

    public override void Stop()
    {
        running.Remove(this);
    }

    private void Switch(bool on)
    {
        if (on == On)
        {
            return;
        }
        On = on;
        Log.Info($"{Entity.Name}: {(On ? "an" : "aus")}");
        if (Click != 0)
        {
            Audio.Play(Click, Read<Transform>().Position, AudioBus.Effects, 0.8f);
        }
        Apply(light);
    }

    // Nacht nach der ersten Tageszeit der Welt, null ohne.
    private bool? Night()
    {
        foreach (var row in World.Query<TimeOfDay>())
        {
            double hours = row.Item1.Hours;
            return Evening > Morning ? hours >= Evening || hours < Morning
                                    : hours >= Evening && hours < Morning;
        }
        return null;
    }

    private void Apply(Entity target)
    {
        if (!target.Alive || !target.Has<PointLight>())
        {
            return;
        }
        ref PointLight point = ref target.Get<PointLight>();
        point.Active = On;
        point.Flicker = Flicker;
    }

    // Ob eine Spielfigur, für die diese Laterne die nächste in Reichweite ist, light gedrückt hat;
    // so schaltet ein Druck nur eine. Jede Figur mit ihren eigenen Aktionen (TD-66): auf dem Server
    // die ihres Spielers, ohne Netz die allgemeinen.
    private bool PressedNearby()
    {
        DVec3 position = Read<Transform>().Position;
        foreach (var player in World.Query<PlayerInput, Transform>())
        {
            DVec3 at = player.Item2.Position;
            double distance = (at - position).Length;
            if (distance > Reach || !Input.For(player.Entity).Pressed("light"))
            {
                continue;
            }
            bool nearest = true;
            foreach (Lantern other in running)
            {
                if (other != this && other.Entity.Alive &&
                    (at - other.Read<Transform>().Position).Length < distance)
                {
                    nearest = false;
                    break;
                }
            }
            if (nearest)
            {
                return true;
            }
        }
        return false;
    }

    private static Entity FindLight(Entity entity)
    {
        if (entity.Has<PointLight>())
        {
            return entity;
        }
        foreach (Entity child in entity.Children)
        {
            Entity found = FindLight(child);
            if (found != Entity.None)
            {
                return found;
            }
        }
        return Entity.None;
    }
}
