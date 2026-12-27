// benchmark_coop.h: the players step's room on this machine, and the connection check.
#include "galaxy/benchmark_coop.h"

#include "galaxy/coop_nebulanet.h"
#include "galaxy/coop_session.h"
#include "galaxy/coop_snapshot.h"
#include "galaxy/net/direct_transport.h"
#include "galaxy/net/json.h"
#include "galaxy/net/stun.h"
#include "galaxy/net/udp.h"
#include "galaxy/net/web.h"

#include <nebula_game_api.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <mutex>
#include <random>
#include <span>
#include <thread>
#include <utility>

namespace galaxy::bench {
namespace {

using Clock = std::chrono::steady_clock;

// What a session says to the others, counted as it goes: the session's messages (each starts with its type,
// coop_session.h), not the datagrams that carry them. The direct transport under it opens its socket on the loopback
// address alone (net::LobbyConfig::loopback).
class CountingTransport final : public net::Transport {
public:
    CountingTransport() : inner_(std::make_unique<net::DirectTransport>()) {
        net::TransportCallbacks callbacks;
        callbacks.on_lobby_joined = [this](net::PeerId self, net::PeerId owner, std::uint64_t lobby) {
            if (callbacks_.on_lobby_joined) callbacks_.on_lobby_joined(self, owner, lobby);
        };
        callbacks.on_peer_joined = [this](net::PeerId peer) {
            if (callbacks_.on_peer_joined) callbacks_.on_peer_joined(peer);
        };
        callbacks.on_peer_left = [this](net::PeerId peer, bool intentional) {
            if (callbacks_.on_peer_left) callbacks_.on_peer_left(peer, intentional);
        };
        callbacks.on_receive = [this](net::PeerId from, net::Channel channel, std::span<const std::uint8_t> data) {
            received_bytes.fetch_add(data.size(), std::memory_order_relaxed);
            if (!data.empty() && (data[0] == coop::kSnapshotMessage || data[0] == coop::kSnapshotRelayMessage)) {
                received_snapshots.fetch_add(1u, std::memory_order_relaxed);
            }
            if (callbacks_.on_receive) callbacks_.on_receive(from, channel, data);
        };
        callbacks.on_error = [this](net::NetError error, net::PeerId tag) {
            if (callbacks_.on_error) callbacks_.on_error(error, tag);
        };
        inner_->set_callbacks(std::move(callbacks));
    }

    std::atomic<std::uint64_t> sent_bytes{0u}, received_bytes{0u};
    std::atomic<std::uint64_t> sent_snapshots{0u}, received_snapshots{0u};

    [[nodiscard]] const char* name() const noexcept override { return inner_->name(); }
    bool lobby_create(const net::LobbyConfig& config) override {
        net::LobbyConfig own = config;
        own.loopback = true;
        return inner_->lobby_create(own);
    }
    bool lobby_join(const net::JoinConfig& config) override {
        net::JoinConfig own = config;
        own.loopback = true;
        return inner_->lobby_join(own);
    }
    void lobby_leave() override { inner_->lobby_leave(); }
    void unpeer(net::PeerId peer) override { inner_->unpeer(peer); }
    void update(std::chrono::milliseconds wait) override { inner_->update(wait); }
    bool send_to(net::PeerId peer, net::Channel channel, std::span<const std::uint8_t> data) override {
        const bool sent = inner_->send_to(peer, channel, data);
        if (sent) {
            sent_bytes.fetch_add(data.size(), std::memory_order_relaxed);
            if (!data.empty() && (data[0] == coop::kSnapshotMessage || data[0] == coop::kSnapshotRelayMessage)) {
                sent_snapshots.fetch_add(1u, std::memory_order_relaxed);
            }
        }
        return sent;
    }
    [[nodiscard]] bool in_lobby() const noexcept override { return inner_->in_lobby(); }
    [[nodiscard]] bool is_host() const noexcept override { return inner_->is_host(); }
    [[nodiscard]] net::PeerId self() const noexcept override { return inner_->self(); }
    [[nodiscard]] net::PeerId owner() const noexcept override { return inner_->owner(); }
    [[nodiscard]] std::chrono::milliseconds ping(net::PeerId peer) const noexcept override { return inner_->ping(peer); }
    [[nodiscard]] std::uint16_t port() const noexcept override { return inner_->port(); }
    [[nodiscard]] std::string peer_identity(net::PeerId peer) const override { return inner_->peer_identity(peer); }

private:
    std::unique_ptr<net::DirectTransport> inner_;
};

// The players' version: the room's own, never a player's game (they are all this one).
constexpr const char* kRoomVersion = "nebula-benchmark-room";
// The base animation group (MarioAnimatorData.cpp "基本"), its run at full weight: Mario's run as his game blends it.
constexpr const char* kRunGroup = "\xE5\x9F\xBA\xE6\x9C\xAC";
constexpr const char* kRunBck = "Run";
constexpr float kPi = 3.14159265358979f;

struct Vec {
    float x = 0.0f, y = 0.0f, z = 0.0f;
};
Vec operator+(Vec a, Vec b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
Vec operator-(Vec a, Vec b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
Vec operator*(Vec a, float s) { return {a.x * s, a.y * s, a.z * s}; }
float dot(Vec a, Vec b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
Vec cross(Vec a, Vec b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
Vec unit(Vec a, Vec fallback) {
    const float length = std::sqrt(dot(a, a));
    return length > 1e-4f && std::isfinite(length) ? a * (1.0f / length) : fallback;
}
Vec vec(const std::array<float, 3>& a) { return {a[0], a[1], a[2]}; }
std::array<float, 3> arr(Vec v) { return {v.x, v.y, v.z}; }

// One simulated player: a session of its own that joined the room, and what came to it.
struct Bot {
    std::unique_ptr<coop::Session> session;
    CountingTransport* transport = nullptr;  // the session's
    unsigned number = 0u;                    // from 1
    bool luigi = false;
    std::string stage;                       // the place it told the room
    int scenario = 0;
    std::uint32_t sequence = 0u;
    std::string failure;
};

class Room final : public PlayersRoom {
public:
    ~Room() override { close(); }

    bool open(unsigned bots) {
        auto transport = std::make_unique<CountingTransport>();
        host_transport_ = transport.get();
        host_ = std::make_unique<coop::Session>(std::move(transport));
        coop::listen_snapshots(*host_, remote_);
        coop::HostConfig config;
        config.port = 0u;
        config.room.max_players = bots + 1u;
        config.room.nebulanet = false;
        config.room.player_interaction = CoopPlayerInteraction::NonSolid;  // they run through the player, never into
        config.room.bubble_death = false;
        config.game_version = kRoomVersion;
        config.name = "PLAYER";
        config.save = [] { return coop::RoomSave{}; };
        if (!host_->host(std::move(config))) {
            failure_ = "the room could not open its socket";
            return false;
        }
        const std::uint16_t port = host_->port();
        for (unsigned i = 0; i < bots; ++i) {
            auto bot = std::make_unique<Bot>();
            auto bot_transport = std::make_unique<CountingTransport>();
            bot->transport = bot_transport.get();
            bot->session = std::make_unique<coop::Session>(std::move(bot_transport));
            bot->number = i + 2u;
            bot->luigi = i % 2u == 1u;  // as many Luigis as Marios: both characters' copies draw
            coop::JoinConfig join;
            join.address = "127.0.0.1";
            join.port = port;
            join.game_version = kRoomVersion;
            join.name = "PLAYER " + std::to_string(bot->number);
            join.character = bot->luigi ? CoopCharacter::Luigi : CoopCharacter::Mario;
            if (!bot->session->join(std::move(join))) bot->failure = "a player could not open its socket";
            bots_.push_back(std::move(bot));
        }
        asked_ = bots;
        opened_ = Clock::now();
        mark();
        running_.store(true);
        driver_ = std::thread([this] { drive(); });
        return true;
    }

    void close() {
        if (running_.exchange(false)) {
            wake_.notify_all();
            if (driver_.joinable()) driver_.join();
        }
        // The players first, so the host is not left waiting for them to stop answering.
        for (std::unique_ptr<Bot>& bot : bots_) bot->session.reset();
        bots_.clear();
        // The host's session stays until the room is freed: a service may still be reading it.
        if (host_) host_->leave();
    }

    [[nodiscard]] std::string failure() const { return failure_; }

    [[nodiscard]] unsigned joined() const {
        unsigned count = 0u;
        for (const std::unique_ptr<Bot>& bot : bots_) {
            if (bot->session && bot->session->state() == coop::SessionState::Joined) ++count;
        }
        return count;
    }

    [[nodiscard]] bool settled() const {
        if (joined() == asked_) return true;
        const std::lock_guard<std::mutex> lock(mutex_);
        for (const std::unique_ptr<Bot>& bot : bots_) {
            if (!bot->failure.empty()) return true;
        }
        return Clock::now() - opened_ >= std::chrono::nanoseconds(kRoomJoinWaitNs);
    }

    void mark() {
        const std::lock_guard<std::mutex> lock(mutex_);
        mark_at_ = Clock::now();
        mark_ = counts();
        shown_sum_ = 0u;
        shown_frames_ = 0u;
        shown_most_ = 0u;
        ping_sum_ = 0.0;
        ping_samples_ = 0u;
        ping_most_ = 0.0;
    }

    [[nodiscard]] RoomFigures figures() const {
        RoomFigures f;
        f.asked = true;
        f.open = true;
        f.bots = asked_;
        f.joined = joined();
        const std::lock_guard<std::mutex> lock(mutex_);
        const Counts now = counts();
        f.seconds = std::chrono::duration<double>(Clock::now() - mark_at_).count();
        const double per = f.seconds > 0.0 ? 1.0 / f.seconds : 0.0;
        f.sent_kb_per_s = static_cast<double>(now.host_sent_bytes - mark_.host_sent_bytes) * per / 1024.0;
        f.received_kb_per_s = static_cast<double>(now.host_received_bytes - mark_.host_received_bytes) * per / 1024.0;
        const std::uint64_t host_sent = now.host_sent_snapshots - mark_.host_sent_snapshots;
        f.snapshots_sent_per_s = static_cast<double>(host_sent) * per;
        f.snapshots_received_per_s = static_cast<double>(now.host_received_snapshots - mark_.host_received_snapshots) * per;
        const std::uint64_t reached = now.bots_received_snapshots - mark_.bots_received_snapshots;
        f.delivered = host_sent != 0u ? std::min(1.0, static_cast<double>(reached) / static_cast<double>(host_sent)) : 0.0;
        f.shown_average = shown_frames_ != 0u ? static_cast<double>(shown_sum_) / static_cast<double>(shown_frames_) : 0.0;
        f.shown_most = shown_most_;
        f.ping_average_ms = ping_samples_ != 0u ? ping_sum_ / static_cast<double>(ping_samples_) : 0.0;
        f.ping_most_ms = ping_most_;
        if (!failure_.empty()) {
            f.failure = failure_;
        } else {
            for (const std::unique_ptr<Bot>& bot : bots_) {
                if (!bot->failure.empty()) {
                    f.failure = bot->failure;
                    break;
                }
            }
            if (f.failure.empty() && f.joined < f.bots) {
                f.failure = std::to_string(f.joined) + " of " + std::to_string(f.bots) + " players were let in";
            }
        }
        return f;
    }

    coop::Session& session() override { return *host_; }
    coop::RemotePlayers& remote() override { return remote_; }

    void local(const coop::PlayerSnapshot& snapshot) override {
        {
            const std::lock_guard<std::mutex> lock(mutex_);
            local_ = snapshot;
            has_local_ = !snapshot.stage.empty();
        }
        if (snapshot.stage.empty()) return;
        if (snapshot.stage != host_stage_ || snapshot.scenario != host_scenario_) {
            host_stage_ = snapshot.stage;
            host_scenario_ = snapshot.scenario;
            host_->set_place(host_stage_, host_scenario_);
        }
        // As the game sends its own (host_main.cpp send_coop_snapshot): to each player in its instance, 30 a second.
        const Clock::time_point now = Clock::now();
        if (now - host_sent_ < coop::kSnapshotInterval) return;
        host_sent_ = now;
        coop::PlayerSnapshot own = snapshot;
        own.sequence = ++host_sequence_;
        (void)coop::send_snapshot(*host_, own);
    }

    void shown(unsigned count) override {
        const std::lock_guard<std::mutex> lock(mutex_);
        shown_sum_ += count;
        ++shown_frames_;
        shown_most_ = std::max(shown_most_, count);
    }

private:
    struct Counts {
        std::uint64_t host_sent_bytes = 0u, host_received_bytes = 0u;
        std::uint64_t host_sent_snapshots = 0u, host_received_snapshots = 0u;
        std::uint64_t bots_received_snapshots = 0u;
    };
    Counts counts() const {
        Counts c;
        if (host_transport_ != nullptr && host_) {
            c.host_sent_bytes = host_transport_->sent_bytes.load(std::memory_order_relaxed);
            c.host_received_bytes = host_transport_->received_bytes.load(std::memory_order_relaxed);
            c.host_sent_snapshots = host_transport_->sent_snapshots.load(std::memory_order_relaxed);
            c.host_received_snapshots = host_transport_->received_snapshots.load(std::memory_order_relaxed);
        }
        for (const std::unique_ptr<Bot>& bot : bots_) {
            if (bot->session) c.bots_received_snapshots += bot->transport->received_snapshots.load(std::memory_order_relaxed);
        }
        return c;
    }

    // Each simulated player's snapshot at `seconds` into the room: running round the local player on its ring, as
    // the local player stands (its gravity, its place), Luigi's with his flag.
    coop::PlayerSnapshot bot_snapshot(const Bot& bot, const coop::PlayerSnapshot& at, double seconds) const {
        const Vec up = unit(vec(at.gravity) * -1.0f, unit(vec(at.up), Vec{0.0f, 1.0f, 0.0f}));
        Vec ahead = vec(at.front);
        ahead = ahead - up * dot(ahead, up);
        Vec side_axis = std::fabs(up.x) < 0.9f ? Vec{1.0f, 0.0f, 0.0f} : Vec{0.0f, 0.0f, 1.0f};
        const Vec e1 = unit(ahead, unit(cross(up, side_axis), Vec{0.0f, 0.0f, 1.0f}));
        const Vec e2 = cross(up, e1);
        const unsigned i = bot.number - 2u;
        const unsigned ring = i % kBotRings;
        const float radius = kBotRingNear + kBotRingStep * static_cast<float>(ring);
        const float turn = ring % 2u == 0u ? 1.0f : -1.0f;  // the rings run opposite ways
        const float angle = 2.0f * kPi * static_cast<float>(i) / static_cast<float>(std::max(asked_, 1u)) +
                            turn * kBotSpeed / radius * static_cast<float>(seconds);
        const Vec out = e1 * std::cos(angle) + e2 * std::sin(angle);
        const Vec along = (e1 * -std::sin(angle) + e2 * std::cos(angle)) * turn;
        coop::PlayerSnapshot s;
        s.stage = at.stage;
        s.scenario = at.scenario;
        s.position = arr(vec(at.position) + out * radius);
        s.front = arr(along);
        s.up = arr(up);
        s.gravity = arr(up * -1.0f);
        s.velocity = arr(along * (kBotSpeed / coop::kGameFramesPerSecond));
        s.rotation = {0.0f, std::atan2(along.x, along.z) * 180.0f / kPi, 0.0f};
        s.group = kRunGroup;
        s.animation = kRunBck;
        s.frame = static_cast<float>(seconds * coop::kGameFramesPerSecond) + 7.0f * static_cast<float>(i);
        s.rate = 1.0f;
        s.weights = {0.0f, 0.0f, 1.0f, 0.0f};
        s.health = at.health;
        s.mode = at.mode;
        s.flags = bot.luigi ? static_cast<std::uint32_t>(NEBULA_COOP_PLAYER_LUIGI) : 0u;
        s.area = at.area;
        return s;
    }

    // The simulated players' own games, 30 times a second: where they are, their snapshots, their sessions' news.
    void drive() {
        const Clock::time_point start = Clock::now();
        Clock::time_point next = start;
        Clock::time_point next_ping = start;
        while (running_.load()) {
            next += std::chrono::milliseconds(kBotSnapshotMs);
            coop::PlayerSnapshot at;
            bool known = false;
            {
                const std::lock_guard<std::mutex> lock(mutex_);
                at = local_;
                known = has_local_;
            }
            const double seconds = std::chrono::duration<double>(Clock::now() - start).count();
            for (std::unique_ptr<Bot>& bot : bots_) {
                for (const coop::SessionEvent& event : bot->session->take_events()) {
                    if (event.kind == coop::SessionEvent::Kind::JoinFailed || event.kind == coop::SessionEvent::Kind::Closed) {
                        const std::lock_guard<std::mutex> lock(mutex_);
                        if (bot->failure.empty()) {
                            bot->failure = event.text.empty() ? std::string("a player left the room") : event.text;
                        }
                    }
                }
                (void)bot->session->take_room_save();
                if (!known || bot->session->state() != coop::SessionState::Joined) continue;
                if (bot->stage != at.stage || bot->scenario != at.scenario) {
                    bot->stage = at.stage;
                    bot->scenario = at.scenario;
                    bot->session->set_place(bot->stage, bot->scenario);
                }
                coop::PlayerSnapshot s = bot_snapshot(*bot, at, seconds);
                s.sequence = ++bot->sequence;
                (void)coop::send_snapshot(*bot->session, s);
            }
            (void)host_->take_events();
            if (Clock::now() >= next_ping) {
                next_ping = Clock::now() + std::chrono::milliseconds(500);
                double sum = 0.0, most = 0.0;
                unsigned count = 0u;
                for (const coop::SessionPlayer& player : host_->players()) {
                    if (player.local || player.ping_ms == 0u) continue;
                    sum += player.ping_ms;
                    most = std::max(most, static_cast<double>(player.ping_ms));
                    ++count;
                }
                if (count != 0u) {
                    const std::lock_guard<std::mutex> lock(mutex_);
                    ping_sum_ += sum / count;
                    ++ping_samples_;
                    ping_most_ = std::max(ping_most_, most);
                }
            }
            std::unique_lock<std::mutex> lock(wait_mutex_);
            wake_.wait_until(lock, next, [this] { return !running_.load(); });
        }
    }

    std::unique_ptr<coop::Session> host_;
    CountingTransport* host_transport_ = nullptr;
    coop::RemotePlayers remote_;
    std::vector<std::unique_ptr<Bot>> bots_;
    unsigned asked_ = 0u;
    std::string failure_;
    Clock::time_point opened_{};
    std::thread driver_;
    std::atomic<bool> running_{false};
    std::mutex wait_mutex_;
    std::condition_variable wake_;

    mutable std::mutex mutex_;
    coop::PlayerSnapshot local_;
    bool has_local_ = false;
    Clock::time_point mark_at_{};
    Counts mark_;
    std::uint64_t shown_sum_ = 0u, shown_frames_ = 0u;
    unsigned shown_most_ = 0u;
    double ping_sum_ = 0.0, ping_most_ = 0.0;
    unsigned ping_samples_ = 0u;
    // The game thread's (local).
    std::string host_stage_;
    int host_scenario_ = 0;
    Clock::time_point host_sent_{};
    std::uint32_t host_sequence_ = 0u;
};

std::mutex g_room_mutex;
std::shared_ptr<Room> g_room;
// Why the last room did not open, for its figures.
std::string g_room_failure;
std::atomic<bool> g_room_allowed{true};

std::shared_ptr<Room> current_room() {
    const std::lock_guard<std::mutex> lock(g_room_mutex);
    return g_room;
}

void close_room() {
    std::shared_ptr<Room> room;
    {
        const std::lock_guard<std::mutex> lock(g_room_mutex);
        room.swap(g_room);
    }
    if (room) room->close();  // the services may still hold it a moment: it is freed by the last of them
}

bool open_room(unsigned bots) {
    close_room();
    bots = std::clamp(bots, 1u, kMostBots);
    if (!g_room_allowed.load()) {
        const std::lock_guard<std::mutex> lock(g_room_mutex);
        g_room_failure = "the player is in a room";
        return false;
    }
    auto room = std::make_shared<Room>();
    const bool opened = room->open(bots);
    const std::lock_guard<std::mutex> lock(g_room_mutex);
    if (!opened) {
        g_room_failure = room->failure();
        return false;
    }
    g_room_failure.clear();
    g_room = std::move(room);
    std::printf("[benchmark] a room of %u simulated players opened on this machine\n", bots);
    std::fflush(stdout);
    return true;
}

bool room_settled() {
    const std::shared_ptr<Room> room = current_room();
    return !room || room->settled();
}

void mark_room() {
    if (const std::shared_ptr<Room> room = current_room()) room->mark();
}

RoomFigures room_figures() {
    if (const std::shared_ptr<Room> room = current_room()) return room->figures();
    RoomFigures f;
    f.asked = true;
    const std::lock_guard<std::mutex> lock(g_room_mutex);
    f.failure = g_room_failure.empty() ? std::string("the room was not open") : g_room_failure;
    return f;
}

// ---- the connection check ----

constexpr unsigned kCheckTries = 4u;
constexpr auto kStunWait = std::chrono::milliseconds(1000);
constexpr auto kTryGap = std::chrono::milliseconds(200);

struct CheckServers {
    std::string nebulanet;
    std::string stun = net::stun::kDefaultServer;
    std::uint16_t stun_port = net::stun::kDefaultPort;
};
std::mutex g_check_mutex;
CheckServers g_servers;

void timed(ServerCheck& check, std::vector<double>& times) {
    check.answers = static_cast<unsigned>(times.size());
    check.reached = !times.empty();
    if (times.empty()) return;
    std::sort(times.begin(), times.end());
    check.best_ms = times.front();
    check.worst_ms = times.back();
    check.median_ms = times.size() % 2u == 1u ? times[times.size() / 2u]
                                              : (times[times.size() / 2u - 1u] + times[times.size() / 2u]) / 2.0;
}

void check_nebulanet(const std::string& server, ConnectionResult& out, std::mutex& mutex) {
    const std::shared_ptr<net::Web> web = net::platform_web();
    if (server.empty() || !web) return;
    {
        const std::lock_guard<std::mutex> lock(mutex);
        out.nebulanet.asked = true;
    }
    std::vector<double> times;
    for (unsigned i = 0; i < kCheckTries; ++i) {
        const Clock::time_point began = Clock::now();
        const net::WebAnswer answer = web->post(server + "/v1/health", "{}");
        const double ms = std::chrono::duration<double, std::milli>(Clock::now() - began).count();
        const std::optional<net::json::Value> body = answer.status == 200 ? net::json::parse(answer.body) : std::nullopt;
        const std::lock_guard<std::mutex> lock(mutex);
        out.nebulanet.tries = i + 1u;
        out.status = answer.status;
        if (body && body->text("service") == "NebulaNet") {
            times.push_back(ms);
            const long long newest = body->integer("protocol", 0);
            const long long oldest = body->integer("min_protocol", newest);
            out.protocol_ok = oldest <= coop::kNebulaNetProtocol && coop::kNebulaNetProtocol <= newest;
        }
        timed(out.nebulanet, times);
        if (answer.status == 0 && i >= 1u) break;  // no network: two tries tell as much as four
        std::this_thread::sleep_for(kTryGap);
    }
}

void check_stun(const CheckServers& servers, ConnectionResult& out, std::mutex& mutex) {
    if (servers.stun.empty()) return;
    {
        const std::lock_guard<std::mutex> lock(mutex);
        out.stun.asked = true;
    }
    net::Address server;
    if (!net::resolve(servers.stun, servers.stun_port, server)) return;
    net::UdpSocket socket;
    if (!socket.open(0u, server.ipv6())) return;
    std::mt19937 random(std::random_device{}());
    std::vector<double> times;
    bool port_kept = false;
    for (unsigned i = 0; i < kCheckTries; ++i) {
        net::stun::TransactionId id{};
        for (std::uint8_t& byte : id) byte = static_cast<std::uint8_t>(random());
        const Clock::time_point began = Clock::now();
        (void)socket.send_to(server, net::stun::binding_request(id));
        std::array<std::uint8_t, 1024> buffer{};
        while (Clock::now() - began < kStunWait) {
            const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(kStunWait - (Clock::now() - began));
            if (!socket.wait(static_cast<int>(std::max<std::int64_t>(left.count(), 1)))) continue;
            net::Address from;
            const std::ptrdiff_t size = socket.receive_from(buffer, from);
            if (size <= 0) continue;
            net::Address mapped;
            if (!net::stun::parse_binding_response(std::span(buffer.data(), static_cast<std::size_t>(size)), id, mapped)) continue;
            times.push_back(std::chrono::duration<double, std::milli>(Clock::now() - began).count());
            port_kept = mapped.port() == socket.local_port();
            break;
        }
        const std::lock_guard<std::mutex> lock(mutex);
        out.stun.tries = i + 1u;
        out.ipv6 = server.ipv6();
        out.port_kept = port_kept;
        timed(out.stun, times);
        std::this_thread::sleep_for(kTryGap);
    }
}

struct CheckState {
    std::mutex mutex;
    ConnectionResult result;
};
std::shared_ptr<CheckState> g_check_state;

void start_check() {
    CheckServers servers;
    auto state = std::make_shared<CheckState>();
    state->result.asked = true;
    {
        const std::lock_guard<std::mutex> lock(g_check_mutex);
        servers = g_servers;
        g_check_state = state;
    }
    try {
        // Its own thread, never waited for: a server that does not answer only leaves its part unfinished.
        std::thread([state, servers] {
            check_nebulanet(servers.nebulanet, state->result, state->mutex);
            check_stun(servers, state->result, state->mutex);
            const std::lock_guard<std::mutex> lock(state->mutex);
            state->result.done = true;
        }).detach();
    } catch (...) {
        const std::lock_guard<std::mutex> lock(state->mutex);
        state->result.done = true;
    }
}

ConnectionResult check_result() {
    std::shared_ptr<CheckState> state;
    {
        const std::lock_guard<std::mutex> lock(g_check_mutex);
        state = g_check_state;
    }
    if (!state) return {};
    const std::lock_guard<std::mutex> lock(state->mutex);
    return state->result;
}

}  // namespace

CoopHooks coop_hooks() {
    CoopHooks hooks;
    hooks.open_room = open_room;
    hooks.room_settled = room_settled;
    hooks.mark_room = mark_room;
    hooks.room_figures = room_figures;
    hooks.close_room = close_room;
    hooks.start_check = start_check;
    hooks.check_result = check_result;
    return hooks;
}

void set_check_servers(std::string nebulanet, std::string stun, std::uint16_t stun_port) {
    while (!nebulanet.empty() && nebulanet.back() == '/') nebulanet.pop_back();
    const std::lock_guard<std::mutex> lock(g_check_mutex);
    g_servers.nebulanet = std::move(nebulanet);
    g_servers.stun = std::move(stun);
    g_servers.stun_port = stun_port;
}

void allow_players_room(bool allowed) {
    g_room_allowed.store(allowed);
}

std::shared_ptr<PlayersRoom> players_room() {
    return current_room();
}

}  // namespace galaxy::bench
