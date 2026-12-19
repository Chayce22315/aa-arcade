#include "arcade/LevelEditor.hpp"

#include <algorithm>
#include <cmath>
#include <format>
#include <utility>

#include "collision/Collision.hpp"
#include "gameplay/Geometry.hpp"

namespace spindle::arcade {
namespace {

constexpr double kDegToRad = gameplay::geom::kPi / 180.0;

int wrapIndex(int i, int n) { return n <= 0 ? 0 : ((i % n) + n) % n; }

} // namespace

std::string_view editorToolName(EditorTool t) {
    switch (t) {
    case EditorTool::Pins: return "pins";
    case EditorTool::Rings: return "rings";
    case EditorTool::Needles: return "needles";
    case EditorTool::Spin: return "spin";
    }
    return "pins";
}

gameplay::LevelDef LevelEditor::blankLevel() {
    gameplay::LevelDef d;
    d.launchCount = 6;
    d.rotation.initialSpeed = 80.0 * kDegToRad;
    d.rotation.segments = {{80.0 * kDegToRad, 0.0, 30.0}};
    return d;
}

gameplay::LevelPack LevelEditor::blankPack(std::string_view name) {
    gameplay::LevelPack p;
    p.name = std::string(name.substr(0, std::min(name.size(), gameplay::kMaxPackName)));
    p.levels.push_back(blankLevel());
    p.levels.back().round = 1;
    return p;
}

LevelEditor::LevelEditor(gameplay::LevelPack pack) : pack_(std::move(pack)), limits_(gameplay::defaultLimits()) {
    limits_.powerups.assign(gameplay::kAllPowerups.begin(), gameplay::kAllPowerups.end());
    if (pack_.levels.empty()) pack_.levels.push_back(blankLevel());
    if (pack_.name.empty()) pack_.name = "my pack";
    clampSelection();
}

void LevelEditor::remember() {
    undo_.push_back({pack_, index_, segment_});
    if (undo_.size() > kUndoDepth) undo_.erase(undo_.begin());
    redo_.clear();
    dirty_ = true;
}

gameplay::LevelDef& LevelEditor::edit() {
    remember();
    return pack_.levels[static_cast<std::size_t>(index_)];
}

void LevelEditor::clampSelection() {
    index_ = std::clamp(index_, 0, std::max(0, levelCount() - 1));
    const int segs = static_cast<int>(level().rotation.segments.size());
    segment_ = std::clamp(segment_, 0, std::max(0, segs - 1));
    for (std::size_t i = 0; i < pack_.levels.size(); ++i) pack_.levels[i].round = static_cast<int>(i) + 1;
}

double LevelEditor::grabRange() const { return limits_.minSeparation * 0.6; }

void LevelEditor::selectLevel(int index) {
    index_ = std::clamp(index, 0, levelCount() - 1);
    segment_ = 0;
    clampSelection();
}

void LevelEditor::stepLevel(int dir) { selectLevel(wrapIndex(index_ + dir, levelCount())); }

bool LevelEditor::addLevel() {
    if (levelCount() >= gameplay::kMaxPackLevels) return false;
    remember();
    pack_.levels.insert(pack_.levels.begin() + index_ + 1, blankLevel());
    ++index_;
    segment_ = 0;
    clampSelection();
    return true;
}

bool LevelEditor::duplicateLevel() {
    if (levelCount() >= gameplay::kMaxPackLevels) return false;
    remember();
    const gameplay::LevelDef copy = level();
    pack_.levels.insert(pack_.levels.begin() + index_ + 1, copy);
    ++index_;
    clampSelection();
    return true;
}

bool LevelEditor::insertLevel(const gameplay::LevelDef& level) {
    if (levelCount() >= gameplay::kMaxPackLevels) return false;
    remember();
    pack_.levels.insert(pack_.levels.begin() + index_ + 1, level);
    ++index_;
    segment_ = 0;
    clampSelection();
    return true;
}

bool LevelEditor::deleteLevel() {
    if (levelCount() <= 1) return false;
    remember();
    pack_.levels.erase(pack_.levels.begin() + index_);
    clampSelection();
    return true;
}

bool LevelEditor::moveLevel(int dir) {
    const int to = index_ + (dir > 0 ? 1 : -1);
    if (dir == 0 || to < 0 || to >= levelCount()) return false;
    remember();
    std::swap(pack_.levels[static_cast<std::size_t>(index_)], pack_.levels[static_cast<std::size_t>(to)]);
    index_ = to;
    clampSelection();
    return true;
}

void LevelEditor::setCursor(double radians) { cursor_ = collision::wrapAngle(radians); }
void LevelEditor::turnCursor(double radians) { setCursor(cursor_ + radians); }

void LevelEditor::stepTool(int dir) { tool_ = static_cast<EditorTool>(wrapIndex(static_cast<int>(tool_) + dir, kEditorToolCount)); }

bool LevelEditor::act() {
    switch (tool_) {
    case EditorTool::Pins: return togglePin();
    case EditorTool::Rings: return toggleRing();
    case EditorTool::Needles: return setNeedles(level().launchCount + 1);
    case EditorTool::Spin: return addSegment();
    }
    return false;
}

bool LevelEditor::adjust(int dir) {
    if (dir == 0) return false;
    switch (tool_) {
    case EditorTool::Pins: return false;
    case EditorTool::Rings: stepRingKind(dir); return true;
    case EditorTool::Needles: return setNeedles(level().launchCount + (dir > 0 ? 1 : -1));
    case EditorTool::Spin: return adjustSpin(field_, dir);
    }
    return false;
}

bool LevelEditor::togglePin() {
    const auto& pins = level().prepins;
    std::optional<std::size_t> under;
    for (std::size_t i = 0; i < pins.size(); ++i)
        if (collision::angularDistance(pins[i], cursor_) <= grabRange() &&
            (!under || collision::angularDistance(pins[i], cursor_) < collision::angularDistance(pins[*under], cursor_)))
            under = i;
    if (under) {
        gameplay::LevelDef& l = edit();
        l.prepins.erase(l.prepins.begin() + static_cast<std::ptrdiff_t>(*under));
        return true;
    }
    if (static_cast<int>(pins.size()) >= limits_.maxPrepins) return false;
    edit().prepins.push_back(cursor_);
    return true;
}

bool LevelEditor::toggleRing() {
    const auto& rings = level().pickups;
    for (std::size_t i = 0; i < rings.size(); ++i)
        if (collision::angularDistance(rings[i].angle, cursor_) <= grabRange()) {
            gameplay::LevelDef& l = edit();
            l.pickups.erase(l.pickups.begin() + static_cast<std::ptrdiff_t>(i));
            return true;
        }
    if (static_cast<int>(rings.size()) >= limits_.maxPickups) return false;
    edit().pickups.push_back({cursor_, ringKind_});
    return true;
}

void LevelEditor::stepRingKind(int dir) {
    const int n = static_cast<int>(gameplay::kAllPowerups.size());
    int i = 0;
    for (int k = 0; k < n; ++k)
        if (gameplay::kAllPowerups[static_cast<std::size_t>(k)] == ringKind_) i = k;
    ringKind_ = gameplay::kAllPowerups[static_cast<std::size_t>(wrapIndex(i + dir, n))];
}

bool LevelEditor::setNeedles(int count) {
    count = std::clamp(count, 1, limits_.maxLaunch);
    if (count == level().launchCount) return false;
    edit().launchCount = count;
    return true;
}

void LevelEditor::stepSegment(int dir) { segment_ = wrapIndex(segment_ + dir, static_cast<int>(level().rotation.segments.size())); }
void LevelEditor::stepSpinField(int dir) { field_ = static_cast<SpinField>(wrapIndex(static_cast<int>(field_) + dir, 3)); }

bool LevelEditor::addSegment() {
    if (static_cast<int>(level().rotation.segments.size()) >= limits_.maxSegments) return false;
    gameplay::LevelDef& l = edit();
    const gameplay::RotationSegment copy = l.rotation.segments[static_cast<std::size_t>(segment_)];
    l.rotation.segments.insert(l.rotation.segments.begin() + segment_ + 1, copy);
    ++segment_;
    return true;
}

bool LevelEditor::removeSegment() {
    if (level().rotation.segments.size() <= 1) return false;
    gameplay::LevelDef& l = edit();
    l.rotation.segments.erase(l.rotation.segments.begin() + segment_);
    if (segment_ == 0) l.rotation.initialSpeed = l.rotation.segments.front().targetSpeed;
    clampSelection();
    return true;
}

bool LevelEditor::adjustSpin(SpinField field, int dir) {
    if (dir == 0) return false;
    const double sign = dir > 0 ? 1.0 : -1.0;
    gameplay::RotationSegment s = level().rotation.segments[static_cast<std::size_t>(segment_)];
    switch (field) {
    case SpinField::Speed: {
        const double deg = std::round(s.targetSpeed / kDegToRad / kSpeedStep) * kSpeedStep + sign * kSpeedStep;
        const double maxDeg = limits_.maxSpeed / kDegToRad;
        s.targetSpeed = std::clamp(deg, -maxDeg, maxDeg) * kDegToRad;
        break;
    }
    case SpinField::Ramp: s.rampTime = std::clamp(std::round(s.rampTime / kRampStep) * kRampStep + sign * kRampStep, 0.0, limits_.maxRampTime); break;
    case SpinField::Hold:
        s.holdTime = std::clamp(std::round(s.holdTime / kHoldStep) * kHoldStep + sign * kHoldStep, kHoldStep, limits_.maxHoldTime);
        break;
    }
    const auto& old = level().rotation.segments[static_cast<std::size_t>(segment_)];
    if (std::fabs(old.targetSpeed - s.targetSpeed) < 1e-12 && std::fabs(old.rampTime - s.rampTime) < 1e-12 && std::fabs(old.holdTime - s.holdTime) < 1e-12)
        return false;
    gameplay::LevelDef& l = edit();
    l.rotation.segments[static_cast<std::size_t>(segment_)] = s;
    if (segment_ == 0) l.rotation.initialSpeed = s.targetSpeed; // the round starts at the first segment's speed
    return true;
}

void LevelEditor::setName(std::string_view name) {
    std::string n(name.substr(0, std::min(name.size(), gameplay::kMaxPackName)));
    if (n.empty() || n == pack_.name) return;
    remember();
    pack_.name = std::move(n);
}

std::optional<std::string> LevelEditor::problem() const { return gameplay::validateLevel(level(), limits_); }

std::optional<std::string> LevelEditor::packProblem() const {
    for (std::size_t i = 0; i < pack_.levels.size(); ++i)
        if (auto p = gameplay::validateLevel(pack_.levels[i], limits_)) return std::format("level {}: {}", i + 1, *p);
    return std::nullopt;
}

bool LevelEditor::undo() {
    if (undo_.empty()) return false;
    redo_.push_back({pack_, index_, segment_});
    Snapshot s = std::move(undo_.back());
    undo_.pop_back();
    pack_ = std::move(s.pack);
    index_ = s.index;
    segment_ = s.segment;
    clampSelection();
    dirty_ = true;
    return true;
}

bool LevelEditor::redo() {
    if (redo_.empty()) return false;
    undo_.push_back({pack_, index_, segment_});
    Snapshot s = std::move(redo_.back());
    redo_.pop_back();
    pack_ = std::move(s.pack);
    index_ = s.index;
    segment_ = s.segment;
    clampSelection();
    dirty_ = true;
    return true;
}

} // namespace spindle::arcade
