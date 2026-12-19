#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "arcade/Boards.hpp"
#include "audio/SoundId.hpp"

// The end credits (docs/RULES.md "The end credits"): spindle's goodbye. data/credits.txt woven with this
// cabinet's own numbers (the story card's lines), rolled up the screen over the farewell song until the
// last card, "goodbye, spindle", stops in the middle and stays. Watching it get there earns goodbye,
// spindle; leaving before does not. Pure code: the app draws it and plays the song.
// (Not arcade/Credits: those are the coins.)
namespace spindle::arcade {

enum class RollLineKind {
    Title,   // "! " the big title
    Heading, // "# "
    Name,    // "* " bright
    Text,    // plain
    Logo,    // "@logo": the studio's logo (render/StudioLogo)
    Number,  // one of "@numbers": a label and its value
    Gap,     // an empty line
    End,     // "@end ": the last card, which stops in the middle
};

struct RollLine {
    RollLineKind kind = RollLineKind::Text;
    std::string text;
    std::string value; // Number: the value beside the label
    bool operator==(const RollLine&) const = default;
};

// Reads credits.txt; "@numbers" becomes one Number line per `numbers` line (label and value). A roll
// always ends with an End line ("goodbye, spindle" when the text has none).
std::vector<RollLine> rollLines(std::string_view text, const std::vector<BoardLine>& numbers);

// How tall a line is, in rows (one row is one line of plain text and the space under it).
float rollLineRows(RollLineKind kind);

// The roll's timing (uncalibrated): how many rows show at once, how fast it goes up, how much faster
// with fast forward on, and how long the last card stays before a press can leave.
inline constexpr float kRollVisibleRows = 15.0f;
inline constexpr double kRollRowsPerSecond = 1.15;
inline constexpr double kRollFastForward = 4.0;
inline constexpr double kRollEndHold = 2.0;

enum class EndCreditsEvent {
    Watched, // the last card arrived: goodbye, spindle (once per roll)
    Close,
    Sound,
};

struct EndCreditsAction {
    EndCreditsEvent type = EndCreditsEvent::Sound;
    audio::SoundId sound = audio::SoundId::MenuMove;
};

class EndCredits {
public:
    // fromExtras: leaving goes back to the extras (else to the attract loop).
    void open(std::vector<RollLine> lines, bool fromExtras);
    void close() { open_ = false; }
    bool isOpen() const { return open_; }
    void update(double dt);

    // Fire, select, start or a tap: fast forward on and off while it rolls; on the last card (once it
    // has stayed kRollEndHold), leaves.
    void press();
    // Back or exit: leaves at once (before the last card, it does not count as watched).
    void back();

    const std::vector<RollLine>& lines() const { return lines_; }
    // Where line i starts, in rows from the top of the roll.
    float lineTop(std::size_t i) const { return i < tops_.size() ? tops_[i] : 0.0f; }
    // How far the roll has gone up, in rows: line i's top is at kRollVisibleRows + lineTop(i) - scroll()
    // rows from the top of the screen.
    double scroll() const { return scroll_; }
    // The scroll at which the last card's middle is in the middle of the screen (where the roll stops).
    double endScroll() const { return endScroll_; }
    bool atEnd() const { return scroll_ >= endScroll_; }
    bool fast() const { return fast_; }
    bool canLeave() const { return atEnd() && endTime_ >= kRollEndHold; }
    bool watched() const { return watched_; }
    bool fromExtras() const { return fromExtras_; }
    double time() const { return time_; }
    std::vector<EndCreditsAction> takeEvents();

private:
    void emit(EndCreditsEvent e, audio::SoundId s = audio::SoundId::MenuMove) { events_.push_back({e, s}); }

    bool open_ = false;
    bool fromExtras_ = false;
    std::vector<RollLine> lines_;
    std::vector<float> tops_;
    double scroll_ = 0.0;
    double endScroll_ = 0.0;
    double endTime_ = 0.0; // seconds on the last card
    double time_ = 0.0;
    bool fast_ = false;
    bool watched_ = false;
    std::vector<EndCreditsAction> events_;
};

} // namespace spindle::arcade
