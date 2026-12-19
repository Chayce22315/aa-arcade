// The app's level pack browser, share codes and backups (docs/RULES.md "Level packs and share codes",
// docs/SETTINGS.md "Backups"): the files behind the pure models in arcade/PackLibrary, PackBrowser,
// BackupMenu and BackupMerge.

#include <algorithm>
#include <chrono>
#include <format>
#include <string>

#include <SDL3/SDL_clipboard.h>

#include "arcade/Backup.hpp"
#include "arcade/BackupMerge.hpp"
#include "arcade/PackLibrary.hpp"
#include "arcade/ShareCode.hpp"
#include "config/AtomicFile.hpp"
#include "engine/App.hpp"
#include "engine/Log.hpp"
#include "engine/Platform.hpp"
#include "engine/Share.hpp"
#include "gameplay/Geometry.hpp"
#include "gameplay/LevelPack.hpp"

namespace spindle {

namespace {

// A press that is also a menu key has already moved the menu this tick (as in App.cpp).
bool menuKeysPressed(const input::TickInput& in) {
    for (input::Action a : {input::Action::MenuUp, input::Action::MenuDown, input::Action::MenuLeft, input::Action::MenuRight, input::Action::MenuSelect,
                            input::Action::MenuBack})
        if (in.systemPressed[static_cast<std::size_t>(a)]) return true;
    return false;
}

// A save file about to be replaced keeps its last version next to it, as <name>.bak.
void keepBackupCopy(const std::filesystem::path& file) {
    std::error_code ec;
    if (!std::filesystem::exists(file, ec)) return;
    std::filesystem::path bak = file;
    bak += ".bak";
    std::filesystem::copy_file(file, bak, std::filesystem::copy_options::overwrite_existing, ec);
    if (ec) log::warn("backup: cannot keep {} ({})", pathToUtf8(bak), ec.message());
}

bool writeSave(const std::filesystem::path& file, std::string_view text) {
    keepBackupCopy(file);
    std::error_code ec;
    std::filesystem::create_directories(file.parent_path(), ec);
    std::string err;
    if (config::writeFileAtomic(file, text, &err)) return true;
    log::error("backup: cannot write {}: {}", pathToUtf8(file), err);
    return false;
}

} // namespace

std::string App::copyCode(const std::string& code) {
    const bool shared = platform::kMobile && platform::shareText(code);
    const bool copied = SDL_SetClipboardText(code.c_str());
    if (!copied) log::warn("codes: cannot copy to the clipboard: {}", SDL_GetError());
    if (shared) return "code shared";
    return copied ? "code copied - paste it on another device" : "cannot copy the code";
}

std::string App::clipboardText() {
    std::string text;
    if (char* clip = SDL_GetClipboardText()) {
        text = clip;
        SDL_free(clip);
    }
    return text;
}

// ---- the level pack browser
std::vector<std::string> App::importedPacks() const {
    const auto text = config::readFile(paths_.importedPacks());
    return text ? arcade::parseImportedList(*text) : std::vector<std::string>{};
}

void App::markImported(const std::string& file, bool imported) {
    std::vector<std::string> list = importedPacks();
    const bool listed = std::find(list.begin(), list.end(), file) != list.end();
    if (listed == imported) return;
    if (imported) list.push_back(file);
    else std::erase(list, file);
    std::string err;
    if (!config::writeFileAtomic(paths_.importedPacks(), arcade::serializeImportedList(list), &err)) log::warn("packs: cannot save the imported list: {}", err);
}

std::vector<arcade::PackEntry> App::packEntries() const {
    std::vector<arcade::PackEntry> out;
    out.push_back(arcade::builtInPackEntry("starter", gameplay::starterPack()));
    out.push_back(arcade::builtInPackEntry("finale", gameplay::finalePack()));
    if (arcade_->christmasActive()) out.push_back(arcade::builtInPackEntry("advent", gameplay::adventPack()));
    const std::vector<std::string> imported = importedPacks();
    std::error_code ec;
    for (const auto& entry : std::filesystem::directory_iterator(paths_.packs(), ec)) {
        if (!entry.is_regular_file(ec) || entry.path().extension() != ".pack") continue;
        const std::string file = pathToUtf8(entry.path().stem());
        if (gameplay::packFileName(file) != file || arcade::builtInPackFile(file)) continue;
        const auto text = config::readFile(entry.path(), arcade::kMaxBackupBytes);
        std::error_code tec;
        const auto written = std::filesystem::last_write_time(entry.path(), tec);
        const std::int64_t modified = tec ? 0 : static_cast<std::int64_t>(std::chrono::duration_cast<std::chrono::seconds>(written.time_since_epoch()).count());
        const bool fromElsewhere = std::find(imported.begin(), imported.end(), file) != imported.end();
        arcade::PackEntry e = arcade::packEntryFromText(file, fromElsewhere ? arcade::PackOrigin::Imported : arcade::PackOrigin::Mine,
                                                        text.value_or(std::string()), modified, gameplay::defaultLimits());
        if (!text) e.error = "the file cannot be read";
        out.push_back(std::move(e));
    }
    return out;
}

arcade::PackBrowserRules App::packRules() const {
    arcade::PackBrowserRules r;
    r.freePlay = settings_.arcade.freePlay;
    r.gauntletFile = settings_.modes.gauntletPack.empty() ? std::string("starter") : gameplay::packFileName(settings_.modes.gauntletPack);
    r.adventOpen = adventAvailable();
    return r;
}

void App::openPackBrowser(std::string_view select) {
    packBrowser_.open(packEntries(), packRules(), select);
    log::info("packs: browser opened ({} packs)", packBrowser_.entries().size());
}

std::optional<std::string> App::importLevelCode(std::string_view code, std::string* message) {
    std::string err;
    auto pack = arcade::levelFromShareCode(code, gameplay::defaultLimits(), &err);
    if (!pack) {
        *message = config::trim(code).empty() ? std::string("the clipboard is empty - copy a level code first") : std::format("not a level code: {}", err);
        return std::nullopt;
    }
    std::vector<std::string> taken = packFiles();
    pack->name = arcade::freePackName(pack->name, taken);
    if (!savePack(*pack, &err)) {
        *message = std::format("cannot save it: {}", err);
        return std::nullopt;
    }
    const std::string file = gameplay::packFileName(pack->name);
    markImported(file, true);
    *message = std::format("imported '{}' - a pack of one level", pack->name);
    log::info("packs: level code imported as packs/{}.pack", file);
    return file;
}

void App::updatePackBrowser(const input::TickInput& in, double dt) {
    packBrowser_.update(dt);
    if (ticks_ % static_cast<std::uint64_t>(gameplay::geom::kTickRate) == 0) packBrowser_.setRules(packRules()); // free play switched, say
    const auto pressed = [&in](input::Action a) { return in.systemPressed[static_cast<std::size_t>(a)]; };
    for (const auto& [tx, ty] : in.taps)
        if (auto hit = menus::hitRow(packHits_, tx * layout_.width, ty * layout_.height)) packBrowser_.tap(hit->first, hit->second);
    if (pressed(input::Action::MenuUp)) packBrowser_.move(-1);
    if (pressed(input::Action::MenuDown)) packBrowser_.move(1);
    if (pressed(input::Action::MenuLeft)) packBrowser_.adjust(-1);
    if (pressed(input::Action::MenuRight)) packBrowser_.adjust(1);
    if (pressed(input::Action::MenuSelect)) packBrowser_.select();
    if (pressed(input::Action::MenuBack) || pressed(input::Action::Exit)) packBrowser_.back();
    const bool nav = menuKeysPressed(in);
    for (const auto& st : in.stationPressed) {
        if (!nav && st[static_cast<std::size_t>(input::Action::Left)]) packBrowser_.move(-1);
        if (!nav && st[static_cast<std::size_t>(input::Action::Right)]) packBrowser_.move(1);
        if (!nav && st[static_cast<std::size_t>(input::Action::Fire)]) packBrowser_.select();
    }
    const auto entryOf = [this](const std::string& file) -> const arcade::PackEntry* {
        for (const arcade::PackEntry& e : packBrowser_.entries())
            if (e.file == file) return &e;
        return nullptr;
    };
    for (const arcade::PackBrowserAction& a : packBrowser_.takeEvents()) {
        audio_.play(a.sound);
        const arcade::PackEntry* e = entryOf(a.file);
        switch (a.type) {
        case arcade::PackBrowserEvent::Sound: break;
        case arcade::PackBrowserEvent::Close:
            packBrowser_.close();
            extrasMenu_.open(extrasEntries(), arcade::ExtrasRow::Packs);
            return;
        case arcade::PackBrowserEvent::Gauntlet: {
            if (!e || e->broken()) break;
            if (e->builtIn() && e->file == "finale") {
                if (arcade_->chooseExtra(arcade::ArcadeMachine::ExtraGame::lastSpin())) {
                    packBrowser_.close();
                    return;
                }
                packBrowser_.setMessage("the last spin starts from the attract screen");
                break;
            }
            if (e->builtIn() && e->file == "advent") {
                const std::string file = e->file; // the entries are replaced below
                packBrowser_.close();
                openAdvent();
                if (adventMenu_.isOpen()) return;
                packBrowser_.open(packEntries(), packRules(), file);
                packBrowser_.setMessage("the calendar opens on free play while the event runs");
                break;
            }
            if (!packBrowser_.canPlay(*e)) {
                packBrowser_.setMessage("on coin play the gauntlet keeps the operator's pack");
                break;
            }
            if (e->file != packRules().gauntletFile) useGauntletPack(e->file); // saved, as the editor's row does
            if (arcade_->chooseExtra(arcade::ArcadeMachine::ExtraGame::of(gameplay::ModeId::Gauntlet))) {
                log::info("packs: the gauntlet plays '{}'", e->title());
                packBrowser_.close();
                return;
            }
            packBrowser_.setMessage(std::format("the gauntlet now plays '{}' - start it from the attract screen", e->title()));
            break;
        }
        case arcade::PackBrowserEvent::Practice: {
            if (!e || !arcade::PackBrowser::canPractice(*e)) break;
            lastPractice_.source = arcade::PracticeSource::Pack;
            lastPractice_.pack = e->file;
            lastPractice_.round = 1;
            const std::string file = e->file;
            packBrowser_.close();
            openPractice();
            if (practiceMenu_.isOpen()) return;
            packBrowser_.open(packEntries(), packRules(), file);
            packBrowser_.setMessage("practice starts from the attract screen");
            break;
        }
        case arcade::PackBrowserEvent::Edit: {
            if (!e || !e->pack) break;
            gameplay::LevelPack pack = *e->pack;
            if (e->builtIn()) pack.name = arcade::freePackName(pack.name + " copy", packFiles()); // a copy: saved as one of yours
            packBrowser_.close();
            editor_->openPack(std::move(pack));
            return;
        }
        case arcade::PackBrowserEvent::CopyLevel: {
            if (!e || !e->pack || a.level < 0 || static_cast<std::size_t>(a.level) >= e->pack->levels.size()) break;
            const auto code = arcade::levelShareCode(e->pack->levels[static_cast<std::size_t>(a.level)], e->pack->name);
            if (!code) {
                packBrowser_.setMessage("this level is too big for a code");
                break;
            }
            packBrowser_.setMessage(copyCode(*code));
            log::info("packs: level {} of '{}' as a code: {}", a.level + 1, e->title(), *code);
            break;
        }
        case arcade::PackBrowserEvent::Paste: {
            std::string message;
            const auto file = importLevelCode(clipboardText(), &message);
            if (file) packBrowser_.refresh(packEntries(), *file);
            packBrowser_.setMessage(std::move(message));
            break;
        }
        case arcade::PackBrowserEvent::Delete: {
            if (!e || e->builtIn()) break;
            const std::string title = e->title(), file = e->file;
            std::error_code ec;
            if (!std::filesystem::remove(paths_.pack(file), ec) || ec) {
                packBrowser_.setMessage(std::format("cannot delete it{}", ec ? ": " + ec.message() : std::string()));
                break;
            }
            markImported(file, false);
            log::info("packs: deleted packs/{}.pack", file);
            if (file == packRules().gauntletFile) loadGauntletPack(); // the gauntlet goes back to the starter pack
            packBrowser_.refresh(packEntries());
            packBrowser_.setMessage(std::format("deleted '{}'", title));
            break;
        }
        }
    }
}

// ---- backups
std::vector<std::string> App::importFiles() const {
    std::vector<std::string> out;
    std::error_code ec;
    for (const auto& entry : std::filesystem::directory_iterator(paths_.imports(), ec))
        if (entry.is_regular_file(ec) && entry.path().extension() == ".txt") out.push_back(pathToUtf8(entry.path().filename()));
    std::sort(out.begin(), out.end());
    return out;
}

arcade::SaveTexts App::saveTexts() const {
    arcade::SaveTexts t;
    t.progress = arcade_->progress().serialize();
    t.records = arcade_->records().serialize();
    t.presets = presets_.serialize();
    t.settings = settingsDoc_.serialize();
    std::error_code ec;
    for (const auto& entry : std::filesystem::directory_iterator(paths_.packs(), ec)) {
        if (!entry.is_regular_file(ec) || entry.path().extension() != ".pack") continue;
        const std::string file = pathToUtf8(entry.path().stem());
        if (gameplay::packFileName(file) != file || arcade::builtInPackFile(file)) continue;
        if (auto text = config::readFile(entry.path(), arcade::kMaxBackupBytes)) t.packs.push_back({file, std::move(*text)});
    }
    std::sort(t.packs.begin(), t.packs.end(), [](const arcade::BackupFile& a, const arcade::BackupFile& b) { return a.name < b.name; });
    return t;
}

void App::openBackup() {
    if (!touchUi()) {
        std::error_code ec; // made up front, so the folders are there to drop a backup into
        std::filesystem::create_directories(paths_.imports(), ec);
        std::filesystem::create_directories(paths_.exports(), ec);
    }
    backupPlan_.reset();
    backupMenu_.open(touchUi(), importFiles());
}

void App::exportBackup() {
    const std::string date = localIsoDate();
    const arcade::Backup backup = arcade::makeBackup(saveTexts(), date, arcade_->replayBuild());
    const std::string text = arcade::serializeBackup(backup);
    if (touchUi()) {
        const bool shared = platform::shareText(text);
        if (shared) {
            backupMenu_.setMessage("backup shared - keep it somewhere safe");
        } else if (SDL_SetClipboardText(text.c_str())) {
            backupMenu_.setMessage("backup copied to the clipboard");
        } else {
            backupMenu_.setMessage("cannot share the backup");
            log::warn("backup: cannot share or copy: {}", SDL_GetError());
            return;
        }
        log::info("backup: {} files, {} bytes handed to the {}", backup.files.size(), text.size(), shared ? "share sheet" : "clipboard");
        return;
    }
    const std::string name = arcade::backupFileName(date);
    const auto file = paths_.exports() / name;
    std::error_code ec;
    std::filesystem::create_directories(paths_.exports(), ec);
    std::string err;
    if (!config::writeFileAtomic(file, text, &err)) {
        backupMenu_.setMessage(std::format("cannot save the backup: {}", err));
        log::error("backup: cannot write {}: {}", pathToUtf8(file), err);
        return;
    }
    backupMenu_.setMessage(std::format("saved exports/{} ({} files)", name, backup.files.size()));
    log::info("backup: wrote {} ({} files, {} bytes)", pathToUtf8(file), backup.files.size(), text.size());
}

void App::readBackup(std::string_view text, std::string_view where) {
    std::string err;
    const auto backup = arcade::parseBackup(text, &err);
    if (!backup) {
        backupMenu_.setMessage(config::trim(text).empty() ? std::string("the clipboard is empty - copy a backup first") : std::format("not a backup: {}", err));
        backupPlan_.reset();
        return;
    }
    backupPlan_ = arcade::planBackupImport(*backup, saveTexts());
    std::string from = std::format("{}: made {}", where, backup->made.empty() ? std::string("on an unknown day") : backup->made);
    if (!backup->build.empty()) from += std::format(" by {}", backup->build);
    log::info("backup: read {} ({} files)", where, backup->files.size());
    backupMenu_.confirm(std::move(from), backupPlan_->summary(), backupPlan_->changes());
}

void App::applyBackup() {
    if (!backupPlan_) return;
    const arcade::BackupMerge plan = std::move(*backupPlan_);
    backupPlan_.reset();
    int written = 0, failed = 0;
    const auto save = [&written, &failed](const std::filesystem::path& file, std::string_view text) {
        if (writeSave(file, text)) ++written;
        else ++failed;
    };
    if (plan.progress) {
        save(paths_.progress(), *plan.progress);
        arcade_->setProgress(arcade::Progress::parse(config::IniDocument::parse(*plan.progress)));
        achievementSync_.reset(); // Game Center hears about what came in
    }
    if (plan.records) {
        save(paths_.records(), *plan.records);
        arcade_->setRecords(arcade::Records::parse(config::IniDocument::parse(*plan.records)));
    }
    if (plan.presets) {
        save(paths_.presets(), *plan.presets);
        presets_ = arcade::Presets::parse(config::IniDocument::parse(*plan.presets));
        online_->setPresets(presets_.all());
    }
    for (const arcade::BackupFile& p : plan.newPacks) {
        save(paths_.pack(p.name), p.text);
        markImported(p.name, true);
    }
    if (plan.settings) {
        save(paths_.settings(), *plan.settings);
        loadSettingsFile();          // read back the way boot reads it
        commitSettings(settings_);   // and applied everywhere (keys, sound, looks)
    }
    std::string message = failed > 0 ? std::format("{} file(s) could not be written - see the log", failed) : std::string("merged");
    if (failed == 0) {
        std::vector<std::string> parts;
        if (plan.achievementsEarned > 0) parts.push_back(std::format("{} achievement{}", plan.achievementsEarned, plan.achievementsEarned == 1 ? "" : "s"));
        if (plan.recordsImproved > 0) parts.push_back(std::format("{} record{}", plan.recordsImproved, plan.recordsImproved == 1 ? "" : "s"));
        if (plan.packsAdded > 0) parts.push_back(std::format("{} pack{}", plan.packsAdded, plan.packsAdded == 1 ? "" : "s"));
        for (std::size_t i = 0; i < parts.size(); ++i) message += (i == 0 ? " - " : ", ") + parts[i];
        message += " (the old files are kept as .bak)";
    }
    log::info("backup: merged ({} files written, {} failed)", written, failed);
    backupMenu_.done(std::move(message));
}

void App::updateBackupMenu(const input::TickInput& in, double dt) {
    backupMenu_.update(dt);
    if (!touchUi() && ticks_ % static_cast<std::uint64_t>(gameplay::geom::kTickRate) == 0) { // a file dropped into imports/ shows up
        std::vector<std::string> files = importFiles();
        if (files != backupMenu_.imports()) backupMenu_.setImports(std::move(files));
    }
    const auto pressed = [&in](input::Action a) { return in.systemPressed[static_cast<std::size_t>(a)]; };
    for (const auto& [tx, ty] : in.taps)
        if (auto hit = menus::hitRow(backupHits_, tx * layout_.width, ty * layout_.height)) backupMenu_.tap(hit->first, hit->second);
    if (pressed(input::Action::MenuUp)) backupMenu_.move(-1);
    if (pressed(input::Action::MenuDown)) backupMenu_.move(1);
    if (pressed(input::Action::MenuSelect)) backupMenu_.select();
    if (pressed(input::Action::MenuBack) || pressed(input::Action::Exit)) backupMenu_.back();
    const bool nav = menuKeysPressed(in);
    for (const auto& st : in.stationPressed) {
        if (!nav && st[static_cast<std::size_t>(input::Action::Left)]) backupMenu_.move(-1);
        if (!nav && st[static_cast<std::size_t>(input::Action::Right)]) backupMenu_.move(1);
        if (!nav && st[static_cast<std::size_t>(input::Action::Fire)]) backupMenu_.select();
    }
    for (const arcade::BackupMenuAction& a : backupMenu_.takeEvents()) {
        audio_.play(a.sound);
        switch (a.type) {
        case arcade::BackupMenuEvent::Sound: break;
        case arcade::BackupMenuEvent::Close:
            backupMenu_.close();
            backupPlan_.reset();
            extrasMenu_.open(extrasEntries(), arcade::ExtrasRow::Backup);
            return;
        case arcade::BackupMenuEvent::Export: exportBackup(); break;
        case arcade::BackupMenuEvent::Read: {
            const auto file = paths_.imports() / pathFromUtf8(a.file.c_str());
            const auto text = config::readFile(file, arcade::kMaxBackupBytes);
            if (!text) {
                backupMenu_.setMessage(std::format("cannot read imports/{} (too big, or gone)", a.file));
                backupMenu_.setImports(importFiles());
                break;
            }
            readBackup(*text, std::format("imports/{}", a.file));
            break;
        }
        case arcade::BackupMenuEvent::Paste: readBackup(clipboardText(), "the clipboard"); break;
        case arcade::BackupMenuEvent::Apply: applyBackup(); break;
        }
    }
}

} // namespace spindle
