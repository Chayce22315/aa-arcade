#include "arcade/PresetsMenu.hpp"

#include <algorithm>
#include <cmath>
#include <format>
#include <utility>

#include "gameplay/Modes.hpp"
#include "gameplay/Powerups.hpp"

namespace spindle::arcade {

using menus::MenuItem;

namespace {

// The edit page's rows, in order (the cursor goes back to these).
constexpr int kEditPlay = 0, kEditMode = 1, kEditRings = 9;

std::vector<gameplay::ModeId> presetModes() {
    std::vector<gameplay::ModeId> out;
    for (gameplay::ModeId m : gameplay::kVoteModes)
        if (presetModeAllowed(m)) out.push_back(m);
    return out;
}

int percent(double scale) { return static_cast<int>(std::lround(scale * 100.0)); }

// A name the menu gave (the mode's key, or "battle 2"): it follows the mode when the mode changes.
bool autoNamed(std::string_view name, gameplay::ModeId mode) {
    const std::string_view key = gameplay::modeKey(mode);
    if (!name.starts_with(key)) return false;
    const std::string_view rest = name.substr(key.size());
    if (rest.empty()) return true;
    return rest.size() >= 2 && rest[0] == ' ' && rest.find_first_not_of("0123456789", 1) == std::string_view::npos;
}

bool hasRing(const MatchPreset& p, gameplay::PowerupKind k) { return std::find(p.rings.begin(), p.rings.end(), k) != p.rings.end(); }

} // namespace

std::string presetRingsSummary(const MatchPreset& p) {
    if (p.rings.empty()) return "none";
    if (p.rings.size() >= gameplay::kAllPowerups.size()) return "all";
    return std::format("{} of {}", p.rings.size(), gameplay::kAllPowerups.size());
}

std::string presetSummary(const MatchPreset& p) {
    return std::format("{}  -  {} {}, {} s rounds, from round {}, speed {}%, rings {}", gameplay::modeName(p.mode), p.tries, p.tries == 1 ? "try" : "tries",
                       p.roundSeconds, p.startRound, percent(p.speed), presetRingsSummary(p));
}

void PresetsMenu::open(Presets presets, bool canPlay) {
    open_ = true;
    canPlay_ = canPlay;
    time_ = 0.0;
    presets_ = std::move(presets);
    index_ = 0;
    dirty_ = false;
    confirmDelete_ = false;
    message_.clear();
    events_.clear();
    goto_.reset();
    show(PresetsPage::List, 0);
}

void PresetsMenu::setCanPlay(bool canPlay) {
    if (canPlay == canPlay_) return;
    canPlay_ = canPlay;
    show(page_, menu_.selected());
}

std::optional<std::size_t> PresetsMenu::editing() const {
    if (page_ == PresetsPage::List || index_ >= presets_.size()) return std::nullopt;
    return index_;
}

void PresetsMenu::show(PresetsPage page, int cursor) {
    page_ = page;
    build();
    menu_.select(cursor);
}

void PresetsMenu::build() {
    std::vector<MenuItem> rows;
    switch (page_) {
    case PresetsPage::List: buildList(rows); break;
    case PresetsPage::Edit: buildEdit(rows); break;
    case PresetsPage::Rings: buildRings(rows); break;
    }
    const char* title = page_ == PresetsPage::List ? "custom match" : page_ == PresetsPage::Edit ? "preset" : "rings";
    menu_ = menus::MenuPage(title, std::move(rows));
}

void PresetsMenu::buildList(std::vector<MenuItem>& rows) {
    for (std::size_t i = 0; i < presets_.size(); ++i) {
        MenuItem m;
        m.label = presets_.at(i).name;
        m.value = [this, i] { return i < presets_.size() ? std::string(gameplay::modeName(presets_.at(i).mode)) : std::string(); };
        m.activate = [this, i] {
            index_ = i;
            dirty_ = false;
            confirmDelete_ = false;
            message_.clear();
            goto_ = Goto{PresetsPage::Edit, kEditPlay};
            emit(PresetsMenuEvent::Sound, audio::SoundId::MenuSelect);
        };
        rows.push_back(std::move(m));
    }
    MenuItem add;
    add.label = "new preset";
    add.separatorBefore = !presets_.empty();
    add.enabled = !presets_.full();
    add.activate = [this] {
        MatchPreset p;
        p.name = std::string(gameplay::modeKey(p.mode));
        const auto i = presets_.add(std::move(p));
        if (!i) return;
        index_ = *i;
        dirty_ = false;
        confirmDelete_ = false;
        message_.clear();
        emit(PresetsMenuEvent::Save, audio::SoundId::MenuSelect);
        goto_ = Goto{PresetsPage::Edit, kEditMode};
    };
    rows.push_back(std::move(add));
    MenuItem paste;
    paste.label = "paste a code";
    paste.enabled = !presets_.full();
    paste.activate = [this] { emit(PresetsMenuEvent::Paste, audio::SoundId::MenuSelect); };
    rows.push_back(std::move(paste));
    MenuItem back;
    back.label = "back";
    back.activate = [this] { emit(PresetsMenuEvent::Close, audio::SoundId::MenuMove); };
    rows.push_back(std::move(back));
}

void PresetsMenu::buildEdit(std::vector<MenuItem>& rows) {
    const auto edited = [this]() -> const MatchPreset& { return presets_.at(index_); };

    MenuItem play;
    play.label = "play";
    play.enabled = canPlay_;
    if (!canPlay_) play.value = [] { return std::string("free play only"); };
    play.activate = [this] {
        if (dirty_) emit(PresetsMenuEvent::Save, audio::SoundId::MenuSelect);
        dirty_ = false;
        emit(PresetsMenuEvent::Play, audio::SoundId::MenuSelect, index_);
    };
    rows.push_back(std::move(play));

    MenuItem mode;
    mode.label = "mode";
    mode.separatorBefore = true;
    mode.value = [this, edited] { return std::string(gameplay::modeName(edited().mode)); };
    mode.adjust = [this, edited](int d) {
        const auto modes = presetModes();
        MatchPreset p = edited();
        const auto it = std::find(modes.begin(), modes.end(), p.mode);
        const int n = static_cast<int>(modes.size());
        const int at = it == modes.end() ? 0 : static_cast<int>(it - modes.begin());
        const gameplay::ModeId next = modes[static_cast<std::size_t>(((at + d) % n + n) % n)];
        if (autoNamed(p.name, p.mode)) p.name = std::string(gameplay::modeKey(next));
        p.mode = next;
        change(std::move(p));
        emit(PresetsMenuEvent::Sound, audio::SoundId::MenuSelect);
    };
    rows.push_back(std::move(mode));

    const auto number = [this, edited](std::string label, int MatchPreset::*field, int step, int lo, int hi, std::string_view unit) {
        MenuItem m;
        m.label = std::move(label);
        m.value = [edited, field, unit] { return std::format("{}{}", edited().*field, unit); };
        m.adjust = [this, edited, field, step, lo, hi](int d) {
            MatchPreset p = edited();
            const int before = p.*field;
            p.*field = std::clamp(before + d * step, lo, hi);
            if (p.*field == before) return;
            change(std::move(p));
            emit(PresetsMenuEvent::Sound, audio::SoundId::MenuMove);
        };
        return m;
    };
    rows.push_back(number("tries", &MatchPreset::tries, 1, kPresetMinTries, kPresetMaxTries, ""));
    rows.push_back(number("round time", &MatchPreset::roundSeconds, kPresetRoundSecondsStep, kPresetMinRoundSeconds, kPresetMaxRoundSeconds, " s"));
    rows.push_back(number("start round", &MatchPreset::startRound, 1, kPresetMinStartRound, kPresetMaxStartRound, ""));

    const auto scale = [this, edited](std::string label, double MatchPreset::*field) {
        MenuItem m;
        m.label = std::move(label);
        m.value = [edited, field] { return std::format("{}%", percent(edited().*field)); };
        m.adjust = [this, edited, field](int d) {
            MatchPreset p = edited();
            const double before = p.*field;
            p.*field = std::clamp(static_cast<double>(percent(before)) / 100.0 + d * kPresetScaleStep, kPresetMinScale, kPresetMaxScale);
            if (percent(p.*field) == percent(before)) return;
            change(std::move(p));
            emit(PresetsMenuEvent::Sound, audio::SoundId::MenuMove);
        };
        return m;
    };
    rows.push_back(scale("circle speed", &MatchPreset::speed));
    rows.push_back(scale("needle speed", &MatchPreset::needleSpeed));

    const auto toggle = [this, edited](std::string label, bool MatchPreset::*field) {
        MenuItem m;
        m.label = std::move(label);
        m.value = [edited, field] { return std::string(edited().*field ? "on" : "off"); };
        m.adjust = [this, edited, field](int) {
            MatchPreset p = edited();
            p.*field = !(p.*field);
            change(std::move(p));
            emit(PresetsMenuEvent::Sound, audio::SoundId::MenuSelect);
        };
        return m;
    };
    rows.push_back(toggle("fire meter", &MatchPreset::fireMeter));
    rows.push_back(toggle("boss rounds", &MatchPreset::bossRounds));

    MenuItem rings;
    rings.label = "rings";
    rings.value = [edited] { return presetRingsSummary(edited()); };
    rings.activate = [this] {
        goto_ = Goto{PresetsPage::Rings, 0};
        emit(PresetsMenuEvent::Sound, audio::SoundId::MenuSelect);
    };
    rows.push_back(std::move(rings));

    MenuItem share;
    share.label = "share code";
    share.separatorBefore = true;
    share.activate = [this] {
        if (dirty_) emit(PresetsMenuEvent::Save, audio::SoundId::MenuSelect);
        dirty_ = false;
        emit(PresetsMenuEvent::Copy, audio::SoundId::MenuSelect, index_);
    };
    rows.push_back(std::move(share));

    MenuItem remove;
    remove.label = "delete";
    remove.value = [this] { return std::string(confirmDelete_ ? "press again" : ""); };
    remove.activate = [this] {
        if (!confirmDelete_) {
            confirmDelete_ = true;
            emit(PresetsMenuEvent::Sound, audio::SoundId::MenuSelect);
            return;
        }
        const std::string name = presets_.at(index_).name;
        presets_.remove(index_);
        confirmDelete_ = false;
        dirty_ = false;
        message_ = std::format("deleted '{}'", name);
        emit(PresetsMenuEvent::Save, audio::SoundId::MenuSelect);
        goto_ = Goto{PresetsPage::List, static_cast<int>(std::min(index_, presets_.size()))};
    };
    rows.push_back(std::move(remove));

    MenuItem back;
    back.label = "back";
    back.activate = [this] { leaveEdit(); };
    rows.push_back(std::move(back));
}

void PresetsMenu::buildRings(std::vector<MenuItem>& rows) {
    const auto edited = [this]() -> const MatchPreset& { return presets_.at(index_); };
    for (gameplay::PowerupKind k : gameplay::kAllPowerups) {
        MenuItem m;
        m.label = std::string(gameplay::powerupName(k));
        m.value = [edited, k] { return std::string(hasRing(edited(), k) ? "on" : "off"); };
        m.adjust = [this, edited, k](int) {
            MatchPreset p = edited();
            if (hasRing(p, k))
                std::erase(p.rings, k);
            else
                p.rings.push_back(k); // normalizing puts it back in order
            change(std::move(p));
            emit(PresetsMenuEvent::Sound, audio::SoundId::MenuSelect);
        };
        rows.push_back(std::move(m));
    }
    const auto every = [this, edited](std::string label, bool on) {
        MenuItem m;
        m.label = std::move(label);
        m.activate = [this, edited, on] {
            MatchPreset p = edited();
            if (on)
                p.rings.assign(gameplay::kAllPowerups.begin(), gameplay::kAllPowerups.end());
            else
                p.rings.clear();
            change(std::move(p));
            emit(PresetsMenuEvent::Sound, audio::SoundId::MenuSelect);
        };
        return m;
    };
    rows.push_back(every("all on", true));
    rows.back().separatorBefore = true;
    rows.push_back(every("all off", false));
    MenuItem done;
    done.label = "done";
    done.activate = [this] {
        goto_ = Goto{PresetsPage::Edit, kEditRings};
        emit(PresetsMenuEvent::Sound, audio::SoundId::MenuMove);
    };
    rows.push_back(std::move(done));
}

void PresetsMenu::change(MatchPreset p) {
    if (index_ >= presets_.size()) return;
    if (presets_.replace(index_, std::move(p))) dirty_ = true;
    confirmDelete_ = false;
}

void PresetsMenu::leaveEdit() {
    if (dirty_) emit(PresetsMenuEvent::Save, audio::SoundId::MenuMove);
    dirty_ = false;
    confirmDelete_ = false;
    emit(PresetsMenuEvent::Sound, audio::SoundId::MenuMove);
    goto_ = Goto{PresetsPage::List, static_cast<int>(index_)};
}

void PresetsMenu::settle() {
    if (!goto_) return;
    const Goto g = *goto_;
    goto_.reset();
    show(g.page, g.cursor);
}

void PresetsMenu::move(int delta) {
    if (!open_ || delta == 0) return;
    const int before = menu_.selected();
    menu_.move(delta);
    if (menu_.selected() != before) {
        confirmDelete_ = false;
        emit(PresetsMenuEvent::Sound, audio::SoundId::MenuMove);
    }
}

void PresetsMenu::adjust(int dir) {
    if (!open_ || menu_.items().empty()) return;
    if (!menu_.items()[static_cast<std::size_t>(menu_.selected())].value) return;
    menu_.adjust(dir);
    settle();
}

void PresetsMenu::select() {
    if (!open_) return;
    menu_.activate();
    settle();
}

void PresetsMenu::back() {
    if (!open_) return;
    switch (page_) {
    case PresetsPage::List: emit(PresetsMenuEvent::Close, audio::SoundId::MenuMove); break;
    case PresetsPage::Edit: leaveEdit(); break;
    case PresetsPage::Rings:
        goto_ = Goto{PresetsPage::Edit, kEditRings};
        emit(PresetsMenuEvent::Sound, audio::SoundId::MenuMove);
        break;
    }
    settle();
}

void PresetsMenu::tap(int row, RowTap where) {
    if (!open_) return;
    bool moved = false;
    const std::size_t before = events_.size();
    if (row != menu_.selected()) confirmDelete_ = false; // delete asks twice on the same row
    tapMenuRow(menu_, row, where, moved);
    if (moved && events_.size() == before) emit(PresetsMenuEvent::Sound, audio::SoundId::MenuMove);
    settle();
}

bool PresetsMenu::paste(std::string_view code) {
    if (!open_) return false;
    if (presets_.full()) {
        message_ = std::format("all {} presets are taken - delete one first", kMaxPresets);
        emit(PresetsMenuEvent::Sound, audio::SoundId::MenuMove);
        return false;
    }
    std::string error;
    auto p = presetFromShareCode(code, &error);
    if (!p) {
        message_ = code.empty() ? std::string("the clipboard is empty - copy a preset code first") : std::format("not a preset code: {}", error);
        emit(PresetsMenuEvent::Sound, audio::SoundId::MenuMove);
        return false;
    }
    const auto i = presets_.add(std::move(*p));
    if (!i) {
        message_ = "that preset's mode cannot be played as a custom match";
        emit(PresetsMenuEvent::Sound, audio::SoundId::MenuMove);
        return false;
    }
    index_ = *i;
    dirty_ = false;
    confirmDelete_ = false;
    message_ = std::format("added '{}'", presets_.at(*i).name);
    emit(PresetsMenuEvent::Save, audio::SoundId::MenuSelect);
    show(PresetsPage::Edit, kEditPlay);
    return true;
}

std::vector<PresetsMenuAction> PresetsMenu::takeEvents() {
    std::vector<PresetsMenuAction> out;
    out.swap(events_);
    return out;
}

} // namespace spindle::arcade
