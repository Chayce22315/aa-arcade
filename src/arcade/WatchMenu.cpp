#include "arcade/WatchMenu.hpp"

#include <algorithm>
#include <array>
#include <format>
#include <utility>

namespace spindle::arcade {

using menus::MenuItem;

namespace {
constexpr std::array<config::Difficulty, 4> kSkills{config::Difficulty::Easy, config::Difficulty::Normal, config::Difficulty::Hard,
                                                    config::Difficulty::Expert};

int wrap(int v, int n) { return ((v % n) + n) % n; }

int skillIndex(config::Difficulty d) {
    const auto it = std::find(kSkills.begin(), kSkills.end(), d);
    return it == kSkills.end() ? 1 : static_cast<int>(it - kSkills.begin());
}
} // namespace

int exhibitionSeats(gameplay::ModeId mode, int wanted) {
    if (gameplay::modeRules(mode).teams) return kMaxWatchCpus;
    return std::clamp(wanted, kMinWatchCpus, kMaxWatchCpus);
}

void WatchMenu::open(std::vector<WatchRecord> records) {
    open_ = true;
    time_ = 0.0;
    events_.clear();
    message_.clear();
    std::stable_sort(records.begin(), records.end(),
                     [](const WatchRecord& a, const WatchRecord& b) { return gameplay::modeIndex(a.mode) < gameplay::modeIndex(b.mode); });
    const std::optional<gameplay::ModeId> had = record_ < records_.size() ? std::optional(records_[record_].mode) : std::nullopt;
    records_ = std::move(records);
    record_ = 0;
    for (std::size_t i = 0; had && i < records_.size(); ++i)
        if (records_[i].mode == *had) record_ = i;
    rebuild(0);
}

gameplay::ModeId WatchMenu::mode() const {
    if (kind_ == WatchKind::Record && record_ < records_.size()) return records_[record_].mode;
    return gameplay::kVoteModes[mode_ % gameplay::kVoteModes.size()];
}

std::vector<config::Difficulty> WatchMenu::skills() const {
    const int n = exhibitionSeats(gameplay::kVoteModes[mode_ % gameplay::kVoteModes.size()], cpus_);
    std::vector<config::Difficulty> out;
    for (int i = 0; i < n; ++i) out.push_back(skills_[static_cast<std::size_t>(i) % skills_.size()]);
    return out;
}

std::optional<WatchRecord> WatchMenu::record() const {
    if (record_ >= records_.size()) return std::nullopt;
    return records_[record_];
}

void WatchMenu::rebuild(int cursor) {
    build();
    menu_.select(std::clamp(cursor, 0, static_cast<int>(menu_.items().size()) - 1));
}

void WatchMenu::build() {
    std::vector<MenuItem> rows;
    MenuItem what;
    what.label = "watch";
    what.value = [this] { return std::string(kind_ == WatchKind::Exhibition ? "cpu exhibition" : "a record game"); };
    what.adjust = [this](int) {
        kind_ = kind_ == WatchKind::Exhibition ? WatchKind::Record : WatchKind::Exhibition;
        rebuildAt_ = 0; // the rows below change
        emit(WatchMenuEvent::Sound, audio::SoundId::MenuSelect);
    };
    rows.push_back(std::move(what));

    if (kind_ == WatchKind::Exhibition) {
        MenuItem pick;
        pick.label = "mode";
        pick.value = [this] { return std::string(gameplay::modeName(mode())); };
        pick.adjust = [this](int d) {
            const int before = exhibitionSeats(mode(), cpus_);
            mode_ = static_cast<std::size_t>(wrap(static_cast<int>(mode_) + d, static_cast<int>(gameplay::kVoteModes.size())));
            if (exhibitionSeats(mode(), cpus_) != before) rebuildAt_ = 1; // teams: the CPU rows change
            emit(WatchMenuEvent::Sound, audio::SoundId::MenuSelect);
        };
        rows.push_back(std::move(pick));

        const bool teams = gameplay::modeRules(mode()).teams;
        MenuItem count;
        count.label = "cpus";
        count.enabled = !teams;
        count.value = [this, teams] { return teams ? std::string("4 (teams)") : std::to_string(exhibitionSeats(mode(), cpus_)); };
        count.adjust = [this](int d) {
            const int next = std::clamp(cpus_ + d, kMinWatchCpus, kMaxWatchCpus);
            if (next == cpus_) return;
            cpus_ = next;
            rebuildAt_ = 2;
            emit(WatchMenuEvent::Sound, audio::SoundId::MenuMove);
        };
        rows.push_back(std::move(count));

        const int n = exhibitionSeats(mode(), cpus_);
        for (int i = 0; i < n; ++i) {
            const auto k = static_cast<std::size_t>(i);
            MenuItem cpu;
            cpu.label = std::format("cpu {}", i + 1);
            cpu.value = [this, k] { return std::string(config::difficultyName(skills_[k])); };
            cpu.adjust = [this, k](int d) {
                skills_[k] = kSkills[static_cast<std::size_t>(wrap(skillIndex(skills_[k]) + d, static_cast<int>(kSkills.size())))];
                emit(WatchMenuEvent::Sound, audio::SoundId::MenuMove);
            };
            rows.push_back(std::move(cpu));
        }
    } else {
        MenuItem rec;
        rec.label = "record";
        rec.enabled = !records_.empty();
        rec.value = [this] {
            if (records_.empty()) return std::string("none saved yet");
            const WatchRecord& r = records_[record_];
            return std::format("{}  {}  {}", gameplay::modeName(r.mode), r.name, r.score);
        };
        rec.adjust = [this](int d) {
            if (records_.size() < 2) return;
            record_ = static_cast<std::size_t>(wrap(static_cast<int>(record_) + d, static_cast<int>(records_.size())));
            emit(WatchMenuEvent::Sound, audio::SoundId::MenuSelect);
        };
        rows.push_back(std::move(rec));
    }

    MenuItem start;
    start.label = "start watching";
    start.separatorBefore = true;
    start.enabled = kind_ == WatchKind::Exhibition || !records_.empty();
    start.activate = [this] { emit(WatchMenuEvent::Start, audio::SoundId::MenuSelect); };
    rows.push_back(std::move(start));

    MenuItem back;
    back.label = "back";
    back.activate = [this] { emit(WatchMenuEvent::Close, audio::SoundId::MenuMove); };
    rows.push_back(std::move(back));
    menu_ = menus::MenuPage("watch", std::move(rows));
}

void WatchMenu::move(int delta) {
    if (!open_ || delta == 0) return;
    const int before = menu_.selected();
    menu_.move(delta);
    if (menu_.selected() != before) emit(WatchMenuEvent::Sound, audio::SoundId::MenuMove);
}

void WatchMenu::adjust(int dir) {
    if (!open_ || menu_.items().empty()) return;
    if (!menu_.items()[static_cast<std::size_t>(menu_.selected())].value) return;
    menu_.adjust(dir);
    if (rebuildAt_) {
        rebuild(*rebuildAt_);
        rebuildAt_.reset();
    }
}

void WatchMenu::select() {
    if (!open_ || menu_.items().empty()) return;
    const MenuItem& item = menu_.items()[static_cast<std::size_t>(menu_.selected())];
    if (!item.activate && item.adjust) { // enter on a value row steps it
        adjust(1);
        return;
    }
    menu_.activate();
}

void WatchMenu::back() {
    if (open_) emit(WatchMenuEvent::Close, audio::SoundId::MenuMove);
}

void WatchMenu::tap(int row, RowTap where) {
    if (!open_) return;
    bool moved = false;
    const std::size_t before = events_.size();
    tapMenuRow(menu_, row, where, moved);
    if (rebuildAt_) {
        rebuild(*rebuildAt_);
        rebuildAt_.reset();
    }
    if (moved && events_.size() == before) emit(WatchMenuEvent::Sound, audio::SoundId::MenuMove);
}

std::vector<WatchMenuAction> WatchMenu::takeEvents() {
    std::vector<WatchMenuAction> out;
    out.swap(events_);
    return out;
}

} // namespace spindle::arcade
