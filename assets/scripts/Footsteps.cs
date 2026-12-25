using System;
using NGine;

namespace GameScripts;

// Schritte der Spielfigur (R4.5): Bei jedem Schritt (OnStep) und beim Landen spielt das Skript den
// Klang des Bodens. Auf dem Terrain kommt er aus der Materialtabelle (footstep_sounds in
// terrain/default.terrain-materials), auf Körpern wie Kisten und der Ebene aus OnBodies.
// Hat die Figur einen Animator (R4.6), setzen die Ereignisse Foot_left und Foot_right der Clips
// die Schritte, und OnStep der Physik schweigt.
// Im Netz (R5.5) läuft das Skript nur auf Clients ([Client]): Jeder Client rechnet die Automaten
// aller Figuren und hört ihre Schritte im Takt ihrer Animation, ohne ein Byte im Netz.
[Client]
public class Footsteps : Script
{
    // Darunter (m/s auf der Ebene) zählen Fußereignisse nicht, z. B. beim Überblenden zum Stehen.
    [Range(0, 3)] public float MinSpeed = 0.5f;
    // Ab diesem Tempo klingt ein Schritt wie Rennen.
    [Range(0, 10)] public float RunSpeed = 5.5f;

    [Range(0, 2)] public float Walk = 0.5f;
    [Range(0, 2)] public float Run = 0.9f;
    // Klang oder Klangsatz für Schritte auf Körpern (Material 0).
    [Asset] public ulong OnBodies;
    // Ab dieser Fallhöhe in Metern klingt das Landen wie zwei Schritte zugleich.
    [Range(0, 5)] public float LandingHeight = 0.6f;

    public override void OnStep(DVec3 position, uint material, bool run)
    {
        if (Entity.GetAnimState().Length > 0)
        {
            return;
        }
        Play(position, material, run ? Run : Walk);
    }

    public override void OnAnimEvent(string name, Entity animator)
    {
        if (!name.StartsWith("Foot", StringComparison.Ordinal) || !Entity.TryRead(out CharacterMotion motion) ||
            motion.Ground == GroundState.Air)
        {
            return;
        }
        Vec3 velocity = motion.Velocity;
        float speed = MathF.Sqrt(velocity.X * velocity.X + velocity.Z * velocity.Z);
        if (speed < MinSpeed)
        {
            return;
        }
        Play(Read<Transform>().Position, motion.GroundMaterial, speed >= RunSpeed ? Run : Walk);
    }

    public override void OnLanded(float height, uint material)
    {
        if (height < LandingHeight)
        {
            return;
        }
        float volume = MathF.Min(Run + height * 0.1f, 1.5f);
        Play(Read<Transform>().Position, material, volume);
    }

    private void Play(DVec3 position, uint material, float volume)
    {
        ulong sound = material != 0 ? Terrains.FootstepSound(material) : OnBodies;
        if (sound != 0)
        {
            Audio.Play(sound, position, AudioBus.Effects, volume);
        }
    }
}
