#include "Test.hpp"

#include <cstdint>
#include <vector>

#include "config/IniDocument.hpp"
#include "config/Settings.hpp"
#include "gameplay/Match.hpp"
#include "net/Protocol.hpp"
#include "net/RelayAddress.hpp"
#include "net/SimNetwork.hpp"
#include "net/UdpSocket.hpp"
#include "net/Wire.hpp"
#include "spindle/Version.hpp"

using namespace spindle::net;

static_assert(kWireStations == spindle::gameplay::kMaxStations);

namespace {

std::vector<std::uint8_t> bytesOf(std::initializer_list<int> v) {
    std::vector<std::uint8_t> out;
    for (int b : v) out.push_back(static_cast<std::uint8_t>(b));
    return out;
}

RelayPacket roundTrip(const RelayPacket& p) {
    const auto wire = encodeRelay(p);
    const auto back = decodeRelay(wire);
    REQUIRE(back.has_value());
    return *back;
}

PeerPacket roundTrip(const PeerPacket& p) {
    const auto wire = encodePeer(p);
    const auto back = decodePeer(wire);
    REQUIRE(back.has_value());
    return *back;
}

InputsPacket sampleInputs() {
    InputsPacket in;
    in.epoch = 3;
    in.tick = 123456;
    in.stamp = 98765;
    in.echo = {1, 2, 3, 4};
    in.echoAge = {10, 20, 30, 40};
    in.confirmed = {100, 200, 300, 400};
    in.hasHash = true;
    in.hashTick = 240;
    in.hash = 0x0123456789ABCDEFULL;
    in.drops = 2;
    in.stations.push_back(StationInput{0, 100, 20, {{0, 1}, {5, 2}, {19, 64}}});
    in.stations.push_back(StationInput{2, 300, 0, {}});
    return in;
}

} // namespace

TEST_CASE(net_byte_reader_never_reads_past_its_input) {
    const auto data = bytesOf({1, 2, 3});
    ByteReader r(data);
    CHECK_EQ(r.u16(), 0x0201);
    CHECK(r.ok());
    CHECK_EQ(r.u32(), 0u); // only one byte left
    CHECK(!r.ok());
    CHECK_EQ(r.u8(), 0); // stays failed
    CHECK(!r.done());

    ByteWriter w;
    w.u64(0x1122334455667788ULL);
    w.str16("abc");
    ByteReader r2(w.data());
    CHECK_EQ(r2.u64(), 0x1122334455667788ULL);
    CHECK_EQ(r2.str16(2), std::string()); // longer than allowed
    CHECK(!r2.ok());
    ByteReader r3(w.data());
    r3.u64();
    CHECK_EQ(r3.str16(3), std::string("abc"));
    CHECK(r3.done());
}

TEST_CASE(net_room_codes) {
    CHECK(validRoomCode("BCDFGH"));
    CHECK(!validRoomCode("BCDFG"));
    CHECK(!validRoomCode("BCDFGHJ"));
    CHECK(!validRoomCode("BCDFGA")); // vowel
    CHECK(!validRoomCode("bcdfgh"));
    CHECK_EQ(normalizeRoomCode("kqx-zt b"), std::string("KQXZTB"));
    CHECK_EQ(normalizeRoomCode("KQXZTBB"), std::string());
    CHECK_EQ(normalizeRoomCode("KQXZT1"), std::string());
    CHECK_EQ(normalizeRoomCode(""), std::string());
    CHECK_EQ(kCodeAlphabet.size(), 20u);
}

TEST_CASE(net_relay_packets_round_trip) {
    RelayPacket create;
    create.type = RelayType::Create;
    create.nonce = 77;
    CHECK_EQ(encodeRelay(create).size(), kHandshakeSize);
    CHECK_EQ(roundTrip(create).nonce, 77u);

    RelayPacket join;
    join.type = RelayType::Join;
    join.nonce = 5;
    join.code = "QWRTZP";
    CHECK_EQ(encodeRelay(join).size(), kHandshakeSize);
    CHECK_EQ(roundTrip(join).code, std::string("QWRTZP"));

    RelayPacket joined;
    joined.type = RelayType::Joined;
    joined.nonce = 5;
    joined.code = "QWRTZP";
    joined.token = 0xDEADBEEFCAFEF00DULL;
    joined.index = 2;
    joined.peers = 0b0111;
    joined.host = 0;
    const RelayPacket j = roundTrip(joined);
    CHECK_EQ(j.token, joined.token);
    CHECK_EQ(j.index, 2);
    CHECK_EQ(j.peers, 0b0111);
    CHECK(encodeRelay(joined).size() <= kHandshakeSize); // never bigger than the request

    RelayPacket err;
    err.type = RelayType::Error;
    err.nonce = 9;
    err.error = RelayError::RoomFull;
    CHECK(roundTrip(err).error == RelayError::RoomFull);
    CHECK(encodeRelay(err).size() <= kHandshakeSize);

    RelayPacket data;
    data.type = RelayType::Data;
    data.token = 42;
    data.toMask = 0b1010;
    data.payload = bytesOf({1, 2, 3});
    const RelayPacket d = roundTrip(data);
    CHECK_EQ(d.toMask, 0b1010);
    CHECK(d.payload == data.payload);

    RelayPacket relayed;
    relayed.type = RelayType::Relayed;
    relayed.index = 3;
    relayed.payload = bytesOf({9});
    CHECK_EQ(roundTrip(relayed).index, 3);

    RelayPacket ping;
    ping.type = RelayType::Ping;
    ping.token = 1;
    ping.stamp = 1234;
    CHECK_EQ(roundTrip(ping).stamp, 1234u);

    RelayPacket pong;
    pong.type = RelayType::Pong;
    pong.stamp = 1234;
    pong.peers = 3;
    pong.host = 1;
    CHECK_EQ(roundTrip(pong).host, 1);

    RelayPacket update;
    update.type = RelayType::RoomUpdate;
    update.peers = 1;
    update.closed = RoomClose::HostLeft;
    CHECK(roundTrip(update).closed == RoomClose::HostLeft);

    RelayPacket leave;
    leave.type = RelayType::Leave;
    leave.token = 99;
    CHECK_EQ(roundTrip(leave).token, 99u);
}

TEST_CASE(net_relay_decoder_rejects_malformed_packets) {
    RelayPacket data;
    data.type = RelayType::Data;
    data.token = 42;
    data.toMask = 1;
    data.payload = bytesOf({1, 2, 3});
    auto wire = encodeRelay(data);

    CHECK(!decodeRelay({}).has_value());
    CHECK(!decodeRelay(bytesOf({'S', 'N', 1})).has_value());
    auto badMagic = wire;
    badMagic[0] = 'X';
    CHECK(!decodeRelay(badMagic).has_value());
    auto badVersion = wire;
    badVersion[2] = 2;
    CHECK(!decodeRelay(badVersion).has_value());
    CHECK(peekRelayHeader(badVersion).has_value()); // ... but the header still reads, for the BadVersion reply
    auto badType = wire;
    badType[3] = 200;
    CHECK(!decodeRelay(badType).has_value());
    auto badMask = wire;
    badMask[12] = 0x10;
    CHECK(!decodeRelay(badMask).has_value());

    RelayPacket empty = data;
    empty.payload.clear();
    CHECK(!decodeRelay(encodeRelay(empty)).has_value()); // nothing to forward
    RelayPacket huge = data;
    huge.payload.assign(kMaxPayload + 1, 7);
    CHECK(!decodeRelay(encodeRelay(huge)).has_value());
    RelayPacket max = data;
    max.payload.assign(kMaxPayload, 7);
    CHECK(decodeRelay(encodeRelay(max)).has_value());

    RelayPacket create;
    create.type = RelayType::Create;
    auto shortCreate = encodeRelay(create);
    shortCreate.resize(kHandshakeSize - 1);
    CHECK(!decodeRelay(shortCreate).has_value()); // unpadded requests are refused (amplification)

    RelayPacket join;
    join.type = RelayType::Join;
    join.code = "QWRTZP";
    auto badCode = encodeRelay(join);
    badCode[8] = 'A';
    CHECK(!decodeRelay(badCode).has_value());

    RelayPacket ping;
    ping.type = RelayType::Ping;
    auto trailing = encodeRelay(ping);
    trailing.push_back(0);
    CHECK(!decodeRelay(trailing).has_value());
    auto truncated = encodeRelay(ping);
    truncated.pop_back();
    CHECK(!decodeRelay(truncated).has_value());

    RelayPacket joined;
    joined.type = RelayType::Joined;
    joined.code = "QWRTZP";
    joined.index = 4; // no such slot
    CHECK(!decodeRelay(encodeRelay(joined)).has_value());

    RelayPacket err;
    err.type = RelayType::Error;
    auto badError = encodeRelay(err);
    badError.back() = 99;
    CHECK(!decodeRelay(badError).has_value());

    // Every truncation of every fixed-size packet fails cleanly (DATA's payload is variable, so only
    // cuts into its fixed part do).
    for (const auto& p : {data, create, join, ping}) {
        const auto full = encodeRelay(p);
        const std::size_t fixed = p.type == RelayType::Data ? kDataOverhead + 1 : full.size();
        for (std::size_t n = 0; n < fixed; ++n) {
            const std::vector<std::uint8_t> cut(full.begin(), full.begin() + static_cast<std::ptrdiff_t>(n));
            CHECK(!decodeRelay(cut).has_value());
        }
    }
}

TEST_CASE(net_peer_packets_round_trip) {
    PeerPacket rel;
    rel.type = PeerType::Reliable;
    rel.fragment.seq = 17;
    rel.fragment.last = true;
    rel.fragment.ack = 4;
    rel.fragment.data = bytesOf({5, 6, 7});
    const PeerPacket r = roundTrip(rel);
    CHECK_EQ(r.fragment.seq, 17u);
    CHECK(r.fragment.last);
    CHECK_EQ(r.fragment.ack, 4u);
    CHECK(r.fragment.data == rel.fragment.data);

    PeerPacket ack;
    ack.type = PeerType::Ack;
    ack.ack = 33;
    CHECK_EQ(roundTrip(ack).ack, 33u);

    PeerPacket ping;
    ping.type = PeerType::Pong;
    ping.stamp = 5;
    CHECK_EQ(roundTrip(ping).stamp, 5u);

    PeerPacket in;
    in.type = PeerType::Inputs;
    in.inputs = sampleInputs();
    const auto wire = encodePeer(in);
    CHECK_EQ(wire.size(), kInputsFixedSize + encodedSize(in.inputs.stations[0]) + encodedSize(in.inputs.stations[1]));
    CHECK(roundTrip(in).inputs == in.inputs);
}

TEST_CASE(net_peer_decoder_rejects_malformed_inputs) {
    const auto encode = [](const InputsPacket& in) {
        PeerPacket p;
        p.type = PeerType::Inputs;
        p.inputs = in;
        return encodePeer(p);
    };
    CHECK(decodePeer(encode(sampleInputs())).has_value());

    InputsPacket dupStation = sampleInputs();
    dupStation.stations[1].station = 0;
    CHECK(!decodePeer(encode(dupStation)).has_value());

    InputsPacket badStation = sampleInputs();
    badStation.stations[1].station = 4;
    CHECK(!decodePeer(encode(badStation)).has_value());

    InputsPacket longSpan = sampleInputs();
    longSpan.stations[1].length = static_cast<std::uint16_t>(kMaxInputSpan + 1);
    CHECK(!decodePeer(encode(longSpan)).has_value());

    InputsPacket offsetPastEnd = sampleInputs();
    offsetPastEnd.stations[0].presses.back().offset = 20;
    CHECK(!decodePeer(encode(offsetPastEnd)).has_value());

    InputsPacket unordered = sampleInputs();
    unordered.stations[0].presses[1].offset = 0;
    CHECK(!decodePeer(encode(unordered)).has_value());

    InputsPacket zeroCount = sampleInputs();
    zeroCount.stations[0].presses[0].count = 0;
    CHECK(!decodePeer(encode(zeroCount)).has_value());

    InputsPacket tooMany = sampleInputs();
    tooMany.stations[0].presses[0].count = kMaxPressesPerTick + 1;
    CHECK(!decodePeer(encode(tooMany)).has_value());

    InputsPacket wrap = sampleInputs();
    wrap.stations[0].start = 0xFFFFFFF0u;
    CHECK(!decodePeer(encode(wrap)).has_value());

    auto badHash = encode(sampleInputs());
    badHash[1 + 2 + 4 + 4 + kMaxPeers * 6 + kWireStations * 4] = 2;
    CHECK(!decodePeer(badHash).has_value());

    const auto full = encode(sampleInputs());
    for (std::size_t n = 0; n < full.size(); ++n) {
        const std::vector<std::uint8_t> cut(full.begin(), full.begin() + static_cast<std::ptrdiff_t>(n));
        CHECK(!decodePeer(cut).has_value());
    }
    auto trailing = full;
    trailing.push_back(1);
    CHECK(!decodePeer(trailing).has_value());

    PeerPacket rel;
    rel.type = PeerType::Reliable;
    rel.fragment.data.assign(kMaxFragmentData + 1, 1);
    CHECK(!decodePeer(encodePeer(rel)).has_value());
    rel.fragment.data.clear();
    CHECK(!decodePeer(encodePeer(rel)).has_value());

    CHECK(!decodePeer(bytesOf({0})).has_value());
    CHECK(!decodePeer(bytesOf({99, 1, 2})).has_value());
    CHECK(!decodePeer(std::vector<std::uint8_t>(kMaxPayload + 1, 4)).has_value());
}

TEST_CASE(net_split_host_port) {
    auto hp = splitHostPort("relay.example.org:47100");
    REQUIRE(hp.has_value());
    CHECK_EQ(hp->host, std::string("relay.example.org"));
    CHECK_EQ(hp->port, 47100);
    hp = splitHostPort("relay.example.org");
    REQUIRE(hp.has_value());
    CHECK_EQ(hp->port, 0);
    hp = splitHostPort("[::1]:9000");
    REQUIRE(hp.has_value());
    CHECK_EQ(hp->host, std::string("::1"));
    CHECK_EQ(hp->port, 9000);
    hp = splitHostPort("[2001:db8::7]");
    REQUIRE(hp.has_value());
    CHECK_EQ(hp->port, 0);
    hp = splitHostPort("10.0.0.2:1");
    REQUIRE(hp.has_value());
    CHECK_EQ(hp->host, std::string("10.0.0.2"));

    CHECK(!splitHostPort("").has_value());
    CHECK(!splitHostPort(":47100").has_value());
    CHECK(!splitHostPort("host:").has_value());
    CHECK(!splitHostPort("host:0").has_value());
    CHECK(!splitHostPort("host:65536").has_value());
    CHECK(!splitHostPort("host:12ab").has_value());
    CHECK(!splitHostPort("::1").has_value()); // bare IPv6 needs brackets
    CHECK(!splitHostPort("[::1").has_value());
    CHECK(!splitHostPort("[::1]x").has_value());
    CHECK(!splitHostPort("bad host:1").has_value());
    CHECK(!splitHostPort("a/b").has_value());
}

TEST_CASE(net_endpoint_text) {
    CHECK_EQ(Endpoint::ipv4(127, 0, 0, 1, 47100).toString(), std::string("127.0.0.1:47100"));
    CHECK_EQ(Endpoint::memory(7).toString(), std::string("mem:7"));
    CHECK_EQ(Endpoint{}.toString(), std::string("none"));
    CHECK(Endpoint::ipv4(1, 2, 3, 4, 5).sameHost(Endpoint::ipv4(1, 2, 3, 4, 6)));
    CHECK(!(Endpoint::ipv4(1, 2, 3, 4, 5) == Endpoint::ipv4(1, 2, 3, 4, 6)));
    CHECK(EndpointHash{}(Endpoint::memory(1)) != EndpointHash{}(Endpoint::memory(2)));
}

TEST_CASE(net_sim_network_latency_and_loss) {
    SimNetwork net(5);
    auto a = net.open(1);
    auto b = net.open(2);
    net.setConditions({.latencyMs = 50.0});
    const auto msg = bytesOf({1, 2, 3});
    CHECK(a->send(b->endpoint(), msg));
    CHECK(!b->receive().has_value());
    net.advanceUs(49'999);
    CHECK(!b->receive().has_value());
    net.advanceUs(1);
    auto got = b->receive();
    REQUIRE(got.has_value());
    CHECK(got->from == a->endpoint());
    CHECK(got->data == msg);

    a->send(Endpoint::memory(99), msg); // nobody there
    CHECK_EQ(net.stats().lost, 1u);

    net.setConditions({.latencyMs = 1.0, .loss = 0.25});
    int arrived = 0;
    for (int i = 0; i < 2000; ++i) a->send(b->endpoint(), msg);
    net.advanceUs(2000);
    while (b->receive()) ++arrived;
    CHECK(arrived > 1400 && arrived < 1600);
}

TEST_CASE(net_sim_network_reorders_and_repeats_exactly) {
    const auto run = [](std::uint64_t seed) {
        SimNetwork net(seed);
        auto a = net.open(1);
        auto b = net.open(2);
        net.setConditions({.latencyMs = 20.0, .jitterMs = 30.0, .loss = 0.1, .reorder = 0.2, .duplicate = 0.05});
        std::vector<int> order;
        for (int i = 0; i < 200; ++i) {
            const std::vector<std::uint8_t> msg = {static_cast<std::uint8_t>(i)};
            a->send(b->endpoint(), msg);
            net.advanceUs(1000);
            while (auto d = b->receive()) order.push_back(d->data[0]);
        }
        net.advanceUs(1'000'000);
        while (auto d = b->receive()) order.push_back(d->data[0]);
        return order;
    };
    const auto first = run(3);
    CHECK(first == run(3));
    CHECK(first != run(4));
    bool outOfOrder = false;
    for (std::size_t i = 1; i < first.size(); ++i) outOfOrder = outOfOrder || first[i] < first[i - 1];
    CHECK(outOfOrder);
}

TEST_CASE(net_sim_network_closed_endpoints_drop_traffic) {
    SimNetwork net(1);
    auto a = net.open(1);
    {
        auto b = net.open(2);
        a->send(b->endpoint(), bytesOf({1}));
    }
    a->send(Endpoint::memory(2), bytesOf({2}));
    CHECK_EQ(net.stats().lost, 1u);
    auto b = net.open(2); // a fresh endpoint starts empty
    CHECK(!b->receive().has_value());
}

TEST_CASE(net_udp_loopback) {
    UdpSocket server;
    REQUIRE(server.bind(Endpoint::ipv4(127, 0, 0, 1, 0), false));
    const Endpoint where = server.localEndpoint();
    REQUIRE(where.kind == Endpoint::Kind::Ipv4);
    REQUIRE(where.port != 0);
    UdpSocket client;
    REQUIRE(client.open(Endpoint::Kind::Ipv4));
    const auto msg = bytesOf({'h', 'i'});
    REQUIRE(client.sendTo(where, msg));
    REQUIRE(server.wait(2000));
    const auto got = server.receiveFrom();
    REQUIRE(got.has_value());
    CHECK(got->data == msg);
    CHECK(got->from.sameHost(Endpoint::ipv4(127, 0, 0, 1, 0)));
    REQUIRE(server.sendTo(got->from, msg)); // and back
    REQUIRE(client.wait(2000));
    CHECK(client.receiveFrom().has_value());
    CHECK(!client.receiveFrom().has_value()); // non-blocking

    CHECK(!client.sendTo(where, std::vector<std::uint8_t>(kMaxDatagram + 1, 0)));
    CHECK(resolveNow("127.0.0.1", 47100).ok);
}

TEST_CASE(net_relay_address_from_settings) {
    auto r = relayAddress("relay.example.org", "");
    REQUIRE(r.has_value());
    CHECK_EQ(r->host, std::string("relay.example.org"));
    CHECK_EQ(r->port, kDefaultRelayPort);
    r = relayAddress("", "built.in:5000");
    REQUIRE(r.has_value());
    CHECK_EQ(r->host, std::string("built.in"));
    CHECK_EQ(r->port, 5000);
    r = relayAddress("[::1]:6000", "built.in:5000"); // the setting wins
    REQUIRE(r.has_value());
    CHECK_EQ(r->host, std::string("::1"));
    CHECK(!relayAddress("", "").has_value());
    CHECK(!relayAddress("no such:host", "built.in").has_value());
    CHECK(spindle::kBuiltInRelay.empty() || relayTarget("", spindle::kBuiltInRelay).has_value()); // UDP or wss://

    using namespace spindle::config;
    CHECK(Settings::defaults().online.server.empty());
    const auto loaded = loadSettings(IniDocument::parse("[Online]\nserver = relay.example.org:47100\n"));
    CHECK_EQ(loaded.settings.online.server, std::string("relay.example.org:47100"));
    const auto blank = loadSettings(IniDocument::parse("[Online]\nserver =\n"));
    CHECK(blank.settings.online.server.empty());
    CHECK(defaultSettingsText().find("[Online]") != std::string::npos);
}
