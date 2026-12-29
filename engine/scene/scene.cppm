// Szenen und Prefabs (WORLD-04, WORLD-05): Welten als Datei speichern und laden (:file), Vorlagen
// für Teilbäume mit Überschreibungen je Feld (:prefab). Szenen laden und speichern auch die
// Änderungen am Terrain, die neben der Szene liegen.
export module ngine.scene;

// Prefabs halten ihre Komponenten als JSON (ngine.serialize); wer Szenen nutzt, arbeitet auf einer
// Welt.
export import ngine.serialize;
export import ngine.world;

export import :prefab;
export import :file;
