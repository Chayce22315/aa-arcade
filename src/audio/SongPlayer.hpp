#pragma once

#include <cstdint>
#include <vector>

#include "audio/Instrument.hpp"
#include "audio/Song.hpp"

// Plays one Song (docs/MUSIC.md): steps through its intro and loop, triggers its instruments' patterns
// on the chords, fades layers in and out with the intensity, and takes a mode's flavour (tempo, chord
// colour, swing, wobble, bass weight) on the next step. Allocates only in the constructor.
namespace spindle::audio {

struct SongFlavor {
    double bpmScale = 1.0;
    int chords = 0;      // colourChord mode
    float swing = 0.0f;  // added to the song's own swing
    float wobble = 0.0f; // pitch wobble depth (share of the frequency)
    float bass = 1.0f;   // bass weight; above 1 adds a sub-octave
};

class SongPlayer {
public:
    SongPlayer(Song song, double sampleRate);

    // Back to the top of the intro, every voice silenced.
    void restart();
    void setIntensity(float intensity);
    void setFlavor(const SongFlavor& flavor) { pending_ = flavor; }
    float next(); // one sample

    const Song& song() const { return song_; }
    int section() const { return section_; }         // index into song().sections
    int sectionStep() const { return sectionStep_; } // -1 before the first step
    std::uint64_t stepsPlayed() const { return steps_; }
    int sectionsPlayed() const { return sectionsPlayed_; }
    bool inIntro() const { return inIntro_; }
    float layerLevel(int instrument) const;
    float intensity() const { return intensity_; }

private:
    void onStep();
    void nextSection();
    void trigger(std::size_t instrument, const Step& step, const Chord& written, const Chord& coloured);
    float layerTarget(const InstrumentDef& def) const;
    void updateTargets(); // after the intensity or the flavour changes

    Song song_;
    double rate_ = 44100.0;
    std::vector<Instrument> instruments_;
    std::vector<float> levels_;
    std::vector<float> targets_;       // layerTarget() of each instrument, kept up to date
    std::vector<float> duckAmount_;    // each instrument's duck, clamped
    std::vector<std::uint8_t> pitched_; // not a drum: takes the chaos wobble
    // patternFor_[section * instruments + instrument] = index into that section's patterns, or -1.
    std::vector<int> patternFor_;
    std::vector<std::size_t> openHats_;
    double stepClock_ = 0.0, stepLength_ = 1.0;
    int section_ = 0, sectionStep_ = -1, sectionsPlayed_ = 0;
    std::size_t listPos_ = 0;
    bool inIntro_ = false;
    std::uint64_t steps_ = 0;
    float intensity_ = 0.0f;
    SongFlavor flavor_{}, pending_{};
    float smooth_ = 0.001f;
    float duck_ = 0.0f, duckDecay_ = 0.999f;
    double wobblePhase_ = 0.0;
    std::size_t kick_ = static_cast<std::size_t>(-1); // the instrument whose hits drive the sidechain
};

} // namespace spindle::audio
