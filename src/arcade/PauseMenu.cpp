#include "arcade/PauseMenu.hpp"

#include <algorithm>
#include <cstddef>

namespace spindle::arcade {

using menus::MenuItem;

std::optional<std::pair<int, RowTap>> hitRow(const MenuHits& hits, float x, float y) {
    for (const MenuRowHit& h : hits) {
        if (x < h.x0 || x > h.x1 || y < h.y0 || y > h.y1) continue;
        if (x < h.valueX) return std::pair{h.index, RowTap::Label};
        return std::pair{h.index, x < (h.valueX + h.x1) * 0.5f ? RowTap::ValueLeft : RowTap::ValueRight};
    }
    return std::nullopt;
}

bool tapMenuRow(menus::MenuPage& page, int row, RowTap where, bool& moved) {
    moved = false;
    const int n = static_cast<int>(page.items().size());
    if (row < 0 || row >= n || !page.items()[static_cast<std::size_t>(row)].enabled) return false;
    if (page.selected() != row) {
        page.select(row);
        moved = true;
    }
    const MenuItem& item = page.items()[static_cast<std::size_t>(row)];
    if (item.adjust && item.value) return page.adjust(where == RowTap::ValueLeft ? -1 : 1);
    return page.activate() || moved;
}

void PauseMenu::open(const PauseContext& context, const config::Settings& settings) {
    open_ = true;
    time_ = 0.0;
    context_ = context;
    edit_ = settings;
    events_.clear();
    hasPending_ = false;
    build(PausePage::Main);
}

void PauseMenu::close() {
    open_ = false;
    hasPending_ = false;
}

void PauseMenu::update(double dt) {
    if (!open_) return;
    time_ += dt;
    pageTime_ += dt;
}

MenuItem PauseMenu::action(std::string label, PauseEventType type) {
    MenuItem m;
    m.label = std::move(label);
    m.activate = [this, type] { emit(type, audio::SoundId::MenuSelect); };
    return m;
}

// Deferred: switching pages rebuilds the rows, which must not happen inside a row's own callback.
MenuItem PauseMenu::pageRow(std::string label, PausePage to) {
    MenuItem m;
    m.label = std::move(label);
    m.activate = [this, to] {
        pending_ = to;
        hasPending_ = true;
        sound(audio::SoundId::MenuSelect);
    };
    return m;
}

MenuItem PauseMenu::volume(std::string label, int& ref) {
    MenuItem m;
    m.label = std::move(label);
    m.value = [&ref] { return std::to_string(ref) + "%"; };
    m.adjust = [this, &ref](int dir) {
        ref = std::clamp(ref + dir * 10, 0, 100);
        emit(PauseEventType::PreviewVolumes);
    };
    return m;
}

MenuItem PauseMenu::toggle(std::string label, bool& ref, PauseEventType changed) {
    MenuItem m;
    m.label = std::move(label);
    m.value = [&ref] { return std::string(ref ? "on" : "off"); };
    m.adjust = [this, &ref, changed](int) {
        ref = !ref;
        if (changed == PauseEventType::Sound)
            sound(audio::SoundId::MenuSelect);
        else
            emit(changed, audio::SoundId::MenuSelect);
    };
    return m;
}

render::ThemeId PauseMenu::shownTheme() const {
    if (context_.eventLooks && !edit_.appearance.picked) return render::ThemeId::Festive;
    const auto& t = context_.themes;
    return std::find(t.begin(), t.end(), edit_.appearance.theme) != t.end() ? edit_.appearance.theme : render::ThemeId::Classic;
}

void PauseMenu::build(PausePage page) {
    page_ = page;
    pageTime_ = 0.0;
    std::vector<MenuItem> rows;
    switch (page) {
    case PausePage::Main: {
        rows.push_back(action(context_.live ? "back to the game" : "resume", PauseEventType::Resume));
        if (context_.practice) {
            MenuItem restart = action("restart round", PauseEventType::Restart);
            restart.separatorBefore = true;
            rows.push_back(std::move(restart));
            rows.push_back(action("previous round", PauseEventType::PreviousRound));
            rows.push_back(action("next round", PauseEventType::NextRound));
            rows.push_back(toggle("aim guide", context_.aimGuide, PauseEventType::PracticeOptions));
            rows.push_back(toggle("slow motion", context_.slowMotion, PauseEventType::PracticeOptions));
        } else if (context_.canRestart && !context_.live) {
            // Test play starts over at once; a game asks first (its score so far is lost).
            rows.push_back(context_.testPlay ? action("restart", PauseEventType::Restart) : pageRow("restart", PausePage::ConfirmRestart));
        }
        MenuItem options = pageRow("options", PausePage::Options);
        options.separatorBefore = true;
        rows.push_back(std::move(options));
        rows.push_back(pageRow("how to play", PausePage::HowTo));
        MenuItem quit;
        if (context_.testPlay)
            quit = action("back to the editor", PauseEventType::Quit);
        else if (context_.practice)
            quit = action("end practice", PauseEventType::Quit);
        else
            quit = pageRow(context_.live ? "leave room" : "quit to title", PausePage::ConfirmQuit);
        quit.separatorBefore = true;
        rows.push_back(std::move(quit));
        break;
    }
    case PausePage::Options: {
        rows.push_back(volume("volume", edit_.audio.masterVolume));
        rows.push_back(volume("game sounds", edit_.audio.sfxVolume));
        rows.push_back(volume("music", edit_.audio.musicVolume));
        if (context_.touch) {
            MenuItem vib = toggle("vibration", edit_.feedback.vibration, PauseEventType::PreviewFeedback);
            vib.separatorBefore = true;
            if (!context_.phoneVibrates) {
                vib.enabled = false;
                vib.value = [] { return std::string("not on this device"); };
            }
            rows.push_back(std::move(vib));
        }
        MenuItem rumble = toggle("gamepad rumble", edit_.feedback.gamepadRumble, PauseEventType::PreviewFeedback);
        rumble.separatorBefore = !context_.touch;
        rows.push_back(std::move(rumble));
        MenuItem flashes = toggle("reduce flashes", edit_.accessibility.reduceFlashes, PauseEventType::Sound);
        flashes.separatorBefore = true;
        rows.push_back(std::move(flashes));
        rows.push_back(toggle("player colours", edit_.accessibility.accentColors, PauseEventType::Sound));
        if (!context_.themes.empty()) {
            // Steps through the themes on offer; the frozen match behind the card shows it at once.
            MenuItem theme;
            theme.label = "theme";
            theme.separatorBefore = true;
            theme.value = [this] { return std::string(render::themeName(shownTheme())); };
            theme.adjust = [this](int dir) {
                const auto& t = context_.themes;
                const auto at = std::find(t.begin(), t.end(), shownTheme());
                const auto n = static_cast<std::ptrdiff_t>(t.size());
                const std::ptrdiff_t i = at == t.end() ? 0 : ((at - t.begin()) + (dir < 0 ? n - 1 : 1)) % n;
                // Picking keeps the needles the event drew (candy canes) instead of the stored ones.
                if (context_.eventLooks && !edit_.appearance.picked) edit_.appearance.needleSkin = render::NeedleSkin::CandyCane;
                edit_.appearance.theme = t[static_cast<std::size_t>(i)];
                edit_.appearance.picked = true;
                emit(PauseEventType::PreviewTheme, audio::SoundId::ThemeSwitch);
            };
            rows.push_back(std::move(theme));
            rows.push_back(toggle("icon follows theme", edit_.appearance.themeIcon, PauseEventType::Sound));
        }
        MenuItem done = pageRow("back", PausePage::Main);
        done.separatorBefore = true;
        rows.push_back(std::move(done));
        break;
    }
    case PausePage::HowTo: rows.push_back(pageRow("back", PausePage::Main)); break;
    case PausePage::ConfirmRestart:
        rows.push_back(action("yes, start over", PauseEventType::Restart));
        rows.push_back(pageRow("no", PausePage::Main));
        break;
    case PausePage::ConfirmQuit:
        rows.push_back(action(context_.live ? "yes, leave" : "yes, quit", PauseEventType::Quit));
        rows.push_back(pageRow("no", PausePage::Main));
        break;
    }
    menu_ = menus::MenuPage(heading(), std::move(rows));
    // A confirm page starts on "no", so a double press never throws a game away.
    if (page == PausePage::ConfirmRestart || page == PausePage::ConfirmQuit) menu_.select(1);
}

void PauseMenu::after() {
    if (!hasPending_) return;
    hasPending_ = false;
    build(pending_);
}

std::string PauseMenu::heading() const {
    switch (page_) {
    case PausePage::Main:
        if (context_.practice) return "practice";
        if (context_.testPlay) return "test play";
        return context_.live ? "menu" : "paused";
    case PausePage::Options: return "options";
    case PausePage::HowTo: return "how to play";
    case PausePage::ConfirmRestart: return "start over?";
    case PausePage::ConfirmQuit: return context_.live ? "leave the room?" : "quit?";
    }
    return "paused";
}

std::string PauseMenu::question() const {
    switch (page_) {
    case PausePage::ConfirmRestart: return "this game starts again - its score so far is lost";
    case PausePage::ConfirmQuit: return context_.live ? "the others play on without you" : "back to the title - this game's score is lost";
    default: return {};
    }
}

const std::vector<std::string>& PauseMenu::howToLines() {
    static const std::vector<std::string> kLines{
        "fire throws a needle up into the turning circle",
        "needles must never touch - a touch costs a try",
        "place every needle to clear the round",
        "land on a ring to take its power",
        "quick needles fill the flame: full = on fire",
        "close calls and fast clears score more",
    };
    return kLines;
}

void PauseMenu::move(int delta) {
    if (!open_ || delta == 0) return;
    const int before = menu_.selected();
    menu_.move(delta);
    if (menu_.selected() != before) sound(audio::SoundId::MenuMove);
}

void PauseMenu::adjust(int dir) {
    if (!open_) return;
    const MenuItem* item = menu_.items().empty() ? nullptr : &menu_.items()[static_cast<std::size_t>(menu_.selected())];
    if (!item || !item->value) return; // left/right only change values
    menu_.adjust(dir);
    after();
}

void PauseMenu::select() {
    if (!open_) return;
    menu_.activate();
    after();
}

void PauseMenu::back() {
    if (!open_) return;
    if (page_ == PausePage::Main) {
        emit(PauseEventType::Resume, audio::SoundId::MenuSelect);
        return;
    }
    sound(audio::SoundId::MenuMove);
    build(PausePage::Main);
}

void PauseMenu::tap(int row, RowTap where) {
    if (!open_) return;
    bool moved = false;
    const std::size_t before = events_.size();
    tapMenuRow(menu_, row, where, moved);
    if (moved && events_.size() == before) sound(audio::SoundId::MenuMove);
    after();
}

std::vector<PauseEvent> PauseMenu::takeEvents() {
    std::vector<PauseEvent> out;
    out.swap(events_);
    return out;
}

} // namespace spindle::arcade
