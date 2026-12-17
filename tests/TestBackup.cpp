// The spindle backup text (src/arcade/Backup.hpp): round trips, survives a clipboard, refuses damage.

#include <string>

#include "Test.hpp"
#include "arcade/Backup.hpp"
#include "config/IniDocument.hpp"

using namespace spindle;

namespace {

arcade::Backup sample() {
    arcade::Backup b;
    b.made = "2026-12-17";
    b.build = "1.3.0+abc+def";
    b.files.push_back({"progress.ini", "[Stats]\nmatches = 12\n\n[Achievements]\nfirst_pin = 1\n"});
    b.files.push_back({"records.ini", "[battle]\nhighest_score = 1200 AAA 2026-12-01"});
    b.files.push_back({"packs/my-pack.pack", "name = my pack\n[level]\nneedles = 8\n  pins = 0, 90\n"});
    b.files.push_back({"presets.ini", ""});
    return b;
}

std::string replaceAll(std::string s, std::string_view from, std::string_view to) {
    for (std::size_t at = 0; (at = s.find(from, at)) != std::string::npos; at += to.size()) s.replace(at, from.size(), to);
    return s;
}

} // namespace

TEST_CASE(backup_round_trips_every_file_exactly) {
    const arcade::Backup b = sample();
    const std::string text = arcade::serializeBackup(b);
    std::string err;
    const auto back = arcade::parseBackup(text, &err);
    REQUIRE(back.has_value());
    CHECK_EQ(err, std::string{});
    CHECK(*back == b);
    CHECK(back->find("records.ini") != nullptr);
    CHECK(back->find("nope.ini") == nullptr);
}

TEST_CASE(backup_survives_crlf_trailing_spaces_and_text_around_it) {
    const std::string text = arcade::serializeBackup(sample());
    std::string mangled = "hey, here is my spindle save:\r\n\r\n" + replaceAll(replaceAll(text, "\n", "  \r\n"), "| \r\n", "|\r\n");
    mangled += "\r\n--\r\nsent from my phone\r\n";
    std::string err;
    const auto back = arcade::parseBackup(mangled, &err);
    REQUIRE(back.has_value());
    CHECK(*back == sample());
}

TEST_CASE(backup_refuses_damage_unknown_files_and_other_text) {
    const std::string text = arcade::serializeBackup(sample());
    std::string err;
    CHECK(!arcade::parseBackup("hello there", &err).has_value());
    CHECK_EQ(err, std::string("not a spindle backup"));
    CHECK(!arcade::parseBackup(replaceAll(text, "matches = 12", "matches = 99"), &err).has_value());
    CHECK(err.find("checksum") != std::string::npos);
    CHECK(!arcade::parseBackup(replaceAll(text, "@ records.ini", "@ ../evil.ini"), &err).has_value());
    CHECK(err.find("unknown file") != std::string::npos);
    CHECK(!arcade::parseBackup(replaceAll(text, "spindle-backup 1", "spindle-backup 2"), &err).has_value());
    CHECK(err.find("newer spindle") != std::string::npos);
    CHECK(!arcade::parseBackup(replaceAll(text, "checksum = ", "check = "), &err).has_value());
    // A file cut off the end changes the checksum too.
    CHECK(!arcade::parseBackup(text.substr(0, text.rfind("@ presets.ini")), &err).has_value());
}

TEST_CASE(backup_names_stay_inside_the_save_folder) {
    CHECK(arcade::backupNameAllowed("progress.ini"));
    CHECK(arcade::backupNameAllowed("settings.ini"));
    CHECK(arcade::backupNameAllowed("packs/my-pack.pack"));
    CHECK(!arcade::backupNameAllowed("packs/../x.pack"));
    CHECK(!arcade::backupNameAllowed("packs/My Pack.pack"));
    CHECK(!arcade::backupNameAllowed("packs/.pack"));
    CHECK(!arcade::backupNameAllowed("bookkeeping.ini"));
    CHECK(!arcade::backupNameAllowed("/etc/passwd"));
    CHECK_EQ(arcade::backupFileName("2026-12-17"), std::string("spindle-backup-2026-12-17.txt"));
    CHECK_EQ(arcade::backupFileName("today"), std::string("spindle-backup.txt"));
}

TEST_CASE(backup_carries_only_the_transferable_settings) {
    const std::string ini = "; settings\n[Display]\nresolution = 1920x1080\n[Appearance]\ntheme = spindle\n; a comment\nneedle_skin = gold\n"
                            "[Audio]\nmaster_volume = 40\n[Arcade]\nfree_play = 1\n[Keys.Player1]\nfire = SPACE\n[Online]\nrelay = x\n";
    const std::string subset = arcade::transferableSettings(ini);
    CHECK(subset.find("theme = spindle") != std::string::npos);
    CHECK(subset.find("master_volume = 40") != std::string::npos);
    CHECK(subset.find("fire = SPACE") != std::string::npos);
    CHECK(subset.find("resolution") == std::string::npos);
    CHECK(subset.find("free_play") == std::string::npos);
    CHECK(subset.find("relay") == std::string::npos);

    config::IniDocument here = config::IniDocument::parse("[Display]\nresolution = auto\n[Appearance]\ntheme = classic\n[Online]\nrelay = mine\n");
    CHECK_EQ(arcade::applyTransferableSettings(here, subset + "[Online]\nrelay = theirs\n"), 4);
    CHECK(here.get("Appearance", "theme") == std::optional<std::string>("spindle"));
    CHECK(here.get("Appearance", "needle_skin") == std::optional<std::string>("gold"));
    CHECK(here.get("Display", "resolution") == std::optional<std::string>("auto"));
    CHECK(here.get("Online", "relay") == std::optional<std::string>("mine"));
}
