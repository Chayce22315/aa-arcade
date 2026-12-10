// libFuzzer harness for everything spindle reads off the network: relay packets, peer packets, lobby
// messages and match setups, plus the relay's room logic and the reliable channel fed with whatever
// decodes. Build with -DSPINDLE_BUILD_FUZZERS=ON (clang), then run e.g.
//   build/fuzz/net_protocol_fuzz -max_total_time=180 -max_len=600

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <span>
#include <string_view>
#include <vector>

#include "net/Lobby.hpp"
#include "net/Protocol.hpp"
#include "net/ReliableChannel.hpp"
#include "relay/RelayRooms.hpp"

using namespace spindle;

namespace {

void require(bool ok) {
    if (!ok) std::abort();
}

// Decoding what we encoded gives back the same packet, and the encoding is stable.
void relayRoundTrip(std::span<const std::uint8_t> data) {
    const auto p = net::decodeRelay(data);
    if (!p) return;
    const auto wire = net::encodeRelay(*p);
    const auto again = net::decodeRelay(wire);
    require(again.has_value());
    require(net::encodeRelay(*again) == wire);
}

void peerRoundTrip(std::span<const std::uint8_t> data, net::ReliableChannel& channel) {
    const auto p = net::decodePeer(data);
    if (!p) return;
    const auto wire = net::encodePeer(*p);
    const auto again = net::decodePeer(wire);
    require(again.has_value());
    require(net::encodePeer(*again) == wire);
    channel.onPacket(*p);
    std::vector<net::PeerPacket> out;
    channel.poll(0, out);
    while (channel.receive()) {
    }
}

void lobbyRoundTrip(std::span<const std::uint8_t> data) {
    const auto m = net::decodeLobby(data);
    if (!m) return;
    const auto wire = net::encodeLobby(*m);
    const auto again = net::decodeLobby(wire);
    require(again.has_value());
    require(net::encodeLobby(*again) == wire);
    if (m->type == net::LobbyType::Start) (void)net::decodeSetup(m->start.setup);
}

std::uint64_t counter = 0;

} // namespace

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* bytes, std::size_t size) {
    const std::span<const std::uint8_t> data(bytes, size);
    relayRoundTrip(data);
    net::ReliableChannel channel;
    peerRoundTrip(data, channel);
    lobbyRoundTrip(data);
    (void)net::decodeSetup(std::string_view(reinterpret_cast<const char*>(bytes), size));

    // The relay, fed the input as a stream of datagrams (a length byte before each), from a few
    // addresses: it must never crash, and never answer a stranger with more than it was sent.
    static relay::RelayRooms rooms([] { return ++counter * 0x9E3779B97F4A7C15ULL; });
    std::vector<relay::Outgoing> out;
    std::size_t pos = 0;
    std::uint64_t now = counter * 1000;
    while (pos < size) {
        const std::size_t len = std::min<std::size_t>(bytes[pos], size - pos - 1);
        const auto packet = data.subspan(pos + 1, len);
        const net::Endpoint from = net::Endpoint::ipv4(10, 0, 0, static_cast<std::uint8_t>(len % 7), static_cast<std::uint16_t>(1000 + len % 3));
        const bool stranger = rooms.peerCount() == 0;
        rooms.receive(from, packet, now, out);
        for (const relay::Outgoing& o : out)
            if (stranger && o.to == from) require(o.data.size() <= packet.size());
        out.clear();
        now += 50'000;
        pos += 1 + len;
    }
    rooms.tick(now, out);
    if (rooms.roomCount() > 64) rooms.shutdown(out); // keep the fuzzer's memory bounded
    return 0;
}
