#include "audio/MusicSynth.hpp"

#include <algorithm>
#include <cmath>
#include <format>
#include <numbers>

#include "assets/EmbeddedAssets.hpp"
#include "engine/Log.hpp"

namespace spindle::audio {
namespace {

constexpr double kFadeInSeconds = 0.25;  // time constants of the crossfade between songs
constexpr double kFadeOutSeconds = 0.35;
constexpr float kSilentMix = 1e-4f;      // a song this quiet and heading out stops (and keeps its place)
constexpr float kLimitKnee = 0.7f;       // the music bus limiter: untouched below, never past knee + range
constexpr float kLimitRange = 0.25f;
constexpr double kDcBlockHz = 8.0;       // the music bus's DC blocker: a kick's lopsided sweep leaves an offset
constexpr float kDcFloor = 1e-20f;       // below this the blocker's memory is cleared (no denormals in silence)

struct TrackInfo {
    std::string_view file;
    std::string_view label;
    bool spindleLayer;
};
constexpr TrackInfo kTracks[kMusicTrackCount] = {
    {"music/title.song", "title", false},       {"music/lobby.song", "lobby", false},   {"music/match_a.song", "match A", true},
    {"music/match_b.song", "match B", true},    {"music/boss.song", "boss", true},      {"music/tally.song", "tally", false},
    {"music/results.song", "results", false},   {"music/practice.song", "practice", false}, {"music/festive.song", "festive", false},
    {"music/goodbye.song", "goodbye", false},
};

constexpr JukeboxTrack kJukebox[] = {
    {"title", MusicScene::Title, 0.0f, false},
    {"lobby", MusicScene::Lobby, 0.0f, false},
    {"match A: calm", MusicScene::Match, 0.4f, false},
    {"match A: heating up", MusicScene::Match, 0.75f, false},
    {"match A: on fire", MusicScene::Match, kOnFireIntensity, false},
    {"match A: SPINDLE", MusicScene::Match, kSpindleIntensity, false},
    {"match B", MusicScene::Match, 0.6f, true},
    {"match B: SPINDLE", MusicScene::Match, kSpindleIntensity, true},
    {"boss", MusicScene::Boss, 0.8f, false},
    {"tally", MusicScene::Tally, 0.0f, false},
    {"results", MusicScene::Results, 0.0f, false},
    {"practice", MusicScene::Practice, 0.0f, false},
    {"festive", MusicScene::Festive, 0.0f, false},
    {"goodbye", MusicScene::Credits, 0.0f, false},
};

// Gentle peak limiting on the music bus: a quiet song is untouched; a loud moment never reaches 1.
float softLimit(float x) {
    const float a = std::fabs(x);
    if (a <= kLimitKnee) return x;
    const float y = kLimitKnee + kLimitRange * std::tanh((a - kLimitKnee) / kLimitRange);
    return x < 0.0f ? -y : y;
}

SongFlavor songFlavor(const FlavorParams& p) { return {p.bpmScale, p.chords, p.swing, p.wobble, p.bass}; }

} // namespace

std::string_view musicTrackFile(MusicTrack track) {
    const int i = static_cast<int>(track);
    return i >= 0 && i < kMusicTrackCount ? kTracks[i].file : std::string_view{};
}

std::string_view musicTrackLabel(MusicTrack track) {
    const int i = static_cast<int>(track);
    return i >= 0 && i < kMusicTrackCount ? kTracks[i].label : std::string_view{};
}

std::optional<MusicTrack> musicTrackFor(MusicScene scene, bool late) {
    switch (scene) {
    case MusicScene::Off: return std::nullopt;
    case MusicScene::Title: return MusicTrack::Title;
    case MusicScene::Lobby: return MusicTrack::Lobby;
    case MusicScene::Match: return late ? MusicTrack::MatchB : MusicTrack::MatchA;
    case MusicScene::Boss: return MusicTrack::Boss;
    case MusicScene::Tally: return MusicTrack::Tally;
    case MusicScene::Results: return MusicTrack::Results;
    case MusicScene::Practice: return MusicTrack::Practice;
    case MusicScene::Festive: return MusicTrack::Festive;
    case MusicScene::Credits: return MusicTrack::Goodbye;
    }
    return std::nullopt;
}

std::optional<Song> loadMusicTrack(MusicTrack track, std::string* error) {
    const int i = static_cast<int>(track);
    if (i < 0 || i >= kMusicTrackCount) {
        if (error) *error = "unknown track";
        return std::nullopt;
    }
    const TrackInfo& info = kTracks[i];
    const auto text = assets::embeddedText(info.file);
    if (!text) {
        if (error) *error = std::format("{}: not embedded", info.file);
        return std::nullopt;
    }
    auto song = parseSong(*text, info.file, error);
    if (!song) return std::nullopt;
    if (info.spindleLayer) {
        const auto layerText = assets::embeddedText(kSpindleLayerFile);
        if (!layerText) {
            if (error) *error = std::format("{}: not embedded", kSpindleLayerFile);
            return std::nullopt;
        }
        const auto layer = parseSong(*layerText, kSpindleLayerFile, error);
        if (!layer || !mergeOverlay(*song, *layer, kSpindleLayerIn, kSpindleLayerFull, error)) return std::nullopt;
    }
    return song;
}

FlavorParams flavorParams(MusicFlavor flavor) {
    switch (flavor) {
    case MusicFlavor::Normal: break;
    case MusicFlavor::Blitz: return {1.15, 0, 0.0f, 0.0f, 1.0f};
    case MusicFlavor::Chaos: return {1.0, 0, 0.0f, 0.012f, 1.0f};
    case MusicFlavor::Daily: return {0.9, 2, 0.12f, 0.0f, 0.8f};
    case MusicFlavor::Tense: return {1.05, 1, 0.0f, 0.0f, 1.0f};
    case MusicFlavor::Heavy: return {0.95, 0, 0.0f, 0.0f, 1.6f};
    }
    return {};
}

std::span<const JukeboxTrack> jukeboxTracks() { return kJukebox; }

MusicSynth::MusicSynth(int sampleRate) {
    rate_ = static_cast<double>(std::max(8000, sampleRate));
    fadeIn_ = static_cast<float>(1.0 - std::exp(-1.0 / (kFadeInSeconds * rate_)));
    fadeOut_ = static_cast<float>(1.0 - std::exp(-1.0 / (kFadeOutSeconds * rate_)));
    dcCoef_ = static_cast<float>(std::exp(-2.0 * std::numbers::pi * kDcBlockHz / rate_));
    players_.reserve(kMusicTrackCount);
    for (int i = 0; i < kMusicTrackCount; ++i) {
        std::string err;
        auto song = loadMusicTrack(static_cast<MusicTrack>(i), &err);
        if (!song) {
            log::warn("music: {} stays silent: {}", kTracks[i].file, err);
            errors_ += err + "\n";
            players_.emplace_back(std::nullopt);
            continue;
        }
        players_.emplace_back(std::in_place, std::move(*song), rate_);
    }
}

const SongPlayer* MusicSynth::player(MusicTrack track) const {
    const auto i = static_cast<std::size_t>(track);
    return i < players_.size() && players_[i] ? &*players_[i] : nullptr;
}

void MusicSynth::setCue(MusicScene scene, float intensity, bool late) {
    intensity_ = std::isfinite(intensity) ? std::clamp(intensity, 0.0f, 1.0f) : 0.0f;
    const auto next = musicTrackFor(scene, late);
    if (next != track_ && next) {
        // A song coming in from silence starts over, unless it is one that picks up where it left off.
        const auto i = static_cast<std::size_t>(*next);
        if (players_[i] && mix_[i] < kSilentMix && !players_[i]->song().resume) players_[i]->restart();
    }
    track_ = next;
    for (int i = 0; i < kMusicTrackCount; ++i) mixTarget_[static_cast<std::size_t>(i)] = track_ && static_cast<int>(*track_) == i ? 1.0f : 0.0f;
    if (track_)
        if (auto& p = players_[static_cast<std::size_t>(*track_)]) p->setIntensity(intensity_);
}

void MusicSynth::setFlavor(MusicFlavor flavor) {
    const int i = static_cast<int>(flavor);
    flavor_ = i >= 0 && i < kMusicFlavorCount ? flavor : MusicFlavor::Normal;
    const SongFlavor f = songFlavor(flavorParams(flavor_));
    for (auto& p : players_)
        if (p) p->setFlavor(f);
}

void MusicSynth::render(float* out, int frames, float gain) {
    if (!out || frames <= 0) return;
    const float g = std::isfinite(gain) ? std::clamp(gain, 0.0f, 1.0f) : 0.0f;
    for (int n = 0; n < frames; ++n) {
        float s = 0.0f;
        for (std::size_t i = 0; i < players_.size(); ++i) {
            float& m = mix_[i];
            const float target = mixTarget_[i];
            m += (target - m) * (target > m ? fadeIn_ : fadeOut_);
            if (!players_[i]) continue;
            if (m < kSilentMix && target == 0.0f) { // faded out: it waits where it stopped
                m = 0.0f;
                continue;
            }
            s += m * players_[i]->next();
        }
        float blocked = s - dcIn_ + dcCoef_ * dcOut_;
        if (std::fabs(blocked) < kDcFloor) blocked = 0.0f;
        dcIn_ = s;
        dcOut_ = blocked;
        out[n] += softLimit(blocked) * g;
    }
}

} // namespace spindle::audio
