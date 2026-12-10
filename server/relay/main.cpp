// spindle_relay: the UDP relay online play goes through (docs/ONLINE.md "Hosting a relay").
//
//   spindle_relay [--port 47100] [--bind ADDRESS] [--max-rooms N] [--stats-seconds N]
//
// SPINDLE_RELAY_BIND in the environment sets the default for --bind (containers set it there).
//
// It keeps rooms in memory only and logs counts, never addresses, room codes or payloads.

#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <format>
#include <random>
#include <string>
#include <string_view>
#include <vector>

#if defined(__linux__)
#include <sys/random.h>
#endif

#include "net/UdpSocket.hpp"
#include "relay/RelayRooms.hpp"
#include "spindle/Version.hpp"

namespace {

using namespace spindle;

constexpr std::uint64_t kTickEveryUs = 250'000;
constexpr int kWaitMs = 50;
constexpr int kMaxBurst = 4096; // datagrams handled before the timers run again

volatile std::sig_atomic_t gStop = 0;
void onSignal(int) { gStop = 1; }

std::uint64_t osRandom() {
#if defined(__linux__)
    std::uint64_t v = 0;
    if (getrandom(&v, sizeof v, 0) == static_cast<ssize_t>(sizeof v)) return v;
#endif
    static std::random_device device;
    const std::uint64_t high = device();
    return (high << 32) | device();
}

void log(const std::string& line) {
    std::fputs(("spindle_relay: " + line + "\n").c_str(), stdout);
    std::fflush(stdout);
}

struct Options {
    std::string bind = "::";
    std::uint16_t port = net::kDefaultRelayPort;
    int maxRooms = relay::kDefaultMaxRooms;
    int statsSeconds = 60;
};

bool number(const char* text, long lo, long hi, long& out) {
    char* end = nullptr;
    out = std::strtol(text, &end, 10);
    return end && *end == '\0' && end != text && out >= lo && out <= hi;
}

int usage(int code) {
    std::fputs("usage: spindle_relay [--port 47100] [--bind ADDRESS] [--max-rooms N] [--stats-seconds N]\n"
               "  --bind  the local address to listen on: :: (default, IPv6 and IPv4), 0.0.0.0, or a host name\n"
               "          such as fly-global-services; SPINDLE_RELAY_BIND sets the default\n",
               code == 0 ? stdout : stderr);
    return code;
}

std::uint64_t nowUs() {
    return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
}

std::string statsLine(const relay::RelayRooms& rooms) {
    const relay::RelayStats& s = rooms.stats();
    return std::format("rooms={} players={} packets={} forwarded={} bytes={} malformed={} limited={} created={} closed={} joins={} refused={} timeouts={}",
                       rooms.roomCount(), rooms.peerCount(), s.packetsIn, s.forwarded, s.bytesForwarded, s.malformed, s.rateLimited, s.roomsCreated,
                       s.roomsClosed, s.joins, s.refusedJoins, s.timeouts);
}

} // namespace

int main(int argc, char** argv) {
    Options opt;
#if defined(_MSC_VER)
#pragma warning(suppress : 4996)
#endif
    if (const char* bind = std::getenv("SPINDLE_RELAY_BIND"); bind && *bind) opt.bind = bind;
    for (int i = 1; i < argc; ++i) {
        const std::string_view a = argv[i];
        long v = 0;
        if (a == "--help" || a == "-h") return usage(0);
        if (i + 1 >= argc) return usage(2);
        const char* value = argv[++i];
        if (a == "--port" && number(value, 1, 65535, v)) opt.port = static_cast<std::uint16_t>(v);
        else if (a == "--bind") opt.bind = value;
        else if (a == "--max-rooms" && number(value, 1, 1'000'000, v)) opt.maxRooms = static_cast<int>(v);
        else if (a == "--stats-seconds" && number(value, 1, 86'400, v)) opt.statsSeconds = static_cast<int>(v);
        else return usage(2);
    }

    net::Endpoint local;
    bool dualStack = false;
    if (opt.bind == "::") {
        local.kind = net::Endpoint::Kind::Ipv6;
        dualStack = true;
    } else if (opt.bind == "0.0.0.0") {
        local.kind = net::Endpoint::Kind::Ipv4;
    } else {
        const auto found = net::resolveNow(opt.bind, opt.port);
        if (!found.ok) {
            log("cannot use --bind " + opt.bind + ": " + found.error);
            return 1;
        }
        local = found.endpoints.front();
    }
    local.port = opt.port;
    net::UdpSocket socket;
    bool listening = socket.bind(local, dualStack);
    if (!listening && dualStack) {
        // No IPv6 here (Docker's default network, for one): IPv4 alone.
        log(std::format("no IPv6 ({}), listening on IPv4 only", socket.error()));
        opt.bind = "0.0.0.0";
        local = net::Endpoint{};
        local.kind = net::Endpoint::Kind::Ipv4;
        local.port = opt.port;
        listening = socket.bind(local, false);
    }
    if (!listening) {
        log(std::format("cannot listen on {} port {}: {}", opt.bind, opt.port, socket.error()));
        return 1;
    }

    std::signal(SIGINT, onSignal);
    std::signal(SIGTERM, onSignal);

    relay::RelayLimits limits;
    limits.maxRooms = opt.maxRooms;
    relay::RelayRooms rooms(osRandom, limits);
    log(std::format("spindle {} relay, protocol {}, listening on {} port {}", SPINDLE_VERSION_STRING, net::kProtocolVersion, opt.bind, opt.port));

    std::vector<relay::Outgoing> out;
    std::uint64_t lastTick = nowUs(), lastStats = lastTick;
    const std::uint64_t statsEvery = static_cast<std::uint64_t>(opt.statsSeconds) * 1'000'000;
    while (!gStop) {
        socket.wait(kWaitMs);
        std::uint64_t now = nowUs();
        for (int n = 0; n < kMaxBurst; ++n) {
            auto d = socket.receiveFrom();
            if (!d) break;
            rooms.receive(d->from, d->data, now, out);
            for (const relay::Outgoing& o : out) socket.sendTo(o.to, o.data);
            out.clear();
        }
        now = nowUs();
        if (now - lastTick >= kTickEveryUs) {
            rooms.tick(now, out);
            for (const relay::Outgoing& o : out) socket.sendTo(o.to, o.data);
            out.clear();
            lastTick = now;
        }
        if (now - lastStats >= statsEvery) {
            log(statsLine(rooms));
            lastStats = now;
        }
    }
    rooms.shutdown(out);
    for (const relay::Outgoing& o : out) socket.sendTo(o.to, o.data);
    log("stopping: " + statsLine(rooms));
    return 0;
}
