// Plattformschicht: Fenster und Eingabe (SDL3, nach außen nur Engine-Typen, ADR 0009), das
// Starten externer Programme und Angaben zu Hardware und Betriebssystem.
export module ngine.platform;

export import :process;
export import :system;
export import :window;
