#pragma once

#include <array>
#include <cstdint>
#include <vector>

#include "audio/Song.hpp"

// One instrument of the live music (docs/MUSIC.md "Instruments"): a small fixed pool of voices that
// render sample by sample. Everything it needs is allocated in the constructor, so the audio callback
// never allocates. Pure code: the tests render it without a device.
namespace spindle::audio {

// sin(2 pi phase) with the phase in cycles: a polynomial good to about 4e-6 and several times cheaper
// than std::sin (the music runs dozens of oscillators per sample).
float sineCycles(double phase);

class Instrument {
public:
    Instrument(const InstrumentDef& def, double sampleRate, std::uint32_t seed);

    const InstrumentDef& def() const { return def_; }
    InstrumentType type() const { return def_.type; }

    // A new note (struck instruments ring on; held ones sound until release()). Velocity 0..1.
    void noteOn(int midi, float velocity);
    // Several notes at once (a chord). A held instrument lets go of the notes it was holding first.
    void chordOn(const int* notes, int count, float velocity);
    // A drum hit.
    void hit(float velocity);
    // A rest: held notes let go, struck notes are damped.
    void release();
    // An open hi-hat cut short by a closed one.
    void choke();
    // Every voice stops at once (a song starting over).
    void silence();

    // Pitch bend for every voice (the chaos wobble), as a frequency ratio.
    void setBend(double ratio) { bend_ = ratio; }
    // A mode's bass weight above 1 adds a sine an octave under a bass instrument (0..1 extra).
    void setSubOctave(float amount) { subOctave_ = amount; }

    float next(); // one sample, before the layer level
    int activeVoices() const;

    static constexpr int kMaxVoices = 8;
    static constexpr int kPluckBuffer = 2048; // the lowest pluck note: sampleRate / 2048 (about 21.5 Hz)

private:
    struct Voice {
        bool active = false;
        bool gate = false; // a held note is still held
        int note = 0;
        double freq = 0.0, target = 0.0;
        std::array<double, 3> phase{};
        float env = 0.0f;  // amplitude
        float mod = 0.0f;  // FM index / filter envelope
        float vel = 0.0f;
        float time = 0.0f; // seconds since the note began
        float lp = 0.0f, lp2 = 0.0f, hp = 0.0f;
        float ic1 = 0.0f, ic2 = 0.0f; // state-variable filter
        float release = 1.0f;         // per-sample envelope factor once let go or damped
        std::uint32_t age = 0;
        // Karplus-Strong delay line (plucks only): the voice's slice of plucks_.
        int ksStart = 0;
        double ksLength = 0.0;
        int ksWrite = 0;
        float ksFeedback = 0.0f, ksLast = 0.0f;
    };

    struct Svf { // a fixed-cutoff TPT state-variable filter
        float a1 = 0.0f, a2 = 0.0f, a3 = 0.0f, k = 1.0f;
    };
    static Svf makeSvf(double cutoff, double q, double rate);
    static float svfStep(const Svf& f, float x, float& ic1, float& ic2, float& band, float& high);

    Voice& allocate();
    void start(Voice& v, int midi, float velocity);
    float voiceSample(Voice& v);
    float noise();

    InstrumentDef def_;
    double rate_ = 44100.0;
    float dt_ = 1.0f / 44100.0f;
    int voiceCount_ = 1;
    int active_ = 0; // voices sounding (next() skips the work when none are)
    std::array<Voice, kMaxVoices> voices_{};
    std::vector<float> plucks_;
    std::uint32_t noise_ = 0x9E3779B9u;
    std::uint32_t clock_ = 0;
    double bend_ = 1.0;
    float subOctave_ = 0.0f;
    // Per-sample envelope factors, worked out once from the instrument's decay.
    float decay_ = 0.999f, damp_ = 0.99f, attack_ = 0.1f, modDecay_ = 0.999f, tineDecay_ = 0.99f, glide_ = 1.0f;
    float sweepDecay_ = 0.999f, clickDecay_ = 0.99f, bodyDecay_ = 0.999f;
    float lpCoef_ = 0.5f, hpCoef_ = 0.5f;
    Svf svf_{};
};

} // namespace spindle::audio
