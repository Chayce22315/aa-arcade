// spindle_net_e2e: two to four players in one process, each on its own UDP socket (or WebSocket),
// host a room on a real relay, join it by code and play a scripted match with the game's own Lua
// levels. Watchers (--watchers) open the room by its code too and follow the match without a seat.
// Exits 0 when every device, watchers included, ends on the same state as the offline replay of the
// confirmed input.
//
//   spindle_net_e2e --relay 127.0.0.1:47100 [--players 2] [--watchers 0] [--tries 2] [--seed 7] [--timeout 300]
//   spindle_net_e2e --relay wss://spindle-relay.example.workers.dev [--ca-file extra-roots.pem] ...

#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <format>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "gameplay/CachingLevelProvider.hpp"
#include "gameplay/Geometry.hpp"
#include "gameplay/LevelScript.hpp"
#include "gameplay/Match.hpp"
#include "gameplay/StateHash.hpp"
#include "net/OnlineClient.hpp"
#include "net/RelayAddress.hpp"
#include "net/UdpSocket.hpp"
#include "net/WebSocketTransport.hpp"
#include "spindle/Version.hpp"

namespace {

using namespace spindle;
using gameplay::kMaxStations;

std::uint64_t hashOf(const gameplay::Match& m) { return gameplay::stateHash(m); }

int pressFor(int station, std::uint64_t tick, std::uint64_t salt) {
    std::uint64_t x = tick * 0x9E3779B97F4A7C15ULL ^ (static_cast<std::uint64_t>(station) + 1) * 0xC2B2AE3D27D4EB4FULL ^ salt;
    x ^= x >> 31;
    x *= 0xBF58476D1CE4E5B9ULL;
    x ^= x >> 29;
    return x % 90 == 0 ? 1 : 0;
}

std::uint64_t nowUs() {
    return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
}

struct Player {
    std::unique_ptr<net::Transport> transport;
    gameplay::LevelScript script;
    std::unique_ptr<gameplay::CachingLevelProvider> levels;
    std::unique_ptr<net::OnlineClient> client;
    net::StepResult last = net::StepResult::NotPlaying;
};

int usage() {
    std::fputs("usage: spindle_net_e2e --relay HOST[:PORT]|ws://...|wss://... [--players 2..4] [--watchers 0..2] [--tries N] [--seed N]\n"
               "                       [--timeout SECONDS] (players + watchers: at most 4)\n"
               "                       [--ca-file PEM] (more trusted roots for wss://)\n",
               stderr);
    return 2;
}

std::uint64_t replayHash(const net::MatchSetup& setup, const net::RollbackSession& s) {
    std::map<std::pair<std::uint64_t, int>, int> presses;
    for (const auto& p : s.confirmedPresses()) presses[{p.tick, p.station}] = p.count;
    gameplay::LevelScript script;
    gameplay::Match m(setup.config, setup.participants, script);
    m.takeEvents();
    while (!m.over() && m.tickCount() < net::kMaxSessionTicks) {
        const std::uint64_t k = m.tickCount();
        for (const auto& [st, at] : s.drops())
            if (at == k) m.forfeit(st);
        std::array<int, kMaxStations> in{};
        for (int st = 0; st < kMaxStations; ++st) {
            const auto it = presses.find({k, st});
            in[static_cast<std::size_t>(st)] = it == presses.end() ? 0 : it->second;
        }
        m.tick(in);
        m.takeEvents();
    }
    return hashOf(m);
}

} // namespace

int main(int argc, char** argv) {
    std::string relayText, caFile;
    long players = 2, watchers = 0, tries = 2, seed = 7, timeout = 300;
    for (int i = 1; i + 1 < argc; i += 2) {
        const std::string_view a = argv[i];
        char* end = nullptr;
        const long v = std::strtol(argv[i + 1], &end, 10);
        const bool isNumber = end && *end == '\0';
        if (a == "--relay") relayText = argv[i + 1];
        else if (a == "--ca-file") caFile = argv[i + 1];
        else if (a == "--players" && isNumber && v >= 2 && v <= 4) players = v;
        else if (a == "--watchers" && isNumber && v >= 0 && v <= 2) watchers = v;
        else if (a == "--tries" && isNumber && v >= 1 && v <= 9) tries = v;
        else if (a == "--seed" && isNumber && v >= 0) seed = v;
        else if (a == "--timeout" && isNumber && v > 0) timeout = v;
        else return usage();
    }
    if (argc % 2 == 0 || players + watchers > net::kMaxPeers) return usage();
    const auto target = net::relayTarget(relayText, spindle::kBuiltInRelay);
    if (!target) return usage();
    net::Endpoint relay = net::webSocketRelayEndpoint();
    std::string relayName = target->ws ? target->ws->toString() : "";
    if (target->udp) {
        const auto found = net::resolveNow(target->udp->host, target->udp->port);
        if (!found.ok) {
            std::fprintf(stderr, "%s\n", found.error.c_str());
            return 2;
        }
        relay = found.endpoints.front();
        relayName = relay.toString();
    }
    const std::string build = std::format("{}+e2e", SPINDLE_VERSION_STRING);

    std::vector<std::unique_ptr<Player>> ps;
    const long devices = players + watchers;
    for (long i = 0; i < devices; ++i) {
        auto p = std::make_unique<Player>();
        if (target->ws) {
            net::WebSocketOptions o;
            o.url = *target->ws;
            o.caFile = caFile;
            o.userAgent = std::format("spindle_net_e2e/{}", SPINDLE_VERSION_STRING);
            p->transport = std::make_unique<net::WebSocketTransport>(o);
        } else {
            net::UdpSocket socket;
            if (!socket.open(relay.kind)) {
                std::fprintf(stderr, "socket: %s\n", socket.error().c_str());
                return 2;
            }
            p->transport = std::make_unique<net::UdpTransport>(std::move(socket));
        }
        p->levels = std::make_unique<gameplay::CachingLevelProvider>(p->script);
        net::ClientConfig c;
        c.relay = relay;
        if (target->ws) c.inputSendUs = net::kWebSocketInputSendUs;
        c.build = build;
        c.name = i < players ? std::format("E2E{}", i + 1) : std::format("E2EW{}", i - players + 1);
        c.hasher = &hashOf;
        c.seed = static_cast<std::uint64_t>(seed * 131 + i);
        p->client = std::make_unique<net::OnlineClient>(*p->transport, c);
        ps.push_back(std::move(p));
    }
    net::OnlineClient& host = *ps[0]->client;

    gameplay::MatchConfig config;
    config.tries = static_cast<int>(tries);
    config.seed = static_cast<std::uint32_t>(seed);
    net::MatchSetup setup;
    bool started = false, joined = false;
    const std::uint64_t begin = nowUs();
    std::uint64_t nextTick = begin;
    constexpr std::uint64_t kTickUs = 1'000'000 / gameplay::geom::kTickRate;
    host.host(begin);
    std::printf("relay %s\n", relayName.c_str());
    // Why a WebSocket relay could not be reached, if it could not.
    const auto connectionProblems = [&] {
        for (std::size_t i = 0; i < ps.size(); ++i)
            if (const auto* ws = dynamic_cast<const net::WebSocketTransport*>(ps[i]->transport.get()))
                if (const std::string e = ws->lastError(); !e.empty()) std::printf("device %zu: %s\n", i, e.c_str());
    };
    for (;;) {
        const std::uint64_t now = nowUs();
        if (now - begin > static_cast<std::uint64_t>(timeout) * 1'000'000) {
            std::printf("FAIL: timed out\n");
            connectionProblems();
            return 1;
        }
        for (auto& p : ps) {
            p->client->update(now);
            for (const auto& e : p->client->takeEvents()) {
                if (e.type == net::ClientEventType::Closed) {
                    std::printf("FAIL: a device closed (reason %d)\n", static_cast<int>(p->client->closeReason()));
                    connectionProblems();
                    return 1;
                }
                if (e.type == net::ClientEventType::StartReceived) p->client->acceptStart(*p->levels);
            }
        }
        if (!joined && host.state() == net::ClientState::Lobby) {
            std::printf("room %s\n", host.code().c_str());
            for (std::size_t i = 1; i < ps.size(); ++i) {
                if (static_cast<long>(i) < players) ps[i]->client->join(host.code(), now);
                else ps[i]->client->watch(host.code(), now);
            }
            joined = true;
        }
        bool watchersIn = host.roster().watching() == static_cast<int>(watchers);
        for (std::size_t i = static_cast<std::size_t>(players); i < ps.size(); ++i) watchersIn = watchersIn && ps[i]->client->watchAccepted();
        if (joined && !started && host.roster().humans() == static_cast<int>(players) && watchersIn) {
            net::MatchSpec spec;
            spec.config = config;
            for (int s = 0; s < kMaxStations; ++s)
                if (host.roster().seats[static_cast<std::size_t>(s)].kind == net::SeatKind::Human)
                    setup.participants.push_back({s, gameplay::ParticipantKind::Human});
            setup.build = build;
            setup.config = config;
            setup = *net::decodeSetup(net::encodeSetup(setup));
            if (!host.startMatch(spec, *ps[0]->levels)) {
                std::printf("FAIL: could not start\n");
                return 1;
            }
            started = true;
            nextTick = now;
        }
        if (started) {
            while (nextTick <= now) {
                for (auto& p : ps) {
                    net::OnlineClient& c = *p->client;
                    if (c.state() != net::ClientState::InMatch) continue;
                    std::array<int, kMaxStations> in{};
                    for (int s = 0; s < kMaxStations; ++s) in[static_cast<std::size_t>(s)] = pressFor(s, c.session()->tick(), static_cast<std::uint64_t>(seed));
                    p->last = c.stepMatch(in);
                    if (p->last == net::StepResult::Desynced) {
                        std::printf("FAIL: out of sync at tick %llu\n", static_cast<unsigned long long>(c.session()->desyncTick()));
                        return 1;
                    }
                }
                nextTick += kTickUs;
            }
            bool over = true;
            for (auto& p : ps) over = over && p->last == net::StepResult::Over;
            if (over) break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }

    const std::uint64_t expected = replayHash(setup, *host.session());
    bool same = true;
    for (std::size_t i = 0; i < ps.size(); ++i) {
        const net::OnlineClient& c = *ps[i]->client;
        const net::RollbackSession& s = *c.session();
        const std::uint64_t h = hashOf(s.match());
        same = same && h == expected && !s.desynced();
        const auto ping = i == 0 ? c.pingMs(1) : c.pingMs(0);
        std::printf("%s %zu: tick %llu hash %016llx rollbacks %llu deepest %llu skipped %llu ping %s ms\n", c.watching() ? "watcher" : "device", i,
                    static_cast<unsigned long long>(s.tick()), static_cast<unsigned long long>(h), static_cast<unsigned long long>(s.stats().rollbacks),
                    static_cast<unsigned long long>(s.stats().deepest), static_cast<unsigned long long>(c.skippedTicks()),
                    ping ? std::to_string(*ping).c_str() : "?");
    }
    std::printf("offline replay hash %016llx\n%s\n", static_cast<unsigned long long>(expected), same ? "PASS" : "FAIL");
    // Leave the room cleanly, and give the relay the datagrams (a WebSocket sends its LEAVE as it closes).
    for (auto& p : ps) p->client->leave();
    return same ? 0 : 1;
}
