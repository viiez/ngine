using System;
using System.Collections.Generic;
using NGine;

namespace GameScripts;

// Steuerung der Spielfigur (R4.4; bis R4.3 apply_controls() in apps/common/player.cppm). Blick,
// Kamera und Graben pro Bild in Update, die Bewegung im festen Schritt. Die Bewegung rechnet die
// Physik (CharacterController), die Kamera bleibt in C++ (player_view()) und liest PlayerInput.
// Seit R4.6 setzt das Skript auch die Parameter der Animation, seit R6.8 wirbelt jeder Pinselstrich
// eine Staubwolke auf (eine Entity mit ParticleEmitter, nach DustDuration Sekunden wieder weg; wie
// app::DustPuffs ohne Skript). Im Netz entsteht sie auf dem Server und kommt repliziert zu allen.
public class PlayerController : Script
{
    // Pause zwischen zwei Pinselstrichen beim gehaltenen Graben, in Sekunden.
    [Range(0, 2)] public float DigPause = 0.15f;
    // Staub beim Graben (R6.8): Partikel je Pinselstrich (0: kein Staub) und wie lange die Wolke
    // lebt, in Sekunden.
    [Range(0, 200)] public int Dust = 24;
    [Range(0, 10)] public float DustDuration = 3.0f;
    // Wie schnell Speed der Geschwindigkeit folgt (1/s); höher heißt härter (R4.6).
    [Range(0, 30)] public float Smoothing = 10.0f;

    private float pause;
    private float tempo;
    // Staubwolken mit ihrem Ende (Time.Elapsed).
    private readonly Queue<(Entity cloud, double end)> dust = new();

    public override void Update()
    {
        if (!Entity.Has<PlayerInput>())
        {
            return;
        }
        ref PlayerInput input = ref Get<PlayerInput>();
        Vec2 look = Input.Value("look");
        input.Yaw -= look.X * input.LookSpeed;
        input.Pitch = Math.Clamp(input.Pitch - look.Y * input.LookSpeed, -1.55f, 1.55f);
        if (Input.Pressed("camera"))
        {
            input.View = input.View == CameraView.FirstPerson ? CameraView.Shoulder : CameraView.FirstPerson;
        }
        Get<Transform>().Rotation = Quat.AngleAxis(input.Yaw, Vec3.Up);

        pause = MathF.Max(pause - Time.Delta, 0.0f);
        if (Input.Down("dig") && pause <= 0.0f && Dig(input, add: Input.Down("fast")))
        {
            pause = DigPause;
        }
        while (dust.Count > 0 && dust.Peek().end <= Time.Elapsed)
        {
            Entity cloud = dust.Dequeue().cloud;
            if (cloud.Alive)
            {
                cloud.Destroy();
            }
        }
        Animate();
    }

    public override void Stop()
    {
        foreach (var (cloud, _) in dust)
        {
            if (cloud.Alive)
            {
                cloud.Destroy();
            }
        }
        dust.Clear();
    }

    // Eine Staubwolke am getroffenen Punkt: ein Ausbruch erdfarbener Partikel, kein Dauerstrom.
    private void Puff(DVec3 point)
    {
        if (Dust <= 0)
        {
            return;
        }
        Entity cloud = World.Create("Dust")
            .Set(new Transform { Position = point, Rotation = Quat.Identity, Scale = new Vec3(1, 1, 1) })
            .Set(new ParticleEmitter
            {
                Shape = ParticleShape.Dust,
                Rate = 0.0f,
                Burst = (uint)Dust,
                Lifetime = 1.8f,
                LifetimeSpread = 0.4f,
                Speed = 1.6f,
                SpeedSpread = 0.5f,
                SpreadAngle = 0.9f,
                Radius = 0.25f,
                SizeStart = 0.25f,
                SizeEnd = 0.9f,
                ColorStart = new Vec3(0.42f, 0.34f, 0.25f),
                AlphaStart = 0.7f,
                ColorEnd = new Vec3(0.5f, 0.44f, 0.36f),
                AlphaEnd = 0.0f,
                Gravity = 2.0f,
                Drag = 2.5f,
                Wind = 0.6f,
                Turbulence = 0.3f,
                SoftDistance = 0.3f,
            });
        dust.Enqueue((cloud, Time.Elapsed + DustDuration));
    }

    // Parameter des Automaten (characters/player.animgraph) aus dem Zustand der Physik. Ohne
    // Animator an der Figur oder darunter tut das nichts.
    private void Animate()
    {
        if (!Entity.TryRead(out CharacterMotion motion))
        {
            return;
        }
        Vec3 velocity = motion.Velocity;
        float speed = MathF.Sqrt(velocity.X * velocity.X + velocity.Z * velocity.Z);
        tempo += (speed - tempo) * MathF.Min(Smoothing * Time.Delta, 1.0f);
        bool grounded = motion.Ground != GroundState.Air;
        Entity.SetAnimFloat("Speed", tempo);
        Entity.SetAnimBool("OnGround", grounded);
        Entity.SetAnimBool("Crouched", motion.Crouched);
        if (grounded && Input.Pressed("jump"))
        {
            Entity.SetAnimTrigger("Jump");
        }
    }

    public override void FixedUpdate()
    {
        if (!Entity.Has<PlayerInput>() || !Entity.Has<CharacterMotion>())
        {
            // Den Zustand der Bewegung legt die Physik im ersten Schritt an.
            return;
        }
        Quat facing = Quat.AngleAxis(Read<PlayerInput>().Yaw, Vec3.Up);
        Vec2 stick = Input.Value("move");
        Vec3 move = facing * Vec3.Forward * stick.Y + facing * Vec3.Right * stick.X;
        move.Y = 0.0f;
        if (move.Length > 1.0f)
        {
            move = move.Normalized;
        }
        ref CharacterMotion motion = ref Get<CharacterMotion>();
        motion.Move = move;
        motion.Run = Input.Down("fast");
        motion.Crouch = Input.Down("crouch");
        // Bleibt gesetzt, bis die Physik den Sprung verbraucht.
        motion.Jump = motion.Jump || Input.Pressed("jump");
    }

    // Pinsel aus R3.4 dort, wo der Blick aus dem Auge das Terrain trifft; mit add auftragen.
    private bool Dig(in PlayerInput input, bool add)
    {
        float eye = input.EyeHeight;
        if (Entity.TryRead(out CharacterController controller) && Entity.TryRead(out CharacterMotion motion) &&
            motion.Crouched && controller.Height > 0.0f)
        {
            eye *= controller.CrouchHeight / controller.Height;
        }
        DVec3 origin = Read<Transform>().Position + new Vec3(0.0f, eye, 0.0f);
        Quat view = Quat.AngleAxis(input.Yaw, Vec3.Up) * Quat.AngleAxis(input.Pitch, Vec3.Right);
        RayHit? hit = Physics.Raycast(origin, view * Vec3.Forward, input.DigReach, new QueryFilter { Ignore = Entity });
        if (hit is not RayHit target || !target.Entity.Has<Terrain>())
        {
            return false;
        }
        Terrains.Edit(target.Entity, target.Point, input.DigRadius, add);
        Puff(target.Point);
        return true;
    }
}
