// The live music (docs/MUSIC.md): the song format and its parser, the instruments, the song player, the
// embedded songs and the music synth that crossfades between them.

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <format>
#include <string>
#include <string_view>
#include <vector>

#include "Test.hpp"
#include "assets/EmbeddedAssets.hpp"
#include "audio/Instrument.hpp"
#include "audio/MusicSynth.hpp"
#include "audio/Song.hpp"
#include "audio/SongPlayer.hpp"

using spindle::audio::Chord;
using spindle::audio::Instrument;
using spindle::audio::InstrumentDef;
using spindle::audio::InstrumentType;
using spindle::audio::MusicFlavor;
using spindle::audio::MusicScene;
using spindle::audio::MusicSynth;
using spindle::audio::MusicTrack;
using spindle::audio::Song;
using spindle::audio::SongFlavor;
using spindle::audio::SongPlayer;
using spindle::audio::StepKind;
namespace audio = spindle::audio;

namespace {

constexpr int kRate = 44100;
constexpr double kLowRate = 8000.0; // for the song player's timing tests: every number stays small
#ifdef NDEBUG
constexpr int kLongRate = kRate; // the long renders, at the game's rate in optimised builds...
#else
constexpr int kLongRate = 11025; // ...and quicker in unoptimised ones (the CI debug job)
#endif

struct Stats {
    float peak = 0.0f;
    double rms = 0.0;
    double mean = 0.0; // a DC offset wastes headroom and thumps when a song starts or stops
    bool finite = true;
};

Stats measure(const std::vector<float>& buf, std::size_t from = 0) {
    Stats s;
    double sum = 0.0, total = 0.0;
    for (std::size_t i = from; i < buf.size(); ++i) {
        const float v = buf[i];
        if (!std::isfinite(v)) s.finite = false;
        s.peak = std::max(s.peak, std::fabs(v));
        sum += static_cast<double>(v) * static_cast<double>(v);
        total += static_cast<double>(v);
    }
    const std::size_t n = buf.size() > from ? buf.size() - from : 0;
    s.rms = n == 0 ? 0.0 : std::sqrt(sum / static_cast<double>(n));
    s.mean = n == 0 ? 0.0 : total / static_cast<double>(n);
    return s;
}

std::vector<float> renderSynth(MusicSynth& m, double seconds, float gain = 1.0f, int rate = kRate) {
    std::vector<float> buf(static_cast<std::size_t>(seconds * rate), 0.0f);
    m.render(buf.data(), static_cast<int>(buf.size()), gain);
    return buf;
}

Stats renderFor(MusicSynth& m, double seconds, float gain = 1.0f, int rate = kRate) { return measure(renderSynth(m, seconds, gain, rate)); }

std::vector<float> play(SongPlayer& p, std::size_t samples) {
    std::vector<float> buf(samples);
    for (float& v : buf) v = p.next();
    return buf;
}

std::vector<float> play(Instrument& ins, double seconds) {
    std::vector<float> buf(static_cast<std::size_t>(seconds * kRate));
    for (float& v : buf) v = ins.next();
    return buf;
}

Song mustParse(std::string_view text) {
    std::string err;
    auto song = audio::parseSong(text, "test.song", &err);
    if (!song) test::fail(__FILE__, __LINE__, "parse failed: " + err);
    REQUIRE(song.has_value());
    return *song;
}

// A small valid song; the error tests swap out one line of it.
constexpr std::string_view kMinimal = "[song]\n"           // 1
                                      "name = t\n"         // 2
                                      "bpm = 120\n"        // 3
                                      "loop = A\n"         // 4
                                      "\n"                 // 5
                                      "[instrument keys]\n" // 6
                                      "type = epiano\n"    // 7
                                      "\n"                 // 8
                                      "[section A]\n"      // 9
                                      "chords = C\n"       // 10
                                      "keys = x...............\n"; // 11

std::string withLine(int line, std::string_view replacement) {
    std::string out;
    int n = 1;
    std::size_t pos = 0;
    while (pos < kMinimal.size()) {
        const std::size_t end = kMinimal.find('\n', pos);
        const std::string_view text = kMinimal.substr(pos, end - pos);
        out += n == line ? replacement : text;
        out += '\n';
        pos = end + 1;
        ++n;
    }
    return out;
}

std::string parseError(const std::string& text) {
    std::string err;
    return audio::parseSong(text, "t.song", &err) ? std::string("<parsed>") : err;
}

std::string sectionName(const SongPlayer& p) { return p.song().sections[static_cast<std::size_t>(p.section())].name; }

// The names of the sections a player goes through, one per section started, over `samples` samples.
std::vector<std::string> sectionsVisited(SongPlayer& p, std::size_t samples) {
    std::vector<std::string> out;
    int seen = -1;
    for (std::size_t i = 0; i < samples; ++i) {
        p.next();
        if (p.sectionsPlayed() != seen) {
            seen = p.sectionsPlayed();
            out.push_back(sectionName(p));
        }
    }
    return out;
}

constexpr MusicTrack kAllTracks[] = {MusicTrack::Title, MusicTrack::Lobby,   MusicTrack::MatchA,   MusicTrack::MatchB, MusicTrack::Boss,
                                     MusicTrack::Tally, MusicTrack::Results, MusicTrack::Practice, MusicTrack::Festive,
                                     MusicTrack::Goodbye};

} // namespace

// ------------------------------------------------------------------ the song format

TEST_CASE(song_parses_every_key_and_step) {
    const Song s = mustParse("; a comment\n"
                             "[song]\n"
                             "name = demo   ; trailing comment\n"
                             "bpm = 100\n"
                             "steps = 8\n"
                             "swing = 0.1\n"
                             "intro = I\n"
                             "loop = A B\n"
                             "hot = A\n"
                             "hot_at = 0.7\n"
                             "resume = yes\n"
                             "[instrument lead]\n"
                             "type = lead\n"
                             "level = 0.8\n"
                             "in = 0.4\n"
                             "octave = 1\n"
                             "decay = 0.3\n"
                             "duck = 0.5\n"
                             "glide = 0.05\n"
                             "tone = 0.9\n"
                             "[instrument kick]\n"
                             "type = kick\n"
                             "in = 0.2\n"
                             "full = 0.6\n"
                             "[section I]\n"
                             "chords = Am\n"
                             "kick = X...x...\n"
                             "[section A]\n"
                             "chords = Am*2 F -\n"
                             "lead = C4 - E4! . 0 1! 2 x | 9 - - - . . . .\n"
                             "[section B]\n"
                             "chords = G/B\n"
                             "kick = x.\n");
    CHECK_EQ(s.name, std::string("demo"));
    CHECK_EQ(s.bpm, 100.0);
    CHECK_EQ(s.stepsPerBar, 8);
    CHECK_NEAR(s.swing, 0.1, 1e-6);
    CHECK_NEAR(s.hotAt, 0.7, 1e-6);
    CHECK(s.resume);
    CHECK_EQ(s.intro, (std::vector<int>{0}));
    CHECK_EQ(s.loop, (std::vector<int>{1, 2}));
    CHECK_EQ(s.hot, (std::vector<int>{1}));
    REQUIRE(s.instruments.size() == 2);
    const InstrumentDef& lead = s.instruments[0];
    CHECK(lead.type == InstrumentType::Lead);
    CHECK_NEAR(lead.level, 0.8, 1e-6);
    CHECK_NEAR(lead.in, 0.4, 1e-6);
    CHECK_NEAR(lead.full, 0.55, 1e-6); // in also sets full, 0.15 above it
    CHECK_EQ(lead.octave, 1);
    CHECK_NEAR(lead.decay, 0.3, 1e-6);
    CHECK_NEAR(lead.duck, 0.5, 1e-6);
    CHECK_NEAR(lead.glide, 0.05, 1e-6);
    CHECK_NEAR(lead.tone, 0.9, 1e-6);
    CHECK_NEAR(s.instruments[1].in, 0.2, 1e-6);
    CHECK_NEAR(s.instruments[1].full, 0.6, 1e-6);
    REQUIRE(s.sections.size() == 3);
    CHECK_EQ(s.sections[1].chords.size(), std::size_t{4}); // Am Am F F
    CHECK(s.sections[1].chords[1] == *audio::parseChord("Am"));
    CHECK(s.sections[1].chords[3] == *audio::parseChord("F"));
    CHECK_EQ(s.sectionSteps(1), 32);
    CHECK_EQ(s.sectionSteps(9), 0);
    REQUIRE(s.sections[1].patterns.size() == 1);
    const auto& steps = s.sections[1].patterns[0].steps;
    REQUIRE(steps.size() == 16);
    CHECK(steps[0].kind == StepKind::Note && steps[0].value == 60 && !steps[0].accent);
    CHECK(steps[1].kind == StepKind::Hold);
    CHECK(steps[2].kind == StepKind::Note && steps[2].value == 64 && steps[2].accent);
    CHECK(steps[3].kind == StepKind::Rest);
    CHECK(steps[4].kind == StepKind::Tone && steps[4].value == 0);
    CHECK(steps[5].kind == StepKind::Tone && steps[5].value == 1 && steps[5].accent);
    CHECK(steps[7].kind == StepKind::Hit && !steps[7].accent);
    CHECK(steps[8].kind == StepKind::Tone && steps[8].value == 9);
    const auto& kick = s.sections[0].patterns[0].steps;
    CHECK(kick[0].kind == StepKind::Hit && kick[0].accent);
    CHECK(kick[4].kind == StepKind::Hit && !kick[4].accent);
    CHECK_EQ(s.sections[2].patterns[0].steps.size(), std::size_t{2}); // a short pattern repeats
}

TEST_CASE(song_errors_name_the_file_and_line) {
    CHECK_EQ(parseError(std::string(kMinimal)), std::string("<parsed>"));
    CHECK_EQ(parseError(withLine(2, "colour = red")), std::string("t.song:2: unknown song key 'colour'"));
    CHECK_EQ(parseError(withLine(3, "bpm = 300")), std::string("t.song:3: bpm must be a number from 40 to 240"));
    CHECK_EQ(parseError(withLine(4, "loop = Z")), std::string("t.song:4: loop names an unknown section 'Z'"));
    CHECK_EQ(parseError(withLine(7, "type = kazoo")), std::string("t.song:7: unknown instrument type 'kazoo'"));
    CHECK_EQ(parseError(withLine(7, "level = loud")), std::string("t.song:7: level must be a number from 0 to 1.5"));
    CHECK_EQ(parseError(withLine(10, "chords = Cx")), std::string("t.song:10: unknown chord 'Cx'"));
    CHECK_EQ(parseError(withLine(10, "chords = - C")), std::string("t.song:10: '-' repeats the previous chord, but there is none yet"));
    CHECK_EQ(parseError(withLine(11, "keys = x......")), std::string("t.song:11: the pattern's 7 steps must divide the section's 16 steps"));
    CHECK_EQ(parseError(withLine(11, "drums = x...")), std::string("t.song:11: unknown instrument or key 'drums'"));
    CHECK_EQ(parseError(withLine(11, "keys = xxxx | xxxx")), std::string("t.song:11: a bar has 16 steps, not 4"));
    CHECK_EQ(parseError(withLine(11, "keys = x?..")), std::string("t.song:11: bad step '?' in 'x?..'"));
    CHECK_EQ(parseError(withLine(11, "keys = H4")), std::string("t.song:11: bad step 'H' in 'H4'"));
    CHECK_EQ(parseError(withLine(11, "keys = C12")), std::string("t.song:11: bad note 'C12'"));
    CHECK_EQ(parseError(withLine(11, "keys = !x")), std::string("t.song:11: '!' must follow a step"));
    CHECK_EQ(parseError(withLine(9, "[section A")), std::string("t.song:9: a block header ends with ']'"));
    CHECK_EQ(parseError(withLine(9, "[chorus]")), std::string("t.song:9: unknown block '[chorus]' (want [song], [instrument NAME] or [section NAME])"));
    CHECK_EQ(parseError(withLine(5, "oops")), std::string("t.song:5: expected key = value"));
    // A drum takes hits only.
    std::string drum = withLine(7, "type = kick");
    CHECK_EQ(parseError(drum), std::string("<parsed>"));
    std::string drumNote = drum;
    drumNote.replace(drumNote.find("x..............."), 16, "C4 - - - - - - - - - - - - - - -");
    CHECK_EQ(parseError(drumNote), std::string("t.song:11: keys is a drum: it takes x, X, . and -"));
    // Whole-song checks name the last line, or the section's own line.
    CHECK(parseError(withLine(4, "")).find("needs a loop") != std::string::npos);
    CHECK(parseError(withLine(10, "")).starts_with("t.song:9: section 'A' needs chords"));
    CHECK_EQ(parseError(withLine(6, "[instrument keys]\ntype = pad\n[instrument keys]")), std::string("t.song:8: instrument 'keys' is defined twice"));
}

TEST_CASE(song_chords_parse_and_voice) {
    const Chord am = *audio::parseChord("Am");
    CHECK_EQ(am.root, 9);
    CHECK_EQ(am.toneCount, 3);
    CHECK_EQ(am.intervals[1], 3);
    const Chord fs = *audio::parseChord("F#m7");
    CHECK_EQ(fs.root, 6);
    CHECK_EQ(fs.toneCount, 4);
    CHECK_EQ(fs.intervals[3], 10);
    const Chord bb = *audio::parseChord("Bbmaj7");
    CHECK_EQ(bb.root, 10);
    CHECK_EQ(bb.intervals[3], 11);
    const Chord cg = *audio::parseChord("C/G");
    CHECK_EQ(cg.root, 0);
    CHECK_EQ(cg.bass, 7);
    CHECK_EQ(audio::parseChord("Dsus4")->intervals[1], 5);
    CHECK_EQ(audio::parseChord("E7")->toneCount, 4);
    CHECK_EQ(audio::parseChord("Gadd9")->intervals[3], 14);
    CHECK_EQ(audio::parseChord("Cm9")->toneCount, 5);
    CHECK(!audio::parseChord("H"));
    CHECK(!audio::parseChord("Cxyz"));
    CHECK(!audio::parseChord("C/"));
    CHECK(!audio::parseChord("C/H"));
    CHECK(!audio::parseChord(""));
    // Voicing: the root sits in C3..B3, tones climb through the chord and into the next octave.
    CHECK_EQ(audio::chordNote(*audio::parseChord("C"), 0, 0), 48);
    CHECK_EQ(audio::chordNote(am, 0, 0), 57);
    CHECK_EQ(audio::chordNote(am, 1, 0), 60);
    CHECK_EQ(audio::chordNote(am, 2, 0), 64);
    CHECK_EQ(audio::chordNote(am, 3, 0), 69);
    CHECK_EQ(audio::chordNote(am, 0, -1), 45);
    CHECK_EQ(audio::chordNote(am, -5, 0), 57);
    CHECK_EQ(audio::chordNote(cg, 0, 0, true), 43);  // the slash bass, below the root
    CHECK_EQ(audio::chordNote(cg, 1, 0, true), 52);  // only tone 0 changes
    CHECK_EQ(audio::chordNote(am, 0, 0, true), 57);  // no slash: the root
    CHECK_EQ(audio::chordNote(am, 40, 4), 127);      // clamped to MIDI
}

TEST_CASE(song_chord_colours_keep_the_melody_on_the_chord) {
    const Chord c = *audio::parseChord("C");
    const Chord cm = audio::colourChord(c, 1);
    CHECK(cm == *audio::parseChord("Cm"));
    CHECK(audio::colourChord(c, 0) == c);
    CHECK(audio::colourChord(c, 7) == c);
    CHECK(audio::colourChord(*audio::parseChord("Am"), 2) == *audio::parseChord("A"));
    CHECK(audio::colourChord(*audio::parseChord("Am7"), 2) == *audio::parseChord("Amaj7"));
    CHECK(audio::colourChord(*audio::parseChord("Fmaj7"), 1) == *audio::parseChord("Fm7"));
    CHECK(audio::colourChord(*audio::parseChord("G7"), 1) == *audio::parseChord("G7")); // a dominant keeps its pull
    CHECK(audio::colourChord(*audio::parseChord("Bdim"), 2) == *audio::parseChord("Bdim"));
    CHECK(audio::colourChord(*audio::parseChord("Am"), 1) == *audio::parseChord("Am")); // already dark
    // A written E over C turned Cm moves to Eb; other notes stay.
    CHECK_EQ(audio::colourNote(64, c, cm), 63);
    CHECK_EQ(audio::colourNote(76, c, cm), 75);
    CHECK_EQ(audio::colourNote(67, c, cm), 67);
    CHECK_EQ(audio::colourNote(64, c, c), 64);
    const Chord am = *audio::parseChord("Am");
    CHECK_EQ(audio::colourNote(60, am, audio::colourChord(am, 2)), 61); // C over Am turned A becomes C#
}

TEST_CASE(song_overlay_merges_into_every_section) {
    Song host = mustParse("[song]\nname = host\nbpm = 120\nsteps = 4\nloop = A B\n"
                          "[instrument keys]\ntype = epiano\n"
                          "[section A]\nchords = C F\nkeys = x...\n"
                          "[section B]\nchords = G\n");
    const Song layer = mustParse("[song]\nname = glow\nbpm = 120\nsteps = 4\nloop = L\n"
                                 "[instrument bell]\ntype = bell\nlevel = 0.4\n"
                                 "[section L]\nchords = C\nbell = 0.1.\n");
    std::string err;
    REQUIRE(audio::mergeOverlay(host, layer, 0.9f, 1.0f, &err));
    REQUIRE(host.instruments.size() == 2);
    CHECK_EQ(host.instruments[1].name, std::string("glow.bell"));
    CHECK_NEAR(host.instruments[1].in, 0.9, 1e-6);
    CHECK_NEAR(host.instruments[1].full, 1.0, 1e-6);
    CHECK_NEAR(host.instruments[1].level, 0.4, 1e-6);
    for (const auto& sec : host.sections) {
        const auto it = std::find_if(sec.patterns.begin(), sec.patterns.end(), [](const audio::Pattern& p) { return p.instrument == 1; });
        CHECK(it != sec.patterns.end());
    }
    // An overlay whose bars don't fit is refused.
    const Song odd = mustParse("[song]\nname = odd\nbpm = 120\nsteps = 8\nloop = L\n"
                               "[instrument bell]\ntype = bell\n[section L]\nchords = C\nbell = 0.1.0.1.\n");
    CHECK(!audio::mergeOverlay(host, odd, 0.9f, 1.0f, &err));
    CHECK(!err.empty());
}

// ------------------------------------------------------------------ instruments

TEST_CASE(instruments_fast_sine_matches_std_sin) {
    double worst = 0.0;
    for (int i = -4000; i <= 4000; ++i) {
        const double phase = i / 997.0; // across several cycles, both signs
        worst = std::max(worst, std::fabs(static_cast<double>(audio::sineCycles(phase)) - std::sin(2.0 * 3.14159265358979323846 * phase)));
    }
    CHECK(worst < 2e-5);
    CHECK_NEAR(audio::sineCycles(0.25), 1.0, 1e-5);
    CHECK_NEAR(audio::sineCycles(0.75), -1.0, 1e-5);
    CHECK_NEAR(audio::sineCycles(123456.5), 0.0, 1e-5);
}

TEST_CASE(instruments_sound_and_fall_silent) {
    for (int t = 0; t < audio::kInstrumentTypeCount; ++t) {
        InstrumentDef def;
        def.type = static_cast<InstrumentType>(t);
        def.name = std::string(audio::instrumentTypeName(def.type));
        CHECK(audio::instrumentTypeFromName(def.name) == def.type);
        Instrument ins(def, kRate, 7u);
        if (audio::drumType(def.type))
            ins.hit(1.0f);
        else
            ins.noteOn(audio::bassType(def.type) ? 36 : 60, 1.0f);
        const Stats attack = measure(play(ins, 0.4));
        CHECK(attack.finite);
        CHECK(attack.peak > 0.01f);
        CHECK(attack.peak < 1.5f);
        if (audio::sustainedType(def.type)) {
            const Stats held = measure(play(ins, 1.5), static_cast<std::size_t>(0.5 * kRate));
            CHECK(held.rms > 0.001); // a held note keeps sounding
            CHECK(std::fabs(held.mean) < 0.1 * held.rms); // ...around zero
            CHECK(ins.activeVoices() == 1);
        }
        ins.release();
        const auto tail = play(ins, 8.0);
        CHECK(measure(tail).finite);
        CHECK(measure(tail, tail.size() - kRate / 10).peak < 1e-4f);
        CHECK_EQ(ins.activeVoices(), 0);
        if (ins.activeVoices() != 0) test::fail(__FILE__, __LINE__, "still sounding: " + def.name);
    }
    CHECK(!audio::instrumentTypeFromName("kazoo"));
    CHECK_EQ(audio::instrumentTypeName(static_cast<InstrumentType>(99)), std::string_view("?"));
}

TEST_CASE(instruments_ring_on_and_share_their_voices) {
    InstrumentDef def;
    def.type = InstrumentType::EPiano;
    Instrument keys(def, kRate, 1u);
    const int chord[5] = {48, 52, 55, 59, 62};
    keys.chordOn(chord, 5, 0.8f);
    CHECK_EQ(keys.activeVoices(), 5);
    for (int i = 0; i < 10; ++i) keys.noteOn(60 + i, 0.8f);
    CHECK(keys.activeVoices() <= Instrument::kMaxVoices);
    // A struck note rings out by itself.
    play(keys, 10.0);
    CHECK_EQ(keys.activeVoices(), 0);
    def.type = InstrumentType::Lead;
    Instrument lead(def, kRate, 1u);
    lead.chordOn(chord, 3, 0.8f);
    CHECK_EQ(lead.activeVoices(), 1); // a mono lead plays one note
    lead.silence();
    CHECK_EQ(lead.activeVoices(), 0);
    // A closed hat chokes an open one.
    def.type = InstrumentType::OpenHat;
    Instrument ohat(def, kRate, 1u);
    ohat.hit(1.0f);
    play(ohat, 0.01);
    ohat.choke();
    play(ohat, 0.3);
    CHECK_EQ(ohat.activeVoices(), 0);
    // Wobble and the sub-octave stay finite.
    def.type = InstrumentType::Bass;
    Instrument bass(def, kRate, 1u);
    bass.setSubOctave(1.0f);
    bass.setBend(1.02);
    bass.noteOn(28, 1.0f);
    const Stats s = measure(play(bass, 1.0));
    CHECK(s.finite);
    CHECK(s.peak > 0.01f);
}

// ------------------------------------------------------------------ the song player

namespace {

constexpr std::string_view kArrangement = "[song]\nname = arr\nbpm = 120\nsteps = 4\n"
                                          "intro = I\nloop = A B\nhot = H\nhot_at = 0.8\n"
                                          "[instrument keys]\ntype = epiano\n"
                                          "[section I]\nchords = C\nkeys = x...\n"
                                          "[section A]\nchords = F G\nkeys = x.x.\n"
                                          "[section B]\nchords = Am\nkeys = x...\n"
                                          "[section H]\nchords = C\nkeys = xxxx\n";
constexpr std::size_t kArrStep = 4000; // 120 bpm, a step per beat, at 8000 Hz

} // namespace

TEST_CASE(song_player_plays_the_intro_once_then_loops) {
    SongPlayer p(mustParse(kArrangement), kLowRate);
    p.setIntensity(0.3f);
    CHECK(p.inIntro());
    // I (4 steps), A (8), B (4), A, B.
    const auto seq = sectionsVisited(p, kArrStep * (4 + 8 + 4 + 8 + 4));
    CHECK_EQ(seq, (std::vector<std::string>{"I", "A", "B", "A", "B"}));
    CHECK(!p.inIntro());
    CHECK_EQ(p.stepsPlayed(), std::uint64_t{28});
    p.restart();
    CHECK(p.inIntro());
    CHECK_EQ(p.stepsPlayed(), std::uint64_t{0});
    CHECK_EQ(sectionName(p), std::string("I"));
}

TEST_CASE(song_player_switches_to_the_hot_loop_at_section_boundaries) {
    SongPlayer p(mustParse(kArrangement), kLowRate);
    p.setIntensity(1.0f);
    CHECK_EQ(sectionsVisited(p, kArrStep * 12), (std::vector<std::string>{"I", "H", "H"})); // the intro still plays first
    // Cooling down mid-section keeps the section going; the loop comes back at the next boundary.
    play(p, kArrStep * 2 + 1);
    CHECK_EQ(sectionName(p), std::string("H"));
    p.setIntensity(0.2f);
    play(p, kArrStep);
    CHECK_EQ(sectionName(p), std::string("H"));
    play(p, kArrStep);
    CHECK(sectionName(p) == "A" || sectionName(p) == "B");
}

TEST_CASE(song_player_keeps_time_with_swing_and_tempo) {
    // 120 bpm, 16 steps a bar, swing 0.25: a bar is exactly 88200 samples at 44.1 kHz.
    const Song song = mustParse("[song]\nname = time\nbpm = 120\nswing = 0.25\nloop = A\n"
                                "[instrument hat]\ntype = hat\n[section A]\nchords = C\nhat = x\n");
    {
        SongPlayer p(song, kRate);
        play(p, 88200 - 2);
        CHECK_EQ(p.stepsPlayed(), std::uint64_t{16});
        play(p, 4);
        CHECK_EQ(p.stepsPlayed(), std::uint64_t{17});
        play(p, 3 * 88200 - 4);
        CHECK_EQ(p.stepsPlayed(), std::uint64_t{64});
        play(p, 4);
        CHECK_EQ(p.stepsPlayed(), std::uint64_t{65});
    }
    {
        // A flavour at 1.25x the tempo: a bar is 70560 samples, swing or not.
        SongPlayer p(song, kRate);
        SongFlavor f;
        f.bpmScale = 1.25;
        p.setFlavor(f);
        play(p, 4 * 70560 - 2);
        CHECK_EQ(p.stepsPlayed(), std::uint64_t{64});
        play(p, 4);
        CHECK_EQ(p.stepsPlayed(), std::uint64_t{65});
    }
    {
        // The swung steps alternate long and short.
        SongPlayer p(song, kRate);
        play(p, 6891);
        CHECK_EQ(p.stepsPlayed(), std::uint64_t{1}); // the first step is 6890.625 samples long
        play(p, 1);
        CHECK_EQ(p.stepsPlayed(), std::uint64_t{2});
    }
}

TEST_CASE(song_player_releases_layers_that_sit_a_section_out) {
    SongPlayer p(mustParse("[song]\nname = rel\nbpm = 120\nsteps = 4\nloop = A B\n"
                           "[instrument pad]\ntype = pad\n[instrument keys]\ntype = epiano\n"
                           "[section A]\nchords = C\npad = x---\nkeys = x---\n"
                           "[section B]\nchords = C*2\n"),
                 kLowRate);
    const auto a = play(p, kArrStep * 4);
    CHECK(measure(a).rms > 0.005);
    const auto b = play(p, kArrStep * 8);
    CHECK_EQ(sectionName(p), std::string("B"));
    CHECK(measure(b, b.size() - kArrStep * 2).peak < 1e-4f);
}

TEST_CASE(song_player_layers_follow_intensity_and_bass_weight) {
    const Song song = mustParse("[song]\nname = layers\nbpm = 120\nsteps = 4\nloop = A\n"
                                "[instrument pad]\ntype = pad\nlevel = 0.6\n"
                                "[instrument lead]\ntype = lead\nlevel = 0.8\nin = 0.5\nfull = 0.7\n"
                                "[instrument bass]\ntype = bass\nlevel = 1.0\n"
                                "[section A]\nchords = Am\npad = x---\nlead = 2---\nbass = 0---\n");
    SongPlayer p(song, kLowRate);
    CHECK_NEAR(p.layerLevel(0), 0.6, 1e-6); // always in
    CHECK_NEAR(p.layerLevel(1), 0.0, 1e-6);
    CHECK_NEAR(p.layerLevel(99), 0.0, 1e-6);
    p.setIntensity(0.6f);
    play(p, 3 * 8000);
    CHECK_NEAR(p.layerLevel(1), 0.4, 0.01); // halfway in
    p.setIntensity(1.0f);
    play(p, 3 * 8000);
    CHECK_NEAR(p.layerLevel(1), 0.8, 0.01);
    p.setIntensity(std::nanf(""));
    CHECK_EQ(p.intensity(), 0.0f);
    SongFlavor light;
    light.bass = 0.5f;
    p.setFlavor(light);
    play(p, 3 * 8000);
    CHECK_NEAR(p.layerLevel(2), 0.5, 0.01);
}

TEST_CASE(song_player_kick_ducks_the_layers_and_is_deterministic) {
    auto make = [](const char* duck) {
        return mustParse(std::string("[song]\nname = duck\nbpm = 120\nsteps = 4\nloop = A\n"
                                     "[instrument pad]\ntype = pad\nduck = ") +
                         duck +
                         "\n[instrument kick]\ntype = kick\nlevel = 0.01\n"
                         "[section A]\nchords = C\npad = x---\nkick = xxxx\n");
    };
    SongPlayer ducked(make("1"), kRate), dry(make("0"), kRate);
    const auto x = play(ducked, 4 * kRate);
    const auto y = play(dry, 4 * kRate);
    CHECK(measure(x, kRate).rms < 0.9 * measure(y, kRate).rms);
    SongPlayer again(make("1"), kRate);
    CHECK(play(again, 4 * kRate) == x);
}

// ------------------------------------------------------------------ the embedded songs

TEST_CASE(music_every_song_loads) {
    for (const auto& file : spindle::assets::embeddedFiles()) {
        const std::string_view path = file.path;
        if (!path.starts_with("music/") || !path.ends_with(".song")) continue;
        std::string err;
        const auto text = spindle::assets::embeddedText(path);
        REQUIRE(text.has_value());
        CHECK(audio::parseSong(*text, path, &err).has_value());
        if (!err.empty()) test::fail(__FILE__, __LINE__, err);
    }
    for (MusicTrack t : kAllTracks) {
        std::string err;
        const auto song = audio::loadMusicTrack(t, &err);
        CHECK(song.has_value());
        if (!song) {
            test::fail(__FILE__, __LINE__, err);
            continue;
        }
        CHECK(!audio::musicTrackFile(t).empty());
        CHECK(!audio::musicTrackLabel(t).empty());
        const bool layered = t == MusicTrack::MatchA || t == MusicTrack::MatchB || t == MusicTrack::Boss;
        const bool hasLayer = std::any_of(song->instruments.begin(), song->instruments.end(),
                                          [](const InstrumentDef& d) { return d.name.starts_with("spindle."); });
        CHECK_EQ(hasLayer, layered);
    }
    MusicSynth m(kRate);
    CHECK(m.loadErrors().empty());
    for (MusicTrack t : kAllTracks) CHECK(m.player(t) != nullptr);
    CHECK(!audio::loadMusicTrack(static_cast<MusicTrack>(42)));
}

TEST_CASE(music_scenes_pick_their_songs) {
    CHECK(!audio::musicTrackFor(MusicScene::Off, false));
    CHECK(audio::musicTrackFor(MusicScene::Attract, false) == MusicTrack::Title);
    CHECK(audio::musicTrackFor(MusicScene::Lobby, false) == MusicTrack::Lobby);
    CHECK(audio::musicTrackFor(MusicScene::Match, false) == MusicTrack::MatchA);
    CHECK(audio::musicTrackFor(MusicScene::Match, true) == MusicTrack::MatchB);
    CHECK(audio::musicTrackFor(MusicScene::Boss, true) == MusicTrack::Boss);
    CHECK(audio::musicTrackFor(MusicScene::Tally, false) == MusicTrack::Tally);
    CHECK(audio::musicTrackFor(MusicScene::Results, false) == MusicTrack::Results);
    CHECK(audio::musicTrackFor(MusicScene::Practice, false) == MusicTrack::Practice);
    CHECK(audio::musicTrackFor(MusicScene::Festive, false) == MusicTrack::Festive);
    CHECK(audio::musicTrackFor(MusicScene::Credits, false) == MusicTrack::Goodbye);
    // The jukebox reaches every song.
    std::vector<bool> reached(audio::kMusicTrackCount, false);
    for (const auto& j : audio::jukeboxTracks()) {
        CHECK(!j.label.empty());
        const auto t = audio::musicTrackFor(j.scene, j.late);
        REQUIRE(t.has_value());
        reached[static_cast<std::size_t>(*t)] = true;
    }
    CHECK(std::all_of(reached.begin(), reached.end(), [](bool b) { return b; }));
}

TEST_CASE(music_every_song_renders_thirty_seconds_finite_and_unclipped) {
    struct Cue {
        MusicScene scene;
        float intensity;
        bool late;
    };
    // The match songs at full SPINDLE intensity: every layer, the hot loop and the SPINDLE layer.
    for (const Cue c : {Cue{MusicScene::Title, 0.0f, false}, Cue{MusicScene::Lobby, 0.0f, false}, Cue{MusicScene::Match, 1.0f, false},
                        Cue{MusicScene::Match, 1.0f, true}, Cue{MusicScene::Boss, 1.0f, false}, Cue{MusicScene::Tally, 0.0f, false},
                        Cue{MusicScene::Results, 0.0f, false}, Cue{MusicScene::Practice, 0.0f, false}, Cue{MusicScene::Festive, 0.0f, false},
                        Cue{MusicScene::Credits, 0.0f, false}}) {
        MusicSynth m(kLongRate);
        m.setCue(c.scene, c.intensity, c.late);
        const Stats s = renderFor(m, 30.0, 1.0f, kLongRate);
        CHECK(s.finite);
        CHECK(s.peak < 1.0f);
        CHECK(s.rms > 0.02); // audible
        CHECK(std::fabs(s.mean) < 0.004);
        if (!(s.peak < 1.0f) || !(s.rms > 0.02) || !(std::fabs(s.mean) < 0.004))
            test::fail(__FILE__, __LINE__, std::format("{}: peak {} rms {} dc {}", audio::musicTrackLabel(*m.track()), s.peak, s.rms, s.mean));
    }
}

TEST_CASE(music_builds_up_with_intensity) {
    MusicSynth calm(kRate), hot(kRate), spindle(kRate);
    calm.setCue(MusicScene::Match, 0.0f);
    hot.setCue(MusicScene::Match, audio::kOnFireIntensity);
    spindle.setCue(MusicScene::Match, audio::kSpindleIntensity);
    for (MusicSynth* m : {&calm, &hot, &spindle}) renderFor(*m, 2.0); // let the layers fade in
    CHECK(renderFor(hot, 8.0).rms > 1.5 * renderFor(calm, 8.0).rms);
    // Only SPINDLE brings in the SPINDLE layer.
    const SongPlayer* hp = hot.player(MusicTrack::MatchA);
    const SongPlayer* sp = spindle.player(MusicTrack::MatchA);
    REQUIRE(hp && sp);
    float hotLayer = 0.0f, spindleLayer = 0.0f;
    for (std::size_t i = 0; i < sp->song().instruments.size(); ++i)
        if (sp->song().instruments[i].name.starts_with("spindle.")) {
            hotLayer += hp->layerLevel(static_cast<int>(i));
            spindleLayer += sp->layerLevel(static_cast<int>(i));
        }
    CHECK(hotLayer < 1e-3f);
    CHECK(spindleLayer > 0.5f);
    // On fire plays the hot loop.
    const std::string section = hp->song().sections[static_cast<std::size_t>(hp->section())].name;
    CHECK(std::find(hp->song().hot.begin(), hp->song().hot.end(), hp->section()) != hp->song().hot.end());
    CHECK(!section.empty());
}

TEST_CASE(music_is_deterministic) {
    MusicSynth a(kRate), b(kRate);
    a.setCue(MusicScene::Match, 0.9f);
    b.setCue(MusicScene::Match, 0.9f);
    CHECK(renderSynth(a, 1.5) == renderSynth(b, 1.5));
}

TEST_CASE(music_fades_out_and_honours_gain) {
    MusicSynth m(kRate);
    m.setCue(MusicScene::Match, 1.0f);
    renderFor(m, 3.0);
    m.setCue(MusicScene::Off, 0.0f);
    CHECK(!m.track());
    renderFor(m, 4.0);
    CHECK(renderFor(m, 1.0).peak < 0.002f);
    MusicSynth q(kRate);
    q.setCue(MusicScene::Match, 1.0f);
    CHECK(renderFor(q, 3.0, 0.0f).peak == 0.0f);
    CHECK(renderFor(q, 3.0, std::nanf("")).peak == 0.0f);
    std::vector<float> one(16, 0.25f);
    q.render(one.data(), 0, 1.0f);
    q.render(nullptr, 16, 1.0f);
    CHECK(one[0] == 0.25f); // nothing rendered, nothing touched
    MusicSynth silent(kRate);
    CHECK(renderFor(silent, 1.0).peak == 0.0f); // no cue yet: silence
}

TEST_CASE(music_crossfades_and_match_songs_pick_up_where_they_left_off) {
    MusicSynth m(kRate);
    m.setCue(MusicScene::Title, 0.0f);
    renderFor(m, 2.0);
    m.setCue(MusicScene::Match, 0.5f);
    CHECK(m.track() == MusicTrack::MatchA);
    renderFor(m, 3.0);
    CHECK(m.mix(MusicTrack::MatchA) > 0.99f);
    CHECK(m.mix(MusicTrack::Title) < 0.01f);
    const SongPlayer* match = m.player(MusicTrack::MatchA);
    const SongPlayer* title = m.player(MusicTrack::Title);
    REQUIRE(match && title);
    // The tally screen: match A fades out and waits.
    m.setCue(MusicScene::Tally, 0.0f);
    renderFor(m, 4.0);
    const auto paused = match->stepsPlayed();
    renderFor(m, 1.0);
    CHECK_EQ(match->stepsPlayed(), paused);
    CHECK(paused > 0);
    // Back to the match: it carries on from there (resume = yes).
    m.setCue(MusicScene::Match, 0.5f);
    renderFor(m, 0.5);
    CHECK(match->stepsPlayed() > paused);
    // The title song starts over when it comes back from silence.
    const auto titleSteps = title->stepsPlayed();
    CHECK(titleSteps > 8);
    m.setCue(MusicScene::Title, 0.0f);
    renderFor(m, 0.1);
    CHECK(title->stepsPlayed() < 4);
    CHECK(title->inIntro() || title->song().intro.empty());
    // Round 10 and on: match B.
    m.setCue(MusicScene::Match, 0.5f, true);
    CHECK(m.track() == MusicTrack::MatchB);
}

TEST_CASE(music_flavours_stay_finite_unclipped_and_in_time) {
    for (int f = 0; f < audio::kMusicFlavorCount; ++f)
        for (MusicScene scene : {MusicScene::Title, MusicScene::Match}) {
            MusicSynth m(kLongRate);
            m.setFlavor(static_cast<MusicFlavor>(f));
            m.setCue(scene, 1.0f);
            const Stats s = renderFor(m, 8.0, 1.0f, kLongRate);
            CHECK(s.finite);
            CHECK(s.peak < 1.0f);
            CHECK(s.rms > 0.02);
        }
    MusicSynth normal(kRate), blitz(kRate);
    blitz.setFlavor(MusicFlavor::Blitz);
    normal.setCue(MusicScene::Title, 0.0f);
    blitz.setCue(MusicScene::Title, 0.0f);
    renderFor(normal, 4.0);
    renderFor(blitz, 4.0);
    CHECK(blitz.player(MusicTrack::Title)->stepsPlayed() > normal.player(MusicTrack::Title)->stepsPlayed()); // faster
    MusicSynth a(kRate), b(kRate);
    b.setFlavor(MusicFlavor::Daily);
    a.setCue(MusicScene::Match, 0.6f);
    b.setCue(MusicScene::Match, 0.6f);
    CHECK(renderSynth(a, 1.0) != renderSynth(b, 1.0));
    MusicSynth odd(kRate);
    odd.setFlavor(static_cast<MusicFlavor>(99));
    CHECK(odd.flavor() == MusicFlavor::Normal);
}

TEST_CASE(music_has_no_jump_at_the_loop_point) {
    // Play each song once through its intro and loop, and on past the point where the loop starts over.
    // In time: the loop comes round exactly when its steps add up to it (no gap, no doubled step).
    // In sound: with the noisy instruments (drums, plucks) muted, the biggest step between two samples
    // around the loop point is no bigger than the song's biggest anywhere else (a voice cut short or
    // started over there would click).
    constexpr double kRateHere = 11025.0; // a long render, so a low rate
    constexpr auto kWindow = static_cast<std::size_t>(kRateHere * 0.02); // 20 ms each side of the loop point
    for (MusicTrack t : kAllTracks) {
        auto song = audio::loadMusicTrack(t);
        REQUIRE(song.has_value());
        for (InstrumentDef& d : song->instruments)
            if (audio::drumType(d.type) || d.type == InstrumentType::Pluck) d.level = 0.0f;
        int passSteps = 0;
        for (int sec : song->intro) passSteps += song->sectionSteps(sec);
        for (int sec : song->loop) passSteps += song->sectionSteps(sec);
        const double samplesPerStep = kRateHere * 60.0 / (song->bpm * song->stepsPerBar / 4.0);
        const int sections = static_cast<int>(song->intro.size() + song->loop.size());
        SongPlayer p(std::move(*song), kRateHere);
        p.setIntensity(0.6f);
        std::vector<float> buf;
        buf.reserve(static_cast<std::size_t>(kRateHere * 120.0));
        std::size_t wrap = 0;
        while (buf.size() < static_cast<std::size_t>(kRateHere * 240.0)) {
            buf.push_back(p.next());
            if (wrap == 0 && p.sectionsPlayed() == sections) wrap = buf.size() - 1;
            if (wrap != 0 && buf.size() > wrap + kWindow) break;
        }
        REQUIRE(wrap > kWindow);
        CHECK(p.song().sections[static_cast<std::size_t>(p.section())].name ==
              p.song().sections[static_cast<std::size_t>(p.song().loop.front())].name);
        CHECK_NEAR(static_cast<double>(wrap), passSteps * samplesPerStep, 1.0);
        float around = 0.0f, elsewhere = 0.0f;
        for (std::size_t i = 1; i < buf.size(); ++i) {
            const float d = std::fabs(buf[i] - buf[i - 1]);
            if (i + kWindow >= wrap && i <= wrap + kWindow)
                around = std::max(around, d);
            else
                elsewhere = std::max(elsewhere, d);
        }
        CHECK(measure(buf).finite);
        CHECK(around <= elsewhere);
        if (!(around <= elsewhere))
            test::fail(__FILE__, __LINE__, std::format("{}: {} at the loop point, {} elsewhere", audio::musicTrackLabel(t), around, elsewhere));
    }
}

TEST_CASE(music_renders_well_inside_real_time) {
    // The heaviest moment: match A at SPINDLE intensity crossfading into the boss song (two songs, every
    // layer). The bound is generous: a debug build on a busy CI runner must still pass.
    MusicSynth m(kRate);
    m.setCue(MusicScene::Match, audio::kSpindleIntensity);
    renderFor(m, 0.5);
    m.setCue(MusicScene::Boss, audio::kSpindleIntensity);
    constexpr double kSeconds = 10.0;
    std::vector<float> buf(static_cast<std::size_t>(kSeconds * kRate), 0.0f);
    const auto start = std::chrono::steady_clock::now();
    constexpr int kBlock = 512; // the size of a typical audio callback
    for (std::size_t i = 0; i < buf.size(); i += kBlock) {
        if (i == static_cast<std::size_t>(0.2 * kRate)) m.setCue(MusicScene::Match, audio::kSpindleIntensity); // keep both sounding
        m.render(buf.data() + i, static_cast<int>(std::min<std::size_t>(kBlock, buf.size() - i)), 1.0f);
    }
    const double wall = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    const double factor = kSeconds / std::max(wall, 1e-6);
    std::printf("    music: %.1f s of audio in %.3f s (%.0fx real time)\n", kSeconds, wall, factor);
    CHECK(factor > 2.0);
}
