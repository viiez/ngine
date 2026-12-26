using System.Globalization;
using NGine;

namespace Tests.Scripts;

// Meldet sich beim Start über das Log der Engine.
public class Greeter : IScript
{
    public void Start() => Log.Info("Hello from C#");
    public void Stop() => Log.Info("Goodbye from C#");
}

// Hebt jede Position pro Sekunde um eine Einheit an und verschiebt sie um ihren Index nach x.
public class Mover : IScript
{
    public void Update(in Frame frame)
    {
        var positions = frame.Positions;
        for (int i = 0; i < positions.Length; ++i)
        {
            positions[i].X += i;
            positions[i].Y += frame.DeltaTime;
        }
    }
}

// Abstrakte Klassen sind keine Skripte.
public abstract class NotAScript : IScript
{
}

// Prüft die Welt-API aus C# (R4.4); C++ ruft die Methoden über ScriptRuntime::invoke auf.
public static class WorldTests
{
    // Verschiebt jede Entity mit Transform um 1 m nach x und zählt sie in Name der Entity "Counters".
    public static void MoveAll()
    {
        int count = 0;
        foreach (var row in World.Query<Transform>())
        {
            row.Item1.Position.X += 1.0;
            ++count;
        }
        Log.Info($"WorldTests: moved {count} entities");
    }

    // Liest und schreibt über Entity, legt eine neue Entity mit Komponenten an.
    public static void EditOne()
    {
        Entity first = World.Find("First");
        if (!first.Alive)
        {
            throw new System.InvalidOperationException("First is missing");
        }
        ref Transform transform = ref first.Get<Transform>();
        transform.Scale = new Vec3(2, 2, 2);
        if (first.Has<RigidBody>())
        {
            throw new System.InvalidOperationException("First must not have a RigidBody");
        }
        first.Set(new RigidBody { Mass = 5.0f });
        Log.Info($"WorldTests: name {first.Name}, position {first.Read<Transform>().Position}");

        Entity created = World.Create("FromCSharp");
        created.Set(new Transform { Position = new DVec3(7, 8, 9), Rotation = Quat.Identity, Scale = new Vec3(1, 1, 1) });
        created.Parent = first;
        if (created.Alive)
        {
            throw new System.InvalidOperationException("New entities only live after the scripts");
        }
    }

    // Abfrage über zwei Komponenten und Entfernen über den Befehlspuffer.
    public static void RemoveBodies()
    {
        foreach (var row in World.Query<Transform, RigidBody>())
        {
            row.Item2.Mass += 1.0f;
            row.Entity.Remove<RigidBody>();
        }
    }

    public static void Throws() => throw new System.InvalidOperationException("On purpose");

    // Nach dem await läuft der Rest in einem Thread des .NET-Pools.
    public static async void MoveAfterAwait()
    {
        await System.Threading.Tasks.Task.Delay(1);
        Log.Info("WorldTests: continued after await");
        World.Find("First").Get<Transform>().Position.X = 100.0;
    }

    // Jeder Weg zur Engine muss aus einem fremden Thread werfen, der Log nicht.
    public static void UseEngineFromTask()
    {
        Entity first = World.Find("First");
        System.Action[] uses =
        [
            () => first.Get<Transform>().Position.X = 100.0,
            () => first.Destroy(),
            () => World.Create("FromTask"),
            () => World.Query<Transform>().GetEnumerator().MoveNext(),
            () => Input.Pressed("jump"),
            () => Physics.Raycast(default, new Vec3(0, -1, 0), 1.0f),
        ];
        int refused = 0;
        System.Threading.Tasks.Task.Run(() =>
        {
            foreach (System.Action use in uses)
            {
                try
                {
                    use();
                }
                catch (System.InvalidOperationException)
                {
                    ++refused;
                }
            }
        }).Wait();
        Log.Info($"WorldTests: refused {refused} of {uses.Length} uses from a task");
    }
}

// Skript-Komponente (R4.4): bewegt ihre Entity und zählt ihre Aufrufe in einem öffentlichen Feld.
public class Spinner : Script
{
    [Range(0, 10)] public float Speed = 2.0f;
    public string Label = "Spinner";
    [Color] public Vec3 Tint = new(1, 0.5f, 0);
    public int Calls;
    public MotionType Motion = MotionType.Kinematic;
    private int privateState = 7;

    public override void Start()
    {
        Calls += 100;
        privateState = 0;
    }

    public override void FixedUpdate()
    {
        Calls += 1;
        ref Transform transform = ref Get<Transform>();
        transform.Position.X += Speed * Time.Delta;
    }

    public override void Update() => Calls += 1000;

    public override void Stop() => Log.Info($"Spinner {Label} stops after {Calls} calls ({privateState})");
}

// Legt beim Start Entities an (über den Befehlspuffer).
public class Spawner : Script
{
    public int Count = 2;

    public override void Start()
    {
        for (int i = 0; i < Count; ++i)
        {
            World.Create("Spawned").Set(new Transform());
        }
    }

    // Außerhalb des Spiels: zeigt Count in der Breite der eigenen Lage.
    public override void OnValidate()
    {
        if (Entity.Has<Transform>())
        {
            Get<Transform>().Scale.X = Count;
        }
    }
}

// Eingabe und Physik aus C# (Aufruf über ScriptRuntime::invoke).
public static class GameTests
{
    public static void CheckInput()
    {
        if (!Input.Down("jump") || !Input.Pressed("jump") || Input.Down("Does not exist"))
        {
            throw new System.InvalidOperationException("Jump is missing");
        }
        Log.Info(string.Create(CultureInfo.InvariantCulture, $"GameTests: move {Input.Value("move").X}"));
    }

    public static void CheckPhysics()
    {
        RayHit? hit = Physics.Raycast(new DVec3(0, 1, 0), new Vec3(0, 0, -1), 100.0f);
        if (hit is not RayHit h)
        {
            throw new System.InvalidOperationException("No hit");
        }
        RayHit? none = Physics.Raycast(new DVec3(0, 1, 0), new Vec3(0, 0, -1), 100.0f,
                                       new QueryFilter { Ignore = h.Entity });
        RayHit? cast = Physics.ShapeCast(QueryShape.Sphere(0.5f), new DVec3(0, 1, 0), Quat.Identity,
                                         new Vec3(0, 0, -1), 100.0f);
        Entity[] touched = Physics.Overlap(QueryShape.Box(new Vec3(1, 1, 1)), new DVec3(0, 1, -5), Quat.Identity);
        Log.Info(string.Create(CultureInfo.InvariantCulture,
            $"GameTests: hit {h.Entity.Name} at {h.Distance:F2}, without {none.HasValue}, sphere {cast?.Distance:F2}, overlap {touched.Length}"));
    }

    // Klang 4242 geortet und ohne Ortung, Effekte leiser, Schritte auf Material 1 (R4.5).
    public static void CheckAudio()
    {
        bool spatial = Audio.Play(4242UL, new DVec3(3, 0, 0));
        bool flat = Audio.Play(4242UL, AudioBus.Music, 0.5f);
        Audio.SetBusVolume(AudioBus.Effects, 0.25f);
        Log.Info(string.Create(CultureInfo.InvariantCulture,
            $"GameTests: sound {spatial} {flat}, effects {Audio.GetBusVolume(AudioBus.Effects):F2}, footsteps {Terrains.FootstepSound(1)}"));
    }
}

// Zählt Berührungen und Auslöser seiner Entity.
public class Bumper : Script
{
    public int Touches;
    public int Triggers;
    public float LastNormalY;

    public override void OnContactBegan(Contact contact)
    {
        Touches += 1;
        LastNormalY = contact.Normal.Y;
    }

    public override void OnTriggerEntered(Entity other) => Triggers += 1;
}

// Steuert den Animator seines Kindes (R4.6): setzt Tempo, liest den Zustand und zählt Fußereignisse.
public class Walker : Script
{
    public float DesiredSpeed = 2.0f;
    public int Events;
    public int Walking;
    public int Unknown;

    public override void Update()
    {
        Entity.SetAnimFloat("Speed", DesiredSpeed);
        Unknown = Entity.SetAnimFloat("Does not exist", 1.0f) ? 1 : 0;
        Walking = Entity.GetAnimState() == "Walk" ? 1 : 0;
    }

    public override void OnAnimEvent(string name, Entity animator)
    {
        if (name == "Foot" && animator.Has<Animator>())
        {
            Events += 1;
        }
    }
}
