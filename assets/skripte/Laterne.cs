using System.Collections.Generic;
using NGine;

namespace Spiel;

// Laterne (R4.4): Die Aktion light (F, am Gamepad Y bzw. Dreieck) schaltet das Punktlicht der
// nächsten Laterne in Reichweite der Spielfigur an und aus; an flackert es leicht. Das Licht ist
// die Laterne selbst oder ein Kind mit PointLight (prefabs/laterne.prefab: „Leuchte“).
// Im Netz (R5.5) läuft sie auf dem Server: Sie fragt die Taste jeder Figur in Reichweite ab
// (Input.For), das Licht sehen alle mit dem nächsten Schnappschuss, der Klick kommt als Einmal-Klang.
// Seit R6.3 (TD-67) flackert der Renderer: Das Skript setzt nur PointLight.Flicker und Active, wenn
// sich etwas ändert. Jeder Client rechnet das Flackern aus der Zeit der Welt und der Lage des
// Lichts, so sehen alle dasselbe, ohne dass der Server jedes Bild eine Helligkeit schickt.
public class Laterne : Script
{
    public bool An = true;
    [Range(0, 1)] public float Flackern = 0.15f;
    // Abstand zur Spielfigur, ab dem light wirkt, in Metern.
    [Range(0, 20)] public float Reichweite = 4.0f;
    // Klang beim Schalten (0: still).
    [Asset] public ulong Klick;

    // Alle laufenden Laternen, damit ein Druck nur die nächste schaltet.
    private static readonly List<Laterne> running = new();

    private Entity light;

    public override void Start()
    {
        running.Add(this);
        light = FindLight(Entity);
        Apply(light);
    }

    public override void Update()
    {
        if (!PressedNearby())
        {
            return;
        }
        An = !An;
        Log.Info($"{Entity.Name}: {(An ? "an" : "aus")}");
        if (Klick != 0)
        {
            Audio.Play(Klick, Read<Transform>().Position, AudioBus.Effects, 0.8f);
        }
        Apply(light);
    }

    // Im Editor außerhalb des Spiels: Das Licht folgt den Feldern An und Flackern.
    public override void OnValidate()
    {
        Apply(FindLight(Entity));
    }

    public override void Stop()
    {
        running.Remove(this);
    }

    private void Apply(Entity target)
    {
        if (!target.Alive || !target.Has<PointLight>())
        {
            return;
        }
        ref PointLight point = ref target.Get<PointLight>();
        point.Active = An;
        point.Flicker = Flackern;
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
            if (distance > Reichweite || !Input.For(player.Entity).Pressed("light"))
            {
                continue;
            }
            bool nearest = true;
            foreach (Laterne other in running)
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
