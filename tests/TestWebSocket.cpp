#include "Test.hpp"

#include <array>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#if defined(_WIN32)
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0601
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

#include "arcade/OnlinePlay.hpp"
#include "assets/EmbeddedAssets.hpp"
#include "net/Protocol.hpp"
#include "net/RelayAddress.hpp"
#include "net/WebSocket.hpp"
#include "net/WebSocketTransport.hpp"

using namespace spindle::net;

namespace {

std::vector<std::uint8_t> bytesOf(std::string_view s) { return {s.begin(), s.end()}; }

std::string hexOf(std::span<const std::uint8_t> b) {
    static constexpr char kHex[] = "0123456789abcdef";
    std::string out;
    for (std::uint8_t x : b) {
        out.push_back(kHex[x >> 4]);
        out.push_back(kHex[x & 15]);
    }
    return out;
}

// A frame as a server sends it: unmasked, FIN as given.
std::vector<std::uint8_t> serverFrame(std::uint8_t op, std::span<const std::uint8_t> payload, bool fin = true) {
    std::vector<std::uint8_t> f;
    f.push_back(static_cast<std::uint8_t>((fin ? 0x80u : 0u) | op));
    if (payload.size() < 126) {
        f.push_back(static_cast<std::uint8_t>(payload.size()));
    } else if (payload.size() <= 0xFFFF) {
        f.push_back(126);
        f.push_back(static_cast<std::uint8_t>(payload.size() >> 8));
        f.push_back(static_cast<std::uint8_t>(payload.size()));
    } else {
        f.push_back(127);
        for (int i = 7; i >= 0; --i) f.push_back(static_cast<std::uint8_t>(static_cast<std::uint64_t>(payload.size()) >> (8 * i)));
    }
    f.insert(f.end(), payload.begin(), payload.end());
    return f;
}

} // namespace

// ---------------------------------------------------------------- handshake pieces

TEST_CASE(ws_sha1_matches_the_standard_vectors) {
    CHECK_EQ(hexOf(sha1({})), std::string("da39a3ee5e6b4b0d3255bfef95601890afd80709"));
    CHECK_EQ(hexOf(sha1(bytesOf("abc"))), std::string("a9993e364706816aba3e25717850c26c9cd0d89d"));
    CHECK_EQ(hexOf(sha1(bytesOf("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq"))),
             std::string("84983e441c3bd26ebaae4aa1f95129e5e54670f1"));
    const std::vector<std::uint8_t> million(1'000'000, 'a');
    CHECK_EQ(hexOf(sha1(million)), std::string("34aa973cd4c4daa4f61eeb2bdbad27316534016f"));
}

TEST_CASE(ws_base64_matches_rfc_4648) {
    CHECK_EQ(base64({}), std::string(""));
    CHECK_EQ(base64(bytesOf("f")), std::string("Zg=="));
    CHECK_EQ(base64(bytesOf("fo")), std::string("Zm8="));
    CHECK_EQ(base64(bytesOf("foo")), std::string("Zm9v"));
    CHECK_EQ(base64(bytesOf("foob")), std::string("Zm9vYg=="));
    CHECK_EQ(base64(bytesOf("fooba")), std::string("Zm9vYmE="));
    CHECK_EQ(base64(bytesOf("foobar")), std::string("Zm9vYmFy"));
}

TEST_CASE(ws_accept_matches_the_rfc_6455_example) {
    CHECK_EQ(wsAcceptFor("dGhlIHNhbXBsZSBub25jZQ=="), std::string("s3pPLMBiTxaQ9kYGzzhZRbK+xOo="));
    const std::array<std::uint8_t, 16> random{1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16};
    const std::string key = wsKey(random);
    CHECK_EQ(key.size(), std::size_t{24});
    CHECK_EQ(key, std::string("AQIDBAUGBwgJCgsMDQ4PEA=="));
}

TEST_CASE(ws_urls_parse_and_print) {
    auto u = parseWsUrl("wss://spindle-relay.example.workers.dev");
    REQUIRE(u.has_value());
    CHECK(u->tls);
    CHECK_EQ(u->host, std::string("spindle-relay.example.workers.dev"));
    CHECK_EQ(u->port, std::uint16_t{443});
    CHECK_EQ(u->path, std::string(""));
    CHECK_EQ(u->toString(), std::string("wss://spindle-relay.example.workers.dev"));

    u = parseWsUrl("WS://127.0.0.1:8787/");
    REQUIRE(u.has_value());
    CHECK(!u->tls);
    CHECK_EQ(u->port, std::uint16_t{8787});
    CHECK_EQ(u->path, std::string(""));
    CHECK_EQ(u->toString(), std::string("ws://127.0.0.1:8787"));

    u = parseWsUrl("wss://relay.example.org:8443/spindle/");
    REQUIRE(u.has_value());
    CHECK_EQ(u->port, std::uint16_t{8443});
    CHECK_EQ(u->path, std::string("/spindle"));
    CHECK_EQ(u->toString(), std::string("wss://relay.example.org:8443/spindle"));

    u = parseWsUrl("ws://[::1]:9000/x");
    REQUIRE(u.has_value());
    CHECK_EQ(u->host, std::string("::1"));
    CHECK_EQ(u->toString(), std::string("ws://[::1]:9000/x"));

    for (const char* bad : {"wss://", "wss://:443", "wss://host:", "wss://host:0", "wss://host:65536", "wss://host:12ab", "https://host",
                            "host:47100", "wss://ho st", "wss://host/a?b=c", "wss://host/a//b", "wss://host/../x", "wss://[::1", "wss://[]"})
        CHECK(!parseWsUrl(bad).has_value());
    CHECK(looksLikeWsUrl("wss://"));
    CHECK(looksLikeWsUrl("Ws://x"));
    CHECK(!looksLikeWsUrl("relay.example.org"));
}

TEST_CASE(ws_upgrade_request_is_exact) {
    const WsUrl url = *parseWsUrl("wss://relay.example.org:8443/base");
    CHECK_EQ(wsUpgradeRequest(url, "/v1/create", "KEY==", "spindle/test"),
             std::string("GET /base/v1/create HTTP/1.1\r\nHost: relay.example.org:8443\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
                         "Sec-WebSocket-Key: KEY==\r\nSec-WebSocket-Version: 13\r\nUser-Agent: spindle/test\r\n\r\n"));
    const WsUrl plain = *parseWsUrl("ws://example.org");
    CHECK(wsUpgradeRequest(plain, "/v1/room/BCDFGH", "K", "u").starts_with("GET /v1/room/BCDFGH HTTP/1.1\r\nHost: example.org\r\n"));
}

TEST_CASE(ws_upgrade_reply_is_checked) {
    const std::string key = "dGhlIHNhbXBsZSBub25jZQ==";
    const std::string good = "HTTP/1.1 101 Switching Protocols\r\nupgrade: WebSocket\r\nConnection: keep-alive, Upgrade\r\n"
                             "Sec-WebSocket-Accept: s3pPLMBiTxaQ9kYGzzhZRbK+xOo=\r\n\r\n";
    CHECK(parseUpgradeReply(good.substr(0, good.size() - 2), key).status == WsUpgradeReply::Status::Incomplete);
    const auto ok = parseUpgradeReply(good + "\x82\x01X", key);
    CHECK(ok.status == WsUpgradeReply::Status::Ok);
    CHECK_EQ(ok.headerBytes, good.size()); // the frame after it is left for the reader
    CHECK_EQ(ok.httpStatus, 101);

    const auto notFound = parseUpgradeReply("HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\n\r\n", key);
    CHECK(notFound.status == WsUpgradeReply::Status::Failed);
    CHECK_EQ(notFound.httpStatus, 404);
    CHECK(notFound.error.find("404") != std::string::npos);

    std::string wrongAccept = good;
    wrongAccept.replace(wrongAccept.find("s3pP"), 4, "AAAA");
    CHECK(parseUpgradeReply(wrongAccept, key).status == WsUpgradeReply::Status::Failed);
    CHECK(parseUpgradeReply("HTTP/1.1 101 OK\r\nSec-WebSocket-Accept: s3pPLMBiTxaQ9kYGzzhZRbK+xOo=\r\n\r\n", key).status ==
          WsUpgradeReply::Status::Failed); // no Upgrade / Connection
    CHECK(parseUpgradeReply(good.substr(0, good.size() - 2) + "Sec-WebSocket-Extensions: permessage-deflate\r\n\r\n", key).status ==
          WsUpgradeReply::Status::Failed);
    CHECK(parseUpgradeReply("SSH-2.0-OpenSSH\r\n\r\n", key).status == WsUpgradeReply::Status::Failed);
    CHECK(parseUpgradeReply(std::string(kMaxUpgradeReply + 1, 'x'), key).status == WsUpgradeReply::Status::Failed);
}

// ---------------------------------------------------------------- frames

TEST_CASE(ws_client_frames_are_masked_with_the_right_length) {
    const std::array<std::uint8_t, 4> mask{0x11, 0x22, 0x33, 0x44};
    const auto small = wsClientFrame(WsOpcode::Binary, bytesOf("abc"), mask);
    REQUIRE(small.size() == 2 + 4 + 3);
    CHECK_EQ(small[0], std::uint8_t{0x82});
    CHECK_EQ(small[1], std::uint8_t{0x80 | 3});
    CHECK_EQ(small[6], static_cast<std::uint8_t>('a' ^ 0x11));
    CHECK_EQ(small[8], static_cast<std::uint8_t>('c' ^ 0x33));

    for (const std::size_t n : {std::size_t{0}, std::size_t{125}, std::size_t{126}, std::size_t{65535}, std::size_t{65536}}) {
        const std::vector<std::uint8_t> payload(n, 0x5A);
        const auto f = wsClientFrame(WsOpcode::Binary, payload, mask);
        const std::size_t header = n < 126 ? 2 : n <= 0xFFFF ? 4 : 10;
        CHECK_EQ(f.size(), header + 4 + n);
        CHECK((f[1] & 0x80u) != 0);
        CHECK_EQ(f[1] & 0x7Fu, n < 126 ? static_cast<unsigned>(n) : n <= 0xFFFF ? 126u : 127u);
        bool same = true;
        for (std::size_t i = 0; i < n; ++i) same = same && static_cast<std::uint8_t>(f[header + 4 + i] ^ mask[i % 4]) == 0x5A;
        CHECK(same);
    }
    CHECK_EQ(wsClientFrame(WsOpcode::Close, {}, mask)[0], std::uint8_t{0x88});
}

TEST_CASE(ws_reader_joins_fragments_and_passes_control_frames) {
    WsFrameReader r(4096);
    std::vector<std::uint8_t> stream;
    const auto add = [&](const std::vector<std::uint8_t>& f) { stream.insert(stream.end(), f.begin(), f.end()); };
    add(serverFrame(0x2, bytesOf("he"), false));
    add(serverFrame(0x9, bytesOf("p")));            // a ping between fragments
    add(serverFrame(0x0, bytesOf("ll"), false));
    add(serverFrame(0x0, bytesOf("o")));
    add(serverFrame(0x2, std::vector<std::uint8_t>(300, 7))); // 16-bit length
    add(serverFrame(0x8, bytesOf("\x03\xe8")));
    // Byte by byte: nothing appears early, everything appears once.
    std::vector<WsMessage> got;
    for (std::uint8_t b : stream) {
        r.feed(std::span<const std::uint8_t>(&b, 1));
        while (auto m = r.next()) got.push_back(std::move(*m));
    }
    CHECK(!r.failed());
    REQUIRE(got.size() == 4);
    CHECK(got[0].op == WsOpcode::Ping);
    CHECK(got[1].op == WsOpcode::Binary);
    CHECK(got[1].data == bytesOf("hello"));
    CHECK_EQ(got[2].data.size(), std::size_t{300});
    CHECK(got[3].op == WsOpcode::Close);
}

TEST_CASE(ws_reader_refuses_what_a_server_may_not_send) {
    const auto fails = [](std::vector<std::uint8_t> bytes, std::size_t max = 4096) {
        WsFrameReader r(max);
        r.feed(bytes);
        while (r.next()) {
        }
        return r.failed();
    };
    CHECK(!fails(serverFrame(0x2, bytesOf("ok"))));
    auto masked = serverFrame(0x2, bytesOf("ok"));
    masked[1] |= 0x80;
    CHECK(fails(masked));
    auto reserved = serverFrame(0x2, bytesOf("ok"));
    reserved[0] |= 0x40;
    CHECK(fails(reserved));
    CHECK(fails(serverFrame(0x3, bytesOf("?"))));                            // unknown opcode
    CHECK(fails(serverFrame(0x9, bytesOf("p"), false)));                     // fragmented ping
    CHECK(fails(serverFrame(0x9, std::vector<std::uint8_t>(126, 0))));       // control frame too long
    CHECK(fails(serverFrame(0x0, bytesOf("x"))));                            // continuation of nothing
    auto twoStarts = serverFrame(0x2, bytesOf("a"), false);
    const auto second = serverFrame(0x2, bytesOf("b"));
    twoStarts.insert(twoStarts.end(), second.begin(), second.end());
    CHECK(fails(twoStarts));
    CHECK(fails(serverFrame(0x2, std::vector<std::uint8_t>(101, 0)), 100));  // over the limit
    auto growing = serverFrame(0x2, std::vector<std::uint8_t>(60, 0), false);
    const auto more = serverFrame(0x0, std::vector<std::uint8_t>(60, 0));
    growing.insert(growing.end(), more.begin(), more.end());
    CHECK(fails(growing, 100)); // fragments together over the limit
}

TEST_CASE(ws_built_in_roots_load) {
    // data/certs/cacert.pem, Mozilla's list as certifi ships it (tools/update_ca_bundle.py): every one loads.
    const auto pem = spindle::assets::findEmbedded("certs/cacert.pem");
    REQUIRE(pem.has_value());
    const std::string_view text(reinterpret_cast<const char*>(pem->data()), pem->size());
    std::size_t certificates = 0;
    for (std::size_t at = text.find("-----BEGIN CERTIFICATE-----"); at != std::string_view::npos; at = text.find("-----BEGIN CERTIFICATE-----", at + 1))
        ++certificates;
    CHECK(certificates >= 100);
    CHECK_EQ(builtInRootCount(), certificates);
}

// ---------------------------------------------------------------- relay settings

TEST_CASE(ws_relay_setting_picks_udp_or_websocket) {
    auto t = relayTarget("wss://spindle-relay.example.workers.dev", "relay.example.org");
    REQUIRE(t.has_value());
    CHECK(t->ws.has_value());
    CHECK(!t->udp.has_value());
    t = relayTarget("", "wss://built.in.example");
    REQUIRE(t.has_value() && t->ws.has_value());
    CHECK_EQ(t->ws->host, std::string("built.in.example"));
    t = relayTarget("relay.example.org:47100", "wss://built.in.example");
    REQUIRE(t.has_value());
    CHECK(t->udp.has_value());
    CHECK_EQ(t->udp->port, std::uint16_t{47100});
    CHECK(!relayTarget("", "").has_value());
    CHECK(!relayTarget("wss://", "").has_value()); // a broken WebSocket address is not tried as UDP
    CHECK(!relayTarget("ws://bad host", "").has_value());

    CHECK(!spindle::arcade::relayProblem("wss://spindle-relay.example.workers.dev", "").has_value());
    CHECK(spindle::arcade::relayProblem("wss://", "").has_value());
    CHECK(spindle::arcade::relayProblem("", "").has_value());
}

// ---------------------------------------------------------------- the transport, against a tiny server

namespace {

#if defined(_WIN32)
using TestSock = SOCKET;
using TestIoLen = int;
const TestSock kNoTestSock = INVALID_SOCKET;
void closeTestSock(TestSock s) { closesocket(s); }
bool readable(TestSock s, int ms) {
    WSAPOLLFD p{};
    p.fd = s;
    p.events = POLLRDNORM;
    return WSAPoll(&p, 1, ms) > 0;
}
#else
using TestSock = int;
using TestIoLen = std::size_t;
constexpr TestSock kNoTestSock = -1;
void closeTestSock(TestSock s) { ::close(s); }
bool readable(TestSock s, int ms) {
    pollfd p{};
    p.fd = s;
    p.events = POLLIN;
    return ::poll(&p, 1, ms) > 0;
}
#endif

// One accepted connection, after the upgrade: reads the client's (masked) frames, sends frames.
struct TestPeer {
    TestSock sock = kNoTestSock;
    std::string path;
    std::vector<std::uint8_t> buf;

    TestPeer() = default;
    TestPeer(TestPeer&& o) noexcept : sock(o.sock), path(std::move(o.path)), buf(std::move(o.buf)) { o.sock = kNoTestSock; }
    TestPeer(const TestPeer&) = delete;
    ~TestPeer() {
        if (sock != kNoTestSock) closeTestSock(sock);
    }

    bool fill(int ms) {
        if (!readable(sock, ms)) return false;
        std::array<char, 4096> tmp{};
        const auto n = ::recv(sock, tmp.data(), static_cast<TestIoLen>(tmp.size()), 0);
        if (n <= 0) return false;
        buf.insert(buf.end(), tmp.begin(), tmp.begin() + n);
        return true;
    }
    void sendRaw(std::span<const std::uint8_t> data) {
        ::send(sock, reinterpret_cast<const char*>(data.data()), static_cast<TestIoLen>(data.size()), 0);
    }
    // The next client frame within the time: opcode and unmasked payload.
    std::optional<std::pair<std::uint8_t, std::vector<std::uint8_t>>> frame(int ms = 3000) {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
        for (;;) {
            if (buf.size() >= 2) {
                const std::size_t len7 = buf[1] & 0x7Fu;
                const std::size_t ext = len7 == 126 ? 2 : len7 == 127 ? 8 : 0;
                if (buf.size() >= 2 + ext + 4) {
                    std::size_t len = len7;
                    if (ext) {
                        len = 0;
                        for (std::size_t i = 0; i < ext; ++i) len = (len << 8) | buf[2 + i];
                    }
                    const std::size_t head = 2 + ext + 4;
                    if (buf.size() >= head + len) {
                        if ((buf[1] & 0x80u) == 0) return std::nullopt; // clients must mask
                        std::vector<std::uint8_t> payload(len);
                        for (std::size_t i = 0; i < len; ++i) payload[i] = static_cast<std::uint8_t>(buf[head + i] ^ buf[2 + ext + i % 4]);
                        const std::uint8_t op = buf[0] & 0x0Fu;
                        buf.erase(buf.begin(), buf.begin() + static_cast<std::ptrdiff_t>(head + len));
                        return std::make_pair(op, std::move(payload));
                    }
                }
            }
            const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now()).count();
            if (left <= 0 || !fill(static_cast<int>(left))) return std::nullopt;
        }
    }
    std::optional<RelayPacket> packet(int ms = 3000) {
        auto f = frame(ms);
        if (!f || f->first != 0x2) return std::nullopt;
        return decodeRelay(f->second);
    }
    void sendPacket(const RelayPacket& p) {
        const auto wire = encodeRelay(p);
        sendRaw(serverFrame(0x2, wire));
    }
    void sendClose(std::uint16_t code) {
        const std::array<std::uint8_t, 2> c{static_cast<std::uint8_t>(code >> 8), static_cast<std::uint8_t>(code)};
        sendRaw(serverFrame(0x8, c));
    }
};

class TestWsServer {
public:
    TestWsServer() {
#if defined(_WIN32)
        WSADATA data;
        WSAStartup(MAKEWORD(2, 2), &data);
#endif
        listen_ = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        sockaddr_in a{};
        a.sin_family = AF_INET;
        a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        a.sin_port = 0;
        ::bind(listen_, reinterpret_cast<const sockaddr*>(&a), sizeof a);
        ::listen(listen_, 8);
        socklen_t len = sizeof a;
        ::getsockname(listen_, reinterpret_cast<sockaddr*>(&a), &len);
        port_ = ntohs(a.sin_port);
    }
    ~TestWsServer() { closeTestSock(listen_); }
    TestWsServer(const TestWsServer&) = delete;
    TestWsServer& operator=(const TestWsServer&) = delete;

    std::uint16_t port() const { return port_; }

    // Accepts one connection and answers its upgrade.
    std::optional<TestPeer> accept(int ms = 3000) {
        if (!readable(listen_, ms)) return std::nullopt;
        TestPeer p;
        p.sock = ::accept(listen_, nullptr, nullptr);
        if (p.sock == kNoTestSock) return std::nullopt;
        std::string request;
        while (request.find("\r\n\r\n") == std::string::npos) {
            if (!p.fill(3000)) return std::nullopt;
            request.assign(p.buf.begin(), p.buf.end());
        }
        const std::size_t end = request.find("\r\n\r\n") + 4;
        p.buf.erase(p.buf.begin(), p.buf.begin() + static_cast<std::ptrdiff_t>(end));
        if (!request.starts_with("GET ")) return std::nullopt;
        p.path = request.substr(4, request.find(' ', 4) - 4);
        const std::string field = "Sec-WebSocket-Key: ";
        const std::size_t k = request.find(field);
        if (k == std::string::npos) return std::nullopt;
        const std::string key = request.substr(k + field.size(), request.find("\r\n", k) - k - field.size());
        const std::string reply = "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Accept: " +
                                  wsAcceptFor(key) + "\r\n\r\n";
        p.sendRaw(std::span(reinterpret_cast<const std::uint8_t*>(reply.data()), reply.size()));
        return p;
    }

private:
    TestSock listen_ = kNoTestSock;
    std::uint16_t port_ = 0;
};

std::optional<Datagram> receiveWithin(WebSocketTransport& t, int ms) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
    while (std::chrono::steady_clock::now() < deadline) {
        if (auto d = t.receive()) return d;
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    return std::nullopt;
}

// Until the transport has read a close, it still sends down the old connection: a packet sent in
// that moment is lost like any datagram, and only the next one reconnects. Tests that expect a packet
// on the new connection wait for this first.
bool waitUntilDisconnected(const WebSocketTransport& t, int ms) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
    while (std::chrono::steady_clock::now() < deadline) {
        if (!t.connected()) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    return false;
}

RelayPacket relayPacket(RelayType type) {
    RelayPacket p;
    p.type = type;
    return p;
}

} // namespace

TEST_CASE(ws_transport_routes_reconnects_and_stops_like_the_relay_expects) {
    TestWsServer server;
    WebSocketOptions o;
    o.url = *parseWsUrl("ws://127.0.0.1:" + std::to_string(server.port()) + "/base");
    WebSocketTransport t(o);

    // CREATE opens <path>/v1/create and goes over it.
    RelayPacket create = relayPacket(RelayType::Create);
    create.nonce = 5;
    REQUIRE(t.send(Endpoint{}, encodeRelay(create)));
    auto first = server.accept();
    REQUIRE(first.has_value());
    CHECK_EQ(first->path, std::string("/base/v1/create"));
    auto got = first->packet();
    REQUIRE(got.has_value());
    CHECK(got->type == RelayType::Create);
    CHECK_EQ(got->nonce, std::uint32_t{5});

    // The answer comes back from the relay's endpoint.
    RelayPacket created = relayPacket(RelayType::Created);
    created.nonce = 5;
    created.code = "BCDFGH";
    created.token = 77;
    created.peers = 1;
    first->sendPacket(created);
    auto in = receiveWithin(t, 3000);
    REQUIRE(in.has_value());
    CHECK(in->from == webSocketRelayEndpoint());
    CHECK(decodeRelay(in->data)->type == RelayType::Created);

    // A WebSocket ping is answered with a pong carrying the same bytes.
    first->sendRaw(serverFrame(0x9, bytesOf("hi")));
    auto pong = first->frame();
    REQUIRE(pong.has_value());
    CHECK_EQ(pong->first, std::uint8_t{0xA});
    CHECK(pong->second == bytesOf("hi"));

    // A restart (1012) is not the end: the next packet comes back on /v1/rejoin/<code>.
    first->sendClose(1012);
    REQUIRE(waitUntilDisconnected(t, 3000));
    RelayPacket ping = relayPacket(RelayType::Ping);
    ping.token = 77;
    ping.stamp = 9;
    REQUIRE(t.send(Endpoint{}, encodeRelay(ping)));
    auto second = server.accept(5000);
    REQUIRE(second.has_value());
    CHECK_EQ(second->path, std::string("/base/v1/rejoin/BCDFGH"));
    got = second->packet();
    REQUIRE(got.has_value());
    CHECK(got->type == RelayType::Ping);
    CHECK_EQ(got->token, std::uint64_t{77});

    // 1000 is final: nothing reconnects, whatever the game still sends.
    second->sendClose(1000);
    REQUIRE(waitUntilDisconnected(t, 3000));
    REQUIRE(t.send(Endpoint{}, encodeRelay(ping)));
    CHECK(!server.accept(1200).has_value());

    // A JOIN is a new room: a new connection on /v1/room/<code>.
    RelayPacket join = relayPacket(RelayType::Join);
    join.nonce = 6;
    join.code = "QQQQQQ";
    REQUIRE(t.send(Endpoint{}, encodeRelay(join)));
    auto third = server.accept();
    REQUIRE(third.has_value());
    CHECK_EQ(third->path, std::string("/base/v1/room/QQQQQQ"));
    got = third->packet();
    REQUIRE(got.has_value());
    CHECK(got->type == RelayType::Join);

    // LEAVE goes out, then the connection closes with 1000.
    RelayPacket leave = relayPacket(RelayType::Leave);
    leave.token = 78;
    REQUIRE(t.send(Endpoint{}, encodeRelay(leave)));
    got = third->packet();
    REQUIRE(got.has_value());
    CHECK(got->type == RelayType::Leave);
    auto close = third->frame();
    REQUIRE(close.has_value());
    CHECK_EQ(close->first, std::uint8_t{0x8});
    CHECK(close->second == std::vector<std::uint8_t>({0x03, 0xE8}));

    CHECK(!t.send(Endpoint{}, std::vector<std::uint8_t>(kMaxDatagram + 1, 0)));
}

TEST_CASE(ws_transport_reports_an_unreachable_relay) {
    std::uint16_t port = 0;
    {
        TestWsServer gone; // a port nobody listens on once this closes
        port = gone.port();
    }
    WebSocketOptions o;
    o.url = *parseWsUrl("ws://127.0.0.1:" + std::to_string(port));
    WebSocketTransport t(o);
    RelayPacket create = relayPacket(RelayType::Create);
    REQUIRE(t.send(Endpoint{}, encodeRelay(create)));
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (t.lastError().empty() && std::chrono::steady_clock::now() < deadline) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    CHECK(t.lastError().find("could not connect") != std::string::npos);
    CHECK(!t.receive().has_value());
}
