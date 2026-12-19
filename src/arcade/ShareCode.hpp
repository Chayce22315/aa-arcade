#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

#include "gameplay/LevelDef.hpp"
#include "gameplay/LevelPack.hpp"

// Share codes (docs/RULES.md "Share codes"): a level or a match preset as one line of text people can
// paste into a chat, "PREFIX-<base64url>". The encoded bytes are the payload's length (2 bytes, little
// endian), the payload, then the CRC-32 of both (4 bytes, little endian), so a code that lost or changed
// a character is refused instead of being read as something else. Pure: the clipboard and the share
// sheet belong to the caller.
namespace spindle::arcade {

inline constexpr std::size_t kMaxShareCode = 700; // the whole code, prefix included
inline constexpr std::string_view kLevelCodePrefix = "SPL1";
inline constexpr std::string_view kPresetCodePrefix = "SPP1";

// RFC 4648 section 5 alphabet, no padding. Decoding refuses padding, other characters and non-zero
// leftover bits, so every text decodes to at most one byte string and back to the same text.
std::string base64UrlEncode(std::string_view bytes);
std::optional<std::string> base64UrlDecode(std::string_view text);

// nullopt when the code would be longer than kMaxShareCode.
std::optional<std::string> encodeShareCode(std::string_view prefix, std::string_view payload);
// The payload of a code made with the same prefix. Whitespace anywhere (a code pasted across lines),
// quotes or backticks around it and the prefix's letter case are ignored. On failure *error says why:
// "not a level code", "the code is cut short", "the code is damaged" or "too long".
std::optional<std::string> decodeShareCode(std::string_view prefix, std::string_view code, std::string* error);

// One level as an SPL1 code: a one-level pack (serializeLevelPack, comments and spaces left out).
// nullopt when the level does not fit in kMaxShareCode (dozens of pins and spin segments).
std::optional<std::string> levelShareCode(const gameplay::LevelDef& level, std::string_view name);
// Reads an SPL1 code back through parseLevelPack, so the usual limits apply; refuses a code holding
// more than one level.
std::optional<gameplay::LevelPack> levelFromShareCode(std::string_view code, const gameplay::LevelLimits& limits, std::string* error);

} // namespace spindle::arcade
