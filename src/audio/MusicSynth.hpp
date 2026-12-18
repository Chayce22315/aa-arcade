#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "audio/Song.hpp"
#include "audio/SongPlayer.hpp"

// Live music for the cabinet (docs/MUSIC.md): one song per scene, written as data in the embedded
// data/music/*.song files and played by a small synth in the audio callback. Layers follow the game's
// intensity, a scene change crossfades to its song, and a mode's flavour colours whatever plays. Pure
// code: the tests render it without a device. Not thread-safe: only the audio thread touches one instance.
namespace spindle::audio {

enum class MusicScene {
    Off,      // fades out
    Title,    // attract and insert coin
    Lobby,    // the online lobby
    Match,    // a match; layers come in with intensity (see MusicCue), match B from round 10
    Boss,     // a boss round
    Tally,    // the round end screen
    Results,  // the match is over: game over and initials
    Practice, // practice mode
    Festive,  // the Christmas event's title music
    Credits,  // the end credits: the farewell song
    Attract = Title // the 1.2 name
};

// The songs, one file each.
enum class MusicTrack { Title, Lobby, MatchA, MatchB, Boss, Tally, Results, Practice, Festive, Goodbye };
inline constexpr int kMusicTrackCount = 10;
std::string_view musicTrackFile(MusicTrack track);  // "music/title.song"
std::string_view musicTrackLabel(MusicTrack track); // "match A"
// The song a scene plays (nullopt for Off). late: round 10 and on (match B).
std::optional<MusicTrack> musicTrackFor(MusicScene scene, bool late);
// The SPINDLE layer laid over the match and boss songs, and the intensity it comes in at.
inline constexpr std::string_view kSpindleLayerFile = "music/spindle.song";
inline constexpr float kSpindleLayerIn = 0.97f;
inline constexpr float kSpindleLayerFull = 1.0f;
// Intensities the arcade machine sends: on fire gets the hot sections; SPINDLE adds the SPINDLE layer.
inline constexpr float kOnFireIntensity = 0.92f;
inline constexpr float kSpindleIntensity = 1.0f;

// Parses a track's embedded song, with the SPINDLE layer merged in where it belongs.
std::optional<Song> loadMusicTrack(MusicTrack track, std::string* error = nullptr);

// A mode's colour on the same songs: tempo, chord colour, swing, a detuned wobble and the bass weight.
enum class MusicFlavor {
    Normal,
    Blitz, // faster
    Chaos, // a seasick wobble on everything that has a pitch
    Daily, // calm: slower, brighter chords, a lazy swing, a lighter bass
    Tense, // darker chords, a touch faster
    Heavy  // slower, with a sub-octave under the bass
};
inline constexpr int kMusicFlavorCount = 6;

struct FlavorParams {
    double bpmScale = 1.0;
    int chords = 0;      // 0 = as written, 1 = darker (major chords turn minor), 2 = brighter
    float swing = 0.0f;  // 0..0.3: the off-beat steps come late by this share of a step
    float wobble = 0.0f; // pitch wobble depth (share of the frequency)
    float bass = 1.0f;   // bass level; above 1 also adds a sub-octave
};
FlavorParams flavorParams(MusicFlavor flavor);

// The service menu's jukebox: every song, at a few intensities worth hearing.
struct JukeboxTrack {
    std::string_view label;
    MusicScene scene = MusicScene::Title;
    float intensity = 0.0f;
    bool late = false;
};
std::span<const JukeboxTrack> jukeboxTracks();

class MusicSynth {
public:
    // Loads every embedded song (a song that fails to load stays silent and is logged).
    explicit MusicSynth(int sampleRate = 44100);

    // Where the music should head; a new scene crossfades to its song.
    void setCue(MusicScene scene, float intensity, bool late = false);
    // The mode's flavour; tempo and chords change on the next step, so the beat never stumbles.
    void setFlavor(MusicFlavor flavor);
    MusicFlavor flavor() const { return flavor_; }
    // Adds `frames` mono samples (times gain) into out.
    void render(float* out, int frames, float gain);

    // Introspection (tests, the jukebox).
    std::optional<MusicTrack> track() const { return track_; } // the song heading in (nullopt = off)
    const SongPlayer* player(MusicTrack track) const;           // nullptr if its song failed to load
    float mix(MusicTrack track) const { return mix_[static_cast<std::size_t>(track)]; }
    const std::string& loadErrors() const { return errors_; }

private:
    double rate_ = 44100.0;
    std::vector<std::optional<SongPlayer>> players_;
    std::array<float, kMusicTrackCount> mix_{};
    std::array<float, kMusicTrackCount> mixTarget_{};
    std::optional<MusicTrack> track_;
    float intensity_ = 0.0f;
    MusicFlavor flavor_ = MusicFlavor::Normal;
    float fadeIn_ = 0.001f, fadeOut_ = 0.001f;
    float dcIn_ = 0.0f, dcOut_ = 0.0f, dcCoef_ = 0.999f; // the DC blocker on the music bus
    std::string errors_;
};

} // namespace spindle::audio
