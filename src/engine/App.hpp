#pragma once

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <set>
#include <string>

#include "arcade/ArcadeMachine.hpp"
#include "arcade/BackupMerge.hpp"
#include "arcade/EndCredits.hpp"
#include "gameplay/BigSpindle.hpp"
#include "gameplay/Turf.hpp"
#include "arcade/OnlinePlay.hpp"
#include "arcade/Spectate.hpp"
#include "arcade/WatchMenu.hpp"
#include "assets/ControllerDb.hpp"
#include "audio/AudioSystem.hpp"
#include "config/IniDocument.hpp"
#include "config/Settings.hpp"
#include "engine/GameServices.hpp"
#include "engine/GameServicesIds.hpp"
#include "engine/Haptics.hpp"
#include "engine/Paths.hpp"
#include "engine/SdlHandles.hpp"
#include "gameplay/LevelScript.hpp"
#include "input/InputSystem.hpp"
#include "menus/LevelEditorScreen.hpp"
#include "menus/Screens.hpp"
#include "menus/ServiceMenu.hpp"
#include "net/NetMonitor.hpp"
#include "render/AppIcon.hpp"
#include "render/DisplaySetup.hpp"
#include "render/Layout.hpp"
#include "render/Renderer2D.hpp"
#include "render/Textures.hpp"

namespace spindle {

// Today's local date as YYYY-MM-DD (empty if the platform clock is unavailable).
std::string localIsoDate();

struct AppOptions {
    bool selftest = false;
    std::optional<std::filesystem::path> root;  // replaces the exe folder for all files
    std::optional<std::filesystem::path> selftestOut;
    bool forceWindowed = false;
};

class SelfTest;

// The cabinet process: the 10-step boot (Boot.cpp), then the fixed-timestep loop (App.cpp).
class App final : public menus::ServiceHost {
public:
    explicit App(AppOptions options);
    ~App() override;

    int run();

    // ServiceHost
    const config::Settings& currentSettings() const override { return settings_; }
    config::Settings defaultSettings() const override;
    bool touchUi() const override;
    void commitSettings(const config::Settings& settings) override;
    void previewDisplay(const config::Settings::Display& display) override;
    void previewVolumes(const config::Settings::Audio& audio) override;
    void previewFeedback(const config::Settings::Feedback& feedback) override;
    bool phoneVibrates() const override { return touchUi() && haptics_.phoneAvailable(); }
    void playSound(audio::SoundId id) override { audio_.play(id); }
    input::InputSystem& inputSystem() override { return input_; }
    arcade::ArcadeMachine& arcadeMachine() override { return *arcade_; }
    const render::Display& display() const override { return display_; }
    // The app icon last handed to the platform (empty = the installed one); none before the first tick.
    const std::optional<std::string>& appIcon() const { return appIconSync_.applied(); }
    bool audioAvailable() const override { return audio_.available(); }
    std::string audioDevice() const override { return audio_.deviceName(); }
    std::size_t settingsIssueCount() const override { return settingsIssues_; }
    std::string controllerDbSummary() const override;
    void saveBookkeeping() override;
    void saveHighScores() override;
    void saveRecords();
    void savePresets();
    void saveChampionship();
    void saveProgress() override;
    void saveReplays() override;
    void saveReplay(gameplay::ModeId mode);
    void loadGauntletPack();
    void requestShutdown() override { requestQuit(0); }
    void openLevelEditor() override;
    void openPractice() override;
    void openAdvent() override;
    void openExtras() override;
    bool adventAvailable() const override;
    void openOnline() override;
    std::vector<std::string> packFiles() const override;
    std::optional<gameplay::LevelPack> loadPack(std::string_view file) override;
    bool savePack(const gameplay::LevelPack& pack, std::string* error) override;
    void useGauntletPack(std::string_view file) override;
    std::string copyCode(const std::string& code) override;
    std::string clipboardText() override;
    double frameMilliseconds() const override { return frameMs_; }
    bool gameCenterAvailable() const override { return gameServices_->available(); }
    void showGameCenter() override { gameServices_->showDashboard(); }
    bool controllerInDatabase(std::string_view guid) const override;
    menus::AudioStats audioStats() const override;
    void playAudioTest(bool sweep) override { audio_.playTest(sweep); }
    menus::StorageReport storageReport() const override;
    std::vector<arcade::ReplayCheckFile> replayCheckFiles() const override;

    // Used by the self-test driver.
    menus::ServiceMenu& serviceMenu() { return *service_; }
    menus::LevelEditorScreen& levelEditor() { return *editor_; }
    arcade::PauseMenu& pauseMenu() { return pause_; }
    arcade::PracticeMenu& practiceMenu() { return practiceMenu_; }
    arcade::AdventMenu& adventMenu() { return adventMenu_; }
    arcade::ExtrasMenu& extrasMenu() { return extrasMenu_; }
    arcade::PresetsMenu& presetsMenu() { return presetsMenu_; }
    arcade::ChampionshipMenu& championshipMenu() { return championshipMenu_; }
    arcade::PackBrowser& packBrowser() { return packBrowser_; }
    arcade::BackupMenu& backupMenu() { return backupMenu_; }
    arcade::PagesMenu& pagesMenu() { return pagesMenu_; }
    arcade::WatchMenu& watchMenu() { return watchMenu_; }
    const arcade::EndCredits& endCredits() const { return endCredits_; }
    const arcade::SpectatorView& spectator() const { return spectator_; }
    bool netInfoShown() const { return netInfo_; }
    const arcade::Presets& presets() const { return presets_; }
    // The Christmas event from [Events] and the local date (arcade/Events.hpp); applied to the machine
    // when it changes. `date` replaces today's date (the self-test).
    void updateEvents(std::optional<std::string> date = std::nullopt);
    arcade::OnlinePlay& onlinePlay() { return *online_; }
    const Paths& paths() const { return paths_; }
    std::uint64_t tickCount() const { return ticks_; }
    void requestQuit(int code);
    bool saveScreenshot(const std::filesystem::path& file);
    void renderNow();
    const render::ScreenLayout& layout() const { return layout_; }
    const assets::ControllerDbStatus& controllerDb() const { return controllerDb_; }

private:
    bool boot();
    bool bootCheck();       // step 1
    void bootDownload();    // steps 2-3
    bool bootLoad();        // step 4
    bool bootDisplay();     // steps 5-8
    bool bootArcade();      // step 9
    void fatal(const std::string& message);

    void loop();
    void pumpEvents();
    void tick(std::uint64_t tickEndNs);
    void render();
    void drawFrame(double subTick);
    std::string screenKey() const; // which screen is showing, for [Effects] transitions
    // The pause menu over a paused match, and the practice setup screen (docs/RULES.md "Pause", "Practice").
    void updatePauseMenu(const input::TickInput& in, double dt);
    void openPauseMenu(bool live = false); // live: over an online match, which runs on
    void closePauseMenu();
    void updatePracticeMenu(const input::TickInput& in, double dt);
    void startPracticeFromMenu();
    // The Christmas advent calendar (docs/RULES.md "Christmas").
    void updateAdventMenu(const input::TickInput& in, double dt);
    // The extras (docs/RULES.md "Extras"): what it offers right now, and its keys and taps.
    std::vector<arcade::ExtrasEntry> extrasEntries() const;
    void updateExtrasMenu(const input::TickInput& in, double dt);
    void openPresets();
    void updatePresetsMenu(const input::TickInput& in, double dt);
    void openChampionship(std::string message = {});
    void updateChampionshipMenu(const input::TickInput& in, double dt);
    // The level pack browser (docs/RULES.md "Level packs and share codes"): every pack, read afresh.
    std::vector<arcade::PackEntry> packEntries() const;
    arcade::PackBrowserRules packRules() const;
    void openPackBrowser(std::string_view select = {});
    void updatePackBrowser(const input::TickInput& in, double dt);
    // A level code from the clipboard saved as a pack of its own; its file name, or why not in *message.
    std::optional<std::string> importLevelCode(std::string_view code, std::string* message);
    std::vector<std::string> importedPacks() const; // packs/imported.txt
    void markImported(const std::string& file, bool imported);
    // Backups (docs/SETTINGS.md "Backups").
    void openBackup();
    void updateBackupMenu(const input::TickInput& in, double dt);
    std::vector<std::string> importFiles() const; // the .txt files in imports/
    arcade::SaveTexts saveTexts() const;          // this cabinet's saves as they are now
    void exportBackup();
    void readBackup(std::string_view text, std::string_view where);
    void applyBackup();
    // The extras or a page of them.
    bool extrasOpen() const {
        return extrasMenu_.isOpen() || presetsMenu_.isOpen() || championshipMenu_.isOpen() || packBrowser_.isOpen() ||
               backupMenu_.isOpen() || pagesMenu_.isOpen() || watchMenu_.isOpen() || endCredits_.isOpen() || turfOpen_;
    }
    // The end credits (docs/RULES.md "The end credits"): from the extras (leaving goes back there), the
    // credits key on the attract screen, or the last spin's first clear (once the machine is back on attract).
    void openCredits(bool fromExtras);
    // Turf, from the extras.
    void openTurf(bool coop = false); // coop: One Big Spindle shares these pages
public:
    bool turfPlaying() const { return turf_.has_value() || big_.has_value(); } // the self-test asks
private:
    void closeTurf();
    void updateTurf(const input::TickInput& in);
    void updateBigSpindle(unsigned fire, bool start);
    void updateEndCredits(const input::TickInput& in, double dt);
    // Records, statistics, the archives and your spindle story (docs/RULES.md "Extras").
    void openPages(arcade::PagesKind kind);
    void updatePagesMenu(const input::TickInput& in, double dt);
    // The story card as a picture: saved to screenshots/ on a desktop, handed to the share sheet on a
    // phone. Returns what to tell the player.
    std::string saveStory();
    // Watch (docs/RULES.md "Watch"): the setup page, and the spectator view over a match nobody here plays.
    void openWatch(std::string message = {});
    void updateWatchMenu(const input::TickInput& in, double dt);
    bool spectating() const;
    void updateSpectator(const input::TickInput& in);
    // The connection monitor (docs/ONLINE.md "The connection monitor"): shown in a room and over its match.
    bool netInfoAvailable() const;
    void updateNetInfo(const input::TickInput& in);
    void sampleMonitor(std::uint64_t nowUs);
    std::vector<arcade::PracticePack> practicePacks();
    void handleArcadeEvents();
    // Online play's pages (docs/ONLINE.md "Playing online"), its events, and its settings.
    void updateOnline(const input::TickInput& in);
    void handleOnlineEvents();
    arcade::OnlineSetup onlineSetup() const;
    bool stationUsesPhone(int station) const; // a touch player on this phone (not a gamepad)
    void updateLayout();
    void handleLifecycle(const SDL_Event& e);
    void updateScreenSaver();
    void updateGameServices();
    input::TouchContext touchContext() const;
    void loadSettingsFile();
    std::unique_ptr<bots::BotController> makeBot(config::Difficulty difficulty, std::uint64_t seed);

    AppOptions options_;
    sdl::SdlRuntime sdl_;
    Paths paths_;
    config::IniDocument settingsDoc_;
    config::Settings settings_;
    std::size_t settingsIssues_ = 0;
    std::optional<gameplay::ScriptSource> levelOverride_;
    gameplay::ScriptSource botSource_;
    std::unique_ptr<gameplay::LevelScript> levels_;
    assets::ControllerDbCheck controllerDbCheck_;
    assets::ControllerDbStatus controllerDb_;
    // gamecontrollerdb.txt's GUIDs for this platform, read when the controller page first asks.
    mutable std::optional<std::set<std::string>> controllerDbGuids_;
    render::Display display_;
    std::unique_ptr<render::Renderer2D> renderer_;
    render::Textures textures_; // declared after display_ so it is destroyed before the renderer
    render::ScreenLayout layout_;
    input::InputSystem input_;
    audio::AudioSystem audio_;
    Haptics haptics_; // after input_: closed before the devices it rumbles go away
    std::unique_ptr<arcade::ArcadeMachine> arcade_;
    std::unique_ptr<arcade::OnlinePlay> online_; // after arcade_: let go of its linked match first
    std::unique_ptr<menus::ServiceMenu> service_;
    std::unique_ptr<menus::LevelEditorScreen> editor_;
    std::unique_ptr<SelfTest> selftest_;
    // Game Center on iOS (docs/GAME_CENTER.md); a service that never signs in elsewhere.
    std::unique_ptr<platform::GameServices> gameServices_ = platform::makeGameServices();
    platform::AchievementSync achievementSync_;
    std::uint64_t gameSignIns_ = 0; // the service's sign-in count last seen
    bool gameSignInStarted_ = false;
    arcade::PauseMenu pause_;
    arcade::PracticeMenu practiceMenu_;
    menus::MenuHits pauseHits_;    // where the last frame drew the menus' rows, for taps
    menus::MenuHits practiceHits_;
    menus::OnlineHits onlineHits_;
    arcade::PracticeSetup lastPractice_; // the setup screen opens on what was practised last
    arcade::AdventMenu adventMenu_;
    menus::MenuHits adventHits_;
    arcade::ExtrasMenu extrasMenu_;
    menus::MenuHits extrasHits_;
    arcade::Presets presets_; // presets.ini
    arcade::PresetsMenu presetsMenu_;
    menus::MenuHits presetsHits_;
    arcade::ChampionshipMenu championshipMenu_;
    menus::MenuHits championshipHits_;
    arcade::PackBrowser packBrowser_;
    menus::MenuHits packHits_;
    arcade::BackupMenu backupMenu_;
    menus::MenuHits backupHits_;
    std::optional<arcade::BackupMerge> backupPlan_; // the import the backup screen is asking about
    arcade::PagesMenu pagesMenu_;
    menus::MenuHits pagesHits_;
    bool storyCapture_ = false; // the next frames draw the story card alone (saveStory)
    arcade::WatchMenu watchMenu_;
    menus::MenuHits watchHits_;
    arcade::EndCredits endCredits_;
    bool turfOpen_ = false;
    unsigned turfJoined_ = 0;
    std::optional<gameplay::turf::TurfMatch> turf_; // empty on the join page
    bool coop_ = false; // the open page is One Big Spindle
    std::optional<gameplay::big::BigMatch> big_;
    std::optional<int> creditsDue_; // the last spin was cleared for the first time: roll on attract (its station)
    arcade::SpectatorView spectator_;
    net::NetMonitor monitor_;
    bool netInfo_ = false; // the connection monitor is showing (N, or the phone's button)
    std::optional<bool> eventChristmas_; // last applied to the machine (nullopt: not yet)
    int eventDoors_ = -1;

    bool running_ = false;
    int exitCode_ = 0;
    std::uint64_t simTimeNs_ = 0;
    std::uint64_t ticks_ = 0;
    std::uint64_t lastFrameNs_ = 0;
    double frameMs_ = 0.0;
    double exitHeld_ = 0.0;
    double clockSeconds_ = 0.0;
    render::AppIconSync appIconSync_; // the app icon follows the theme drawn ([Display] theme_icon)
    std::string screenKey_;      // the screen last drawn ([Effects] transitions start when it changes)
    double screenShownAt_ = 0.0; // clockSeconds_ when it changed
    bool progressDirty_ = false;
    int screenSaverAllowed_ = -1; // last state set on a phone (-1 = not yet)

    friend class SelfTest;
};

} // namespace spindle
