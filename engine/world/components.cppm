module;

#include <string>

export module ngine.world:components;

import ngine.reflect;

export namespace ngine::world {

// Anzeigename einer Entity. Eine eigene Komponente statt flecs-Namen, weil flecs Namen unter einem
// Elternteil eindeutig hält und Spielobjekte oft gleich heißen („Baum“).
struct Name {
    std::string value;
};

// Registriert Name, Transform, WorldTransform, Interpolated und die Typen ihrer Felder. Muss vor
// dem ersten World-Objekt laufen. Terrain und Szenen haben eigene Funktionen
// (register_terrain_types(), register_scene_types()).
//
// Für alle register_types() der Engine gilt: Sie registrieren mit, was sie aus Modulen darunter
// brauchen, und mehrfaches Aufrufen schadet nicht.
void register_types(reflect::TypeRegistry& types);

} // namespace ngine::world
