#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// A song for the live music (docs/MUSIC.md): instruments, sections of bars with one chord per bar, and
// per-instrument step patterns that play chord tones, whole chords, drum hits or written notes. Parsed
// from the embedded data/music/*.song text files. Pure data and parsing: no audio, no SDL.
namespace spindle::audio {

enum class InstrumentType { EPiano, Bell, Lead, Pluck, Pad, Sub, Bass, Kick, Snare, Clap, Hat, OpenHat, Sleigh };
inline constexpr int kInstrumentTypeCount = 13;
std::string_view instrumentTypeName(InstrumentType t);
std::optional<InstrumentType> instrumentTypeFromName(std::string_view name);
// Held notes (pad, lead, sub, bass) sound until a rest or the next note; the rest are struck.
bool sustainedType(InstrumentType t);
bool drumType(InstrumentType t);
// The bass instruments: their chord tone 0 is the chord's slash bass, and a mode's bass weight scales them.
bool bassType(InstrumentType t);

inline constexpr int kMaxChordTones = 5;

struct Chord {
    int root = 0; // pitch class 0..11 (C = 0)
    int bass = 0; // pitch class of the bass note (the root unless written as a slash chord)
    std::array<int, kMaxChordTones> intervals{0, 4, 7, 0, 0}; // semitones above the root
    int toneCount = 3;
    bool operator==(const Chord&) const = default;
};
// "Am", "F#m7", "Bbmaj7", "C/G", "Dsus4", "E7", "Gadd9"... nullopt if the symbol isn't one we know.
std::optional<Chord> parseChord(std::string_view symbol);
// MIDI note of chord tone `index` (0 = the root, then up through the chord's tones and on into the
// next octaves). The root sits in C3..B3 (MIDI 48..59), moved by `octave` octaves. useBass: tone 0 is
// the slash bass instead of the root.
int chordNote(const Chord& chord, int index, int octave, bool useBass = false);

// A mode's colour on the chords (MusicFlavor chords): 0 = as written, 1 = darker (major chords turn
// minor), 2 = brighter (minor chords turn major). Dominant sevenths and diminished chords stay as they
// are, so cadences still pull home.
Chord colourChord(const Chord& chord, int mode);
// A written note under a coloured chord: when colouring moved the chord's third, the note on the old
// third moves with it (so the melody never rubs against the new chord).
int colourNote(int midi, const Chord& written, const Chord& coloured);

enum class StepKind : std::uint8_t {
    Rest, // "." releases a held note
    Hold, // "-" keeps the previous note sounding
    Hit,  // "x": a drum hit, the whole chord, or the root on a single-note instrument
    Tone, // "0".."9": that chord tone
    Note  // "C4", "F#3", "Bb5": a written note
};

struct Step {
    StepKind kind = StepKind::Rest;
    std::uint8_t value = 0; // Tone: the chord tone index; Note: the MIDI note
    bool accent = false;    // "X" or a trailing "!"
    bool operator==(const Step&) const = default;
};

struct InstrumentDef {
    std::string name;
    InstrumentType type = InstrumentType::EPiano;
    float level = 0.5f;  // 0..1.5
    float in = 0.0f;     // the intensity where this layer starts to come in
    float full = 0.15f;  // ...and where it is fully in
    int octave = 0;      // shifts chord tones by whole octaves (-4..4)
    float decay = 0.0f;  // seconds; 0 = the type's own default
    float duck = 0.0f;   // 0..1: how far the kick's sidechain pulls this layer down
    float glide = 0.0f;  // seconds of portamento between notes (lead, sub, bass)
    float tone = 0.5f;   // 0..1 brightness (filter cutoff, FM depth)
};

struct Pattern {
    int instrument = 0; // index into Song::instruments
    std::vector<Step> steps;
};

struct Section {
    std::string name;
    std::vector<Chord> chords; // one per bar
    std::vector<Pattern> patterns;
};

struct Song {
    std::string name;
    double bpm = 120.0;
    int stepsPerBar = 16;
    float swing = 0.0f;
    std::vector<int> intro; // sections played once when the song starts
    std::vector<int> loop;  // then these, in order, for ever
    std::vector<int> hot;   // while the intensity is at least hotAt, these replace `loop`
    float hotAt = 0.85f;
    bool resume = false; // coming back after a fade picks up where it left off (else it starts over)
    std::vector<InstrumentDef> instruments;
    std::vector<Section> sections;

    int sectionSteps(int section) const;
};

inline constexpr int kMaxInstruments = 20;
inline constexpr int kMaxSections = 24;
inline constexpr int kMaxSectionBars = 32;
inline constexpr std::size_t kMaxArrangement = 64;

// Parses a .song text. Errors name the file and the line ("music/title.song:12: ...").
std::optional<Song> parseSong(std::string_view text, std::string_view file, std::string* error = nullptr);

// Lays an overlay song's instruments over every section of `host`, following the host's own chords
// (the SPINDLE layer over the match songs). The overlay's patterns come from its first section and
// must fit the host's bars. The layer comes in between intensity `in` and `full`.
bool mergeOverlay(Song& host, const Song& overlay, float in, float full, std::string* error = nullptr);

} // namespace spindle::audio
