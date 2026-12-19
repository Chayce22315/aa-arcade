#include "net/WebSocket.hpp"

#include <algorithm>
#include <charconv>
#include <cctype>

namespace spindle::net {
namespace {

constexpr std::string_view kWsGuid = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11";
constexpr std::size_t kMaxHostLength = 253;
constexpr std::size_t kMaxPathLength = 200;
constexpr std::size_t kMaxControlPayload = 125;

char lower(char c) { return static_cast<char>(std::tolower(static_cast<unsigned char>(c))); }

bool startsWithNoCase(std::string_view text, std::string_view prefix) {
    if (text.size() < prefix.size()) return false;
    for (std::size_t i = 0; i < prefix.size(); ++i)
        if (lower(text[i]) != lower(prefix[i])) return false;
    return true;
}

bool equalNoCase(std::string_view a, std::string_view b) { return a.size() == b.size() && startsWithNoCase(a, b); }

std::string_view trim(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t')) s.remove_suffix(1);
    return s;
}

// A comma-separated header value holds `token` (case-insensitive).
bool hasToken(std::string_view value, std::string_view token) {
    while (!value.empty()) {
        const std::size_t comma = value.find(',');
        if (equalNoCase(trim(value.substr(0, comma)), token)) return true;
        if (comma == std::string_view::npos) break;
        value.remove_prefix(comma + 1);
    }
    return false;
}

bool hostChar(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '-' || c == '_'; }
bool v6Char(char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F') || c == ':' || c == '.'; }
bool pathChar(char c) { return hostChar(c) || c == '/' || c == '~'; }

std::uint32_t rotl(std::uint32_t v, int n) { return (v << n) | (v >> (32 - n)); }

} // namespace

std::string WsUrl::toString() const {
    std::string s = tls ? "wss://" : "ws://";
    s += host.find(':') != std::string::npos ? "[" + host + "]" : host;
    if (port != (tls ? 443 : 80)) s += ":" + std::to_string(port);
    return s + path;
}

bool looksLikeWsUrl(std::string_view text) { return startsWithNoCase(text, "ws://") || startsWithNoCase(text, "wss://"); }

std::optional<WsUrl> parseWsUrl(std::string_view text) {
    WsUrl u;
    if (startsWithNoCase(text, "wss://")) {
        u.tls = true;
        u.port = 443;
        text.remove_prefix(6);
    } else if (startsWithNoCase(text, "ws://")) {
        u.tls = false;
        u.port = 80;
        text.remove_prefix(5);
    } else {
        return std::nullopt;
    }
    const std::size_t slash = text.find('/');
    std::string_view authority = text.substr(0, slash);
    std::string_view path = slash == std::string_view::npos ? std::string_view() : text.substr(slash);
    std::string_view portText;
    if (!authority.empty() && authority.front() == '[') {
        const std::size_t close = authority.find(']');
        if (close == std::string_view::npos || close == 1) return std::nullopt;
        const std::string_view v6 = authority.substr(1, close - 1);
        if (!std::all_of(v6.begin(), v6.end(), v6Char)) return std::nullopt;
        u.host = std::string(v6);
        const std::string_view rest = authority.substr(close + 1);
        if (!rest.empty()) {
            if (rest.front() != ':' || rest.size() == 1) return std::nullopt;
            portText = rest.substr(1);
        }
    } else {
        const std::size_t colon = authority.find(':');
        u.host = std::string(authority.substr(0, colon));
        if (colon != std::string_view::npos) {
            portText = authority.substr(colon + 1);
            if (portText.empty()) return std::nullopt;
        }
        if (!std::all_of(u.host.begin(), u.host.end(), hostChar)) return std::nullopt;
    }
    if (u.host.empty() || u.host.size() > kMaxHostLength) return std::nullopt;
    if (!portText.empty()) {
        unsigned value = 0;
        const auto [p, ec] = std::from_chars(portText.data(), portText.data() + portText.size(), value);
        if (ec != std::errc{} || p != portText.data() + portText.size() || value == 0 || value > 65535) return std::nullopt;
        u.port = static_cast<std::uint16_t>(value);
    }
    if (path.size() > kMaxPathLength || !std::all_of(path.begin(), path.end(), pathChar)) return std::nullopt;
    while (!path.empty() && path.back() == '/') path.remove_suffix(1);
    if (path.find("//") != std::string_view::npos || path.find("/./") != std::string_view::npos || path.find("/../") != std::string_view::npos)
        return std::nullopt;
    u.path = std::string(path);
    return u;
}

// ---------------------------------------------------------------- handshake

std::array<std::uint8_t, 20> sha1(std::span<const std::uint8_t> data) {
    std::uint32_t h[5] = {0x67452301u, 0xEFCDAB89u, 0x98BADCFEu, 0x10325476u, 0xC3D2E1F0u};
    std::vector<std::uint8_t> m(data.begin(), data.end());
    const std::uint64_t bits = static_cast<std::uint64_t>(data.size()) * 8;
    m.push_back(0x80);
    while (m.size() % 64 != 56) m.push_back(0);
    for (int i = 7; i >= 0; --i) m.push_back(static_cast<std::uint8_t>(bits >> (8 * i)));
    for (std::size_t block = 0; block < m.size(); block += 64) {
        std::uint32_t w[80];
        for (int i = 0; i < 16; ++i) {
            const std::size_t o = block + static_cast<std::size_t>(i) * 4;
            w[i] = (static_cast<std::uint32_t>(m[o]) << 24) | (static_cast<std::uint32_t>(m[o + 1]) << 16) | (static_cast<std::uint32_t>(m[o + 2]) << 8) |
                   static_cast<std::uint32_t>(m[o + 3]);
        }
        for (int i = 16; i < 80; ++i) w[i] = rotl(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
        std::uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4];
        for (int i = 0; i < 80; ++i) {
            std::uint32_t f = 0, k = 0;
            if (i < 20) {
                f = (b & c) | (~b & d);
                k = 0x5A827999u;
            } else if (i < 40) {
                f = b ^ c ^ d;
                k = 0x6ED9EBA1u;
            } else if (i < 60) {
                f = (b & c) | (b & d) | (c & d);
                k = 0x8F1BBCDCu;
            } else {
                f = b ^ c ^ d;
                k = 0xCA62C1D6u;
            }
            const std::uint32_t t = rotl(a, 5) + f + e + k + w[i];
            e = d;
            d = c;
            c = rotl(b, 30);
            b = a;
            a = t;
        }
        h[0] += a;
        h[1] += b;
        h[2] += c;
        h[3] += d;
        h[4] += e;
    }
    std::array<std::uint8_t, 20> out{};
    for (std::size_t i = 0; i < 20; ++i) out[i] = static_cast<std::uint8_t>(h[i / 4] >> (24 - 8 * (i % 4)));
    return out;
}

std::string base64(std::span<const std::uint8_t> data) {
    static constexpr char kAlphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve((data.size() + 2) / 3 * 4);
    for (std::size_t i = 0; i < data.size(); i += 3) {
        const std::uint32_t n = (static_cast<std::uint32_t>(data[i]) << 16) | (i + 1 < data.size() ? static_cast<std::uint32_t>(data[i + 1]) << 8 : 0u) |
                                (i + 2 < data.size() ? static_cast<std::uint32_t>(data[i + 2]) : 0u);
        out.push_back(kAlphabet[(n >> 18) & 63]);
        out.push_back(kAlphabet[(n >> 12) & 63]);
        out.push_back(i + 1 < data.size() ? kAlphabet[(n >> 6) & 63] : '=');
        out.push_back(i + 2 < data.size() ? kAlphabet[n & 63] : '=');
    }
    return out;
}

std::string wsAcceptFor(std::string_view key) {
    std::string joined(key);
    joined += kWsGuid;
    const auto digest = sha1(std::span(reinterpret_cast<const std::uint8_t*>(joined.data()), joined.size()));
    return base64(digest);
}

std::string wsKey(const std::array<std::uint8_t, 16>& random) { return base64(random); }

std::string wsUpgradeRequest(const WsUrl& url, std::string_view route, std::string_view key, std::string_view userAgent) {
    std::string host = url.host.find(':') != std::string::npos ? "[" + url.host + "]" : url.host;
    if (url.port != (url.tls ? 443 : 80)) host += ":" + std::to_string(url.port);
    std::string r = "GET " + url.path + std::string(route) + " HTTP/1.1\r\n";
    r += "Host: " + host + "\r\n";
    r += "Upgrade: websocket\r\nConnection: Upgrade\r\n";
    r += "Sec-WebSocket-Key: " + std::string(key) + "\r\n";
    r += "Sec-WebSocket-Version: 13\r\n";
    r += "User-Agent: " + std::string(userAgent) + "\r\n\r\n";
    return r;
}

std::string wsProbeRequest(const WsUrl& url, std::string_view userAgent) {
    std::string host = url.host.find(':') != std::string::npos ? "[" + url.host + "]" : url.host;
    if (url.port != (url.tls ? 443 : 80)) host += ":" + std::to_string(url.port);
    std::string r = "GET " + (url.path.empty() ? std::string("/") : url.path) + " HTTP/1.1\r\n";
    r += "Host: " + host + "\r\n";
    r += "Connection: close\r\n";
    r += "User-Agent: " + std::string(userAgent) + "\r\n\r\n";
    return r;
}

int parseHttpStatus(std::string_view bytes) {
    const std::string_view line = bytes.substr(0, bytes.find("\r\n"));
    if (!startsWithNoCase(line, "HTTP/1.") || line.size() < 12 || line[8] != ' ') return 0;
    int code = 0;
    const auto [p, ec] = std::from_chars(line.data() + 9, line.data() + 12, code);
    if (ec != std::errc{} || p != line.data() + 12 || code < 100 || code > 599) return 0;
    return code;
}

WsUpgradeReply parseUpgradeReply(std::string_view bytes, std::string_view key) {
    WsUpgradeReply r;
    const std::size_t end = bytes.find("\r\n\r\n");
    if (end == std::string_view::npos) {
        if (bytes.size() > kMaxUpgradeReply) {
            r.status = WsUpgradeReply::Status::Failed;
            r.error = "the server's reply is too long";
        }
        return r;
    }
    r.headerBytes = end + 4;
    r.status = WsUpgradeReply::Status::Failed;
    std::string_view head = bytes.substr(0, end);
    const std::size_t lineEnd = head.find("\r\n");
    const std::string_view statusLine = head.substr(0, lineEnd);
    head = lineEnd == std::string_view::npos ? std::string_view() : head.substr(lineEnd + 2);
    if (!startsWithNoCase(statusLine, "HTTP/1.1 ") || statusLine.size() < 12) {
        r.error = "not an HTTP/1.1 reply";
        return r;
    }
    int code = 0;
    const auto [p, ec] = std::from_chars(statusLine.data() + 9, statusLine.data() + 12, code);
    if (ec != std::errc{} || p != statusLine.data() + 12) {
        r.error = "no HTTP status";
        return r;
    }
    r.httpStatus = code;
    if (code != 101) {
        r.error = "the server answered HTTP " + std::to_string(code);
        return r;
    }
    bool upgrade = false, connection = false, accept = false;
    const std::string expected = wsAcceptFor(key);
    while (!head.empty()) {
        const std::size_t e = head.find("\r\n");
        const std::string_view line = head.substr(0, e);
        head = e == std::string_view::npos ? std::string_view() : head.substr(e + 2);
        const std::size_t colon = line.find(':');
        if (colon == std::string_view::npos) continue;
        const std::string_view name = trim(line.substr(0, colon));
        const std::string_view value = trim(line.substr(colon + 1));
        if (equalNoCase(name, "Upgrade")) upgrade = hasToken(value, "websocket");
        else if (equalNoCase(name, "Connection")) connection = hasToken(value, "upgrade");
        else if (equalNoCase(name, "Sec-WebSocket-Accept")) accept = value == expected;
        else if ((equalNoCase(name, "Sec-WebSocket-Extensions") || equalNoCase(name, "Sec-WebSocket-Protocol")) && !value.empty()) {
            r.error = "the server chose an extension or protocol nobody asked for";
            return r;
        }
    }
    if (!upgrade || !connection || !accept) {
        r.error = !accept ? "wrong Sec-WebSocket-Accept" : "not a WebSocket upgrade";
        return r;
    }
    r.status = WsUpgradeReply::Status::Ok;
    return r;
}

// ---------------------------------------------------------------- frames

std::vector<std::uint8_t> wsClientFrame(WsOpcode op, std::span<const std::uint8_t> payload, const std::array<std::uint8_t, 4>& mask) {
    // Sized once and written by index: GCC 15 at -O2 misreads push_back growth here as a bad free.
    const std::uint64_t n = payload.size();
    const std::size_t lengthBytes = n < 126 ? 0 : n <= 0xFFFF ? 2 : 8;
    std::vector<std::uint8_t> f(2 + lengthBytes + mask.size() + payload.size());
    std::size_t at = 0;
    f[at++] = static_cast<std::uint8_t>(0x80u | static_cast<std::uint8_t>(op));
    if (lengthBytes == 0) {
        f[at++] = static_cast<std::uint8_t>(0x80u | n);
    } else {
        f[at++] = static_cast<std::uint8_t>(0x80u | (lengthBytes == 2 ? 126u : 127u));
        for (std::size_t i = lengthBytes; i-- > 0;) f[at++] = static_cast<std::uint8_t>(n >> (8 * i));
    }
    for (const std::uint8_t m : mask) f[at++] = m;
    for (std::size_t i = 0; i < payload.size(); ++i) f[at++] = static_cast<std::uint8_t>(payload[i] ^ mask[i % 4]);
    return f;
}

void WsFrameReader::fail(std::string why) {
    failed_ = true;
    error_ = std::move(why);
    buf_.clear();
    pos_ = 0;
    message_.clear();
}

void WsFrameReader::feed(std::span<const std::uint8_t> bytes) {
    if (failed_) return;
    if (pos_ > 0 && pos_ * 2 >= buf_.size()) {
        buf_.erase(buf_.begin(), buf_.begin() + static_cast<std::ptrdiff_t>(pos_));
        pos_ = 0;
    }
    buf_.insert(buf_.end(), bytes.begin(), bytes.end());
}

std::optional<WsMessage> WsFrameReader::next() {
    for (;;) {
        if (failed_) return std::nullopt;
        const std::size_t avail = buf_.size() - pos_;
        if (avail < 2) return std::nullopt;
        const std::uint8_t b0 = buf_[pos_], b1 = buf_[pos_ + 1];
        const bool fin = (b0 & 0x80u) != 0;
        if ((b0 & 0x70u) != 0) return fail("reserved bits set"), std::nullopt;
        if ((b1 & 0x80u) != 0) return fail("a masked frame from the server"), std::nullopt;
        const auto op = static_cast<WsOpcode>(b0 & 0x0Fu);
        std::size_t header = 2;
        std::uint64_t length = b1 & 0x7Fu;
        if (length == 126) {
            if (avail < 4) return std::nullopt;
            length = (static_cast<std::uint64_t>(buf_[pos_ + 2]) << 8) | buf_[pos_ + 3];
            header = 4;
        } else if (length == 127) {
            if (avail < 10) return std::nullopt;
            length = 0;
            for (std::size_t i = 0; i < 8; ++i) length = (length << 8) | buf_[pos_ + 2 + i];
            header = 10;
        }
        const bool control = op == WsOpcode::Close || op == WsOpcode::Ping || op == WsOpcode::Pong;
        const bool data = op == WsOpcode::Text || op == WsOpcode::Binary || op == WsOpcode::Continuation;
        if (!control && !data) return fail("an unknown opcode"), std::nullopt;
        if (control && (!fin || length > kMaxControlPayload)) return fail("a bad control frame"), std::nullopt;
        if (data && length > maxMessage_) return fail("a message over the size limit"), std::nullopt;
        if (avail - header < length) return std::nullopt;
        const auto begin = buf_.begin() + static_cast<std::ptrdiff_t>(pos_ + header);
        const auto end = begin + static_cast<std::ptrdiff_t>(length);
        pos_ += header + static_cast<std::size_t>(length);
        if (control) return WsMessage{op, std::vector<std::uint8_t>(begin, end)};
        if (op == WsOpcode::Continuation) {
            if (!inMessage_) return fail("a continuation with no message"), std::nullopt;
            message_.insert(message_.end(), begin, end);
            if (message_.size() > maxMessage_) return fail("a message over the size limit"), std::nullopt;
            if (!fin) continue;
            inMessage_ = false;
            WsMessage m{messageOp_, std::move(message_)};
            message_.clear();
            return m;
        }
        if (inMessage_) return fail("a new message inside a fragmented one"), std::nullopt;
        if (fin) return WsMessage{op, std::vector<std::uint8_t>(begin, end)};
        inMessage_ = true;
        messageOp_ = op;
        message_.assign(begin, end);
    }
}

} // namespace spindle::net
