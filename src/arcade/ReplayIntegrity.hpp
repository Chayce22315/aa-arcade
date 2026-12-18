#pragma once

#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "arcade/Replay.hpp"

// The service menu's replay check (docs/SERVICE_MENU.md "Replay check"): every saved record game is
// played again headless and its final scores compared with the ones it saved. A replay recorded by
// another build (or level script) cannot be expected to match, so it is reported, not played. The work
// is done a slice of match ticks at a time, so a frame never waits on it.
namespace spindle::arcade {

enum class ReplayVerdict { Pending, Running, Ok, Mismatch, OtherBuild, Unreadable };
std::string_view replayVerdictName(ReplayVerdict v); // "ok", "mismatch", "other build", ...

struct ReplayCheckFile {
    std::string label; // what the page calls it: the mode the file is for
    std::string text;
};

struct ReplayCheckRow {
    std::string label;  // the file's label
    ReplayVerdict verdict = ReplayVerdict::Pending;
    std::string detail; // "ABC 12345 points, 18000 ticks"; what differed; the other build's id
};

// Match ticks played per service menu update (240 a second): about 60 times real time, a few
// milliseconds of work per update at most.
inline constexpr std::size_t kReplayCheckTicksPerUpdate = 60;

class ReplayIntegrity {
public:
    using Levels = std::function<gameplay::LevelProvider&(gameplay::ModeId)>;

    ReplayIntegrity();
    ~ReplayIntegrity();
    ReplayIntegrity(const ReplayIntegrity&) = delete;
    ReplayIntegrity& operator=(const ReplayIntegrity&) = delete;

    // Starts over with these files: `build` is this build's replay id, `levels` gives each mode's levels.
    void start(std::vector<ReplayCheckFile> files, std::string build, Levels levels);
    // Plays up to `budget` more match ticks (reading and judging files costs none); true while work remains.
    bool step(std::size_t budget);
    bool started() const { return started_; }
    bool running() const { return started_ && next_ < rows_.size(); }
    const std::vector<ReplayCheckRow>& rows() const { return rows_; }
    int count(ReplayVerdict v) const;
    // "3 ok, 1 mismatch, 1 other build"; "no saved replays"; "checking 2 of 5".
    std::string summary() const;
    // The share of the replay being played that is done, 0..1 (0 when none is).
    double currentProgress() const;

private:
    void judge(std::size_t index);

    std::vector<ReplayCheckFile> files_;
    std::vector<ReplayCheckRow> rows_;
    std::string build_;
    Levels levels_;
    std::size_t next_ = 0;
    bool started_ = false;
    std::optional<Replay> current_;    // declared before run_: the run points into it
    std::unique_ptr<ReplayRun> run_;
};

} // namespace spindle::arcade
