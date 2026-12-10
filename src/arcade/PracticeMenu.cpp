#include "arcade/PracticeMenu.hpp"

#include <algorithm>
#include <format>

namespace spindle::arcade {

using menus::MenuItem;

namespace {

template <class E>
void cycle(E& value, std::initializer_list<E> order, int dir) {
    const std::vector<E> v(order);
    auto it = std::find(v.begin(), v.end(), value);
    const int n = static_cast<int>(v.size());
    const int i = it == v.end() ? 0 : static_cast<int>(it - v.begin());
    value = v[static_cast<std::size_t>(((i + dir) % n + n) % n)];
}

} // namespace

void PracticeMenu::open(const PracticeSetup& setup, std::vector<PracticePack> packs, std::optional<PracticeStats> last) {
    open_ = true;
    time_ = 0.0;
    packs_ = std::move(packs);
    std::erase_if(packs_, [](const PracticePack& p) { return p.stages <= 0; });
    setup_ = setup;
    if (setup_.source == PracticeSource::Pack && packIndex() < 0) {
        if (packs_.empty())
            setup_.source = PracticeSource::Round;
        else
            setup_.pack = packs_.front().file;
    }
    setup_ = normalized(setup_, stages());
    last_ = last;
    events_.clear();
    build();
}

int PracticeMenu::packIndex() const {
    for (std::size_t i = 0; i < packs_.size(); ++i)
        if (packs_[i].file == setup_.pack) return static_cast<int>(i);
    return -1;
}

int PracticeMenu::stages() const {
    const int i = packIndex();
    return i < 0 ? 0 : packs_[static_cast<std::size_t>(i)].stages;
}

void PracticeMenu::build() {
    std::vector<MenuItem> rows;
    MenuItem source;
    source.label = "practise";
    source.value = [this] { return practiceSourceName(setup_.source); };
    source.adjust = [this](int d) {
        std::initializer_list<PracticeSource> order = {PracticeSource::Round, PracticeSource::Boss, PracticeSource::Pack};
        cycle(setup_.source, order, d);
        if (setup_.source == PracticeSource::Pack && packs_.empty()) cycle(setup_.source, order, d); // no packs: skip it
        if (setup_.source == PracticeSource::Pack && packIndex() < 0) setup_.pack = packs_.front().file;
        setup_ = normalized(setup_, stages());
        emit(PracticeMenuEvent::Sound, audio::SoundId::MenuSelect);
    };
    rows.push_back(std::move(source));

    MenuItem pack;
    pack.label = "pack";
    pack.enabled = setup_.source == PracticeSource::Pack;
    pack.value = [this] { return setup_.source == PracticeSource::Pack ? setup_.pack : std::string("-"); };
    pack.adjust = [this](int d) {
        if (setup_.source != PracticeSource::Pack || packs_.empty()) return;
        const int n = static_cast<int>(packs_.size());
        const int i = std::max(0, packIndex());
        setup_.pack = packs_[static_cast<std::size_t>(((i + d) % n + n) % n)].file;
        setup_ = normalized(setup_, stages());
        emit(PracticeMenuEvent::Sound, audio::SoundId::MenuSelect);
    };
    rows.push_back(std::move(pack));

    MenuItem round;
    round.label = "round";
    round.value = [this] { return practiceRoundName(setup_); };
    round.adjust = [this](int d) {
        setup_.round = practiceRound(setup_, d, stages());
        emit(PracticeMenuEvent::Sound, audio::SoundId::MenuMove);
    };
    rows.push_back(std::move(round));

    MenuItem style;
    style.label = "style";
    style.separatorBefore = true;
    style.value = [this] { return practiceStyleName(setup_.style); };
    style.adjust = [this](int d) {
        cycle(setup_.style, {PracticeStyle::Drill, PracticeStyle::Run}, d);
        emit(PracticeMenuEvent::Sound, audio::SoundId::MenuSelect);
    };
    rows.push_back(std::move(style));

    MenuItem speed;
    speed.label = "circle speed";
    speed.value = [this] { return std::format("{}%", setup_.speedPercent); };
    speed.adjust = [this](int d) {
        setup_.speedPercent = std::clamp(setup_.speedPercent + d * kPracticeSpeedStep, kPracticeMinSpeed, kPracticeMaxSpeed);
        emit(PracticeMenuEvent::Sound, audio::SoundId::MenuMove);
    };
    rows.push_back(std::move(speed));

    MenuItem rings;
    rings.label = "rings";
    rings.value = [this] { return practiceRingsName(setup_.rings); };
    rings.adjust = [this](int d) {
        const int n = static_cast<int>(gameplay::kAllPowerups.size()) + 2; // none, as in the game, each kind
        setup_.rings = ((setup_.rings + 1 + d) % n + n) % n - 1;
        emit(PracticeMenuEvent::Sound, audio::SoundId::MenuMove);
    };
    rows.push_back(std::move(rings));

    auto toggle = [this](std::string label, bool PracticeSetup::*field) {
        MenuItem m;
        m.label = std::move(label);
        m.value = [this, field] { return std::string(setup_.*field ? "on" : "off"); };
        m.adjust = [this, field](int) {
            setup_.*field = !(setup_.*field);
            emit(PracticeMenuEvent::Sound, audio::SoundId::MenuSelect);
        };
        return m;
    };
    rows.push_back(toggle("aim guide", &PracticeSetup::aimGuide));
    rows.push_back(toggle("slow motion", &PracticeSetup::slowMotion));

    MenuItem start;
    start.label = "start";
    start.separatorBefore = true;
    start.activate = [this] { emit(PracticeMenuEvent::Start, audio::SoundId::MenuSelect); };
    rows.push_back(std::move(start));
    MenuItem back;
    back.label = "back";
    back.activate = [this] { emit(PracticeMenuEvent::Close, audio::SoundId::MenuSelect); };
    rows.push_back(std::move(back));

    const int selected = menu_.items().empty() ? 8 : menu_.selected(); // a fresh screen starts on "start"
    menu_ = menus::MenuPage("practice", std::move(rows));
    menu_.select(selected);
}

void PracticeMenu::move(int delta) {
    if (!open_ || delta == 0) return;
    const int before = menu_.selected();
    menu_.move(delta);
    if (menu_.selected() != before) emit(PracticeMenuEvent::Sound, audio::SoundId::MenuMove);
}

void PracticeMenu::adjust(int dir) {
    if (!open_ || menu_.items().empty()) return;
    if (!menu_.items()[static_cast<std::size_t>(menu_.selected())].value) return;
    const PracticeSource before = setup_.source;
    menu_.adjust(dir);
    if (setup_.source != before) build(); // the pack row comes and goes
}

void PracticeMenu::select() {
    if (!open_) return;
    const PracticeSource before = setup_.source;
    menu_.activate();
    if (setup_.source != before) build();
}

void PracticeMenu::back() {
    if (open_) emit(PracticeMenuEvent::Close, audio::SoundId::MenuMove);
}

void PracticeMenu::tap(int row, RowTap where) {
    if (!open_) return;
    bool moved = false;
    const std::size_t before = events_.size();
    const PracticeSource source = setup_.source;
    tapMenuRow(menu_, row, where, moved);
    if (moved && events_.size() == before) emit(PracticeMenuEvent::Sound, audio::SoundId::MenuMove);
    if (setup_.source != source) build();
}

std::vector<PracticeMenuAction> PracticeMenu::takeEvents() {
    std::vector<PracticeMenuAction> out;
    out.swap(events_);
    return out;
}

} // namespace spindle::arcade
