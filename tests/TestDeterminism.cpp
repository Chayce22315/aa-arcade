// The determinism gate (src/arcade/DeterminismGate.hpp): the recorded matches in data/determinism/ play
// back to the committed fingerprints, the fingerprint sees every change, and the tools that regenerate
// the cases and the golden file (spindle_tests --write-golden / --write-determinism-replays).

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <memory>
#include <string>
#include <string_view>

#include "Test.hpp"
#include "arcade/DeterminismGate.hpp"
#include "arcade/Replay.hpp"
#include "assets/EmbeddedAssets.hpp"
#include "bots/BotController.hpp"
#include "gameplay/Geometry.hpp"
#include "gameplay/LevelPack.hpp"
#include "gameplay/LevelScript.hpp"
#include "gameplay/StateHash.hpp"

using namespace spindle;

namespace {

struct CaseSpec {
    std::string_view name;
    gameplay::ModeId mode;
    std::uint32_t seed;
    int startRound;
    int tries = 2;
};

// What each recorded match exercises: knock-outs, shared team tries, mutators, the score target, a boss
// round (round 10 comes first), a level pack, the infinite arcade's round 25 boss and speed ramp, and
// boss rush's boss tiers.
constexpr CaseSpec kSpecs[] = {
    {"battle", gameplay::ModeId::Battle, 0x5eed0001u, 1},  {"teams", gameplay::ModeId::Teams, 0x5eed0002u, 1},
    {"chaos", gameplay::ModeId::Chaos, 0x5eed0003u, 1},    {"bounty", gameplay::ModeId::Bounty, 0x5eed0004u, 1},
    {"boss", gameplay::ModeId::Battle, 0x5eed0005u, 10, 4},   {"gauntlet", gameplay::ModeId::Gauntlet, 0x5eed0006u, 1},
    {"infinite", gameplay::ModeId::Infinite, 0x5eed0007u, 24, 3}, {"bossrush", gameplay::ModeId::BossRush, 0x5eed0008u, 1, 4},
};
constexpr int kRecordSeconds = 80; // long enough for several rounds, short enough to run on every CI job

std::unique_ptr<bots::BotController> makeBot(std::uint64_t seed) {
    std::string err;
    auto brain = bots::BotBrain::create(bots::BotBrain::embeddedSource(), config::Difficulty::Normal, seed, &err);
    return brain ? std::make_unique<bots::BotController>(std::move(brain)) : nullptr;
}

// Four CPUs play the case's match while it is recorded.
arcade::Replay recordCase(const CaseSpec& spec) {
    gameplay::MatchConfig c;
    c.mode = gameplay::modeRules(spec.mode);
    c.seed = spec.seed;
    c.tries = spec.tries;
    c.startRound = spec.startRound;
    c.fireMeter = true;
    c.powerups.assign(gameplay::kAllPowerups.begin(), gameplay::kAllPowerups.end());
    c.tally = gameplay::scoring::TallyStyle::Short;
    std::unique_ptr<gameplay::LevelProvider> levels;
    if (c.mode.levelPack) {
        auto starter = gameplay::starterPack();
        REQUIRE(starter.has_value());
        c.mode.target = static_cast<int>(starter->levels.size());
        levels = std::make_unique<gameplay::PackLevelProvider>(std::move(*starter));
    } else {
        levels = std::make_unique<gameplay::LevelScript>();
    }
    std::vector<gameplay::ParticipantSpec> specs;
    std::array<std::unique_ptr<bots::BotController>, gameplay::kMaxStations> bots;
    for (int s = 0; s < gameplay::kMaxStations; ++s) {
        specs.push_back({s, gameplay::ParticipantKind::Bot});
        bots[static_cast<std::size_t>(s)] = makeBot(spec.seed * 31u + static_cast<std::uint64_t>(s));
        REQUIRE(bots[static_cast<std::size_t>(s)] != nullptr);
    }
    gameplay::Match m(c, specs, *levels);
    arcade::ReplayRecorder rec;
    rec.begin(m.config(), specs, spec.mode, "determinism-gate");
    bool sawBoss = false;
    for (int i = 0; i < kRecordSeconds * gameplay::geom::kTickRate && !m.over(); ++i) {
        std::array<int, gameplay::kMaxStations> fire{};
        for (const auto& e : m.takeEvents()) {
            if (e.type == gameplay::MatchEventType::RoundStarted)
                for (auto& b : bots) b->beginRound(false);
            sawBoss = sawBoss || e.type == gameplay::MatchEventType::BossRound;
        }
        if (m.phase() == gameplay::MatchPhase::Playing)
            for (int s = 0; s < gameplay::kMaxStations; ++s)
                if (m.stationInRound(s))
                    fire[static_cast<std::size_t>(s)] = bots[static_cast<std::size_t>(s)]->think(m.rotor().state(), m.field(s), m.roundTime(),
                                                                                                m.roundTimeLeft(), m.tickCount() + 1);
        rec.record(m.tickCount(), fire);
        m.tick(fire);
    }
    rec.finish(m);
    REQUIRE(rec.finished());
    if (spec.startRound % 10 == 0 || spec.mode == gameplay::ModeId::BossRush || spec.mode == gameplay::ModeId::Infinite) REQUIRE(sawBoss);
    return rec.replay();
}

} // namespace

namespace test {

int writeDeterminismReplays(const char* dir) {
    for (const CaseSpec& spec : kSpecs) {
        arcade::Replay r;
        try {
            r = recordCase(spec);
        } catch (const RequireFailed&) {
            std::fprintf(stderr, "could not record the %.*s case\n", static_cast<int>(spec.name.size()), spec.name.data());
            return 1;
        }
        const std::string path = std::string(dir) + "/" + std::string(spec.name) + ".replay";
        std::ofstream out(path, std::ios::binary);
        out << r.serialize();
        if (!out) {
            std::fprintf(stderr, "could not write %s\n", path.c_str());
            return 1;
        }
        std::printf("wrote %s (%zu presses, %llu ticks)\n", path.c_str(), r.presses.size(), static_cast<unsigned long long>(r.endTick));
    }
    return 0;
}

int writeDeterminismGolden(const char* path) {
    std::string why;
    const auto runs = arcade::runEmbeddedGateCases(&why);
    if (!runs) {
        std::fprintf(stderr, "determinism gate: %s\n", why.c_str());
        return 1;
    }
    std::ofstream out(path, std::ios::binary);
    out << arcade::formatGolden(*runs);
    if (!out) {
        std::fprintf(stderr, "could not write %s\n", path);
        return 1;
    }
    std::printf("wrote %s (%zu cases); rebuild to embed it\n", path, runs->size());
    return 0;
}

} // namespace test

TEST_CASE(determinism_gate_matches_the_golden_fingerprints) {
    const arcade::GateResult r = arcade::runDeterminismGate();
    for (const std::string& p : r.problems) test::fail(__FILE__, __LINE__, "determinism gate: " + p);
    CHECK(r.ok);
    CHECK(r.cases == static_cast<int>(arcade::gateCaseNames().size()));
    CHECK(r.checkpoints > 100);
}

TEST_CASE(determinism_recorded_cases_cover_what_they_say) {
    for (std::string_view name : arcade::gateCaseNames()) {
        const auto text = assets::embeddedText("determinism/" + std::string(name) + ".replay");
        REQUIRE(text.has_value());
        const auto r = arcade::Replay::parse(*text);
        REQUIRE(r.has_value());
        CHECK(r->participants.size() == 4u);
        CHECK(!r->presses.empty());
        if (name == "boss") CHECK(r->config.startRound == 10);
        if (name == "gauntlet") CHECK(r->config.mode.levelPack && r->config.mode.target > 1);
        if (name == "infinite") CHECK(r->mode == gameplay::ModeId::Infinite && r->config.startRound == 24);
        if (name == "bossrush") CHECK(r->mode == gameplay::ModeId::BossRush && r->config.mode.bossTiers);
    }
}

// The extras' cases reach what they are there for: infinite crosses its round 25 boss into the speed
// ramp, boss rush plays boss rounds only.
TEST_CASE(determinism_extra_mode_cases_reach_their_bosses_and_ramp) {
    for (std::string_view name : {std::string_view("infinite"), std::string_view("bossrush")}) {
        const auto text = assets::embeddedText("determinism/" + std::string(name) + ".replay");
        REQUIRE(text.has_value());
        const auto r = arcade::Replay::parse(*text);
        REQUIRE(r.has_value());
        gameplay::LevelScript levels;
        gameplay::Match m(r->config, r->participants, levels);
        arcade::ReplayPlayer player(*r);
        int bosses = 0, rounds = 0, highest = 0;
        while (!m.over() && !player.done(m.tickCount())) {
            m.tick(player.presses(m.tickCount()));
            for (const auto& e : m.takeEvents()) {
                if (e.type == gameplay::MatchEventType::RoundReady) {
                    ++rounds;
                    highest = std::max(highest, e.value);
                }
                if (e.type == gameplay::MatchEventType::BossRound) ++bosses;
            }
        }
        std::printf("%.*s: %d rounds, up to round %d, %d boss rounds\n", static_cast<int>(name.size()), name.data(), rounds, highest, bosses);
        if (name == "infinite") {
            CHECK(highest > gameplay::kInfiniteRampAfter);
            CHECK(bosses >= 1);
        } else {
            CHECK(rounds >= 2);
            CHECK_EQ(bosses, rounds);
        }
    }
}

TEST_CASE(determinism_golden_file_round_trips) {
    std::vector<arcade::GateRun> runs = {{"battle", {{240, 0x0123456789abcdefull}, {480, 0xfedcba9876543210ull}}}, {"teams", {{17, 1}}}};
    const std::string text = arcade::formatGolden(runs);
    const auto back = arcade::parseGolden(text, nullptr);
    REQUIRE(back.has_value());
    CHECK(*back == runs);
    std::string why;
    CHECK(!arcade::parseGolden("battle 240\n", &why).has_value());
    CHECK(!why.empty());
    CHECK(!arcade::parseGolden("battle x 12\n", nullptr).has_value());
    CHECK(!arcade::parseGolden("battle 240 zz\n", nullptr).has_value());
}

TEST_CASE(determinism_state_hash_follows_the_simulation) {
    gameplay::MatchConfig c;
    c.seed = 77;
    const std::vector<gameplay::ParticipantSpec> specs = {{0, gameplay::ParticipantKind::Human}, {1, gameplay::ParticipantKind::Human}};
    gameplay::LevelScript la, lb;
    gameplay::Match a(c, specs, la), b(c, specs, lb);
    CHECK(gameplay::stateHash(a) == gameplay::stateHash(b));
    const std::uint64_t start = gameplay::stateHash(a);
    std::array<int, gameplay::kMaxStations> none{}, press{};
    press[1] = 1;
    // Same presses: the same fingerprint on every tick, and each tick moves it (the clock is in it).
    std::uint64_t previous = start;
    bool moved = true;
    for (int i = 0; i < 6 * gameplay::geom::kTickRate; ++i) {
        a.tick(none);
        b.tick(none);
        CHECK(gameplay::stateHash(a) == gameplay::stateHash(b));
        moved = moved && gameplay::stateHash(a) != previous;
        previous = gameplay::stateHash(a);
    }
    CHECK(moved);
    // One press on one side only: the fingerprints part.
    gameplay::LevelScript lc, ld;
    gameplay::Match x(c, specs, lc), y(c, specs, ld);
    bool differed = false;
    for (int i = 0; i < 6 * gameplay::geom::kTickRate; ++i) {
        const bool playing = x.phase() == gameplay::MatchPhase::Playing;
        x.tick(none);
        y.tick(playing && !differed ? press : none);
        if (playing && !differed) differed = true;
    }
    CHECK(differed);
    CHECK(gameplay::stateHash(x) != gameplay::stateHash(y));
}

// The level script's hash is part of the online build id, so a Windows checkout that turned data/ into
// CRLF made a build no phone could join. .gitattributes keeps data/ LF; this catches a checkout that did
// not apply it (on Windows: re-checkout data/, or clone again).
TEST_CASE(determinism_embedded_text_has_the_same_bytes_on_every_platform) {
    std::string withCarriageReturns;
    int textFiles = 0;
    for (const assets::EmbeddedFile& f : assets::embeddedFiles()) {
        const std::string_view path(f.path);
        if (path.ends_with(".wav") || path.ends_with(".png")) continue;
        ++textFiles;
        const std::string_view bytes(reinterpret_cast<const char*>(f.data), f.size);
        if (bytes.find('\r') != std::string_view::npos) withCarriageReturns += std::string(path) + " ";
    }
    CHECK(textFiles >= 20);
    CHECK_EQ(withCarriageReturns, std::string{});
}
