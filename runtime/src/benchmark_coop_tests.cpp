// The benchmark's online co-op parts (benchmark_coop.h): the players step's room over this machine's own sockets, with
// simulated players that join it, run round the local player and reach the game's copies as anyone's snapshots do; and
// the connection check against a STUN server on this machine.
#include "galaxy/benchmark_coop.h"
#include "galaxy/benchmark_plan.h"
#include "galaxy/coop_session.h"
#include "galaxy/coop_snapshot.h"
#include "galaxy/net/stun.h"
#include "galaxy/net/udp.h"

#include <atomic>
#include <chrono>
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace {

namespace bench = galaxy::bench;
namespace coop = galaxy::coop;
namespace net = galaxy::net;
using Clock = std::chrono::steady_clock;

void check(bool value, const std::string& label) {
    if (!value) throw std::runtime_error(label);
}

// The local player as a game reports it: standing at `x`, 0, 0 on flat ground.
coop::PlayerSnapshot local_player(float x) {
    coop::PlayerSnapshot s;
    s.stage = "CosmosGardenGalaxy";
    s.scenario = 1;
    s.position = {x, 0.0f, 0.0f};
    s.front = {0.0f, 0.0f, 1.0f};
    s.up = {0.0f, 1.0f, 0.0f};
    s.gravity = {0.0f, -1.0f, 0.0f};
    s.group = "Wait";
    s.health = 3u;
    return s;
}

// The game's frames for `seconds`: its report of the local player each frame, and the copies it draws.
void play(bench::PlayersRoom& room, double seconds) {
    const Clock::time_point end = Clock::now() + std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(seconds));
    while (Clock::now() < end) {
        room.local(local_player(100.0f));
        room.shown(static_cast<unsigned>(room.remote().sample("CosmosGardenGalaxy", 1).size()));
        std::this_thread::sleep_for(std::chrono::milliseconds(16));
    }
}

void room_tests() {
    const bench::CoopHooks hooks = bench::coop_hooks();
    check(hooks.open_room && hooks.room_settled && hooks.mark_room && hooks.room_figures && hooks.close_room &&
              hooks.start_check && hooks.check_result,
          "every hook is the game's");
    check(!bench::players_room(), "no room before the step");

    // A player in a room of their own: the step measures alone, and says why.
    bench::allow_players_room(false);
    check(!hooks.open_room(3u), "no room while the player is in one");
    check(!bench::players_room() && hooks.room_figures().failure == "the player is in a room", "and why");
    bench::allow_players_room(true);

    constexpr unsigned kBots = 5u;
    check(hooks.open_room(kBots), "the room opens on this machine");
    const std::shared_ptr<bench::PlayersRoom> room = bench::players_room();
    check(room != nullptr, "the services find it");
    const Clock::time_point began = Clock::now();
    while (!hooks.room_settled() && Clock::now() - began < std::chrono::seconds(8)) play(*room, 0.05);
    check(hooks.room_settled(), "everyone is let in, or it gives up");
    check(room->session().is_host() && room->session().players().size() == kBots + 1u, "the game hosts all of them");
    check(room->session().room().max_players == kBots + 1u, "a room just their size (the copies the stage makes)");
    check(room->session().room().player_interaction == galaxy::CoopPlayerInteraction::NonSolid, "they never touch the player");
    unsigned luigis = 0u;
    for (const coop::SessionPlayer& player : room->session().players()) {
        if (player.character == galaxy::CoopCharacter::Luigi) ++luigis;
    }
    check(luigis == kBots / 2u, "Marios and Luigis alike");

    // They find the local player's place and run round it: the game's copies come from their snapshots.
    play(*room, 1.0);
    hooks.mark_room();
    play(*room, 1.5);
    const std::vector<coop::RemotePlayer> seen = room->remote().sample("CosmosGardenGalaxy", 1);
    check(seen.size() == kBots, "every one of them is drawn: " + std::to_string(seen.size()));
    unsigned luigi_flags = 0u;
    for (const coop::RemotePlayer& other : seen) {
        const auto& p = other.snapshot.position;
        const float dx = p[0] - 100.0f, dz = p[2];
        const float distance = std::sqrt(dx * dx + dz * dz);
        check(distance > bench::kBotRingNear - 40.0f &&
                  distance < bench::kBotRingNear + bench::kBotRingStep * (bench::kBotRings - 1u) + 40.0f,
              "on their ring round the player: " + std::to_string(distance));
        check(std::fabs(p[1]) < 1.0f, "on the player's ground");
        const auto& f = other.snapshot.front;
        check(std::fabs(f[0] * dx + f[2] * dz) < 0.2f * distance, "running along it, not out from it");
        check(other.snapshot.animation == "Run" && other.snapshot.weights[2] == 1.0f, "running, as Mario's run blends");
        if ((other.snapshot.flags & 1u) != 0u) ++luigi_flags;
    }
    check(luigi_flags == kBots / 2u, "Luigi's flag on Luigi's snapshots");

    const bench::RoomFigures f = hooks.room_figures();
    check(f.asked && f.open && f.failure.empty(), "the room was whole: " + f.failure);
    check(f.joined == kBots && f.bots == kBots, "all of them in");
    check(f.seconds > 1.2 && f.seconds < 5.0, "the window's time");
    check(f.shown_average > kBots - 1.0 && f.shown_most == kBots, "drawn each frame: " + std::to_string(f.shown_average));
    // Each sends about 30 a second; the host passes each on to the four others and sends its own to all five.
    check(f.snapshots_received_per_s > kBots * 20.0 && f.snapshots_received_per_s < kBots * 40.0,
          "their snapshots come in: " + std::to_string(f.snapshots_received_per_s));
    check(f.snapshots_sent_per_s > kBots * kBots * 20.0, "and go out to the others: " + std::to_string(f.snapshots_sent_per_s));
    check(f.sent_kb_per_s > f.received_kb_per_s && f.received_kb_per_s > 0.0, "the host sends more than it gets");
    check(f.delivered > 0.9 && f.delivered <= 1.0, "nearly all reach them on this machine: " + std::to_string(f.delivered));
    check(f.ping_average_ms >= 0.0 && f.ping_most_ms >= f.ping_average_ms && f.ping_most_ms < 500.0, "a loopback round trip");

    // Another instance: they follow the player there.
    for (int i = 0; i < 40; ++i) {
        coop::PlayerSnapshot elsewhere = local_player(0.0f);
        elsewhere.stage = "SandClockGalaxy";
        room->local(elsewhere);
        std::this_thread::sleep_for(std::chrono::milliseconds(16));
    }
    check(room->remote().sample("SandClockGalaxy", 1).size() == kBots, "they follow the player to another stage");
    check(room->remote().sample("CosmosGardenGalaxy", 1).empty(), "and are no longer drawn in the last");

    hooks.close_room();
    check(!bench::players_room(), "closed: the services go back to the player's own room");
    check(room->session().state() == coop::SessionState::Idle, "the room ended");
    check(hooks.room_figures().failure == "the room was not open", "no figures once closed");
    hooks.close_room();  // twice is nothing
}

void plan_tests() {
    const bench::StageList built_in = bench::parse_stages(bench::kBuiltInStages);
    check(built_in.players.size() == 1u && built_in.players[0].id == "CosmosGardenGalaxy" &&
              built_in.players[0].bots == bench::kPlayersBots,
          "the built-in list measures Gusty Garden with a full room");
    const std::vector<bench::Item> steps = bench::plan_steps(built_in, false);
    check(steps.size() == bench::kBuiltInStageCount + 1u && steps.back().kind == bench::Kind::Players, "after the stages");
    const std::vector<bench::Item> probed = bench::plan_steps(built_in, true);
    check(probed.back().kind == bench::Kind::Players, "after the probe too");
    const bench::StageList own = bench::parse_stages(
        "SandClockGalaxy 1 players 5 3\nSandClockGalaxy 1 players 5\nSandClockGalaxy 1 players 5 0\n"
        "SandClockGalaxy 1 players 5 16\nSandClockGalaxy 1 players 5 x\nSandClockGalaxy 1 players 5 4 4\n"
        "SandClockGalaxy 1 stage 5\nSandClockGalaxy 1 again 5\n");
    check(own.players.size() == 2u && own.players[0].bots == 3u && own.players[1].bots == bench::kPlayersBots,
          "a players row's own number, or a full room; one out of range or not a number is no row");
    const std::vector<bench::Item> mine = bench::plan_steps(own, false);
    check(mine.size() == 4u && mine[0].kind == bench::Kind::Scene && mine[1].kind == bench::Kind::Players &&
              mine[2].kind == bench::Kind::Players && mine[3].kind == bench::Kind::Thermal,
          "the stages, the players rows, then the heat check");
    check(own.stages[0].bots == 0u, "a stage row has no players");
    check(!bench::parse_stages("SandClockGalaxy 1 players 5\n").usable(), "a list of players rows alone measures nothing");
}

// A STUN server on this machine: it answers each Binding request with the address it came from, `answer` of them.
struct StunServer {
    net::UdpSocket socket;
    std::atomic<bool> running{true};
    std::thread thread;
    explicit StunServer(unsigned answer) {
        check(socket.open(0u, false, true), "the STUN server's socket");
        thread = std::thread([this, answer] {
            unsigned answered = 0u;
            std::array<std::uint8_t, 1024> buffer{};
            while (running.load()) {
                if (!socket.wait(20)) continue;
                net::Address from;
                const std::ptrdiff_t size = socket.receive_from(buffer, from);
                net::stun::TransactionId id{};
                if (size <= 0 || !net::stun::parse_binding_request(std::span(buffer.data(), static_cast<std::size_t>(size)), id)) continue;
                if (answered++ < answer) (void)socket.send_to(from, net::stun::binding_response(id, from));
            }
        });
    }
    ~StunServer() {
        running.store(false);
        thread.join();
    }
};

bench::ConnectionResult wait_check(const bench::CoopHooks& hooks) {
    hooks.start_check();
    const Clock::time_point began = Clock::now();
    bench::ConnectionResult result = hooks.check_result();
    while (!result.done && Clock::now() - began < std::chrono::seconds(15)) {
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        result = hooks.check_result();
    }
    return result;
}

void check_tests() {
    const bench::CoopHooks hooks = bench::coop_hooks();
    {
        StunServer stun(100u);
        bench::set_check_servers("", "127.0.0.1", stun.socket.local_port());
        const bench::ConnectionResult r = wait_check(hooks);
        check(r.asked && r.done, "the check ends");
        check(!r.nebulanet.asked && !r.nebulanet.reached, "no NebulaNet named: none asked");
        check(r.stun.asked && r.stun.reached && r.stun.tries == 4u && r.stun.answers == 4u, "the STUN server answers each try");
        check(r.stun.best_ms <= r.stun.median_ms && r.stun.median_ms <= r.stun.worst_ms && r.stun.worst_ms < 1000.0,
              "its round trips in order");
        check(r.port_kept && !r.ipv6, "the address it saw is the socket's own: the port kept");
    }
    {
        StunServer stun(2u);  // answers two, then nothing
        bench::set_check_servers("", "127.0.0.1", stun.socket.local_port());
        const bench::ConnectionResult r = wait_check(hooks);
        check(r.done && r.stun.reached && r.stun.answers == 2u && r.stun.tries == 4u, "two of four answered");
    }
    {
        net::UdpSocket silent;  // a port nobody answers on
        check(silent.open(0u, false, true), "a silent socket");
        bench::set_check_servers("", "127.0.0.1", silent.local_port());
        const bench::ConnectionResult r = wait_check(hooks);
        check(r.done && r.stun.asked && !r.stun.reached && r.stun.answers == 0u, "no answer: not reached");
    }
    bench::set_check_servers("", "", 0u);
    const bench::ConnectionResult none = wait_check(hooks);
    check(none.done && !none.stun.asked && !none.nebulanet.asked, "no servers: nothing asked");
}

}  // namespace

int main() {
    try {
        plan_tests();
        room_tests();
        check_tests();
    } catch (const std::exception& e) {
        std::cerr << "benchmark co-op test failed: " << e.what() << "\n";
        return 1;
    }
    std::cout << "benchmark co-op tests passed\n";
    return 0;
}
