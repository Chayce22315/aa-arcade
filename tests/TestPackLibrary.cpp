// The pack library (src/arcade/PackLibrary.hpp): difficulty, sorting and filtering, free names, the
// imported list.

#include <string>
#include <vector>

#include "Test.hpp"
#include "arcade/PackLibrary.hpp"
#include "arcade/ShareCode.hpp"
#include "gameplay/LevelPack.hpp"

using namespace spindle;
using namespace spindle::arcade;

namespace {

constexpr double kDeg = 3.14159265358979323846 / 180.0;

gameplay::LevelDef plainLevel() {
    gameplay::LevelDef l;
    l.launchCount = 4;
    l.rotation.initialSpeed = 60.0 * kDeg;
    l.rotation.segments = {{60.0 * kDeg, 0.0, 2.0}};
    return l;
}

gameplay::LevelDef wildLevel() {
    gameplay::LevelDef l;
    l.launchCount = 16;
    for (int i = 0; i < 6; ++i) l.prepins.push_back(static_cast<double>(i) * 60.0 * kDeg);
    l.rotation.initialSpeed = 300.0 * kDeg;
    l.rotation.segments = {{300.0 * kDeg, 0.2, 1.0}, {-320.0 * kDeg, 0.2, 1.0}, {0.0, 0.1, 0.3}, {280.0 * kDeg, 0.2, 1.0}};
    return l;
}

PackEntry entry(std::string file, PackOrigin origin, int levels, double difficulty, std::int64_t modified, std::string name = {}) {
    PackEntry e;
    e.file = std::move(file);
    e.origin = origin;
    gameplay::LevelPack p;
    p.name = name.empty() ? e.file : std::move(name);
    for (int i = 0; i < levels; ++i) p.levels.push_back(plainLevel());
    e.pack = std::move(p);
    e.difficulty = difficulty;
    e.modified = modified;
    return e;
}

PackEntry brokenEntry(std::string file) {
    PackEntry e;
    e.file = std::move(file);
    e.error = "line 3: bad";
    return e;
}

std::vector<std::string> files(const std::vector<PackEntry>& all, const std::vector<std::size_t>& order) {
    std::vector<std::string> out;
    for (std::size_t i : order) out.push_back(all[i].file);
    return out;
}

} // namespace

TEST_CASE(pack_difficulty_rises_with_crowding_speed_and_turns) {
    const double plain = levelDifficulty(plainLevel());
    const double wild = levelDifficulty(wildLevel());
    CHECK(plain >= 0.0);
    CHECK(wild <= kMaxDifficulty);
    CHECK(plain < wild);
    CHECK_EQ(std::string(difficultyName(plain)), std::string("gentle"));
    gameplay::LevelDef boss = wildLevel();
    boss.boss = true;
    CHECK(levelDifficulty(boss) > wild);
    CHECK(levelDifficulty(boss) <= kMaxDifficulty);
    // A pack: mostly the average, partly the hardest level.
    gameplay::LevelPack p;
    p.levels = {plainLevel(), plainLevel(), plainLevel(), wildLevel()};
    const double d = packDifficulty(p);
    CHECK(d > (3.0 * plain + wild) / 4.0);
    CHECK(d < wild);
    CHECK_EQ(packDifficulty(gameplay::LevelPack{}), 0.0);
    // The built-in packs read and look as they should: the last spin is harder than the starter.
    const auto starter = gameplay::starterPack();
    const auto finale = gameplay::finalePack();
    REQUIRE(starter.has_value());
    REQUIRE(finale.has_value());
    CHECK(packDifficulty(*finale) > packDifficulty(*starter));
}

TEST_CASE(pack_difficulty_names_cover_the_scale) {
    CHECK_EQ(std::string(difficultyName(0.0)), std::string("gentle"));
    CHECK_EQ(std::string(difficultyName(3.0)), std::string("steady"));
    CHECK_EQ(std::string(difficultyName(5.0)), std::string("tough"));
    CHECK_EQ(std::string(difficultyName(7.0)), std::string("fierce"));
    CHECK_EQ(std::string(difficultyName(10.0)), std::string("brutal"));
}

TEST_CASE(pack_browse_order_sorts_and_filters) {
    std::vector<PackEntry> all;
    all.push_back(entry("starter", PackOrigin::BuiltIn, 10, 3.0, 0, "Starter"));
    all.push_back(entry("zig", PackOrigin::Mine, 2, 6.0, 300));
    all.push_back(brokenEntry("oops"));
    all.push_back(entry("alpha", PackOrigin::Imported, 5, 1.0, 200));
    all.push_back(entry("mid", PackOrigin::Mine, 5, 4.0, 100));

    CHECK_EQ(files(all, browseOrder(all, PackSort::Name, PackFilter::All)), (std::vector<std::string>{"alpha", "mid", "oops", "starter", "zig"}));
    // Levels: most first (ties by name), the broken file last.
    CHECK_EQ(files(all, browseOrder(all, PackSort::Levels, PackFilter::All)), (std::vector<std::string>{"starter", "alpha", "mid", "zig", "oops"}));
    CHECK_EQ(files(all, browseOrder(all, PackSort::Difficulty, PackFilter::All)), (std::vector<std::string>{"alpha", "starter", "mid", "zig", "oops"}));
    CHECK_EQ(files(all, browseOrder(all, PackSort::Date, PackFilter::All)), (std::vector<std::string>{"zig", "alpha", "mid", "starter", "oops"}));
    CHECK_EQ(files(all, browseOrder(all, PackSort::Name, PackFilter::BuiltIn)), (std::vector<std::string>{"starter"}));
    CHECK_EQ(files(all, browseOrder(all, PackSort::Name, PackFilter::Mine)), (std::vector<std::string>{"alpha", "mid", "oops", "zig"}));
    CHECK_EQ(files(all, browseOrder(all, PackSort::Name, PackFilter::Broken)), (std::vector<std::string>{"oops"}));
}

TEST_CASE(pack_entry_from_text_keeps_the_parse_error) {
    const PackEntry good = packEntryFromText("mine", PackOrigin::Mine, "name = my pack\n[level]\nneedles = 6\nspin = 60/0/2\n", 5, gameplay::defaultLimits());
    CHECK(!good.broken());
    CHECK_EQ(good.title(), std::string("my pack"));
    CHECK_EQ(good.levels(), 1);
    CHECK(good.difficulty > 0.0);
    const PackEntry bad = packEntryFromText("bad", PackOrigin::Mine, "name = x\n[level]\nneedles = lots\n", 5, gameplay::defaultLimits());
    CHECK(bad.broken());
    CHECK_EQ(bad.title(), std::string("bad"));
    CHECK_EQ(bad.levels(), 0);
    CHECK(bad.error.starts_with("line 3"));
    const PackEntry missing = builtInPackEntry("advent", std::nullopt);
    CHECK(missing.broken());
    CHECK(missing.builtIn());
}

TEST_CASE(pack_free_names_never_take_a_file_or_a_built_in) {
    CHECK_EQ(freePackName("my pack", {"other"}), std::string("my pack"));
    CHECK_EQ(freePackName("My Pack", {"my-pack"}), std::string("My Pack 2"));
    CHECK_EQ(freePackName("my pack", {"my-pack", "my-pack-2"}), std::string("my pack 3"));
    CHECK_EQ(freePackName("starter", {}), std::string("starter 2"));
    CHECK_EQ(freePackName("   ", {}), std::string("shared pack"));
    const std::string longName(30, 'x');
    const std::string fitted = freePackName(longName, {});
    CHECK_EQ(fitted.size(), gameplay::kMaxPackName);
    const std::string second = freePackName(longName, {gameplay::packFileName(fitted)});
    CHECK(second.size() <= gameplay::kMaxPackName);
    CHECK(second.ends_with(" 2"));
    CHECK(builtInPackFile("finale"));
    CHECK(!builtInPackFile("finale-2"));
}

TEST_CASE(pack_imported_list_round_trips_and_drops_junk) {
    const auto list = parseImportedList("; a comment\nmy-pack\r\n\n../evil\nmy-pack\nstarter\nShared Thing\nlevels-2\n");
    CHECK_EQ(list, (std::vector<std::string>{"my-pack", "levels-2"}));
    CHECK_EQ(parseImportedList(serializeImportedList(list)), list);
    CHECK(parseImportedList("").empty());
}

// The browser offers "copy this level's code" on every built-in level, so each one must fit in a code.
TEST_CASE(pack_every_built_in_level_travels_as_a_code) {
    for (const auto& pack : {gameplay::starterPack(), gameplay::finalePack(), gameplay::adventPack()}) {
        REQUIRE(pack.has_value());
        for (std::size_t i = 0; i < pack->levels.size(); ++i) {
            const auto code = levelShareCode(pack->levels[i], pack->name);
            CHECK(code.has_value());
            if (!code) continue;
            CHECK(code->size() <= kMaxShareCode);
            const auto back = levelFromShareCode(*code, gameplay::defaultLimits(), nullptr);
            CHECK(back.has_value());
            if (back) CHECK_EQ(back->levels.front().boss, pack->levels[i].boss);
        }
    }
}
