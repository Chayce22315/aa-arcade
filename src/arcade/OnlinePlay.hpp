#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "arcade/ArcadeMachine.hpp"
#include "arcade/OnlineLinks.hpp"
#include "arcade/PauseMenu.hpp"
#include "audio/SoundId.hpp"
#include "gameplay/CachingLevelProvider.hpp"
#include "menus/MenuModel.hpp"
#include "net/OnlineClient.hpp"
#include "scripting/LuaSandbox.hpp"

// Online play's screens and flow (docs/ONLINE.md "Playing online"): the online menu, typing a room
// code, the room's line-up with votes and CPU seats, the match an OnlineClient's RollbackSession runs
// (the cabinet shows it like any other) and its results with a rematch. No SDL: the platform feeds
// input and the wall clock, draws the state and carries out the events (sounds, clipboard, sharing).
namespace spindle::arcade {

// ------------------------------------------------------------------ pure pieces (unit-tested)

// The four emotes, in the order the picker shows them.
inline constexpr std::array<net::Emote, net::kEmoteCount> kEmoteOrder{net::Emote::GoodGame, net::Emote::Wow, net::Emote::Oops,
                                                                       net::Emote::Hello};
std::string_view emoteText(net::Emote e); // "gg", "nice!", "oof", ":3"

// What a player reads when a room closes or cannot be reached.
std::string_view closeMessage(net::CloseReason reason);
inline constexpr std::string_view kNotSetUpMessage = "online isn't set up in this build";
// Why online cannot start with this relay setting and built-in relay; nullopt when it can.
std::optional<std::string> relayProblem(std::string_view setting, std::string_view builtIn);

// The modes a room can play: the cabinet's enabled modes without the level-pack ones (the gauntlet's
// pack lives on one device), teams only with four players. Never empty (battle stays).
std::vector<gameplay::ModeId> onlineModes(const std::vector<gameplay::ModeId>& enabled, int players);
// The host's pick at the start: the mode most humans voted for among `modes`; a tie (or no votes) is
// broken by the host's generator.
gameplay::ModeId pickOnlineMode(const net::Roster& roster, const std::vector<gameplay::ModeId>& modes, scripting::Pcg32& rng);
// The cabinet's line-up for a room's match: this device's player is the one Human seat, the other
// devices' players are Remote, CPUs are Bots.
players::Lineup onlineLineup(const net::Roster& roster, int localStation);

// CPU seats: their level is a config::Difficulty (0 easy .. 3 expert).
inline constexpr int kCpuLevels = 4;
std::string_view cpuLevelName(std::uint8_t level);
config::Difficulty cpuDifficulty(std::uint8_t level);
// A ping as 0..3 bars (0: unknown).
int pingBars(std::optional<std::uint32_t> ms);

// Typing a room code or a name: the keypad's keys.
inline constexpr std::string_view kNameChars = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789";
enum class KeyAction { Type, Erase, Paste, Done };
struct KeypadKey {
    KeyAction action = KeyAction::Type;
    char ch = 0;
    std::string_view label;
};
inline constexpr int kCodeKeypadColumns = 10;
inline constexpr int kNameKeypadColumns = 12;
std::vector<KeypadKey> codeKeypad(); // the 20 code letters, then paste, erase and join
std::vector<KeypadKey> nameKeypad(); // A-Z and 0-9, then erase and done
// Keeps the characters a code may hold (uppercased), at most kCodeLength of them: "kq-xb" -> "KQXB".
std::string filterCodeText(std::string_view text);

// ------------------------------------------------------------------ the flow

enum class OnlinePage {
    Closed,     // not in online play
    Menu,       // host, join, watch, your name, back
    Name,       // your name: the keypad / wheel
    Code,       // join (or watch): typing the room code
    Connecting, // finding the relay, making or opening the room
    Lobby,      // the room's line-up
    Match,      // the match runs (the cabinet's Playing screen)
    Results     // the match's results, then rematch or leave
};

enum class OnlineEventType {
    Sound,
    SaveName, // text: the name to keep as [Online] name
    Copy,     // text: put on the clipboard
    Share,    // text: hand to the system share sheet (phones)
    Paste     // the platform reads the clipboard and calls paste()
};

struct OnlineEvent {
    OnlineEventType type = OnlineEventType::Sound;
    audio::SoundId sound = audio::SoundId::MenuMove;
    std::string text;
};

struct OnlineSetup {
    std::string build;        // the replay build id: rooms only take devices of the same build
    std::string relaySetting; // [Online] server
    std::string builtInRelay; // spindle::kBuiltInRelay
    std::string name;         // [Online] name
    bool share = false;       // the device can share text (phones): the lobby offers "share"
    bool touch = false;       // phones: the keypad instead of the wheel
};

// Makes the way to the relay for a new room (UDP or a WebSocket to the setting's relay, unless the
// self-test or a test installs a loopback). Null with a reason when there is none.
using LinkFactory = std::function<std::unique_ptr<OnlineLink>(const OnlineSetup&, std::string& why)>;
std::unique_ptr<OnlineLink> makeRelayLink(const OnlineSetup& setup, std::string& why);

class OnlinePlay {
public:
    OnlinePlay(ArcadeMachine& arcade, gameplay::LevelProvider& levels, BotFactory bots, std::uint64_t seed);
    ~OnlinePlay();
    OnlinePlay(const OnlinePlay&) = delete;
    OnlinePlay& operator=(const OnlinePlay&) = delete;

    void configure(OnlineSetup setup);
    const OnlineSetup& setup() const { return setup_; }
    // The cabinet's match presets: the host's "rules" row picks one for the room (its mode and rules
    // instead of the vote's). Kept by name across a new list.
    void setPresets(std::vector<MatchPreset> presets);
    const MatchPreset* roomPreset() const; // the host's pick; nullptr: the cabinet's rules and the vote
    void setLinkFactory(LinkFactory f) { linkFactory_ = std::move(f); }
    // Why hosting or joining cannot work in this build (no relay); nullopt when it can.
    std::optional<std::string> setupProblem() const {
        if (linkFactory_) return std::nullopt;
        return relayProblem(setup_.relaySetting, setup_.builtInRelay);
    }

    // From the attract or insert coin screen (O, a gamepad's back, "play online" in the options).
    bool open();
    OnlinePage page() const { return page_; }
    bool isOpen() const { return page_ != OnlinePage::Closed; }
    // The pages with rows or a keypad: they take the menu keys and taps (Match does not).
    bool takesMenuInput() const;
    double pageTime() const { return pageTime_; }

    // ---- menu input (Menu, Name, Code, Connecting, Lobby, Results)
    const menus::MenuPage& menu() const { return menu_; }
    void move(int dir);
    void adjust(int dir);
    void select();
    void back();
    void tapRow(int row, RowTap where);
    // The keypad (Name, Code): typing, the cursor, its keys.
    const std::string& entry() const { return entry_; }
    const std::vector<KeypadKey>& keys() const { return keys_; }
    int keyColumns() const { return page_ == OnlinePage::Name ? kNameKeypadColumns : kCodeKeypadColumns; }
    int keyCursor() const { return keyCursor_; }
    void moveKey(int dx, int dy);
    void pressKey(int index);
    void typeChar(char c);
    void erase();
    void paste(std::string_view text);

    // ---- every simulation tick, whatever is open: the network, the match. localPresses are this
    // device's fire presses for the tick (0 while a menu has the buttons).
    void tick(std::uint64_t wallUs, int localPresses);

    // ---- in a match
    // The emote picker (between rounds: left / right choose, the online key sends; phones: a button).
    int emoteChoice() const { return emoteChoice_; }
    void moveEmote(int dir);
    bool sendEmote(net::Emote e);
    bool sendChosenEmote() { return sendEmote(kEmoteOrder[static_cast<std::size_t>(emoteChoice_)]); }
    bool emoteReady() const; // the cooldown has passed and there is a room
    bool emotesBetweenRounds() const; // the match is not in play: the picker shows
    bool phoneEmotesOpen() const { return phoneEmotes_; }
    void togglePhoneEmotes();
    struct EmotePop {
        int station = -1;
        net::Emote emote = net::Emote::Hello;
        double age = 0.0;
    };
    static constexpr double kEmoteSeconds = 2.4;
    static constexpr double kEmoteCooldown = 1.0;
    const std::vector<EmotePop>& emotePops() const { return pops_; }
    // Leaves the room (the pause menu's "leave room", or "leave" on the results): to the online menu.
    void leaveRoom();
    // Leaves online play altogether: back to the attract screen.
    void close();

    // ---- what the screens show
    const net::OnlineClient* client() const { return client_.get(); }
    bool hosting() const { return client_ && client_->isHost(); }
    // This device watches the room (docs/ONLINE.md "Watching a room"): no seat, no input, no emotes.
    bool watching() const { return client_ ? client_->watching() : watchCode_ && page_ == OnlinePage::Connecting; }
    // The code page is for watching (picked "watch a room").
    bool codeForWatching() const { return watchCode_; }
    int localStation() const;
    std::optional<std::uint32_t> pingMs(int station) const;
    const std::string& roomCode() const;
    const std::vector<gameplay::ModeId>& modes() const { return modes_; }
    int voteIndex() const { return voteIndex_; } // this device's vote, in modes()
    std::string_view seatName(int station) const;
    struct Banner {
        std::string text;
        double age = 0.0;
        bool bad = false;
    };
    static constexpr double kBannerSeconds = 4.5;
    const std::optional<Banner>& banner() const { return banner_; }
    std::string connectingText() const;
    // Results: the host's rows wait this long, so every device has seen the end.
    static constexpr double kResultsMinSeconds = 3.0;
    bool matchCounted() const { return matchCounted_; }
    gameplay::ModeId matchMode() const { return matchMode_; }

    std::vector<OnlineEvent> takeEvents();

    // ---- the self-test and tests
    OnlineLink* link() { return link_.get(); }
    const OnlineLink* link() const { return link_.get(); }
    net::OnlineClient* clientForTest() { return client_.get(); }
    std::optional<std::uint64_t> lastMatchHash() const { return lastHash_; }
    int matchesFinished() const { return matchesFinished_; }
    gameplay::LevelProvider& levels() { return cache_; }

private:
    enum class Pending { None, Host, Join, Watch };
    void goTo(OnlinePage p);
    void runRow(int row, int dir); // dir 0: activate
    void build();
    void buildMenu();
    void buildLobby();
    void buildResults();
    void startRoom(Pending what);
    void openClient();
    void endRoom();
    void roomClosed(net::CloseReason why);
    void onEvent(const net::ClientEvent& e);
    void linkMatch();
    void stepMatch(int localPresses);
    void finishMatch(bool completed);
    void hostStart();
    void rematch();
    void backToRoom();
    void showBanner(std::string text, bool bad = false);
    void sound(audio::SoundId id);
    void refreshModes();
    void castVote();

    ArcadeMachine& arcade_;
    gameplay::CachingLevelProvider cache_;
    BotFactory botFactory_;
    scripting::Pcg32 rng_;
    OnlineSetup setup_;
    LinkFactory linkFactory_;

    OnlinePage page_ = OnlinePage::Closed;
    double pageTime_ = 0.0;
    menus::MenuPage menu_;
    std::string entry_;
    std::vector<KeypadKey> keys_;
    int keyCursor_ = 0;

    std::unique_ptr<OnlineLink> link_;
    std::unique_ptr<net::OnlineClient> client_;
    Pending pending_ = Pending::None;
    std::string joinCode_;
    bool joining_ = false;
    bool watchCode_ = false; // the code page (and the room it opens) is for watching
    std::uint64_t nowUs_ = 0;
    net::Roster lastRoster_;
    std::vector<gameplay::ModeId> modes_;
    int voteIndex_ = 0;

    // the match
    const net::RollbackSession* linkedSession_ = nullptr;
    bool matchDone_ = false;
    bool matchCounted_ = false;
    gameplay::ModeId matchMode_ = gameplay::ModeId::Battle;
    net::MatchSpec lastSpec_;
    std::optional<MatchPreset> lastPreset_; // the preset the last match was played on (a rematch keeps it)
    std::vector<MatchPreset> presets_;
    std::optional<std::size_t> roomPreset_;
    // The mode and rules for a start: the preset's when it suits this many players, else the vote's.
    void specFor(net::MatchSpec& spec, const net::Roster& r, const std::vector<gameplay::ModeId>& allowed);
    std::array<std::unique_ptr<bots::BotController>, gameplay::kMaxStations> bots_{};
    std::optional<std::uint64_t> lastHash_;
    int matchesFinished_ = 0;

    int emoteChoice_ = 0;
    double emoteCooldown_ = 0.0;
    bool phoneEmotes_ = false;
    std::vector<EmotePop> pops_;
    std::optional<Banner> banner_;
    std::vector<OnlineEvent> events_;
};

} // namespace spindle::arcade
