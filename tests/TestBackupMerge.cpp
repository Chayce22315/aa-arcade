// Making and merging backups (src/arcade/BackupMerge.hpp): export then import is equal, importing twice
// changes nothing, and each kind of save merges by its own rule.

#include <string>

#include "Test.hpp"
#include "arcade/BackupMerge.hpp"
#include "arcade/Presets.hpp"
#include "arcade/Progress.hpp"
#include "arcade/Records.hpp"
#include "config/IniDocument.hpp"
#include "gameplay/LevelPack.hpp"

using namespace spindle;
using namespace spindle::arcade;

namespace {

const std::string kPackA = "name = my pack\n[level]\nneedles = 6\nspin = 60/0/2\n";
const std::string kPackB = "name = other levels\n[level]\nneedles = 9\npins = 0, 90\nspin = 90/0/1; -90/0/1\n";

Progress progressOf(std::string_view text) { return Progress::parse(config::IniDocument::parse(text)); }
Records recordsOf(std::string_view text) { return Records::parse(config::IniDocument::parse(text)); }

std::string presetsText(std::initializer_list<std::string> names) {
    Presets p;
    for (const std::string& n : names) {
        MatchPreset m;
        m.name = n;
        p.add(m);
    }
    return p.serialize();
}

SaveTexts cabinet() {
    SaveTexts s;
    s.progress = "[Stats]\nmatches = 12\nneedles = 300\nbest_score = 4000\n\n[Achievements]\nfirst_pin = 1\nround_10 = 1\n\n[Tiers]\nfirst_pin = silver\n";
    s.records = "[battle]\nhighest_score = 4000, AAA, 2026-12-01\n";
    s.presets = presetsText({"quick", "slow"});
    s.settings = "[Display]\nfullscreen = windowed\n\n[Appearance]\ntheme = neon\n\n[Audio]\nmaster = 80\n";
    s.packs = {{"my-pack", kPackA}};
    return s;
}

// Round trips through the text, as a file or the clipboard would carry it.
Backup carried(const SaveTexts& s) {
    const auto b = parseBackup(serializeBackup(makeBackup(s, "2026-12-17", "1.3.0+test")), nullptr);
    REQUIRE(b.has_value());
    return *b;
}

} // namespace

TEST_CASE(backup_export_then_import_into_an_empty_cabinet_is_equal) {
    const SaveTexts here = cabinet();
    const Backup b = carried(here);
    CHECK(b.find("progress.ini") != nullptr);
    CHECK(b.find("packs/my-pack.pack") != nullptr);
    SaveTexts withStarter = here;
    withStarter.packs.push_back({"starter", kPackB});
    CHECK(makeBackup(withStarter, "", "").find("packs/starter.pack") == nullptr); // a built-in's name never travels
    const BackupMerge m = planBackupImport(b, SaveTexts{});
    CHECK(m.changes());
    const SaveTexts there = m.applied(SaveTexts{});
    CHECK(progressOf(there.progress) == progressOf(here.progress));
    CHECK(recordsOf(there.records) == recordsOf(here.records));
    CHECK(Presets::parse(config::IniDocument::parse(there.presets)) == Presets::parse(config::IniDocument::parse(here.presets)));
    // Only the settings that travel: the display stays the new device's.
    CHECK_EQ(transferableSettings(there.settings), transferableSettings(here.settings));
    CHECK(!config::IniDocument::parse(there.settings).get("Display", "fullscreen").has_value());
    REQUIRE(there.packs.size() == 1u);
    CHECK_EQ(there.packs[0].name, std::string("my-pack"));
    CHECK_EQ(there.packs[0].text, kPackA);
    CHECK_EQ(m.packsAdded, 1);
    CHECK_EQ(m.packsRenamed, 0);
}

TEST_CASE(backup_import_into_the_same_cabinet_changes_nothing) {
    const SaveTexts here = cabinet();
    const BackupMerge m = planBackupImport(carried(here), here);
    CHECK(!m.changes());
    CHECK_EQ(m.achievementsEarned, 0);
    CHECK_EQ(m.statsRaised, 0);
    CHECK_EQ(m.packsAlreadyHere, 1);
    CHECK(m.applied(here) == here);
    // And a merged cabinet stays put when the same backup comes in again.
    SaveTexts other;
    other.packs = {{"my-pack", kPackB}};
    const Backup b = carried(here);
    const SaveTexts once = planBackupImport(b, other).applied(other);
    CHECK(!planBackupImport(b, once).changes());
}

TEST_CASE(backup_merge_keeps_the_best_of_progress_and_records) {
    SaveTexts here = cabinet();
    SaveTexts theirs;
    theirs.progress = "[Stats]\nmatches = 5\nneedles = 900\nbest_score = 100\n\n[Achievements]\nfirst_pin = 1\ncrowned = 1\n\n[Tiers]\nfirst_pin = bronze\n"
                      "crowned = gold\n";
    theirs.records = "[battle]\nhighest_score = 9000, BBB, 2026-12-10\n\n[marathon]\nlongest_survival = 30, CCC, 2026-12-11\n";
    const BackupMerge m = planBackupImport(carried(theirs), here);
    CHECK_EQ(m.achievementsEarned, 1); // crowned
    CHECK_EQ(m.tiersRaised, 1);        // crowned: none -> gold; first pin stays silver
    CHECK_EQ(m.statsRaised, 1);        // needles 300 -> 900
    CHECK_EQ(m.recordsImproved, 2);
    const SaveTexts after = m.applied(here);
    const Progress p = progressOf(after.progress);
    CHECK(p.earned(Achievement::Crowned));
    CHECK(p.earned(Achievement::Round10));
    CHECK(p.tier(Achievement::FirstPin) == Tier::Silver);
    CHECK(p.tier(Achievement::Crowned) == Tier::Gold);
    CHECK_EQ(p.stats().matches, std::uint64_t{12});
    CHECK_EQ(p.stats().needles, std::uint64_t{900});
    CHECK_EQ(p.stats().bestScore, std::int64_t{4000});
    const Records r = recordsOf(after.records);
    CHECK_EQ(r.get(gameplay::ModeId::Battle, RecordKind::HighestScore).value, std::int64_t{9000});
    CHECK_EQ(r.get(gameplay::ModeId::Battle, RecordKind::HighestScore).name, std::string("BBB"));
    CHECK_EQ(r.get(gameplay::ModeId::Marathon, RecordKind::LongestSurvival).value, std::int64_t{30});
    // A worse record never replaces a better one.
    SaveTexts worse;
    worse.records = "[battle]\nhighest_score = 10, ZZZ, 2026-12-12\n";
    CHECK(!planBackupImport(carried(worse), after).records.has_value());
}

TEST_CASE(backup_merge_replaces_presets_and_travelling_settings_only) {
    const SaveTexts here = cabinet();
    SaveTexts theirs;
    theirs.presets = presetsText({"party"});
    theirs.settings = "[Display]\nfullscreen = exclusive\n\n[Appearance]\ntheme = festive\n\n[Audio]\nmaster = 80\n\n[Keys.Station1]\nfire = space\n";
    const BackupMerge m = planBackupImport(carried(theirs), here);
    REQUIRE(m.backupPresets.has_value());
    CHECK_EQ(*m.backupPresets, std::size_t{1});
    CHECK_EQ(m.settingsChanged, 2); // the theme and the key; the volume is the same
    const SaveTexts after = m.applied(here);
    const Presets presets = Presets::parse(config::IniDocument::parse(after.presets));
    REQUIRE(presets.size() == 1u);
    CHECK_EQ(presets.at(0).name, std::string("party"));
    const auto settings = config::IniDocument::parse(after.settings);
    CHECK_EQ(settings.get("Appearance", "theme").value_or(""), std::string("festive"));
    CHECK_EQ(settings.get("Keys.Station1", "fire").value_or(""), std::string("space"));
    CHECK_EQ(settings.get("Display", "fullscreen").value_or(""), std::string("windowed")); // the device's own
    // A backup without presets leaves these alone.
    SaveTexts none;
    none.presets = Presets{}.serialize();
    const BackupMerge keep = planBackupImport(carried(none), here);
    CHECK(!keep.presets.has_value());
    CHECK(!keep.backupPresets.has_value());
}

TEST_CASE(backup_merge_renames_a_pack_whose_file_name_is_taken) {
    SaveTexts here = cabinet(); // my-pack holds kPackA
    // Written by hand (makeBackup never exports a built-in's name, but a backup may come from anywhere).
    Backup theirs;
    theirs.files = {{"packs/my-pack.pack", kPackB}, {"packs/starter.pack", kPackA}, {"packs/broken.pack", "name = x\n[level]\nneedles = lots\n"}};
    const BackupMerge m = planBackupImport(theirs, here);
    CHECK_EQ(m.packsAdded, 1);       // kPackB, renamed
    CHECK_EQ(m.packsRenamed, 1);
    CHECK_EQ(m.packsAlreadyHere, 1); // "starter" carries kPackA's levels, which are here as my-pack
    CHECK_EQ(m.packsBroken, 1);
    REQUIRE(m.newPacks.size() == 1u);
    CHECK_EQ(m.newPacks[0].name, std::string("other-levels"));
    // A clash with the new name too: numbered.
    here.packs.push_back({"other-levels", "name = other levels\n[level]\nneedles = 3\nspin = 30/0/1\n"});
    const BackupMerge again = planBackupImport(theirs, here);
    REQUIRE(again.newPacks.size() == 1u);
    CHECK_EQ(again.newPacks[0].name, std::string("other-levels-2"));
    const auto pack = gameplay::parseLevelPack(again.newPacks[0].text, gameplay::defaultLimits(), nullptr);
    REQUIRE(pack.has_value());
    CHECK_EQ(pack->name, std::string("other levels 2"));
}

TEST_CASE(backup_merge_summary_says_what_changes) {
    SaveTexts theirs;
    theirs.progress = "[Achievements]\ncrowned = 1\n";
    theirs.packs = {{"new-one", kPackB}};
    const BackupMerge m = planBackupImport(carried(theirs), cabinet());
    const auto lines = m.summary();
    REQUIRE(lines.size() == 6u);
    CHECK_EQ(lines[0], std::string("achievements: 1 more earned, 1 medal up"));
    CHECK_EQ(lines[3], std::string("presets: none in the backup - these stay"));
    CHECK_EQ(lines[5], std::string("packs: 1 added"));
}
