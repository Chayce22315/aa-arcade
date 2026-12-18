// 1.3: the service menu's diagnostics pages (formatting, the controller database, test signals, the
// storage scan, the network check's pure half and the replay check's bookkeeping).

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "Test.hpp"
#include "arcade/Replay.hpp"
#include "arcade/ReplayIntegrity.hpp"
#include "gameplay/LevelScript.hpp"
#include "menus/Diagnostics.hpp"
#include "net/RelayAddress.hpp"
#include "net/RelayProbe.hpp"
#include "net/WebSocket.hpp"

using namespace spindle;
using namespace spindle::menus;

namespace {

// A short replay: four humans, a few presses, stopped after a few seconds of play.
arcade::Replay shortReplay(gameplay::LevelProvider& levels, const std::string& build) {
    arcade::Replay r;
    r.build = build;
    r.mode = gameplay::ModeId::Battle;
    r.name = "ABC";
    r.station = 0;
    r.config.mode = gameplay::modeRules(gameplay::ModeId::Battle);
    r.config.seed = 77;
    for (int s = 0; s < gameplay::kMaxStations; ++s) r.participants.push_back({s, gameplay::ParticipantKind::Human});
    for (std::uint64_t t = 900; t < 2400; t += 120) r.presses.push_back({t, static_cast<int>(t / 120 % 4), 1});
    r.endTick = 2400;
    r.finalScores = arcade::runReplay(r, levels);
    r.score = r.finalScores[0];
    return r;
}

} // namespace

TEST_CASE(diagnostics_formatting) {
    CHECK(formatBytes(0) == "0 B");
    CHECK(formatBytes(1023) == "1023 B");
    CHECK(formatBytes(1536) == "1.5 KB");
    CHECK(formatBytes(12u * 1024u * 1024u) == "12.0 MB");
    CHECK(formatBytes(5ull * 1024ull * 1024ull * 1024ull) == "5.0 GB");
    CHECK(shortenMiddle("short", 10) == "short");
    CHECK(shortenMiddle("/home/someone/.local/share/spindle", 16) == "/home/...spindle");
    CHECK_EQ(shortenMiddle("/home/someone/.local/share/spindle", 16).size(), std::size_t{16});
    CHECK(formatMs(std::nullopt) == "-");
    CHECK(formatMs(0.84) == "0.8 ms");
    CHECK(formatMs(41.6) == "42 ms");
    CHECK(formatMs(-1.0) == "-");
    CHECK(formatAudioFormat(48000, 480) == "48000 Hz, 480 frames (10.0 ms)");
    CHECK(formatAudioFormat(44100, 0) == "44100 Hz");
    CHECK(formatAudioFormat(0, 512) == "unknown");
    CHECK(formatBattery(BatteryState::OnBattery, 55) == "on battery 55%");
    CHECK(formatBattery(BatteryState::Charging, -1) == "charging");
    CHECK(formatBattery(BatteryState::Wired, 100) == "wired");
    CHECK(formatBattery(BatteryState::Unknown, 20) == "unknown");
}

TEST_CASE(diagnostics_controller_database_guids_and_mapping_source) {
    CHECK(normalizeGuid("030000005E040000E002000000000000") == "030000005e040000e002000000000000");
    CHECK(normalizeGuid("03001234" "5e040000e002000000000000") == "030000005e040000e002000000000000"); // CRC ignored
    CHECK(normalizeGuid("not a guid").empty());
    CHECK(normalizeGuid("zz0000005e040000e002000000000000").empty());
    const std::string db = "# a comment\n"
                           "030000005e040000e002000000000000,Xbox One,a:b0,b:b1,platform:Windows,\r\n"
                           "050000004c050000cc09000000010000,PS4,a:b0,platform:Linux,\n"
                           "03000000aaaa0000bbbb000000000000,No platform,a:b0,\n"
                           "  \n"
                           "badline\n";
    const auto windows = parseControllerDbGuids(db, "Windows");
    CHECK_EQ(windows.size(), std::size_t{2});
    CHECK(windows.contains("030000005e040000e002000000000000"));
    CHECK(windows.contains("03000000aaaa0000bbbb000000000000"));
    const auto onLinux = parseControllerDbGuids(db, "Linux");
    CHECK(onLinux.contains("050000004c050000cc09000000010000"));
    CHECK(!onLinux.contains("030000005e040000e002000000000000"));
    CHECK(mappingSource(true, true) == MappingSource::Database);
    CHECK(mappingSource(true, false) == MappingSource::BuiltIn);
    CHECK(mappingSource(false, true) == MappingSource::None);
    CHECK(mappingSourceName(MappingSource::Database) == "gamecontrollerdb.txt");
}

TEST_CASE(diagnostics_audio_test_signals) {
    const int rate = 44100;
    const auto tone = makeTestTone(rate, kTestToneHz, kTestToneSeconds, kTestGain);
    CHECK_EQ(tone.size(), std::size_t{44100});
    float peak = 0.0f;
    int crossings = 0;
    for (std::size_t i = 0; i < tone.size(); ++i) {
        peak = std::max(peak, std::fabs(tone[i]));
        if (i > 0 && (tone[i - 1] < 0.0f) != (tone[i] < 0.0f)) ++crossings;
    }
    CHECK(peak <= kTestGain + 1e-6f);
    CHECK(peak > kTestGain * 0.99f);
    CHECK(std::abs(crossings - 2000) <= 4); // two per cycle
    CHECK(std::fabs(tone.front()) < 1e-6f);  // the fades: no click at either end
    CHECK(std::fabs(tone.back()) < 1e-6f);
    const auto sweep = makeSweep(rate, kSweepFromHz, kSweepToHz, kSweepSeconds, kTestGain);
    CHECK_EQ(sweep.size(), static_cast<std::size_t>(rate * 3));
    // Low at the start, high at the end: count crossings in the first and last tenth.
    const auto count = [&sweep](std::size_t from, std::size_t to) {
        int n = 0;
        for (std::size_t i = from + 1; i < to; ++i)
            if ((sweep[i - 1] < 0.0f) != (sweep[i] < 0.0f)) ++n;
        return n;
    };
    const std::size_t tenth = sweep.size() / 10;
    CHECK(count(sweep.size() - tenth, sweep.size()) > 10 * count(0, tenth));
    CHECK(makeTestTone(0, 1000.0, 1.0, 0.3f).empty());
}

TEST_CASE(diagnostics_storage_scan) {
    namespace fs = std::filesystem;
    const fs::path root = fs::temp_directory_path() /
                          ("spindle_storage_test_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    fs::create_directories(root / "packs");
    const auto write = [](const fs::path& p, std::size_t bytes) { std::ofstream(p, std::ios::binary) << std::string(bytes, 'x'); };
    write(root / "settings.ini", 100);
    write(root / "packs" / "a.pack", 10);
    write(root / "packs" / "b.pack", 20);
    write(root / "packs" / "notes.txt", 5);
    const auto r = scanStorage(root, {{"settings.ini", root / "settings.ini"}, {"progress.ini", root / "progress.ini"}},
                               {{"packs", {root / "packs", ".pack"}}, {"replays", {root / "replays", ".txt"}}});
    CHECK_EQ(r.files.size(), std::size_t{2});
    CHECK(r.files[0].bytes == std::uint64_t{100});
    CHECK(!r.files[1].bytes);
    CHECK_EQ(r.folders.size(), std::size_t{2});
    CHECK_EQ(r.folders[0].files, 2);
    CHECK_EQ(r.folders[0].bytes, std::uint64_t{30});
    CHECK_EQ(r.folders[1].files, 0); // not there: none
    CHECK(r.freeBytes.has_value());
    std::error_code ec;
    fs::remove_all(root, ec);
}

TEST_CASE(diagnostics_network_check_pure_half) {
    CHECK_EQ(net::parseHttpStatus("HTTP/1.1 200 OK\r\nContent-Type: text/plain\r\n\r\nspindle relay"), 200);
    CHECK_EQ(net::parseHttpStatus("HTTP/1.0 426 Upgrade Required\r\n"), 426);
    CHECK_EQ(net::parseHttpStatus("SSH-2.0-OpenSSH"), 0);
    CHECK_EQ(net::parseHttpStatus("HTTP/1.1 2x0 OK"), 0);
    CHECK_EQ(net::parseHttpStatus(""), 0);
    const auto url = net::parseWsUrl("wss://relay.example.com/base");
    REQUIRE(url.has_value());
    const std::string req = net::wsProbeRequest(*url, "spindle-test");
    CHECK(req.starts_with("GET /base HTTP/1.1\r\n"));
    CHECK(req.find("Host: relay.example.com\r\n") != std::string::npos);
    CHECK(req.find("Upgrade") == std::string::npos); // nothing is upgraded
    CHECK(req.ends_with("\r\n\r\n"));
    const auto plain = net::parseWsUrl("ws://127.0.0.1:8787");
    REQUIRE(plain.has_value());
    CHECK(net::wsProbeRequest(*plain, "x").starts_with("GET / HTTP/1.1\r\nHost: 127.0.0.1:8787\r\n"));
    const auto udp = net::relayTarget("relay.example.com", "");
    REQUIRE(udp.has_value());
    CHECK(net::describeRelay(*udp) == "udp relay.example.com:47100");
    const auto ws = net::relayTarget("", "wss://relay.example.com");
    REQUIRE(ws.has_value());
    CHECK(net::describeRelay(*ws) == "wss://relay.example.com");
    // Before any check: idle, nothing measured.
    net::RelayProbe probe;
    CHECK(!probe.running());
    CHECK(probe.check().state == net::RelayCheck::State::Idle);
    CHECK(!probe.check().dnsMs);
}

TEST_CASE(diagnostics_replay_check_bookkeeping) {
    gameplay::LevelScript levels;
    const arcade::Replay good = shortReplay(levels, "this-build");
    arcade::Replay bad = good;
    bad.finalScores[1] += 50;
    arcade::Replay old = good;
    old.build = "1.2.1+abc+def";
    std::vector<arcade::ReplayCheckFile> files{{"battle.txt", good.serialize()},
                                               {"marathon.txt", "this is not a replay"},
                                               {"blitz.txt", bad.serialize()},
                                               {"race.txt", old.serialize()}};
    gameplay::LevelScript checking;
    arcade::ReplayIntegrity check;
    CHECK(!check.started());
    CHECK(check.summary() == "not run yet");
    check.start(files, "this-build", [&checking](gameplay::ModeId) -> gameplay::LevelProvider& { return checking; });
    CHECK(check.running());
    CHECK_EQ(check.rows().size(), std::size_t{4});
    CHECK(check.rows()[0].verdict == arcade::ReplayVerdict::Pending);
    // A small budget: never more than that many ticks per step, so it takes many steps.
    int steps = 0;
    while (check.step(100) && steps < 1000) ++steps;
    CHECK(steps >= 2 * 2400 / 100 - 2);
    CHECK(!check.running());
    CHECK(check.rows()[0].verdict == arcade::ReplayVerdict::Ok);
    CHECK(check.rows()[0].label == "battle.txt");
    CHECK(check.rows()[0].detail.starts_with("ABC "));
    CHECK(check.rows()[1].verdict == arcade::ReplayVerdict::Unreadable);
    CHECK(check.rows()[1].label == "marathon.txt");
    CHECK(check.rows()[2].verdict == arcade::ReplayVerdict::Mismatch);
    CHECK(check.rows()[2].detail.find("P2") != std::string::npos);
    CHECK(check.rows()[3].verdict == arcade::ReplayVerdict::OtherBuild);
    CHECK(check.rows()[3].detail == "1.2.1+abc+def");
    CHECK(check.summary() == "1 ok, 1 mismatch, 1 other build, 1 unreadable");
    CHECK_EQ(check.count(arcade::ReplayVerdict::Ok), 1);
    // No files at all.
    check.start({}, "this-build", [&checking](gameplay::ModeId) -> gameplay::LevelProvider& { return checking; });
    CHECK(!check.step(arcade::kReplayCheckTicksPerUpdate));
    CHECK(check.summary() == "no saved replays");
}
