#include "net/RelayProbe.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <format>
#include <mutex>
#include <thread>

#include "net/Protocol.hpp"
#include "net/WebSocketTransport.hpp"

namespace spindle::net {

struct RelayProbe::Shared {
    std::mutex mutex;
    RelayCheck check;
    std::atomic<bool> stop{false};
};

namespace {

using Clock = std::chrono::steady_clock;

double msSince(Clock::time_point t) { return std::chrono::duration<double, std::milli>(Clock::now() - t).count(); }

void checkUdp(const HostPort& relay, RelayCheck& out, const std::atomic<bool>& stop) {
    const Clock::time_point lookup = Clock::now();
    const ResolveResult found = resolveNow(relay.host, relay.port);
    out.dnsMs = msSince(lookup);
    if (!found.ok || found.endpoints.empty()) {
        out.error = found.error.empty() ? "could not look up " + relay.host : found.error;
        return;
    }
    const Endpoint to = found.endpoints.front();
    UdpSocket socket;
    if (!socket.open(to.kind)) {
        out.error = socket.error().empty() ? std::string("could not open a UDP socket") : socket.error();
        return;
    }
    // A ping with no room's token: the relay answers it (with "not in a room"), which is all we need.
    for (int i = 0; i < kRelayPings && !stop; ++i) {
        RelayPacket ping;
        ping.type = RelayType::Ping;
        ping.token = 0;
        ping.stamp = static_cast<std::uint32_t>(i + 1);
        const Clock::time_point sent = Clock::now();
        if (!socket.sendTo(to, encodeRelay(ping))) {
            out.error = socket.error().empty() ? std::string("sending failed") : socket.error();
            return;
        }
        bool answered = false;
        while (!answered && !stop && msSince(sent) < kRelayPingTimeoutMs) {
            const int left = std::max(1, kRelayPingTimeoutMs - static_cast<int>(msSince(sent)));
            if (!socket.wait(std::min(left, 100))) continue;
            while (auto d = socket.receiveFrom()) {
                if (d->from != to) continue;
                const double rtt = msSince(sent);
                out.pingMs = out.pingMs ? std::min(*out.pingMs, rtt) : rtt;
                ++out.pingReplies;
                answered = true;
                break;
            }
        }
    }
    if (out.pingReplies == 0 && out.error.empty()) out.error = "no answer from the relay (is UDP blocked on this network?)";
}

void checkWebSocket(const WsUrl& url, const std::string& userAgent, RelayCheck& out, const std::atomic<bool>& stop) {
    const Clock::time_point lookup = Clock::now();
    const ResolveResult found = resolveNow(url.host, url.port);
    out.dnsMs = msSince(lookup);
    if (!found.ok) {
        out.error = found.error.empty() ? "could not look up " + url.host : found.error;
        return;
    }
    WebSocketOptions options;
    options.url = url;
    options.userAgent = userAgent;
    const WsProbeTimes t = probeWebSocketRelay(options, stop);
    out.httpStatus = t.status;
    if (!t.ok) {
        out.error = t.error;
        return;
    }
    out.handshakeMs = t.connectMs + t.tlsMs + t.replyMs;
}

} // namespace

std::string describeRelay(const RelayTarget& target) {
    if (target.ws) return target.ws->toString();
    if (target.udp) {
        const bool v6 = target.udp->host.find(':') != std::string::npos;
        return std::format("udp {}{}{}:{}", v6 ? "[" : "", target.udp->host, v6 ? "]" : "", target.udp->port);
    }
    return "none";
}

RelayProbe::~RelayProbe() {
    if (shared_) shared_->stop = true;
}

bool RelayProbe::running() const {
    if (!shared_) return false;
    const std::lock_guard<std::mutex> lock(shared_->mutex);
    return shared_->check.state == RelayCheck::State::Running;
}

RelayCheck RelayProbe::check() const {
    RelayCheck c;
    if (shared_) {
        const std::lock_guard<std::mutex> lock(shared_->mutex);
        c = shared_->check;
    }
    c.lastError = c.error.empty() ? lastError_ : c.error;
    return c;
}

void RelayProbe::start(const RelayTarget& target, std::string userAgent) {
    if (running()) return;
    if (shared_) {
        const std::lock_guard<std::mutex> lock(shared_->mutex);
        if (!shared_->check.error.empty()) lastError_ = shared_->check.error;
    }
    auto shared = std::make_shared<Shared>();
    shared->check.state = RelayCheck::State::Running;
    shared->check.relay = describeRelay(target);
    shared->check.webSocket = target.ws.has_value();
    shared_ = shared;
    // Detached: the thread owns its state, so leaving the page (or the game) never waits on a slow network.
    std::thread([shared, target, agent = std::move(userAgent)] {
        RelayCheck result;
        result.relay = describeRelay(target);
        result.webSocket = target.ws.has_value();
        if (target.ws)
            checkWebSocket(*target.ws, agent, result, shared->stop);
        else if (target.udp)
            checkUdp(*target.udp, result, shared->stop);
        else
            result.error = "no relay is set";
        result.ok = result.error.empty();
        result.state = RelayCheck::State::Done;
        const std::lock_guard<std::mutex> lock(shared->mutex);
        shared->check = std::move(result);
    }).detach();
}

} // namespace spindle::net
