#include "arcade/BackupMerge.hpp"

#include <algorithm>
#include <format>
#include <string_view>
#include <tuple>

#include "arcade/PackLibrary.hpp"
#include "arcade/Presets.hpp"
#include "arcade/Progress.hpp"
#include "arcade/Records.hpp"
#include "config/IniDocument.hpp"
#include "gameplay/LevelPack.hpp"

namespace spindle::arcade {
namespace {

constexpr std::string_view kPackDir = "packs/";
constexpr std::string_view kPackExt = ".pack";

using Pair = std::tuple<std::string, std::string, std::string>; // section, key, value

// Every key = value of an INI text with its section (lines outside a section are skipped).
std::vector<Pair> pairsOf(std::string_view ini) {
    std::vector<Pair> out;
    std::string section;
    std::size_t pos = 0;
    while (pos <= ini.size()) {
        std::size_t end = ini.find('\n', pos);
        if (end == std::string_view::npos) end = ini.size();
        const std::string_view l = config::trim(ini.substr(pos, end - pos));
        if (!l.empty() && l.front() != ';' && l.front() != '#') {
            if (l.front() == '[') {
                const std::size_t close = l.find(']');
                section = close == std::string_view::npos ? std::string{} : std::string(config::trim(l.substr(1, close - 1)));
            } else if (const std::size_t eq = l.find('='); eq != std::string_view::npos && !section.empty()) {
                out.emplace_back(section, std::string(config::trim(l.substr(0, eq))), std::string(config::trim(l.substr(eq + 1))));
            }
        }
        if (end == ini.size()) break;
        pos = end + 1;
    }
    return out;
}

// How many keys of `section` differ between two INI texts (a key on one side only counts).
int changedKeys(std::string_view before, std::string_view after, std::string_view section) {
    const auto doc = config::IniDocument::parse(before);
    int n = 0;
    for (const auto& [s, k, v] : pairsOf(after))
        if (config::equalsIgnoreCase(s, section) && doc.get(s, k) != std::optional<std::string>(v)) ++n;
    return n;
}

// A pack's levels as text, its name, author and description left out: the same levels under any name.
std::string levelsKey(gameplay::LevelPack p) {
    p.name.clear();
    p.author.clear();
    p.description.clear();
    return gameplay::serializeLevelPack(p);
}

std::string plural(int n, std::string_view one, std::string_view many) { return std::format("{} {}", n, n == 1 ? one : many); }

} // namespace

Backup makeBackup(const SaveTexts& saves, std::string made, std::string build) {
    Backup b;
    b.made = std::move(made);
    b.build = std::move(build);
    if (!saves.progress.empty()) b.files.push_back({"progress.ini", saves.progress});
    if (!saves.records.empty()) b.files.push_back({"records.ini", saves.records});
    if (!saves.presets.empty()) b.files.push_back({"presets.ini", saves.presets});
    if (std::string settings = transferableSettings(saves.settings); !settings.empty()) b.files.push_back({"settings.ini", std::move(settings)});
    for (const BackupFile& p : saves.packs) {
        if (b.files.size() >= kMaxBackupFiles) break;
        std::string name = std::format("{}{}{}", kPackDir, p.name, kPackExt);
        if (backupNameAllowed(name) && !builtInPackFile(p.name) && !b.find(name)) b.files.push_back({std::move(name), p.text});
    }
    return b;
}

BackupMerge planBackupImport(const Backup& backup, const SaveTexts& current) {
    BackupMerge m;
    const auto doc = [](std::string_view text) { return config::IniDocument::parse(text); };

    if (const BackupFile* f = backup.find("progress.ini")) {
        const Progress here = Progress::parse(doc(current.progress));
        Progress merged = here;
        merged.merge(Progress::parse(doc(f->text)));
        for (std::size_t i = 0; i < kAchievementCount; ++i) {
            const auto a = static_cast<Achievement>(i);
            if (merged.earned(a) && !here.earned(a)) ++m.achievementsEarned;
            if (merged.tier(a) > here.tier(a)) ++m.tiersRaised;
        }
        if (!(merged == here)) {
            m.statsRaised = changedKeys(here.serialize(), merged.serialize(), "Stats");
            m.progress = merged.serialize();
        }
    }

    if (const BackupFile* f = backup.find("records.ini")) {
        const Records here = Records::parse(doc(current.records));
        Records merged = here;
        merged.merge(Records::parse(doc(f->text)));
        for (gameplay::ModeId mode : gameplay::kEveryMode)
            for (RecordKind k : kAllRecordKinds)
                if (!(merged.get(mode, k) == here.get(mode, k))) ++m.recordsImproved;
        if (!(merged == here)) m.records = merged.serialize();
    }

    // The backup's presets replace these; a backup without any leaves these alone.
    if (const BackupFile* f = backup.find("presets.ini")) {
        const Presets theirs = Presets::parse(doc(f->text));
        if (!theirs.empty()) {
            m.backupPresets = theirs.size();
            if (!(theirs == Presets::parse(doc(current.presets)))) m.presets = theirs.serialize();
        }
    }

    if (const BackupFile* f = backup.find("settings.ini")) {
        config::IniDocument settings = doc(current.settings);
        for (const auto& [s, k, v] : pairsOf(f->text))
            if (transferableSection(s) && !k.empty() && settings.get(s, k) != std::optional<std::string>(v)) ++m.settingsChanged;
        if (m.settingsChanged > 0) {
            applyTransferableSettings(settings, f->text);
            m.settings = settings.serialize();
        }
    }

    // Packs: added under their own file name when it is free, renamed when it is taken by other levels,
    // left out when the same levels are here already (under any name).
    std::vector<std::string> taken;
    std::vector<std::string> levelsHere;
    for (const BackupFile& p : current.packs) {
        taken.push_back(p.name);
        if (auto pack = gameplay::parseLevelPack(p.text, gameplay::defaultLimits(), nullptr)) levelsHere.push_back(levelsKey(std::move(*pack)));
    }
    for (const BackupFile& f : backup.files) {
        if (!f.name.starts_with(kPackDir) || !f.name.ends_with(kPackExt)) continue;
        std::string file = f.name.substr(kPackDir.size(), f.name.size() - kPackDir.size() - kPackExt.size());
        auto pack = gameplay::parseLevelPack(f.text, gameplay::defaultLimits(), nullptr);
        if (!pack) {
            ++m.packsBroken;
            continue;
        }
        std::string key = levelsKey(*pack);
        if (std::find(levelsHere.begin(), levelsHere.end(), key) != levelsHere.end()) {
            ++m.packsAlreadyHere;
            continue;
        }
        std::string text = f.text;
        if (builtInPackFile(file) || std::find(taken.begin(), taken.end(), file) != taken.end()) {
            pack->name = freePackName(pack->name, taken);
            file = gameplay::packFileName(pack->name);
            text = gameplay::serializeLevelPack(*pack);
            ++m.packsRenamed;
        }
        taken.push_back(file);
        levelsHere.push_back(std::move(key));
        m.newPacks.push_back({std::move(file), std::move(text)});
        ++m.packsAdded;
    }
    return m;
}

bool BackupMerge::changes() const { return progress || records || presets || settings || !newPacks.empty(); }

std::vector<std::string> BackupMerge::summary() const {
    std::vector<std::string> out;
    if (achievementsEarned > 0 || tiersRaised > 0)
        out.push_back(std::format("achievements: {} more earned, {} up", achievementsEarned, plural(tiersRaised, "medal", "medals")));
    else
        out.emplace_back("achievements: nothing new");
    out.push_back(statsRaised > 0 ? std::format("lifetime stats: {} {} up", plural(statsRaised, "counter", "counters"), statsRaised == 1 ? "goes" : "go") : std::string("lifetime stats: nothing higher"));
    out.push_back(recordsImproved > 0 ? std::format("records: {} better", plural(recordsImproved, "record", "records")) : std::string("records: none better"));
    if (backupPresets)
        out.push_back(presets ? std::format("presets: these become the backup's {}", *backupPresets) : std::string("presets: the same as here"));
    else
        out.emplace_back("presets: none in the backup - these stay");
    out.push_back(settingsChanged > 0 ? std::format("settings: {} {} (looks, sound, accessibility, keys)", plural(settingsChanged, "setting", "settings"),
                                                                    settingsChanged == 1 ? "changes" : "change")
                                      : std::string("settings: the same as here"));
    std::string packs = "packs: ";
    std::vector<std::string> parts;
    if (packsAdded > 0) parts.push_back(packsRenamed > 0 ? std::format("{} added ({} renamed)", packsAdded, packsRenamed) : std::format("{} added", packsAdded));
    if (packsAlreadyHere > 0) parts.push_back(std::format("{} already here", packsAlreadyHere));
    if (packsBroken > 0) parts.push_back(std::format("{} broken, skipped", packsBroken));
    if (parts.empty()) parts.emplace_back("none in the backup");
    for (std::size_t i = 0; i < parts.size(); ++i) packs += (i ? ", " : "") + parts[i];
    out.push_back(std::move(packs));
    return out;
}

SaveTexts BackupMerge::applied(const SaveTexts& current) const {
    SaveTexts out = current;
    if (progress) out.progress = *progress;
    if (records) out.records = *records;
    if (presets) out.presets = *presets;
    if (settings) out.settings = *settings;
    for (const BackupFile& p : newPacks) out.packs.push_back(p);
    return out;
}

} // namespace spindle::arcade
