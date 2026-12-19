#include "arcade/ShareCode.hpp"

#include <cstdint>
#include <format>
#include <span>
#include <string>
#include <utility>

#include "assets/PngInfo.hpp"
#include "config/IniDocument.hpp"

namespace spindle::arcade {
namespace {

constexpr std::string_view kAlphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
constexpr std::size_t kLengthBytes = 2;
constexpr std::size_t kCrcBytes = 4;
constexpr std::size_t kMaxPayload = 0xFFFF;

int sextet(char c) {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '-') return 62;
    if (c == '_') return 63;
    return -1;
}

// The bytes of a base64url text; *canonical is false when the leftover bits of the last character are
// not zero (no encoder writes that). nullopt for a character outside the alphabet.
std::optional<std::string> decodeLenient(std::string_view text, bool* canonical) {
    std::string out;
    out.reserve(text.size() * 3 / 4);
    std::uint32_t acc = 0;
    int bits = 0;
    for (char c : text) {
        const int v = sextet(c);
        if (v < 0) return std::nullopt;
        acc = (acc << 6) | static_cast<std::uint32_t>(v);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out += static_cast<char>((acc >> bits) & 0xFFu);
        }
    }
    *canonical = bits == 0 || (acc & ((1u << bits) - 1u)) == 0;
    return out;
}

std::uint32_t crcOf(std::string_view bytes) {
    return assets::crc32(std::span<const unsigned char>(reinterpret_cast<const unsigned char*>(bytes.data()), bytes.size()));
}

std::string_view kindOf(std::string_view prefix) {
    if (config::equalsIgnoreCase(prefix, kLevelCodePrefix)) return "level";
    if (config::equalsIgnoreCase(prefix, kPresetCodePrefix)) return "preset";
    return "share";
}

bool isSpace(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\v' || c == '\f'; }

// The code without whitespace, and without quotes or backticks around it (as chats paste it).
std::string cleaned(std::string_view code) {
    std::string out;
    out.reserve(code.size());
    for (char c : code)
        if (!isSpace(c)) out += c;
    const auto wrapper = [](char c) { return c == '"' || c == '\'' || c == '`'; };
    std::size_t a = 0, b = out.size();
    while (a < b && wrapper(out[a])) ++a;
    while (b > a && wrapper(out[b - 1])) --b;
    return out.substr(a, b - a);
}

// A level name a pack line keeps as it is: printable, no '#' (a comment there), single spaces.
std::string packSafeName(std::string_view name) {
    std::string out;
    for (char c : name) {
        if (out.size() >= gameplay::kMaxPackName) break;
        const bool printable = c >= 0x20 && c <= 0x7E && c != '#';
        if (!printable || c == ' ') {
            if (!out.empty() && out.back() != ' ') out += ' ';
            continue;
        }
        out += c;
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out.empty() ? std::string("shared level") : out;
}

// serializeLevelPack's text, as short as the parser still reads the same: no comments or blank lines,
// "key=value", and no space after the list separators (a ring keeps the space between angle and kind).
std::string compactPackText(std::string_view text) {
    std::string out;
    std::size_t pos = 0;
    while (pos < text.size()) {
        std::size_t end = text.find('\n', pos);
        if (end == std::string_view::npos) end = text.size();
        const std::string_view line = config::trim(text.substr(pos, end - pos));
        pos = end + 1;
        if (line.empty() || line.front() == ';' || line.front() == '#') continue;
        if (!out.empty()) out += '\n';
        const std::size_t eq = line.find('=');
        if (eq == std::string_view::npos) {
            out += line;
            continue;
        }
        const std::string_view key = config::trim(line.substr(0, eq));
        std::string value(config::trim(line.substr(eq + 1)));
        if (key != "name") {
            std::string squeezed;
            for (std::size_t i = 0; i < value.size(); ++i) {
                squeezed += value[i];
                if ((value[i] == ',' || value[i] == ';') && i + 1 < value.size() && value[i + 1] == ' ') ++i;
            }
            value = std::move(squeezed);
        }
        out += key;
        out += '=';
        out += value;
    }
    return out;
}

} // namespace

std::string base64UrlEncode(std::string_view bytes) {
    std::string out;
    out.reserve((bytes.size() * 4 + 2) / 3);
    std::size_t i = 0;
    for (; i + 3 <= bytes.size(); i += 3) {
        const std::uint32_t v = (static_cast<std::uint32_t>(static_cast<unsigned char>(bytes[i])) << 16) |
                                (static_cast<std::uint32_t>(static_cast<unsigned char>(bytes[i + 1])) << 8) |
                                static_cast<std::uint32_t>(static_cast<unsigned char>(bytes[i + 2]));
        out += kAlphabet[(v >> 18) & 63u];
        out += kAlphabet[(v >> 12) & 63u];
        out += kAlphabet[(v >> 6) & 63u];
        out += kAlphabet[v & 63u];
    }
    const std::size_t rest = bytes.size() - i;
    if (rest == 1) {
        const std::uint32_t v = static_cast<std::uint32_t>(static_cast<unsigned char>(bytes[i])) << 16;
        out += kAlphabet[(v >> 18) & 63u];
        out += kAlphabet[(v >> 12) & 63u];
    } else if (rest == 2) {
        const std::uint32_t v = (static_cast<std::uint32_t>(static_cast<unsigned char>(bytes[i])) << 16) |
                                (static_cast<std::uint32_t>(static_cast<unsigned char>(bytes[i + 1])) << 8);
        out += kAlphabet[(v >> 18) & 63u];
        out += kAlphabet[(v >> 12) & 63u];
        out += kAlphabet[(v >> 6) & 63u];
    }
    return out;
}

std::optional<std::string> base64UrlDecode(std::string_view text) {
    if (text.size() % 4 == 1) return std::nullopt; // no byte count encodes to this many characters
    bool canonical = true;
    auto out = decodeLenient(text, &canonical);
    if (!out || !canonical) return std::nullopt;
    return out;
}

std::optional<std::string> encodeShareCode(std::string_view prefix, std::string_view payload) {
    if (payload.size() > kMaxPayload) return std::nullopt;
    std::string bytes;
    bytes.reserve(kLengthBytes + payload.size() + kCrcBytes);
    bytes += static_cast<char>(payload.size() & 0xFFu);
    bytes += static_cast<char>((payload.size() >> 8) & 0xFFu);
    bytes += payload;
    const std::uint32_t crc = crcOf(bytes);
    for (int k = 0; k < 4; ++k) bytes += static_cast<char>((crc >> (8 * k)) & 0xFFu);
    std::string code = std::string(prefix) + "-" + base64UrlEncode(bytes);
    if (code.size() > kMaxShareCode) return std::nullopt;
    return code;
}

std::optional<std::string> decodeShareCode(std::string_view prefix, std::string_view code, std::string* error) {
    const auto fail = [error](std::string why) -> std::optional<std::string> {
        if (error) *error = std::move(why);
        return std::nullopt;
    };
    const std::string text = cleaned(code);
    const std::string_view kind = kindOf(prefix);
    if (text.size() > kMaxShareCode) return fail("too long");
    const std::size_t dash = text.find('-');
    if (dash == std::string::npos || !config::equalsIgnoreCase(std::string_view(text).substr(0, dash), prefix)) {
        // A code of the other known kind gets a clearer answer than "not a level code".
        for (std::string_view other : {kLevelCodePrefix, kPresetCodePrefix}) {
            if (dash != std::string::npos && !config::equalsIgnoreCase(other, prefix) &&
                config::equalsIgnoreCase(std::string_view(text).substr(0, dash), other))
                return fail(std::format("that is a {} code, not a {} code", kindOf(other), kind));
        }
        return fail(std::format("not a {} code", kind));
    }
    const std::string_view body = std::string_view(text).substr(dash + 1);
    if (body.size() % 4 == 1) return fail("the code is cut short");
    bool canonical = true;
    const auto bytes = decodeLenient(body, &canonical);
    if (!bytes) return fail("the code is damaged");
    if (bytes->size() < kLengthBytes + kCrcBytes) return fail("the code is cut short");
    const std::size_t length = static_cast<std::size_t>(static_cast<unsigned char>((*bytes)[0])) |
                               (static_cast<std::size_t>(static_cast<unsigned char>((*bytes)[1])) << 8);
    const std::size_t expected = kLengthBytes + length + kCrcBytes;
    if (bytes->size() < expected) return fail("the code is cut short");
    if (bytes->size() > expected || !canonical) return fail("the code is damaged");
    std::uint32_t crc = 0;
    for (std::size_t k = 0; k < kCrcBytes; ++k)
        crc |= static_cast<std::uint32_t>(static_cast<unsigned char>((*bytes)[kLengthBytes + length + k])) << (8 * k);
    if (crc != crcOf(std::string_view(*bytes).substr(0, kLengthBytes + length))) return fail("the code is damaged");
    return bytes->substr(kLengthBytes, length);
}

std::optional<std::string> levelShareCode(const gameplay::LevelDef& level, std::string_view name) {
    gameplay::LevelPack pack;
    pack.name = packSafeName(name);
    pack.levels.push_back(level);
    return encodeShareCode(kLevelCodePrefix, compactPackText(gameplay::serializeLevelPack(pack)));
}

std::optional<gameplay::LevelPack> levelFromShareCode(std::string_view code, const gameplay::LevelLimits& limits, std::string* error) {
    const auto text = decodeShareCode(kLevelCodePrefix, code, error);
    if (!text) return std::nullopt;
    std::string why;
    auto pack = gameplay::parseLevelPack(*text, limits, &why);
    if (!pack) {
        if (error) *error = std::format("the level does not work: {}", why);
        return std::nullopt;
    }
    if (pack->levels.size() != 1) {
        if (error) *error = "a level code holds one level";
        return std::nullopt;
    }
    return pack;
}

} // namespace spindle::arcade
