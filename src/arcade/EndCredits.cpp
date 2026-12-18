#include "arcade/EndCredits.hpp"

#include <algorithm>

#include "config/IniDocument.hpp"

namespace spindle::arcade {

namespace {

constexpr std::string_view kDefaultEnd = "goodbye, spindle";

std::string_view rest(std::string_view line, std::size_t from) { return config::trim(line.substr(std::min(from, line.size()))); }

} // namespace

std::vector<RollLine> rollLines(std::string_view text, const std::vector<BoardLine>& numbers) {
    std::vector<RollLine> out;
    bool ended = false;
    while (!text.empty() && !ended) {
        const std::size_t eol = text.find('\n');
        std::string_view raw = text.substr(0, eol);
        text = eol == std::string_view::npos ? std::string_view{} : text.substr(eol + 1);
        if (!raw.empty() && raw.back() == '\r') raw.remove_suffix(1);
        const std::string_view line = config::trim(raw);
        if (line.starts_with(';')) continue;
        if (line.empty()) {
            out.push_back({RollLineKind::Gap, {}, {}});
        } else if (line.starts_with("! ")) {
            out.push_back({RollLineKind::Title, std::string(rest(line, 2)), {}});
        } else if (line.starts_with("# ")) {
            out.push_back({RollLineKind::Heading, std::string(rest(line, 2)), {}});
        } else if (line.starts_with("* ")) {
            out.push_back({RollLineKind::Name, std::string(rest(line, 2)), {}});
        } else if (line == "@logo") {
            out.push_back({RollLineKind::Logo, {}, {}});
        } else if (line == "@numbers") {
            for (const BoardLine& n : numbers) out.push_back({RollLineKind::Number, n.label, n.value});
        } else if (line.starts_with("@end")) {
            const std::string_view words = rest(line, 4);
            out.push_back({RollLineKind::End, std::string(words.empty() ? kDefaultEnd : words), {}});
            ended = true; // nothing comes after the last card
        } else {
            out.push_back({RollLineKind::Text, std::string(line), {}});
        }
    }
    // Gaps at the very end would only push the last card away.
    while (!out.empty() && out.back().kind == RollLineKind::Gap) out.pop_back();
    if (!ended) out.push_back({RollLineKind::End, std::string(kDefaultEnd), {}});
    return out;
}

float rollLineRows(RollLineKind kind) {
    switch (kind) {
    case RollLineKind::Title: return 3.0f;
    case RollLineKind::Heading: return 1.6f;
    case RollLineKind::Name: return 1.3f;
    case RollLineKind::Text: return 1.0f;
    case RollLineKind::Logo: return 3.6f;
    case RollLineKind::Number: return 1.0f;
    case RollLineKind::Gap: return 1.0f;
    case RollLineKind::End: return 3.0f;
    }
    return 1.0f;
}

void EndCredits::open(std::vector<RollLine> lines, bool fromExtras) {
    open_ = true;
    fromExtras_ = fromExtras;
    lines_ = std::move(lines);
    if (lines_.empty() || lines_.back().kind != RollLineKind::End) lines_.push_back({RollLineKind::End, std::string(kDefaultEnd), {}});
    tops_.clear();
    float top = 0.0f;
    for (const RollLine& l : lines_) {
        tops_.push_back(top);
        top += rollLineRows(l.kind);
    }
    // Stops with the last card's middle in the middle of the screen.
    const RollLine& last = lines_.back();
    endScroll_ = static_cast<double>(kRollVisibleRows + tops_.back() + rollLineRows(last.kind) * 0.5f - kRollVisibleRows * 0.5f);
    scroll_ = 0.0;
    endTime_ = 0.0;
    time_ = 0.0;
    fast_ = false;
    watched_ = false;
    events_.clear();
}

void EndCredits::update(double dt) {
    if (!open_ || dt <= 0.0) return;
    time_ += dt;
    if (atEnd()) {
        endTime_ += dt;
        return;
    }
    scroll_ = std::min(endScroll_, scroll_ + dt * kRollRowsPerSecond * (fast_ ? kRollFastForward : 1.0));
    if (atEnd()) {
        fast_ = false;
        if (!watched_) {
            watched_ = true;
            emit(EndCreditsEvent::Watched, audio::SoundId::Achievement);
        }
    }
}

void EndCredits::press() {
    if (!open_) return;
    if (atEnd()) {
        if (canLeave()) emit(EndCreditsEvent::Close, audio::SoundId::MenuBack);
        return;
    }
    fast_ = !fast_;
    emit(EndCreditsEvent::Sound, audio::SoundId::MenuMove);
}

void EndCredits::back() {
    if (open_) emit(EndCreditsEvent::Close, audio::SoundId::MenuBack);
}

std::vector<EndCreditsAction> EndCredits::takeEvents() {
    std::vector<EndCreditsAction> out;
    out.swap(events_);
    return out;
}

} // namespace spindle::arcade
