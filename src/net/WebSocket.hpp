#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// The pure half of WebSocket relays (RFC 6455; docs/ONLINE.md "A Cloudflare relay"): ws:// and wss://
// addresses, the HTTP upgrade, and frames. No sockets and no TLS (WebSocketTransport has those), so
// all of it is tested without a network.
namespace spindle::net {

// ws://host[:port][/path] or wss://host[:port][/path]; [v6] hosts in brackets.
struct WsUrl {
    bool tls = true;
    std::string host;
    std::uint16_t port = 443;
    std::string path; // "" or "/base" (never ends with '/')
    // "wss://host[:port]/path" again, the port only when it is not the scheme's default.
    std::string toString() const;
};
std::optional<WsUrl> parseWsUrl(std::string_view text);
// True for text that starts with ws:// or wss:// (whatever follows), so a bad WebSocket address
// gets a WebSocket error rather than a host:port one.
bool looksLikeWsUrl(std::string_view text);

// ---------------------------------------------------------------- handshake

std::array<std::uint8_t, 20> sha1(std::span<const std::uint8_t> data);
std::string base64(std::span<const std::uint8_t> data);
// Sec-WebSocket-Accept for a Sec-WebSocket-Key.
std::string wsAcceptFor(std::string_view key);
// A fresh Sec-WebSocket-Key from 16 random bytes.
std::string wsKey(const std::array<std::uint8_t, 16>& random);
// The GET that asks the server to switch to WebSocket. `route` is appended to the URL's path.
std::string wsUpgradeRequest(const WsUrl& url, std::string_view route, std::string_view key, std::string_view userAgent);

// The service menu's network check (WsProbeTimes): a plain GET of the relay's own address, asking it
// to close after answering.
std::string wsProbeRequest(const WsUrl& url, std::string_view userAgent);
// The status of an HTTP/1.x answer from its status line ("HTTP/1.1 200 OK" -> 200); 0 when there is none.
int parseHttpStatus(std::string_view bytes);

struct WsUpgradeReply {
    enum class Status { Incomplete, Ok, Failed };
    Status status = Status::Incomplete;
    int httpStatus = 0;
    std::size_t headerBytes = 0; // the response's length; bytes after it are already frames
    std::string error;
};
// Checks the server's reply in `bytes` (everything received so far): 101, Upgrade: websocket,
// Connection: upgrade and the right Sec-WebSocket-Accept. Incomplete until the blank line; Failed
// past kMaxUpgradeReply bytes.
inline constexpr std::size_t kMaxUpgradeReply = 8192;
WsUpgradeReply parseUpgradeReply(std::string_view bytes, std::string_view key);

// ---------------------------------------------------------------- frames

enum class WsOpcode : std::uint8_t { Continuation = 0x0, Text = 0x1, Binary = 0x2, Close = 0x8, Ping = 0x9, Pong = 0xA };

// A client frame: FIN set, masked with `mask` (clients must mask every frame).
std::vector<std::uint8_t> wsClientFrame(WsOpcode op, std::span<const std::uint8_t> payload, const std::array<std::uint8_t, 4>& mask);

struct WsMessage {
    WsOpcode op = WsOpcode::Binary; // Text, Binary, Close, Ping or Pong (fragments come joined)
    std::vector<std::uint8_t> data;
};

// Turns the bytes a server sends into messages. Anything a server may not send (a masked frame,
// reserved bits, an unknown opcode, a fragmented or oversized control frame, a message over
// maxMessage) fails the reader for good.
class WsFrameReader {
public:
    explicit WsFrameReader(std::size_t maxMessage) : maxMessage_(maxMessage) {}
    void feed(std::span<const std::uint8_t> bytes);
    std::optional<WsMessage> next();
    bool failed() const { return failed_; }
    const std::string& error() const { return error_; }

private:
    void fail(std::string why);
    std::size_t maxMessage_;
    std::vector<std::uint8_t> buf_;
    std::size_t pos_ = 0;
    bool inMessage_ = false; // a data message's fragments are arriving
    WsOpcode messageOp_ = WsOpcode::Binary;
    std::vector<std::uint8_t> message_;
    bool failed_ = false;
    std::string error_;
};

} // namespace spindle::net
