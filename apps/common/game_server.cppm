// Server mit Spielwelt als Baustein (R5.5; bis R5.4 in sandbox/game_server.cppm). Der dedizierte
// Server (Sandbox --server), der Listen-Server (Sandbox --host, Editor) und die Tests nutzen ihn.
// Seit R6.1 in Partitionen geteilt, eine je Klasse:
//
// - :shared   Registry und Skripte eines Clients ohne Spielwelt, global sichtbare Komponenten
// - :players  GameServer: Spieler, Figuren, Befehle, Stand der Figuren, Terrain an die Clients
// - :session  ServerSession: Transport, Replikation und GameServer über einer app::GameWorld,
//             Ereignisse und Klänge der Skripte
// - :listen   ListenServer: Server und Welt im Prozess des Hosts
export module app.game_server;

export import :shared;
export import :players;
export import :session;
export import :listen;
