#include "menus/LevelEditorScreen.hpp"

#include <algorithm>
#include <cmath>
#include <format>

#include "arcade/ShareCode.hpp"
#include "collision/Collision.hpp"
#include "config/IniDocument.hpp"
#include "engine/Log.hpp"
#include "menus/screens/Common.hpp"

namespace spindle::menus {
namespace {

using namespace screens;

constexpr double kDegToRad = gameplay::geom::kPi / 180.0;
constexpr float kCircleScale = 1.7f;                 // the editing circle, relative to the playing one
constexpr float kCircleX = 640.0f, kCircleY = 520.0f; // reference px of the 1920 x 1080 area
constexpr float kPanelX = 1250.0f, kPanelW = 610.0f, kPanelTop = 40.0f, kRowH = 44.0f;
constexpr float kPanelBottom = 960.0f; // the rows share this much height when there are many (reference px below kPanelTop)
constexpr double kMessageSeconds = 3.0;
constexpr std::string_view kNameLetters = "abcdefghijklmnopqrstuvwxyz0123456789 -";
constexpr int kNameDelete = static_cast<int>(kNameLetters.size());
constexpr int kNameOk = kNameDelete + 1;
constexpr int kNameSymbols = kNameOk + 1;

Vec2 at(const render::ScreenLayout& l, float rx, float ry) { return {l.area.x + rx * l.scale, l.area.y + ry * l.scale}; }

std::string degrees(double rad) { return std::format("{:.0f}", rad / kDegToRad); }

// Where the name strip's symbol k sits (two rows), and how big a cell is (screen pixels).
constexpr int kNamePerRow = kNameSymbols / 2 + 1;
float nameCellSize(const render::ScreenLayout& l) { return 52.0f * l.scale; }
Vec2 nameCell(const render::ScreenLayout& l, int k) {
    const Vec2 o = at(l, 960.0f - 52.0f * static_cast<float>(kNamePerRow - 1) * 0.5f, 600.0f);
    const float cell = nameCellSize(l);
    return {o.x + static_cast<float>(k % kNamePerRow) * cell, o.y + static_cast<float>(k / kNamePerRow) * cell};
}

std::string nameSymbol(int k) {
    if (k == kNameDelete) return "<";
    if (k == kNameOk) return "ok";
    if (kNameLetters[static_cast<std::size_t>(k)] == ' ') return "_";
    return std::string(1, kNameLetters[static_cast<std::size_t>(k)]);
}

} // namespace

LevelEditorScreen::LevelEditorScreen(ServiceHost& host) : host_(host), editor_(arcade::LevelEditor::blankPack("my pack")) { rebuildRows(); }

void LevelEditorScreen::open() {
    open_ = true;
    testing_ = false;
    naming_ = false;
    exitArmed_ = false;
    selected_ = 0;
    message_.clear();
    left_.reset();
    right_.reset();
    rebuildRows();
    log::info("editor: opened ({} level(s) in '{}')", editor_.levelCount(), editor_.pack().name);
}

void LevelEditorScreen::openPack(gameplay::LevelPack pack) {
    if (pack.levels.empty()) pack = arcade::LevelEditor::blankPack(pack.name.empty() ? std::string_view("my pack") : std::string_view(pack.name));
    editor_ = arcade::LevelEditor(std::move(pack));
    open();
    say(std::format("editing '{}' ({} level{})", editor_.pack().name, editor_.levelCount(), editor_.levelCount() == 1 ? "" : "s"));
}

void LevelEditorScreen::close() {
    open_ = false;
    testing_ = false;
    naming_ = false;
    log::info("editor: closed");
}

void LevelEditorScreen::say(std::string text) {
    message_ = std::move(text);
    messageTime_ = 0.0;
}

void LevelEditorScreen::rebuildRows() {
    const Row keep = rows_.empty() ? Row::Pack : selectedRow();
    rows_ = {Row::Pack, Row::Level, Row::Tool};
    if (editor_.tool() == arcade::EditorTool::Rings) rows_.push_back(Row::Kind);
    rows_.push_back(Row::Needles);
    if (editor_.tool() == arcade::EditorTool::Spin) {
        for (Row r : {Row::Segment, Row::Speed, Row::Ramp, Row::Hold}) rows_.push_back(r);
    }
    for (Row r : {Row::Preview, Row::NewLevel, Row::CopyLevel, Row::DeleteLevel, Row::MoveLevel, Row::CopyCode, Row::PasteCode, Row::Undo, Row::Redo,
                  Row::TestPlay, Row::Save, Row::UseInGauntlet, Row::Load, Row::Exit})
        rows_.push_back(r);
    const auto it = std::find(rows_.begin(), rows_.end(), keep);
    selected_ = it != rows_.end() ? static_cast<int>(it - rows_.begin()) : std::clamp(selected_, 0, static_cast<int>(rows_.size()) - 1);
}

bool LevelEditorScreen::selectRow(Row row) {
    rebuildRows();
    const auto it = std::find(rows_.begin(), rows_.end(), row);
    if (it == rows_.end()) return false;
    selected_ = static_cast<int>(it - rows_.begin());
    return true;
}

std::string LevelEditorScreen::rowLabel(Row row) const {
    switch (row) {
    case Row::Pack: return "pack";
    case Row::Level: return "level";
    case Row::Tool: return "tool";
    case Row::Kind: return "ring";
    case Row::Needles: return "needles";
    case Row::Segment: return "spin segment";
    case Row::Speed: return "  speed (deg/s)";
    case Row::Ramp: return "  ramp (s)";
    case Row::Hold: return "  hold (s)";
    case Row::Preview: return "preview turning";
    case Row::NewLevel: return "new level";
    case Row::CopyLevel: return "copy this level";
    case Row::DeleteLevel: return "delete this level";
    case Row::MoveLevel: return "move this level";
    case Row::CopyCode: return "copy this level's code";
    case Row::PasteCode: return "paste a level code";
    case Row::Undo: return "undo";
    case Row::Redo: return "redo";
    case Row::TestPlay: return "test play";
    case Row::Save: return "save";
    case Row::UseInGauntlet: return "play it in the gauntlet";
    case Row::Load: return "open";
    case Row::Exit: return "exit";
    }
    return "";
}

std::string LevelEditorScreen::rowValue(Row row) const {
    const auto& seg = editor_.level().rotation.segments[static_cast<std::size_t>(editor_.segment())];
    switch (row) {
    case Row::Pack: return editor_.pack().name + (editor_.dirty() ? " *" : "");
    case Row::Level: return std::format("{} of {}", editor_.levelIndex() + 1, editor_.levelCount());
    case Row::Tool: return std::string(arcade::editorToolName(editor_.tool()));
    case Row::Kind: return std::string(gameplay::powerupName(editor_.ringKind()));
    case Row::Needles: return std::to_string(editor_.level().launchCount);
    case Row::Segment: return std::format("{} of {}", editor_.segment() + 1, editor_.level().rotation.segments.size());
    case Row::Speed: return degrees(seg.targetSpeed);
    case Row::Ramp: return std::format("{:.2f}", seg.rampTime);
    case Row::Hold: return std::format("{:.1f}", seg.holdTime);
    case Row::Preview: return preview_ ? "on" : "off";
    case Row::Undo: return editor_.canUndo() ? "" : "-";
    case Row::Redo: return editor_.canRedo() ? "" : "-";
    case Row::Load: {
        auto files = host_.packFiles();
        files.insert(files.begin(), "starter");
        return files[static_cast<std::size_t>(std::clamp(loadChoice_, 0, static_cast<int>(files.size()) - 1))];
    }
    default: return "";
    }
}

bool LevelEditorScreen::rowAdjusts(Row row) const {
    switch (row) {
    case Row::Level:
    case Row::Tool:
    case Row::Kind:
    case Row::Needles:
    case Row::Segment:
    case Row::Speed:
    case Row::Ramp:
    case Row::Hold:
    case Row::Preview:
    case Row::MoveLevel:
    case Row::Load: return true;
    default: return false;
    }
}

void LevelEditorScreen::adjust(int dir) {
    if (dir == 0) return;
    exitArmed_ = false;
    bool changed = true;
    switch (selectedRow()) {
    case Row::Level: editor_.stepLevel(dir); break;
    case Row::Tool: editor_.stepTool(dir); break;
    case Row::Kind: editor_.stepRingKind(dir); break;
    case Row::Needles: changed = editor_.setNeedles(editor_.level().launchCount + (dir > 0 ? 1 : -1)); break;
    case Row::Segment: editor_.stepSegment(dir); break;
    case Row::Speed: changed = editor_.adjustSpin(arcade::SpinField::Speed, dir); break;
    case Row::Ramp: changed = editor_.adjustSpin(arcade::SpinField::Ramp, dir); break;
    case Row::Hold: changed = editor_.adjustSpin(arcade::SpinField::Hold, dir); break;
    case Row::Preview: preview_ = !preview_; break;
    case Row::MoveLevel: changed = editor_.moveLevel(dir); break;
    case Row::Load: {
        const int n = static_cast<int>(host_.packFiles().size()) + 1;
        loadChoice_ = ((loadChoice_ + dir) % n + n) % n;
        break;
    }
    default: changed = false; break;
    }
    host_.playSound(changed ? audio::SoundId::MenuMove : audio::SoundId::VoteTick);
    rebuildRows();
}

void LevelEditorScreen::activate() {
    const Row row = selectedRow();
    if (row != Row::Exit) exitArmed_ = false;
    host_.playSound(audio::SoundId::MenuSelect);
    switch (row) {
    case Row::Pack:
        naming_ = true;
        nameDraft_ = editor_.pack().name;
        nameCursor_ = 0;
        break;
    case Row::Level: editor_.stepLevel(1); break;
    case Row::Tool: editor_.stepTool(1); break;
    case Row::Kind: editor_.stepRingKind(1); break;
    case Row::Needles: editor_.setNeedles(editor_.level().launchCount + 1); break;
    case Row::Segment:
        if (!editor_.addSegment()) say("that is as many spin segments as a level can have");
        break;
    case Row::Speed: editor_.adjustSpin(arcade::SpinField::Speed, 1); break;
    case Row::Ramp: editor_.adjustSpin(arcade::SpinField::Ramp, 1); break;
    case Row::Hold: editor_.adjustSpin(arcade::SpinField::Hold, 1); break;
    case Row::Preview: preview_ = !preview_; break;
    case Row::NewLevel:
        if (editor_.addLevel()) say(std::format("level {} added", editor_.levelIndex() + 1));
        else say("a pack holds at most 99 levels");
        break;
    case Row::CopyLevel:
        if (editor_.duplicateLevel()) say(std::format("copied to level {}", editor_.levelIndex() + 1));
        else say("a pack holds at most 99 levels");
        break;
    case Row::DeleteLevel:
        if (editor_.deleteLevel()) say("level deleted (undo brings it back)");
        else say("a pack needs at least one level");
        break;
    case Row::MoveLevel: editor_.moveLevel(1); break;
    case Row::CopyCode: {
        if (auto problem = editor_.problem()) {
            say("this level cannot be shared yet: " + *problem);
            break;
        }
        const auto code = arcade::levelShareCode(editor_.level(), editor_.pack().name);
        if (!code) {
            say("this level is too big for a code (fewer pins or spin segments)");
            break;
        }
        say(host_.copyCode(*code));
        log::info("editor: level {} of '{}' as a code: {}", editor_.levelIndex() + 1, editor_.pack().name, *code);
        break;
    }
    case Row::PasteCode: {
        const std::string text = host_.clipboardText();
        std::string err;
        auto pasted = arcade::levelFromShareCode(text, gameplay::defaultLimits(), &err);
        if (!pasted)
            say(config::trim(text).empty() ? std::string("the clipboard is empty - copy a level code first") : "not a level code: " + err);
        else if (!editor_.insertLevel(pasted->levels.front()))
            say("a pack holds at most 99 levels");
        else
            say(std::format("pasted '{}' as level {} (undo takes it out)", pasted->name, editor_.levelIndex() + 1));
        break;
    }
    case Row::Undo: say(editor_.undo() ? "undone" : "nothing to undo"); break;
    case Row::Redo: say(editor_.redo() ? "redone" : "nothing to redo"); break;
    case Row::TestPlay: startTestPlay(); break;
    case Row::Save: save(); break;
    case Row::UseInGauntlet:
        if (save(true)) {
            host_.useGauntletPack(gameplay::packFileName(editor_.pack().name));
            say(std::format("saved - the gauntlet now plays '{}'", editor_.pack().name));
        }
        break;
    case Row::Load: {
        auto files = host_.packFiles();
        files.insert(files.begin(), "starter");
        const std::string file = files[static_cast<std::size_t>(std::clamp(loadChoice_, 0, static_cast<int>(files.size()) - 1))];
        if (auto pack = host_.loadPack(file)) {
            editor_ = arcade::LevelEditor(std::move(*pack));
            say(std::format("opened '{}' ({} levels)", editor_.pack().name, editor_.levelCount()));
        } else {
            say(std::format("could not open {} (see the log)", file));
        }
        break;
    }
    case Row::Exit: back(); break;
    }
    rebuildRows();
}

void LevelEditorScreen::pressBack() {
    if (naming_) naming_ = false;
    else back();
}

void LevelEditorScreen::back() {
    if (editor_.dirty() && !exitArmed_) {
        exitArmed_ = true;
        say("unsaved changes - exit again to leave without saving");
        return;
    }
    close();
}

void LevelEditorScreen::startTestPlay() {
    if (auto problem = editor_.problem()) {
        say("this level cannot be played yet: " + *problem);
        return;
    }
    if (!host_.arcadeMachine().startTestPlay(editor_.level())) {
        say("test play starts from the attract screen");
        return;
    }
    testing_ = true;
    log::info("editor: test play of level {}", editor_.levelIndex() + 1);
}

void LevelEditorScreen::testPlayDone(const arcade::ArcadeMachine::TestPlayResult& r) {
    testing_ = false;
    if (r.aborted) say("test play stopped");
    else if (r.cleared) say(std::format("cleared it! {} points", r.score));
    else say(std::format("{} after {} needle(s)", r.reason == gameplay::FailReason::Timeout ? "out of time" : "a miss", r.placed));
}

bool LevelEditorScreen::save(bool quiet) {
    if (auto problem = editor_.packProblem()) {
        say("fix " + *problem + " before saving");
        return false;
    }
    std::string err;
    if (!host_.savePack(editor_.pack(), &err)) {
        say("saving failed: " + err);
        return false;
    }
    editor_.markSaved();
    exitArmed_ = false;
    if (!quiet) say(std::format("saved packs/{}.pack", gameplay::packFileName(editor_.pack().name)));
    return true;
}

void LevelEditorScreen::tickNaming(const input::TickInput& in, double dt) {
    const auto& st = in.arcade.stations[0];
    const auto pressed = [&in](input::Action a) { return in.systemPressed[static_cast<std::size_t>(a)]; };
    const int steps = right_.update(st.rightPresses, st.rightHeld, dt) - left_.update(st.leftPresses, st.leftHeld, dt) +
                      (pressed(input::Action::MenuRight) ? 1 : 0) - (pressed(input::Action::MenuLeft) ? 1 : 0);
    if (steps != 0) {
        nameCursor_ = ((nameCursor_ + steps) % kNameSymbols + kNameSymbols) % kNameSymbols;
        host_.playSound(audio::SoundId::VoteTick);
    }
    const auto pick = [this](int symbol) {
        if (symbol == kNameOk) {
            std::string trimmed(config::trim(nameDraft_));
            if (!trimmed.empty()) editor_.setName(trimmed);
            naming_ = false;
            host_.playSound(audio::SoundId::InitialsDone);
            return;
        }
        if (symbol == kNameDelete) {
            if (!nameDraft_.empty()) nameDraft_.pop_back();
        } else if (nameDraft_.size() < gameplay::kMaxPackName) {
            nameDraft_ += kNameLetters[static_cast<std::size_t>(symbol)];
        }
        host_.playSound(audio::SoundId::LetterShot);
    };
    for (int k = 0; k < st.firePresses; ++k) pick(nameCursor_);
    if (pressed(input::Action::MenuSelect) || st.startPressed) pick(nameCursor_);
    if (pressed(input::Action::MenuBack) || pressed(input::Action::Exit)) naming_ = false; // keeps the old name
    // Touch: the letter cells, as last drawn.
    for (const auto& [x, y] : in.taps) {
        if (!naming_) break; // "ok" was tapped
        const Vec2 p{x * layout_.width, y * layout_.height};
        const float cell = nameCellSize(layout_);
        for (int k = 0; k < kNameSymbols; ++k) {
            const Vec2 q = nameCell(layout_, k);
            if (std::fabs(p.x - q.x) < cell * 0.5f && std::fabs(p.y - q.y) < cell * 0.5f) {
                nameCursor_ = k;
                pick(k);
                break;
            }
        }
    }
}

void LevelEditorScreen::handleTaps(const input::TickInput& in) {
    for (const auto& [x, y] : in.taps) {
        const Vec2 p{x * layout_.width, y * layout_.height};
        const float dx = p.x - centre_.x, dy = p.y - centre_.y;
        const float d = std::hypot(dx, dy);
        if (radius_ > 0.0f && d < radius_ * 1.3f && d > radius_ * 0.25f) {
            // Tap the circle: aim there and use the tool.
            const double spin = preview_ && rotor_ ? rotor_->state().angle : 0.0;
            editor_.setCursor(std::atan2(static_cast<double>(dy), static_cast<double>(dx)) - spin);
            exitArmed_ = false;
            if (editor_.act()) host_.playSound(audio::SoundId::NeedleHit);
            rebuildRows();
            continue;
        }
        for (const auto& [rect, row] : rowRects_) {
            if (p.x < rect.x || p.x > rect.x + rect.w || p.y < rect.y || p.y > rect.y + rect.h) continue;
            selectRow(row);
            const float u = (p.x - rect.x) / std::max(1.0f, rect.w);
            if (rowAdjusts(row) && u > 0.55f && u < 0.72f) adjust(-1);
            else if (rowAdjusts(row) && u >= 0.88f) adjust(1);
            else activate();
            break;
        }
    }
}

void LevelEditorScreen::update(const input::TickInput& in, double dt) {
    if (!open_ || testing_) return;
    messageTime_ += dt;
    if (naming_) {
        tickNaming(in, dt);
        return;
    }
    // The preview rotor follows the level shown.
    if (previewLevel_ != editor_.levelIndex() || !rotor_) {
        rotor_.emplace(editor_.level().rotation);
        previewLevel_ = editor_.levelIndex();
    }
    if (preview_) rotor_->advance(dt);

    const auto& st = in.arcade.stations[0];
    const auto pressed = [&in](input::Action a) { return in.systemPressed[static_cast<std::size_t>(a)]; };
    // Station 1 turns the cursor (faster the longer it is held) and fires the tool.
    const int steps = right_.update(st.rightPresses, st.rightHeld, dt) - left_.update(st.leftPresses, st.leftHeld, dt);
    turnHeld_ = (st.leftHeld || st.rightHeld) ? turnHeld_ + dt : 0.0;
    if (steps != 0) editor_.turnCursor(static_cast<double>(steps) * (turnHeld_ > 0.8 ? 6.0 : 2.0) * kDegToRad);
    for (int k = 0; k < st.firePresses; ++k) {
        exitArmed_ = false;
        if (editor_.act()) {
            host_.playSound(editor_.tool() == arcade::EditorTool::Pins ? audio::SoundId::NeedleHit : audio::SoundId::MenuSelect);
        } else {
            host_.playSound(audio::SoundId::VoteTick);
            if (editor_.tool() == arcade::EditorTool::Pins) say("that is as many needles as a level can have in it");
            if (editor_.tool() == arcade::EditorTool::Rings) say("that is as many rings as a level can have");
        }
    }
    const int rowCount = static_cast<int>(rows_.size());
    if (pressed(input::Action::MenuUp)) {
        selected_ = (selected_ + rowCount - 1) % rowCount;
        host_.playSound(audio::SoundId::MenuMove);
    }
    if (pressed(input::Action::MenuDown)) {
        selected_ = (selected_ + 1) % rowCount;
        host_.playSound(audio::SoundId::MenuMove);
    }
    if (pressed(input::Action::MenuLeft)) adjust(-1);
    if (pressed(input::Action::MenuRight)) adjust(1);
    if (pressed(input::Action::MenuSelect) || st.startPressed) activate();
    if (pressed(input::Action::MenuBack) || pressed(input::Action::Exit)) back();
    handleTaps(in);
    rebuildRows();
}

void LevelEditorScreen::draw(render::Renderer2D& r, const render::ScreenLayout& layout, double time) {
    layout_ = layout;
    const ScreenContext c{r, layout, host_.arcadeMachine(), time, 0.0, 0.0, 0.0, nullptr, host_.touchUi()};
    const auto P = [&layout](float rx, float ry) { return at(layout, rx, ry); };
    const float s = layout.scale;
    const auto& level = editor_.level();

    // Header: what is being edited.
    r.text("level editor", P(60, 34), capPx(c, 34), colors::kWhite);
    r.text(std::format("{}   level {} of {}", editor_.pack().name, editor_.levelIndex() + 1, editor_.levelCount()), P(60, 86), capPx(c, 20), colors::kDim);

    // The circle: pins, rings, the cursor needle and the core with the level number.
    const float k = kCircleScale;
    const float L = static_cast<float>(geom::kNeedleLength) * k;
    const float ball = static_cast<float>(geom::kBallRadius) * k;
    centre_ = P(kCircleX, kCircleY);
    radius_ = (L + ball) * s;
    const double spin = preview_ && rotor_ ? rotor_->state().angle : 0.0;
    const auto onCircle = [&](double rel, float len) {
        const double a = rel + spin;
        return Vec2{centre_.x + len * s * static_cast<float>(std::cos(a)), centre_.y + len * s * static_cast<float>(std::sin(a))};
    };
    r.ring(centre_, L * s, std::max(1.0f, px(c, 1.0f)), colors::kFaint);
    const gameplay::LevelLimits limits = gameplay::defaultLimits();
    for (std::size_t i = 0; i < level.prepins.size(); ++i) {
        bool tooClose = false; // pre-placed needles closer than the rule allows are drawn red
        for (std::size_t j = 0; j < level.prepins.size(); ++j)
            if (i != j && collision::angularDistance(level.prepins[i], level.prepins[j]) < limits.minSeparation * limits.prepinMargin) tooClose = true;
        const Color col = tooClose ? kMissRed : colors::kWhite;
        r.line(centre_, onCircle(level.prepins[i], L), px(c, 3.0f), col);
        r.fillCircle(onCircle(level.prepins[i], L), ball * s, col);
    }
    for (const auto& ring : level.pickups) drawPowerupIcon(r, ring.kind, onCircle(ring.angle, L), ball * s * 1.05f, kGold);
    // The cursor: a gold needle that blinks gently, with the tool's mark at its tip.
    const float pulse = 0.65f + 0.35f * static_cast<float>(std::sin(time * 6.0));
    r.line(centre_, onCircle(editor_.cursor(), L * 1.16f), px(c, 2.0f), kGold.withAlpha(pulse));
    r.ring(onCircle(editor_.cursor(), L), ball * s, px(c, 2.5f), kGold.withAlpha(pulse));
    if (editor_.tool() == arcade::EditorTool::Rings) drawPowerupIcon(r, editor_.ringKind(), onCircle(editor_.cursor(), L * 1.3f), ball * s * 0.8f, kGold);
    const float core = static_cast<float>(geom::kCoreRadius) * k * s;
    r.fillCircle(centre_, core, colors::kWhite);
    const std::string num = std::to_string(editor_.levelIndex() + 1);
    r.text(num, {centre_.x, centre_.y - px(c, 26)}, px(c, 52), colors::kBlack, render::Align::Center, px(c, 6));
    textAt(c, std::format("{} deg", degrees(collision::wrapAngle(editor_.cursor()) < 0 ? collision::wrapAngle(editor_.cursor()) + gameplay::geom::kTwoPi
                                                                                          : collision::wrapAngle(editor_.cursor()))),
           centre_.x, centre_.y + radius_ + px(c, 16), 16, kGold);

    // The needles each player places, as a row of balls under the circle.
    {
        const int n = level.launchCount;
        const float gap = px(c, std::min(28.0f, 820.0f / static_cast<float>(std::max(1, n))));
        const float y = P(0, 880).y;
        const float x0 = centre_.x - gap * static_cast<float>(n - 1) * 0.5f;
        for (int i = 0; i < n; ++i) drawBall(c, {x0 + gap * static_cast<float>(i), y}, std::min(11.0f, gap / s * 0.42f), n - i, colors::kWhite, gap > px(c, 18));
    }

    // Is it playable?
    if (auto problem = editor_.problem()) {
        r.text(*problem, P(kCircleX, 918), fitCap(*problem, px(c, 1100), capPx(c, 18)), kMissRed, render::Align::Center);
    } else {
        r.text("playable", P(kCircleX, 918), capPx(c, 18), colors::kDim, render::Align::Center);
    }

    // The spin program: one bar per segment (height = speed, width = ramp + hold), the selected one gold.
    {
        const auto& segs = level.rotation.segments;
        double total = 0.0;
        for (const auto& sg : segs) total += std::min(4.0, sg.rampTime + sg.holdTime);
        const float w = px(c, 1000), base = P(0, 1010).y, maxH = px(c, 30);
        float x = P(kCircleX, 0).x - w * 0.5f;
        for (std::size_t i = 0; i < segs.size(); ++i) {
            const float bw = static_cast<float>(std::min(4.0, segs[i].rampTime + segs[i].holdTime) / std::max(0.001, total)) * w;
            const float h = static_cast<float>(segs[i].targetSpeed / limits.maxSpeed) * maxH * 3.0f;
            const bool sel = editor_.tool() == arcade::EditorTool::Spin && static_cast<int>(i) == editor_.segment();
            const float top = std::min(base, base - h), hh = std::max(px(c, 2.0f), std::fabs(h));
            r.fillRect({x + px(c, 2), top, std::max(1.0f, bw - px(c, 4)), hh}, sel ? kGold : colors::kDim);
            x += bw;
        }
        r.line(P(kCircleX - 500, 1010), P(kCircleX + 500, 1010), px(c, 1.0f), colors::kFaint);
    }

    // The panel.
    rowRects_.clear();
    const float rowH = std::min(kRowH, kPanelBottom / static_cast<float>(std::max<std::size_t>(1, rows_.size())));
    for (std::size_t i = 0; i < rows_.size(); ++i) {
        const Row row = rows_[i];
        const Rect rect{P(kPanelX, 0).x, P(0, kPanelTop + rowH * static_cast<float>(i)).y, kPanelW * s, (rowH - 6.0f) * s};
        rowRects_.push_back({rect, row});
        const bool sel = static_cast<int>(i) == selected_;
        if (sel) frame(c, rect, px(c, 2.0f), colors::kWhite);
        const float cap = capPx(c, 17);
        const float ty = rect.y + (rect.h - cap) * 0.5f;
        r.text(rowLabel(row), {rect.x + px(c, 14), ty}, cap, sel ? colors::kWhite : colors::kDim);
        const std::string value = rowValue(row);
        if (rowAdjusts(row)) {
            r.text("<", {rect.x + rect.w * 0.635f, ty}, cap, colors::kDim, render::Align::Center);
            r.text(">", {rect.x + rect.w * 0.94f, ty}, cap, colors::kDim, render::Align::Center);
            r.text(value, {rect.x + rect.w * 0.79f, ty}, fitCap(value, rect.w * 0.26f, cap), sel ? kGold : colors::kWhite, render::Align::Center);
        } else if (!value.empty()) {
            r.text(value, {rect.x + rect.w - px(c, 14), ty}, fitCap(value, rect.w * 0.6f, cap), sel ? kGold : colors::kWhite, render::Align::Right);
        }
    }

    // Help and the last message.
    const std::string help = c.touchUi ? "tap the circle to place or remove   tap a row (or its < >)"
                                       : "left / right: aim   fire: place / remove   up / down: rows   menu left / right: change   select: do it   back: leave";
    r.text(help, P(60, 1050), fitCap(help, px(c, 1800), capPx(c, 14)), colors::kDim);
    if (!message_.empty() && messageTime_ < kMessageSeconds) {
        const float a = static_cast<float>(std::clamp((kMessageSeconds - messageTime_) / 0.5, 0.0, 1.0));
        r.text(message_, P(kCircleX, 140), fitCap(message_, px(c, 1100), capPx(c, 20)), kGold.withAlpha(a), render::Align::Center);
    }

    // Naming the pack: a letter strip like the high score entry.
    if (naming_) {
        scrim(c, 0.8f);
        textAt(c, "name the pack", midX(c), areaY(c, 420), 30, colors::kWhite);
        textAt(c, nameDraft_.empty() ? std::string("_") : nameDraft_ + (blink(time, 0.8) ? "_" : " "), midX(c), areaY(c, 480), 40, kGold);
        const float cell = nameCellSize(layout);
        for (int i = 0; i < kNameSymbols; ++i) {
            const Vec2 p = nameCell(layout, i);
            const bool on = i == nameCursor_;
            if (on) frame(c, {p.x - cell * 0.45f, p.y - cell * 0.45f, cell * 0.9f, cell * 0.9f}, px(c, 2.0f), kGold);
            const std::string sym = nameSymbol(i);
            r.text(sym, {p.x, p.y - capPx(c, 22) * 0.5f}, fitCap(sym, cell * 0.8f, capPx(c, 22)), on ? kGold : colors::kWhite, render::Align::Center);
        }
        const std::string hint = c.touchUi ? "tap letters, then ok" : "left / right: letter   fire: add it   ok: done   back: cancel";
        textAt(c, hint, midX(c), areaY(c, 760), 16, colors::kDim);
    }
}

} // namespace spindle::menus
