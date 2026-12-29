// Szenen: die Komponenten, die beschreiben, was eine Szene zeigt (:components), Tageszeit und Luft
// (:sky), Welten als Datei speichern und laden (:file, WORLD-05) und Vorlagen für Teilbäume mit
// Überschreibungen je Feld (:prefab, WORLD-04). Szenen laden und speichern auch die Änderungen am
// Terrain, die neben der Szene liegen.
export module ngine.scene;

// Prefabs halten ihre Komponenten als JSON (ngine.serialize); wer Szenen nutzt, arbeitet auf einer
// Welt.
export import ngine.serialize;
export import ngine.world;

export import :components;
export import :sky;
export import :prefab;
export import :file;
