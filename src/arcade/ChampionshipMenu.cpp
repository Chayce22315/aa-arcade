#include "arcade/ChampionshipMenu.hpp"

#include <algorithm>
#include <array>
#include <format>
#include <utility>

#include "gameplay/Modes.hpp"

namespace spindle::arcade {

using menus::MenuItem;

namespace {

constexpr std::array<std::string_view, kMaxEntrants> kCpuNames{"ACE",  "BOLT", "CHIP", "DOT", "ECHO", "FLIP",  "GIZMO", "HEX",
                                                               "IVY",  "JET",  "KIT",  "LUX", "MOX",  "NOVA", "ORBIT", "PIP"};
constexpr std::array<config::Difficulty, 4> kSkills{config::Difficulty::Easy, config::Difficulty::Normal, config::Difficulty::Hard,
                                                    config::Difficulty::Expert};
constexpr int kKinds = 1 + static_cast<int>(kSkills.size()); // player, then each CPU skill

// Rows the cursor goes back to.
constexpr int kSetupWho = 3, kNextBracket = 1;

std::vector<gameplay::ModeId> heatModes() {
    std::vector<gameplay::ModeId> out;
    for (gameplay::ModeId m : gameplay::kVoteModes)
        if (championshipModeAllowed(m)) out.push_back(m);
    return out;
}

int kindOf(const Entrant& e) {
    if (e.human) return 0;
    const auto it = std::find(kSkills.begin(), kSkills.end(), e.skill);
    return it == kSkills.end() ? 2 : 1 + static_cast<int>(it - kSkills.begin());
}

int wrap(int v, int n) { return ((v % n) + n) % n; }

} // namespace

std::string_view cpuEntrantName(std::size_t slot) { return kCpuNames[slot % kCpuNames.size()]; }

std::string entrantKindName(const Entrant& e) {
    if (e.human) return "player";
    return std::format("cpu {}", config::difficultyName(e.skill));
}

void ChampionshipMenu::open(const Championship& current, const Presets& presets, bool canPlay) {
    open_ = true;
    time_ = 0.0;
    canPlay_ = canPlay;
    events_.clear();
    goto_.reset();
    confirmAbandon_ = false;
    presets_.clear();
    for (const MatchPreset& p : presets.all())
        if (championshipModeAllowed(p.mode)) presets_.push_back(p);
    if (preset_ && *preset_ >= presets_.size()) preset_.reset();
    if (entrants_.empty()) { // the first setup: you and seven CPUs
        resize(kDefaultEntrants);
        setKind(0, 0);
    }
    show(current);
}

void ChampionshipMenu::show(const Championship& current, std::string message) {
    championship_ = current;
    message_ = std::move(message);
    confirmAbandon_ = false;
    goto_.reset();
    const ChampionshipPage page = championship_.finished() ? ChampionshipPage::Winner
                                  : championship_.active() ? ChampionshipPage::Next
                                                           : ChampionshipPage::Setup;
    go(page, 0);
}

void ChampionshipMenu::setCanPlay(bool canPlay) {
    if (canPlay == canPlay_) return;
    canPlay_ = canPlay;
    go(page_, menu_.selected());
}

gameplay::ModeId ChampionshipMenu::heatMode() const {
    if (preset_) return presets_[*preset_].mode;
    const auto modes = heatModes();
    return modes[mode_ % modes.size()];
}

std::optional<MatchPreset> ChampionshipMenu::preset() const {
    if (!preset_) return std::nullopt;
    return presets_[*preset_];
}

void ChampionshipMenu::resize(int n) {
    n = std::clamp(n, kMinEntrants, kMaxEntrants);
    while (static_cast<int>(entrants_.size()) > n) entrants_.pop_back();
    while (static_cast<int>(entrants_.size()) < n) {
        Entrant e;
        e.name = std::string(cpuEntrantName(entrants_.size()));
        e.skill = config::Difficulty::Normal;
        entrants_.push_back(std::move(e));
    }
}

void ChampionshipMenu::setKind(std::size_t i, int kind) {
    if (i >= entrants_.size()) return;
    Entrant& e = entrants_[i];
    kind = wrap(kind, kKinds);
    const bool human = kind == 0;
    if (human && !e.human) e.name = std::format("P{}", i + 1);
    if (!human && e.human) e.name = std::string(cpuEntrantName(i));
    e.human = human;
    if (!human) e.skill = kSkills[static_cast<std::size_t>(kind - 1)];
}

void ChampionshipMenu::go(ChampionshipPage page, int cursor) {
    page_ = page;
    build();
    menu_.select(cursor);
}

void ChampionshipMenu::build() {
    std::vector<MenuItem> rows;
    const char* title = "world championship";
    switch (page_) {
    case ChampionshipPage::Setup: buildSetup(rows); break;
    case ChampionshipPage::Entrants:
        buildEntrants(rows);
        title = "who plays";
        break;
    case ChampionshipPage::Name:
        buildName(rows);
        title = "initials";
        break;
    case ChampionshipPage::Next:
        buildNext(rows);
        title = "next heat";
        break;
    case ChampionshipPage::Bracket:
        buildBracket(rows);
        title = "bracket";
        break;
    case ChampionshipPage::Winner:
        buildWinner(rows);
        title = "champion";
        break;
    }
    menu_ = menus::MenuPage(title, std::move(rows));
}

void ChampionshipMenu::buildSetup(std::vector<MenuItem>& rows) {
    MenuItem count;
    count.label = "entrants";
    count.value = [this] { return std::to_string(entrants_.size()); };
    count.adjust = [this](int d) {
        const std::size_t before = entrants_.size();
        resize(static_cast<int>(entrants_.size()) + d);
        if (entrants_.size() != before) emit(ChampionshipMenuEvent::Sound, audio::SoundId::MenuMove);
    };
    rows.push_back(std::move(count));

    MenuItem mode;
    mode.label = "heat mode";
    mode.enabled = !preset_.has_value();
    mode.value = [this] { return std::string(gameplay::modeName(heatMode())); };
    mode.adjust = [this](int d) {
        if (preset_) return;
        const int n = static_cast<int>(heatModes().size());
        mode_ = static_cast<std::size_t>(wrap(static_cast<int>(mode_) + d, n));
        emit(ChampionshipMenuEvent::Sound, audio::SoundId::MenuSelect);
    };
    rows.push_back(std::move(mode));

    MenuItem rules;
    rules.label = "rules";
    rules.value = [this] { return preset_ ? presets_[*preset_].name : std::string("the cabinet's"); };
    rules.adjust = [this](int d) {
        const int n = static_cast<int>(presets_.size()) + 1; // none, then each preset
        const int at = preset_ ? static_cast<int>(*preset_) + 1 : 0;
        const int next = wrap(at + d, n);
        const bool had = preset_.has_value();
        if (next == 0)
            preset_.reset();
        else
            preset_ = static_cast<std::size_t>(next - 1);
        if (had != preset_.has_value()) goto_ = Goto{ChampionshipPage::Setup, 2}; // the mode row opens or closes
        emit(ChampionshipMenuEvent::Sound, audio::SoundId::MenuSelect);
    };
    rows.push_back(std::move(rules));

    MenuItem who;
    who.label = "who plays";
    who.value = [this] {
        const auto humans = std::count_if(entrants_.begin(), entrants_.end(), [](const Entrant& e) { return e.human; });
        const auto cpus = static_cast<std::ptrdiff_t>(entrants_.size()) - humans;
        return std::format("{} player{}, {} cpu{}", humans, humans == 1 ? "" : "s", cpus, cpus == 1 ? "" : "s");
    };
    who.activate = [this] {
        goto_ = Goto{ChampionshipPage::Entrants, 0};
        emit(ChampionshipMenuEvent::Sound, audio::SoundId::MenuSelect);
    };
    rows.push_back(std::move(who));

    MenuItem start;
    start.label = "draw the heats";
    start.separatorBefore = true;
    start.enabled = canPlay_;
    if (!canPlay_) start.value = [] { return std::string("free play only"); };
    start.activate = [this] { emit(ChampionshipMenuEvent::Start, audio::SoundId::MenuSelect); };
    rows.push_back(std::move(start));

    MenuItem back;
    back.label = "back";
    back.activate = [this] { emit(ChampionshipMenuEvent::Close, audio::SoundId::MenuMove); };
    rows.push_back(std::move(back));
}

void ChampionshipMenu::buildEntrants(std::vector<MenuItem>& rows) {
    for (std::size_t i = 0; i < entrants_.size(); ++i) {
        MenuItem m;
        m.label = std::format("{:>2}  {}", i + 1, entrants_[i].name);
        m.value = [this, i] { return i < entrants_.size() ? entrantKindName(entrants_[i]) : std::string(); };
        m.adjust = [this, i](int d) {
            const bool wasHuman = entrants_[i].human;
            setKind(i, kindOf(entrants_[i]) + d);
            if (wasHuman != entrants_[i].human) goto_ = Goto{ChampionshipPage::Entrants, static_cast<int>(i)}; // the name changed
            emit(ChampionshipMenuEvent::Sound, audio::SoundId::MenuMove);
        };
        m.activate = [this, i] {
            if (!entrants_[i].human) { // a CPU: enter steps its skill; a player's name is edited
                setKind(i, kindOf(entrants_[i]) + 1);
                if (entrants_[i].human) goto_ = Goto{ChampionshipPage::Entrants, static_cast<int>(i)};
                emit(ChampionshipMenuEvent::Sound, audio::SoundId::MenuMove);
                return;
            }
            naming_ = i;
            initials_ = entrants_[i].name.substr(0, std::min(entrants_[i].name.size(), kInitials));
            for (char& ch : initials_)
                if (kInitialLetters.find(ch) == std::string_view::npos) ch = ' ';
            initials_.resize(kInitials, ' ');
            goto_ = Goto{ChampionshipPage::Name, 0};
            emit(ChampionshipMenuEvent::Sound, audio::SoundId::MenuSelect);
        };
        rows.push_back(std::move(m));
    }
    MenuItem done;
    done.label = "done";
    done.separatorBefore = true;
    done.activate = [this] {
        goto_ = Goto{ChampionshipPage::Setup, kSetupWho};
        emit(ChampionshipMenuEvent::Sound, audio::SoundId::MenuMove);
    };
    rows.push_back(std::move(done));
}

void ChampionshipMenu::buildName(std::vector<MenuItem>& rows) {
    for (std::size_t k = 0; k < kInitials; ++k) {
        MenuItem m;
        m.label = std::format("letter {}", k + 1);
        m.value = [this, k] { return initials_[k] == ' ' ? std::string("-") : std::string(1, initials_[k]); };
        m.adjust = [this, k](int d) {
            const auto at = kInitialLetters.find(initials_[k]);
            const int n = static_cast<int>(kInitialLetters.size());
            initials_[k] = kInitialLetters[static_cast<std::size_t>(wrap(static_cast<int>(at == std::string_view::npos ? 0 : at) + d, n))];
            emit(ChampionshipMenuEvent::Sound, audio::SoundId::LetterShot);
        };
        m.activate = [this, k] { // enter moves on to the next letter
            goto_ = Goto{ChampionshipPage::Name, static_cast<int>(k) + 1};
            emit(ChampionshipMenuEvent::Sound, audio::SoundId::MenuMove);
        };
        rows.push_back(std::move(m));
    }
    MenuItem done;
    done.label = "done";
    done.separatorBefore = true;
    done.activate = [this] {
        std::string name = sanitizeEntrantName(initials_);
        if (name.empty()) name = std::format("P{}", naming_ + 1);
        if (naming_ < entrants_.size()) entrants_[naming_].name = name;
        goto_ = Goto{ChampionshipPage::Entrants, static_cast<int>(naming_)};
        emit(ChampionshipMenuEvent::Sound, audio::SoundId::MenuSelect);
    };
    rows.push_back(std::move(done));
}

void ChampionshipMenu::buildNext(std::vector<MenuItem>& rows) {
    MenuItem play;
    play.label = "play the heat";
    play.enabled = canPlay_;
    if (!canPlay_) play.value = [] { return std::string("free play only"); };
    play.activate = [this] { emit(ChampionshipMenuEvent::Play, audio::SoundId::MenuSelect); };
    rows.push_back(std::move(play));
    MenuItem bracket;
    bracket.label = "bracket";
    bracket.activate = [this] {
        goto_ = Goto{ChampionshipPage::Bracket, 0};
        emit(ChampionshipMenuEvent::Sound, audio::SoundId::MenuSelect);
    };
    rows.push_back(std::move(bracket));
    MenuItem abandon;
    abandon.label = "abandon the championship";
    abandon.value = [this] { return std::string(confirmAbandon_ ? "press again" : ""); };
    abandon.activate = [this] {
        if (!confirmAbandon_) {
            confirmAbandon_ = true;
            emit(ChampionshipMenuEvent::Sound, audio::SoundId::MenuSelect);
            return;
        }
        confirmAbandon_ = false;
        emit(ChampionshipMenuEvent::Abandon, audio::SoundId::MenuSelect);
    };
    rows.push_back(std::move(abandon));
    MenuItem back;
    back.label = "back";
    back.separatorBefore = true;
    back.activate = [this] { emit(ChampionshipMenuEvent::Close, audio::SoundId::MenuMove); };
    rows.push_back(std::move(back));
}

void ChampionshipMenu::buildBracket(std::vector<MenuItem>& rows) {
    MenuItem back;
    back.label = "back";
    back.activate = [this] {
        goto_ = championship_.finished() ? Goto{ChampionshipPage::Winner, 0} : Goto{ChampionshipPage::Next, kNextBracket};
        emit(ChampionshipMenuEvent::Sound, audio::SoundId::MenuMove);
    };
    rows.push_back(std::move(back));
}

void ChampionshipMenu::buildWinner(std::vector<MenuItem>& rows) {
    MenuItem bracket;
    bracket.label = "bracket";
    bracket.activate = [this] {
        goto_ = Goto{ChampionshipPage::Bracket, 0};
        emit(ChampionshipMenuEvent::Sound, audio::SoundId::MenuSelect);
    };
    rows.push_back(std::move(bracket));
    MenuItem again;
    again.label = "new championship";
    again.activate = [this] { emit(ChampionshipMenuEvent::Abandon, audio::SoundId::MenuSelect); };
    rows.push_back(std::move(again));
    MenuItem back;
    back.label = "back";
    back.activate = [this] { emit(ChampionshipMenuEvent::Close, audio::SoundId::MenuMove); };
    rows.push_back(std::move(back));
}

void ChampionshipMenu::settle() {
    if (!goto_) return;
    const Goto g = *goto_;
    goto_.reset();
    go(g.page, g.cursor);
}

void ChampionshipMenu::move(int delta) {
    if (!open_ || delta == 0) return;
    const int before = menu_.selected();
    menu_.move(delta);
    if (menu_.selected() != before) {
        confirmAbandon_ = false;
        emit(ChampionshipMenuEvent::Sound, audio::SoundId::MenuMove);
    }
}

void ChampionshipMenu::adjust(int dir) {
    if (!open_ || menu_.items().empty()) return;
    if (!menu_.items()[static_cast<std::size_t>(menu_.selected())].value) return;
    menu_.adjust(dir);
    settle();
}

void ChampionshipMenu::select() {
    if (!open_) return;
    menu_.activate();
    settle();
}

void ChampionshipMenu::back() {
    if (!open_) return;
    switch (page_) {
    case ChampionshipPage::Setup:
    case ChampionshipPage::Next:
    case ChampionshipPage::Winner: emit(ChampionshipMenuEvent::Close, audio::SoundId::MenuMove); break;
    case ChampionshipPage::Entrants: goto_ = Goto{ChampionshipPage::Setup, kSetupWho}; break;
    case ChampionshipPage::Name: goto_ = Goto{ChampionshipPage::Entrants, static_cast<int>(naming_)}; break; // the letters are dropped
    case ChampionshipPage::Bracket:
        goto_ = championship_.finished() ? Goto{ChampionshipPage::Winner, 0} : Goto{ChampionshipPage::Next, kNextBracket};
        break;
    }
    if (goto_) emit(ChampionshipMenuEvent::Sound, audio::SoundId::MenuMove);
    settle();
}

void ChampionshipMenu::tap(int row, RowTap where) {
    if (!open_) return;
    bool moved = false;
    const std::size_t before = events_.size();
    if (row != menu_.selected()) confirmAbandon_ = false; // abandoning asks twice on the same row
    // Who plays: a tap on a name opens it (a player's initials; a CPU steps its skill), a tap on the
    // kind steps the kind.
    if (page_ == ChampionshipPage::Entrants && where == RowTap::Label && row >= 0 && static_cast<std::size_t>(row) < entrants_.size()) {
        moved = row != menu_.selected();
        menu_.select(row);
        menu_.activate();
    } else {
        tapMenuRow(menu_, row, where, moved);
    }
    if (moved && events_.size() == before) emit(ChampionshipMenuEvent::Sound, audio::SoundId::MenuMove);
    settle();
}

std::vector<ChampionshipMenuAction> ChampionshipMenu::takeEvents() {
    std::vector<ChampionshipMenuAction> out;
    out.swap(events_);
    return out;
}

} // namespace spindle::arcade
