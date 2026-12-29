// Rahmen für ein Spiel (ADR 0064): Spielwelt ohne Fenster und GPU, Spielfigur, Server, Client und
// Vorhersage. Was zu einem bestimmten Spiel gehört, kommt als GameContent herein; gezeichnet wird
// im Programm. Ein dedizierter Server braucht nur dieses Modul.
export module ngine.game;

export import :client_session;
export import :dust;
export import :listen_server;
export import :model_shapes;
export import :net_client;
export import :player;
export import :players;
export import :prediction;
export import :prefabs;
export import :server_session;
export import :terrain_materials;
export import :tick_clock;
export import :vegetation;
export import :world;
