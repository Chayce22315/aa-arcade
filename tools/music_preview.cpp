// Renders previews of the live music (docs/MUSIC.md) to WAV files, to listen to without running the game:
// every song at a fitting intensity, and match A ramping from calm through on fire to SPINDLE.
//
//   spindle_music_preview <out dir> [seconds]     (seconds: 1 to 600, default 50)

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "audio/MusicSynth.hpp"
#include "audio/Wav.hpp"

namespace {

using spindle::audio::MusicScene;
using spindle::audio::MusicSynth;

constexpr int kRate = 44100;
constexpr int kBlock = 512;         // the size of a typical audio callback
constexpr double kRampShare = 0.85; // the ramp reaches full intensity this far into the preview

struct Preview {
    const char* file;
    MusicScene scene;
    float intensity;
    bool late;
};

constexpr Preview kPreviews[] = {
    {"title", MusicScene::Title, 0.0f, false},
    {"lobby", MusicScene::Lobby, 0.0f, false},
    {"match_a", MusicScene::Match, 0.6f, false},
    {"match_a_on_fire", MusicScene::Match, spindle::audio::kOnFireIntensity, false},
    {"match_a_spindle", MusicScene::Match, spindle::audio::kSpindleIntensity, false},
    {"match_b", MusicScene::Match, 0.6f, true},
    {"boss", MusicScene::Boss, 0.6f, false},
    {"tally", MusicScene::Tally, 0.0f, false},
    {"results", MusicScene::Results, 0.0f, false},
    {"practice", MusicScene::Practice, 0.0f, false},
    {"festive", MusicScene::Festive, 0.0f, false},
    {"goodbye", MusicScene::Credits, 0.0f, false},
};

// intensityAt(t) gives the cue for the block starting t seconds in.
template <class F>
std::vector<float> render(double seconds, MusicScene scene, bool late, F intensityAt) {
    MusicSynth synth(kRate);
    std::vector<float> out(static_cast<std::size_t>(seconds * kRate), 0.0f);
    for (std::size_t i = 0; i < out.size(); i += kBlock) {
        synth.setCue(scene, intensityAt(static_cast<double>(i) / kRate), late);
        synth.render(out.data() + i, static_cast<int>(std::min<std::size_t>(kBlock, out.size() - i)), 1.0f);
    }
    return out;
}

bool write(const std::filesystem::path& path, const std::vector<float>& samples) {
    spindle::audio::PcmClip clip;
    clip.sampleRate = kRate;
    clip.samples = samples;
    const auto bytes = spindle::audio::encodeWav(clip);
    std::ofstream f(path, std::ios::binary);
    f.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    if (!f) {
        std::fprintf(stderr, "cannot write %s\n", path.string().c_str());
        return false;
    }
    double sum = 0.0;
    float peak = 0.0f;
    for (float v : samples) {
        peak = std::max(peak, std::fabs(v));
        sum += static_cast<double>(v) * static_cast<double>(v);
    }
    const double rms = samples.empty() ? 0.0 : std::sqrt(sum / static_cast<double>(samples.size()));
    std::printf("%-24s %5.1f s  peak %.3f  rms %.3f\n", path.filename().string().c_str(), static_cast<double>(samples.size()) / kRate,
                static_cast<double>(peak), rms);
    return true;
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::fprintf(stderr, "usage: spindle_music_preview <out dir> [seconds]\n");
        return 2;
    }
    const std::filesystem::path dir = argv[1];
    const double seconds = argc > 2 ? std::clamp(std::atof(argv[2]), 1.0, 600.0) : 50.0;
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    {
        MusicSynth check(kRate);
        if (!check.loadErrors().empty()) {
            std::fprintf(stderr, "songs failed to load:\n%s", check.loadErrors().c_str());
            return 1;
        }
    }
    bool ok = true;
    for (const Preview& p : kPreviews)
        ok = write(dir / (std::string(p.file) + ".wav"), render(seconds, p.scene, p.late, [&](double) { return p.intensity; })) && ok;
    const double rampEnd = seconds * kRampShare;
    ok = write(dir / "match_a_ramp.wav", render(seconds, MusicScene::Match, false, [&](double t) { return static_cast<float>(std::min(1.0, t / rampEnd)); })) && ok;
    return ok ? 0 : 1;
}
