// The benchmark's online co-op parts (benchmark.h, benchmark_plan.h Kind::Players): a stage measured with other players
// on it, and a check of the connection online play needs.
//
// The players step opens a room of its own on this machine, over the real session and sockets (galaxy/coop_session.h on
// the loopback address): the game hosts it, and simulated players join it, each a session of its own that runs round
// the local player and sends its snapshots 30 times a second, as a player's game does. The game draws their copies as
// it draws anyone's (NebulaRemotePlayer), and the host passes each one's snapshots on to the others, so the step
// measures what a full room costs the host: the drawing, the copies' animation and the room's traffic. The simulated
// players' own sessions run in this process too, a little work a real room's players do on their own machines.
//
// The connection check asks NebulaNet (POST /v1/health) and the STUN server (a Binding request from a socket of its
// own) a few times on a thread of its own while the run goes on, and times their answers. It asks for no TURN relay:
// relays come out of NebulaNet's monthly budget. No address is kept: a result may be sent to the developer.
//
// The run (benchmark.cpp) reaches all of it through CoopHooks, which the host fills (coop_hooks()): the renderers'
// libraries that build the run do not link the network code.
#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace galaxy::coop {
class Session;
class RemotePlayers;
struct PlayerSnapshot;
}  // namespace galaxy::coop

namespace galaxy::bench {

// The simulated players of a players row without its own number: a full room of 16, the most a room takes.
inline constexpr unsigned kPlayersBots = 15u;
inline constexpr unsigned kMostBots = 15u;
// How long the players step waits for its players to be let in before it travels anyway (they still count).
inline constexpr std::int64_t kRoomJoinWaitNs = 5'000'000'000;
// How often each simulated player sends its snapshot (coop_snapshot.h kSnapshotInterval: one that moves every frame).
inline constexpr int kBotSnapshotMs = 33;
// The ring they run round the local player on: their distance, their speed (Mario's run, about 13 units a game frame).
inline constexpr float kBotRingNear = 260.0f;
inline constexpr float kBotRingStep = 140.0f;
inline constexpr unsigned kBotRings = 3u;
inline constexpr float kBotSpeed = 780.0f;  // units a second

// The players step's room over its measured window.
struct RoomFigures {
    bool asked = false;         // the step asked for its room
    bool open = false;          // the room opened
    std::string failure;        // why it did not, or why not everyone came in; empty when all is well
    unsigned bots = 0u;         // simulated players asked for
    unsigned joined = 0u;       // let in as the window ended
    double seconds = 0.0;       // the window's
    double shown_average = 0.0; // other players the game drew a frame, on average (their copies)
    unsigned shown_most = 0u;
    // The host's session (this game's): what it sent and received, as the session's messages, a second. Datagram
    // headers, acknowledgements and the session's own heartbeats are left out.
    double sent_kb_per_s = 0.0, received_kb_per_s = 0.0;
    double snapshots_sent_per_s = 0.0, snapshots_received_per_s = 0.0;
    // The share of the snapshots the host sent (its own and the ones it passed on) that reached a simulated player.
    double delivered = 0.0;
    // The round trip to the simulated players, as the session measures it (the loopback's: this game's own delay).
    double ping_average_ms = 0.0, ping_most_ms = 0.0;
};

// What the connection check found.
struct ServerCheck {
    bool asked = false;         // there was a server to ask (and a way to: no web calls on Android yet)
    bool reached = false;       // it answered at least once
    unsigned tries = 0u, answers = 0u;
    double best_ms = 0.0, median_ms = 0.0, worst_ms = 0.0;  // of the answers
};
struct ConnectionResult {
    bool asked = false;  // the run checked the connection
    bool done = false;   // every question was answered or timed out by the time the result was written
    ServerCheck nebulanet;
    int status = 0;             // NebulaNet's last HTTP status (0: no answer)
    bool protocol_ok = false;   // NebulaNet speaks this game's protocol (coop_nebulanet.h kNebulaNetProtocol)
    ServerCheck stun;
    // The STUN server saw this socket at the port it has here (the router kept it): punching through is likelier.
    bool port_kept = false;
    bool ipv6 = false;          // the STUN server was reached over IPv6
};

// The host's online parts, for the run; any may be null (a game without online play): the players step then measures
// alone and its room says why, and there is no connection check.
struct CoopHooks {
    // Game thread. Opens the step's room with `bots` simulated players (they join on their own); false when it can't.
    bool (*open_room)(unsigned bots) = nullptr;
    // Whether everyone was let in, or the room gave up.
    bool (*room_settled)() = nullptr;
    // A measured window begins: the figures count from here.
    void (*mark_room)() = nullptr;
    RoomFigures (*room_figures)() = nullptr;
    void (*close_room)() = nullptr;
    // Starts the connection check on a thread of its own; its result so far.
    void (*start_check)() = nullptr;
    ConnectionResult (*check_result)() = nullptr;
};

// ---- the host's side (benchmark_coop.cpp, built with the network code) ----

// The hooks above, as this game has them.
[[nodiscard]] CoopHooks coop_hooks();
// The servers the connection check asks: `nebulanet` "https://host" (empty: none), the STUN server's name and port.
void set_check_servers(std::string nebulanet, std::string stun, std::uint16_t stun_port);
// False while the player is in a room of their own: the players step then measures alone (open_room fails).
void allow_players_room(bool allowed);

// The players step's room while it is open, for the host's services: the copies come from it instead of the player's
// own room (svc_coop_remote, svc_coop_list, svc_coop_rules). Null while none is open.
class PlayersRoom {
public:
    virtual ~PlayersRoom() = default;
    [[nodiscard]] virtual coop::Session& session() = 0;
    [[nodiscard]] virtual coop::RemotePlayers& remote() = 0;
    // The game thread, each frame: the local player as the game reported it (the simulated players run round it, and
    // the host sends it to them as it would to anyone in its instance), and how many others it drew.
    virtual void local(const coop::PlayerSnapshot& snapshot) = 0;
    virtual void shown(unsigned count) = 0;
};
[[nodiscard]] std::shared_ptr<PlayersRoom> players_room();

}  // namespace galaxy::bench
