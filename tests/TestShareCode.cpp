// 1.3: share codes (base64url, the length and CRC around the payload, pasted codes) and level codes.

#include <cmath>
#include <string>
#include <string_view>

#include "Test.hpp"
#include "arcade/ShareCode.hpp"
#include "collision/Collision.hpp"
#include "gameplay/Geometry.hpp"
#include "gameplay/LevelPack.hpp"

using namespace spindle;
using namespace spindle::arcade;

namespace {

constexpr double kDeg = gameplay::geom::kPi / 180.0;
constexpr std::string_view kAlphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";

std::string errorOf(std::string_view prefix, std::string_view code) {
    std::string err;
    CHECK(!decodeShareCode(prefix, code, &err).has_value());
    return err;
}

gameplay::LevelDef sampleLevel() {
    gameplay::LevelDef l;
    l.launchCount = 9;
    l.prepins = {10.0 * kDeg, 100.5 * kDeg, 220.25 * kDeg};
    l.rotation.initialSpeed = 60.0 * kDeg;
    l.rotation.segments = {{120.0 * kDeg, 0.5, 2.0}, {-150.0 * kDeg, 0.25, 1.5}};
    l.pickups = {{45.0 * kDeg, gameplay::PowerupKind::Shield}, {300.0 * kDeg, gameplay::PowerupKind::Twin}};
    return l;
}

void checkSameLevel(const gameplay::LevelDef& a, const gameplay::LevelDef& b) {
    constexpr double kAngle = 0.006 * kDeg; // packs keep angles to 0.01 degree
    constexpr double kSpeed = 0.0006 * kDeg;
    CHECK_EQ(a.launchCount, b.launchCount);
    REQUIRE(a.prepins.size() == b.prepins.size());
    for (std::size_t i = 0; i < a.prepins.size(); ++i) CHECK(collision::angularDistance(a.prepins[i], b.prepins[i]) <= kAngle);
    CHECK_NEAR(a.rotation.initialSpeed, b.rotation.initialSpeed, kSpeed);
    REQUIRE(a.rotation.segments.size() == b.rotation.segments.size());
    for (std::size_t i = 0; i < a.rotation.segments.size(); ++i) {
        CHECK_NEAR(a.rotation.segments[i].targetSpeed, b.rotation.segments[i].targetSpeed, kSpeed);
        CHECK_NEAR(a.rotation.segments[i].rampTime, b.rotation.segments[i].rampTime, 0.0006);
        CHECK_NEAR(a.rotation.segments[i].holdTime, b.rotation.segments[i].holdTime, 0.0006);
    }
    REQUIRE(a.pickups.size() == b.pickups.size());
    for (std::size_t i = 0; i < a.pickups.size(); ++i) {
        CHECK(a.pickups[i].kind == b.pickups[i].kind);
        CHECK(collision::angularDistance(a.pickups[i].angle, b.pickups[i].angle) <= kAngle);
    }
}

} // namespace

TEST_CASE(share_base64url_known_vectors) {
    // RFC 4648 section 10, in the URL alphabet without padding.
    const std::pair<std::string_view, std::string_view> vectors[] = {{"", ""},          {"f", "Zg"},         {"fo", "Zm8"},     {"foo", "Zm9v"},
                                                                       {"foob", "Zm9vYg"}, {"fooba", "Zm9vYmE"}, {"foobar", "Zm9vYmFy"}};
    for (const auto& [plain, encoded] : vectors) {
        CHECK_EQ(base64UrlEncode(plain), std::string(encoded));
        CHECK(base64UrlDecode(encoded) == std::optional<std::string>(std::string(plain)));
    }
    CHECK_EQ(base64UrlEncode("\xfb\xff"), std::string("-_8")); // standard base64 "+/8="
    CHECK(base64UrlDecode("-_8") == std::optional<std::string>(std::string("\xfb\xff")));
    std::string all;
    for (int b = 0; b < 256; ++b) all += static_cast<char>(b);
    CHECK(base64UrlDecode(base64UrlEncode(all)) == std::optional<std::string>(all));
    CHECK(!base64UrlDecode("Zg==").has_value()); // padding
    CHECK(!base64UrlDecode("Z").has_value());    // no byte count makes one character
    CHECK(!base64UrlDecode("Zh").has_value());   // leftover bits not zero
    CHECK(!base64UrlDecode("Zm9+").has_value()); // the standard alphabet's '+'
}

TEST_CASE(share_code_round_trip_and_prefixes) {
    const auto code = encodeShareCode(kLevelCodePrefix, "hello, spindle");
    REQUIRE(code.has_value());
    CHECK(code->starts_with("SPL1-"));
    CHECK(decodeShareCode(kLevelCodePrefix, *code, nullptr) == std::optional<std::string>("hello, spindle"));
    std::string lower = *code;
    lower.replace(0, 4, "spl1");
    CHECK(decodeShareCode(kLevelCodePrefix, lower, nullptr) == std::optional<std::string>("hello, spindle"));
    CHECK(encodeShareCode(kLevelCodePrefix, "").has_value());
    CHECK(decodeShareCode(kLevelCodePrefix, *encodeShareCode(kLevelCodePrefix, ""), nullptr) == std::optional<std::string>(""));

    CHECK_EQ(errorOf(kPresetCodePrefix, *code), std::string("that is a level code, not a preset code"));
    CHECK_EQ(errorOf(kLevelCodePrefix, "hello there"), std::string("not a level code"));
    CHECK_EQ(errorOf(kPresetCodePrefix, "XYZ9-abcd"), std::string("not a preset code"));
    CHECK_EQ(errorOf(kLevelCodePrefix, ""), std::string("not a level code"));
}

TEST_CASE(share_code_tolerates_pasted_whitespace) {
    const auto code = encodeShareCode(kPresetCodePrefix, "mode=battle\ntries=3\n");
    REQUIRE(code.has_value());
    std::string pasted = "  `";
    for (std::size_t i = 0; i < code->size(); ++i) {
        pasted += (*code)[i];
        if (i % 7 == 6) pasted += (i % 2) ? "\r\n" : " \t";
    }
    pasted += "`\n";
    CHECK(decodeShareCode(kPresetCodePrefix, pasted, nullptr) == std::optional<std::string>("mode=battle\ntries=3\n"));
    CHECK(decodeShareCode(kPresetCodePrefix, "\"" + *code + "\"", nullptr).has_value());
}

TEST_CASE(share_code_refuses_every_changed_character) {
    const auto code = encodeShareCode(kLevelCodePrefix, "name=x\n[level]\nneedles=6\nspin=80/0/30");
    REQUIRE(code.has_value());
    const std::size_t bodyStart = code->find('-') + 1;
    int refused = 0, tried = 0;
    for (std::size_t i = bodyStart; i < code->size(); ++i) {
        for (std::size_t shift : {std::size_t{1}, std::size_t{17}, std::size_t{63}}) {
            std::string bad = *code;
            const std::size_t at = kAlphabet.find(bad[i]);
            bad[i] = kAlphabet[(at + shift) % kAlphabet.size()];
            ++tried;
            std::string err;
            if (!decodeShareCode(kLevelCodePrefix, bad, &err).has_value()) {
                ++refused;
                CHECK(err == "the code is damaged" || err == "the code is cut short");
            }
        }
    }
    CHECK_EQ(refused, tried);
    std::string bad = *code;
    bad[bodyStart + 3] = '!';
    CHECK_EQ(errorOf(kLevelCodePrefix, bad), std::string("the code is damaged"));
}

TEST_CASE(share_code_refuses_every_cut) {
    const auto code = encodeShareCode(kLevelCodePrefix, "name=x\n[level]\nneedles=6\nspin=80/0/30");
    REQUIRE(code.has_value());
    const std::size_t bodyStart = code->find('-') + 1;
    for (std::size_t len = bodyStart; len < code->size(); ++len) CHECK_EQ(errorOf(kLevelCodePrefix, code->substr(0, len)), std::string("the code is cut short"));
    CHECK_EQ(errorOf(kLevelCodePrefix, *code + "AAAA"), std::string("the code is damaged")); // more than the length says
}

TEST_CASE(share_code_cap) {
    CHECK(!encodeShareCode(kLevelCodePrefix, std::string(600, 'x')).has_value());
    const auto longest = encodeShareCode(kLevelCodePrefix, std::string(510, 'x'));
    REQUIRE(longest.has_value());
    CHECK(longest->size() <= kMaxShareCode);
    CHECK(decodeShareCode(kLevelCodePrefix, *longest, nullptr).has_value());
    CHECK_EQ(errorOf(kLevelCodePrefix, "SPL1-" + std::string(800, 'A')), std::string("too long"));
}

TEST_CASE(share_level_code_round_trip) {
    const gameplay::LevelDef level = sampleLevel();
    const auto code = levelShareCode(level, "my level");
    REQUIRE(code.has_value());
    CHECK(code->starts_with("SPL1-"));
    CHECK(code->size() <= kMaxShareCode);
    std::string err;
    const auto pack = levelFromShareCode(*code, gameplay::defaultLimits(), &err);
    REQUIRE(pack.has_value());
    CHECK_EQ(pack->name, std::string("my level"));
    REQUIRE(pack->levels.size() == 1);
    checkSameLevel(level, pack->levels[0]);
    // The compact text is still a pack anyone can read.
    const auto text = decodeShareCode(kLevelCodePrefix, *code, nullptr);
    REQUIRE(text.has_value());
    CHECK(text->find(';') != std::string::npos);  // spin segments keep their separator
    CHECK(text->find("; ") == std::string::npos); // ...without the space
    CHECK(text->find("[level]") != std::string::npos);

    // Every built-in level travels too.
    const auto starter = gameplay::starterPack();
    REQUIRE(starter.has_value());
    for (const gameplay::LevelDef& l : starter->levels) {
        const auto c = levelShareCode(l, starter->name);
        REQUIRE(c.has_value());
        const auto back = levelFromShareCode(*c, gameplay::defaultLimits(), nullptr);
        REQUIRE(back.has_value());
        checkSameLevel(l, back->levels[0]);
    }
}

TEST_CASE(share_level_code_refuses_two_levels_and_bad_levels) {
    std::string err;
    const auto two = encodeShareCode(kLevelCodePrefix, "name=x\n[level]\nneedles=6\nspin=80/0/30\n[level]\nneedles=7\nspin=90/0/30");
    REQUIRE(two.has_value());
    CHECK(!levelFromShareCode(*two, gameplay::defaultLimits(), &err).has_value());
    CHECK_EQ(err, std::string("a level code holds one level"));
    const auto broken = encodeShareCode(kLevelCodePrefix, "name=x\n[level]\nneedles=0\nspin=80/0/30");
    REQUIRE(broken.has_value());
    CHECK(!levelFromShareCode(*broken, gameplay::defaultLimits(), &err).has_value());
    CHECK(err.starts_with("the level does not work: "));
    CHECK(!levelFromShareCode("SPP1-AAAA", gameplay::defaultLimits(), &err).has_value());
    CHECK_EQ(err, std::string("that is a preset code, not a level code"));
}

TEST_CASE(share_level_code_names_stay_pack_safe) {
    const auto code = levelShareCode(sampleLevel(), "a#b\n  c\td");
    REQUIRE(code.has_value());
    const auto pack = levelFromShareCode(*code, gameplay::defaultLimits(), nullptr);
    REQUIRE(pack.has_value());
    CHECK_EQ(pack->name, std::string("a b c d"));
    const auto unnamed = levelFromShareCode(*levelShareCode(sampleLevel(), "   "), gameplay::defaultLimits(), nullptr);
    REQUIRE(unnamed.has_value());
    CHECK_EQ(unnamed->name, std::string("shared level"));
}

TEST_CASE(share_level_code_too_big_for_a_code_is_refused) {
    gameplay::LevelDef l = sampleLevel();
    l.rotation.segments.clear();
    for (int i = 0; i < 32; ++i) l.rotation.segments.push_back({(i % 2 ? -1.0 : 1.0) * (100.0 + i + 0.123) * kDeg, 0.125, 1.375});
    CHECK(!levelShareCode(l, "a very long level").has_value());
}
