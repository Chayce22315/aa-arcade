#include "arcade/ReplayIntegrity.hpp"

#include <algorithm>
#include <format>

namespace spindle::arcade {

std::string_view replayVerdictName(ReplayVerdict v) {
    switch (v) {
    case ReplayVerdict::Pending: return "waiting";
    case ReplayVerdict::Running: return "checking";
    case ReplayVerdict::Ok: return "ok";
    case ReplayVerdict::Mismatch: return "mismatch";
    case ReplayVerdict::OtherBuild: return "other build";
    case ReplayVerdict::Unreadable: return "unreadable";
    }
    return "waiting";
}

ReplayIntegrity::ReplayIntegrity() = default;
ReplayIntegrity::~ReplayIntegrity() = default;

void ReplayIntegrity::start(std::vector<ReplayCheckFile> files, std::string build, Levels levels) {
    run_.reset();
    current_.reset();
    files_ = std::move(files);
    build_ = std::move(build);
    levels_ = std::move(levels);
    rows_.clear();
    for (const ReplayCheckFile& f : files_) rows_.push_back({f.label, ReplayVerdict::Pending, {}});
    next_ = 0;
    started_ = true;
}

int ReplayIntegrity::count(ReplayVerdict v) const {
    return static_cast<int>(std::count_if(rows_.begin(), rows_.end(), [v](const ReplayCheckRow& r) { return r.verdict == v; }));
}

// Reads the next file and decides whether it needs playing.
void ReplayIntegrity::judge(std::size_t index) {
    ReplayCheckRow& row = rows_[index];
    std::string why;
    auto replay = Replay::parse(files_[index].text, &why);
    if (!replay) {
        row.verdict = ReplayVerdict::Unreadable;
        row.detail = why;
        return;
    }
    if (replay->build != build_) {
        row.verdict = ReplayVerdict::OtherBuild;
        row.detail = replay->build;
        return;
    }
    row.verdict = ReplayVerdict::Running;
    current_ = std::move(*replay);
    run_ = std::make_unique<ReplayRun>(*current_, levels_(current_->mode));
}

bool ReplayIntegrity::step(std::size_t budget) {
    while (running()) {
        if (!run_) {
            judge(next_);
            if (!run_) {
                ++next_; // judged without playing
                continue;
            }
        }
        if (budget == 0) return true;
        const std::uint64_t before = run_->tick();
        const bool finished = run_->step(budget);
        budget -= std::min<std::size_t>(budget, static_cast<std::size_t>(run_->tick() - before));
        if (!finished) return true;
        ReplayCheckRow& row = rows_[next_];
        const auto scores = run_->scores();
        row.verdict = ReplayVerdict::Ok;
        row.detail = std::format("{} {} points, {} ticks", current_->name.empty() ? std::string("---") : current_->name, current_->score, run_->tick());
        for (std::size_t s = 0; s < scores.size(); ++s) {
            if (scores[s] == current_->finalScores[s]) continue;
            row.verdict = ReplayVerdict::Mismatch;
            row.detail = std::format("P{} scored {}, saved {}", s + 1, scores[s], current_->finalScores[s]);
            break;
        }
        run_.reset();
        current_.reset();
        ++next_;
        // A replay that ended on exactly its budget: the next one starts on the next update.
        if (budget == 0) return running();
    }
    return false;
}

std::string ReplayIntegrity::summary() const {
    if (!started_) return "not run yet";
    if (rows_.empty()) return "no saved replays";
    if (running()) return std::format("checking {} of {}", next_ + 1, rows_.size());
    std::string out;
    for (ReplayVerdict v : {ReplayVerdict::Ok, ReplayVerdict::Mismatch, ReplayVerdict::OtherBuild, ReplayVerdict::Unreadable}) {
        const int n = count(v);
        if (n == 0) continue;
        if (!out.empty()) out += ", ";
        out += std::format("{} {}", n, replayVerdictName(v));
    }
    return out;
}

double ReplayIntegrity::currentProgress() const {
    if (!run_ || !current_ || current_->endTick == 0) return 0.0;
    return std::clamp(static_cast<double>(run_->tick()) / static_cast<double>(current_->endTick), 0.0, 1.0);
}

} // namespace spindle::arcade
