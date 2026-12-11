#include "audio/SongPlayer.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace spindle::audio {
namespace {

constexpr double kTau = 2.0 * std::numbers::pi;
constexpr double kWobbleHz = 4.5;
constexpr float kNormalVelocity = 0.72f;
constexpr float kAccentVelocity = 1.0f;
constexpr double kLayerSeconds = 0.45; // how quickly a layer follows the intensity
constexpr double kDuckSeconds = 0.09;  // the sidechain's release (time constant)
constexpr float kQuietLayer = 1e-4f;   // a layer this quiet, heading nowhere louder, is switched off

} // namespace

SongPlayer::SongPlayer(Song song, double sampleRate) : song_(std::move(song)) {
    rate_ = std::max(8000.0, sampleRate);
    const std::size_t n = song_.instruments.size();
    instruments_.reserve(n);
    for (std::size_t i = 0; i < n; ++i) {
        instruments_.emplace_back(song_.instruments[i], rate_, 0x2545F491u + static_cast<std::uint32_t>(i) * 7919u);
        if (song_.instruments[i].type == InstrumentType::Kick && kick_ == static_cast<std::size_t>(-1)) kick_ = i;
        if (song_.instruments[i].type == InstrumentType::OpenHat) openHats_.push_back(i);
    }
    levels_.assign(n, 0.0f);
    targets_.assign(n, 0.0f);
    duckAmount_.resize(n);
    pitched_.resize(n);
    for (std::size_t i = 0; i < n; ++i) {
        duckAmount_[i] = std::clamp(song_.instruments[i].duck, 0.0f, 1.0f);
        pitched_[i] = drumType(song_.instruments[i].type) ? 0 : 1;
    }
    patternFor_.assign(song_.sections.size() * n, -1);
    for (std::size_t s = 0; s < song_.sections.size(); ++s) {
        const auto& patterns = song_.sections[s].patterns;
        for (std::size_t p = 0; p < patterns.size(); ++p) {
            const auto ins = static_cast<std::size_t>(patterns[p].instrument);
            if (ins < n) patternFor_[s * n + ins] = static_cast<int>(p);
        }
    }
    smooth_ = static_cast<float>(1.0 - std::exp(-1.0 / (kLayerSeconds * rate_)));
    duckDecay_ = static_cast<float>(std::exp(-1.0 / (kDuckSeconds * rate_)));
    restart();
}

float SongPlayer::layerTarget(const InstrumentDef& def) const {
    float ramp = 1.0f;
    if (def.in > 0.0f) {
        if (def.full <= def.in)
            ramp = intensity_ >= def.in ? 1.0f : 0.0f;
        else
            ramp = std::clamp((intensity_ - def.in) / (def.full - def.in), 0.0f, 1.0f);
    }
    float level = def.level * ramp;
    if (bassType(def.type)) level *= std::clamp(flavor_.bass, 0.0f, 1.0f);
    return level;
}

void SongPlayer::updateTargets() {
    for (std::size_t i = 0; i < targets_.size(); ++i) targets_[i] = layerTarget(song_.instruments[i]);
}

float SongPlayer::layerLevel(int instrument) const {
    return instrument >= 0 && instrument < static_cast<int>(levels_.size()) ? levels_[static_cast<std::size_t>(instrument)] : 0.0f;
}

void SongPlayer::restart() {
    for (Instrument& ins : instruments_) ins.silence();
    flavor_ = pending_;
    inIntro_ = !song_.intro.empty();
    listPos_ = 0;
    section_ = inIntro_ ? song_.intro.front() : song_.loop.front();
    sectionStep_ = -1;
    sectionsPlayed_ = 0;
    steps_ = 0;
    duck_ = 0.0f;
    wobblePhase_ = 0.0;
    stepLength_ = 1.0;
    stepClock_ = 0.0; // the very next sample starts step 0
    // The layers start where the intensity puts them; the music synth fades the whole song in.
    updateTargets();
    levels_ = targets_;
}

void SongPlayer::setIntensity(float intensity) {
    intensity_ = std::isfinite(intensity) ? std::clamp(intensity, 0.0f, 1.0f) : 0.0f;
    updateTargets();
}

void SongPlayer::nextSection() {
    ++sectionsPlayed_;
    if (inIntro_) {
        ++listPos_;
        if (listPos_ < song_.intro.size()) {
            section_ = song_.intro[listPos_];
            return;
        }
        inIntro_ = false;
        listPos_ = 0;
    } else {
        ++listPos_;
    }
    // At a section boundary the song may switch between its loop and its hot loop.
    const bool hot = !song_.hot.empty() && intensity_ >= song_.hotAt;
    const std::vector<int>& list = hot ? song_.hot : song_.loop;
    section_ = list[listPos_ % list.size()];
}

void SongPlayer::trigger(std::size_t i, const Step& step, const Chord& written, const Chord& coloured) {
    Instrument& ins = instruments_[i];
    const InstrumentDef& def = song_.instruments[i];
    if (step.kind == StepKind::Hold) return;
    if (step.kind == StepKind::Rest) {
        ins.release();
        return;
    }
    // A silent layer that is staying silent plays nothing (and costs nothing).
    if (levels_[i] < kQuietLayer && targets_[i] < kQuietLayer) return;
    const float vel = step.accent ? kAccentVelocity : kNormalVelocity;
    const bool bass = bassType(def.type);
    switch (step.kind) {
    case StepKind::Hit:
        if (drumType(def.type)) {
            ins.hit(vel);
            if (def.type == InstrumentType::Hat)
                for (std::size_t h : openHats_) instruments_[h].choke();
            if (i == kick_ && def.level > 0.0f) duck_ = std::max(duck_, std::clamp(levels_[i] / def.level, 0.0f, 1.0f) * vel);
        } else if (sustainedType(def.type) && def.type != InstrumentType::Pad) {
            ins.noteOn(chordNote(coloured, 0, def.octave, bass), vel);
        } else {
            std::array<int, kMaxChordTones> notes{};
            const int count = std::clamp(coloured.toneCount, 1, kMaxChordTones);
            for (int t = 0; t < count; ++t) notes[static_cast<std::size_t>(t)] = chordNote(coloured, t, def.octave);
            ins.chordOn(notes.data(), count, vel);
        }
        break;
    case StepKind::Tone: ins.noteOn(chordNote(coloured, step.value, def.octave, bass && step.value == 0), vel); break;
    case StepKind::Note: ins.noteOn(colourNote(step.value, written, coloured), vel); break;
    default: break;
    }
}

void SongPlayer::onStep() {
    flavor_ = pending_;
    updateTargets();
    ++sectionStep_;
    bool newSection = sectionStep_ == 0;
    if (sectionStep_ >= song_.sectionSteps(section_)) {
        nextSection();
        sectionStep_ = 0;
        newSection = true;
    }
    ++steps_;
    const int perBar = song_.stepsPerBar;
    const double bpm = song_.bpm * std::clamp(flavor_.bpmScale, 0.5, 2.0);
    const double samplesPerStep = rate_ * 60.0 / (bpm * perBar / 4.0);
    // Swing stretches the even steps and squeezes the odd ones by the same amount, so a bar keeps its length.
    const double swing = perBar % 2 == 0 ? std::clamp(static_cast<double>(song_.swing + flavor_.swing), 0.0, 0.3) : 0.0;
    stepLength_ = samplesPerStep * (sectionStep_ % 2 == 0 ? 1.0 + swing : 1.0 - swing);

    const float sub = std::clamp(flavor_.bass - 1.0f, 0.0f, 1.0f);
    const std::size_t n = instruments_.size();
    const auto& sec = song_.sections[static_cast<std::size_t>(section_)];
    const Chord& written = sec.chords[static_cast<std::size_t>(sectionStep_ / perBar)];
    const Chord coloured = colourChord(written, flavor_.chords);
    for (std::size_t i = 0; i < n; ++i) {
        if (bassType(song_.instruments[i].type)) instruments_[i].setSubOctave(sub);
        const int p = patternFor_[static_cast<std::size_t>(section_) * n + i];
        if (p < 0) {
            if (newSection) instruments_[i].release(); // a layer that sits this section out lets go
            continue;
        }
        const auto& steps = sec.patterns[static_cast<std::size_t>(p)].steps;
        trigger(i, steps[static_cast<std::size_t>(sectionStep_) % steps.size()], written, coloured);
    }
}

float SongPlayer::next() {
    stepClock_ += 1.0;
    if (stepClock_ >= stepLength_) {
        stepClock_ -= stepLength_;
        onStep();
    }
    double bend = 1.0;
    if (flavor_.wobble > 0.0f) {
        wobblePhase_ += kWobbleHz / rate_;
        wobblePhase_ -= std::floor(wobblePhase_);
        bend = 1.0 + static_cast<double>(std::clamp(flavor_.wobble, 0.0f, 0.05f)) * std::sin(kTau * wobblePhase_);
    }
    float out = 0.0f;
    for (std::size_t i = 0; i < instruments_.size(); ++i) {
        const float target = targets_[i];
        float& level = levels_[i];
        level += (target - level) * smooth_;
        if (level < kQuietLayer && target < kQuietLayer) {
            if (level > 0.0f) {
                level = 0.0f;
                instruments_[i].silence();
            }
            continue;
        }
        Instrument& ins = instruments_[i];
        if (pitched_[i]) ins.setBend(bend);
        out += ins.next() * level * (1.0f - duckAmount_[i] * duck_);
    }
    duck_ *= duckDecay_;
    return out;
}

} // namespace spindle::audio
