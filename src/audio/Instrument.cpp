#include "audio/Instrument.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace spindle::audio {
namespace {

constexpr double kTau = 2.0 * std::numbers::pi;
constexpr float kSilent = 1e-5f; // below this a voice is finished (and denormals never build up)
constexpr float kClapTail = 0.022f; // the third burst, where the tail begins
constexpr double kKickSweep = 0.032;  // how quickly the kick's pitch falls (seconds to 1/e)
constexpr double kKickClick = 0.0025; // ...and its click
constexpr double kSnareBody = 0.035;  // the snare's tone under the noise
constexpr double kBassPulseWidth = 0.3; // the bass's pulse wave, high for this share of a cycle...
constexpr float kPulseHigh = static_cast<float>(2.0 * (1.0 - kBassPulseWidth)); // ...at levels that average
constexpr float kPulseLow = static_cast<float>(-2.0 * kBassPulseWidth);         // to zero (no DC offset)

// Each type's sound: its default decay (seconds), voices, and a level that evens the types out.
struct TypeInfo {
    float decay;
    int voices;
    float gain;
};
constexpr TypeInfo kTypes[kInstrumentTypeCount] = {
    {1.4f, 8, 0.30f},  // epiano
    {2.2f, 6, 0.22f},  // bell
    {0.12f, 1, 0.20f}, // lead (release)
    {1.2f, 6, 0.36f},  // pluck (t60)
    {0.9f, 8, 0.10f},  // pad (release)
    {0.08f, 1, 0.42f}, // sub (release)
    {0.07f, 1, 0.30f}, // bass (release)
    {0.30f, 1, 0.80f}, // kick
    {0.13f, 2, 0.42f}, // snare
    {0.12f, 2, 0.42f}, // clap
    {0.035f, 2, 0.20f}, // hat
    {0.30f, 1, 0.16f}, // open hat
    {0.11f, 3, 0.16f}, // sleigh bells
};

// Per-sample factor that takes an envelope down by 60 dB in `seconds`.
float t60Factor(double seconds, double rate) { return static_cast<float>(std::exp(std::log(0.001) / (std::max(0.001, seconds) * rate))); }

double midiHz(double note) { return 440.0 * std::pow(2.0, (note - 69.0) / 12.0); }

double polyBlep(double t, double dt) {
    if (t < dt) {
        t /= dt;
        return t + t - t * t - 1.0;
    }
    if (t > 1.0 - dt) {
        t = (t - 1.0) / dt;
        return t * t + t + t + 1.0;
    }
    return 0.0;
}

// A band-limited sawtooth (PolyBLEP), phase 0..1.
float saw(double phase, double dt) { return static_cast<float>(2.0 * phase - 1.0 - polyBlep(phase, dt)); }

// floor() without the library call (x86-64's baseline has no rounding instruction); |x| stays far below 2^62.
double floorFast(double x) {
    const double t = static_cast<double>(static_cast<std::int64_t>(x));
    return t > x ? t - 1.0 : t;
}

double wrap(double p) { return p - floorFast(p); }

} // namespace

float sineCycles(double phase) {
    float t = static_cast<float>(phase - floorFast(phase + 0.5)); // -0.5..0.5
    if (t > 0.25f)
        t = 0.5f - t;
    else if (t < -0.25f)
        t = -0.5f - t;
    const float t2 = t * t;
    return t * (6.2831853f + t2 * (-41.341702f + t2 * (81.605249f + t2 * (-76.705859f + t2 * 42.058694f))));
}

Instrument::Svf Instrument::makeSvf(double cutoff, double q, double rate) {
    Svf f;
    const double g = std::tan(std::numbers::pi * std::clamp(cutoff, 20.0, rate * 0.45) / rate);
    const double k = 1.0 / std::max(0.1, q);
    const double a1 = 1.0 / (1.0 + g * (g + k));
    f.a1 = static_cast<float>(a1);
    f.a2 = static_cast<float>(g * a1);
    f.a3 = static_cast<float>(g * g * a1);
    f.k = static_cast<float>(k);
    return f;
}

float Instrument::svfStep(const Svf& f, float x, float& ic1, float& ic2, float& band, float& high) {
    const float v3 = x - ic2;
    const float v1 = f.a1 * ic1 + f.a2 * v3;
    const float v2 = ic2 + f.a2 * ic1 + f.a3 * v3;
    ic1 = 2.0f * v1 - ic1;
    ic2 = 2.0f * v2 - ic2;
    band = v1;
    high = x - f.k * v1 - v2;
    return v2; // low pass
}

Instrument::Instrument(const InstrumentDef& def, double sampleRate, std::uint32_t seed) : def_(def) {
    rate_ = std::max(8000.0, sampleRate);
    dt_ = static_cast<float>(1.0 / rate_);
    noise_ = seed ? seed : 0x9E3779B9u;
    const TypeInfo& info = kTypes[static_cast<int>(def_.type)];
    voiceCount_ = std::clamp(info.voices, 1, kMaxVoices);
    for (int i = 0; i < kMaxVoices; ++i) voices_[static_cast<std::size_t>(i)].ksStart = i * kPluckBuffer;
    const double decay = def_.decay > 0.0f ? static_cast<double>(def_.decay) : static_cast<double>(info.decay);
    const double tone = std::clamp(static_cast<double>(def_.tone), 0.0, 1.0);
    decay_ = t60Factor(decay, rate_);
    damp_ = t60Factor(0.09, rate_);
    attack_ = static_cast<float>(1.0 - std::exp(-1.0 / (0.004 * rate_)));
    modDecay_ = t60Factor(0.9, rate_);
    tineDecay_ = t60Factor(0.05, rate_);
    auto falls = [&](double seconds) { return static_cast<float>(std::exp(-1.0 / (seconds * rate_))); }; // e-folding time
    sweepDecay_ = falls(kKickSweep);
    clickDecay_ = falls(kKickClick);
    bodyDecay_ = falls(kSnareBody);
    glide_ = def_.glide > 0.0f ? static_cast<float>(1.0 - std::exp(-1.0 / (static_cast<double>(def_.glide) * rate_))) : 1.0f;
    auto onePole = [&](double hz) { return static_cast<float>(1.0 - std::exp(-kTau * hz / rate_)); };
    switch (def_.type) {
    case InstrumentType::Lead:
        lpCoef_ = onePole(900.0 + 5200.0 * tone);
        attack_ = static_cast<float>(1.0 - std::exp(-1.0 / (0.006 * rate_)));
        break;
    case InstrumentType::Pad:
        lpCoef_ = onePole(500.0 + 2600.0 * tone);
        attack_ = static_cast<float>(1.0 - std::exp(-1.0 / (0.30 * rate_)));
        break;
    case InstrumentType::Sub: lpCoef_ = onePole(400.0); break;
    case InstrumentType::Bass: lpCoef_ = onePole(260.0 + 1600.0 * tone); break;
    case InstrumentType::Snare:
        hpCoef_ = onePole(900.0);
        lpCoef_ = onePole(5000.0 + 4000.0 * tone);
        break;
    case InstrumentType::Clap: svf_ = makeSvf(1100.0 + 900.0 * tone, 1.3, rate_); break;
    case InstrumentType::Hat:
    case InstrumentType::OpenHat: svf_ = makeSvf(6500.0 + 3000.0 * tone, 0.9, rate_); break;
    case InstrumentType::Sleigh: svf_ = makeSvf(5600.0 + 2400.0 * tone, 3.0, rate_); break;
    case InstrumentType::Pluck:
        lpCoef_ = onePole(1500.0 + 6000.0 * tone);
        plucks_.assign(static_cast<std::size_t>(kPluckBuffer * voiceCount_), 0.0f);
        break;
    default: break;
    }
}

float Instrument::noise() {
    noise_ ^= noise_ << 13;
    noise_ ^= noise_ >> 17;
    noise_ ^= noise_ << 5;
    return static_cast<float>(noise_) / 2147483648.0f - 1.0f;
}

Instrument::Voice& Instrument::allocate() {
    Voice* best = &voices_[0];
    for (int i = 0; i < voiceCount_; ++i) {
        Voice& v = voices_[static_cast<std::size_t>(i)];
        if (!v.active) return v;
        // Steal the quietest voice that is already let go, else the oldest.
        const bool vFree = !v.gate, bFree = !best->gate;
        if (vFree != bFree ? vFree : (vFree ? v.env < best->env : v.age < best->age)) best = &v;
    }
    return *best;
}

void Instrument::start(Voice& v, int midi, float velocity) {
    const int ksStart = v.ksStart;
    const float oldEnv = v.env, oldLp = v.lp, oldLp2 = v.lp2;
    const std::array<double, 3> oldPhase = v.phase;
    const double oldFreq = v.freq;
    const bool wasActive = v.active;
    if (!wasActive) ++active_;
    v = Voice{};
    v.ksStart = ksStart;
    v.active = true;
    v.gate = true;
    v.note = midi;
    v.vel = std::clamp(velocity, 0.0f, 1.0f);
    v.target = midiHz(midi);
    v.freq = def_.glide > 0.0f && wasActive && oldFreq > 0.0 ? oldFreq : v.target;
    v.age = ++clock_;
    const double tone = std::clamp(static_cast<double>(def_.tone), 0.0, 1.0);
    switch (def_.type) {
    case InstrumentType::EPiano:
        v.env = v.vel;
        v.mod = static_cast<float>(0.9 + 1.8 * tone) * (0.6f + 0.4f * v.vel);
        v.lp = 1.0f; // the tine's bark
        break;
    case InstrumentType::Bell:
        v.env = v.vel;
        v.mod = static_cast<float>(1.2 + 2.4 * tone);
        break;
    case InstrumentType::Pluck: {
        v.env = 1.0f;
        v.ksLength = std::clamp(rate_ / v.target, 2.0, static_cast<double>(kPluckBuffer - 2));
        const double decay = def_.decay > 0.0f ? static_cast<double>(def_.decay) : static_cast<double>(kTypes[static_cast<int>(def_.type)].decay);
        v.ksFeedback = static_cast<float>(std::pow(0.001, 1.0 / (v.target * decay)));
        // Fill the line with a burst of noise, softened by the tone.
        float lp = 0.0f;
        const int len = static_cast<int>(v.ksLength) + 2;
        for (int i = 0; i < kPluckBuffer; ++i) plucks_[static_cast<std::size_t>(v.ksStart + i)] = 0.0f;
        for (int i = 0; i < len; ++i) {
            lp += (noise() - lp) * lpCoef_;
            plucks_[static_cast<std::size_t>(v.ksStart + i)] = lp * v.vel;
        }
        v.ksWrite = len % kPluckBuffer;
        break;
    }
    case InstrumentType::Kick:
    case InstrumentType::Snare:
    case InstrumentType::Clap:
    case InstrumentType::Hat:
    case InstrumentType::OpenHat:
    case InstrumentType::Sleigh:
        v.env = v.vel;
        v.gate = false;
        for (double& p : v.phase) p = static_cast<double>(noise() * 0.5f + 0.5f);
        v.phase[0] = 0.0;
        v.mod = 1.0f; // the kick's pitch sweep, the snare's body
        v.lp = def_.type == InstrumentType::Kick ? 1.0f : 0.0f; // the kick's click
        break;
    case InstrumentType::Lead:
    case InstrumentType::Pad:
    case InstrumentType::Sub:
    case InstrumentType::Bass:
        // Taking over a voice that is still sounding (a mono retrigger, a stolen voice) carries on from
        // where it was, so the new note never clicks.
        if (wasActive) {
            v.env = oldEnv;
            v.phase = oldPhase;
            v.lp = oldLp;
            v.lp2 = oldLp2;
        }
        v.mod = 1.0f;
        break;
    }
}

void Instrument::noteOn(int midi, float velocity) {
    if (drumType(def_.type)) {
        hit(velocity);
        return;
    }
    if (sustainedType(def_.type) && voiceCount_ == 1) {
        Voice& v = voices_[0];
        if (v.active && v.gate && def_.glide > 0.0f) { // legato: slide to the new note without a new attack
            v.note = midi;
            v.target = midiHz(midi);
            v.vel = std::max(v.vel, std::clamp(velocity, 0.0f, 1.0f));
            return;
        }
        start(v, midi, velocity);
        return;
    }
    if (sustainedType(def_.type)) release();
    start(allocate(), midi, velocity);
}

void Instrument::chordOn(const int* notes, int count, float velocity) {
    if (!notes || count <= 0) return;
    if (sustainedType(def_.type)) release();
    if (voiceCount_ == 1) {
        noteOn(notes[0], velocity);
        return;
    }
    for (int i = 0; i < std::min(count, voiceCount_); ++i) start(allocate(), notes[i], velocity * (i == 0 ? 1.0f : 0.85f));
}

void Instrument::hit(float velocity) {
    if (!drumType(def_.type)) return;
    // A drum voice restarts its own sound; the tail of the last hit carries on in another voice.
    Voice& v = voiceCount_ == 1 ? voices_[0] : allocate();
    start(v, 60, velocity);
}

void Instrument::release() {
    const bool held = sustainedType(def_.type);
    for (Voice& v : voices_) {
        if (!v.active || drumType(def_.type)) continue;
        if (held) {
            v.gate = false;
            v.release = decay_;
        } else if (v.gate) { // struck: damp the ringing
            v.gate = false;
            v.release = damp_;
        }
    }
}

void Instrument::choke() {
    for (Voice& v : voices_)
        if (v.active) v.release = t60Factor(0.02, rate_);
}

void Instrument::silence() {
    for (Voice& v : voices_) {
        const int ks = v.ksStart;
        v = Voice{};
        v.ksStart = ks;
    }
    for (int i = 0; i < voiceCount_; ++i) voices_[static_cast<std::size_t>(i)].ksStart = i * kPluckBuffer;
    active_ = 0;
}

int Instrument::activeVoices() const {
    int n = 0;
    for (const Voice& v : voices_) n += v.active ? 1 : 0;
    return n;
}

float Instrument::voiceSample(Voice& v) {
    const double rate = rate_;
    v.time += dt_;
    if (v.freq != v.target) {
        v.freq += (v.target - v.freq) * static_cast<double>(glide_);
        if (std::fabs(v.freq - v.target) < 0.01) v.freq = v.target;
    }
    const double f = v.freq * bend_;
    const double inc = f / rate;
    float out = 0.0f;
    switch (def_.type) {
    case InstrumentType::EPiano: {
        // Two-operator FM at 1:1 for the body, plus a fast 14:1 tine on the attack.
        v.phase[0] = wrap(v.phase[0] + inc);
        v.phase[1] = wrap(v.phase[1] + inc);
        v.phase[2] = wrap(v.phase[2] + inc * 14.0);
        const float m = v.mod * sineCycles(v.phase[1]) + v.lp * 0.6f * sineCycles(v.phase[2]);
        out = sineCycles(v.phase[0] + static_cast<double>(m) / kTau) * v.env;
        v.mod = std::max(0.25f, v.mod * modDecay_);
        v.lp *= tineDecay_;
        v.env *= v.gate ? decay_ : v.release;
        break;
    }
    case InstrumentType::Bell: {
        v.phase[0] = wrap(v.phase[0] + inc);
        v.phase[1] = wrap(v.phase[1] + inc * 3.5);
        out = sineCycles(v.phase[0] + static_cast<double>(v.mod * sineCycles(v.phase[1])) / kTau) * v.env;
        v.mod *= modDecay_;
        v.env *= v.gate ? decay_ : v.release;
        break;
    }
    case InstrumentType::Lead: {
        // Three detuned saws, smoothed.
        static constexpr double kDetune[3] = {0.99538, 1.0, 1.00463};
        float s = 0.0f;
        for (std::size_t i = 0; i < 3; ++i) {
            const double d = inc * kDetune[i];
            v.phase[i] = wrap(v.phase[i] + d);
            s += saw(v.phase[i], d);
        }
        v.lp += (s * 0.4f - v.lp) * lpCoef_;
        v.lp2 += (v.lp - v.lp2) * lpCoef_;
        v.env += v.gate ? (v.vel - v.env) * attack_ : 0.0f;
        if (!v.gate) v.env *= v.release;
        out = v.lp2 * v.env;
        break;
    }
    case InstrumentType::Pad: {
        float s = 0.0f;
        for (std::size_t i = 0; i < 2; ++i) {
            const double d = inc * (i == 0 ? 0.99596 : 1.00404);
            v.phase[i] = wrap(v.phase[i] + d);
            s += saw(v.phase[i], d);
        }
        v.phase[2] = wrap(v.phase[2] + inc * 0.5);
        s += sineCycles(v.phase[2]) * 0.6f;
        v.lp += (s - v.lp) * lpCoef_;
        v.lp2 += (v.lp - v.lp2) * lpCoef_;
        v.env += v.gate ? (v.vel - v.env) * attack_ : 0.0f;
        if (!v.gate) v.env *= v.release;
        out = v.lp2 * v.env;
        break;
    }
    case InstrumentType::Sub:
    case InstrumentType::Bass: {
        v.phase[0] = wrap(v.phase[0] + inc);
        float s = 0.0f;
        if (def_.type == InstrumentType::Sub) {
            s = sineCycles(v.phase[0]) + 0.18f * sineCycles(2.0 * v.phase[0]);
        } else { // a pulse through a filter that closes after the attack
            const float pulse = v.phase[0] < kBassPulseWidth ? kPulseHigh : kPulseLow;
            const float coef = std::min(1.0f, lpCoef_ * (0.6f + 1.6f * v.mod));
            v.lp += (pulse - v.lp) * coef;
            v.mod *= modDecay_;
            s = v.lp;
        }
        if (subOctave_ > 0.0f) {
            v.phase[1] = wrap(v.phase[1] + inc * 0.5);
            s += sineCycles(v.phase[1]) * 0.7f * subOctave_;
        }
        v.env += v.gate ? (v.vel - v.env) * attack_ : 0.0f;
        if (!v.gate) v.env *= v.release;
        out = s * v.env;
        break;
    }
    case InstrumentType::Pluck: {
        const float* line = plucks_.data() + v.ksStart;
        // Read the sample one period back (linear interpolation), average it with the one before.
        double readPos = static_cast<double>(v.ksWrite) - v.ksLength;
        while (readPos < 0.0) readPos += kPluckBuffer;
        const int i0 = static_cast<int>(readPos) % kPluckBuffer;
        const int i1 = (i0 + 1) % kPluckBuffer;
        const float frac = static_cast<float>(readPos - floorFast(readPos));
        const float x = line[i0] + (line[i1] - line[i0]) * frac;
        const float y = (x + v.ksLast) * 0.5f * v.ksFeedback;
        v.ksLast = x;
        plucks_[static_cast<std::size_t>(v.ksStart + v.ksWrite)] = y;
        v.ksWrite = (v.ksWrite + 1) % kPluckBuffer;
        if (!v.gate && v.release < 1.0f) v.env *= v.release;
        out = y * v.env;
        if (std::fabs(y) < kSilent && v.time > 0.05f) v.env = 0.0f;
        break;
    }
    case InstrumentType::Kick: {
        // A sine falling from about 150 Hz, with a click on top.
        const double hz = (40.0 + 10.0 * std::clamp(static_cast<double>(def_.tone), 0.0, 1.0)) + 110.0 * static_cast<double>(v.mod);
        v.phase[0] = wrap(v.phase[0] + hz / rate);
        const float click = noise() * v.lp * 0.35f;
        out = (sineCycles(v.phase[0]) + click) * v.env;
        v.mod *= sweepDecay_;
        v.lp *= clickDecay_;
        v.env *= decay_;
        break;
    }
    case InstrumentType::Snare: {
        const float n = noise();
        v.hp += (n - v.hp) * hpCoef_;
        const float bright = n - v.hp; // high-passed noise
        v.lp += (bright - v.lp) * lpCoef_;
        v.phase[0] = wrap(v.phase[0] + 185.0 / rate);
        const float body = sineCycles(v.phase[0]) * v.mod;
        v.mod *= bodyDecay_;
        out = (v.lp * 0.9f + body * 0.55f) * v.env;
        v.env *= decay_;
        break;
    }
    case InstrumentType::Clap: {
        // Three quick bursts, then a tail that decays from the third.
        const float t = v.time;
        float burst = 0.0f;
        if (t < kClapTail + 0.015f)
            for (float s0 : {0.0f, 0.011f, kClapTail})
                if (t >= s0) burst = std::max(burst, std::exp(-(t - s0) / 0.005f));
        float band = 0.0f, high = 0.0f;
        svfStep(svf_, noise(), v.ic1, v.ic2, band, high);
        const float tail = t >= kClapTail ? v.env * 0.55f : 0.0f;
        out = band * 2.2f * std::max(burst * v.vel, tail);
        if (t >= kClapTail) v.env *= decay_;
        break;
    }
    case InstrumentType::Hat:
    case InstrumentType::OpenHat: {
        float band = 0.0f, high = 0.0f;
        svfStep(svf_, noise(), v.ic1, v.ic2, band, high);
        out = high * v.env;
        v.env *= v.release < 1.0f ? v.release : decay_;
        break;
    }
    case InstrumentType::Sleigh: {
        // Bells: a ringing band of noise and three metallic partials, shimmering.
        float band = 0.0f, high = 0.0f;
        svfStep(svf_, noise(), v.ic1, v.ic2, band, high);
        static constexpr double kPartials[3] = {5230.0, 6870.0, 8410.0};
        float metal = 0.0f;
        for (std::size_t i = 0; i < 3; ++i) {
            v.phase[i] = wrap(v.phase[i] + kPartials[i] / rate);
            metal += sineCycles(v.phase[i]);
        }
        const float shimmer = 0.65f + 0.35f * sineCycles(23.0 * static_cast<double>(v.time));
        out = (band * 1.6f + metal * 0.18f) * shimmer * v.env;
        v.env *= decay_;
        break;
    }
    }
    // Finished once silent, unless it is a held note still waiting for its attack to rise.
    if (v.env < kSilent && !(sustainedType(def_.type) && v.gate)) {
        v.active = false;
        --active_;
    }
    return out;
}

float Instrument::next() {
    if (active_ == 0) return 0.0f;
    float out = 0.0f;
    for (int i = 0; i < voiceCount_; ++i) {
        Voice& v = voices_[static_cast<std::size_t>(i)];
        if (v.active) out += voiceSample(v);
    }
    return out * kTypes[static_cast<int>(def_.type)].gain;
}

} // namespace spindle::audio
