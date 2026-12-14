// spindle_relay: the UDP relay online play goes through (docs/ONLINE.md "Hosting a relay").
//
//   spindle_relay [--port 47100] [--bind ADDRESS] [--max-rooms N] [--stats-seconds N]
//
// SPINDLE_RELAY_BIND in the environment sets the default for --bind (containers set it there).
//
// It keeps rooms in memory only and logs counts, never addresses, room codes or payloads.
//
// Linux and Windows. On Windows it stops on Ctrl+C, Ctrl+Break, closing its window, signing out or
// shutting down, and tells every room first in each case.

#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <format>
#include <random>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#if defined(_WIN32)
#include <windows.h>
#include <bcrypt.h>
#elif defined(__linux__)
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

static_assert(std::atomic<bool>::is_always_lock_free, "the stop flags are set from a signal handler");
std::atomic<bool> gStop{false};
std::atomic<bool> gStopped{false}; // the goodbyes are sent (Windows' close handler waits for it)

#if defined(_WIN32)
// Runs on a thread of its own. Closing the window, signing out and shutting down end the process as
// soon as this returns, so those wait for the main loop's goodbyes (Windows allows about 5 s).
BOOL WINAPI onConsoleEvent(DWORD event) {
    gStop = true;
    if (event == CTRL_CLOSE_EVENT || event == CTRL_LOGOFF_EVENT || event == CTRL_SHUTDOWN_EVENT)
        for (int i = 0; i < 60 && !gStopped; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(50));
    return TRUE;
}

// Started by double-clicking it (the console is its own): keep the window open on an error so it can
// be read.
void holdWindowOnError() {
    DWORD ids[2];
    if (GetConsoleProcessList(ids, 2) != 1) return;
    std::fputs("press Enter to close this window\n", stderr);
    std::getchar();
}
#else
void onSignal(int) { gStop = true; }
void holdWindowOnError() {}
#endif

std::uint64_t osRandom() {
    std::uint64_t v = 0;
#if defined(_WIN32)
    if (BCryptGenRandom(nullptr, reinterpret_cast<PUCHAR>(&v), static_cast<ULONG>(sizeof v), BCRYPT_USE_SYSTEM_PREFERRED_RNG) >= 0) return v;
#elif defined(__linux__)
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
               "  --bind  the local address to listen on: :: (default, IPv6 and IPv4), 0.0.0.0, 127.0.0.1 (this\n"
               "          machine only, behind a tunnel such as playit.gg), or a host name such as\n"
               "          fly-global-services; SPINDLE_RELAY_BIND sets the default\n",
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

int run(int argc, char** argv) {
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

#if defined(_WIN32)
    SetConsoleCtrlHandler(onConsoleEvent, TRUE);
#else
    std::signal(SIGINT, onSignal);
    std::signal(SIGTERM, onSignal);
#endif

    relay::RelayLimits limits;
    limits.maxRooms = opt.maxRooms;
    relay::RelayRooms rooms(osRandom, limits);
    log(std::format("spindle {} relay, protocol {}, listening on {} port {}", SPINDLE_VERSION_STRING, net::kProtocolVersion, opt.bind, opt.port));
#if defined(_WIN32)
    log("leave this window open while people play; Ctrl+C or closing it stops the relay");
#endif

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
    gStopped = true;
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    const int code = run(argc, argv);
    if (code != 0) holdWindowOnError();
    return code;
}
