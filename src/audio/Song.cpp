#include "audio/Song.hpp"

#include <algorithm>
#include <format>

#include "config/Numbers.hpp"

namespace spindle::audio {
namespace {

constexpr std::string_view kTypeNames[kInstrumentTypeCount] = {"epiano", "bell", "lead",  "pluck", "pad", "sub",   "bass",
                                                               "kick",   "snare", "clap", "hat",   "ohat", "sleigh"};

std::string_view trim(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\r')) s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r')) s.remove_suffix(1);
    return s;
}

std::vector<std::string_view> words(std::string_view s) {
    std::vector<std::string_view> out;
    std::size_t i = 0;
    while (i < s.size()) {
        while (i < s.size() && (s[i] == ' ' || s[i] == '\t')) ++i;
        const std::size_t start = i;
        while (i < s.size() && s[i] != ' ' && s[i] != '\t') ++i;
        if (i > start) out.push_back(s.substr(start, i - start));
    }
    return out;
}

// Pitch class of a note letter with an optional accidental; advances `pos` past what it read.
std::optional<int> pitchClass(std::string_view s, std::size_t& pos) {
    if (pos >= s.size()) return std::nullopt;
    static constexpr int kLetters[7] = {9, 11, 0, 2, 4, 5, 7}; // A B C D E F G
    const char c = s[pos];
    if (c < 'A' || c > 'G') return std::nullopt;
    int pc = kLetters[c - 'A'];
    ++pos;
    if (pos < s.size() && s[pos] == '#') {
        ++pc;
        ++pos;
    } else if (pos < s.size() && s[pos] == 'b') {
        --pc;
        ++pos;
    }
    return (pc + 12) % 12;
}

// "C4" (MIDI 60), "F#3", "Bb5": a letter, an accidental and an octave -1..9.
std::optional<int> parseNoteName(std::string_view s) {
    std::size_t pos = 0;
    const auto pc = pitchClass(s, pos);
    if (!pc) return std::nullopt;
    const auto oct = config::parseInteger(s.substr(pos));
    if (!oct || *oct < -1 || *oct > 9) return std::nullopt;
    const long long midi = (*oct + 1) * 12 + *pc;
    if (midi < 0 || midi > 127) return std::nullopt;
    return static_cast<int>(midi);
}

struct Quality {
    std::string_view suffix;
    std::array<int, kMaxChordTones> intervals;
    int count;
};
// Longest suffixes first, so "m7" isn't read as "m" followed by junk.
constexpr Quality kQualities[] = {
    {"maj9", {0, 4, 7, 11, 14}, 5}, {"maj7", {0, 4, 7, 11, 0}, 4}, {"add9", {0, 4, 7, 14, 0}, 4}, {"sus2", {0, 2, 7, 0, 0}, 3},
    {"sus4", {0, 5, 7, 0, 0}, 3},   {"dim", {0, 3, 6, 0, 0}, 3},   {"aug", {0, 4, 8, 0, 0}, 3},   {"m9", {0, 3, 7, 10, 14}, 5},
    {"m7", {0, 3, 7, 10, 0}, 4},    {"m6", {0, 3, 7, 9, 0}, 4},    {"m", {0, 3, 7, 0, 0}, 3},     {"9", {0, 4, 7, 10, 14}, 5},
    {"7", {0, 4, 7, 10, 0}, 4},     {"6", {0, 4, 7, 9, 0}, 4},     {"", {0, 4, 7, 0, 0}, 3},
};

class Parser {
public:
    Parser(std::string_view file, std::string* error) : file_(file), error_(error) {}

    bool fail(int line, const std::string& message) {
        if (error_) *error_ = std::format("{}:{}: {}", file_, line, message);
        return false;
    }

    std::optional<Song> run(std::string_view text);

private:
    enum class Block { None, Song, Instrument, Section };

    struct PendingPattern {
        int line;
        int section;
        std::string instrument;
        std::string text;
    };
    struct PendingList {
        int line;
        std::string text;
    };

    bool songKey(int line, std::string_view key, std::string_view value);
    bool instrumentKey(int line, std::string_view key, std::string_view value);
    bool sectionKey(int line, std::string_view key, std::string_view value);
    bool number(int line, std::string_view key, std::string_view value, double lo, double hi, double& out);
    bool arrangement(const PendingList& list, std::vector<int>& out, std::string_view what);
    bool pattern(const PendingPattern& p);

    std::string_view file_;
    std::string* error_;
    Song song_;
    Block block_ = Block::None;
    bool haveName_ = false, haveBpm_ = false;
    std::optional<PendingList> intro_, loop_, hot_;
    std::vector<PendingPattern> patterns_;
    std::vector<bool> sectionHasChords_;
    std::vector<int> sectionLine_;
};

bool Parser::number(int line, std::string_view key, std::string_view value, double lo, double hi, double& out) {
    const auto v = config::parseReal(value);
    if (!v || *v < lo || *v > hi) return fail(line, std::format("{} must be a number from {} to {}", key, lo, hi));
    out = *v;
    return true;
}

bool Parser::songKey(int line, std::string_view key, std::string_view value) {
    double v = 0.0;
    if (key == "name") {
        if (value.empty() || value.size() > 40) return fail(line, "name must be 1 to 40 characters");
        song_.name = std::string(value);
        haveName_ = true;
    } else if (key == "bpm") {
        if (!number(line, key, value, 40, 240, v)) return false;
        song_.bpm = v;
        haveBpm_ = true;
    } else if (key == "steps") {
        if (!number(line, key, value, 4, 32, v)) return false;
        if (v != static_cast<double>(static_cast<int>(v))) return fail(line, "steps must be a whole number");
        song_.stepsPerBar = static_cast<int>(v);
    } else if (key == "swing") {
        if (!number(line, key, value, 0, 0.3, v)) return false;
        song_.swing = static_cast<float>(v);
    } else if (key == "hot_at") {
        if (!number(line, key, value, 0, 1, v)) return false;
        song_.hotAt = static_cast<float>(v);
    } else if (key == "resume") {
        if (value != "yes" && value != "no") return fail(line, "resume must be yes or no");
        song_.resume = value == "yes";
    } else if (key == "intro") {
        intro_ = PendingList{line, std::string(value)};
    } else if (key == "loop") {
        loop_ = PendingList{line, std::string(value)};
    } else if (key == "hot") {
        hot_ = PendingList{line, std::string(value)};
    } else {
        return fail(line, std::format("unknown song key '{}'", key));
    }
    return true;
}

bool Parser::instrumentKey(int line, std::string_view key, std::string_view value) {
    InstrumentDef& ins = song_.instruments.back();
    double v = 0.0;
    if (key == "type") {
        const auto t = instrumentTypeFromName(value);
        if (!t) return fail(line, std::format("unknown instrument type '{}'", value));
        ins.type = *t;
    } else if (key == "level") {
        if (!number(line, key, value, 0, 1.5, v)) return false;
        ins.level = static_cast<float>(v);
    } else if (key == "in") {
        if (!number(line, key, value, 0, 1, v)) return false;
        ins.in = static_cast<float>(v);
        ins.full = std::min(1.0f, ins.in + 0.15f);
    } else if (key == "full") {
        if (!number(line, key, value, 0, 1, v)) return false;
        ins.full = static_cast<float>(v);
    } else if (key == "octave") {
        if (!number(line, key, value, -4, 4, v)) return false;
        if (v != static_cast<double>(static_cast<int>(v))) return fail(line, "octave must be a whole number");
        ins.octave = static_cast<int>(v);
    } else if (key == "decay") {
        if (!number(line, key, value, 0.01, 8, v)) return false;
        ins.decay = static_cast<float>(v);
    } else if (key == "duck") {
        if (!number(line, key, value, 0, 1, v)) return false;
        ins.duck = static_cast<float>(v);
    } else if (key == "glide") {
        if (!number(line, key, value, 0, 0.5, v)) return false;
        ins.glide = static_cast<float>(v);
    } else if (key == "tone") {
        if (!number(line, key, value, 0, 1, v)) return false;
        ins.tone = static_cast<float>(v);
    } else {
        return fail(line, std::format("unknown instrument key '{}'", key));
    }
    return true;
}

bool Parser::sectionKey(int line, std::string_view key, std::string_view value) {
    const int index = static_cast<int>(song_.sections.size()) - 1;
    Section& sec = song_.sections.back();
    if (key == "chords") {
        sec.chords.clear();
        for (std::string_view w : words(value)) {
            int repeat = 1;
            if (const auto star = w.find('*'); star != std::string_view::npos) {
                const auto n = config::parseInteger(w.substr(star + 1));
                if (!n || *n < 1 || *n > kMaxSectionBars) return fail(line, std::format("bad repeat in '{}'", w));
                repeat = static_cast<int>(*n);
                w = w.substr(0, star);
            }
            Chord c;
            if (w == "-") {
                if (sec.chords.empty()) return fail(line, "'-' repeats the previous chord, but there is none yet");
                c = sec.chords.back();
            } else {
                const auto parsed = parseChord(w);
                if (!parsed) return fail(line, std::format("unknown chord '{}'", w));
                c = *parsed;
            }
            for (int i = 0; i < repeat; ++i) sec.chords.push_back(c);
            if (static_cast<int>(sec.chords.size()) > kMaxSectionBars) return fail(line, std::format("a section has at most {} bars", kMaxSectionBars));
        }
        if (sec.chords.empty()) return fail(line, "chords needs at least one chord");
        sectionHasChords_[static_cast<std::size_t>(index)] = true;
        return true;
    }
    // Anything else names an instrument; it is checked once every instrument is known.
    for (const PendingPattern& p : patterns_)
        if (p.section == index && p.instrument == key) return fail(line, std::format("'{}' already has a pattern in this section", key));
    patterns_.push_back({line, index, std::string(key), std::string(value)});
    return true;
}

bool Parser::arrangement(const PendingList& list, std::vector<int>& out, std::string_view what) {
    out.clear();
    for (std::string_view w : words(list.text)) {
        auto it = std::find_if(song_.sections.begin(), song_.sections.end(), [&](const Section& s) { return s.name == w; });
        if (it == song_.sections.end()) return fail(list.line, std::format("{} names an unknown section '{}'", what, w));
        out.push_back(static_cast<int>(it - song_.sections.begin()));
        if (out.size() > kMaxArrangement) return fail(list.line, std::format("{} lists at most {} sections", what, kMaxArrangement));
    }
    return true;
}

bool Parser::pattern(const PendingPattern& p) {
    auto it = std::find_if(song_.instruments.begin(), song_.instruments.end(), [&](const InstrumentDef& d) { return d.name == p.instrument; });
    if (it == song_.instruments.end()) return fail(p.line, std::format("unknown instrument or key '{}'", p.instrument));
    Pattern pat;
    pat.instrument = static_cast<int>(it - song_.instruments.begin());
    const InstrumentType type = it->type;
    const int perBar = song_.stepsPerBar;
    int barSteps = 0;      // steps since the last bar line
    bool barLines = false; // the pattern uses "|"
    auto addStep = [&](const Step& s) {
        pat.steps.push_back(s);
        ++barSteps;
    };
    for (std::string_view w : words(p.text)) {
        if (w == "|") {
            if (barSteps != perBar) return fail(p.line, std::format("a bar has {} steps, not {}", perBar, barSteps));
            barSteps = 0;
            barLines = true;
            continue;
        }
        if (w.front() >= 'A' && w.front() <= 'G') { // a written note
            bool accent = false;
            if (w.back() == '!') {
                accent = true;
                w.remove_suffix(1);
            }
            const auto midi = parseNoteName(w);
            if (!midi) return fail(p.line, std::format("bad note '{}'", w));
            if (drumType(type)) return fail(p.line, std::format("{} is a drum: it takes x, X, . and -", p.instrument));
            addStep({StepKind::Note, static_cast<std::uint8_t>(*midi), accent});
            continue;
        }
        // Compact steps: each character is one step, and "!" accents the step before it.
        for (char c : w) {
            if (c == '!') {
                if (pat.steps.empty() || barSteps == 0) return fail(p.line, "'!' must follow a step");
                pat.steps.back().accent = true;
                continue;
            }
            Step s;
            if (c == '.') {
                s.kind = StepKind::Rest;
            } else if (c == '-') {
                s.kind = StepKind::Hold;
            } else if (c == 'x' || c == 'X') {
                s.kind = StepKind::Hit;
                s.accent = c == 'X';
            } else if (c >= '0' && c <= '9') {
                if (drumType(type)) return fail(p.line, std::format("{} is a drum: it takes x, X, . and -", p.instrument));
                s.kind = StepKind::Tone;
                s.value = static_cast<std::uint8_t>(c - '0');
            } else {
                return fail(p.line, std::format("bad step '{}' in '{}'", c, w));
            }
            addStep(s);
        }
    }
    if (pat.steps.empty()) return fail(p.line, "the pattern is empty");
    if (barLines && barSteps != 0 && barSteps != perBar) return fail(p.line, std::format("a bar has {} steps, not {}", perBar, barSteps));
    const int total = song_.sectionSteps(p.section);
    if (total % static_cast<int>(pat.steps.size()) != 0)
        return fail(p.line, std::format("the pattern's {} steps must divide the section's {} steps", pat.steps.size(), total));
    song_.sections[static_cast<std::size_t>(p.section)].patterns.push_back(std::move(pat));
    return true;
}

std::optional<Song> Parser::run(std::string_view text) {
    int lineNo = 0;
    std::size_t pos = 0;
    while (pos <= text.size()) {
        const std::size_t end = std::min(text.find('\n', pos), text.size());
        std::string_view line = text.substr(pos, end - pos);
        pos = end + 1;
        ++lineNo;
        if (const auto semi = line.find(';'); semi != std::string_view::npos) line = line.substr(0, semi);
        line = trim(line);
        if (line.empty()) {
            if (end >= text.size()) break;
            continue;
        }
        if (line.front() == '[') {
            if (line.back() != ']') return fail(lineNo, "a block header ends with ']'"), std::nullopt;
            const auto parts = words(line.substr(1, line.size() - 2));
            if (parts.empty()) return fail(lineNo, "empty block header"), std::nullopt;
            if (parts[0] == "song" && parts.size() == 1) {
                block_ = Block::Song;
            } else if (parts[0] == "instrument" && parts.size() == 2) {
                for (const InstrumentDef& d : song_.instruments)
                    if (d.name == parts[1]) return fail(lineNo, std::format("instrument '{}' is defined twice", parts[1])), std::nullopt;
                if (static_cast<int>(song_.instruments.size()) >= kMaxInstruments)
                    return fail(lineNo, std::format("a song has at most {} instruments", kMaxInstruments)), std::nullopt;
                song_.instruments.push_back({});
                song_.instruments.back().name = std::string(parts[1]);
                block_ = Block::Instrument;
            } else if (parts[0] == "section" && parts.size() == 2) {
                for (const Section& s : song_.sections)
                    if (s.name == parts[1]) return fail(lineNo, std::format("section '{}' is defined twice", parts[1])), std::nullopt;
                if (static_cast<int>(song_.sections.size()) >= kMaxSections)
                    return fail(lineNo, std::format("a song has at most {} sections", kMaxSections)), std::nullopt;
                song_.sections.push_back({});
                song_.sections.back().name = std::string(parts[1]);
                sectionHasChords_.push_back(false);
                sectionLine_.push_back(lineNo);
                block_ = Block::Section;
            } else {
                return fail(lineNo, std::format("unknown block '{}' (want [song], [instrument NAME] or [section NAME])", line)), std::nullopt;
            }
            continue;
        }
        const auto eq = line.find('=');
        if (eq == std::string_view::npos) return fail(lineNo, "expected key = value"), std::nullopt;
        const std::string_view key = trim(line.substr(0, eq));
        const std::string_view value = trim(line.substr(eq + 1));
        if (key.empty()) return fail(lineNo, "missing key before '='"), std::nullopt;
        bool ok = true;
        switch (block_) {
        case Block::None: ok = fail(lineNo, "a key before any [block]"); break;
        case Block::Song: ok = songKey(lineNo, key, value); break;
        case Block::Instrument: ok = instrumentKey(lineNo, key, value); break;
        case Block::Section: ok = sectionKey(lineNo, key, value); break;
        }
        if (!ok) return std::nullopt;
        if (end >= text.size()) break;
    }
    if (!haveName_) return fail(lineNo, "the [song] block needs a name"), std::nullopt;
    if (!haveBpm_) return fail(lineNo, "the [song] block needs a bpm"), std::nullopt;
    if (song_.instruments.empty()) return fail(lineNo, "a song needs at least one [instrument]"), std::nullopt;
    if (song_.sections.empty()) return fail(lineNo, "a song needs at least one [section]"), std::nullopt;
    for (std::size_t i = 0; i < song_.sections.size(); ++i)
        if (!sectionHasChords_[i]) return fail(sectionLine_[i], std::format("section '{}' needs chords", song_.sections[i].name)), std::nullopt;
    for (const InstrumentDef& d : song_.instruments)
        if (d.full < d.in) return fail(lineNo, std::format("instrument '{}': full must not be below in", d.name)), std::nullopt;
    for (const PendingPattern& p : patterns_)
        if (!pattern(p)) return std::nullopt;
    if (!loop_) return fail(lineNo, "the [song] block needs a loop"), std::nullopt;
    if (!arrangement(*loop_, song_.loop, "loop")) return std::nullopt;
    if (song_.loop.empty()) return fail(loop_->line, "loop needs at least one section"), std::nullopt;
    if (intro_ && !arrangement(*intro_, song_.intro, "intro")) return std::nullopt;
    if (hot_ && !arrangement(*hot_, song_.hot, "hot")) return std::nullopt;
    return std::move(song_);
}

} // namespace

std::string_view instrumentTypeName(InstrumentType t) {
    const int i = static_cast<int>(t);
    return i >= 0 && i < kInstrumentTypeCount ? kTypeNames[i] : std::string_view("?");
}

std::optional<InstrumentType> instrumentTypeFromName(std::string_view name) {
    for (int i = 0; i < kInstrumentTypeCount; ++i)
        if (kTypeNames[i] == name) return static_cast<InstrumentType>(i);
    return std::nullopt;
}

bool sustainedType(InstrumentType t) {
    return t == InstrumentType::Pad || t == InstrumentType::Lead || t == InstrumentType::Sub || t == InstrumentType::Bass;
}

bool drumType(InstrumentType t) {
    return t == InstrumentType::Kick || t == InstrumentType::Snare || t == InstrumentType::Clap || t == InstrumentType::Hat ||
           t == InstrumentType::OpenHat || t == InstrumentType::Sleigh;
}

bool bassType(InstrumentType t) { return t == InstrumentType::Sub || t == InstrumentType::Bass; }

std::optional<Chord> parseChord(std::string_view symbol) {
    std::size_t pos = 0;
    const auto root = pitchClass(symbol, pos);
    if (!root) return std::nullopt;
    std::string_view rest = symbol.substr(pos);
    std::string_view slash;
    if (const auto s = rest.find('/'); s != std::string_view::npos) {
        slash = rest.substr(s + 1);
        rest = rest.substr(0, s);
    }
    const Quality* quality = nullptr;
    for (const Quality& q : kQualities)
        if (rest == q.suffix) {
            quality = &q;
            break;
        }
    if (!quality) return std::nullopt;
    Chord c;
    c.root = *root;
    c.bass = *root;
    c.intervals = quality->intervals;
    c.toneCount = quality->count;
    if (!slash.empty()) {
        std::size_t bp = 0;
        const auto bass = pitchClass(slash, bp);
        if (!bass || bp != slash.size()) return std::nullopt;
        c.bass = *bass;
    } else if (symbol.find('/') != std::string_view::npos) {
        return std::nullopt;
    }
    return c;
}

int chordNote(const Chord& chord, int index, int octave, bool useBass) {
    const int count = std::clamp(chord.toneCount, 1, kMaxChordTones);
    const int i = std::max(0, index);
    const int base = 48 + chord.root + 12 * octave;
    if (useBass && i == 0) {
        // The slash bass sits at or below the root, never above it.
        const int below = (chord.root - chord.bass + 12) % 12;
        return std::clamp(base - below, 0, 127);
    }
    const int note = base + chord.intervals[static_cast<std::size_t>(i % count)] + 12 * (i / count);
    return std::clamp(note, 0, 127);
}

Chord colourChord(const Chord& chord, int mode) {
    if (mode != 1 && mode != 2) return chord;
    Chord c = chord;
    const bool hasFifth = std::find(c.intervals.begin(), c.intervals.begin() + c.toneCount, 7) != c.intervals.begin() + c.toneCount;
    const bool dominant = c.toneCount >= 4 && c.intervals[1] == 4 && c.intervals[3] == 10;
    if (!hasFifth || dominant) return c; // diminished, augmented, suspended-free... and V7 keep their pull
    if (mode == 1 && c.intervals[1] == 4) {
        c.intervals[1] = 3;
        for (int i = 2; i < c.toneCount; ++i)
            if (c.intervals[static_cast<std::size_t>(i)] == 11) c.intervals[static_cast<std::size_t>(i)] = 10; // maj7 -> m7
    } else if (mode == 2 && c.intervals[1] == 3) {
        c.intervals[1] = 4;
        for (int i = 2; i < c.toneCount; ++i)
            if (c.intervals[static_cast<std::size_t>(i)] == 10) c.intervals[static_cast<std::size_t>(i)] = 11; // m7 -> maj7
    }
    return c;
}

int colourNote(int midi, const Chord& written, const Chord& coloured) {
    if (written.intervals[1] == coloured.intervals[1]) return midi;
    const int oldThird = (written.root + written.intervals[1]) % 12;
    const int newThird = (coloured.root + coloured.intervals[1]) % 12;
    if (((midi % 12) + 12) % 12 != oldThird) return midi;
    return std::clamp(midi + (newThird - oldThird + 18) % 12 - 6, 0, 127);
}

int Song::sectionSteps(int section) const {
    if (section < 0 || section >= static_cast<int>(sections.size())) return 0;
    return static_cast<int>(sections[static_cast<std::size_t>(section)].chords.size()) * stepsPerBar;
}

std::optional<Song> parseSong(std::string_view text, std::string_view file, std::string* error) {
    Parser p(file, error);
    return p.run(text);
}

bool mergeOverlay(Song& host, const Song& overlay, float in, float full, std::string* error) {
    auto fail = [&](const std::string& m) {
        if (error) *error = std::format("{} over {}: {}", overlay.name, host.name, m);
        return false;
    };
    if (overlay.sections.empty()) return fail("the overlay has no section");
    if (overlay.stepsPerBar != host.stepsPerBar) return fail("the overlay and the song count different steps per bar");
    if (host.instruments.size() + overlay.instruments.size() > static_cast<std::size_t>(kMaxInstruments))
        return fail(std::format("more than {} instruments together", kMaxInstruments));
    const int offset = static_cast<int>(host.instruments.size());
    for (InstrumentDef d : overlay.instruments) {
        d.name = overlay.name + "." + d.name;
        d.in = in;
        d.full = full;
        host.instruments.push_back(std::move(d));
    }
    const Section& layer = overlay.sections.front();
    for (int s = 0; s < static_cast<int>(host.sections.size()); ++s) {
        const int total = host.sectionSteps(s);
        for (const Pattern& p : layer.patterns) {
            if (total % static_cast<int>(p.steps.size()) != 0)
                return fail(std::format("a {}-step pattern doesn't fit section '{}'", p.steps.size(), host.sections[static_cast<std::size_t>(s)].name));
            Pattern q = p;
            q.instrument += offset;
            host.sections[static_cast<std::size_t>(s)].patterns.push_back(std::move(q));
        }
    }
    return true;
}

} // namespace spindle::audio
