#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "arcade/ArcadeMachine.hpp"
#include "arcade/ReplayIntegrity.hpp"
#include "audio/SoundId.hpp"
#include "config/Settings.hpp"
#include "gameplay/LevelPack.hpp"
#include "input/InputSystem.hpp"
#include "menus/Diagnostics.hpp"
#include "menus/MenuModel.hpp"
#include "net/RelayProbe.hpp"
#include "render/DisplaySetup.hpp"
#include "render/Layout.hpp"
#include "render/Renderer2D.hpp"

namespace spindle::menus {

// What the service menu needs from the running cabinet.
class ServiceHost {
public:
    virtual ~ServiceHost() = default;
    virtual const config::Settings& currentSettings() const = 0;
    virtual config::Settings defaultSettings() const = 0; // what "reset defaults" restores on this platform
    virtual bool touchUi() const = 0;                      // phones and tablets: show touch controls
    virtual void commitSettings(const config::Settings& settings) = 0; // apply everywhere and save settings.ini
    virtual void previewDisplay(const config::Settings::Display& display) = 0;
    virtual void previewVolumes(const config::Settings::Audio& audio) = 0;
    virtual void previewFeedback(const config::Settings::Feedback& feedback) = 0; // one buzz as the setting would feel
    virtual bool phoneVibrates() const = 0;                                        // this device has a vibrator spindle can use
    virtual void playSound(audio::SoundId id) = 0;
    virtual input::InputSystem& inputSystem() = 0;
    virtual arcade::ArcadeMachine& arcadeMachine() = 0;
    virtual const render::Display& display() const = 0;
    virtual bool audioAvailable() const = 0;
    virtual std::string audioDevice() const = 0;
    virtual std::size_t settingsIssueCount() const = 0;
    virtual std::string controllerDbSummary() const = 0;
    virtual void saveBookkeeping() = 0;
    virtual void saveHighScores() = 0;
    virtual void saveProgress() = 0;
    virtual void saveReplays() = 0; // writes each mode's record game, removes the files of cleared ones
    virtual void requestShutdown() = 0;
    // The level editor (docs/RULES.md "Level editor").
    virtual void openLevelEditor() = 0;
    // Practice mode's setup screen (docs/RULES.md "Practice").
    virtual void openPractice() = 0;
    // The Christmas advent calendar (docs/RULES.md "Christmas"): whether it can open now, and opening it.
    virtual bool adventAvailable() const { return false; }
    virtual void openAdvent() {}
    // The extras (docs/RULES.md "Extras"): the games and pages outside the vote, from the title.
    virtual void openExtras() {}
    virtual std::vector<std::string> packFiles() const = 0;                       // saved packs, by file name
    virtual std::optional<gameplay::LevelPack> loadPack(std::string_view file) = 0; // "starter" = the built-in one
    virtual bool savePack(const gameplay::LevelPack& pack, std::string* error) = 0; // packs/<file name>.pack
    virtual void useGauntletPack(std::string_view file) = 0;                       // [Modes] gauntlet_pack, saved
    // Share codes (docs/RULES.md "Level packs and share codes"): puts a code on the clipboard (and offers
    // the share sheet on a phone) and says what happened; the clipboard's text ("" when empty).
    virtual std::string copyCode(const std::string& /*code*/) { return "there is no clipboard here"; }
    virtual std::string clipboardText() { return {}; }
    virtual double frameMilliseconds() const = 0;
    // Game Center (iOS, docs/GAME_CENTER.md): signed in, and its dashboard.
    // Online play's menu (docs/ONLINE.md "Playing online"), from the player options on the title.
    virtual void openOnline() {}
    virtual bool gameCenterAvailable() const { return false; }
    virtual void showGameCenter() {}
    // 1.3's diagnostics pages (docs/SERVICE_MENU.md): whether gamecontrollerdb.txt maps this GUID, the
    // mixer's numbers and test signals, the save folder's files, and the saved replays to check.
    virtual bool controllerInDatabase(std::string_view /*guid*/) const { return false; }
    virtual AudioStats audioStats() const { return {}; }
    virtual void playAudioTest(bool /*sweep*/) {}
    virtual StorageReport storageReport() const { return {}; }
    virtual std::vector<arcade::ReplayCheckFile> replayCheckFiles() const { return {}; }
};

// Operator service / test menu. Edits a working copy of the settings; Save & Exit commits it.
class ServiceMenu {
public:
    explicit ServiceMenu(ServiceHost& host);

    // byTouch: opened from the hidden corner, so show the touch controls even on a cabinet.
    void open(bool byTouch = false);
    // Phones: the player options behind the gear on attract (volumes and accessibility only).
    void openPlayerOptions();
    bool playerOptions() const { return playerMode_; }
    bool isOpen() const { return open_; }
    // The theme being edited (classic while it is locked): the menu is drawn in it, a live preview.
    render::ThemeId previewTheme() const;
    // The sound test's jukebox: the song it is playing, which overrides the machine's music.
    std::optional<arcade::ArcadeMachine::MusicCue> jukeboxCue() const;
    void update(const input::TickInput& in, double dt);
    // Same as the back key: leaves a sub page; on the main page moves to "save & exit".
    void back();
    void draw(render::Renderer2D& r, const render::ScreenLayout& layout, double time);

    // Introspection for the self-test.
    std::string pageTitle() const { return page_.title(); }
    std::string selectedLabel() const;
    std::string selectedValue() const; // the selected row's value as shown (empty for none)
    const config::Settings& edited() const { return edit_; }
    const arcade::ReplayIntegrity& replayCheck() const { return replayCheck_; }
    int selectedIndex() const { return page_.selected(); }
    bool touchMode() const { return touchMode_; }
    const render::Rect& backButton() const { return backButton_; }
    // Centre of a row as last drawn (screen pixels), if it is on screen.
    std::optional<render::Vec2> rowPoint(int index) const;

private:
    enum class PageId {
        Main, InputTest, Assignment, Keybinds, DisplayTest, Video, SoundTest, Volumes, Game, Coin, Bots, Modes, Bookkeeping, HighScores,
        PlayerOptions, Progress, DailyCode, Cabinet, Effects, ControllerDiag, AudioDiag, NetworkDiag, Storage, ReplayCheck
    };
    enum class Capture { None, Key, Controller, Keyboard };

    void show(PageId id);
    void addFeedbackItems(std::vector<MenuItem>& items);
    void addLookItems(std::vector<MenuItem>& items, bool unlockedOnly);
    void addAppearanceItems(std::vector<MenuItem>& items);
    void addCabinetItems(std::vector<MenuItem>& items);
    void addEffectsItems(std::vector<MenuItem>& items);
    void addControllerItems(std::vector<MenuItem>& items);
    void addAudioItems(std::vector<MenuItem>& items);
    void addNetworkItems(std::vector<MenuItem>& items);
    void addStorageItems(std::vector<MenuItem>& items);
    void addReplayCheckItems(std::vector<MenuItem>& items);
    std::optional<net::RelayTarget> relayInUse() const;
    // The device the controller page shows (SDL id; 0 = the first there is).
    std::uint32_t diagDevice_ = 0;
    std::unique_ptr<net::RelayProbe> netProbe_;
    arcade::ReplayIntegrity replayCheck_;
    // After a rebuild, the row with this label is selected again (rows that move, like the attract loop's).
    std::string reselect_;
    std::string codeDraft_ = std::string(12, '0'); // the daily code being checked
    int codePos_ = 0;
    void build(PageId id);
    void close(bool save);
    bool confirm(const std::string& key);
    void handleTap(float nx, float ny);
    void drawInputTest(render::Renderer2D& r, const render::ScreenLayout& l, double time);
    void drawDisplayTest(render::Renderer2D& r, const render::ScreenLayout& l, double time);

    MenuItem intItem(std::string label, int& ref, int lo, int hi, int step = 1, std::string suffix = {});
    MenuItem realItem(std::string label, double& ref, double lo, double hi, double step);
    MenuItem boolItem(std::string label, bool& ref);
    MenuItem actionItem(std::string label, std::function<void()> fn, std::function<std::string()> value = {});
    MenuItem pageItem(std::string label, PageId id);
    MenuItem keyItem(std::string label, std::string& binding);

    ServiceHost& host_;
    // Touch: where the last frame drew its rows and the back button (screen pixels).
    struct RowHit {
        float y0 = 0.0f;
        float y1 = 0.0f;
        int index = 0;
    };
    std::vector<RowHit> rowHits_;
    render::Rect backButton_{};
    float valueZoneX_ = 0.0f;
    float valueZoneEnd_ = 0.0f;
    render::ScreenLayout lastLayout_{};
    bool touchMode_ = false;
    config::Settings edit_;
    MenuPage page_;
    PageId pageId_ = PageId::Main;
    std::optional<PageId> pendingPage_;
    bool open_ = false;
    Capture capture_ = Capture::None;
    std::string* captureTarget_ = nullptr;
    int captureStation_ = -1;
    std::string captureLabel_;
    double captureTime_ = 0.0;
    std::string pendingConfirm_;
    bool rebuildPending_ = false;
    bool playerMode_ = false; // opened from the phone gear: one page, leaving saves // rebuild the page on the next update (never from inside one of its items)
    double confirmTime_ = 0.0;
    int jukebox_ = -1; // index into audio::jukeboxTracks(), -1 = off
    double backHeld_ = 0.0;
    std::string notice_;
    double noticeTime_ = 0.0;
};

} // namespace spindle::menus
