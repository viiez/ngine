using NGine;

namespace GameScripts;

// Taschenlampe der Spielfigur (R6.3): Die Aktion flashlight (T, am Gamepad Steuerkreuz hoch)
// schaltet das Spotlicht im ersten Kind mit SpotLight an und aus (prefabs/player.prefab:
// „Flashlight“ mit Flashlight). Wohin es zeigt, rechnet C++ auf jedem Rechner aus dem Blick der
// Figur (aim_flashlights()). Im Netz läuft das Skript auf dem Server mit den Aktionen des Spielers, dem
// die Figur gehört; SpotLight.Active geht mit dem nächsten Schnappschuss an alle Clients.
public class FlashlightSwitch : Script
{
    // Klang beim Schalten (0: still).
    [Asset] public ulong Click;

    public override void Update()
    {
        if (!Input.Pressed("flashlight"))
        {
            return;
        }
        Entity lamp = FindLamp(Entity);
        if (lamp == Entity.None)
        {
            return;
        }
        ref SpotLight spot = ref lamp.Get<SpotLight>();
        spot.Active = !spot.Active;
        Log.Info($"{Entity.Name}: Taschenlampe {(spot.Active ? "an" : "aus")}");
        if (Click != 0)
        {
            Audio.Play(Click, Read<Transform>().Position, AudioBus.Effects, 0.6f);
        }
    }

    private static Entity FindLamp(Entity entity)
    {
        foreach (Entity child in entity.Children)
        {
            if (child.Has<SpotLight>())
            {
                return child;
            }
        }
        return Entity.None;
    }
}
